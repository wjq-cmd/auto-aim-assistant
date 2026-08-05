"""
双模式合一：自瞄 + 扳机 (PyQt5 可视化)
  F5 = 开关
  F6 = 切换模式 (AIM自瞄 / TRIGGER扳机)
  F9 = 切换调试预览
  5  = 扳机模式下切换只爆头
  END = 退出

屏幕左上角: 数字 1(自瞄) / 0(扳机)
"""
import math
import random
import time
import ctypes
import gc
import os
import sys
from ctypes import wintypes

import cv2
import numpy as np
import mss
import onnxruntime as ort
import keyboard
import psutil

from PyQt5.QtWidgets import QApplication, QWidget, QLabel, QVBoxLayout
from PyQt5.QtCore import Qt, QTimer
from PyQt5.QtGui import (QPainter, QColor, QFont, QImage,
                          QPixmap, QPen, QBrush)


# ============================================================
# HKM DLL 加载 + 函数签名 (替代 mouse_controller)
# ============================================================
_HKM = ctypes.WinDLL(r"F:\mouse\wyhkm.dll")

# 常量
HDT_MOUSE = 3
DPIM_CURRENT = 4
HKM_FAIL = 0xFFFFFFFF

HDEMI_MOVE  = 0x02
HDEMM_DEFAULT = 0x00
HDEMM_QUICK   = 0x01

# 函数签名
_HKM.HKMGetVersion.restype = wintypes.DWORD
_HKM.HKMSearchDevice.argtypes = [wintypes.DWORD, wintypes.DWORD, wintypes.DWORD]
_HKM.HKMSearchDevice.restype = wintypes.DWORD
_HKM.HKMOpen.argtypes = [wintypes.DWORD, wintypes.DWORD]
_HKM.HKMOpen.restype = ctypes.c_void_p
_HKM.HKMClose.argtypes = [ctypes.c_void_p]
_HKM.HKMClose.restype = wintypes.BOOL
_HKM.HKMMoveR2.argtypes = [ctypes.c_void_p, ctypes.c_long, ctypes.c_long]
_HKM.HKMMoveR2.restype = wintypes.BOOL
_HKM.HKMLeftClick.argtypes = [ctypes.c_void_p]
_HKM.HKMLeftClick.restype = wintypes.BOOL
_HKM.HKMLeftDown.argtypes = [ctypes.c_void_p]
_HKM.HKMLeftDown.restype = wintypes.BOOL
_HKM.HKMLeftUp.argtypes = [ctypes.c_void_p]
_HKM.HKMLeftUp.restype = wintypes.BOOL
_HKM.HKMGetError.argtypes = [ctypes.c_void_p]
_HKM.HKMGetError.restype = wintypes.DWORD

_HKM.HKMSetMode.argtypes = [ctypes.c_void_p, wintypes.DWORD, wintypes.DWORD]
_HKM.HKMSetMode.restype = wintypes.BOOL
_HKM.HKMSetMouseSpeed.argtypes = [ctypes.c_void_p, wintypes.DWORD]
_HKM.HKMSetMouseSpeed.restype = wintypes.BOOL
_HKM.HKMSetMouseInterval.argtypes = [ctypes.c_void_p, wintypes.DWORD, wintypes.DWORD]
_HKM.HKMSetMouseInterval.restype = wintypes.BOOL
_HKM.HKMSetMouseMoveTimeout.argtypes = [ctypes.c_void_p, wintypes.DWORD]
_HKM.HKMSetMouseMoveTimeout.restype = wintypes.BOOL
_HKM.HKMReleaseMouse.argtypes = [ctypes.c_void_p]
_HKM.HKMReleaseMouse.restype = wintypes.BOOL

# DPI 缩放禁用
_user32 = ctypes.windll.user32
try:
    ctypes.windll.shcore.SetProcessDpiAwareness(2)
except Exception:
    try:
        _user32.SetProcessDPIAware()
    except Exception:
        pass


# ==================== 模式枚举 ====================
class BotMode:
    AIM     = "aim"
    TRIGGER = "trigger"


# ==================== 统一配置 ====================
class TriggerConfig:
    MODEL_PATH            = "yolov8s.onnx"
    CONFIDENCE_THRESHOLD  = 0.4

    AIM_CAPTURE_SIZE      = 256
    TRIGGER_CAPTURE_SIZE  = 640

    # 自瞄
    MOVE_INTERVAL                = 0.005
    CLICK_INTERVAL               = 0.37
    MOUSE_RESPONSE_WIDTH         = 128
    MOUSE_RESPONSE_HEIGHT        = 128
    ENEMY_HEAD_SIZE_MULTIPLIER   = 1.0
    SMART_CLICK_DETECTION        = True
    USE_GEOMETRIC_HEAD           = True
    GEOMETRIC_HEAD_CONFIDENCE_THRESHOLD = 0.5
    HEAD_WIDTH_RATIO   = 0.6
    HEAD_HEIGHT_RATIO  = 0.6
    HEAD_OFFSET_Y      = -0.4
    MIN_BODY_SIZE      = 20

    # 扳机
    TRIGGER_CLICK_INTERVAL   = 0.1
    TRIGGER_RADIUS           = 15
    ONLY_HEADSHOTS           = False
    ENEMY_HEIGHT_REDUCTION   = 0.7
    ENEMY_HEAD_BOX_MULTIPLIER = 1.3

    # 性能
    FPS_LIMIT  = 120
    USE_GPU    = True
    USE_TENSORRT = True

    # 内存
    ENABLE_MEMORY_MONITORING   = True
    MEMORY_CLEANUP_INTERVAL    = 100
    MAX_MEMORY_USAGE_MB        = 2048
    GPU_MEMORY_CLEANUP_INTERVAL = 200

    # 热键
    TOGGLE_KEY          = "f5"
    MODE_SWITCH_KEY     = "1"
    EXIT_KEY            = "end"
    DEBUG_TOGGLE_KEY    = "9"
    HEADSHOT_TOGGLE_KEY = "5"

    # 调试
    SHOW_DEBUG        = False   # 调试预览窗口（F9 手动开启）
    DEBUG_WINDOW_SIZE = 640

    # 类别
    ENEMY_CLASS_ID      = 0
    ENEMY_HEAD_CLASS_ID = 1
    CLASS_NAMES         = {0: "enemy", 1: "enemy_head"}


# ==================== 平滑自瞄配置 ====================
class SmoothConfig:
    BASE_SMOOTHING = 0.55
    DISTANCE_ADAPTIVE = True
    FAR_THRESHOLD  = 100
    MID_THRESHOLD  = 40
    NEAR_THRESHOLD = 20
    FAR_SMOOTHING   = 0.70
    MID_SMOOTHING   = 0.77
    CLOSE_SMOOTHING = 0.82
    NEAR_SMOOTHING  = 0.88

    DEAD_ZONE             = 1.5
    MAX_MOVE_PER_STEP     = 50
    SUBPIXEL_ACCUMULATION = True
    HUMANIZE              = True
    NOISE_STDDEV          = 0.2


# ==================== PyQt5 模式指示器 ====================
class ModeIndicator(QWidget):
    """屏幕左上角 — 数字 1(自瞄) / 0(扳机)"""

    def __init__(self):
        super().__init__()
        self._text = "1"
        self._color = QColor(0, 255, 100)

        self.setWindowFlags(
            Qt.FramelessWindowHint |
            Qt.WindowStaysOnTopHint |
            Qt.Tool |
            Qt.SubWindow
        )
        self.setAttribute(Qt.WA_TranslucentBackground, True)
        self.setAttribute(Qt.WA_ShowWithoutActivating, True)
        self.setFixedSize(42, 42)
        self.move(2, 2)
        self.show()

    def set_mode(self, is_aim: bool):
        self._text = "1" if is_aim else "0"
        self._color = QColor(0, 255, 100) if is_aim else QColor(100, 200, 255)
        self.update()

    def paintEvent(self, event):
        p = QPainter(self)
        p.setRenderHint(QPainter.Antialiasing)
        font = QFont("Consolas", 28, QFont.Bold)
        p.setFont(font)

        # 黑色阴影（描边）
        p.setPen(QColor(0, 0, 0, 200))
        for ox, oy in [(-1,0),(1,0),(0,-1),(0,1),(-1,-1),(1,1),(-1,1),(1,-1)]:
            p.drawText(self.rect().translated(ox, oy), Qt.AlignCenter, self._text)

        # 前景色
        p.setPen(self._color)
        p.drawText(self.rect(), Qt.AlignCenter, self._text)
        p.end()


# ==================== PyQt5 调试预览窗口 ====================
class DebugWindow(QWidget):
    """显示实时截屏画面 + 检测框叠加"""

    def __init__(self, size: int = 640):
        super().__init__()
        self.setWindowTitle("Unified Bot")
        self.setFixedSize(size, size)
        self._label = QLabel(self)
        self._label.setFixedSize(size, size)
        self._label.setAlignment(Qt.AlignCenter)
        self._pixmap_cache = None
        self.show()

    def show_frame(self, bgr_image: np.ndarray):
        """将 OpenCV BGR 图像转为 QPixmap 并显示"""
        h, w = bgr_image.shape[:2]
        rgb = cv2.cvtColor(bgr_image, cv2.COLOR_BGR2RGB)
        qimg = QImage(rgb.data, w, h, w * 3, QImage.Format_RGB888)
        pixmap = QPixmap.fromImage(qimg).scaled(
            self.width(), self.height(),
            Qt.KeepAspectRatio, Qt.SmoothTransformation,
        )
        self._label.setPixmap(pixmap)


# ==================== 鼠标控制器 (wyhkm.dll) ====================
class TriggerMouseController:
    def __init__(self):
        self.user32 = ctypes.windll.user32
        self.last_move_time = 0.0
        self.last_click_time = 0.0
        self.click_count = 0

        # ---- 初始化 HKM 设备 ----
        print("[*] 初始化 HKM 设备...")
        ver = _HKM.HKMGetVersion()
        print(f"    HKM 驱动版本: {ver>>24}.{(ver>>16)&0xFF}.{ver&0xFFFF}")

        dev_id = _HKM.HKMSearchDevice(0x046D, 0xC084, HDT_MOUSE)
        if dev_id == HKM_FAIL:
            dev_id = _HKM.HKMSearchDevice(0, 0, 0)  # HDT_ALL
            if dev_id == HKM_FAIL:
                raise RuntimeError("未找到 HKM 设备")
        print(f"    设备 ID: {dev_id}")

        self._hkm_handle = _HKM.HKMOpen(dev_id, DPIM_CURRENT)
        if not self._hkm_handle:
            raise RuntimeError(f"打开设备失败: 0x{_HKM.HKMGetError(None):04X}")

        # ---- 设备配置 ----
        _HKM.HKMSetMouseSpeed(self._hkm_handle, 5)
        _HKM.HKMSetMouseInterval(self._hkm_handle, 1, 5)
        _HKM.HKMSetMouseMoveTimeout(self._hkm_handle, 5000)
        _HKM.HKMSetMode(self._hkm_handle, HDEMI_MOVE, HDEMM_DEFAULT)

        print("    设备已配置 — wyhkm.dll move_r2 + LeftClick")

    def is_mouse_pressed(self) -> bool:
        return self.user32.GetAsyncKeyState(0x01) & 0x8000 != 0

    def is_shift_pressed(self) -> bool:
        return self.user32.GetAsyncKeyState(0x10) & 0x8000 != 0

    def _ready_for_move(self) -> bool:
        if TriggerConfig.SMART_CLICK_DETECTION and self.is_mouse_pressed():
            return False
        return (time.time() - self.last_move_time) >= TriggerConfig.MOVE_INTERVAL

    def _ready_for_click(self, interval: float = None) -> bool:
        if interval is None:
            interval = TriggerConfig.CLICK_INTERVAL
        if TriggerConfig.SMART_CLICK_DETECTION and self.is_mouse_pressed():
            return False
        return (time.time() - self.last_click_time) >= interval

    def move_relative(self, dx: float, dy: float) -> bool:
        """HKM DLL 相对移动 — move_r2"""
        if not self._ready_for_move():
            return False
        mx, my = int(round(dx)), int(round(dy))
        if mx == 0 and my == 0:
            return False
        _HKM.HKMMoveR2(self._hkm_handle, mx, my)
        self.last_move_time = time.time()
        return True

    def trigger_click(self, interval: float = None) -> bool:
        """HKM DLL 左键单击 — LeftClick"""
        if interval is None:
            interval = TriggerConfig.CLICK_INTERVAL
        if not self._ready_for_click(interval):
            return False
        _HKM.HKMLeftClick(self._hkm_handle)
        self.last_click_time = time.time()
        self.click_count += 1
        return True

    def close(self) -> None:
        if self._hkm_handle:
            _HKM.HKMClose(self._hkm_handle)
            print("[*] HKM 设备已关闭")
            self._hkm_handle = None


# ==================== 统一机器人主类 ====================
class UnifiedBot:
    def __init__(self):
        print("=" * 60)
        print("   Unified Bot — 自瞄 + 扳机 (PyQt5)")
        print("=" * 60)

        # ---- 模式 ----
        self.mode = BotMode.AIM
        self._update_capture_size()

        # ---- 模型 ----
        self._load_onnx_model()

        # ---- 屏幕 ----
        u32 = ctypes.windll.user32
        self.screen_width  = u32.GetSystemMetrics(0)
        self.screen_height = u32.GetSystemMetrics(1)
        self._rebuild_monitor()

        # ---- 组件 ----
        self.sct   = mss.mss()
        self.mouse = TriggerMouseController()

        # ---- 状态 ----
        self.is_running         = True
        self.is_enabled         = True   # 启动即生效
        self.alignment_tolerance = 1.0
        self._subpixel_rem_x    = 0.0
        self._subpixel_rem_y    = 0.0

        # ---- 统计 ----
        self.fps = 0
        self._fps_frame_count = 0
        self._fps_last_update = time.time()
        self.stats = {
            'detections': 0, 'triggers': 0, 'clicks': 0,
            'memory_mb': 0, 'gpu_memory_mb': 0,
        }

        # ---- 内存 ----
        self.frame_counter = 0
        self.process = psutil.Process(os.getpid())

        # ============ PyQt5 初始化 ============
        self._app = QApplication.instance() or QApplication(sys.argv)

        # 模式指示器（左上角数字）
        self._mode_indicator = ModeIndicator()

        # 调试窗口
        self._debug_window = None
        if TriggerConfig.SHOW_DEBUG:
            self._create_debug_window()

        # QTimer 驱动主循环
        self._tick_guard = False
        self._timer = QTimer()
        self._timer.timeout.connect(self._tick)
        self._timer.start(int(1000 / TriggerConfig.FPS_LIMIT))

        print(f"屏幕: {self.screen_width}x{self.screen_height}")
        print(f"捕获: {self.capture_width}x{self.capture_height}")
        print(f"模式: {self.mode.upper()}")
        print(f"加速: {self.ort_session.get_providers()[0]}")
        print(f"可视化: PyQt5")
        print(f"热键: F5=开关 | F6=切换模式 | END=退出")
        print("=" * 60)

    # ==================== 模式/捕获切换 ====================
    def switch_mode(self):
        self.mode = BotMode.TRIGGER if self.mode == BotMode.AIM else BotMode.AIM
        self._update_capture_size()
        self._rebuild_monitor()
        self._mode_indicator.set_mode(self.mode == BotMode.AIM)
        print(f"\n>>> 模式切换: {self.mode.upper()} "
              f"(捕获 {self.capture_width}x{self.capture_height})")

    def _update_capture_size(self):
        if self.mode == BotMode.AIM:
            self.capture_width  = TriggerConfig.AIM_CAPTURE_SIZE
            self.capture_height = TriggerConfig.AIM_CAPTURE_SIZE
        else:
            self.capture_width  = TriggerConfig.TRIGGER_CAPTURE_SIZE
            self.capture_height = TriggerConfig.TRIGGER_CAPTURE_SIZE

    def _rebuild_monitor(self):
        self.capture_left = (self.screen_width  - self.capture_width)  // 2
        self.capture_top  = (self.screen_height - self.capture_height) // 2
        self.monitor = {
            "left":   self.capture_left,
            "top":    self.capture_top,
            "width":  self.capture_width,
            "height": self.capture_height,
        }

    # ==================== PyQt5 窗口管理 ====================
    def _create_debug_window(self):
        self._debug_window = DebugWindow(TriggerConfig.DEBUG_WINDOW_SIZE)

    def _destroy_debug_window(self):
        if self._debug_window:
            self._debug_window.close()
            self._debug_window = None

    # ==================== ONNX ====================
    def _load_onnx_model(self):
        try:
            providers, provider_options = [], []
            if TriggerConfig.USE_GPU:
                avail = ort.get_available_providers()
                if 'TensorrtExecutionProvider' in avail:
                    providers.append('TensorrtExecutionProvider')
                    provider_options.append({
                        'device_id': 0,
                        'trt_max_workspace_size': 2147483648,
                        'trt_fp16_enable': True,
                        'trt_engine_cache_enable': True,
                    })
                elif 'CUDAExecutionProvider' in avail:
                    providers.append('CUDAExecutionProvider')
                    provider_options.append({
                        'device_id': 0,
                        'gpu_mem_limit': 2 * 1024 * 1024 * 1024,
                    })
            providers.append('CPUExecutionProvider')
            provider_options.append({})
            sess_opt = ort.SessionOptions()
            sess_opt.graph_optimization_level = ort.GraphOptimizationLevel.ORT_ENABLE_ALL
            self.ort_session = ort.InferenceSession(
                TriggerConfig.MODEL_PATH, sess_options=sess_opt,
                providers=providers, provider_options=provider_options,
            )
            self.input_name  = self.ort_session.get_inputs()[0].name
            self.input_shape = self.ort_session.get_inputs()[0].shape
            self.output_names = [o.name for o in self.ort_session.get_outputs()]
        except Exception:
            print("模型加载失败")
            raise

    # ==================== 截屏 ====================
    def capture_screen(self) -> np.ndarray:
        img = np.array(self.sct.grab(self.monitor))
        return img[:, :, :3]

    # ==================== 检测 ====================
    def detect_targets(self, frame: np.ndarray) -> list:
        try:
            ih, iw = self.input_shape[2], self.input_shape[3]
            img = cv2.resize(frame, (iw, ih), interpolation=cv2.INTER_LINEAR)
            img = img.astype(np.float32) * (1.0 / 255.0)
            img = np.transpose(img, (2, 0, 1))[None]
            outputs = self.ort_session.run(self.output_names,
                                           {self.input_name: img})
            dets = self._postprocess(outputs[0], frame.shape)
            if self.mode == BotMode.AIM and TriggerConfig.USE_GEOMETRIC_HEAD:
                dets.extend(self._calc_geometric_heads(dets))
            return dets
        except Exception:
            return []

    def _postprocess(self, output, original_shape) -> list:
        try:
            if len(output.shape) == 3:
                output = output[0]
            if output.shape[0] < output.shape[1]:
                output = output.transpose()
            boxes  = output[:, :4]
            scores = output[:, 4:]
            max_s = np.max(scores, axis=1)
            mask  = max_s >= TriggerConfig.CONFIDENCE_THRESHOLD
            if not np.any(mask):
                return []

            vb = boxes[mask]; vs = scores[mask]
            cids = np.argmax(vs, axis=1)
            confs = max_s[mask]

            ih, iw = self.input_shape[2], self.input_shape[3]
            oh, ow = original_shape[:2]
            sx, sy = ow / iw, oh / ih

            dets = []
            for i in range(len(vb)):
                xc, yc, w, h = vb[i]
                xc *= sx; yc *= sy; w *= sx; h *= sy
                cid = cids[i]

                if self.mode == BotMode.TRIGGER:
                    if cid == 0:
                        h *= TriggerConfig.ENEMY_HEIGHT_REDUCTION
                    elif cid == 1:
                        w *= TriggerConfig.ENEMY_HEAD_BOX_MULTIPLIER
                        h *= TriggerConfig.ENEMY_HEAD_BOX_MULTIPLIER
                else:
                    if cid == 1:
                        w *= TriggerConfig.ENEMY_HEAD_SIZE_MULTIPLIER
                        h *= TriggerConfig.ENEMY_HEAD_SIZE_MULTIPLIER

                dets.append({
                    'class_id': cid, 'confidence': confs[i],
                    'bbox': [xc - w/2, yc - h/2, xc + w/2, yc + h/2],
                    'center': [xc, yc],
                })
            return dets
        except Exception:
            return []

    # ==================== 几何头部 ====================
    def _calc_geometric_heads(self, detections) -> list:
        bodies = [d for d in detections
                  if d['class_id'] == TriggerConfig.ENEMY_CLASS_ID]
        heads  = [d for d in detections
                  if d['class_id'] == TriggerConfig.ENEMY_HEAD_CLASS_ID]
        geo = []
        for body in bodies:
            if body['confidence'] < TriggerConfig.GEOMETRIC_HEAD_CONFIDENCE_THRESHOLD:
                continue
            bx1, by1, bx2, by2 = body['bbox']
            bw, bh = bx2 - bx1, by2 - by1
            if bw < TriggerConfig.MIN_BODY_SIZE or bh < TriggerConfig.MIN_BODY_SIZE:
                continue
            bcx = (bx1 + bx2) / 2
            if any(abs((hx1 + hx2)/2 - bcx) < bw * 0.6 and -50 < (by1 - hy2) < 100
                   for h in heads
                   for hx1, hy1, hx2, hy2 in [h['bbox']]):
                continue
            bcy = (by1 + by2) / 2
            hw = bw * TriggerConfig.HEAD_WIDTH_RATIO
            hh = hw * TriggerConfig.HEAD_HEIGHT_RATIO
            hcx = bcx
            hcy = bcy + bh * TriggerConfig.HEAD_OFFSET_Y
            geo.append({
                'class_id': TriggerConfig.ENEMY_HEAD_CLASS_ID,
                'confidence': 0.85,
                'bbox': [
                    max(0, hcx - hw/2), max(0, hcy - hh/2),
                    min(self.capture_width,  hcx + hw/2),
                    min(self.capture_height, hcy + hh/2),
                ],
                'center': [hcx, hcy],
            })
        return geo

    # ==================== 目标选择 ====================
    def _select_aim_target(self, detections):
        heads = [d for d in detections
                 if d['class_id'] == TriggerConfig.ENEMY_HEAD_CLASS_ID]
        if not heads:
            return None
        cx = self.capture_width / 2.0
        cy = self.capture_height / 2.0
        rx1 = cx - TriggerConfig.MOUSE_RESPONSE_WIDTH / 2
        ry1 = cy - TriggerConfig.MOUSE_RESPONSE_HEIGHT / 2
        rx2 = cx + TriggerConfig.MOUSE_RESPONSE_WIDTH / 2
        ry2 = cy + TriggerConfig.MOUSE_RESPONSE_HEIGHT / 2
        in_range = [h for h in heads
                    if rx1 <= h['center'][0] <= rx2
                    and ry1 <= h['center'][1] <= ry2]
        if not in_range:
            return None
        in_range.sort(key=lambda d: d['center'][0])
        return in_range[0]

    def _check_trigger_target(self, detections):
        if not detections:
            return None
        cx, cy = self.capture_width // 2, self.capture_height // 2
        best, best_d = None, float('inf')
        for d in detections:
            if TriggerConfig.ONLY_HEADSHOTS and \
               d['class_id'] == TriggerConfig.ENEMY_CLASS_ID:
                continue
            x1, y1, x2, y2 = d['bbox']
            if x1 <= cx <= x2 and y1 <= cy <= y2:
                tcx, tcy = d['center']
                dist = math.sqrt((cx - tcx)**2 + (cy - tcy)**2)
                if dist < best_d:
                    best_d = dist
                    best = {
                        'class': TriggerConfig.CLASS_NAMES.get(
                            d['class_id'], str(d['class_id'])),
                        'conf': d['confidence'],
                        'distance': dist,
                        'box': (x1, y1, x2, y2),
                        'center': (tcx, tcy),
                    }
        return best

    # ==================== 主处理 ====================
    def process_frame(self):
        frame = self.capture_screen()

        # 内存管理
        self.frame_counter += 1
        if TriggerConfig.ENABLE_MEMORY_MONITORING:
            if self.frame_counter % TriggerConfig.MEMORY_CLEANUP_INTERVAL == 0:
                gc.collect()
            if self.frame_counter % TriggerConfig.GPU_MEMORY_CLEANUP_INTERVAL == 0:
                gc.collect()
            if self.frame_counter % 30 == 0:
                self.stats['memory_mb'] = \
                    self.process.memory_info().rss / 1024 / 1024

        detections = self.detect_targets(frame)

        aim_target = trigger_info = None
        if self.mode == BotMode.AIM:
            aim_target = self._process_aim(detections)
        else:
            trigger_info = self._check_trigger_target(detections)
            if trigger_info:
                self.stats['triggers'] += 1
                self.mouse.trigger_click(TriggerConfig.TRIGGER_CLICK_INTERVAL)

        if detections:
            self.stats['detections'] += len(detections)

        # 调试预览
        if TriggerConfig.SHOW_DEBUG and self._debug_window:
            dbg = self._render_debug(
                frame, detections, aim_target, trigger_info)
            self._debug_window.show_frame(dbg)

    def _process_aim(self, detections):
        # 自瞄仅当按住 Shift 键时触发
        if not self.mouse.is_shift_pressed():
            return None

        target = self._select_aim_target(detections)
        if not target:
            return None

        cx, cy = self.capture_width / 2.0, self.capture_height / 2.0
        tx, ty = target['center']
        dx = tx - cx
        dy = ty - cy
        dist = math.sqrt(dx*dx + dy*dy)

        if dist <= SmoothConfig.DEAD_ZONE:
            # 准星已在目标上 → 直接开枪
            if abs(dx) <= self.alignment_tolerance and abs(dy) <= self.alignment_tolerance:
                self.mouse.trigger_click(TriggerConfig.TRIGGER_CLICK_INTERVAL)
            return target

        # 距离自适应平滑因子
        if SmoothConfig.DISTANCE_ADAPTIVE:
            if dist > SmoothConfig.FAR_THRESHOLD:
                s = SmoothConfig.FAR_SMOOTHING
            elif dist > SmoothConfig.MID_THRESHOLD:
                s = SmoothConfig.MID_SMOOTHING
            elif dist > SmoothConfig.NEAR_THRESHOLD:
                s = SmoothConfig.CLOSE_SMOOTHING
            else:
                s = SmoothConfig.NEAR_SMOOTHING
        else:
            s = SmoothConfig.BASE_SMOOTHING

        mx, my = dx * s, dy * s

        # 单帧上限
        mag = math.sqrt(mx*mx + my*my)
        if mag > SmoothConfig.MAX_MOVE_PER_STEP:
            scale = SmoothConfig.MAX_MOVE_PER_STEP / mag
            mx *= scale; my *= scale

        # 噪声
        if SmoothConfig.HUMANIZE and SmoothConfig.NOISE_STDDEV > 0:
            mx += random.gauss(0, SmoothConfig.NOISE_STDDEV)
            my += random.gauss(0, SmoothConfig.NOISE_STDDEV)

        # 子像素
        if SmoothConfig.SUBPIXEL_ACCUMULATION:
            mx += self._subpixel_rem_x
            my += self._subpixel_rem_y
            ix, iy = int(round(mx)), int(round(my))
            self._subpixel_rem_x = mx - ix
            self._subpixel_rem_y = my - iy
        else:
            ix, iy = int(round(mx)), int(round(my))

        if ix == 0 and abs(dx) >= self.alignment_tolerance:
            ix = 1 if mx > 0 else -1
        if iy == 0 and abs(dy) >= self.alignment_tolerance:
            iy = 1 if my > 0 else -1

        if ix != 0 or iy != 0:
            self.mouse.move_relative(ix, iy)

        if abs(dx) <= self.alignment_tolerance and abs(dy) <= self.alignment_tolerance:
            self.mouse.trigger_click(TriggerConfig.TRIGGER_CLICK_INTERVAL)

        return target

    # ==================== 调试渲染（OpenCV 绘制 → PyQt5 显示） ====================
    def _render_debug(self, frame, detections, aim_target, trigger_info):
        """在帧上用 OpenCV 绘制标注，返回给 PyQt5 显示"""
        dw = TriggerConfig.DEBUG_WINDOW_SIZE
        dh = int(dw * self.capture_height / self.capture_width)
        disp = cv2.resize(frame, (dw, dh))
        sfx = dw / self.capture_width
        sfy = dh / self.capture_height
        cxd, cyd = dw // 2, dh // 2

        # ---- 检测框 ----
        for d in (detections or []):
            x1, y1, x2, y2 = d['bbox']
            pt1 = (int(x1*sfx), int(y1*sfy))
            pt2 = (int(x2*sfx), int(y2*sfy))
            color = (0, 0, 255) if d['class_id'] == 1 else (0, 255, 0)
            cv2.rectangle(disp, pt1, pt2, color, 2 if d['class_id']==0 else 3)
            lbl = f"{TriggerConfig.CLASS_NAMES.get(d['class_id'], d['class_id'])}:{d['confidence']:.2f}"
            cv2.putText(disp, lbl, (pt1[0], pt1[1]-5),
                        cv2.FONT_HERSHEY_SIMPLEX, 0.4, color, 1)

        # ---- 准星 ----
        cv2.circle(disp, (cxd, cyd), 4, (0, 0, 255), -1)
        cv2.circle(disp, (cxd, cyd), 7, (0, 0, 255), 1)

        # ---- 模式特定 ----
        if self.mode == BotMode.AIM and aim_target:
            tx = int(aim_target['center'][0] * sfx)
            ty = int(aim_target['center'][1] * sfy)
            bx1, by1, bx2, by2 = aim_target['bbox']
            cv2.rectangle(disp,
                          (int(bx1*sfx), int(by1*sfy)),
                          (int(bx2*sfx), int(by2*sfy)),
                          (0, 255, 255), 2)
            cv2.circle(disp, (tx, ty), 4, (0, 255, 255), -1)
            cv2.line(disp, (cxd, cyd), (tx, ty), (255, 0, 255), 1)

        elif self.mode == BotMode.TRIGGER:
            rpx = int(TriggerConfig.TRIGGER_RADIUS * sfx)
            cv2.circle(disp, (cxd, cyd), rpx, (255, 255, 0), 1)
            if trigger_info:
                cv2.putText(disp,
                            f"HIT: {trigger_info['class']} {trigger_info['conf']:.2f}",
                            (cxd+20, cyd-10),
                            cv2.FONT_HERSHEY_SIMPLEX, 0.6, (0, 255, 255), 2)

        # ---- 信息面板 ----
        overlay = disp.copy()
        cv2.rectangle(overlay, (5, 5), (300, 130), (0, 0, 0), -1)
        cv2.addWeighted(overlay, 0.5, disp, 0.5, 0, disp)
        y = 25
        sc = (0, 255, 0) if self.is_enabled else (0, 0, 255)
        cv2.putText(disp, f"Status: {'ON' if self.is_enabled else 'OFF'}",
                    (12, y), cv2.FONT_HERSHEY_SIMPLEX, 0.5, sc, 2)
        y += 22
        cv2.putText(disp, f"Mode: {self.mode.upper()}",
                    (12, y), cv2.FONT_HERSHEY_SIMPLEX, 0.5, (255, 200, 0), 2)
        y += 22
        cv2.putText(disp, f"FPS: {self.fps}  Detect: {self.stats['detections']}",
                    (12, y), cv2.FONT_HERSHEY_SIMPLEX, 0.45, (255,255,255), 1)
        y += 20
        cv2.putText(disp, f"Trigger: {self.stats['triggers']}  Click: {self.stats['clicks']}",
                    (12, y), cv2.FONT_HERSHEY_SIMPLEX, 0.45, (255,255,255), 1)
        y += 20
        cv2.putText(disp, f"Capture: {self.capture_width}x{self.capture_height}",
                    (12, y), cv2.FONT_HERSHEY_SIMPLEX, 0.45, (180,180,180), 1)
        cv2.putText(disp, "F5:ON/OFF | F6:Mode | F9:Debug | 5:Headshot | END:Exit",
                    (12, dh-10), cv2.FONT_HERSHEY_SIMPLEX, 0.4, (160,160,160), 1)

        return disp

    # ==================== QTimer 驱动 ====================
    def _tick(self):
        """QTimer 每帧回调"""
        if self._tick_guard:
            return  # 防止重叠调用
        self._tick_guard = True
        try:
            if self.is_running and self.is_enabled:
                self.process_frame()

            # FPS 统计
            self._fps_frame_count += 1
            if time.time() - self._fps_last_update >= 1.0:
                self.fps = self._fps_frame_count
                self._fps_frame_count = 0
                self._fps_last_update = time.time()
        finally:
            self._tick_guard = False

    # ==================== 热键回调 ====================
    def toggle_enabled(self):
        self.is_enabled = not self.is_enabled
        print(f">>> {'ON' if self.is_enabled else 'OFF'}")

    def toggle_debug(self):
        TriggerConfig.SHOW_DEBUG = not TriggerConfig.SHOW_DEBUG
        if TriggerConfig.SHOW_DEBUG:
            if not self._debug_window:
                self._create_debug_window()
        else:
            self._destroy_debug_window()
        print(f">>> Debug: {'ON' if TriggerConfig.SHOW_DEBUG else 'OFF'}")

    def toggle_headshot(self):
        TriggerConfig.ONLY_HEADSHOTS = not TriggerConfig.ONLY_HEADSHOTS
        print(f">>> Headshot Only: "
              f"{'ON' if TriggerConfig.ONLY_HEADSHOTS else 'OFF'}")

    # ==================== 启动 & 清理 ====================
    def run(self):
        # 注册热键
        keyboard.on_press_key(TriggerConfig.TOGGLE_KEY,
                              lambda _: self.toggle_enabled())
        keyboard.on_press_key(TriggerConfig.MODE_SWITCH_KEY,
                              lambda _: self.switch_mode())
        keyboard.on_press_key(TriggerConfig.DEBUG_TOGGLE_KEY,
                              lambda _: self.toggle_debug())
        keyboard.on_press_key(TriggerConfig.HEADSHOT_TOGGLE_KEY,
                              lambda _: self.toggle_headshot())
        keyboard.on_press_key(TriggerConfig.EXIT_KEY,
                              lambda _: self.stop())

        print(f"\n>>> 运行中...")
        print(f"    F5=开关 | F6=模式({self.mode.upper()}) | "
              f"F9=调试 | 5=爆头 | END=退出")
        print(f"    屏幕左上角: 1=自瞄  0=扳机\n")

        # PyQt5 事件循环（阻塞直到 app.quit()）
        self._app.exec_()

    def stop(self):
        self.is_running = False
        self._timer.stop()
        self._app.quit()

    def cleanup(self):
        print("\n>>> 退出中...")
        keyboard.unhook_all()
        try:
            self.mouse.close()
        except Exception:
            pass
        self._destroy_debug_window()
        if self._mode_indicator:
            self._mode_indicator.close()
        gc.collect()
        print(">>> 已退出")


def main():
    bot = UnifiedBot()
    bot.run()
    bot.cleanup()


if __name__ == "__main__":
    main()