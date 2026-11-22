// UnifiedBot — C++ 移植自 first_all.py
// 双模式合一：自瞄(AIM) + 扳机(TRIGGER)
// DXGI 截屏 + OpenCV 预处理 + ONNX Runtime (CUDA EP) 推理 + wyhkm.dll 相对移动 + 左键点击
// GDI+ 屏幕左上角数字指示器 + OpenCV highgui 调试预览
//
// 鼠标移动算法：移植自 F:\mouse\aim.cpp + aim_math.h/aim_math.cpp
//   —— 动态锁定半径选靶(SelectTrackedTargetIndex) + 指数瞄点平滑 + 随机瞄点抖动
//      + PID 控制器(RecoveredPidController / RecoveredAdvancedController)
//      + 反向阻尼 + MaxMouseDelta 限幅
//   —— 同一目标连续识别 CONFIRM_MS(150ms) 后开始追踪；掉帧宽限 LOST_GRACE_MS 防状态抖动
//   —— 移动走独立线程（latest-wins），DLL 阻塞不再拖慢 截屏→推理→瞄准 流水线
//
// 热键：F5=开关  0=切换模式(AIM/TRIGGER/NORMAL)  9=调试预览  END=退出
// AIM 模式：锁头自瞄 + 几何补头（从身体推算头部），自动开枪（无需 Shift）
// TRIGGER 模式：自动扳机（无爆头限制）
//   开火条件（照搬 FinalTriggerBot_bsr.cpp）＝ 屏幕中心有红色像素（准星变红 = 瞄到敌人）
//   && 准星落在某个检测框内。不再使用 DetectionInsideTriggerBox / TRIGGER_RANGE。
//   自瞄移动：只要识别到目标就向最近的检测框中心移动（瞄点再上抬框高的 30%，见
//   TRIGGER_AIM_RAISE_RATIO；选靶半径无限、不受红点/入框/WASD 限制，复用 AimController
//   的平滑/PID 管线）。左键点击条件不变。
// NORMAL 模式：正常游戏，无指示器，无任何干扰
// 抑制闸门：AIM 模式按住左键 → 不触发自瞄（已关闭，开枪时照常自瞄）；
//           TRIGGER 模式按住 W/A/S/D → 不触发扳机
//           （见 UnifiedConfig::BLOCK_AIM_ON_LMB / BLOCK_TRIGGER_ON_WASD）
//
// 依赖：Windows SDK、OpenCV(core imgproc highgui)、ONNX Runtime 1.19.2 (CUDA EP)、CUDA 12.6、cuDNN 8.x、wyhkm.dll
// 编译：见文末与 CMakeLists.txt

#include <iostream>
#include <vector>
#include <string>
#include <chrono>
#include <stdexcept>
#include <algorithm>
#include <cmath>
#include <thread>
#include <memory>
#include <iomanip>
#include <sstream>
#include <optional>
#include <limits>
#include <random>
#include <atomic>
#include <mutex>
#include <cstdlib>      // std::rand（aim.cpp:268 dwell 抖动用）

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <mmsystem.h>    // timeBeginPeriod
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "winmm.lib")   // timeBeginPeriod / timeEndPeriod

#include <gdiplus.h>
#pragma comment(lib, "gdiplus.lib")

#include <onnxruntime_cxx_api.h>
#pragma comment(lib, "onnxruntime.lib")

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/highgui.hpp>

// -------------------- HKM DLL 常量 + 函数指针类型 --------------------
#define HDT_ALL        0
#define HDT_KM         1
#define HDT_KEY        2
#define HDT_MOUSE      3
#define DPIM_DISABLE   3      // 原版 mouse.cpp:298 g_HKMOpen(id, 3)
#define DPIM_CURRENT   4
#define HKM_FAIL       0xFFFFFFFF
#define HDEMI_MOVE     0x02
#define HDEMM_DEFAULT  0x00
#define HDEMM_QUICK    0x01
#define HDEMM_BASIC    0x04

typedef DWORD   (WINAPI* pHKMGetVersion)();
typedef DWORD   (WINAPI* pHKMSearchDevice)(DWORD, DWORD, DWORD);
typedef void*   (WINAPI* pHKMOpen)(DWORD, DWORD);
typedef BOOL    (WINAPI* pHKMClose)(void*);
// ★ 原版 mouse.cpp:135 用的就是 HKMMoveR(handle, long dx, long dy) —— 不是 MoveR2 / MoveRP。
//   MoveR2 / MoveRP 只保留作"DLL 缺 MoveR 导出"时的兜底（原版没有这个兜底）。
typedef BOOL    (WINAPI* pHKMMoveR)(void*, long, long);
typedef BOOL    (WINAPI* pHKMMoveR2)(void*, LONG, LONG);
typedef BOOL    (WINAPI* pHKMMoveRP)(void*, LONG, LONG);   // 与 MoveR2 同签名
typedef BOOL    (WINAPI* pHKMLeftClick)(void*);
typedef BOOL    (WINAPI* pHKMLeftDown)(void*);
typedef BOOL    (WINAPI* pHKMLeftUp)(void*);
typedef DWORD   (WINAPI* pHKMGetError)(void*);
typedef BOOL    (WINAPI* pHKMSetMode)(void*, DWORD, DWORD);
typedef BOOL    (WINAPI* pHKMSetMouseSpeed)(void*, DWORD);
typedef BOOL    (WINAPI* pHKMSetMouseInterval)(void*, DWORD, DWORD);
typedef BOOL    (WINAPI* pHKMSetMouseMoveTimeout)(void*, DWORD);
typedef BOOL    (WINAPI* pHKMReleaseMouse)(void*);

// -------------------- 三模式枚举 --------------------
enum class BotMode { AIM, TRIGGER, NORMAL };

// -------------------- 自瞄控制配置（逐项对齐 config.ini 的**实际运行值**）--------------------
// ★ 重要：config.h 里那一堆只是"默认值"，原版启动时会被 config.ini 覆盖
//   （config_parser.cpp 载入 ini → worker_config.cpp 写回 g_Config）。
//   本工程先前对齐的是 config.h 默认值，等于对齐了一份根本没在跑的配置 —— 已全部改为 ini 实际值。
struct AimControlConfig {
    // ---- 目标选择（aim_math.cpp: SelectTrackedTargetIndex）----
    // ★ 本工程调小到 80（原版/ini 是 120）：这是「离准星多远才开始自瞄」的硬上限。
    //   它是选靶半径 dynamicRange_ 的**上界**，整体行为按它等比缩放：
    //     大框（近）：r* = 80        小框（远）：r* = (80 + 2×desired)/3 ≈ 60
    //   想更小/更大就调这一个值；TRACK_RANGE_SCALE 那套压不动下限（每帧会被
    //   RecoverAimRange 按 10% 拽回 AIM_RANGE，且它跑在选靶之前）。
    //   注意它不影响"已锁定目标"的跟靶复用半径，那是 TRACK_RADIUS_RATIO（框宽 × 0.8）。
    static constexpr float AIM_RANGE           = 80.0f;   // "aimrange"（config.ini: 120；config.h 默认 400）
    // "aimbili"（config.ini: 0.13；config.h 默认 0.5）：瞄点 = y1 + (y2-y1)*ratio。
    // 原版选的是**身体框**（target_class=0），0.13 就是在身体框上方 13% 处取点 ≈ 头部区域。
    // 这就是原版真正的"打头"机制，不需要任何几何补头。
    // 影响面：AIM 瞄点 + TRIGGER 命中判定共用此常量。
    static constexpr float AIM_POINT_RATIO     = 0.13f;

    // ★ 最终瞄点整体上抬 —— 本工程特有的调参项，原版 aim.cpp / aim_math.cpp 里没有。
    //   基础位置仍由 AIM_POINT_RATIO 决定（框顶往下 13%），下面两项把它整体往上抬：
    //     有效比例 = AIM_POINT_RATIO - AIM_POINT_RAISE_RATIO          （随框高自动缩放）
    //     最终瞄点Y = clamp(y1 + 框高*有效比例 + 抖动, y1, y2) - AIM_POINT_RAISE_PX
    //   比例项让远近目标的抬高量保持"相对一致"（小框不会一下子被抬出框），
    //   像素项是恒定微调。★ 像素项是扣在 clamp 之后的，所以它能把瞄点抬到框顶之外——
    //   这正是"抬高"想要的效果；比例项做不到这点（DetectionAimY 内部把比例夹在 [0,1]）。
    //   只作用于 AIM 自瞄的移动目标点（含自动开枪的贴合判定，两者共用同一瞄点）。
    //   （原先这里写"扳机判定 DetectionInsideTriggerBox 仍用 AIM_POINT_RATIO 原值"——
    //     现在扳机判定已换成 bsr 那套红点+准星入框，与本路径完全无关，那句话作废。）
    //   两个单位都在 256×256 捕获空间里，1:1 不缩放 → 像素值就是屏幕像素。
    //   想还原原版行为：两项都设 0.0f。
    static constexpr float AIM_POINT_RAISE_RATIO = 0.05f;  // 上抬量 = 框高 × 该比例
    static constexpr float AIM_POINT_RAISE_PX    = 0.5f;   // 上抬的固定像素（正值 = 向上）
    static constexpr float TRACK_RADIUS_RATIO  = 0.8f;    // 跟靶重锁半径 = 框宽 * 该系数
    static constexpr float TRACK_RANGE_MIN     = 50.0f;   // TrackAimRange 下限
    static constexpr float TRACK_RANGE_SCALE   = 1.5f;    // TrackAimRange 期望半径 = max(W,H)*该系数
    static constexpr float TRACK_RANGE_LERP    = 0.2f;    // TrackAimRange 每帧收敛比例
    static constexpr float RANGE_LERP          = 0.1f;    // RecoverAimRange 每帧收敛比例

    // ---- 控制器 ----
    // ★ PID_TYPE=1（config.ini 实际值）→ RecoveredAdvancedController（aim_math.cpp 0x1801746d0）。
    //   config.h 默认是 0，本工程先前抄了 0，于是把移植好的高级控制器整个变成了死代码 ——
    //   实际跑的是 RecoveredPidController（aim_math.cpp 0x180008500），而它在这里等于纯比例控制：
    //   output = kp*误差 后直接取整发出，**没有任何输出滤波**，检测框的逐帧像素级噪声
    //   原封不动变成鼠标位移，这就是抖的根因。
    //   高级控制器内部有 5 级滤波（导数卡尔曼 / 导数低通 / 积分卡尔曼 / 自适应输出低通 / atan2 软饱和）。
    static constexpr int   PID_TYPE            = 1;
    // config.ini 实际增益（配 PIDType=1 用）。config.h 默认的 0.8/0.66664/0/0/0.0003 是给
    // RecoveredPidController 用的另一套值，两者差两个数量级，不能混用。
    static constexpr float PID_XP              = 75.0f;    // "XP"（config.ini: 75）
    static constexpr float PID_XI              = 50.0f;    // "Xi"（config.ini: 50）
    static constexpr float PID_XD              = 57.0f;    // "Xd"（config.ini: 57）
    static constexpr float PID_YP              = 50.0f;    // "YP"（config.ini: 50）
    static constexpr float PID_YI              = 30.0f;    // "Yi"（config.ini: 30）
    static constexpr float PID_YD              = 20.0f;    // "Yd"（config.ini: 20）
    // "PidOutputLimit"：原版 10.0f（config.ini 未覆盖，保持 config.h 默认）。
    // ★ 注意它**只对 PID_TYPE==0 生效**（SetOutputLimit 只在那个分支被调用）。
    //   现在 PID_TYPE=1，这个值不再参与运算，留着只是为了让 PID_TYPE 切回 0 时行为可复现。
    static constexpr float PID_OUTPUT_LIMIT    = 10.0f;

    // ---- 控制器（PIDType!=0：RecoveredAdvancedController，0x1801746d0）----
    static constexpr double ADV_BLEND_X        = 20.0;     // "AdvancedBlendX"
    static constexpr double ADV_BLEND_Y        = 5.0;      // "AdvancedBlendY"


    // ---- 输出整形 ----
    static constexpr int   MAX_MOUSE_DELTA     = 100;      // "MaxMouseDelta"（config.h: 100）
    static constexpr float REVERSE_DAMPING     = 0.1f;     // "ReverseDamping"（config.h: 0.1f）

    // ★ 输出增益 —— 本工程特有的补偿项，原版没有。
    //
    // 为什么需要：高级控制器（PID_TYPE=1）每帧输出被五级滤波压得很软 —— 正是它不抖的原因，
    // 但有效增益也跟着被压掉（小误差段约为 RecoveredPidController 的 1/4）。
    // 原版是靠 240 fps 的迭代次数把这个小步长堆成速度的；本机主循环是
    // 「截屏→推理→瞄准」串行，实测只有 ~80 fps，迭代次数只有原版标定值的 1/3。
    // 「每帧输出变小」×「每秒帧数变少」两个衰减相乘，就表现为"移动太慢"。
    //
    // 取值思路：把本机帧率补回原版的标定帧率 → gain ≈ 240 / 实测帧率。
    //   80 fps → 3.0    120 fps → 2.0    60 fps → 4.0
    // ★ 代价：它放大的是控制器**已经滤过**的信号，所以不会把检测噪声原样放进来
    //   （这正是它和"换回 PID_TYPE=0"的本质区别）。但靠近目标时的余留抖动也会等比放大，
    //   如果贴脸时出现 ±1~2px 的高频晃动，就往下调：3.0 → 2.0 → 1.5。
    // ★ 帧率变了要重算。若之后把推理加速了（换 EP / 换小模型）帧率上去了，记得同步调小。
    static constexpr float OUTPUT_GAIN         = 3.0f;

    // ---- 瞄点平滑 / 死区 / 抖动 ----
    static constexpr float SMOOTH_PREV_WEIGHT  = 0.3f;     // aim.cpp:430-431: smoothed*0.3 + target*0.7
    static constexpr float SMOOTH_NEW_WEIGHT   = 0.7f;
    static constexpr float DEAD_ZONE_SQ        = 4.0f;     // aim.cpp:440: dx²+dy² < 4.0f
    static constexpr bool  JITTER_ENABLED      = true;     // 每次重新获取目标生成一次随机瞄点偏移

    // ---- 目标确认：对齐原版 = 不确认 ----
    // 原版 aim.cpp:396-401 是「没目标或没按住 AimKey 就立即 ResetAimTracking」，没有任何确认期，
    // 也不给掉帧宽限。这两项是本工程自加的，会让瞄准状态机多一层滞后 → 设 0 即还原原版行为
    // （CONFIRM_MS=0 时确认判定恒通过；LOST_GRACE_MS=0 时首次丢失的下一帧就复位）。
    static constexpr int   CONFIRM_MS          = 0;
    static constexpr int   LOST_GRACE_MS       = 0;

    // ---- 动态后坐力补偿（"DynRecoil*"）：config.ini 实际值 ----
    static constexpr bool  DYN_RECOIL_ACTIVE   = false;   // "DynRecoilActive"=0
    static constexpr float DYN_RECOIL_START    = 0.1f;    // "DynRecoilStart"=0.1
    static constexpr float DYN_RECOIL_END      = 0.05f;   // "DynRecoilEnd"=0.05
    static constexpr int   DYN_RECOIL_TIME_MS  = 0;       // "DynRecoilTime"=0
};

// -------------------- 统一配置（与 first_all.py TriggerConfig 一致）--------------------
struct UnifiedConfig {
    const wchar_t* model_path = L"wa-v8-256.onnx";
    static constexpr float CONFIDENCE_THRESHOLD = 0.4f;

    // ★ 捕获尺寸对齐原版：原版 aim.cpp / capture.cpp 两边都用
    //   GetModelInputCaptureSize()，也就是**模型输入宽度**，整个过程不缩放。
    //   本工程先前的 640 是 first_all.py 的取值，会先截 640 再缩到模型尺寸（丢细节+换 FOV）。
    static constexpr int AIM_CAPTURE_SIZE = 256;      // = 模型 wa-v8-256.onnx 的输入宽
    static constexpr int TRIGGER_CAPTURE_SIZE = 640;  // 原版两种模式同一个尺寸

    // 自瞄参数（瞄点/控制器/限幅等见 AimControlConfig）
    // 注意：原版 aim.cpp 的瞄准循环没有任何"移动间隔"闸门（aim.cpp:445-447 每轮直接发），
    // 所以这里不设 MOVE_INTERVAL —— 移动频率只由主循环速度决定。
    // ★ 原版 yolo_postprocess.cpp 的 ParseYoloV8 直接输出原始框，**不做任何倍率调整**；
    //   下面这些 first_all.py 的倍率全部置 1.0 还原。
    static constexpr float ENEMY_HEAD_SIZE_MULTIPLIER = 1.0f;
    static constexpr bool SMART_CLICK_DETECTION = false;  // 关闭：AIM 模式始终自动开枪，不检测鼠标按下状态

    // ★ 抑制闸门 —— 本工程特有，原版 aim.cpp 没有。
    //   BLOCK_AIM_ON_LMB      ：AIM 模式下**左键一按住**（= 玩家自己在开枪）就停自瞄。
    //     实现方式是把它反相后喂给 aim_ctrl_ 原有的 aim_key_down 入参，复用原版
    //     "没按住瞄准键 → 立即 ResetAimTracking、本帧不动"那条分支，所以不算新增控制逻辑。
    //     result.aiming 恒为 false ⇒ AIM 自动开枪（AimFireTry）也一并停掉。
    //   BLOCK_TRIGGER_ON_WASD ：TRIGGER 模式下 W/A/S/D 任一键按住 → 视为未命中判定框：
    //     长按（interval<0）的立刻抬键；单点的当前 dwell 走完后也不再发起新的按下。
    //     目的：走动时人物晃到框里不再乱开枪。
    // ★ BLOCK_AIM_ON_LMB 已关闭：开枪（按住左键）时自瞄继续工作，不再被抑制。
    //   下面那段说明保留备查，置回 true 即恢复"按住左键停自瞄"的旧行为。
    static constexpr bool BLOCK_AIM_ON_LMB      = false;
    static constexpr bool BLOCK_TRIGGER_ON_WASD = true;
    // ★ 关闭几何补头：对齐 config.ini 的 target_class=0 后，选中的就是身体框本身，
    //   AIM_POINT_RATIO=0.13 直接在身体框内取头部区域 —— 原版就是这么打头的，
    //   几何补头（class 1）整套在这里不再参与（函数保留，切回 true 即可复用）。
    static constexpr bool USE_GEOMETRIC_HEAD = false;
    static constexpr float GEOMETRIC_HEAD_CONFIDENCE_THRESHOLD = 0.4f;
    // ---- 几何补头参数（USE_GEOMETRIC_HEAD=false 时不生效，保留备查）----
    static constexpr float HEAD_WIDTH_RATIO = 0.6f;
    static constexpr float HEAD_HEIGHT_RATIO = 0.6f;
    static constexpr float HEAD_OFFSET_Y = -0.42f;
    static constexpr float MIN_BODY_SIZE = 0.0f;

    // 扳机参数（对齐 config.ini 实际值）
    // ★ 判定已改为照搬 FinalTriggerBot_bsr.cpp：红点(CheckRedDotAtCenter) && 准星入框
    //   (CheckTriggerTarget)。所以下面这个 TRIGGER_RANGE **不再参与扳机判定** —— 它和
    //   DetectionInsideTriggerBox 一起成了 aim.cpp 移植的历史遗留（函数原样保留备查）。
    //   改回旧行为：把 ProcessTrigger 里的 inside 换成那次提交前的写法即可。
    static constexpr float TRIGGER_RANGE      = 0.6f;   // "TriggerRange"（config.ini: 0.6；config.h 默认 0.1）—— 目前不生效
    static constexpr int   TRIGGER_INTERVAL   = 200;    // "TriggerInterval" ms（config.ini: 200；config.h 默认 150）
                                                        // >=0：隔 TriggerInterval 点一次；
                                                        // <0 ：按住不放（长按）
    static constexpr int   TRIGGER_DWELL_MIN  = 30;     // aim.cpp:268 按下保持 30 + rand()%20 ms
    static constexpr int   TRIGGER_DWELL_RAND = 20;
    static constexpr int   TRIGGER_HOLD_POLL  = 1;      // aim.cpp:282 工作线程轮询间隔 ms

    // ---- TRIGGER 模式自瞄点 ----
    // 瞄点 = 检测框中心再**向上**抬「框高 × 该比例」。中心位于框高 50% 处，
    // 抬 0.30 → 瞄点落在 y1 + 20% 框高（上半身/头部区域）。
    // 只作用于 TRIGGER 模式的自瞄移动，不影响开火判定（仍是准星入框 + 红点）。
    // 想回正中心就设 0.0f；< 0.5 时瞄点始终留在框内。
    static constexpr float TRIGGER_AIM_RAISE_RATIO = 0.30f;

    // ---- AIM 模式自动开枪 ----
    // 准星贴合瞄点（距离 ≤ √AIM_FIRE_RADIUS_SQ）才按下左键，dwell 非阻塞（同 ProcessTrigger）。
    // 按下 → dwell → 抬键 → 抬键后再等 interval 才允许下一发。
    //
    // ★ 按**目标框宽度**分两档（框大小 ≈ 距离：小框 = 远，大框 = 近）：
    //     框宽 <  AIM_FIRE_BOX_THRESHOLD → 点射：短按一下 + 随机长间隔（不规律点射）
    //     框宽 >= AIM_FIRE_BOX_THRESHOLD → 按住：长按 + 固定间隔（原行为，不规律按住射击）
    //   挑的是 DetectionBoxWidth（框宽），和 SelectTrackedTargetIndex 里当"框大小"用的
    //   是同一个量，量纲一致。想改用框高或 max(宽,高) 就换掉 AimFireIsSmallBox 里那一个表达式。
    static constexpr bool  AIM_AUTO_FIRE          = false;   // 总开关
    static constexpr float AIM_FIRE_BOX_THRESHOLD = 80.0f;  // 分档阈值（像素，框宽）

    // 大框档（近）：保持原行为 —— 长按 150~200ms，抬键后固定等 150ms。
    static constexpr int  AIM_FIRE_DWELL_MIN  = 150;    // 按下保持下限 ms
    static constexpr int  AIM_FIRE_DWELL_RAND = 51;     // + rand()%51 → 150~200ms（含端点）
    static constexpr int  AIM_FIRE_INTERVAL   = 150;    // 抬键 → 下一次按下的间隔 ms

    // 小框档（远）：短按一下就抬（≈单发），间隔随机化 —— 这才是"不规律点射"。
    static constexpr int  AIM_FIRE_SMALL_DWELL_MIN     = 8;    // 短按下限 ms
    static constexpr int  AIM_FIRE_SMALL_DWELL_RAND    = 13;   // + rand()%13 → 8~20ms
    static constexpr int  AIM_FIRE_SMALL_INTERVAL_MIN  = 60;   // 抬键→下次按下的间隔下限 ms
    static constexpr int  AIM_FIRE_SMALL_INTERVAL_RAND = 121;  // + rand()%121 → 60~180ms（不规律）

    // ★ 开火"贴合"判定半径（像素²）。准星(屏幕中心)到平滑后瞄点的距离 ≤ √该值 即视为贴合、可开火。
    //   与 AimControlConfig::DEAD_ZONE_SQ（瞄准死区，来自 aim.cpp 移植算法）**解耦**：
    //   改那个会动瞄准手感，改这个只放宽开火宽容度。调大 = 更容易触发开枪。
    //   参考：25≈5px（偏严） 36≈6px（旧默认） 49≈7px（当前） 64≈8px 100≈10px（试过，太空枪） 225≈15px（几乎贴框即开）
    //   10px 试下来"太容易开枪"，收到 7px：比原默认略松（瞄点比原来偏上，留一点余量），
    //   又不会没贴上去就开。仍太空枪 → 36；反过来嫌不开枪 → 64。
    static constexpr float AIM_FIRE_RADIUS_SQ = 36.0f;

    static constexpr float ENEMY_HEIGHT_REDUCTION = 1.0f;
    static constexpr float ENEMY_HEAD_BOX_MULTIPLIER = 1.3f;

    // 性能
    // config.ini 实际是 "TargetFPS"=240（config.h 默认 0）。aim.cpp:349 只在 >0 时限速。
    // 原版捕获/推理线程被节流在 240fps，瞄准线程与检测帧 1:1 → 每步位移极小、看起来连续。
    // 注意本工程是「截屏→推理→瞄准」同线程，若推理本身慢于 4.17ms 这里不会成为瓶颈。
    static constexpr int FPS_LIMIT = 0;
    static constexpr bool USE_GPU = true;
    static constexpr bool USE_TENSORRT = false;   // 关闭 TensorRT，CUDA EP 稳定

    // 热键
    static constexpr int TOGGLE_KEY = VK_F5;
    static constexpr int MODE_SWITCH_KEY = 0x30;  // '0'
    static constexpr int EXIT_KEY = VK_END;
    static constexpr int DEBUG_TOGGLE_KEY = 0x39; // '9'
    static constexpr int AIM_ACTIVATE_KEY = VK_SHIFT;

    // 调试
    static constexpr bool SHOW_DEBUG_INITIALLY = false;
    static constexpr int DEBUG_WINDOW_SIZE = 640;

    // 类别
    static constexpr int ENEMY_CLASS_ID = 0;
    static constexpr int ENEMY_HEAD_CLASS_ID = 1;

    // ★ 选靶类别 — 对齐 config.ini 的 "target_class"=0。
    //   原版选的就是身体框（class 0），再用 AIM_POINT_RATIO=0.13 在框内取头部区域，
    //   完全不依赖头检测。本工程先前选 class 1，才被迫搞出几何补头那套。
    static constexpr int TARGET_CLASS_ID = ENEMY_CLASS_ID;

    // NMS 阈值 — 原版 yolo.cpp:531 用 ClassAwareNms(out, DebugNmsThreshold())，
    // 而 DebugNmsThreshold 的来源 debug_telemetry.h:52 默认 0.5f。
    static constexpr float NMS_IOU_THRESHOLD = 0.5f;

};

// -------------------- 检测结果 --------------------
struct Detection {
    int class_id{};
    float confidence{};
    float bbox[4]{};   // [x1, y1, x2, y2]
    float center[2]{}; // [cx, cy]
};

// -------------------- 工具函数 --------------------
template <class T>
static void SafeRelease(T** ppT) {
    if (*ppT) {
        (*ppT)->Release();
        *ppT = nullptr;
    }
}

static void SetDpiAwareness() {
    HMODULE shcore = LoadLibraryW(L"shcore.dll");
    if (shcore) {
        typedef HRESULT(WINAPI* SetProcessDpiAwareness_t)(int);
        auto pSet = (SetProcessDpiAwareness_t)GetProcAddress(shcore, "SetProcessDpiAwareness");
        if (pSet) pSet(2);  // PROCESS_PER_MONITOR_DPI_AWARE
        FreeLibrary(shcore);
        return;
    }
    SetProcessDPIAware();
}

// -------------------- GDI+ 屏幕数字指示器（同 first_all.py ModeIndicator）--------------------
class ModeOverlay {
public:
    ModeOverlay() {
        // 初始化 GDI+
        Gdiplus::GdiplusStartupInput gdiplusStartupInput;
        Gdiplus::GdiplusStartup(&gdiplusToken_, &gdiplusStartupInput, nullptr);

        // 注册窗口类
        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(WNDCLASSEXW);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = ModeOverlay::WndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"ModeOverlayClass";
        RegisterClassExW(&wc);

        hwnd_ = CreateWindowExW(
            WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            L"ModeOverlayClass", L"",
            WS_POPUP,
            2, 2, 48, 48,
            nullptr, nullptr, GetModuleHandleW(nullptr), this
        );

        // 创建用于 UpdateLayeredWindow 的 DC 和位图
        HDC hdcScreen = GetDC(nullptr);
        hdcMem_ = CreateCompatibleDC(hdcScreen);
        hBitmap_ = CreateCompatibleBitmap(hdcScreen, 48, 48);
        ReleaseDC(nullptr, hdcScreen);
        SelectObject(hdcMem_, hBitmap_);

        // 设置初始模式
        UpdateDisplay(BotMode::AIM);
    }

    ~ModeOverlay() {
        if (hBitmap_) DeleteObject(hBitmap_);
        if (hdcMem_) DeleteDC(hdcMem_);
        if (hwnd_) DestroyWindow(hwnd_);
        Gdiplus::GdiplusShutdown(gdiplusToken_);
    }

    void SetMode(BotMode mode) {
        if (mode_ == mode) return;
        mode_ = mode;
        UpdateDisplay(mode);
    }

private:
    void UpdateDisplay(BotMode mode) {
        mode_ = mode;

        // NORMAL 模式：完全隐藏指示器
        if (mode == BotMode::NORMAL) {
            ShowWindow(hwnd_, SW_HIDE);
            return;
        }

        // AIM / TRIGGER 模式：显示窗口
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);

        const wchar_t* text = (mode == BotMode::AIM) ? L"1" : L"0";
        Gdiplus::Color fg = (mode == BotMode::AIM)
            ? Gdiplus::Color(255, 0, 255, 100)   // 绿色
            : Gdiplus::Color(255, 100, 200, 255); // 蓝色
        Gdiplus::Color shadow(200, 0, 0, 0);       // 黑色阴影

        Gdiplus::Graphics g(hdcMem_);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);

        Gdiplus::Font font(L"Consolas", 28, Gdiplus::FontStyleBold);
        Gdiplus::RectF rc(0.f, 0.f, 48.f, 48.f);
        Gdiplus::StringFormat fmt;
        fmt.SetAlignment(Gdiplus::StringAlignmentCenter);
        fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);

        // 阴影（8 方向描边）
        for (int ox = -1; ox <= 1; ++ox) {
            for (int oy = -1; oy <= 1; ++oy) {
                if (ox == 0 && oy == 0) continue;
                Gdiplus::RectF rcOff(rc.X + ox, rc.Y + oy, rc.Width, rc.Height);
                Gdiplus::SolidBrush brShadow(shadow);
                g.DrawString(text, -1, &font, rcOff, &fmt, &brShadow);
            }
        }

        // 前景
        Gdiplus::SolidBrush brFg(fg);
        g.DrawString(text, -1, &font, rc, &fmt, &brFg);

        // 更新分层窗口（每像素 alpha）
        POINT ptSrc = {0, 0};
        SIZE szWnd = {48, 48};
        BLENDFUNCTION blend = {};
        blend.BlendOp = AC_SRC_OVER;
        blend.BlendFlags = 0;
        blend.SourceConstantAlpha = 255;
        blend.AlphaFormat = AC_SRC_ALPHA;

        // 获取位图内容
        BITMAPINFO bmi = {};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = 48;
        bmi.bmiHeader.biHeight = -48; // top-down
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        std::vector<BYTE> pixels(48 * 48 * 4);
        GetDIBits(hdcMem_, hBitmap_, 0, 48, pixels.data(), &bmi, DIB_RGB_COLORS);

        // 为每个像素设置 alpha（非黑色像素为不透明）
        for (int i = 0; i < 48 * 48; ++i) {
            BYTE b = pixels[i * 4];
            BYTE g_val = pixels[i * 4 + 1];
            BYTE r = pixels[i * 4 + 2];
            BYTE a = (r == 0 && g_val == 0 && b == 0) ? 0 : 255;
            pixels[i * 4 + 3] = a;
        }

        HDC hdcScreen = GetDC(nullptr);
        UpdateLayeredWindow(hwnd_, hdcScreen, nullptr, &szWnd,
                           hdcMem_, &ptSrc, 0, &blend, ULW_ALPHA);
        ReleaseDC(nullptr, hdcScreen);
    }

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        case WM_NCHITTEST:
            return HTTRANSPARENT; // 点击穿透
        }
        return DefWindowProc(hwnd, msg, wp, lp);
    }

    HWND hwnd_ = nullptr;
    HDC hdcMem_ = nullptr;
    HBITMAP hBitmap_ = nullptr;
    ULONG_PTR gdiplusToken_ = 0;
    BotMode mode_ = BotMode::AIM;
};

// -------------------- DXGI 居中截屏 --------------------
class ScreenCapturer {
public:
    ScreenCapturer() = default;

    void Initialize(int crop_w, int crop_h) {
        Cleanup();

        crop_size_w_ = crop_w;
        crop_size_h_ = crop_h;

        HRESULT hr = CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)&pFactory_);
        if (FAILED(hr)) throw std::runtime_error("CreateDXGIFactory1 failed");
        if (FAILED(pFactory_->EnumAdapters1(0, &pAdapter_))) throw std::runtime_error("EnumAdapters1 failed");
        if (FAILED(pAdapter_->EnumOutputs(0, &pOutput_))) throw std::runtime_error("EnumOutputs failed");

        DXGI_OUTPUT_DESC outputDesc{};
        pOutput_->GetDesc(&outputDesc);
        screen_w_ = outputDesc.DesktopCoordinates.right - outputDesc.DesktopCoordinates.left;
        screen_h_ = outputDesc.DesktopCoordinates.bottom - outputDesc.DesktopCoordinates.top;

        if (FAILED(D3D11CreateDevice(pAdapter_, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0,
                                     D3D11_SDK_VERSION, &pDevice_, nullptr, &pContext_)))
            throw std::runtime_error("D3D11CreateDevice failed");
        if (FAILED(pOutput_->QueryInterface(__uuidof(IDXGIOutput1), (void**)&pOutput1_)))
            throw std::runtime_error("IDXGIOutput1 failed");
        if (FAILED(pOutput1_->DuplicateOutput(pDevice_, &pDuplicator_)))
            throw std::runtime_error("DuplicateOutput failed");

        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = (UINT)crop_w;
        desc.Height = (UINT)crop_h;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

        if (FAILED(pDevice_->CreateTexture2D(&desc, nullptr, &pStaging_)))
            throw std::runtime_error("CreateTexture2D staging failed");

        if (screen_w_ < crop_w || screen_h_ < crop_h)
            throw std::runtime_error("Screen smaller than crop");
    }

    ~ScreenCapturer() { Cleanup(); }

    ScreenCapturer(const ScreenCapturer&) = delete;
    ScreenCapturer& operator=(const ScreenCapturer&) = delete;

    cv::Rect GetCenterCropRegion() const {
        int cx = (screen_w_ - crop_size_w_) / 2;
        int cy = (screen_h_ - crop_size_h_) / 2;
        return cv::Rect(cx, cy, crop_size_w_, crop_size_h_);
    }

    bool CaptureFrame(cv::Mat& frame, const cv::Rect& crop_region) {
        IDXGIResource* pDesktopResource = nullptr;
        DXGI_OUTDUPL_FRAME_INFO frameInfo{};
        HRESULT hr = pDuplicator_->AcquireNextFrame(16, &frameInfo, &pDesktopResource);

        if (hr == DXGI_ERROR_WAIT_TIMEOUT) return false;
        if (FAILED(hr)) {
            if (pDuplicator_) pDuplicator_->ReleaseFrame();
            return false;
        }

        ID3D11Texture2D* pAcquiredDesktopImage = nullptr;
        hr = pDesktopResource->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&pAcquiredDesktopImage);
        SafeRelease(&pDesktopResource);
        if (FAILED(hr)) {
            if (pDuplicator_) pDuplicator_->ReleaseFrame();
            return false;
        }

        D3D11_BOX sourceRegion{};
        sourceRegion.left = (UINT)crop_region.x;
        sourceRegion.right = (UINT)(crop_region.x + crop_region.width);
        sourceRegion.top = (UINT)crop_region.y;
        sourceRegion.bottom = (UINT)(crop_region.y + crop_region.height);
        sourceRegion.front = 0;
        sourceRegion.back = 1;

        pContext_->CopySubresourceRegion(pStaging_, 0, 0, 0, 0, pAcquiredDesktopImage, 0, &sourceRegion);

        D3D11_MAPPED_SUBRESOURCE mappedResource{};
        hr = pContext_->Map(pStaging_, 0, D3D11_MAP_READ, 0, &mappedResource);
        if (FAILED(hr)) {
            SafeRelease(&pAcquiredDesktopImage);
            if (pDuplicator_) pDuplicator_->ReleaseFrame();
            return false;
        }

        cv::Mat bgra(crop_region.height, crop_region.width, CV_8UC4, mappedResource.pData, (int)mappedResource.RowPitch);
        cv::cvtColor(bgra, frame, cv::COLOR_BGRA2BGR);

        pContext_->Unmap(pStaging_, 0);
        SafeRelease(&pAcquiredDesktopImage);
        if (pDuplicator_) pDuplicator_->ReleaseFrame();
        return true;
    }

    int GetScreenWidth() const { return screen_w_; }
    int GetScreenHeight() const { return screen_h_; }
    int GetCropWidth() const { return crop_size_w_; }
    int GetCropHeight() const { return crop_size_h_; }

    void Resize(int new_crop_w, int new_crop_h) {
        Initialize(new_crop_w, new_crop_h);
    }

private:
    void Cleanup() {
        SafeRelease(&pStaging_);
        SafeRelease(&pDuplicator_);
        SafeRelease(&pOutput1_);
        SafeRelease(&pOutput_);
        SafeRelease(&pAdapter_);
        SafeRelease(&pFactory_);
        SafeRelease(&pContext_);
        SafeRelease(&pDevice_);
    }

    ID3D11Texture2D* pStaging_ = nullptr;
    IDXGIFactory1* pFactory_ = nullptr;
    IDXGIAdapter1* pAdapter_ = nullptr;
    IDXGIOutput* pOutput_ = nullptr;
    IDXGIOutput1* pOutput1_ = nullptr;
    ID3D11Device* pDevice_ = nullptr;
    ID3D11DeviceContext* pContext_ = nullptr;
    IDXGIOutputDuplication* pDuplicator_ = nullptr;
    int screen_w_ = 0, screen_h_ = 0;
    int crop_size_w_ = 0, crop_size_h_ = 0;
};

// -------------------- 鼠标控制器 (wyhkm.dll) --------------------
class TriggerMouseController {
public:
    TriggerMouseController()
        : hDll_(LoadLibraryW(L"F:\\mouse\\wyhkm.dll")) {
        if (!hDll_) throw std::runtime_error("wyhkm.dll not found (F:\\mouse\\wyhkm.dll)");

        // 获取函数指针
        auto pGetVersion      = (pHKMGetVersion)     GetProcAddress(hDll_, "HKMGetVersion");
        auto pSearchDevice    = (pHKMSearchDevice)    GetProcAddress(hDll_, "HKMSearchDevice");
        auto pOpen            = (pHKMOpen)            GetProcAddress(hDll_, "HKMOpen");
        auto pClose           = (pHKMClose)           GetProcAddress(hDll_, "HKMClose");
        auto pGetError        = (pHKMGetError)        GetProcAddress(hDll_, "HKMGetError");
        pSetMode_    = (pHKMSetMode)    GetProcAddress(hDll_, "HKMSetMode");
        auto pSetSpeed = (pHKMSetMouseSpeed) GetProcAddress(hDll_, "HKMSetMouseSpeed");

        pMoveR_        = (pHKMMoveR)        GetProcAddress(hDll_, "HKMMoveR");
        pMoveR2_       = (pHKMMoveR2)       GetProcAddress(hDll_, "HKMMoveR2");
        pMoveRP_       = (pHKMMoveRP)       GetProcAddress(hDll_, "HKMMoveRP");
        pLeftClick_    = (pHKMLeftClick)    GetProcAddress(hDll_, "HKMLeftClick");
        pLeftDown_     = (pHKMLeftDown)     GetProcAddress(hDll_, "HKMLeftDown");
        pLeftUp_       = (pHKMLeftUp)       GetProcAddress(hDll_, "HKMLeftUp");
        pReleaseMouse_ = (pHKMReleaseMouse) GetProcAddress(hDll_, "HKMReleaseMouse");
        pClose_        = pClose;

        if (!pOpen || !pClose || (!pMoveR_ && !pMoveR2_ && !pMoveRP_) || !pLeftClick_ ||
            !pSearchDevice || !pGetVersion) {
            FreeLibrary(hDll_); hDll_ = nullptr;
            throw std::runtime_error("wyhkm.dll exports missing");
        }

        // 版本
        DWORD ver = pGetVersion();
        std::cout << "[*] HKM 驱动版本: " << (ver >> 24) << "."
                  << ((ver >> 16) & 0xFF) << "." << (ver & 0xFFFF) << "\n";

        // ---- 搜索设备 ----
        // 对齐原版 mouse.cpp:189-197 SearchHkmDevice：VID/PID 全部忽略（65536 = UD_IGNOREINT），
        // 按类型序 {KM, ALL, MOUSE, KEY} 依次试。原版 config.ini 也是 WY_VID/WY_PID=65536。
        // 本工程先前硬编码 0x046D/0xC084（罗技），与原版不符；保留到最后作兜底以防找不到。
        DWORD dev_id = HKM_FAIL;
        {
            static const DWORD kIgnore = 65536;                  // UD_IGNOREINT
            static const DWORD kTypes[] = {HDT_KM, HDT_ALL, HDT_MOUSE, HDT_KEY};
            for (DWORD type : kTypes) {
                dev_id = pSearchDevice(kIgnore, kIgnore, type);
                if (dev_id != HKM_FAIL) break;
            }
        }
        if (dev_id == HKM_FAIL) dev_id = pSearchDevice(0x046D, 0xC084, HDT_MOUSE);
        if (dev_id == HKM_FAIL) dev_id = pSearchDevice(0, 0, HDT_ALL);
        if (dev_id == HKM_FAIL)
            throw std::runtime_error("未找到 HKM 设备");
        std::cout << "    设备 ID: " << dev_id << "\n";

        // ---- 打开 ----
        // ★ DPIM_DISABLE(3)，对齐原版 mouse.cpp:298 g_HKMOpen(id, 3)。
        //   本工程先前用 DPIM_CURRENT(4)，驱动会按当前 DPI 再缩放一次相对位移 ——
        //   等于给 PID 输出偷偷乘了一个增益，与原始调参前提不符。
        hHandle_ = pOpen(dev_id, DPIM_DISABLE);
        if (!hHandle_) {
            DWORD err = pGetError(nullptr);
            std::ostringstream oss;
            oss << "打开设备失败: 0x" << std::hex << err;
            throw std::runtime_error(oss.str());
        }

        // ---- 配置 ----
        // ★ 原版 mouse.cpp 只调 HKMSetMode 这一个配置接口，**从不调**
        //   HKMSetMouseSpeed / HKMSetMouseInterval / HKMSetMouseMoveTimeout —— 全走驱动默认值。
        //   本工程先前额外设了 speed=10、interval=(1,5)、timeout=50：
        //     · interval(1,5) 是"每微步之间随机 1~5ms"，本身就是个抖动源；
        //     · speed/timeout 改变了单次调用的阻塞时长，和原版节奏不一致。
        //   已全部删除，还原为驱动默认。
        //   QUICK 模式保留（原版 mouse.cpp:307-312 也是无条件设 HDEMI_MOVE/HDEMM_QUICK）。
        //   注意：模式只在构造器里设一次；ReleaseMouse() 里绝不能再改。
        pSetMode_(hHandle_, HDEMI_MOVE, HDEMM_QUICK);

        // ★ 唯一保留的偏离项：把 speed 档位设回 10（原版不调这个接口）。
        //   理由：HKMMoveR 是阻塞调用，档位决定"一次移动要花多久才返回"。本工程移动走
        //   latest-wins 异步线程，单次调用变慢 → 中间意图被丢弃 → 实际发出去的位移变少
        //   → 表现为整体移动变慢。（原版是同步调用，同样会被拖慢，只是它上限被 240fps 卡着。）
        //   这是**设备侧幅度/耗时**的调整，不改变控制器算出来的轨迹形状，所以不会把抖动带回来。
        //   仍然**不设** interval / timeout —— 那个随机的 interval(1,5) 本身就是抖动源。
        if (pSetSpeed) pSetSpeed(hHandle_, 8);

        std::cout << "    设备已配置 — wyhkm.dll "
                  << (pMoveR_ ? "MoveR" : (pMoveR2_ ? "MoveR2" : "MoveRP"))
                  << " + HDEMM_QUICK" << " + DPIM_DISABLE"
                  << " + speed=10" << " + 驱动默认 interval/timeout" << " + LeftClick\n";

        last_move_tp_ = last_click_tp_ = std::chrono::steady_clock::now();
        StartMoveWorker();
    }

    ~TriggerMouseController() {
        StopMoveWorker();                       // 先停移动线程，再关设备句柄
        if (hHandle_ && pClose_) pClose_(hHandle_);
        if (hDll_) FreeLibrary(hDll_);
    }

    bool IsMousePressed() const {
        return (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    }

    bool IsShiftPressed() const {
        return (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    }

    bool IsKeyDown(int vk) const {
        return (GetAsyncKeyState(vk) & 0x8000) != 0;
    }

    // ---- WASD 移动键检测（扳机模式防误触）----
    bool IsWASDAnyDown() const {
        return IsKeyDown(0x57)   // W
            || IsKeyDown(0x41)   // A
            || IsKeyDown(0x53)   // S
            || IsKeyDown(0x44);  // D
    }

    bool ReadyForMove(double move_interval, bool smart_detect) const {
        if (smart_detect && IsMousePressed()) return false;
        return SecondsSince(last_move_tp_) >= move_interval;
    }

    bool ReadyForClick(double click_interval, bool smart_detect) const {
        if (smart_detect && IsMousePressed()) return false;
        return SecondsSince(last_click_tp_) >= click_interval;
    }

    /// 主循环调用：**非阻塞**投递移动意图。
    ///
    /// HKMMoveRP 是同步调用，DLL 内部按 speed/interval 拆步推进，单次可能占用十几毫秒。
    /// 如果在主循环里直接调，截屏→推理→瞄准整条流水线会被它拖住，帧率忽高忽低，
    /// 表现出来就是"一顿一顿"。这里改成投递给独立线程执行：
    ///   · 主循环永远不被 DLL 阻塞，帧节奏稳定；
    ///   · 只保留"最新一帧"的意图（latest-wins），DLL 跟不上时自然丢弃过期位移，
    ///     不会积压出一串滞后指令，准星始终朝最新算出的位置走。
    bool MoveRelative(int dx, int dy) {
        if (dx == 0 && dy == 0) return false;
        {
            std::lock_guard<std::mutex> lk(intent_mtx_);
            pend_dx_ = dx;
            pend_dy_ = dy;
            has_intent_ = true;
        }
        // 节流时间戳在主线程更新，保证 ReadyForMove 的节奏判断确定、不受 DLL 耗时影响
        last_move_tp_ = std::chrono::steady_clock::now();
        return true;
    }

    void StartMoveWorker() {
        if (move_worker_.joinable()) return;
        move_stop_ = false;
        move_worker_ = std::thread([this] { MoveWorkerLoop(); });
    }

    void StopMoveWorker() {
        move_stop_ = true;
        if (move_worker_.joinable()) move_worker_.join();
    }

    /// 清空 DLL 内部积压的移动指令，防止自瞄触发后鼠标持续漂移。
    /// 注意：这里**不要**动移动模式，模式只在构造器里设定一次（HDEMM_QUICK）。
    void ReleaseMouse() {
        std::lock_guard<std::mutex> lk(dll_mtx_);   // 与移动线程互斥，避免并发调用同一句柄
        if (pReleaseMouse_) pReleaseMouse_(hHandle_);
    }

    bool TriggerPostMessageClick(double click_interval) {
        // HKM DLL 左键单击 — 替代 PostMessage
        {
            std::lock_guard<std::mutex> lk(dll_mtx_);
            if (pLeftClick_) pLeftClick_(hHandle_);
        }
        last_click_tp_ = std::chrono::steady_clock::now();
        click_count_++;
        return true;
    }

    // ---- 左键按下/抬起（aim.cpp TriggerWorkerLoop 用的是分开的 Down/Up，不是 Click）----
    void MouseLeftDown() {
        std::lock_guard<std::mutex> lk(dll_mtx_);
        if (pLeftDown_) pLeftDown_(hHandle_);
    }

    void MouseLeftUp() {
        std::lock_guard<std::mutex> lk(dll_mtx_);
        if (pLeftUp_) pLeftUp_(hHandle_);
    }

    int GetClickCount() const { return click_count_; }
    std::chrono::steady_clock::time_point LastMoveTime() const { return last_move_tp_; }

private:
    static double SecondsSince(std::chrono::steady_clock::time_point t0) {
        using namespace std::chrono;
        return duration<double>(steady_clock::now() - t0).count();
    }

    void MoveWorkerLoop() {
        while (!move_stop_) {
            int dx = 0, dy = 0;
            bool has = false;
            {
                std::lock_guard<std::mutex> lk(intent_mtx_);
                if (has_intent_) {
                    dx = pend_dx_; dy = pend_dy_;
                    has_intent_ = false;
                    has = true;
                }
            }
            if (has) {
                {
                    std::lock_guard<std::mutex> lk(dll_mtx_);
                    // ★ 对齐原版 mouse.cpp:343-346：只用 HKMMoveR。
                    //   MoveR2 / MoveRP 仅作 DLL 缺 MoveR 导出时的兜底（原版没有这个兜底）。
                    if (pMoveR_)        pMoveR_(hHandle_, (long)dx, (long)dy);
                    else if (pMoveR2_)  pMoveR2_(hHandle_, dx, dy);
                    else if (pMoveRP_)  pMoveRP_(hHandle_, dx, dy);
                }
                // 统计"实际发出去多少 px/s"，用来判断瓶颈是在步长还是在步频
                move_px_sum_.fetch_add((uint64_t)(std::abs(dx) + std::abs(dy)),
                                       std::memory_order_relaxed);
                move_calls_.fetch_add(1, std::memory_order_relaxed);
            } else {
                std::this_thread::sleep_for(std::chrono::microseconds(300));
            }
        }
    }

    std::atomic<uint64_t> move_px_sum_{0};
    std::atomic<uint64_t> move_calls_{0};

public:
    /// 取走并清零这一秒的移动统计（主循环每秒调一次）
    void TakeMoveStats(uint64_t& px_sum, uint64_t& calls) {
        px_sum = move_px_sum_.exchange(0, std::memory_order_relaxed);
        calls  = move_calls_.exchange(0, std::memory_order_relaxed);
    }

private:
    HMODULE hDll_ = nullptr;
    void*  hHandle_ = nullptr;
    pHKMSetMode     pSetMode_ = nullptr;

    pHKMMoveR       pMoveR_ = nullptr;    // 原版用的就是这个
    pHKMMoveR2      pMoveR2_ = nullptr;   // 兜底
    pHKMMoveRP      pMoveRP_ = nullptr;   // 兜底
    pHKMLeftClick   pLeftClick_ = nullptr;
    pHKMLeftDown    pLeftDown_ = nullptr;
    pHKMLeftUp      pLeftUp_ = nullptr;
    pHKMReleaseMouse pReleaseMouse_ = nullptr;
    pHKMClose       pClose_ = nullptr;
    // ---- 移动线程（把阻塞的 DLL 调用挪出主循环）----
    std::thread       move_worker_;
    std::atomic<bool> move_stop_{false};
    std::mutex        intent_mtx_;      // 保护 pend_dx_/pend_dy_/has_intent_
    std::mutex        dll_mtx_;         // 串行化所有 DLL 调用（移动 vs 释放）
    int               pend_dx_ = 0;
    int               pend_dy_ = 0;
    bool              has_intent_ = false;

    std::chrono::steady_clock::time_point last_move_tp_{};
    std::chrono::steady_clock::time_point last_click_tp_{};
    int click_count_ = 0;
};

// ============================================================================
// 自瞄鼠标移动算法 — 移植自 F:\mouse\aim.cpp + aim_math.h + aim_math.cpp
//
//   RecoveredPidController       ← aim_math.cpp 0x180008500   (PIDType == 0)
//   RecoveredAdvancedController  ← aim_math.cpp 0x1801746d0   (PIDType != 0)
//   RecoverAimRange / TrackAimRange / DampDirectionReversal
//   AimJitterFromUpper24 / SelectTrackedTargetIndex           ← aim_math.cpp
//   AimController                ← aim.cpp RecoveredAimWorkerLoop 的每帧数据流
//
// 本工程的 Detection 用 bbox[]/center[]/class_id，下面用同义访问器读取，
// 保证移植过来的算式与原始实现逐行对应。
// ============================================================================

// -------------------- Detection 同义访问器（bbox[4] ↔ x1/y1/x2/y2）--------------------
static inline float DetectionX1(const Detection& d) { return d.bbox[0]; }
static inline float DetectionY1(const Detection& d) { return d.bbox[1]; }
static inline float DetectionX2(const Detection& d) { return d.bbox[2]; }
static inline float DetectionY2(const Detection& d) { return d.bbox[3]; }
static inline float DetectionBoxWidth(const Detection& d) { return d.bbox[2] - d.bbox[0]; }
static inline float DetectionBoxHeight(const Detection& d) { return d.bbox[3] - d.bbox[1]; }
static inline float DetectionCenterX(const Detection& d) { return (d.bbox[0] + d.bbox[2]) * 0.5f; }
static inline float DetectionCenterY(const Detection& d) { return (d.bbox[1] + d.bbox[3]) * 0.5f; }

// aim_math.cpp: 瞄点 Y = y1 + (y2-y1) * aimbili
static inline float DetectionAimY(const Detection& d, float aim_point_ratio) {
    const float ratio = std::clamp(aim_point_ratio, 0.0f, 1.0f);
    return d.bbox[1] + (d.bbox[3] - d.bbox[1]) * ratio;
}

// -------------------- 标量 PID 控制器（aim_math.cpp 0x180008500，PIDType=0）--------------------
class RecoveredPidController {
public:
    RecoveredPidController(float outputLimit = 10.0f,
                           float deadZone = 0.3f,
                           float integralLimit = 100.0f,
                           float integralActivation = 1.0f,
                           float adaptationRange = 50.0f,
                           float adaptationStep = 0.015f)
        : outputLimit_(outputLimit),
          deadZone_(deadZone),
          integralLimit_(integralLimit),
          integralActivation_(integralActivation),
          adaptationRange_(adaptationRange),
          adaptationStep_(adaptationStep) {}

    void SetGains(float kp, float ki, float kd) { kp_ = kp; ki_ = ki; kd_ = kd; }
    void SetOutputLimit(float outputLimit) { outputLimit_ = std::max(0.0f, outputLimit); }

    void Reset() {
        adaptation_ = 0.0f;
        integral_ = 0.0f;
        previousError_ = 0.0f;
    }

    float Step(float error) {
        // 0x18000850e-0x180008712 的直接翻译。自适应标量只用于门控积分通路，
        // 不参与输出相乘。
        if (deadZone_ > std::fabs(error))
            error = 0.0f;

        float output = error * kp_;
        const double range = static_cast<double>(adaptationRange_);
        const double absError = std::fabs(static_cast<double>(error));
        double adaptive = static_cast<double>(adaptation_);

        if (range > absError) {
            const double change = std::fabs(static_cast<double>(error) -
                                            static_cast<double>(previousError_));
            const double proximity = std::clamp(1.0 - change / (range + range), 0.0, 1.0);
            adaptive = std::min(1.0, adaptive +
                                      static_cast<double>(adaptationStep_) * proximity);
        } else {
            const double decay = (std::tanh(absError / (range + range)) * 0.9 + 0.1) * 0.05;
            adaptive *= 1.0 - decay;
        }

        adaptation_ = std::clamp(static_cast<float>(adaptive), 0.0f, 1.0f);
        if (adaptation_ != 0.0f) {
            integral_ = std::clamp(error + integral_, -integralLimit_, integralLimit_);
            if (std::fabs(integral_) > integralActivation_)
                output += integral_ * ki_;
        }

        output += (error - previousError_) * kd_;
        previousError_ = error;
        return std::clamp(output, -outputLimit_, outputLimit_);
    }

private:
    float kp_ = 0.0f;
    float ki_ = 0.0f;
    float kd_ = 0.0f;
    float outputLimit_ = 10.0f;
    float deadZone_ = 0.3f;
    float integralLimit_ = 100.0f;
    float integralActivation_ = 1.0f;
    float adaptationRange_ = 50.0f;
    float adaptationStep_ = 0.015f;
    float adaptation_ = 0.0f;
    float integral_ = 0.0f;
    float previousError_ = 0.0f;
};

// -------------------- 高级控制器（aim_math.cpp 0x1801746d0，PIDType!=0）--------------------
// 0x308 字节备用控制器的精确数值流。索引对应目标里按 8 字节槽位的状态数组；
// bool/int 标志保留为独立成员，因为它们的存储与未使用的槽位重叠。
class RecoveredAdvancedController {
public:
    RecoveredAdvancedController() {
        // 0x1801742e0 + 0x180174440。只命名 Step 会消费的槽位。
        state_[5] = 0.001;
        state_[17] = 1.0;
        state_[18] = state_[5];
        state_[21] = 1.0;
        state_[22] = 0.5;
        state_[23] = 0.25;
        state_[24] = state_[5];
        state_[28] = 1.0;
        state_[29] = 1.0;

        state_[63] = 1000.0;
        state_[64] = 2.0;
        state_[65] = 1.0;
        state_[75] = 1000.0;
        state_[76] = 2.0;
        state_[77] = 1.0;

        state_[81] = 0.01;
        state_[82] = 0.5;
        state_[85] = 0.01;
        state_[86] = 0.5;
        state_[89] = 0.01;
        state_[90] = 0.5;
        state_[93] = 0.01;
        state_[94] = 0.5;
        Reset();
    }

    void SetAxisParameters(double kp, double ki, double kd, double outputBlend) {
        // 0x1800124cd-0x180012565 刷新这些字段，同时保留控制状态。
        state_[0] = kp;
        state_[1] = ki;
        state_[2] = kd;
        state_[3] = 200.0;
        state_[4] = outputBlend;
        state_[6] = 5000.0;
        state_[7] = 10000.0;
        state_[30] = 200.0;
    }

    void Reset() {
        // 0x180174d00 的直接翻译。配置槽位在 reset 后保留。
        for (int index : {8, 9, 10, 12, 13, 14, 19, 20, 25, 26, 27, 32,
                          83, 84, 87, 88, 91, 92, 95, 96}) {
            state_[index] = 0.0;
        }
        warmupScore_ = 0;
        callCount_ = 0;
        warmed_ = false;
        outputFilterInitialized_ = false;
        derivativeFilterInitialized_ = false;
        state_[66] = state_[67] = 0.0;
        state_[78] = state_[79] = 0.0;
    }

    double Step(double error) {
        // 0x1801746d0 的 Hex-Rays 输出直接翻译，并用保存的 Intel 反汇编校对过。
        double filteredError = error;
        if (state_[11] >= std::fabs(error))
            filteredError = 0.0;

        const float magnitude = static_cast<float>(std::fabs(filteredError));
        if (magnitude < 10.0f)
            warmupScore_ += 4;
        else if (magnitude < 20.0f)
            warmupScore_ += 3;
        else if (magnitude < 40.0f)
            warmupScore_ += 2;
        else
            warmupScore_ += 1;

        if (warmupScore_ > 45 && !warmed_) {
            warmed_ = true;
            warmupScore_ = 0;
        }

        if (std::fabs(filteredError - state_[12]) > 30.0)
            Reset();

        const double predictedDerivative = filteredError - state_[12] + state_[14];
        const double covariance1 = state_[81] + state_[84];
        const double gain1 = covariance1 / (covariance1 + state_[82]);
        state_[84] = (1.0 - gain1) * covariance1;
        const double derivativeEstimate =
            (predictedDerivative - state_[83]) * gain1 + state_[83];
        state_[83] = derivativeEstimate;

        double smoothedDerivative;
        if (derivativeFilterInitialized_) {
            const double previous = state_[78];
            const double alpha = std::min(
                state_[77],
                (std::fabs(derivativeEstimate - previous) * state_[76] + 1.0) * state_[75]);
            smoothedDerivative = (1.0 - alpha) * previous + alpha * derivativeEstimate;
        } else {
            derivativeFilterInitialized_ = true;
            smoothedDerivative = derivativeEstimate;
        }
        state_[78] = smoothedDerivative;
        state_[79] = derivativeEstimate;

        if (warmed_) {
            state_[9] = smoothedDerivative * 0.8 + state_[9] * 0.2;
            if (state_[6] != 0.0) {
                state_[9] = std::atan2(state_[9], state_[7]) *
                            (state_[7] - state_[6] / 10.0);
            }

            const double covariance2 = state_[85] + state_[88];
            const double gain2 = covariance2 / (covariance2 + state_[86]);
            state_[87] = (state_[9] * state_[1] - state_[87]) * gain2 + state_[87];
            state_[88] = (1.0 - gain2) * covariance2;
            state_[10] = state_[87];
        }

        double derivativeTerm = (filteredError - state_[12]) * state_[2];
        double proportionalTerm = filteredError * state_[0];
        double integralTerm = state_[10];
        if (state_[6] != 0.0) {
            const double scaledRange = state_[7] - state_[6];
            proportionalTerm = std::atan2(proportionalTerm, state_[7]) * scaledRange;
            integralTerm = std::atan2(integralTerm, state_[7]) * scaledRange;
            derivativeTerm = std::atan2(derivativeTerm, state_[7]) * scaledRange;
        }

        state_[8] = (integralTerm + proportionalTerm + derivativeTerm) * state_[4] +
                    (1.0 - state_[4]) * state_[8];

        const double covariance3 = state_[89] + state_[92];
        const double gain3 = covariance3 / (covariance3 + state_[90]);
        state_[91] = (state_[8] - state_[91]) * gain3 + state_[91];
        state_[92] = (1.0 - gain3) * covariance3;
        state_[8] = state_[91];
        if (state_[6] != 0.0) {
            state_[8] = std::atan2(state_[8], state_[7]) *
                        (state_[7] - state_[6]);
        }

        const double oldEstimate = state_[19];
        const double delayedEstimate = state_[20];
        state_[20] = oldEstimate;
        const double modelScale = state_[18] * state_[17];
        const double innovation = state_[8] - oldEstimate -
            (modelScale * state_[18] - state_[18]) * delayedEstimate;
        const double inverse = 1.0 / (modelScale * state_[18] + state_[18]);
        const double newEstimate = innovation * inverse * state_[18] + oldEstimate;

        const double delta = state_[25];
        const double priorVelocity = state_[26];
        const double priorAcceleration = state_[27];
        const double newVelocity = priorVelocity * state_[24] - delta * state_[21] + state_[25];
        const double adjustedAcceleration = priorAcceleration - delta * state_[23] * state_[24];
        state_[19] = newEstimate;
        state_[25] = newVelocity;
        state_[27] = adjustedAcceleration;
        state_[26] = (priorAcceleration + state_[32] - delta * state_[22]) *
                         state_[24] +
                     priorVelocity;
        state_[32] = (((newVelocity - newEstimate) * -state_[28]) -
                      newVelocity * state_[29] - adjustedAcceleration) /
                     state_[30];

        const double rawOutput = state_[32];
        double output;
        if (outputFilterInitialized_) {
            const double previous = state_[66];
            const double alpha = std::min(
                state_[65],
                (std::fabs(rawOutput - previous) * state_[64] + 1.0) * state_[63]);
            output = (1.0 - alpha) * previous + alpha * rawOutput;
        } else {
            outputFilterInitialized_ = true;
            output = rawOutput;
        }
        state_[66] = output;
        state_[67] = rawOutput;
        state_[14] = output;
        state_[12] = filteredError;
        state_[13] = predictedDerivative;
        ++callCount_;
        return output;
    }

private:
    double state_[97]{};
    int warmupScore_ = 0;
    int callCount_ = 0;
    bool warmed_ = false;
    bool outputFilterInitialized_ = false;
    bool derivativeFilterInitialized_ = false;
};

// -------------------- aim_math.cpp 自由函数 --------------------
// 锁定半径向配置值收敛
static float RecoverAimRange(float currentRange, float configuredRange) {
    if (currentRange < 0.0f || configuredRange <= currentRange)
        return configuredRange;
    return currentRange + (configuredRange - currentRange) * AimControlConfig::RANGE_LERP;
}

// 锁定半径按当前框尺寸动态跟踪
static float TrackAimRange(float currentRange, float boxWidth, float boxHeight) {
    const float desired = std::max(
        std::max(boxWidth, boxHeight) * AimControlConfig::TRACK_RANGE_SCALE,
        AimControlConfig::TRACK_RANGE_MIN);
    return currentRange + (desired - currentRange) * AimControlConfig::TRACK_RANGE_LERP;
}

// 方向反转阻尼
static int DampDirectionReversal(int output, int previousOutput, float damping,
                                 bool* reversed) {
    const bool changedDirection = (output > 0 && previousOutput < 0) ||
                                  (output < 0 && previousOutput > 0);
    if (reversed)
        *reversed = changedDirection;
    return changedDirection
        ? static_cast<int>(static_cast<float>(output) *
                           std::clamp(damping, 0.0f, 1.0f))
        : output;
}

// MT19937 取高 24 位映射到 [-0.05, 0.05) * extent
static float AimJitterFromUpper24(uint32_t randomValue, float extent) {
    const float unit = static_cast<float>(randomValue >> 8) * 0.000000059604645f;
    return (unit * 0.1f - 0.05f) * extent;
}

// 动态后坐力补偿
static float DynamicRecoilOffset(const Detection& detection,
                                 float recoilStart,
                                 float recoilEnd,
                                 float elapsedMilliseconds,
                                 int recoilDurationMilliseconds) {
    // 0x180012cef-0x180012d2f: t 上限为 1，插值结果乘以所选框高度后加到瞄点 Y。
    float t = 1.0f;
    if (recoilDurationMilliseconds > 0) {
        t = std::min(1.0f, std::max(0.0f, elapsedMilliseconds) /
                                static_cast<float>(recoilDurationMilliseconds));
    }
    const float fraction = recoilStart + (recoilEnd - recoilStart) * t;
    return fraction * DetectionBoxHeight(detection);
}

// aim_math.cpp: DetectionInsideTriggerBox（0x180010ce5-0x180010d7c）
//
// 以瞄点为参照，在「框尺寸 × TriggerRange × 0.5」为半轴的矩形内判定命中：
//   radiusX = max((x2-x1) * TriggerRange * 0.5, 2.0)
//   radiusY = max((y2-y1) * TriggerRange * 0.5, 2.0)
//   |屏幕中心X - 框中心X| <= radiusX  且  |屏幕中心Y - 瞄点Y| <= radiusY
// 注意半轴是**框的比例**而非固定像素，所以框越大容许的偏移越大。
//
// ★ 现已无人调用：TRIGGER 的判定改成 bsr 那套（CheckRedDotAtCenter && CheckTriggerTarget）后，
//   这条路径整条让位。[[maybe_unused]] 是为了不留编译告警，函数本体原样保留备查
//   （切回旧判定只需把 ProcessTrigger 里的 inside 换回这个调用）。
[[maybe_unused]]
static bool DetectionInsideTriggerBox(const Detection& detection,
                                      float screenCenterX,
                                      float screenCenterY,
                                      float aimPointRatio,
                                      float triggerRange) {
    const float radiusX = std::max(DetectionBoxWidth(detection) *
                                       triggerRange * 0.5f,
                                   2.0f);
    const float radiusY = std::max(DetectionBoxHeight(detection) *
                                       triggerRange * 0.5f,
                                   2.0f);
    const float distanceX = std::fabs(screenCenterX - DetectionCenterX(detection));
    const float distanceY = std::fabs(screenCenterY -
                                      DetectionAimY(detection, aimPointRatio));
    return distanceX <= radiusX && distanceY <= radiusY;
}

// 选靶：跟踪中优先复用旧靶（按框宽 0.8 倍半径），否则按锁定半径取离屏幕中心最近的
static int SelectTrackedTargetIndex(const std::vector<Detection>& detections,
                                    int targetClass,
                                    float dynamicAimRange,
                                    float centerX,
                                    float centerY,
                                    bool tracking,
                                    bool aimKeyDown,
                                    float previousAimX,
                                    float previousAimY) {
    if (tracking && aimKeyDown) {
        for (size_t index = 0; index < detections.size(); ++index) {
            const Detection& detection = detections[index];
            if (targetClass >= 0 && detection.class_id != targetClass)
                continue;
            const float dx = DetectionCenterX(detection) - previousAimX;
            const float dy = DetectionCenterY(detection) - previousAimY;
            const float radius = DetectionBoxWidth(detection) *
                                 AimControlConfig::TRACK_RADIUS_RATIO;
            if (dx * dx + dy * dy < radius * radius)
                return static_cast<int>(index);
        }
    }

    int best = -1;
    float bestDistance2 = dynamicAimRange * dynamicAimRange;
    for (size_t index = 0; index < detections.size(); ++index) {
        const Detection& detection = detections[index];
        if (targetClass >= 0 && detection.class_id != targetClass)
            continue;
        const float dx = DetectionCenterX(detection) - centerX;
        const float dy = DetectionCenterY(detection) - centerY;
        const float distance2 = dx * dx + dy * dy;
        if (distance2 < bestDistance2) {
            bestDistance2 = distance2;
            best = static_cast<int>(index);
        }
    }
    return best;
}

// -------------------- 自瞄控制器（aim.cpp: RecoveredAimWorkerLoop 每帧流程）--------------------
class AimController {
public:
    struct Result {
        int move_x = 0;                     // 本帧建议的相对位移（已限幅）
        int move_y = 0;
        const Detection* target = nullptr;  // 本帧选中的原始检测框（未平滑/抖动）
        bool aiming = false;                // 已通过时长确认，本帧真正参与移动
        int confirm_ms = 0;                 // 当前目标的确认已计时毫秒数（调试用）
        float aim_x = 0.0f;                 // 平滑后的实际瞄点（仅 aiming 有效）
        float aim_y = 0.0f;
    };

    AimController()
        : rng_(static_cast<unsigned>(GetTickCount64())) {}

    // 丢失目标时复位跟踪状态（aim.cpp: ResetAimTracking）
    void Reset() { ResetTracking(); }

    // aim_to_box_center：瞄点取检测框中心（再按 TRIGGER_AIM_RAISE_RATIO 上抬），
    //   而不是 AIM 的"框内比例点"（TRIGGER 模式用）。
    // selection_range >= 0：选靶半径改用该值（TRIGGER 传一个极大值 = 只要识别到就选，
    //   无距离上限）；< 0 时沿用 dynamicRange_（AIM 模式）。
    // 两个参数取默认值时，本函数与原实现逐行一致。
    Result Process(const std::vector<Detection>& detections,
                   float center_x, float center_y,
                   bool aim_key_down, bool lmb_down,
                   bool aim_to_box_center = false,
                   float selection_range = -1.0f) {
        Result result;

        // ---- 1. 锁定半径恢复 + 选靶 ----
        // 选靶类别对齐原版 aim.cpp:145 DebugTargetClass(config.targetClass) = config.ini 的 0（身体框）。
        dynamicRange_ = RecoverAimRange(dynamicRange_, AimControlConfig::AIM_RANGE);
        const float selectionRadius = selection_range >= 0.0f ? selection_range
                                                              : dynamicRange_;
        const int index = SelectTrackedTargetIndex(
            detections, UnifiedConfig::TARGET_CLASS_ID,
            selectionRadius, center_x, center_y,
            tracking_, aim_key_down, smoothedX_, smoothedY_);
        const Detection* target = index >= 0 ? &detections[(size_t)index] : nullptr;
        result.target = target;

        const auto now = std::chrono::steady_clock::now();

        if (!target || !aim_key_down) {
            // 短暂掉帧宽限：检测器在 conf 0.4 下对移动目标闪掉一两帧很常见，
            // 每帧都 ResetTracking() 会把 tracking_ 打回 false，导致平滑状态跳变、瞄准一顿一顿。
            // 连续丢失达到 LOST_GRACE_MS 才真正复位，否则只本帧不动、保留跟踪状态。
            if (lostSince_ == std::chrono::steady_clock::time_point{}) {
                lostSince_ = now;                                    // 首次丢失：起算宽限
            } else if (now - lostSince_ >=
                       std::chrono::milliseconds(AimControlConfig::LOST_GRACE_MS)) {
                ResetTracking();
                lostSince_ = now;                                    // 仍在丢失 → 重新起算，不反复复位
            }
            dynamicRange_ = RecoverAimRange(dynamicRange_, AimControlConfig::AIM_RANGE);
            return result;
        }

        // 恢复：宽限期内丢的那段时长不计入确认进度（等价于原来的"闪帧冻结确认计数"），
        // 把确认起点整体后移这段丢失时长即可。
        if (lostSince_ != std::chrono::steady_clock::time_point{}) {
            confirmStart_ += (now - lostSince_);
            lostSince_ = std::chrono::steady_clock::time_point{};
        }

        // ---- 1.5 目标确认：同一目标连续识别 CONFIRM_MS 毫秒后才开始追踪 ----
        // 与"一掉帧就从头计时"的区别：连续丢失 ≤ LOST_GRACE_MS 时走上面的宽限分支，
        // 直接把确认起点冻结住（不推进、也不清零），所以偶发闪帧不会打断确认进度；
        // 只有真正换成另一个目标（超出跟靶半径）才重新计时。
        {
            const float tcx = DetectionCenterX(*target);
            const float tcy = DetectionCenterY(*target);
            bool same_target = false;
            if (candidateValid_) {
                const float rdx = tcx - candidateX_;
                const float rdy = tcy - candidateY_;
                const float radius = DetectionBoxWidth(*target) *
                                     AimControlConfig::TRACK_RADIUS_RATIO;
                same_target = (rdx * rdx + rdy * rdy) < radius * radius;
            }
            candidateX_ = tcx;
            candidateY_ = tcy;
            candidateValid_ = true;

            if (!same_target || confirmStart_ == std::chrono::steady_clock::time_point{})
                confirmStart_ = now;   // 换了目标 → 重新确认

            const auto confirm_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                now - confirmStart_).count();
            result.confirm_ms = static_cast<int>(confirm_ms);
            if (confirm_ms < AimControlConfig::CONFIRM_MS)
                return result;   // 未满 CONFIRM_MS 毫秒 → 本帧不产生移动
        }

        result.aiming = true;

        // ---- 2. 锁定半径按框尺寸跟踪 ----
        const float box_w = DetectionBoxWidth(*target);
        const float box_h = DetectionBoxHeight(*target);
        dynamicRange_ = TrackAimRange(dynamicRange_, box_w, box_h);

        float target_x;
        float target_y;
        if (aim_to_box_center) {
            // TRIGGER 模式：瞄点 = 检测框中心，再按框高上抬 TRIGGER_AIM_RAISE_RATIO（当前 30%）。
            // 不生成抖动，也不碰 jitterReady_/jitterX_/jitterY_ —— 免得污染下一次切回 AIM 时的抖动状态。
            target_x = DetectionCenterX(*target);
            target_y = DetectionCenterY(*target) -
                       DetectionBoxHeight(*target) * UnifiedConfig::TRIGGER_AIM_RAISE_RATIO;
        } else {
            // ---- 3. 随机瞄点抖动：每次重新获取目标只生成一次 ----
            if (!jitterReady_) {
                if (AimControlConfig::JITTER_ENABLED) {
                    jitterX_ = AimJitterFromUpper24(rng_(), box_w);
                    jitterY_ = AimJitterFromUpper24(rng_(), box_h);
                } else {
                    jitterX_ = jitterY_ = 0.0f;
                }
                jitterReady_ = true;
            }
            target_x = std::clamp(DetectionCenterX(*target) + jitterX_,
                                  DetectionX1(*target), DetectionX2(*target));
            // ★ 瞄点上抬：比例项先扣进 AIM_POINT_RATIO（随框高缩放，且被 DetectionAimY 夹在 [0,1]，
            //   抬过头也只是贴到框顶 y1，不会翻出去）；像素项扣在 clamp 之后，允许抬出框顶。
            //   两项都只走 AIM 这条路径，扳机判定另算（见 ProcessTrigger）。
            const float aim_ratio = AimControlConfig::AIM_POINT_RATIO -
                                    AimControlConfig::AIM_POINT_RAISE_RATIO;
            target_y = std::clamp(DetectionAimY(*target, aim_ratio) + jitterY_,
                                  DetectionY1(*target), DetectionY2(*target)) -
                       AimControlConfig::AIM_POINT_RAISE_PX;
        }

        // ---- 4. 动态后坐力补偿 ----
        if (AimControlConfig::DYN_RECOIL_ACTIVE && lmb_down) {
            if (recoilStart_ == std::chrono::steady_clock::time_point{})
                recoilStart_ = std::chrono::steady_clock::now();
            const float elapsed_ms = (float)(std::chrono::duration_cast<
                std::chrono::nanoseconds>(std::chrono::steady_clock::now() - recoilStart_).count()
                / 1000000ull);
            target_y += DynamicRecoilOffset(*target,
                                            AimControlConfig::DYN_RECOIL_START,
                                            AimControlConfig::DYN_RECOIL_END,
                                            elapsed_ms,
                                            AimControlConfig::DYN_RECOIL_TIME_MS);
        } else {
            recoilStart_ = {};
        }

        // ---- 5. 指数平滑 ----
        if (tracking_) {
            smoothedX_ = smoothedX_ * AimControlConfig::SMOOTH_PREV_WEIGHT +
                         target_x * AimControlConfig::SMOOTH_NEW_WEIGHT;
            smoothedY_ = smoothedY_ * AimControlConfig::SMOOTH_PREV_WEIGHT +
                         target_y * AimControlConfig::SMOOTH_NEW_WEIGHT;
        } else {
            smoothedX_ = target_x;
            smoothedY_ = target_y;
            tracking_ = true;
        }
        result.aim_x = smoothedX_;
        result.aim_y = smoothedY_;

        // ---- 6. 死区：已足够接近则本帧不动 ----
        const float dx = smoothedX_ - center_x;
        const float dy = smoothedY_ - center_y;
        if (dx * dx + dy * dy < AimControlConfig::DEAD_ZONE_SQ)
            return result;

        // ---- 7. 控制器输出 ----
        const POINT movement = ComputeControlledMove(dx, dy);
        result.move_x = movement.x;
        result.move_y = movement.y;
        return result;
    }

private:
    void ResetTracking() {
        xPid_.Reset();
        yPid_.Reset();
        xAdvanced_.Reset();
        yAdvanced_.Reset();
        tracking_ = false;
        jitterReady_ = false;
        previousOutputX_ = 0;
        previousOutputY_ = 0;
        recoilStart_ = {};
        lostSince_ = {};
        confirmStart_ = {};
        candidateValid_ = false;
    }

    // aim.cpp: ComputeControlledMove
    POINT ComputeControlledMove(float dx, float dy) {
        double outputX;
        double outputY;
        if (AimControlConfig::PID_TYPE == 0) {
            xPid_.SetGains(AimControlConfig::PID_XP, AimControlConfig::PID_XI,
                           AimControlConfig::PID_XD);
            yPid_.SetGains(AimControlConfig::PID_YP, AimControlConfig::PID_YI,
                           AimControlConfig::PID_YD);
            xPid_.SetOutputLimit(AimControlConfig::PID_OUTPUT_LIMIT);
            yPid_.SetOutputLimit(AimControlConfig::PID_OUTPUT_LIMIT);
            outputX = xPid_.Step(dx);
            outputY = yPid_.Step(dy);
        } else {
            xAdvanced_.SetAxisParameters(AimControlConfig::PID_XP, AimControlConfig::PID_XI,
                                         AimControlConfig::PID_XD, AimControlConfig::ADV_BLEND_X);
            yAdvanced_.SetAxisParameters(AimControlConfig::PID_YP, AimControlConfig::PID_YI,
                                         AimControlConfig::PID_YD, AimControlConfig::ADV_BLEND_Y);
            outputX = xAdvanced_.Step(dx);
            outputY = yAdvanced_.Step(dy);
        }

        // ★ 帧率补偿增益 —— 加在控制器之后、取整之前。
        //   放这里而不是"取整之后"：亚像素输出（如 0.4）会被放大到 1.2 → 1，
        //   于是最后几像素的贴合仍然走的是 1px 细步，不会退化成 3px 一跳的粗台阶。
        //   （放在取整之后会让小于 1px 的输出继续为 0，量化台阶直接变成 ×GAIN。）
        //   放到最后那道 MAX_MOUSE_DELTA 之前，所以总位移仍受上限保护。
        outputX *= AimControlConfig::OUTPUT_GAIN;
        outputY *= AimControlConfig::OUTPUT_GAIN;

        // ---- 输出整形：与 aim.cpp:177-201 逐行一致 ----
        const int rawX = static_cast<int>(std::round(outputX));
        const int rawY = static_cast<int>(std::round(outputY));
        int moveX = std::abs(rawX) < 1 ? 0 : rawX;
        int moveY = std::abs(rawY) < 1 ? 0 : rawY;

        bool reverseX = false;
        bool reverseY = false;
        moveX = DampDirectionReversal(moveX, previousOutputX_,
                                      AimControlConfig::REVERSE_DAMPING, &reverseX);
        moveY = DampDirectionReversal(moveY, previousOutputY_,
                                      AimControlConfig::REVERSE_DAMPING, &reverseY);
        if (reverseX) {
            if (AimControlConfig::PID_TYPE == 0) xPid_.Reset();
            else xAdvanced_.Reset();
        }
        if (reverseY) {
            if (AimControlConfig::PID_TYPE == 0) yPid_.Reset();
            else yAdvanced_.Reset();
        }
        previousOutputX_ = rawX;
        previousOutputY_ = rawY;

        const int limit = std::max(0, AimControlConfig::MAX_MOUSE_DELTA);
        return POINT{std::clamp(moveX, -limit, limit),
                     std::clamp(moveY, -limit, limit)};
    }

    RecoveredPidController xPid_;
    RecoveredPidController yPid_;
    RecoveredAdvancedController xAdvanced_;
    RecoveredAdvancedController yAdvanced_;
    float dynamicRange_ = -1.0f;
    float smoothedX_ = 0.0f;
    float smoothedY_ = 0.0f;
    float jitterX_ = 0.0f;
    float jitterY_ = 0.0f;
    bool tracking_ = false;
    bool jitterReady_ = false;
    int previousOutputX_ = 0;      // aim.cpp:196-197 存的是取整后的原始输出
    int previousOutputY_ = 0;
    std::chrono::steady_clock::time_point recoilStart_{};
    std::mt19937 rng_;
    // 掉帧宽限用（不参与瞄准计算）：{} 表示当前没在丢失中，否则是本次连续丢失的起始时刻
    std::chrono::steady_clock::time_point lostSince_{};

    // 目标确认（连续识别时长）
    std::chrono::steady_clock::time_point confirmStart_{};   // 当前目标的确认起始时刻
    float candidateX_ = 0.0f;      // 上一帧选中目标的中心（用于判断是否同一目标）
    float candidateY_ = 0.0f;
    bool candidateValid_ = false;
};

// -------------------- ONNX + TensorRT 检测器 --------------------
class OnnxYoloDetector {
public:
    explicit OnnxYoloDetector(const wchar_t* model_path, bool try_gpu, bool try_tensorrt = false)
        : env_(ORT_LOGGING_LEVEL_WARNING, "UnifiedBot") {
        Ort::SessionOptions opts;
        opts.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
        opts.SetIntraOpNumThreads(std::thread::hardware_concurrency() > 0
                                   ? std::thread::hardware_concurrency() : 4);

        if (try_gpu) {
            // 策略：只注册一个 GPU EP，避免多 EP 同时存在导致显存/cuContext 冲突
            bool gpu_ok = false;

            // 1) TensorRT EP — 优先（FP16，引擎缓存）
            if (try_tensorrt) {
                Ort::SessionOptions trt_opts;
                trt_opts.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
                OrtTensorRTProviderOptions trt_provider_opts{};
                trt_provider_opts.device_id = 0;
                trt_provider_opts.trt_fp16_enable = 1;
                trt_provider_opts.trt_engine_cache_enable = 1;
                trt_provider_opts.trt_engine_cache_path = ".\\trt_engine_cache";
                try {
                    trt_opts.AppendExecutionProvider_TensorRT(trt_provider_opts);
                    session_.reset(new Ort::Session(env_, model_path, trt_opts));
                    gpu_ok = true;
                    std::cout << "[INF] TensorRT EP (FP16) — OK\n";
                } catch (const std::exception& e) {
                    std::cerr << "[WARN] TensorRT EP failed: " << e.what() << "\n";
                }
            }

            // 2) Fallback: CUDA EP
            if (!gpu_ok) {
                Ort::SessionOptions cuda_opts;
                cuda_opts.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
                OrtCUDAProviderOptions cuda_provider_opts{};
                cuda_provider_opts.device_id = 0;
                try {
                    cuda_opts.AppendExecutionProvider_CUDA(cuda_provider_opts);
                    session_.reset(new Ort::Session(env_, model_path, cuda_opts));
                    gpu_ok = true;
                    std::cout << "[INF] CUDA EP — OK (fallback)\n";
                } catch (const std::exception& e) {
                    std::cerr << "[WARN] CUDA EP failed: " << e.what() << "\n";
                }
            }

            if (!gpu_ok) {
                std::cout << "[INF] GPU EPs unavailable, using CPU\n";
            }
        }

        // 如果 GPU 初始化没成功，用 CPU 创建 session
        if (!session_) {
            Ort::SessionOptions cpu_opts;
            cpu_opts.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
            cpu_opts.SetIntraOpNumThreads(std::thread::hardware_concurrency() > 0
                                           ? std::thread::hardware_concurrency() : 4);
            session_.reset(new Ort::Session(env_, model_path, cpu_opts));
        }

        Ort::AllocatorWithDefaultOptions alloc;
        input_name_ = session_->GetInputNameAllocated(0, alloc).get();
        input_shape_ = session_->GetInputTypeInfo(0).GetTensorTypeAndShapeInfo().GetShape();
        if (input_shape_.size() < 4)
            throw std::runtime_error("Model input rank < 4 (expect NCHW)");

        auto input_h = DimAt(input_shape_, 2);
        auto input_w = DimAt(input_shape_, 3);
        if (input_h <= 0 || input_w <= 0)
            throw std::runtime_error("Model input size is dynamic — export with fixed NCHW");

        model_h_ = (int)input_h;
        model_w_ = (int)input_w;

        size_t num_outputs = session_->GetOutputCount();
        output_names_str_.reserve(num_outputs);
        output_names_cstr_.reserve(num_outputs);
        for (size_t i = 0; i < num_outputs; ++i) {
            output_names_str_.emplace_back(session_->GetOutputNameAllocated(i, alloc).get());
        }
        for (auto& s : output_names_str_) output_names_cstr_.push_back(s.c_str());
    }

    int GetModelWidth() const { return model_w_; }
    int GetModelHeight() const { return model_h_; }

    void Detect(const cv::Mat& bgr_frame, float conf_thresh,
                BotMode mode, std::vector<Detection>& out) const {
        out.clear();
        int mw = model_w_, mh = model_h_;
        cv::Mat resized;
        cv::resize(bgr_frame, resized, cv::Size(mw, mh));

        // 手写预处理（替代 cv::dnn::blobFromImage）
        cv::Mat u8;
        if (resized.type() != CV_8UC3) resized.convertTo(u8, CV_8UC3);
        else u8 = resized;

        cv::cvtColor(u8, rgb_u8_, cv::COLOR_BGR2RGB);
        rgb_u8_.convertTo(rgb_f32_, CV_32F, 1.0 / 255.0);
        cv::split(rgb_f32_, rgb_ch_);

        input_tensor_.create(mh * 3, mw, CV_32F);
        rgb_ch_[0].copyTo(input_tensor_(cv::Rect(0, 0, mw, mh)));
        rgb_ch_[1].copyTo(input_tensor_(cv::Rect(0, mh, mw, mh)));
        rgb_ch_[2].copyTo(input_tensor_(cv::Rect(0, mh * 2, mw, mh)));

        std::vector<int64_t> sh = {1, 3, (int64_t)mh, (int64_t)mw};
        Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        const char* in_name[] = { input_name_.c_str() };
        Ort::RunOptions run_opt{};

        Ort::Value in_tensor = Ort::Value::CreateTensor<float>(
            mem, const_cast<float*>(input_tensor_.ptr<float>(0)),
            (size_t)(mh * mw * 3), sh.data(), sh.size());

        std::vector<Ort::Value> outputs = session_->Run(
            run_opt, in_name, &in_tensor, 1,
            output_names_cstr_.data(), output_names_cstr_.size());

        if (outputs.empty()) return;
        ProcessOutput(outputs[0], (float)bgr_frame.rows, (float)bgr_frame.cols,
                      conf_thresh, mode, out);
    }

private:
    static int64_t DimAt(const std::vector<int64_t>& shape, size_t idx) {
        return idx < shape.size() ? shape[idx] : -1;
    }

    void ProcessOutput(const Ort::Value& tensor, float fh, float fw,
                       float conf_thresh, BotMode mode,
                       std::vector<Detection>& out) const {
        const float* data = tensor.GetTensorData<float>();
        auto info = tensor.GetTensorTypeAndShapeInfo();
        std::vector<int64_t> sh = info.GetShape();

        // 展开 batch 维度
        while (!sh.empty() && sh.front() == 1) sh.erase(sh.begin());

        cv::Mat m2d;
        if (sh.size() == 2) {
            m2d = cv::Mat((int)sh[0], (int)sh[1], CV_32F, (void*)data);
            if (m2d.rows < m2d.cols) m2d = m2d.t();
        } else if (sh.size() == 3) {
            cv::Mat m((int)sh[1], (int)sh[2], CV_32F, (void*)data);
            m2d = (m.rows < m.cols ? m.t() : m.clone());
        } else return;

        if (m2d.cols < 5 || m2d.rows < 1) return;

        float sx = fw / (float)model_w_;
        float sy = fh / (float)model_h_;
        const int num_cls = m2d.cols - 4;

        for (int i = 0; i < m2d.rows; ++i) {
            const float* r = m2d.ptr<float>(i);
            float xc = r[0] * sx, yc = r[1] * sy;
            float ww = r[2] * sx, hh = r[3] * sy;

            // 对齐原版 yolo_postprocess.cpp ParseYoloV8:
            //   bestScore 初值 0.0f、bestClass 初值 -1（全 0 分数时 bestClass 保持 -1 被丢弃），
            //   阈值判定用 <=（原版是 if (bestScore <= confidenceThreshold) continue;）。
            float best_score = 0.0f;
            int best_cls = -1;
            for (int c = 0; c < num_cls; ++c) {
                if (r[4 + c] > best_score) {
                    best_score = r[4 + c];
                    best_cls = c;
                }
            }
            if (best_cls < 0 || best_score <= conf_thresh) continue;

            // 与 first_all.py 一致的 bbox 调整。
            // ★ 对齐原版后这些倍率已全部置 1.0（原版 ParseYoloV8 直接输出原始框，不做任何调整），
            //   这段保留是为了把 first_all.py 的开关留在原位、随时可改回来。
            if (mode == BotMode::TRIGGER) {
                if (best_cls == UnifiedConfig::ENEMY_CLASS_ID) {
                    hh *= UnifiedConfig::ENEMY_HEIGHT_REDUCTION;
                } else if (best_cls == UnifiedConfig::ENEMY_HEAD_CLASS_ID) {
                    ww *= UnifiedConfig::ENEMY_HEAD_BOX_MULTIPLIER;
                    hh *= UnifiedConfig::ENEMY_HEAD_BOX_MULTIPLIER;
                }
            } else {
                if (best_cls == UnifiedConfig::ENEMY_HEAD_CLASS_ID) {
                    ww *= UnifiedConfig::ENEMY_HEAD_SIZE_MULTIPLIER;
                    hh *= UnifiedConfig::ENEMY_HEAD_SIZE_MULTIPLIER;
                }
            }

            Detection d;
            d.class_id = best_cls;
            d.confidence = best_score;
            d.bbox[0] = xc - ww * 0.5f;
            d.bbox[1] = yc - hh * 0.5f;
            d.bbox[2] = xc + ww * 0.5f;
            d.bbox[3] = yc + hh * 0.5f;
            d.center[0] = xc;
            d.center[1] = yc;
            out.push_back(d);
        }

        // ★ 对齐原版 yolo.cpp:531 `ClassAwareNms(out, DebugNmsThreshold())`，阈值 0.5。
        //   原版解析完必做一次类别感知 NMS；本工程先前完全没有 NMS ——
        //   同一目标的多个重叠框会一起留在列表里，选靶时在几个几乎重合的框之间来回跳，
        //   瞄点跟着跳，这本身就是一个抖动源。
        ClassAwareNms(out, UnifiedConfig::NMS_IOU_THRESHOLD);
    }

    // 移植自 yolo_postprocess.cpp ClassAwareNms：置信度降序，同类别且 IoU ≥ 阈值者抑制。
    static void ClassAwareNms(std::vector<Detection>& dets, float iouThreshold) {
        std::sort(dets.begin(), dets.end(),
                  [](const Detection& a, const Detection& b) {
                      return a.confidence > b.confidence;
                  });
        std::vector<Detection> kept;
        std::vector<char> removed(dets.size(), 0);
        for (size_t i = 0; i < dets.size(); ++i) {
            if (removed[i]) continue;
            kept.push_back(dets[i]);
            for (size_t j = i + 1; j < dets.size(); ++j) {
                if (removed[j] || dets[i].class_id != dets[j].class_id) continue;
                const float ix1 = std::max(dets[i].bbox[0], dets[j].bbox[0]);
                const float iy1 = std::max(dets[i].bbox[1], dets[j].bbox[1]);
                const float ix2 = std::min(dets[i].bbox[2], dets[j].bbox[2]);
                const float iy2 = std::min(dets[i].bbox[3], dets[j].bbox[3]);
                const float inter = std::max(0.0f, ix2 - ix1) *
                                    std::max(0.0f, iy2 - iy1);
                const float areaA = std::max(0.0f, dets[i].bbox[2] - dets[i].bbox[0]) *
                                    std::max(0.0f, dets[i].bbox[3] - dets[i].bbox[1]);
                const float areaB = std::max(0.0f, dets[j].bbox[2] - dets[j].bbox[0]) *
                                    std::max(0.0f, dets[j].bbox[3] - dets[j].bbox[1]);
                const float iou = inter / std::max(1.0e-6f, areaA + areaB - inter);
                if (iou >= iouThreshold) removed[j] = 1;
            }
        }
        dets.swap(kept);
    }

    Ort::Env env_;
    std::unique_ptr<Ort::Session> session_;
    std::string input_name_;
    std::vector<int64_t> input_shape_;
    int model_w_ = 0, model_h_ = 0;
    std::vector<std::string> output_names_str_;
    std::vector<const char*> output_names_cstr_;

    mutable cv::Mat rgb_u8_, rgb_f32_, input_tensor_;
    mutable std::vector<cv::Mat> rgb_ch_{3};
};

// -------------------- 几何补头（同 first_all.py）--------------------
static void AppendGeometricHeads(std::vector<Detection>& detections,
                                  float cap_w, float cap_h) {
    std::vector<Detection> bodies, heads;
    for (const auto& d : detections) {
        if (d.class_id == UnifiedConfig::ENEMY_HEAD_CLASS_ID) heads.push_back(d);
        if (d.class_id == UnifiedConfig::ENEMY_CLASS_ID) bodies.push_back(d);
    }

    std::vector<Detection> extra;
    for (const auto& body : bodies) {
        if (body.confidence < UnifiedConfig::GEOMETRIC_HEAD_CONFIDENCE_THRESHOLD) continue;

        float bx1 = body.bbox[0], by1 = body.bbox[1];
        float bx2 = body.bbox[2], by2 = body.bbox[3];
        float body_w = bx2 - bx1, body_h = by2 - by1;
        if (body_w < UnifiedConfig::MIN_BODY_SIZE || body_h < UnifiedConfig::MIN_BODY_SIZE) continue;

        float body_cx = (bx1 + bx2) * 0.5f;
        bool has_head = false;
        for (const auto& hd : heads) {
            float hx1 = hd.bbox[0], hy1 = hd.bbox[1], hx2 = hd.bbox[2], hy2 = hd.bbox[3];
            float head_cx = (hx1 + hx2) * 0.5f;
            if (std::fabs(head_cx - body_cx) < body_w * 0.6f &&
                (by1 - hy2) > -50.f && (by1 - hy2) < 100.f) {
                has_head = true;
                break;
            }
        }
        if (has_head) continue;

        float body_cy = (by1 + by2) * 0.5f;
        float hw = body_w * UnifiedConfig::HEAD_WIDTH_RATIO;
        float hh = hw * UnifiedConfig::HEAD_HEIGHT_RATIO;
        float hcx = body_cx;
        float hcy = body_cy + body_h * UnifiedConfig::HEAD_OFFSET_Y;

        Detection g;
        g.class_id = UnifiedConfig::ENEMY_HEAD_CLASS_ID;
        g.confidence = 0.85f;
        g.bbox[0] = std::max(0.f, hcx - hw * 0.5f);
        g.bbox[1] = std::max(0.f, hcy - hh * 0.5f);
        g.bbox[2] = std::min(cap_w, hcx + hw * 0.5f);
        g.bbox[3] = std::min(cap_h, hcy + hh * 0.5f);
        g.center[0] = (g.bbox[0] + g.bbox[2]) * 0.5f;
        g.center[1] = (g.bbox[1] + g.bbox[3]) * 0.5f;
        extra.push_back(g);
    }
    detections.insert(detections.end(), extra.begin(), extra.end());
}

// -------------------- AIM 目标选择 --------------------
// 已由 aim_math.cpp 的 SelectTrackedTargetIndex 取代（见 AimController::Process），
// 旧实现的“鼠标响应框内取最左目标”逻辑已移除。

// -------------------- TRIGGER 目标信息 --------------------
// ★ 判定规则改为照搬 FinalTriggerBot_bsr.cpp：
//     开火 = 屏幕中心有红色像素（CheckRedDotAtCenter）
//            && 准星落在某个检测框内（CheckTriggerTarget）
//   CheckTriggerTarget 曾在 #if 0 里封存（当时统一到了 aim_math.cpp 的
//   DetectionInsideTriggerBox），现在解封复用 —— 所以那个函数**原样保留**，只是
//   不再被扳机路径调用（TRIGGER_RANGE 也随之退出扳机判定，只剩历史意义）。
struct TriggerTarget {
    const Detection* det = nullptr;
    float distance = 0.f;
};

// 准星落在检测框内 → 取中心距准星最近的那个（无距离上限，与 bsr / first_all.py 一致）
static TriggerTarget CheckTriggerTarget(const std::vector<Detection>& dets,
                                          float cx, float cy) {
    TriggerTarget best;
    best.distance = std::numeric_limits<float>::max();

    for (const auto& d : dets) {
        float x1 = d.bbox[0], y1 = d.bbox[1];
        float x2 = d.bbox[2], y2 = d.bbox[3];
        // 检测框包含准星 → 选取中心距准星最近的（与 Python 一致，无距离上限）
        if (x1 <= cx && cx <= x2 && y1 <= cy && cy <= y2) {
            float dtx = d.center[0] - cx;
            float dty = d.center[1] - cy;
            float dist = std::sqrt(dtx * dtx + dty * dty);
            if (dist < best.distance) {
                best.distance = dist;
                best.det = &d;
            }
        }
    }
    return best;
}

// -------------------- 屏幕中心红色小圆点检测（扳机模式开枪条件）--------------------
// 检查截屏中心区域是否存在红色像素（游戏中准星变红 = 瞄准敌人）
// ★ 逐行照搬 FinalTriggerBot_bsr.cpp。frame 传的是**居中裁剪**后的 256×256 截图，
//   所以它的几何中心就是屏幕中心，(cols/2, rows/2) 即准星位置，不需要额外换算。
static bool CheckRedDotAtCenter(const cv::Mat& frame, int radius = 5) {
    int cx = frame.cols / 2;
    int cy = frame.rows / 2;

    int red_pixels = 0;

    for (int dy = -radius; dy <= radius; ++dy) {
        for (int dx = -radius; dx <= radius; ++dx) {
            int x = cx + dx;
            int y = cy + dy;
            if (x < 0 || x >= frame.cols || y < 0 || y >= frame.rows) continue;

            cv::Vec3b pixel = frame.at<cv::Vec3b>(y, x);
            // BGR 格式: pixel[2]=R, pixel[1]=G, pixel[0]=B
            uchar r = pixel[2], g = pixel[1], b = pixel[0];

            // 红色通道明显高于绿/蓝通道 → 判定为红色像素
            if (r > 180 && r > g * 1.5f && r > b * 1.5f) {
                red_pixels++;
            }
        }
    }

    // 至少需要数个红色像素才认为"准星变红"
    return red_pixels >= 3;
}

// -------------------- 调试渲染（OpenCV 绘制，与 first_all.py _render_debug 一致）--------------------
static cv::Mat RenderDebug(const cv::Mat& frame,
                            const std::vector<Detection>& detections,
                            const Detection* aim_target,
                            const TriggerTarget& trigger_info,
                            bool red_dot,
                            BotMode mode, int fps, int detect_count,
                            int trigger_count, int click_count,
                            bool is_enabled, int capture_w, int capture_h,
                            int debug_size, int aim_confirm_ms, int aim_fire_count) {
    int dw = debug_size;
    int dh = (int)((float)dw * capture_h / capture_w);
    cv::Mat disp;
    cv::resize(frame, disp, cv::Size(dw, dh));
    float sfx = (float)dw / capture_w;
    float sfy = (float)dh / capture_h;
    int cxd = dw / 2, cyd = dh / 2;

    // 检测框
    for (const auto& d : detections) {
        int x1 = (int)(d.bbox[0] * sfx), y1 = (int)(d.bbox[1] * sfy);
        int x2 = (int)(d.bbox[2] * sfx), y2 = (int)(d.bbox[3] * sfy);
        cv::Scalar color = (d.class_id == UnifiedConfig::ENEMY_HEAD_CLASS_ID)
                            ? cv::Scalar(0, 0, 255) : cv::Scalar(0, 255, 0);
        int thickness = (d.class_id == UnifiedConfig::ENEMY_CLASS_ID) ? 2 : 3;
        cv::rectangle(disp, cv::Point(x1, y1), cv::Point(x2, y2), color, thickness);
        const char* cls_name = (d.class_id == UnifiedConfig::ENEMY_HEAD_CLASS_ID) ? "head" : "enemy";
        char lbl[64];
        snprintf(lbl, sizeof(lbl), "%s:%.2f", cls_name, d.confidence);
        cv::putText(disp, lbl, cv::Point(x1, y1 - 5),
                    cv::FONT_HERSHEY_SIMPLEX, 0.4, color, 1);
    }

    // 准星
    cv::circle(disp, cv::Point(cxd, cyd), 4, cv::Scalar(0, 0, 255), -1);
    cv::circle(disp, cv::Point(cxd, cyd), 7, cv::Scalar(0, 0, 255), 1);

    // 模式特定绘制
    if (mode == BotMode::AIM && aim_target) {
        int tx = (int)(aim_target->center[0] * sfx);
        int ty = (int)(aim_target->center[1] * sfy);
        int bx1 = (int)(aim_target->bbox[0] * sfx);
        int by1 = (int)(aim_target->bbox[1] * sfy);
        int bx2 = (int)(aim_target->bbox[2] * sfx);
        int by2 = (int)(aim_target->bbox[3] * sfy);
        cv::rectangle(disp, cv::Point(bx1, by1), cv::Point(bx2, by2),
                      cv::Scalar(0, 255, 255), 2);
        cv::circle(disp, cv::Point(tx, ty), 4, cv::Scalar(0, 255, 255), -1);
        cv::line(disp, cv::Point(cxd, cyd), cv::Point(tx, ty),
                 cv::Scalar(255, 0, 255), 1);

        // 目标确认进度：满 CONFIRM_MS 毫秒后才开始追踪
        const bool locked = aim_confirm_ms >= AimControlConfig::CONFIRM_MS;
        char lock[48];
        snprintf(lock, sizeof(lock), "%s %d/%dms",
                 locked ? "LOCK" : "CONFIRM",
                 std::min(aim_confirm_ms, AimControlConfig::CONFIRM_MS),
                 AimControlConfig::CONFIRM_MS);
        cv::putText(disp, lock, cv::Point(cxd + 20, cyd + 22),
                    cv::FONT_HERSHEY_SIMPLEX, 0.5,
                    locked ? cv::Scalar(0, 255, 0) : cv::Scalar(0, 165, 255), 2);
    } else if (mode == BotMode::TRIGGER) {
        // ★ 判定框 = "准星是否落在检测框内"（CheckTriggerTarget），所以直接画那个检测框本身；
        //   旧的 TRIGGER_RANGE 缩放框已不参与判定，不再画（免得调试时误以为它是触发区）。
        if (trigger_info.det) {
            int bx1 = (int)(trigger_info.det->bbox[0] * sfx);
            int by1 = (int)(trigger_info.det->bbox[1] * sfy);
            int bx2 = (int)(trigger_info.det->bbox[2] * sfx);
            int by2 = (int)(trigger_info.det->bbox[3] * sfy);
            cv::rectangle(disp, cv::Point(bx1, by1), cv::Point(bx2, by2),
                          cv::Scalar(255, 255, 0), 2);

            char hit[128];
            snprintf(hit, sizeof(hit), "HIT: %s %.2f",
                     trigger_info.det->class_id == UnifiedConfig::ENEMY_HEAD_CLASS_ID
                         ? "head" : "enemy",
                     trigger_info.det->confidence);
            cv::putText(disp, hit, cv::Point(cxd + 20, cyd - 10),
                        cv::FONT_HERSHEY_SIMPLEX, 0.6, cv::Scalar(0, 255, 255), 2);
        }
        // 红点状态 —— 扳机的另一半条件（红 = 满足，灰 = 不满足，可用来调 CheckRedDotAtCenter 阈值）
        cv::putText(disp, red_dot ? "RED: YES" : "RED: NO",
                    cv::Point(cxd + 20, cyd + 15), cv::FONT_HERSHEY_SIMPLEX, 0.5,
                    red_dot ? cv::Scalar(0, 0, 255) : cv::Scalar(150, 150, 150), 2);
    }

    // 信息面板
    cv::Mat overlay = disp.clone();
    cv::rectangle(overlay, cv::Point(5, 5), cv::Point(300, 130),
                  cv::Scalar(0, 0, 0), -1);
    cv::addWeighted(overlay, 0.5, disp, 0.5, 0, disp);

    int y = 25;
    cv::Scalar sc = is_enabled ? cv::Scalar(0, 255, 0) : cv::Scalar(0, 0, 255);
    cv::putText(disp, std::string("Status: ") + (is_enabled ? "ON" : "OFF"),
                cv::Point(12, y), cv::FONT_HERSHEY_SIMPLEX, 0.5, sc, 2);
    y += 22;
    cv::putText(disp, std::string("Mode: ") + (mode == BotMode::AIM ? "AIM" : mode == BotMode::TRIGGER ? "TRIGGER" : "NORMAL"),
                cv::Point(12, y), cv::FONT_HERSHEY_SIMPLEX, 0.5, cv::Scalar(255, 200, 0), 2);
    y += 22;
    char fps_str[64];
    snprintf(fps_str, sizeof(fps_str), "FPS: %d  Detect: %d", fps, detect_count);
    cv::putText(disp, fps_str, cv::Point(12, y), cv::FONT_HERSHEY_SIMPLEX, 0.45,
                cv::Scalar(255, 255, 255), 1);
    y += 20;
    char stats_str[64];
    snprintf(stats_str, sizeof(stats_str), "Trigger: %d  Click: %d  Fire: %d",
             trigger_count, click_count, aim_fire_count);
    cv::putText(disp, stats_str, cv::Point(12, y), cv::FONT_HERSHEY_SIMPLEX, 0.45,
                cv::Scalar(255, 255, 255), 1);
    y += 20;
    char cap_str[32];
    snprintf(cap_str, sizeof(cap_str), "Capture: %dx%d", capture_w, capture_h);
    cv::putText(disp, cap_str, cv::Point(12, y), cv::FONT_HERSHEY_SIMPLEX, 0.45,
                cv::Scalar(180, 180, 180), 1);
    cv::putText(disp, "F5:ON/OFF | 0:Mode | 9:Debug | END:Exit",
                cv::Point(12, dh - 10), cv::FONT_HERSHEY_SIMPLEX, 0.4,
                cv::Scalar(160, 160, 160), 1);

    return disp;
}

// -------------------- Bot 协调器（双模式）--------------------
class UnifiedBot {
public:
    UnifiedBot(const UnifiedConfig& cfg)
        : cfg_(cfg),
          mode_(BotMode::AIM),
          capturer_(),
          detector_(cfg.model_path, cfg.USE_GPU, cfg.USE_TENSORRT),
          mouse_(),
          aim_ctrl_(),
          overlay_() {
        // 初始化 AIM 模式的截屏（256x256）
        capturer_.Initialize(cfg.AIM_CAPTURE_SIZE, cfg.AIM_CAPTURE_SIZE);
        crop_rect_ = capturer_.GetCenterCropRegion();

        // 提高系统定时器精度到 1ms，减少 sleep_for 误差导致的帧时序抖动
        timeBeginPeriod(1);

        std::cout << "========================================\n";
        std::cout << "   Unified Bot — 自瞄 + 扳机 (C++)\n";
        std::cout << "========================================\n";
        std::wcout << L"模型: " << cfg.model_path << L"\n";
        std::cout << "屏幕: " << capturer_.GetScreenWidth() << "x"
                  << capturer_.GetScreenHeight() << "\n";
        std::cout << "捕获: " << capturer_.GetCropWidth() << "x"
                  << capturer_.GetCropHeight() << "\n";
        std::cout << "模式: AIM\n";
        std::cout << "热键: F5=开关 | 0=模式(AIM/TRIGGER/NORMAL) | 9=调试 | END=退出\n";
        std::cout << "屏幕左上角: 1=自瞄  0=扳机  无=NORMAL\n";
        std::cout << "========================================\n";
    }

    ~UnifiedBot() {
        timeEndPeriod(1);
        if (debug_open_) cv::destroyWindow("Unified Bot Debug");
    }

    void Run() {
        cv::Mat frame;
        auto next_frame_tp = std::chrono::steady_clock::now();
        // FPS_LIMIT <= 0 表示不限速（对应 config.h 的 TargetFPS=0）。
        // 原版就是靠不限速把「单帧上限 10px」堆成高速位移，限速会直接把速度砍掉。
        const bool uncapped = cfg_.FPS_LIMIT <= 0;
        const auto frame_period = std::chrono::duration<double>(
            uncapped ? 0.0 : 1.0 / double(cfg_.FPS_LIMIT));
        const auto frame_period_tp = std::chrono::duration_cast<
            std::chrono::steady_clock::duration>(frame_period);

        auto last_fps_tp = std::chrono::steady_clock::now();
        int fps_frame_count = 0, display_fps = 0;

        // 热键去抖
        bool vk_f5_last = false, vk_1_last = false;
        bool vk_9_last = false, vk_end_last = false;

        while (!stop_) {
            // 处理窗口消息（GDI+ overlay + OpenCV 窗口）
            PumpMessages();

            // Frame pacing（使用 yield 替代空转忙等，减少 CPU 占用和时序抖动）
            // 不限速模式直接跳过整个节流。
            if (!uncapped) {
                auto now = std::chrono::steady_clock::now();
                if (now < next_frame_tp) {
                    auto remaining_us = std::chrono::duration_cast<
                        std::chrono::microseconds>(next_frame_tp - now).count();
                    if (remaining_us > 2000) {
                        // 精确睡眠到目标时间前 ~1.5ms，然后 yield 微调
                        std::this_thread::sleep_for(
                            std::chrono::microseconds(remaining_us - 1500));
                    }
                    while (std::chrono::steady_clock::now() < next_frame_tp) {
                        std::this_thread::yield();
                    }
                }
            }

            auto loop_start = std::chrono::steady_clock::now();

            // ---- 热键处理 ----
            bool vk_f5 = mouse_.IsKeyDown(VK_F5);
            if (vk_f5 && !vk_f5_last) {
                is_enabled_ = !is_enabled_;
                if (!is_enabled_) {
                    AimFireReset();                       // ★ 关闭 Bot 时先松左键
                    mouse_.ReleaseMouse();                // ★ 清空 DLL 积压移动指令
                }
            }
            vk_f5_last = vk_f5;

            bool vk_1 = mouse_.IsKeyDown(UnifiedConfig::MODE_SWITCH_KEY);
            if (vk_1 && !vk_1_last) SwitchMode();
            vk_1_last = vk_1;

            bool vk_9 = mouse_.IsKeyDown(UnifiedConfig::DEBUG_TOGGLE_KEY);
            if (vk_9 && !vk_9_last) ToggleDebug();
            vk_9_last = vk_9;

            bool vk_end = mouse_.IsKeyDown(VK_END);
            if (vk_end && !vk_end_last) stop_ = true;
            vk_end_last = vk_end;

            if (stop_) { AimFireReset(); break; }   // ★ 退出前先松左键

            // ---- 帧处理（NORMAL 模式跳过所有 Bot 逻辑）----
            if (is_enabled_ && mode_ != BotMode::NORMAL) {
                if (!capturer_.CaptureFrame(frame, crop_rect_)) {
                    next_frame_tp += frame_period_tp;
                    continue;
                }

                // 检测
                std::vector<Detection> detections;
                detector_.Detect(frame, UnifiedConfig::CONFIDENCE_THRESHOLD,
                                 mode_, detections);

                detection_count_ += (int)detections.size();

                if (mode_ == BotMode::AIM) {
                    ProcessAim(detections, frame);
                } else if (mode_ == BotMode::TRIGGER) {
                    ProcessTrigger(detections, frame);
                }

                // 调试预览
                if (debug_open_) {
                    Detection* aim_ptr = aim_target_ ? &aim_target_.value() : nullptr;
                    cv::Mat dbg = RenderDebug(
                        frame, detections, aim_ptr,
                        last_trigger_, last_red_dot_, mode_, display_fps,
                        detection_count_, trigger_count_,
                        mouse_.GetClickCount(),
                        is_enabled_,
                        capturer_.GetCropWidth(), capturer_.GetCropHeight(),
                        UnifiedConfig::DEBUG_WINDOW_SIZE,
                        aim_confirm_ms_, aim_fire_count_);
                    cv::imshow("Unified Bot Debug", dbg);
                    cv::waitKey(1);
                }
            }

            // FPS 统计
            fps_frame_count++;
            auto now_wall = std::chrono::steady_clock::now();
            auto fps_elapsed = std::chrono::duration<double>(
                now_wall - last_fps_tp).count();
            if (fps_elapsed >= 1.0) {
                display_fps = fps_frame_count;
                fps_frame_count = 0;
                last_fps_tp = now_wall;
            }

            if (!uncapped) {
                next_frame_tp += frame_period_tp;
                auto frame_elapsed = std::chrono::steady_clock::now() - loop_start;
                if (frame_elapsed > std::chrono::duration_cast<
                        std::chrono::steady_clock::duration>(frame_period * 2.0)) {
                    next_frame_tp = std::chrono::steady_clock::now() + frame_period_tp;
                }
            }
        }

        std::cout << "\n退出中...\n";
    }

private:
    void SwitchMode() {
        AimFireReset();   // 离开 AIM 前先松键，避免左键卡在按下状态
        // 三模式循环：AIM → TRIGGER → NORMAL → AIM
        switch (mode_) {
            case BotMode::AIM:     mode_ = BotMode::TRIGGER; break;
            case BotMode::TRIGGER: mode_ = BotMode::NORMAL;  break;
            case BotMode::NORMAL:  mode_ = BotMode::AIM;     break;
        }

        // 进入 TRIGGER：清空自瞄的跟踪/平滑/PID 状态，避免带着 AIM 模式留下的
        // smoothedX_/smoothedY_ 和积分项，在扳机自瞄的头几帧产生一次多余的位移。
        if (mode_ == BotMode::TRIGGER) aim_ctrl_.Reset();

        // NORMAL 模式无需截屏，不调整 capture 尺寸
        if (mode_ != BotMode::NORMAL) {
            int new_size = (mode_ == BotMode::AIM)
                ? UnifiedConfig::AIM_CAPTURE_SIZE
                : UnifiedConfig::TRIGGER_CAPTURE_SIZE;
            capturer_.Resize(new_size, new_size);
            crop_rect_ = capturer_.GetCenterCropRegion();
        } else {
            mouse_.ReleaseMouse();  // ★ 切换到 NORMAL 时清空 DLL 积压移动指令
        }

        overlay_.SetMode(mode_);

        const char* name = (mode_ == BotMode::AIM) ? "AIM"
                         : (mode_ == BotMode::TRIGGER) ? "TRIGGER"
                         : "NORMAL";
        std::cout << "\n>>> 模式切换: " << name;
        if (mode_ != BotMode::NORMAL) {
            std::cout << " (捕获 " << capturer_.GetCropWidth()
                      << "x" << capturer_.GetCropHeight() << ")";
        }
        std::cout << "\n";
    }

    void ToggleDebug() {
        debug_open_ = !debug_open_;
        if (!debug_open_) {
            cv::destroyWindow("Unified Bot Debug");
        }
        std::cout << ">>> Debug: " << (debug_open_ ? "ON" : "OFF") << "\n";
    }

    void ProcessAim(std::vector<Detection>& detections, const cv::Mat& frame) {
        (void)frame;
        // ★ 必须先走抬键检查，再进入下面那些提前 return 的分支
        AimFireTick();

        // 几何补头
        if (UnifiedConfig::USE_GEOMETRIC_HEAD) {
            AppendGeometricHeads(detections,
                                 (float)capturer_.GetCropWidth(),
                                 (float)capturer_.GetCropHeight());
        }

        const float cx = capturer_.GetCropWidth() * 0.5f;
        const float cy = capturer_.GetCropHeight() * 0.5f;

        // ★ 移植算法：动态半径选靶 → 抖动/后坐力修正 → 平滑 → PID → 反向阻尼 → 限幅
        // AIM 模式常开自瞄（不需要按住 AimKey），lmb_down 仅用于动态后坐力补偿。
        // ★ 左键按住时不触发自瞄：把 lmb_down 反相喂给 aim_key_down，复用 aim_ctrl_ 原有的
        //   "未按瞄准键"分支 —— 立即 ResetAimTracking、本帧不产生任何移动，
        //   result.aiming 恒为 false，于是下面的 AimFireTry（自动开枪）也不会被调用。
        const bool lmb_down = mouse_.IsMousePressed();
        const bool aim_blocked = UnifiedConfig::BLOCK_AIM_ON_LMB && lmb_down;
        const auto result = aim_ctrl_.Process(detections, cx, cy,
                                              /*aim_key_down=*/!aim_blocked,
                                              lmb_down);

        aim_confirm_ms_ = result.confirm_ms;

        // 被抑制的这一帧按"无靶"收尾：清掉 DLL 里可能积压的那一次位移。
        // 只在**进入**抑制的那一刻做一次（had_aim_target_ 跳变），不每帧调 ——
        // 每帧调会反复抢 dll_mtx_，反而拖慢主循环。
        if (aim_blocked) {
            aim_target_.reset();
            if (had_aim_target_) {
                mouse_.ReleaseMouse();
                had_aim_target_ = false;
            }
            return;
        }

        if (!result.target) {
            aim_target_.reset();
            // 只在「有靶 → 无靶」的跳变时清一次缓冲区，不要每帧都调（每帧调会反复阻塞主循环）
            if (had_aim_target_) {
                mouse_.ReleaseMouse();      // ★ 清空 DLL 积压移动指令，防止漂移
                had_aim_target_ = false;
            }
            return;
        }
        had_aim_target_ = true;

        // 调试渲染用：框仍画原始检测框；确认通过后瞄准点画在平滑后的实际位置
        aim_target_ = *result.target;
        if (result.aiming) {
            aim_target_->center[0] = result.aim_x;
            aim_target_->center[1] = result.aim_y;
        }

        if (!result.aiming) return;

        // 与 aim.cpp:445-447 一致：每一轮都发，没有"移动间隔"闸门。
        // 移动频率完全由主循环速率决定（原版靠不限速把这个频率拉到几百 Hz）。
        if (result.move_x != 0 || result.move_y != 0) {
            mouse_.MoveRelative(result.move_x, result.move_y);
        }

        // ★ AIM 模式自动开枪：已确认目标且准星贴合瞄点（判定见 AIM_FIRE_RADIUS_SQ）才按下左键。
        AimFireTry(result, cx, cy);
    }

    // AIM 自动开枪 ① —— dwell 到点抬键。
    // 每帧无条件调用（含 ProcessAim 里所有提前 return 的路径）：目标中途丢失时若只靠
    // 后面的开火路径收尾，左键会一直卡在按下状态。
    void AimFireTick() {
        if (!aim_fire_pending_up_) return;
        const auto now = std::chrono::steady_clock::now();
        if (now < aim_fire_up_tp_) return;
        mouse_.MouseLeftUp();
        aim_fire_pending_up_ = false;
        // 间隔从**抬键**起算，不是从按下起算：dwell 本来就已经超过间隔下限，
        // 若按按下时刻计时，抬键当帧就会立刻再按下，变成无缝长按。
        // 间隔值在按下那一刻就按框宽分档选好了，存在 aim_next_interval_ms_。
        aim_next_shot_tp_ = now + std::chrono::milliseconds(aim_next_interval_ms_);
    }

    // 按目标框宽度分档：true = 小框（远）走点射。
    static bool AimFireIsSmallBox(const AimController::Result& result) {
        if (!result.target) return false;     // 没靶框时按"大框/按住"这档处理，与旧行为一致
        return DetectionBoxWidth(*result.target) < UnifiedConfig::AIM_FIRE_BOX_THRESHOLD;
    }

    // AIM 自动开枪 ② —— 准星贴合时按下左键。只在 result.aiming 的路径上调用。
    void AimFireTry(const AimController::Result& result, float cx, float cy) {
        if (!UnifiedConfig::AIM_AUTO_FIRE) return;
        if (aim_fire_pending_up_) return;                        // 还在按住，等 AimFireTick 抬键

        // 贴合判定：准星(屏幕中心)到平滑后瞄点的距离 ≤ √AIM_FIRE_RADIUS_SQ。
        // 旧写法是 "result.move_x/move_y != 0 → 不开枪"，但那道门同时被瞄准死区(2px)和
        // PID 取整(|raw|<1→0)卡着，大框目标常常还没真贴上就已经"0 位移"。改成显式半径后，
        // 开火宽容度只由 AIM_FIRE_RADIUS_SQ 决定，可独立调大，瞄准手感一点不变。
        const float dx = result.aim_x - cx;
        const float dy = result.aim_y - cy;
        if (dx * dx + dy * dy > UnifiedConfig::AIM_FIRE_RADIUS_SQ) return;

        const auto now = std::chrono::steady_clock::now();
        if (now < aim_next_shot_tp_) return;                     // 抬键后的间隔没走完

        // ★ 按下这一刻按框宽定档，dwell 和"抬键后隔多久再按"两个值一起选出来：
        //     小框（远）→ 短按 8~20ms（≈单发）+ 随机 60~180ms 间隔 → 不规律点射
        //     大框（近）→ 长按 150~200ms + 固定 150ms 间隔 → 不规律按住射击（原行为）
        int dwell_ms;
        if (AimFireIsSmallBox(result)) {
            dwell_ms = UnifiedConfig::AIM_FIRE_SMALL_DWELL_MIN +
                       (std::rand() % UnifiedConfig::AIM_FIRE_SMALL_DWELL_RAND);
            aim_next_interval_ms_ = UnifiedConfig::AIM_FIRE_SMALL_INTERVAL_MIN +
                                    (std::rand() % UnifiedConfig::AIM_FIRE_SMALL_INTERVAL_RAND);
        } else {
            dwell_ms = UnifiedConfig::AIM_FIRE_DWELL_MIN +
                       (std::rand() % UnifiedConfig::AIM_FIRE_DWELL_RAND);
            aim_next_interval_ms_ = UnifiedConfig::AIM_FIRE_INTERVAL;
        }

        mouse_.MouseLeftDown();
        aim_fire_pending_up_ = true;
        aim_fire_up_tp_ = now + std::chrono::milliseconds(dwell_ms);
        aim_fire_count_++;
    }

    // 立即松键并清空节奏（关闭 Bot / 切模式时调，避免左键卡在按下状态）
    void AimFireReset() {
        if (aim_fire_pending_up_) {
            mouse_.MouseLeftUp();
            aim_fire_pending_up_ = false;
        }
        aim_fire_up_tp_ = {};
        aim_next_shot_tp_ = {};
    }

    // 开火节奏沿用 aim.cpp: TriggerWorkerLoop 的语义（dwell 改成非阻塞到点抬键，
    // 否则会把主循环连同截屏/推理一起卡住 30~50ms，正是顿挫的来源）。
    // ★ 开火**条件**已改为照搬 FinalTriggerBot_bsr.cpp：
    //     红点(屏幕中心准星变红) && CheckTriggerTarget(准星落在检测框内)
    //   原先那条链路（aim_ctrl_ 选靶 → DetectionInsideTriggerBox，带 AIM_POINT_RATIO /
    //   TRIGGER_RANGE 两层缩放）是 aim.cpp 的移植，与 bsr 的"准星入框"不是一回事，已整条让位。
    //   现在 aim_ctrl_ 参与本模式的自瞄移动：选靶半径极大（识别到就选，最近者优先），
    //   瞄点 = 框中心；移动与上面的开火条件完全解耦（WASD 只限制开火，不限制移动）。
    void ProcessTrigger(std::vector<Detection>& detections, const cv::Mat& frame) {
        const float cx = capturer_.GetCropWidth() * 0.5f;
        const float cy = capturer_.GetCropHeight() * 0.5f;

        // 条件 ②：准星落在检测框内（取中心最近的那个；同时供调试渲染画框）
        const TriggerTarget trigger_target = CheckTriggerTarget(detections, cx, cy);
        last_trigger_ = trigger_target;

        // 条件 ①：屏幕中心存在红色像素（准星变红 = 瞄准敌人）
        const bool red_dot = CheckRedDotAtCenter(frame);
        last_red_dot_ = red_dot;   // 仅调试渲染用（同 last_trigger_ 的存法）

        // ★ WASD 任一键按住时不触发扳机：直接并进 inside —— 等效于"这一帧没命中"，
        //   于是走下面的 else 分支，长按中的立刻抬键；单点的当前 dwell 到点后自然松开，
        //   期间不会再发起新的按下。不需要额外的状态变量。
        const bool wasd_inhibited =
            UnifiedConfig::BLOCK_TRIGGER_ON_WASD && mouse_.IsWASDAnyDown();
        const bool inside = !wasd_inhibited && red_dot && trigger_target.det != nullptr;

        // ---- 扳机模式自瞄：只要本帧识别到目标就向框中心移动 ----
        // 移动与开火条件完全解耦：不看红点、不要求准星已入框、WASD 抑制期间也照常移动。
        // 选靶走 AimController 原有逻辑（优先复用旧靶，否则选离准星最近的），
        // 只是半径放到极大值（识别到就选，无距离上限），瞄点换成框中心再上抬 30% 框高。
        // 下游仍是同一套 平滑 → 死区 → PID → 反向阻尼 → 限幅，手感与 AIM 模式一致。
        {
            const auto aim = aim_ctrl_.Process(
                detections, cx, cy,
                /*aim_key_down=*/true,
                mouse_.IsMousePressed(),
                /*aim_to_box_center=*/true,
                /*selection_range=*/std::numeric_limits<float>::max());
            if (aim.target) {
                if (aim.move_x != 0 || aim.move_y != 0)
                    mouse_.MoveRelative(aim.move_x, aim.move_y);
                had_aim_target_ = true;
            } else {
                // 无靶：复位跟踪；从「有靶」跳变过来时清一次 DLL 积压位移，
                // 与 ProcessAim 的处理保持一致，防止松手后准星继续漂。
                aim_ctrl_.Reset();
                if (had_aim_target_) {
                    mouse_.ReleaseMouse();
                    had_aim_target_ = false;
                }
            }
        }

        const auto now = std::chrono::steady_clock::now();

        // ① 单点模式：dwell 到点 → 抬键（对应原版 sleep(30+rand()%20) 之后的 MouseLeftUp）
        if (trigger_release_pending_ && now >= trigger_release_tp_) {
            mouse_.MouseLeftUp();
            trigger_release_pending_ = false;
        }

        const int interval = UnifiedConfig::TRIGGER_INTERVAL;

        if (inside) {
            if (interval >= 0) {
                // 单点：按下期间不置 trigger_held_（原版 state.held 在这条路径上始终为 false）
                if (trigger_held_) {
                    mouse_.MouseLeftUp();
                    trigger_held_ = false;
                }
                // 上一次的 dwell 还没走完就不重复按
                if (!trigger_release_pending_) {
                    const auto elapsedMs =
                        std::chrono::duration_cast<std::chrono::milliseconds>(
                            now - last_trigger_click_tp_).count();
                    if (elapsedMs >= interval) {
                        trigger_count_++;
                        mouse_.MouseLeftDown();
                        trigger_release_pending_ = true;
                        trigger_release_tp_ = now + std::chrono::milliseconds(
                            UnifiedConfig::TRIGGER_DWELL_MIN +
                            (std::rand() % UnifiedConfig::TRIGGER_DWELL_RAND));
                        last_trigger_click_tp_ = now;
                    }
                }
            } else if (!trigger_held_) {
                // interval < 0：长按不放
                mouse_.MouseLeftDown();
                trigger_held_ = true;
            }
        } else if (trigger_held_) {
            // 离开判定框 → 立即抬键
            mouse_.MouseLeftUp();
            trigger_held_ = false;
        }
    }

    void PumpMessages() {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    UnifiedConfig cfg_;
    BotMode mode_;
    ScreenCapturer capturer_;
    cv::Rect crop_rect_;
    OnnxYoloDetector detector_;
    TriggerMouseController mouse_;
    AimController aim_ctrl_;
    ModeOverlay overlay_;

    bool stop_ = false;
    bool is_enabled_ = true;
    bool debug_open_ = UnifiedConfig::SHOW_DEBUG_INITIALLY;

    int detection_count_ = 0;
    int trigger_count_ = 0;
    int aim_confirm_ms_ = 0;       // 当前自瞄目标的确认已计时毫秒数（调试显示）

    // 「有靶 → 无靶」跳变标志：ReleaseMouse 只在跳变的那一帧调用，不再每帧调
    bool had_aim_target_ = false;

    // 扳机状态（对应 aim.cpp TriggerState，但 dwell 改成非阻塞）
    bool trigger_held_ = false;             // interval<0 长按中
    bool trigger_release_pending_ = false;  // 单点模式：已按下，等 dwell 到点抬键
    std::chrono::steady_clock::time_point trigger_release_tp_{};
    std::chrono::steady_clock::time_point last_trigger_click_tp_{};

    // AIM 自动开枪状态
    bool aim_fire_pending_up_ = false;                         // 已按下，等 dwell 到点抬键
    std::chrono::steady_clock::time_point aim_fire_up_tp_{};   // dwell 结束时刻
    std::chrono::steady_clock::time_point aim_next_shot_tp_{}; // 下一次允许按下的时刻
    // 本次按下所选定档的"抬键→下次按下"间隔；AimFireTick 在抬键时用它，
    // 因为那里拿不到当帧的 result（框宽已不可知）。按下时按框宽写好。
    int aim_next_interval_ms_ = UnifiedConfig::AIM_FIRE_INTERVAL;
    int aim_fire_count_ = 0;                                   // 累计开火发数

    std::optional<Detection> aim_target_;
    TriggerTarget last_trigger_;
    bool last_red_dot_ = false;    // 上一帧 ProcessTrigger 的红点判定（仅调试渲染用）
};

// -------------------- 入口 --------------------
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    SetDpiAwareness();

    UnifiedConfig cfg;
    try {
        UnifiedBot bot(cfg);
        bot.Run();
    } catch (const std::exception& e) {
        std::ostringstream oss;
        oss << "[FATAL] " << e.what() << "\n\n请将以下文件放到 exe 同目录：\n"
            << "  - onnxruntime.dll（与 onnxruntime.lib 匹配的版本）\n"
            << "  - opencv_worldXXX.dll / opencv_core4.dll / opencv_imgproc4.dll / opencv_highgui4.dll\n"
            << "  - wyhkm.dll（F:\\mouse\\wyhkm.dll）\n"
            << "  - 模型 ONNX（路径与 UnifiedConfig::model_path 一致）\n";
        const std::string msg = oss.str();
        MessageBoxA(nullptr, msg.c_str(), "UnifiedBot Error", MB_ICONERROR | MB_OK);
        return 1;
    }
    return 0;
}

/*
================
如何编译成 exe（Windows）
================

方式 A — CMake + Visual Studio（推荐）
------------------------------------------------------------
1) 安装：Visual Studio BuildTools「使用 C++ 的桌面开发」、CMake、vcpkg（含 OpenCV core/imgproc/highgui）
2) 使用项目根目录的 CMakeLists.txt
3) 打开「x64 Native Tools Command Prompt for VS」，执行：

    cd /d E:\work
    mkdir build-final && cd build-final
    cmake .. -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=D:/vcpkg/scripts/buildsystems/vcpkg.cmake
    cmake --build . --config Release

4) Release 输出的 FinalTriggerBot.exe 旁复制：
    onnxruntime.dll、opencv dll、模型 yolov8s.onnx
    （wyhkm.dll 从 F:\mouse\ 加载，无需复制）

方式 B — 仅 MSVC 命令行（无 CMake）
------------------------------------------------------------
在「x64 Native Tools」中替换你自己的 /I 与 /LIBPATH：

    cl /EHsc /std:c++17 /O2 /MD ^
       /I D:\vcpkg\installed\x64-windows\include\opencv4 ^
       /I E:\onnxruntime-win-x64-gpu-1.17.1\onnxruntime-win-x64-gpu-1.17.1\include ^
       FinalTriggerBot.cpp ^
       /link /LIBPATH:D:\vcpkg\installed\x64-windows\lib ^
       /LIBPATH:E:\onnxruntime-win-x64-gpu-1.17.1\onnxruntime-win-x64-gpu-1.17.1\lib ^
       opencv_core4.lib opencv_imgproc4.lib opencv_highgui4.lib ^
       onnxruntime.lib d3d11.lib dxgi.lib user32.lib gdi32.lib gdiplus.lib

热键说明
------------------------------------------------------------
F5  = 开关 Bot
0   = 切换模式 (AIM 自瞄 / TRIGGER 扳机)
9   = 开关调试预览窗口
END = 退出
AIM 模式下按住左键 = 暂停自瞄（含自动开枪）
TRIGGER 模式下按住 W/A/S/D = 暂停开火（自瞄移动不受影响）

Legal / ethics
------------------------------------------------------------
本项目仅用于技术学习与非对抗环境测试；将此类程序用于网络游戏作弊可能违反游戏条款与当地法律。
*/
