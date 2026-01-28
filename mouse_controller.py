"""Python wrapper for IbInputSimulator.dll to drive relative mouse movement."""
from __future__ import annotations

import ctypes
import enum
import threading
from ctypes import wintypes
from typing import Optional
import os  # 处理路径


class SendError(enum.IntEnum):
    SUCCESS = 0
    INVALID_ARGUMENT = 1
    DEVICE_NOT_FOUND = 2
    DRIVER_ERROR = 3


class SendType(enum.IntEnum):
    SEND_INPUT = 0
    LOGITECH = 1
    RAZER = 2
    DD = 3
    MOU_CLASS_INPUT_INJECTION = 4
    LOGITECH_GHUB_NEW = 5
    ANY_DRIVER = 100


class MoveMode(enum.IntEnum):
    ABSOLUTE = 0
    RELATIVE = 1


class MouseController:
    """Minimal Python port of the C++ MouseController from main.cpp."""

    _dll_lock = threading.Lock()

    def __init__(self, 
                 dll_path: str = r"E:\work\IbInputSimulator\msver120.dll",
                 send_type: SendType = SendType.RAZER):"修改成自己电脑的dll路径 -> None:"
        self._dll_path = dll_path
        self._dll: Optional[ctypes.WinDLL] = None
        self._ib_send_init = None
        self._ib_send_destroy = None
        self._ib_send_mouse_move = None
        self._initialized = False

        with self._dll_lock:
            self._load_dll()
            self._bind_functions()
            self._initialize(send_type)

    def _load_dll(self) -> None:
        try:
            # 显式加载指定路径的DLL
            self._dll = ctypes.WinDLL(self._dll_path)
        except OSError as exc:
            raise RuntimeError(
                f"Failed to load DLL from: {self._dll_path}\n"
                "Check:\n1. Path is correct\n2. DLL is 64-bit (match Python)\n3. VC++ 2015-2022 runtime is installed"
            ) from exc

    def _bind_functions(self) -> None:
        """绑定DLL中的函数，指定参数和返回值类型"""
        assert self._dll is not None

        # 绑定IbSendInit
        self._ib_send_init = self._dll.IbSendInit
        self._ib_send_init.argtypes = (wintypes.UINT, wintypes.UINT, ctypes.c_void_p)
        self._ib_send_init.restype = wintypes.UINT

        # 绑定IbSendDestroy
        self._ib_send_destroy = self._dll.IbSendDestroy
        self._ib_send_destroy.argtypes = ()
        self._ib_send_destroy.restype = None

        # 绑定IbSendMouseMove
        self._ib_send_mouse_move = self._dll.IbSendMouseMove
        self._ib_send_mouse_move.argtypes = (ctypes.c_int, ctypes.c_int, wintypes.UINT)
        self._ib_send_mouse_move.restype = wintypes.BOOL

    def _cleanup(self) -> None:
        """补全缺失的_cleanup方法：初始化失败时清理资源"""
        if self._ib_send_destroy is not None:
            try:
                self._ib_send_destroy()
            except Exception:
                pass
        if self._dll is not None:
            try:
                ctypes.windll.kernel32.FreeLibrary(self._dll._handle)
            except Exception:
                pass
        self._initialized = False
        self._dll = None
        self._ib_send_init = None
        self._ib_send_destroy = None
        self._ib_send_mouse_move = None

    def _initialize(self, send_type: SendType) -> None:
        """初始化鼠标驱动，失败时调用_cleanup"""
        assert self._ib_send_init is not None
        error_code = self._ib_send_init(send_type.value, 0, None)
        if error_code != SendError.SUCCESS:
            self._cleanup()  # 现在_cleanup方法已定义，不会报错
            error_msg = {
                SendError.INVALID_ARGUMENT: "Invalid argument (send_type may be unsupported)",
                SendError.DEVICE_NOT_FOUND: "Device not found (no mouse driver detected)",
                SendError.DRIVER_ERROR: "Driver error (run as admin or check driver installation)"
            }.get(error_code, f"Unknown error ({int(error_code)})")
            raise RuntimeError(
                f"Failed to initialize mouse driver! \nError code: {int(error_code)}\nReason: {error_msg}\n"
                "Solutions:\n1. Run Python as Administrator\n2. Try send_type=SendType.SEND_INPUT\n3. Install Logitech/Razer driver (if needed)"
            )
        self._initialized = True

    def move_relative(self, dx: int, dy: int) -> None:
        """相对移动鼠标"""
        if not self._initialized:
            raise RuntimeError("Mouse controller not initialized.")
        assert self._ib_send_mouse_move is not None
        succeeded = self._ib_send_mouse_move(int(dx), int(dy), MoveMode.RELATIVE.value)
        if not succeeded:
            raise RuntimeError("IbSendMouseMove failed (insufficient permissions or driver issue)")

    def move_absolute(self, x: int, y: int) -> None:
        """绝对移动鼠标到屏幕坐标"""
        if not self._initialized:
            raise RuntimeError("Mouse controller not initialized.")
        assert self._ib_send_mouse_move is not None
        succeeded = self._ib_send_mouse_move(int(x), int(y), MoveMode.ABSOLUTE.value)
        if not succeeded:
            raise RuntimeError("IbSendMouseMove (absolute) failed (insufficient permissions or driver issue)")

    def close(self) -> None:
        """正常关闭资源"""
        self._cleanup()  # 复用_cleanup方法，避免代码冗余

    def __del__(self) -> None:
        """析构函数：确保资源释放"""
        try:
            self.close()
        except Exception:
            pass

    def __enter__(self) -> "MouseController":
        return self

    def __exit__(self, exc_type, exc_val, exc_tb) -> None:
        self.close()


def _demo() -> None:
    import time

    print("--- Initializing Mouse Simulation Driver... ---")
    try:
        # 优先用SEND_INPUT（系统原生，兼容性最强），替代ANY_DRIVER
        with MouseController(send_type=SendType.SEND_INPUT) as mouse:
            print("--- Mouse driver initialized successfully! ---")
            print("Hold the 'L' key to trigger mouse movement...")
            steps = [(600, 0), (0, 600), (-600, 0), (0, -600)]

            user32 = ctypes.windll.user32
            key_l = ord("L")

            while True:
                if user32.GetAsyncKeyState(key_l) & 0x8000:
                    print("'L' key detected. Moving mouse in a small square pattern...")
                    for dx, dy in steps:
                        mouse.move_relative(dx, dy)
                        time.sleep(0.1)
                    break
                time.sleep(0.01)
        print("--- Mouse driver resources cleaned up. ---")
    except RuntimeError as e:
        print(f"❌ Error: {e}")
        print("\n💡 Troubleshooting steps:")
        print("1. Run Command Prompt as Administrator")
        print("2. Check if IbInputSimulator.dll is 64-bit (match your Python)")
        print("3. Install VC++ 2015-2022 Runtime: https://aka.ms/vs/17/release/vc_redist.x64.exe")
        print("4. Try send_type=SendType.ANY_DRIVER if SEND_INPUT fails")


if __name__ == "__main__":
    try:
        _demo()
    except KeyboardInterrupt:
        print("\n⏹️ Demo interrupted by user (Ctrl+C).")