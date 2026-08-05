// UnifiedBot — C++ 移植自 first_all.py
// 双模式合一：自瞄(AIM) + 扳机(TRIGGER)
// DXGI 截屏 + OpenCV 预处理 + ONNX Runtime (CUDA EP) 推理 + wyhkm.dll 相对移动 + 左键点击
// GDI+ 屏幕左上角数字指示器 + OpenCV highgui 调试预览
//
// 热键：F5=开关  1=切换模式(AIM/TRIGGER/NORMAL)  9=调试预览  END=退出
// AIM 模式：锁头自瞄 + 几何补头（从身体推算头部），自动开枪（无需 Shift）
// TRIGGER 模式：自动扳机（无爆头限制）
// NORMAL 模式：正常游戏，无指示器，无任何干扰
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
#define HDT_MOUSE      3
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
typedef BOOL    (WINAPI* pHKMMoveR2)(void*, LONG, LONG);
typedef BOOL    (WINAPI* pHKMLeftClick)(void*);
typedef DWORD   (WINAPI* pHKMGetError)(void*);
typedef BOOL    (WINAPI* pHKMSetMode)(void*, DWORD, DWORD);
typedef BOOL    (WINAPI* pHKMSetMouseSpeed)(void*, DWORD);
typedef BOOL    (WINAPI* pHKMSetMouseInterval)(void*, DWORD, DWORD);
typedef BOOL    (WINAPI* pHKMSetMouseMoveTimeout)(void*, DWORD);
typedef BOOL    (WINAPI* pHKMReleaseMouse)(void*);

// -------------------- 三模式枚举 --------------------
enum class BotMode { AIM, TRIGGER, NORMAL };

// -------------------- 平滑自瞄配置（快速丝滑）--------------------
struct SmoothAimConfig {
    static constexpr double BASE_SMOOTHING = 0.65;      // 默认：快速响应
    static constexpr bool DISTANCE_ADAPTIVE = true;
    static constexpr double FAR_THRESHOLD = 100.0;
    static constexpr double MID_THRESHOLD = 40.0;
    static constexpr double NEAR_THRESHOLD = 15.0;
    static constexpr double FAR_SMOOTHING = 0.9;       // 远距离 → 快速拉近 + 丝滑
    static constexpr double MID_SMOOTHING = 0.88;       // 中距离 → 加速靠近
    static constexpr double CLOSE_SMOOTHING = 0.88;     // 近距离 → 快速微调
    static constexpr double NEAR_SMOOTHING = 0.98;      // 极近 → 迅速到位
    static constexpr double DEAD_ZONE = 0.8;            // 死区缩小到亚像素级，仅用于触发开枪判定
    static constexpr double MAX_MOVE_PER_STEP = 80.0;   // 单帧上限翻倍，减少削峰，移动更丝滑
    static constexpr bool SUBPIXEL_ACCUMULATION = true;

    // ---- 速度预测（已禁用：自身鼠标移动会导致预测器震荡）----
    static constexpr bool VELOCITY_PREDICTION_ENABLED = false;

    // ---- 粘连瞄准（消除准星抖动）----
    static constexpr bool STICKY_AIM_ENABLED = true;
    static constexpr double STICKY_RADIUS = 4.0;              // 进入此半径(pixels)不再微调

};

// -------------------- 统一配置（与 first_all.py TriggerConfig 一致）--------------------
struct UnifiedConfig {
    const wchar_t* model_path = L"yolov8s.onnx";
    static constexpr float CONFIDENCE_THRESHOLD = 0.4f;

    // AIM 模式
    static constexpr int AIM_CAPTURE_SIZE = 256;
    // TRIGGER 模式
    static constexpr int TRIGGER_CAPTURE_SIZE = 640;

    // 自瞄参数
    static constexpr double MOVE_INTERVAL = 0.008;       // ~120Hz，与帧率同步，避免移动节奏不规律导致卡顿
    static constexpr double AIM_CLICK_INTERVAL = 0.37;
    static constexpr int MOUSE_RESPONSE_WIDTH = 128;
    static constexpr int MOUSE_RESPONSE_HEIGHT = 128;
    static constexpr double FIRE_ALIGNMENT_TOLERANCE = 2.0;  // 放宽对齐容差，避免死区卡住
    static constexpr float AIM_OFFSET_Y_RATIO = -0.15f;    // 锁头：瞄准头部上方（负值=向上偏移）
    static constexpr float ENEMY_HEAD_SIZE_MULTIPLIER = 0.8f;
    static constexpr bool SMART_CLICK_DETECTION = false;  // 关闭：AIM 模式始终自动开枪，不检测鼠标按下状态
    static constexpr bool USE_GEOMETRIC_HEAD = true;       // 开启几何补头（无头检测时从身体推算头部）
    static constexpr float GEOMETRIC_HEAD_CONFIDENCE_THRESHOLD = 0.4f;  // 降低补头门槛
    static constexpr float HEAD_WIDTH_RATIO = 0.6f;
    static constexpr float HEAD_HEIGHT_RATIO = 0.6f;
    static constexpr float HEAD_OFFSET_Y = -0.4f;
    static constexpr float MIN_BODY_SIZE = 20.f;

    // 扳机参数
    static constexpr double TRIGGER_CLICK_INTERVAL = 0.1;
    static constexpr int TRIGGER_RADIUS = 15;
    static constexpr float ENEMY_HEIGHT_REDUCTION = 1.0f;
    static constexpr float ENEMY_HEAD_BOX_MULTIPLIER = 1.3f;
    // 取消爆头限制：扳机模式对所有检测到的目标都触发
    static constexpr double TRIGGER_DELAY = 0.05;   // 扳机延迟：目标须在准星内停留 50ms 才开枪

    // 性能
    static constexpr int FPS_LIMIT = 120;
    static constexpr bool USE_GPU = true;
    static constexpr bool USE_TENSORRT = false;   // 关闭 TensorRT，CUDA EP 稳定

    // 热键
    static constexpr int TOGGLE_KEY = VK_F5;
    static constexpr int MODE_SWITCH_KEY = 0x31;  // '1'
    static constexpr int EXIT_KEY = VK_END;
    static constexpr int DEBUG_TOGGLE_KEY = 0x39; // '9'
    static constexpr int AIM_ACTIVATE_KEY = VK_SHIFT;

    // 调试
    static constexpr bool SHOW_DEBUG_INITIALLY = false;
    static constexpr int DEBUG_WINDOW_SIZE = 640;

    // 类别
    static constexpr int ENEMY_CLASS_ID = 0;
    static constexpr int ENEMY_HEAD_CLASS_ID = 1;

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
        auto pSetSpeed        = (pHKMSetMouseSpeed)   GetProcAddress(hDll_, "HKMSetMouseSpeed");
        auto pSetInterval     = (pHKMSetMouseInterval) GetProcAddress(hDll_, "HKMSetMouseInterval");
        auto pSetTimeout      = (pHKMSetMouseMoveTimeout) GetProcAddress(hDll_, "HKMSetMouseMoveTimeout");

        pMoveR2_       = (pHKMMoveR2)       GetProcAddress(hDll_, "HKMMoveR2");
        pLeftClick_    = (pHKMLeftClick)    GetProcAddress(hDll_, "HKMLeftClick");
        pReleaseMouse_ = (pHKMReleaseMouse) GetProcAddress(hDll_, "HKMReleaseMouse");
        pClose_        = pClose;

        if (!pOpen || !pClose || !pMoveR2_ || !pLeftClick_ || !pSearchDevice || !pGetVersion) {
            FreeLibrary(hDll_); hDll_ = nullptr;
            throw std::runtime_error("wyhkm.dll exports missing");
        }

        // 版本
        DWORD ver = pGetVersion();
        std::cout << "[*] HKM 驱动版本: " << (ver >> 24) << "."
                  << ((ver >> 16) & 0xFF) << "." << (ver & 0xFFFF) << "\n";

        // 搜索设备
        DWORD dev_id = pSearchDevice(0x046D, 0xC084, HDT_MOUSE);
        if (dev_id == HKM_FAIL) {
            dev_id = pSearchDevice(0, 0, 0); // HDT_ALL
            if (dev_id == HKM_FAIL)
                throw std::runtime_error("未找到 HKM 设备");
        }
        std::cout << "    设备 ID: " << dev_id << "\n";

        // 打开
        hHandle_ = pOpen(dev_id, DPIM_CURRENT);
        if (!hHandle_) {
            DWORD err = pGetError(nullptr);
            std::ostringstream oss;
            oss << "打开设备失败: 0x" << std::hex << err;
            throw std::runtime_error(oss.str());
        }

        // 配置
        pSetSpeed(hHandle_, 5);
        pSetInterval(hHandle_, 1, 5);
        pSetTimeout(hHandle_, 50);   // ★ 50ms 短超时，避免 DLL 内部长时间阻塞主线程
        pSetMode_(hHandle_, HDEMI_MOVE, HDEMM_BASIC);  // ★ BASIC 1:1 直通模式，不缓冲移动指令

        std::cout << "    设备已配置 — wyhkm.dll move_r2 + LeftClick\n";

        last_move_tp_ = last_click_tp_ = std::chrono::steady_clock::now();
    }

    ~TriggerMouseController() {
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

    bool MoveRelative(int dx, int dy) {
        if (dx == 0 && dy == 0) return false;
        if (pMoveR2_) pMoveR2_(hHandle_, dx, dy);
        last_move_tp_ = std::chrono::steady_clock::now();
        return true;
    }

    void ReleaseMouse() {
        /// 清空 DLL 内部积压的移动指令，防止自瞄触发后鼠标持续漂移
        /// 先重置移动模式（取消 DLL 内部定时器/队列），再释放鼠标缓冲区
        if (pSetMode_)      pSetMode_(hHandle_, HDEMI_MOVE, HDEMM_BASIC);
        if (pReleaseMouse_) pReleaseMouse_(hHandle_);
    }

    bool TriggerPostMessageClick(double click_interval) {
        // HKM DLL 左键单击 — 替代 PostMessage
        if (pLeftClick_) pLeftClick_(hHandle_);
        last_click_tp_ = std::chrono::steady_clock::now();
        click_count_++;
        return true;
    }

    int GetClickCount() const { return click_count_; }
    std::chrono::steady_clock::time_point LastMoveTime() const { return last_move_tp_; }

private:
    static double SecondsSince(std::chrono::steady_clock::time_point t0) {
        using namespace std::chrono;
        return duration<double>(steady_clock::now() - t0).count();
    }

    HMODULE hDll_ = nullptr;
    void*  hHandle_ = nullptr;
    pHKMSetMode     pSetMode_ = nullptr;
    pHKMMoveR2      pMoveR2_ = nullptr;
    pHKMLeftClick   pLeftClick_ = nullptr;
    pHKMReleaseMouse pReleaseMouse_ = nullptr;
    pHKMClose       pClose_ = nullptr;
    std::chrono::steady_clock::time_point last_move_tp_{};
    std::chrono::steady_clock::time_point last_click_tp_{};
    int click_count_ = 0;
};

// -------------------- 平滑自瞄控制器（与 first_all.py _process_aim 一致）--------------------
class SmoothAimController {
public:
    SmoothAimController() = default;

    // 返回 (move_x, move_y, should_click)
    struct AimResult {
        int move_x = 0;
        int move_y = 0;
        bool should_click = false;
    };

    // 重置子像素累加器（切换目标/丢失目标时调用）
    void ResetAccumulators() {
        subpixel_rem_x_ = 0.0;
        subpixel_rem_y_ = 0.0;
    }

    AimResult Process(const Detection* target, float capture_w, float capture_h,
                      double alignment_tol, double click_interval,
                      TriggerMouseController& mouse) {
        AimResult result;
        if (!target) return result;

        float cx = capture_w * 0.5f;
        float cy = capture_h * 0.5f;
        float tx = target->center[0];
        float ty = target->center[1];
        double dx = tx - cx;
        double dy = ty - cy;

        double dist = std::sqrt(dx * dx + dy * dy);

        // 距离自适应平滑系数
        double smoothing;
        if (SmoothAimConfig::DISTANCE_ADAPTIVE) {
            if (dist > SmoothAimConfig::FAR_THRESHOLD)
                smoothing = SmoothAimConfig::FAR_SMOOTHING;
            else if (dist > SmoothAimConfig::MID_THRESHOLD)
                smoothing = SmoothAimConfig::MID_SMOOTHING;
            else if (dist > SmoothAimConfig::NEAR_THRESHOLD)
                smoothing = SmoothAimConfig::CLOSE_SMOOTHING;
            else
                smoothing = SmoothAimConfig::NEAR_SMOOTHING;
        } else {
            smoothing = SmoothAimConfig::BASE_SMOOTHING;
        }

        // ★ 粘连瞄准：准星已贴近目标时停止，消除检测噪声抖动
        if (SmoothAimConfig::STICKY_AIM_ENABLED && dist < SmoothAimConfig::STICKY_RADIUS) {
            result.move_x = 0;
            result.move_y = 0;
            (void)alignment_tol; (void)click_interval; (void)mouse;
            return result;
        }

        double mx = dx * smoothing;
        double my = dy * smoothing;

        // 单帧上限
        double mag = std::sqrt(mx * mx + my * my);
        if (mag > SmoothAimConfig::MAX_MOVE_PER_STEP) {
            double scale = SmoothAimConfig::MAX_MOVE_PER_STEP / mag;
            mx *= scale;
            my *= scale;
        }

        // 微小移动抑制：< 0.5px 丢弃
        if (mag < 0.5) {
            mx = 0; my = 0;
        }

        // 子像素累积
        if (SmoothAimConfig::SUBPIXEL_ACCUMULATION) {
            mx += subpixel_rem_x_;
            my += subpixel_rem_y_;
            result.move_x = (int)std::round(mx);
            result.move_y = (int)std::round(my);
            pending_rem_x_ = mx - result.move_x;
            pending_rem_y_ = my - result.move_y;
        } else {
            result.move_x = (int)std::round(mx);
            result.move_y = (int)std::round(my);
            pending_rem_x_ = 0.0;
            pending_rem_y_ = 0.0;
        }

        (void)alignment_tol;
        (void)click_interval;
        (void)mouse;

        return result;
    }

    // 在移动实际执行后调用，确认子像素余数更新
    void CommitAccumulators() {
        subpixel_rem_x_ = pending_rem_x_;
        subpixel_rem_y_ = pending_rem_y_;
    }

    // 在移动被跳过时调用，回滚子像素余数
    void RollbackAccumulators() {
        // 子像素余数保持不变，pending 丢弃
        pending_rem_x_ = 0.0;
        pending_rem_y_ = 0.0;
    }

private:
    double subpixel_rem_x_ = 0.0;
    double subpixel_rem_y_ = 0.0;
    double pending_rem_x_ = 0.0;
    double pending_rem_y_ = 0.0;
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

            float best_score = -1.f;
            int best_cls = 0;
            for (int c = 0; c < num_cls; ++c) {
                if (r[4 + c] > best_score) {
                    best_score = r[4 + c];
                    best_cls = c;
                }
            }
            if (best_score < conf_thresh) continue;

            // 与 first_all.py 一致的 bbox 调整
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
static const Detection* SelectAimTarget(const std::vector<Detection>& dets,
                                         float cx, float cy,
                                         float resp_w, float resp_h) {
    float rx1 = cx - resp_w * 0.5f;
    float ry1 = cy - resp_h * 0.5f;
    float rx2 = cx + resp_w * 0.5f;
    float ry2 = cy + resp_h * 0.5f;

    std::vector<const Detection*> in_range;
    for (const auto& d : dets) {
        if (d.class_id != UnifiedConfig::ENEMY_HEAD_CLASS_ID) continue;  // 锁头
        float tcx = d.center[0], tcy = d.center[1];
        if (tcx >= rx1 && tcx <= rx2 && tcy >= ry1 && tcy <= ry2)
            in_range.push_back(&d);
    }
    if (in_range.empty()) return nullptr;
    std::sort(in_range.begin(), in_range.end(), [](const Detection* a, const Detection* b) {
        return a->center[0] < b->center[0];
    });
    return in_range.front();
}

// -------------------- TRIGGER 目标检测（与 first_all.py _check_trigger_target 一致）--------------------
struct TriggerTarget {
    const Detection* det = nullptr;
    float distance = 0.f;
};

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

// -------------------- 调试渲染（OpenCV 绘制，与 first_all.py _render_debug 一致）--------------------
static cv::Mat RenderDebug(const cv::Mat& frame,
                            const std::vector<Detection>& detections,
                            const Detection* aim_target,
                            const TriggerTarget& trigger_info,
                            BotMode mode, int fps, int detect_count,
                            int trigger_count, int click_count,
                            bool is_enabled, int capture_w, int capture_h,
                            int debug_size) {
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
    } else if (mode == BotMode::TRIGGER) {
        int rpx = (int)(UnifiedConfig::TRIGGER_RADIUS * sfx);
        cv::circle(disp, cv::Point(cxd, cyd), rpx, cv::Scalar(255, 255, 0), 1);
        if (trigger_info.det) {
            char hit[128];
            snprintf(hit, sizeof(hit), "HIT: %s %.2f",
                     trigger_info.det->class_id == 1 ? "head" : "enemy",
                     trigger_info.det->confidence);
            cv::putText(disp, hit, cv::Point(cxd + 20, cyd - 10),
                        cv::FONT_HERSHEY_SIMPLEX, 0.6, cv::Scalar(0, 255, 255), 2);
        }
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
    snprintf(stats_str, sizeof(stats_str), "Trigger: %d  Click: %d", trigger_count, click_count);
    cv::putText(disp, stats_str, cv::Point(12, y), cv::FONT_HERSHEY_SIMPLEX, 0.45,
                cv::Scalar(255, 255, 255), 1);
    y += 20;
    char cap_str[32];
    snprintf(cap_str, sizeof(cap_str), "Capture: %dx%d", capture_w, capture_h);
    cv::putText(disp, cap_str, cv::Point(12, y), cv::FONT_HERSHEY_SIMPLEX, 0.45,
                cv::Scalar(180, 180, 180), 1);
    cv::putText(disp, "F5:ON/OFF | 1:Mode | 9:Debug | END:Exit",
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
        std::cout << "热键: F5=开关 | 1=模式(AIM/TRIGGER/NORMAL) | 9=调试 | END=退出\n";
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
        const auto frame_period = std::chrono::duration<double>(
            1.0 / double(std::max(1, cfg_.FPS_LIMIT)));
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
            {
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
                if (!is_enabled_) mouse_.ReleaseMouse();  // ★ 关闭 Bot 时清空 DLL 积压移动指令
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

            if (stop_) break;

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
                        last_trigger_, mode_, display_fps,
                        detection_count_, trigger_count_,
                        mouse_.GetClickCount(),
                        is_enabled_,
                        capturer_.GetCropWidth(), capturer_.GetCropHeight(),
                        UnifiedConfig::DEBUG_WINDOW_SIZE);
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

            next_frame_tp += frame_period_tp;
            auto frame_elapsed = std::chrono::steady_clock::now() - loop_start;
            if (frame_elapsed > std::chrono::duration_cast<
                    std::chrono::steady_clock::duration>(frame_period * 2.0)) {
                next_frame_tp = std::chrono::steady_clock::now() + frame_period_tp;
            }
        }

        std::cout << "\n退出中...\n";
    }

private:
    void SwitchMode() {
        // 三模式循环：AIM → TRIGGER → NORMAL → AIM
        switch (mode_) {
            case BotMode::AIM:     mode_ = BotMode::TRIGGER; break;
            case BotMode::TRIGGER: mode_ = BotMode::NORMAL;  break;
            case BotMode::NORMAL:  mode_ = BotMode::AIM;     break;
        }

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
        // 几何补头
        if (UnifiedConfig::USE_GEOMETRIC_HEAD) {
            AppendGeometricHeads(detections,
                                 (float)capturer_.GetCropWidth(),
                                 (float)capturer_.GetCropHeight());
        }

        float cx = capturer_.GetCropWidth() * 0.5f;
        float cy = capturer_.GetCropHeight() * 0.5f;

        const Detection* tgt = SelectAimTarget(
            detections, cx, cy,
            (float)UnifiedConfig::MOUSE_RESPONSE_WIDTH,
            (float)UnifiedConfig::MOUSE_RESPONSE_HEIGHT);

        if (!tgt) {
            aim_target_.reset();
            aim_ctrl_.ResetAccumulators();  // ★ 丢失目标时重置子像素累加器
            mouse_.ReleaseMouse();          // ★ 清空 DLL 积压移动指令，防止漂移
            return;
        }

        aim_target_ = *tgt;

        // 瞄准点：头部中心 + 偏移（锁头模式）
        float x1 = aim_target_->bbox[0], y1 = aim_target_->bbox[1];
        float x2 = aim_target_->bbox[2], y2 = aim_target_->bbox[3];
        float bh = aim_target_->bbox[3] - aim_target_->bbox[1];
        float adj_cx = (x1 + x2) * 0.5f;
        float adj_cy = (y1 + y2) * 0.5f + bh * UnifiedConfig::AIM_OFFSET_Y_RATIO;

        // ★ 始终平滑移动到精确瞄准点，由 Process 统一判定对齐+开枪
        // Process 内部有 crosshair_in_bbox(严格) + aligned(容差2px) 双重校验
        // 不再提前停止，避免"移到头旁边就停"的问题
        aim_target_->center[0] = adj_cx;
        aim_target_->center[1] = adj_cy;

        auto result = aim_ctrl_.Process(
            &aim_target_.value(), (float)capturer_.GetCropWidth(),
            (float)capturer_.GetCropHeight(),
            UnifiedConfig::FIRE_ALIGNMENT_TOLERANCE,
            UnifiedConfig::AIM_CLICK_INTERVAL,
            mouse_);

        // ★ 只有移动实际执行时才提交子像素余数，否则回滚
        bool move_executed = false;
        if (result.move_x != 0 || result.move_y != 0) {
            if (mouse_.ReadyForMove(UnifiedConfig::MOVE_INTERVAL, false)) {
                mouse_.MoveRelative(result.move_x, result.move_y);
                move_executed = true;
            }
        }

        if (move_executed) {
            aim_ctrl_.CommitAccumulators();
        } else {
            aim_ctrl_.RollbackAccumulators();
        }

        // AIM 模式已移除自动开枪：不再调用 TriggerPostMessageClick
    }

    void ProcessTrigger(std::vector<Detection>& detections, const cv::Mat& frame) {
        (void)frame;
        float cx = capturer_.GetCropWidth() * 0.5f;
        float cy = capturer_.GetCropHeight() * 0.5f;

        auto tgt = CheckTriggerTarget(detections, cx, cy);

        last_trigger_ = tgt;

        if (tgt.det) {
            // 目标首次进入准星时记录时间（用于扳机延迟）
            if (trigger_target_first_tp_ == std::chrono::steady_clock::time_point{}) {
                trigger_target_first_tp_ = std::chrono::steady_clock::now();
            }
            trigger_count_++;
            double held = std::chrono::duration<double>(
                std::chrono::steady_clock::now() - trigger_target_first_tp_).count();
            // ★ 扳机模式：WASD 按下不触发 + 目标须在准星内停留 ≥ TRIGGER_DELAY
            if (!mouse_.IsWASDAnyDown() &&
                held >= UnifiedConfig::TRIGGER_DELAY &&
                mouse_.ReadyForClick(UnifiedConfig::TRIGGER_CLICK_INTERVAL,
                                      UnifiedConfig::SMART_CLICK_DETECTION)) {
                mouse_.TriggerPostMessageClick(UnifiedConfig::TRIGGER_CLICK_INTERVAL);
            }
        } else {
            trigger_target_first_tp_ = {};  // 目标丢失，重置延迟计时
            mouse_.ReleaseMouse();          // ★ 无目标时清空 DLL 积压移动指令，防止漂移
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
    SmoothAimController aim_ctrl_;
    ModeOverlay overlay_;

    bool stop_ = false;
    bool is_enabled_ = true;
    bool debug_open_ = UnifiedConfig::SHOW_DEBUG_INITIALLY;

    int detection_count_ = 0;
    int trigger_count_ = 0;

    std::optional<Detection> aim_target_;
    TriggerTarget last_trigger_;
    std::chrono::steady_clock::time_point trigger_target_first_tp_{};  // 扳机延迟：目标首次进入准星的时间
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
1   = 切换模式 (AIM 自瞄 / TRIGGER 扳机)
9   = 开关调试预览窗口
END = 退出
AIM 模式下按住 Shift = 触发自瞄

Legal / ethics
------------------------------------------------------------
本项目仅用于技术学习与非对抗环境测试；将此类程序用于网络游戏作弊可能违反游戏条款与当地法律。
*/
