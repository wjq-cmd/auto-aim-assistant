"""
mouse_move.py — 基于 wyhkm.dll + HKM.h 的 Python 鼠标移动测试
用法: 直接运行即可，或 python mouse_move.py <命令>
"""
import ctypes
from ctypes import wintypes
import sys
import math
import time

# ============================================================
# 常量定义 (来自 HKM.h)
# ============================================================
HKM_FAIL = 0xFFFFFFFF

HDT_ALL   = 0
HDT_KM    = 1
HDT_KEY   = 2
HDT_MOUSE = 3

HKT_NONE = 0
HKT_NORM = 1
HKT_GAME = 5

HMT_NONE = 0
HMT_REL  = 1
HMT_ABS  = 2
HMT_RA   = 3
HMT_GR   = 5
HMT_GRA  = 7

HDEMI_MOVE  = 0x02
HDEMI_WHEEL = 0x03
HDEMI_STR   = 0x04
HDEMI_SYNC  = 0x05
HDEMI_RND   = 0x06
HDEMI_DELAY = 0x07
HDEMI_FUN   = 0x20

HDEMM_DEFAULT = 0x00
HDEMM_QUICK   = 0x01
HDEMM_ABS     = 0x02
HDEMM_BASIC   = 0x04
HDEMM_SHIFT   = 0x00
HDEMM_UNIFORM = 0x08
HDEMM_ASSIGN  = 0x10

DPIM_PHYSICAL = 0
DPIM_SYSTEM   = 1
DPIM_UNAWARE  = 2
DPIM_DISABLE  = 3
DPIM_CURRENT  = 4

MSI_LBTN   = 0
MSI_RBTN   = 1
MSI_MBTN   = 2
MSI_XB1BTN = 3
MSI_XB2BTN = 4

HE_SUCCESS = 0x0000

# ============================================================
# 加载 DLL
# ============================================================
dll = ctypes.WinDLL(r"F:\mouse\wyhkm.dll")

# ============================================================
# 函数签名声明
# ============================================================

# HKMGetVersion
dll.HKMGetVersion.restype = wintypes.DWORD

# HKMSearchDevice
dll.HKMSearchDevice.argtypes = [wintypes.DWORD, wintypes.DWORD, wintypes.DWORD]
dll.HKMSearchDevice.restype = wintypes.DWORD

# HKMOpen
dll.HKMOpen.argtypes = [wintypes.DWORD, wintypes.DWORD]
dll.HKMOpen.restype = ctypes.c_void_p

# HKMClose
dll.HKMClose.argtypes = [ctypes.c_void_p]
dll.HKMClose.restype = wintypes.BOOL

# HKMGetMouseMode
dll.HKMGetMouseMode.argtypes = [ctypes.c_void_p]
dll.HKMGetMouseMode.restype = wintypes.DWORD

# HKMGetCursorPos
dll.HKMGetCursorPos.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_long), ctypes.POINTER(ctypes.c_long)]
dll.HKMGetCursorPos.restype = wintypes.BOOL

# HKMSetMode
dll.HKMSetMode.argtypes = [ctypes.c_void_p, wintypes.DWORD, wintypes.DWORD]
dll.HKMSetMode.restype = wintypes.BOOL

# HKMSetMouseInterval
dll.HKMSetMouseInterval.argtypes = [ctypes.c_void_p, wintypes.DWORD, wintypes.DWORD]
dll.HKMSetMouseInterval.restype = wintypes.BOOL

# HKMSetAbsMouseScrnRes
dll.HKMSetAbsMouseScrnRes.argtypes = [ctypes.c_void_p, ctypes.c_long, ctypes.c_long]
dll.HKMSetAbsMouseScrnRes.restype = wintypes.BOOL

# HKMSetMouseSpeed
dll.HKMSetMouseSpeed.argtypes = [ctypes.c_void_p, wintypes.DWORD]
dll.HKMSetMouseSpeed.restype = wintypes.BOOL

# HKMSetMouseMoveTimeout
dll.HKMSetMouseMoveTimeout.argtypes = [ctypes.c_void_p, wintypes.DWORD]
dll.HKMSetMouseMoveTimeout.restype = wintypes.BOOL

# HKMMoveTo — 绝对移动
dll.HKMMoveTo.argtypes = [ctypes.c_void_p, ctypes.c_long, ctypes.c_long]
dll.HKMMoveTo.restype = wintypes.BOOL

# HKMMoveR — 相对移动
dll.HKMMoveR.argtypes = [ctypes.c_void_p, ctypes.c_long, ctypes.c_long]
dll.HKMMoveR.restype = wintypes.BOOL

# HKMMoveR2 — 相对移动2
dll.HKMMoveR2.argtypes = [ctypes.c_void_p, ctypes.c_long, ctypes.c_long]
dll.HKMMoveR2.restype = wintypes.BOOL

# HKMMoveRP — 高精度相对移动
dll.HKMMoveRP.argtypes = [ctypes.c_void_p, ctypes.c_long, ctypes.c_long]
dll.HKMMoveRP.restype = wintypes.BOOL

# HKMLeftClick
dll.HKMLeftClick.argtypes = [ctypes.c_void_p]
dll.HKMLeftClick.restype = wintypes.BOOL

# HKMRightClick
dll.HKMRightClick.argtypes = [ctypes.c_void_p]
dll.HKMRightClick.restype = wintypes.BOOL

# HKMMiddleClick
dll.HKMMiddleClick.argtypes = [ctypes.c_void_p]
dll.HKMMiddleClick.restype = wintypes.BOOL

# HKMLeftDoubleClick
dll.HKMLeftDoubleClick.argtypes = [ctypes.c_void_p]
dll.HKMLeftDoubleClick.restype = wintypes.BOOL

# HKMLeftDown / HKMLeftUp
dll.HKMLeftDown.argtypes = [ctypes.c_void_p]
dll.HKMLeftDown.restype = wintypes.BOOL
dll.HKMLeftUp.argtypes = [ctypes.c_void_p]
dll.HKMLeftUp.restype = wintypes.BOOL

# HKMRightDown / HKMRightUp
dll.HKMRightDown.argtypes = [ctypes.c_void_p]
dll.HKMRightDown.restype = wintypes.BOOL
dll.HKMRightUp.argtypes = [ctypes.c_void_p]
dll.HKMRightUp.restype = wintypes.BOOL

# HKMMouseWheel
dll.HKMMouseWheel.argtypes = [ctypes.c_void_p, ctypes.c_long]
dll.HKMMouseWheel.restype = wintypes.BOOL

# HKMMouseWheelP
dll.HKMMouseWheelP.argtypes = [ctypes.c_void_p, ctypes.c_long]
dll.HKMMouseWheelP.restype = wintypes.BOOL

# HKMGetError
dll.HKMGetError.argtypes = [ctypes.c_void_p]
dll.HKMGetError.restype = wintypes.DWORD

# HKMReleaseMouse
dll.HKMReleaseMouse.argtypes = [ctypes.c_void_p]
dll.HKMReleaseMouse.restype = wintypes.BOOL

# HKMReleaseKeyboard
dll.HKMReleaseKeyboard.argtypes = [ctypes.c_void_p]
dll.HKMReleaseKeyboard.restype = wintypes.BOOL

# HKMIsMouseButtonDown
dll.HKMIsMouseButtonDown.argtypes = [ctypes.c_void_p, wintypes.DWORD]
dll.HKMIsMouseButtonDown.restype = wintypes.BOOL

# HKMSearchDevice2
dll.HKMSearchDevice2.argtypes = [wintypes.DWORD, wintypes.DWORD, wintypes.DWORD, wintypes.DWORD]
dll.HKMSearchDevice2.restype = wintypes.DWORD

# HKMOpen2
dll.HKMOpen2.argtypes = [wintypes.DWORD, wintypes.DWORD, wintypes.DWORD]
dll.HKMOpen2.restype = ctypes.c_void_p

# HKMIsOpen
dll.HKMIsOpen.argtypes = [ctypes.c_void_p, wintypes.DWORD]
dll.HKMIsOpen.restype = wintypes.BOOL

# HKMSetMousePosPrecision
dll.HKMSetMousePosPrecision.argtypes = [ctypes.c_void_p, wintypes.DWORD]
dll.HKMSetMousePosPrecision.restype = wintypes.BOOL

# ============================================================
# 工具函数
# ============================================================

MOUSE_MODE_NAMES = {
    0: "无鼠标",
    1: "相对移动",
    2: "绝对移动",
    3: "相对+绝对移动",
    5: "相对游戏模式",
    7: "相对游戏+绝对移动",
}

ERROR_NAMES = {
    0x0000: "HE_SUCCESS",
    0xE001: "HE_FAIL",
    0xE002: "HE_INVALIDPARAM",
    0xE003: "HE_INVALIDPOINTER",
    0xE004: "HE_INVALIDOBJECT",
    0xE005: "HE_INVALIDINITVALUE",
    0xE006: "HE_INVALIDDATA",
    0xE007: "HE_DATAOVERFLOW",
    0xE008: "HE_STROVERFLOW",
    0xE009: "HE_INSUFFICIENTBUF",
    0xE00A: "HE_NOSUPPORT",
    0xE00B: "HE_OBJALREADYEXIST",
    0xE00C: "HE_SYSERR",
    0xE020: "HE_OPENDEVFAIL",
    0xE021: "HE_COMMFAIL",
    0xE022: "HE_NOACCESS",
    0xE023: "HE_TIMEOUT",
    0xE024: "HE_RUNAPPFAIL",
    0xE025: "HE_OVERLIMIT",
    0xE026: "HE_GETDPIFAIL",
    0xE027: "HE_GETDATAFAIL",
    0xE028: "HE_DEVFAIL",
    0xE029: "HE_DEVTIMEOUT",
}

class HKMDevice:
    """HKM 设备封装"""

    def __init__(self, vid=0x046D, pid=0xC084):
        self.vid = vid
        self.pid = pid
        self.handle = None
        self.dev_id = 0

    def open(self):
        """搜索并打开设备"""
        # 1. 版本
        ver = dll.HKMGetVersion()
        print(f"[*] HKM 驱动版本: {ver>>24}.{(ver>>16)&0xFF}.{ver&0xFFFF}")

        # 2. 搜索鼠标设备
        self.dev_id = dll.HKMSearchDevice(self.vid, self.pid, HDT_MOUSE)
        if self.dev_id == HKM_FAIL:
            print(f"[!] 未找到鼠标设备 (VID=0x{self.vid:04X}, PID=0x{self.pid:04X})")
            print("[!] 尝试搜索全部设备...")
            self.dev_id = dll.HKMSearchDevice(0, 0, HDT_ALL)
            if self.dev_id == HKM_FAIL:
                print("[!] 未找到任何 HKM 设备, 请确认硬件已连接")
                return False
        print(f"[*] 找到设备 ID: {self.dev_id}")

        # 3. 打开
        self.handle = dll.HKMOpen(self.dev_id, DPIM_CURRENT)
        if not self.handle:
            err = dll.HKMGetError(None)
            print(f"[!] 打开设备失败 (错误: {ERROR_NAMES.get(err, f'0x{err:04X}')})")
            return False
        print("[*] 设备已打开")

        # 4. 鼠标模式
        mode = dll.HKMGetMouseMode(self.handle)
        name = MOUSE_MODE_NAMES.get(mode, f"未知({mode})")
        print(f"[*] 当前鼠标模式: {name}")

        return True

    def close(self):
        """关闭设备"""
        if self.handle:
            dll.HKMClose(self.handle)
            print("[*] 设备已关闭")
            self.handle = None

    def __enter__(self):
        if not self.open():
            raise RuntimeError("设备初始化失败")
        return self

    def __exit__(self, *args):
        self.close()

    # ---- 移动 ----
    def move_to(self, x: int, y: int):
        """绝对移动"""
        return dll.HKMMoveTo(self.handle, x, y)

    def move_r(self, dx: int, dy: int):
        """相对移动"""
        return dll.HKMMoveR(self.handle, dx, dy)

    def move_r2(self, dx: int, dy: int):
        """相对移动2"""
        return dll.HKMMoveR2(self.handle, dx, dy)

    def move_rp(self, dx: int, dy: int):
        """高精度相对移动"""
        return dll.HKMMoveRP(self.handle, dx, dy)

    # ---- 位置 ----
    def get_pos(self):
        """获取当前鼠标位置, 返回 (x, y) 或 None"""
        x = ctypes.c_long()
        y = ctypes.c_long()
        if dll.HKMGetCursorPos(self.handle, ctypes.byref(x), ctypes.byref(y)):
            return (x.value, y.value)
        return None

    # ---- 点击 ----
    def left_click(self):
        return dll.HKMLeftClick(self.handle)

    def right_click(self):
        return dll.HKMRightClick(self.handle)

    def middle_click(self):
        return dll.HKMMiddleClick(self.handle)

    def left_double_click(self):
        return dll.HKMLeftDoubleClick(self.handle)

    # ---- 按下/抬起 ----
    def left_down(self):
        return dll.HKMLeftDown(self.handle)

    def left_up(self):
        return dll.HKMLeftUp(self.handle)

    def right_down(self):
        return dll.HKMRightDown(self.handle)

    def right_up(self):
        return dll.HKMRightUp(self.handle)

    # ---- 滚轮 ----
    def wheel(self, count: int):
        """滚轮, 正=向上, 负=向下"""
        return dll.HKMMouseWheel(self.handle, count)

    def wheel_p(self, count: int):
        return dll.HKMMouseWheelP(self.handle, count)

    # ---- 配置 ----
    def set_move_mode(self, mode: int):
        return dll.HKMSetMode(self.handle, HDEMI_MOVE, mode)

    def set_speed(self, speed: int):
        return dll.HKMSetMouseSpeed(self.handle, speed)

    def set_interval(self, min_ms: int, max_ms: int):
        return dll.HKMSetMouseInterval(self.handle, min_ms, max_ms)

    def set_timeout(self, timeout_ms: int):
        return dll.HKMSetMouseMoveTimeout(self.handle, timeout_ms)

    def set_screen_res(self, w: int, h: int):
        return dll.HKMSetAbsMouseScrnRes(self.handle, w, h)

    def is_button_down(self, btn: int):
        return dll.HKMIsMouseButtonDown(self.handle, btn)

    def get_error(self):
        code = dll.HKMGetError(self.handle)
        return code, ERROR_NAMES.get(code, f"0x{code:04X}")


# ============================================================
# 轨迹函数
# ============================================================

def smooth_move_to(dev: HKMDevice, target_x: int, target_y: int, steps: int = 50, delay: float = 0.005):
    """平滑移动到目标位置"""
    pos = dev.get_pos()
    if pos is None:
        print("[!] 无法获取当前位置")
        return
    start_x, start_y = pos
    print(f"[*] 平滑移动: ({start_x}, {start_y}) -> ({target_x}, {target_y}), {steps}步")
    for i in range(1, steps + 1):
        x = start_x + (target_x - start_x) * i // steps
        y = start_y + (target_y - start_y) * i // steps
        dev.move_to(x, y)
        time.sleep(delay)
    print("[*] 平滑移动完成")


def draw_circle(dev: HKMDevice, cx: int, cy: int, r: int, points: int = 72, delay: float = 0.008):
    """画圆"""
    print(f"[*] 画圆: 圆心({cx}, {cy}), 半径={r}, 点数={points}")
    for i in range(points + 1):
        angle = 2.0 * math.pi * i / points
        x = cx + int(r * math.cos(angle))
        y = cy + int(r * math.sin(angle))
        dev.move_to(x, y)
        time.sleep(delay)
    print("[*] 画圆完成")


def draw_rect(dev: HKMDevice, x1: int, y1: int, x2: int, y2: int, steps: int = 20, delay: float = 0.005):
    """画矩形"""
    print(f"[*] 画矩形: ({x1},{y1}) -> ({x2},{y2})")
    # 上
    for i in range(steps + 1):
        dev.move_to(x1 + (x2 - x1) * i // steps, y1)
        time.sleep(delay)
    # 右
    for i in range(steps + 1):
        dev.move_to(x2, y1 + (y2 - y1) * i // steps)
        time.sleep(delay)
    # 下
    for i in range(steps + 1):
        dev.move_to(x2 - (x2 - x1) * i // steps, y2)
        time.sleep(delay)
    # 左
    for i in range(steps + 1):
        dev.move_to(x1, y2 - (y2 - y1) * i // steps)
        time.sleep(delay)
    print("[*] 画矩形完成")


def drag(dev: HKMDevice, x1: int, y1: int, x2: int, y2: int):
    """拖拽"""
    dev.move_to(x1, y1)
    time.sleep(0.05)
    dev.left_down()
    time.sleep(0.03)
    smooth_move_to(dev, x2, y2, 30)
    time.sleep(0.03)
    dev.left_up()
    print(f"[*] 拖拽完成: ({x1},{y1}) -> ({x2},{y2})")


# ============================================================
# 后台键盘钩子 — 窗口失焦也能检测数字键和 ESC
# ============================================================

import queue
import threading

# 低级别键盘钩子常量
WH_KEYBOARD_LL = 13
WM_KEYDOWN     = 0x0100
WM_SYSKEYDOWN  = 0x0104

class KBDLLHOOKSTRUCT(ctypes.Structure):
    _fields_ = [
        ("vkCode",     wintypes.DWORD),
        ("scanCode",   wintypes.DWORD),
        ("flags",      wintypes.DWORD),
        ("time",       wintypes.DWORD),
        ("dwExtraInfo", ctypes.c_ulonglong),  # ULONG_PTR (x64)
    ]

# 钩子回调函数类型: LRESULT CALLBACK(int, WPARAM, LPARAM)
HOOKPROC = ctypes.WINFUNCTYPE(
    ctypes.c_longlong,                         # LRESULT
    ctypes.c_int,                              # nCode
    wintypes.WPARAM,                           # wParam
    ctypes.POINTER(KBDLLHOOKSTRUCT),           # lParam
)

# 加载 user32 (复用已加载的或重新获取)
_user32 = ctypes.WinDLL("user32", use_last_error=True)

_user32.SetWindowsHookExW.argtypes = [
    ctypes.c_int, ctypes.c_void_p, wintypes.HINSTANCE, wintypes.DWORD,
]
_user32.SetWindowsHookExW.restype = ctypes.c_void_p  # HHOOK

_user32.UnhookWindowsHookEx.argtypes = [ctypes.c_void_p]
_user32.UnhookWindowsHookEx.restype = wintypes.BOOL

_user32.CallNextHookEx.argtypes = [
    ctypes.c_void_p, ctypes.c_int, wintypes.WPARAM, ctypes.POINTER(KBDLLHOOKSTRUCT),
]
_user32.CallNextHookEx.restype = ctypes.c_longlong

_user32.GetMessageW.argtypes = [
    ctypes.POINTER(wintypes.MSG), wintypes.HWND, wintypes.UINT, wintypes.UINT,
]
_user32.GetMessageW.restype = ctypes.c_int  # -1=error, 0=WM_QUIT, >0=message

_user32.PostQuitMessage.argtypes = [ctypes.c_int]
_user32.PostQuitMessage.restype = None

# 全局状态
_key_queue  = queue.Queue()
_hook_handle = None
_hook_cb     = None  # 必须持有引用，防止被 GC 回收导致崩溃
_hook_ready  = threading.Event()


def _keyboard_hook_proc(nCode, wParam, lParam):
    """低级别键盘钩子回调——运行在消息泵线程上"""
    if nCode >= 0 and wParam in (WM_KEYDOWN, WM_SYSKEYDOWN):
        kb = lParam.contents
        vk = kb.vkCode
        # 主键盘 0–9: VK 0x30–0x39
        if 0x30 <= vk <= 0x39:
            _key_queue.put(chr(vk).encode())
        # 小键盘 0–9: VK 0x60–0x69
        elif 0x60 <= vk <= 0x69:
            _key_queue.put(chr(vk - 0x60 + 0x30).encode())
        # ESC
        elif vk == 0x1B:
            _key_queue.put(b'\x1b')
    return _user32.CallNextHookEx(None, nCode, wParam, lParam)


def _message_pump():
    """Windows 消息泵——独立线程，保持钩子活跃"""
    global _hook_handle, _hook_cb
    _hook_cb = HOOKPROC(_keyboard_hook_proc)
    _hook_handle = _user32.SetWindowsHookExW(WH_KEYBOARD_LL, _hook_cb, None, 0)
    _hook_ready.set()  # 通知主线程初始化完成

    if not _hook_handle:
        return

    msg = wintypes.MSG()
    while _user32.GetMessageW(ctypes.byref(msg), None, 0, 0) > 0:
        pass  # 消息循环维持钩子存活

    # 清理
    if _hook_handle:
        _user32.UnhookWindowsHookEx(_hook_handle)
        _hook_handle = None


def start_keyboard_hook():
    """启动后台键盘钩子，返回 True 表示成功"""
    t = threading.Thread(target=_message_pump, daemon=True, name="kbd-hook")
    t.start()
    _hook_ready.wait(timeout=2)
    return _hook_handle is not None


def stop_keyboard_hook():
    """停止后台键盘钩子"""
    if _hook_handle:
        _user32.PostQuitMessage(0)


def get_key(timeout=0.1):
    """从队列获取按键 (bytes)，兼容 msvcrt.getch() 返回格式；无按键返回 None"""
    try:
        return _key_queue.get(timeout=timeout)
    except queue.Empty:
        return None


# ============================================================
# 主程序 — 数字键热键测试
# ============================================================

def main():
    print("=" * 50)
    print("  HKM 鼠标移动测试 — 数字键触发 (后台模式)")
    print(f"  VID=0x046D, PID=0xC084")
    print("=" * 50)

    # 先尝试安装全局键盘钩子
    use_hook = start_keyboard_hook()
    if not use_hook:
        print("[!] 全局键盘钩子安装失败，回退到前台模式 (窗口需聚焦)")
        import msvcrt
    else:
        print("[*] 全局键盘钩子已安装 — 窗口后台也能响应")

    try:
        with HKMDevice(0x046D, 0xC084) as dev:
            dev.set_speed(5)
            dev.set_interval(10, 30)
            dev.set_timeout(5000)
            dev.set_move_mode(HDEMM_DEFAULT)

            # 屏幕分辨率
            user32 = ctypes.windll.user32
            sw, sh = user32.GetSystemMetrics(0), user32.GetSystemMetrics(1)

            focus_note = (
                "后台模式：在任意窗口按数字键即触发"
                if use_hook else
                "前台模式：请保持此窗口聚焦"
            )

            menu = f"""
  ┌──────────────────────────────────────────┐
  │  数字键测试 ({focus_note})         │
  ├──────────────────────────────────────────┤
  │  1 — 左键单击                             │
  │  2 — move_to   绝对移动到 (500, 300)       │
  │  3 — move_r    相对移动    (+100, 0)       │
  │  4 — move_r2   相对移动2   (0, +100)       │
  │  5 — move_rp   高精度相对  (+100, +100)    │
  ├──────────────────────────────────────────┤
  │  ESC — 退出                               │
  └──────────────────────────────────────────┘
  屏幕: {sw}x{sh}  |  模式: {MOUSE_MODE_NAMES.get(dll.HKMGetMouseMode(dev.handle), '?')}
"""
            print(menu)
            print("  等待按键...\n")

            while True:
                if use_hook:
                    key = get_key(timeout=0.1)
                    if key is None:
                        continue
                else:
                    key = msvcrt.getch()

                label = ""

                if key == b'\x1b':  # ESC
                    print("[*] 退出...")
                    break

                elif key == b'1':
                    label = "左键单击"
                    dev.left_click()

                elif key == b'2':
                    label = "move_to (500, 300)"
                    dev.move_to(500, 300)

                elif key == b'3':
                    label = "move_r (+100, 0)"
                    dev.move_r(100, 0)

                elif key == b'4':
                    label = "move_r2 (0, +100)"
                    dev.move_r2(0, 100)

                elif key == b'5':
                    label = "move_rp (+100, +100)"
                    dev.move_rp(100, 100)

                else:
                    continue

                pos = dev.get_pos()
                print(f"  [{key.decode()}] {label}  |  当前位置: {pos}")

    except RuntimeError as e:
        print(f"[!] {e}")
        return 1
    finally:
        if use_hook:
            stop_keyboard_hook()

    return 0


if __name__ == "__main__":
    sys.exit(main())
