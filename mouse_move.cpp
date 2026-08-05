/**
 * mouse_move.cpp — 基于 HKM.h 的鼠标移动示例程序
 *
 * 编译 (MSVC):
 *   cl /EHsc /std:c++17 mouse_move.cpp /link wyhkm.lib
 *
 * 或直接用 DLL:
 *   cl /EHsc /std:c++17 mouse_move.cpp
 *   (运行时需要 wyhkm.dll 在同一目录)
 *
 * 功能:
 *   - 搜索 HID 鼠标设备并打开
 *   - 绝对移动 (MoveTo)
 *   - 相对移动 (MoveR / MoveR2 / MoveRP)
 *   - 鼠标点击 (单击/双击)
 *   - 滚轮操作
 *   - 拖拽操作
 *   - 圆形/直线轨迹移动
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cmath>
#include <cstdlib>

// ============================================================
// 动态加载 HKM DLL (不依赖 .lib 文件)
// ============================================================

typedef DWORD  (WINAPI* PFN_HKMGetVersion)(void);
typedef DWORD  (WINAPI* PFN_HKMSearchDevice)(DWORD, DWORD, DWORD);
typedef LPVOID (WINAPI* PFN_HKMOpen)(DWORD, DWORD);
typedef BOOL   (WINAPI* PFN_HKMClose)(LPVOID);
typedef BOOL   (WINAPI* PFN_HKMIsOpen)(LPVOID, DWORD);
typedef DWORD  (WINAPI* PFN_HKMGetMouseMode)(LPVOID);
typedef BOOL   (WINAPI* PFN_HKMGetCursorPos)(LPVOID, LPLONG, LPLONG);
typedef BOOL   (WINAPI* PFN_HKMSetMode)(LPVOID, DWORD, DWORD);
typedef BOOL   (WINAPI* PFN_HKMSetMouseInterval)(LPVOID, DWORD, DWORD);
typedef BOOL   (WINAPI* PFN_HKMSetAbsMouseScrnRes)(LPVOID, long, long);
typedef BOOL   (WINAPI* PFN_HKMSetMouseSpeed)(LPVOID, DWORD);
typedef BOOL   (WINAPI* PFN_HKMSetMouseMoveTimeout)(LPVOID, DWORD);
typedef BOOL   (WINAPI* PFN_HKMSetMousePosPrecision)(LPVOID, DWORD);
typedef BOOL   (WINAPI* PFN_HKMSetMousePosMaxOffset)(LPVOID, DWORD);
typedef BOOL   (WINAPI* PFN_HKMMoveTo)(LPVOID, long, long);
typedef BOOL   (WINAPI* PFN_HKMMoveR)(LPVOID, long, long);
typedef BOOL   (WINAPI* PFN_HKMMoveR2)(LPVOID, long, long);
typedef BOOL   (WINAPI* PFN_HKMMoveRP)(LPVOID, long, long);
typedef BOOL   (WINAPI* PFN_HKMLeftClick)(LPVOID);
typedef BOOL   (WINAPI* PFN_HKMRightClick)(LPVOID);
typedef BOOL   (WINAPI* PFN_HKMMiddleClick)(LPVOID);
typedef BOOL   (WINAPI* PFN_HKMLeftDoubleClick)(LPVOID);
typedef BOOL   (WINAPI* PFN_HKMLeftDown)(LPVOID);
typedef BOOL   (WINAPI* PFN_HKMLeftUp)(LPVOID);
typedef BOOL   (WINAPI* PFN_HKMRightDown)(LPVOID);
typedef BOOL   (WINAPI* PFN_HKMRightUp)(LPVOID);
typedef BOOL   (WINAPI* PFN_HKMMouseWheel)(LPVOID, long);
typedef BOOL   (WINAPI* PFN_HKMMouseWheelP)(LPVOID, long);
typedef DWORD  (WINAPI* PFN_HKMGetError)(LPVOID);
typedef BOOL   (WINAPI* PFN_HKMReleaseMouse)(LPVOID);
typedef BOOL   (WINAPI* PFN_HKMReleaseKeyboard)(LPVOID);
typedef BOOL   (WINAPI* PFN_HKMIsMouseButtonDown)(LPVOID, DWORD);

// HKM.h 常量
#ifndef HDT_MOUSE
#define HDT_MOUSE   3
#endif
#ifndef HMT_REL
#define HMT_REL     1
#endif
#ifndef HMT_ABS
#define HMT_ABS     2
#endif
#ifndef HMT_RA
#define HMT_RA      3
#endif
#ifndef HDEMI_MOVE
#define HDEMI_MOVE  0x02
#endif
#ifndef HDEMM_DEFAULT
#define HDEMM_DEFAULT   0x00
#endif
#ifndef HDEMM_QUICK
#define HDEMM_QUICK     0x01
#endif
#ifndef HDEMM_ABS
#define HDEMM_ABS       0x02
#endif
#ifndef HDEMM_BASIC
#define HDEMM_BASIC     0x04
#endif
#ifndef HDEMM_SHIFT
#define HDEMM_SHIFT     0x00
#endif
#ifndef HDEMM_UNIFORM
#define HDEMM_UNIFORM   0x08
#endif
#ifndef HDEMM_ASSIGN
#define HDEMM_ASSIGN    0x10
#endif
#ifndef DPIM_DISABLE
#define DPIM_DISABLE    3
#endif
#ifndef DPIM_CURRENT
#define DPIM_CURRENT    4
#endif
#ifndef MSI_LBTN
#define MSI_LBTN    0
#endif
#ifndef MSI_RBTN
#define MSI_RBTN    1
#endif
#ifndef MSI_MBTN
#define MSI_MBTN    2
#endif
#ifndef HE_SUCCESS
#define HE_SUCCESS  0x0000
#endif

// ============================================================
// HKM 运行时封装
// ============================================================
struct HKM {
    HMODULE    dll    = nullptr;
    LPVOID     device = nullptr;
    DWORD      devId  = 0;

    // 函数指针
    PFN_HKMGetVersion            GetVersion           = nullptr;
    PFN_HKMSearchDevice          SearchDevice         = nullptr;
    PFN_HKMOpen                  Open                 = nullptr;
    PFN_HKMClose                 Close                = nullptr;
    PFN_HKMIsOpen                IsOpen               = nullptr;
    PFN_HKMGetMouseMode          GetMouseMode         = nullptr;
    PFN_HKMGetCursorPos          GetCursorPos         = nullptr;
    PFN_HKMSetMode               SetMode              = nullptr;
    PFN_HKMSetMouseInterval      SetMouseInterval     = nullptr;
    PFN_HKMSetAbsMouseScrnRes    SetAbsMouseScrnRes   = nullptr;
    PFN_HKMSetMouseSpeed         SetMouseSpeed        = nullptr;
    PFN_HKMSetMouseMoveTimeout   SetMouseMoveTimeout  = nullptr;
    PFN_HKMSetMousePosPrecision  SetMousePosPrecision = nullptr;
    PFN_HKMSetMousePosMaxOffset  SetMousePosMaxOffset = nullptr;
    PFN_HKMMoveTo                MoveTo               = nullptr;
    PFN_HKMMoveR                 MoveR                = nullptr;
    PFN_HKMMoveR2                MoveR2               = nullptr;
    PFN_HKMMoveRP                MoveRP               = nullptr;
    PFN_HKMLeftClick             LeftClick            = nullptr;
    PFN_HKMRightClick            RightClick           = nullptr;
    PFN_HKMMiddleClick           MiddleClick          = nullptr;
    PFN_HKMLeftDoubleClick       LeftDoubleClick      = nullptr;
    PFN_HKMLeftDown              LeftDown             = nullptr;
    PFN_HKMLeftUp                LeftUp               = nullptr;
    PFN_HKMRightDown             RightDown            = nullptr;
    PFN_HKMRightUp               RightUp              = nullptr;
    PFN_HKMMouseWheel            MouseWheel           = nullptr;
    PFN_HKMMouseWheelP           MouseWheelP          = nullptr;
    PFN_HKMGetError              GetError             = nullptr;
    PFN_HKMReleaseMouse          ReleaseMouse         = nullptr;
    PFN_HKMReleaseKeyboard       ReleaseKeyboard      = nullptr;
    PFN_HKMIsMouseButtonDown     IsMouseButtonDown    = nullptr;
};

// 从 DLL 加载所有函数
bool HKM_LoadFunctions(HKM& hkm) {
#define LOAD(fn)                                        \
    hkm.fn = (PFN_##fn)GetProcAddress(hkm.dll, #fn);    \
    if (!hkm.fn) {                                      \
        printf("[!] 无法加载函数: " #fn "\n");            \
        return false;                                   \
    }

    LOAD(HKMGetVersion);
    LOAD(HKMSearchDevice);
    LOAD(HKMOpen);
    LOAD(HKMClose);
    LOAD(HKMIsOpen);
    LOAD(HKMGetMouseMode);
    LOAD(HKMGetCursorPos);
    LOAD(HKMSetMode);
    LOAD(HKMSetMouseInterval);
    LOAD(HKMSetAbsMouseScrnRes);
    LOAD(HKMSetMouseSpeed);
    LOAD(HKMSetMouseMoveTimeout);
    LOAD(HKMSetMousePosPrecision);
    LOAD(HKMSetMousePosMaxOffset);
    LOAD(HKMMoveTo);
    LOAD(HKMMoveR);
    LOAD(HKMMoveR2);
    LOAD(HKMMoveRP);
    LOAD(HKMLeftClick);
    LOAD(HKMRightClick);
    LOAD(HKMMiddleClick);
    LOAD(HKMLeftDoubleClick);
    LOAD(HKMLeftDown);
    LOAD(HKMLeftUp);
    LOAD(HKMRightDown);
    LOAD(HKMRightUp);
    LOAD(HKMMouseWheel);
    LOAD(HKMMouseWheelP);
    LOAD(HKMGetError);
    LOAD(HKMReleaseMouse);
    LOAD(HKMReleaseKeyboard);
    LOAD(HKMIsMouseButtonDown);

#undef LOAD
    return true;
}

// 初始化: 加载 DLL, 搜索设备, 打开设备
bool HKM_Init(HKM& hkm, DWORD vid = 0, DWORD pid = 0) {
    // 1. 加载 DLL
    hkm.dll = LoadLibraryW(L"wyhkm.dll");
    if (!hkm.dll) {
        printf("[!] 无法加载 wyhkm.dll (错误码: %lu)\n", GetLastError());
        printf("[!] 请确保 wyhkm.dll 在当前目录或系统 PATH 中\n");
        return false;
    }

    if (!HKM_LoadFunctions(hkm)) {
        FreeLibrary(hkm.dll);
        hkm.dll = nullptr;
        return false;
    }

    // 2. 版本信息
    DWORD ver = hkm.GetVersion();
    printf("[*] HKM 驱动版本: %lu.%lu.%lu\n",
           ver >> 24, (ver >> 16) & 0xFF, ver & 0xFFFF);

    // 3. 搜索鼠标设备
    hkm.devId = hkm.SearchDevice(vid, pid, HDT_MOUSE);
    if (hkm.devId == (DWORD)-1) {  // HKM_FAIL
        printf("[!] 未找到鼠标设备 (VID=0x%04X, PID=0x%04X)\n", vid, pid);
        printf("[!] 尝试无参数搜索...\n");
        // 尝试搜索全部设备
        hkm.devId = hkm.SearchDevice(0, 0, HDT_ALL);
        if (hkm.devId == (DWORD)-1) {
            printf("[!] 未找到任何 HKM 设备, 请确认硬件已连接\n");
            FreeLibrary(hkm.dll);
            hkm.dll = nullptr;
            return false;
        }
    }
    printf("[*] 找到设备 ID: %lu\n", hkm.devId);

    // 4. 打开设备
    hkm.device = hkm.Open(hkm.devId, DPIM_CURRENT);
    if (!hkm.device) {
        printf("[!] 打开设备失败 (错误码: 0x%04X)\n", hkm.GetError(nullptr));
        FreeLibrary(hkm.dll);
        hkm.dll = nullptr;
        return false;
    }
    printf("[*] 设备已打开\n");

    // 5. 检查鼠标模式
    DWORD mode = hkm.GetMouseMode(hkm.device);
    printf("[*] 当前鼠标模式: ");
    switch (mode) {
        case 0:  printf("无鼠标\n"); break;
        case 1:  printf("相对移动\n"); break;
        case 2:  printf("绝对移动\n"); break;
        case 3:  printf("相对+绝对移动\n"); break;
        case 5:  printf("相对游戏模式\n"); break;
        case 7:  printf("相对游戏+绝对移动\n"); break;
        default: printf("未知 (%lu)\n", mode); break;
    }

    return true;
}

// 释放资源
void HKM_Cleanup(HKM& hkm) {
    if (hkm.device) {
        hkm.Close(hkm.device);
        printf("[*] 设备已关闭\n");
        hkm.device = nullptr;
    }
    if (hkm.dll) {
        FreeLibrary(hkm.dll);
        hkm.dll = nullptr;
    }
}

// ============================================================
// 鼠标操作辅助函数
// ============================================================

// 获取屏幕大小
void GetScreenSize(long& w, long& h) {
    w = GetSystemMetrics(SM_CXSCREEN);
    h = GetSystemMetrics(SM_CYSCREEN);
}

// 移动鼠标到绝对位置
bool Mouse_MoveTo(HKM& hkm, long x, long y) {
    return hkm.MoveTo(hkm.device, x, y);
}

// 相对移动鼠标
bool Mouse_MoveR(HKM& hkm, long dx, long dy) {
    return hkm.MoveR(hkm.device, dx, dy);
}

// 高精度相对移动
bool Mouse_MoveRP(HKM& hkm, long dx, long dy) {
    return hkm.MoveRP(hkm.device, dx, dy);
}

// 鼠标左键单击
bool Mouse_LeftClick(HKM& hkm) {
    return hkm.LeftClick(hkm.device);
}

// 鼠标右键单击
bool Mouse_RightClick(HKM& hkm) {
    return hkm.RightClick(hkm.device);
}

// 鼠标中键单击
bool Mouse_MiddleClick(HKM& hkm) {
    return hkm.MiddleClick(hkm.device);
}

// 鼠标左键双击
bool Mouse_LeftDoubleClick(HKM& hkm) {
    return hkm.LeftDoubleClick(hkm.device);
}

// 鼠标左键按下
bool Mouse_LeftDown(HKM& hkm) {
    return hkm.LeftDown(hkm.device);
}

// 鼠标左键抬起
bool Mouse_LeftUp(HKM& hkm) {
    return hkm.LeftUp(hkm.device);
}

// 滚轮滚动 (正=向上, 负=向下)
bool Mouse_Wheel(HKM& hkm, long count) {
    return hkm.MouseWheel(hkm.device, count);
}

// 检查鼠标按键状态
bool Mouse_IsButtonDown(HKM& hkm, DWORD btn) {
    return hkm.IsMouseButtonDown(hkm.device, btn);
}

// 获取当前鼠标位置
bool Mouse_GetPos(HKM& hkm, long& x, long& y) {
    return hkm.GetCursorPos(hkm.device, &x, &y);
}

// 设置鼠标速度 (1-10 或其他驱动支持的值)
void Mouse_SetSpeed(HKM& hkm, DWORD speed) {
    hkm.SetMouseSpeed(hkm.device, speed);
}

// 设置绝对移动的屏幕分辨率
void Mouse_SetScreenRes(HKM& hkm, long w, long h) {
    hkm.SetAbsMouseScrnRes(hkm.device, w, h);
}

// 设置移动模式
void Mouse_SetMoveMode(HKM& hkm, DWORD mode) {
    // 常用 mode:
    // HDEMM_DEFAULT (0x00) — 默认
    // HDEMM_QUICK   (0x01) — 快速移动
    // HDEMM_ABS     (0x02) — 绝对位置移动
    // HDEMM_BASIC   (0x04) — 基础模式 1:1
    hkm.SetMode(hkm.device, HDEMI_MOVE, mode);
}

// ============================================================
// 轨迹移动演示
// ============================================================

// 直线移动到目标位置 (分步相对移动, 模拟平滑轨迹)
void Mouse_MoveToSmooth(HKM& hkm, long targetX, long targetY, int steps = 50) {
    long curX, curY;
    if (!Mouse_GetPos(hkm, curX, curY)) {
        printf("[!] 无法获取当前位置\n");
        return;
    }

    long startX = curX, startY = curY;
    double stepX = (double)(targetX - startX) / steps;
    double stepY = (double)(targetY - startY) / steps;

    for (int i = 0; i < steps; i++) {
        long nextX = startX + (long)(stepX * (i + 1));
        long nextY = startY + (long)(stepY * (i + 1));
        hkm.MoveTo(hkm.device, nextX, nextY);
        Sleep(5);  // 5ms 间隔
    }
    printf("[*] 平滑移动完成: (%ld, %ld) -> (%ld, %ld)\n",
           startX, startY, targetX, targetY);
}

// 画圆轨迹
void Mouse_DrawCircle(HKM& hkm, long cx, long cy, long radius, int points = 72) {
    printf("[*] 开始画圆: 圆心(%ld, %ld), 半径=%ld, 点数=%d\n", cx, cy, radius, points);

    for (int i = 0; i <= points; i++) {
        double angle = 2.0 * 3.14159265358979323846 * i / points;
        long x = cx + (long)(radius * cos(angle));
        long y = cy + (long)(radius * sin(angle));
        hkm.MoveTo(hkm.device, x, y);
        Sleep(8);
    }
    printf("[*] 画圆完成\n");
}

// 画矩形轨迹
void Mouse_DrawRect(HKM& hkm, long x1, long y1, long x2, long y2, int stepsPerSide = 20) {
    printf("[*] 开始画矩形: (%ld,%ld) -> (%ld,%ld)\n", x1, y1, x2, y2);

    // 上边
    for (int i = 0; i <= stepsPerSide; i++) {
        long x = x1 + (x2 - x1) * i / stepsPerSide;
        hkm.MoveTo(hkm.device, x, y1);
        Sleep(5);
    }
    // 右边
    for (int i = 0; i <= stepsPerSide; i++) {
        long y = y1 + (y2 - y1) * i / stepsPerSide;
        hkm.MoveTo(hkm.device, x2, y);
        Sleep(5);
    }
    // 下边
    for (int i = 0; i <= stepsPerSide; i++) {
        long x = x2 + (x1 - x2) * i / stepsPerSide;
        hkm.MoveTo(hkm.device, x, y2);
        Sleep(5);
    }
    // 左边
    for (int i = 0; i <= stepsPerSide; i++) {
        long y = y2 + (y1 - y2) * i / stepsPerSide;
        hkm.MoveTo(hkm.device, x1, y);
        Sleep(5);
    }
    printf("[*] 画矩形完成\n");
}

// ============================================================
// 演示函数
// ============================================================

void Demo_BasicMove(HKM& hkm) {
    printf("\n===== 基础移动演示 =====\n");
    long w, h;
    GetScreenSize(w, h);
    printf("[*] 屏幕分辨率: %ld x %ld\n", w, h);

    // 设置移动模式为默认
    Mouse_SetMoveMode(hkm, HDEMM_DEFAULT);

    // 移动到屏幕左上角
    printf("[*] 移动到 (100, 100)\n");
    Mouse_MoveTo(hkm, 100, 100);
    Sleep(300);

    // 相对移动
    printf("[*] 相对移动 (+200, 0)\n");
    Mouse_MoveR(hkm, 200, 0);
    Sleep(300);

    // 相对移动
    printf("[*] 相对移动 (0, +200)\n");
    Mouse_MoveR(hkm, 0, 200);
    Sleep(300);

    // 移动到屏幕中心
    printf("[*] 移动到屏幕中心 (%ld, %ld)\n", w / 2, h / 2);
    Mouse_MoveTo(hkm, w / 2, h / 2);
    Sleep(300);
}

void Demo_Click(HKM& hkm) {
    printf("\n===== 点击演示 =====\n");

    printf("[*] 左键单击\n");
    Mouse_LeftClick(hkm);
    Sleep(200);

    printf("[*] 右键单击\n");
    Mouse_RightClick(hkm);
    Sleep(200);

    printf("[*] 中键单击\n");
    Mouse_MiddleClick(hkm);
    Sleep(200);

    printf("[*] 左键双击\n");
    Mouse_LeftDoubleClick(hkm);
    Sleep(300);
}

void Demo_Drag(HKM& hkm) {
    printf("\n===== 拖拽演示 =====\n");

    long w, h;
    GetScreenSize(w, h);

    // 移动到起始位置
    Mouse_MoveTo(hkm, 200, 200);
    Sleep(100);

    // 按下左键
    printf("[*] 左键按下 + 拖拽到 (500, 400)\n");
    Mouse_LeftDown(hkm);
    Sleep(50);

    // 拖拽
    Mouse_MoveToSmooth(hkm, 500, 400, 30);
    Sleep(50);

    // 释放
    Mouse_LeftUp(hkm);
    printf("[*] 左键释放, 拖拽完成\n");
    Sleep(300);
}

void Demo_Wheel(HKM& hkm) {
    printf("\n===== 滚轮演示 =====\n");

    printf("[*] 向上滚动 3 格\n");
    Mouse_Wheel(hkm, 3);
    Sleep(200);

    printf("[*] 向下滚动 3 格\n");
    Mouse_Wheel(hkm, -3);
    Sleep(200);
}

void Demo_Trajectory(HKM& hkm) {
    printf("\n===== 轨迹演示 =====\n");

    long w, h;
    GetScreenSize(w, h);

    // 平滑直线
    printf("[*] 平滑移动到 (600, 400)\n");
    Mouse_MoveToSmooth(hkm, 600, 400, 50);
    Sleep(300);

    // 画圆
    Mouse_DrawCircle(hkm, w / 2, h / 2, 150, 60);
    Sleep(300);

    // 画矩形
    Mouse_DrawRect(hkm, 300, 200, 700, 500, 30);
    Sleep(300);
}

// ============================================================
// 主入口
// ============================================================

int main(int argc, char* argv[]) {
    printf("========================================\n");
    printf("  HKM 鼠标移动演示程序\n");
    printf("  基于 wyhkm.dll + HKM.h\n");
    printf("========================================\n\n");

    HKM hkm;
    // VID=0x046D (Logitech), PID=0xC084 — 来自 mouse.md
    if (!HKM_Init(hkm, 0x046D, 0xC084)) {
        printf("[!] 初始化失败, 程序退出\n");
        system("pause");
        return 1;
    }

    // 可选: 设置鼠标速度
    Mouse_SetSpeed(hkm, 5);

    // 可选: 设置鼠标按键间隔 (最小/最大 毫秒)
    hkm.SetMouseInterval(hkm.device, 10, 30);

    // 可选: 设置超时
    hkm.SetMouseMoveTimeout(hkm.device, 5000);

    // --- 运行演示 ---

    if (argc > 1) {
        // 命令行模式: 根据参数执行不同操作
        const char* cmd = argv[1];

        if (strcmp(cmd, "move") == 0 && argc >= 4) {
            long x = atol(argv[2]);
            long y = atol(argv[3]);
            printf("[*] 移动鼠标到 (%ld, %ld)\n", x, y);
            Mouse_MoveTo(hkm, x, y);

        } else if (strcmp(cmd, "click") == 0) {
            Mouse_LeftClick(hkm);
            printf("[*] 左键单击\n");

        } else if (strcmp(cmd, "rclick") == 0) {
            Mouse_RightClick(hkm);
            printf("[*] 右键单击\n");

        } else if (strcmp(cmd, "dclick") == 0) {
            Mouse_LeftDoubleClick(hkm);
            printf("[*] 左键双击\n");

        } else if (strcmp(cmd, "drag") == 0 && argc >= 6) {
            long x1 = atol(argv[2]), y1 = atol(argv[3]);
            long x2 = atol(argv[4]), y2 = atol(argv[5]);
            Mouse_MoveTo(hkm, x1, y1);
            Sleep(50);
            Mouse_LeftDown(hkm);
            Sleep(30);
            Mouse_MoveToSmooth(hkm, x2, y2, 30);
            Sleep(30);
            Mouse_LeftUp(hkm);
            printf("[*] 拖拽完成: (%ld,%ld) -> (%ld,%ld)\n", x1, y1, x2, y2);

        } else if (strcmp(cmd, "wheel") == 0 && argc >= 3) {
            long n = atol(argv[2]);
            Mouse_Wheel(hkm, n);
            printf("[*] 滚轮: %ld\n", n);

        } else if (strcmp(cmd, "circle") == 0) {
            long w, h;
            GetScreenSize(w, h);
            Mouse_DrawCircle(hkm, w / 2, h / 2, 150, 60);

        } else if (strcmp(cmd, "rect") == 0) {
            Mouse_DrawRect(hkm, 300, 200, 700, 500, 30);

        } else if (strcmp(cmd, "smooth") == 0 && argc >= 4) {
            long x = atol(argv[2]);
            long y = atol(argv[3]);
            Mouse_MoveToSmooth(hkm, x, y, 50);

        } else if (strcmp(cmd, "rmove") == 0 && argc >= 4) {
            long dx = atol(argv[2]);
            long dy = atol(argv[3]);
            Mouse_MoveR(hkm, dx, dy);
            printf("[*] 相对移动: (%+ld, %+ld)\n", dx, dy);

        } else if (strcmp(cmd, "pos") == 0) {
            long x, y;
            if (Mouse_GetPos(hkm, x, y)) {
                printf("[*] 当前鼠标位置: (%ld, %ld)\n", x, y);
            }

        } else {
            printf("用法:\n");
            printf("  mouse_move.exe move <x> <y>       — 绝对移动\n");
            printf("  mouse_move.exe rmove <dx> <dy>    — 相对移动\n");
            printf("  mouse_move.exe smooth <x> <y>     — 平滑移动\n");
            printf("  mouse_move.exe click              — 左键单击\n");
            printf("  mouse_move.exe rclick             — 右键单击\n");
            printf("  mouse_move.exe dclick             — 左键双击\n");
            printf("  mouse_move.exe drag <x1> <y1> <x2> <y2> — 拖拽\n");
            printf("  mouse_move.exe wheel <n>          — 滚轮\n");
            printf("  mouse_move.exe circle             — 画圆\n");
            printf("  mouse_move.exe rect               — 画矩形\n");
            printf("  mouse_move.exe pos                — 获取位置\n");
        }
    } else {
        // 默认: 运行完整演示
        printf("[*] 运行完整演示...\n");
        printf("[*] 注意: 鼠标将会自动移动! 请勿操作鼠标.\n");
        Sleep(1000);

        Demo_BasicMove(hkm);
        Demo_Click(hkm);
        Demo_Drag(hkm);
        Demo_Wheel(hkm);
        Demo_Trajectory(hkm);
    }

    printf("\n[*] 演示结束\n");
    HKM_Cleanup(hkm);

    if (argc <= 1) {
        system("pause");
    }
    return 0;
}
