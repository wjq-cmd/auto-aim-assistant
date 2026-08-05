import numpy as np
import mss
import time
import ctypes
from ctypes import wintypes
import onnxruntime as ort
import keyboard
import cv2


# ============================================================
# HKM DLL 加载 + 函数签名 (替代 mouse_controller)
# ============================================================
_HKM = ctypes.WinDLL(r"F:\mouse\wyhkm.dll")

# 常量
HDT_MOUSE = 3
DPIM_CURRENT = 4
HKM_FAIL = 0xFFFFFFFF

# 移动模式常量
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


class TriggerConfig:
    """触发机器人配置"""
    # 模型配置
    MODEL_PATH = "yolov8s.onnx" #把自己训练的模型直接放进来就好
    CONFIDENCE_THRESHOLD = 0.4
    
    # 屏幕捕获
    CAPTURE_WIDTH = 256
    CAPTURE_HEIGHT = 256
    
    # 鼠标响应范围（中心区域）
    MOUSE_RESPONSE_WIDTH = 256
    MOUSE_RESPONSE_HEIGHT = 256
    
    # 触发配置
    CLICK_INTERVAL = 0.37  # 点击间隔（秒）
    MOVE_INTERVAL = 0.02  # 鼠标移动间隔（秒）

    # 边界框调整配置
    ENEMY_HEAD_SIZE_MULTIPLIER = 1.0  # enemy_head框大小倍数

    # 智能点击检测
    SMART_CLICK_DETECTION = True  # 避免与手动点击冲突
    
    # 性能配置
    FPS_LIMIT = 120
    USE_GPU = True
    USE_TENSORRT = False
    
    # 类别配置
    ENEMY_CLASS_ID = 0
    ENEMY_HEAD_CLASS_ID = 1
    CLASS_NAMES = {0: "enemy", 1: "enemy_head"}
    
    # 热键配置
    TOGGLE_KEY = "f5"  # 开关键
    EXIT_KEY = "0"  # 退出键
    
    # 几何计算头部配置
    USE_GEOMETRIC_HEAD = True  # 当检测不到head时，基于body几何计算
    GEOMETRIC_HEAD_CONFIDENCE_THRESHOLD = 0.5  # 只对高置信度的body进行几何计算
    HEAD_WIDTH_RATIO = 0.6    # 头部宽度相对body宽度
    HEAD_HEIGHT_RATIO = 0.6   # 头部高度相对头部宽度
    HEAD_OFFSET_Y = -0.4      # 头部中心相对body中心的Y轴偏移（负数向上）
    MIN_BODY_SIZE = 20  # 最小body尺寸


class TriggerMouseController:
    """鼠标控制器 — 使用 wyhkm.dll 控制鼠标移动和点击"""

    def __init__(self):
        self.user32 = ctypes.windll.user32
        self.last_move_time = 0.0
        self.last_click_time = 0.0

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
        self.screen_w = self.user32.GetSystemMetrics(0)
        self.screen_h = self.user32.GetSystemMetrics(1)

        _HKM.HKMSetMouseSpeed(self._hkm_handle, 5)
        _HKM.HKMSetMouseInterval(self._hkm_handle, 1, 5)
        _HKM.HKMSetMouseMoveTimeout(self._hkm_handle, 5000)
        _HKM.HKMSetMode(self._hkm_handle, HDEMI_MOVE, HDEMM_DEFAULT)

        print(f"    屏幕: {self.screen_w}x{self.screen_h}  |  模式: 相对移动 (HDEMM_DEFAULT)")
        print("    设备已配置 — wyhkm.dll move_r2 + LeftClick")

    def is_mouse_pressed(self) -> bool:
        """检测鼠标左键是否被按下"""
        return self.user32.GetAsyncKeyState(0x01) & 0x8000 != 0

    def _ready_for_move(self) -> bool:
        if TriggerConfig.SMART_CLICK_DETECTION and self.is_mouse_pressed():
            return False
        if (time.time() - self.last_move_time) < TriggerConfig.MOVE_INTERVAL:
            return False
        return True

    def _ready_for_click(self) -> bool:
        if TriggerConfig.SMART_CLICK_DETECTION and self.is_mouse_pressed():
            return False
        if (time.time() - self.last_click_time) < TriggerConfig.CLICK_INTERVAL:
            return False
        return True

    def move_relative(self, dx: float, dy: float) -> bool:
        """HKM DLL 相对移动 — move_r2"""
        if not self._ready_for_move():
            return False

        move_x = int(round(dx))
        move_y = int(round(dy))
        if move_x == 0 and move_y == 0:
            return False

        _HKM.HKMMoveR2(self._hkm_handle, move_x, move_y)
        self.last_move_time = time.time()
        return True

    def move_absolute(self, x: float, y: float) -> bool:
        """HKM DLL 绝对移动 — move_to (预留)"""
        if not self._ready_for_move():
            return False

        abs_x = int(round(x))
        abs_y = int(round(y))

        # 绝对移动需要 HKMMoveTo，这里暂用相对方式
        _HKM.HKMMoveR2(self._hkm_handle, abs_x, abs_y)
        self.last_move_time = time.time()
        return True

    def trigger_post_message_click(self) -> bool:
        """HKM DLL 左键单击 — LeftClick (替代 PostMessage)"""
        if not self._ready_for_click():
            return False

        _HKM.HKMLeftClick(self._hkm_handle)
        self.last_click_time = time.time()
        return True

    def close(self) -> None:
        if self._hkm_handle:
            _HKM.HKMClose(self._hkm_handle)
            print("[*] HKM 设备已关闭")
            self._hkm_handle = None



class TriggerBot:
    """触发机器人主类"""
    
    def __init__(self):
        print("=" * 50)
        print("  触发机器人 - Trigger Bot")
        print("=" * 50)
        
        # 加载ONNX模型
        self.load_onnx_model()
        
        # 获取屏幕信息
        user32 = ctypes.windll.user32
        self.screen_width = user32.GetSystemMetrics(0)
        self.screen_height = user32.GetSystemMetrics(1)
        
        # 计算捕获区域
        self.capture_width = TriggerConfig.CAPTURE_WIDTH
        self.capture_height = TriggerConfig.CAPTURE_HEIGHT
        self.capture_left = (self.screen_width - self.capture_width) // 2
        self.capture_top = (self.screen_height - self.capture_height) // 2
        
        self.monitor = {
            "left": self.capture_left,
            "top": self.capture_top,
            "width": self.capture_width,
            "height": self.capture_height
        }
        
        # 初始化组件
        self.sct = mss.mss()
        self.mouse = TriggerMouseController()

        # 状态
        self.is_running = True
        self.is_enabled = False
        self.fps = 0
        self._movement_cooldown_until = 0.0
        self.alignment_tolerance = 1.0

        print(f"屏幕: {self.screen_width}x{self.screen_height}")
        print(f"捕获: {self.capture_width}x{self.capture_height}")
        print(f"热键: F5=开关 | END=退出")
        print("=" * 50)
    
    def load_onnx_model(self):
        """加载ONNX模型"""
        try:
            providers = []
            provider_options = []
            
            if TriggerConfig.USE_GPU:
                available = ort.get_available_providers()
                
                # TensorRT
                if 'TensorrtExecutionProvider' in available:
                    providers.append('TensorrtExecutionProvider')
                    provider_options.append({
                        'device_id': 0,
                        'trt_max_workspace_size': 2147483648,
                        'trt_fp16_enable': True,
                        'trt_engine_cache_enable': True,
                    })
                # CUDA
                elif 'CUDAExecutionProvider' in available:
                    providers.append('CUDAExecutionProvider')
                    provider_options.append({
                        'device_id': 0,
                        'gpu_mem_limit': 2 * 1024 * 1024 * 1024,
                    })
            
            # CPU fallback
            providers.append('CPUExecutionProvider')
            provider_options.append({})
            
            # 创建会话
            sess_options = ort.SessionOptions()
            sess_options.graph_optimization_level = ort.GraphOptimizationLevel.ORT_ENABLE_ALL
            
            self.ort_session = ort.InferenceSession(
                TriggerConfig.MODEL_PATH,
                sess_options=sess_options,
                providers=providers,
                provider_options=provider_options
            )
            
            # 获取模型信息
            self.input_name = self.ort_session.get_inputs()[0].name
            self.input_shape = self.ort_session.get_inputs()[0].shape
            self.output_names = [output.name for output in self.ort_session.get_outputs()]
            
            print(f"模型: {TriggerConfig.MODEL_PATH}")
            print(f"加速: {self.ort_session.get_providers()[0]}")
            
        except Exception:
            print("模型加载失败")
            raise
    
    def capture_screen(self):
        """捕获屏幕"""
        screenshot = self.sct.grab(self.monitor)
        img_array = np.array(screenshot)[:, :, :3]
        return img_array
    
    def detect_targets(self, frame):
        """ONNX模型检测 + 几何计算"""
        try:
            input_height, input_width = self.input_shape[2], self.input_shape[3]

            img_array = cv2.resize(frame, (input_width, input_height), interpolation=cv2.INTER_LINEAR)
            img_array = img_array.astype(np.float32) * (1.0 / 255.0)
            img_array = np.transpose(img_array, (2, 0, 1))
            img_array = img_array[None]

            outputs = self.ort_session.run(self.output_names, {self.input_name: img_array})
            detections = self.postprocess(outputs[0], frame.shape)
            
            # 如果启用几何计算，为高置信度的body添加几何head
            if TriggerConfig.USE_GEOMETRIC_HEAD:
                geometric_heads = self.calculate_geometric_heads(detections)
                detections.extend(geometric_heads)

            return detections

        except Exception:
            return []
    
    def calculate_geometric_heads(self, detections):
        """为高置信度的body几何计算head"""
        # 分离body和head
        bodies = [d for d in detections if d['class_id'] == TriggerConfig.ENEMY_CLASS_ID]
        heads = [d for d in detections if d['class_id'] == TriggerConfig.ENEMY_HEAD_CLASS_ID]
        
        geometric_heads = []
        
        for body in bodies:
            # 过滤条件1: 置信度
            if body['confidence'] < TriggerConfig.GEOMETRIC_HEAD_CONFIDENCE_THRESHOLD:
                continue
            
            # 过滤条件2: 尺寸
            bx1, by1, bx2, by2 = body['bbox']
            body_width = bx2 - bx1
            body_height = by2 - by1
            if body_width < TriggerConfig.MIN_BODY_SIZE or body_height < TriggerConfig.MIN_BODY_SIZE:
                continue
            
            # 检查是否已有head
            body_center_x = (bx1 + bx2) / 2
            has_head = False
            for head in heads:
                hx1, hy1, hx2, hy2 = head['bbox']
                head_center_x = (hx1 + hx2) / 2
                x_dist = abs(head_center_x - body_center_x)
                y_dist = by1 - hy2
                if x_dist < body_width * 0.6 and -50 < y_dist < 100:
                    has_head = True
                    break
            
            if has_head:
                continue
            
            # 几何计算head位置
            body_center_y = (by1 + by2) / 2
            head_width = body_width * TriggerConfig.HEAD_WIDTH_RATIO
            head_height = head_width * TriggerConfig.HEAD_HEIGHT_RATIO
            head_center_x = body_center_x
            head_center_y = body_center_y + (body_height * TriggerConfig.HEAD_OFFSET_Y)
            
            head_x1 = max(0, head_center_x - head_width / 2)
            head_y1 = max(0, head_center_y - head_height / 2)
            head_x2 = min(self.capture_width, head_center_x + head_width / 2)
            head_y2 = min(self.capture_height, head_center_y + head_height / 2)
            
            geometric_heads.append({
                'class_id': TriggerConfig.ENEMY_HEAD_CLASS_ID,
                'confidence': 0.85,
                'bbox': [head_x1, head_y1, head_x2, head_y2],
                'center': [head_center_x, head_center_y]
            })
        
        return geometric_heads
    
    def postprocess(self, output, original_shape):
        """后处理YOLO输出"""
        try:
            # 处理输出格式
            if len(output.shape) == 3:
                output = output[0]
            if output.shape[0] < output.shape[1]:
                output = output.transpose()
            
            # 提取boxes和scores
            boxes = output[:, :4]
            scores = output[:, 4:]
            
            # 置信度过滤
            max_scores = np.max(scores, axis=1)
            valid_mask = max_scores >= TriggerConfig.CONFIDENCE_THRESHOLD
            
            if not np.any(valid_mask):
                return []
            
            valid_boxes = boxes[valid_mask]
            valid_scores = scores[valid_mask]
            class_ids = np.argmax(valid_scores, axis=1)
            confidences = max_scores[valid_mask]
            
            # 坐标缩放
            input_height, input_width = self.input_shape[2], self.input_shape[3]
            original_height, original_width = original_shape[:2]
            scale_x = original_width / input_width
            scale_y = original_height / input_height
            
            detections = []
            for i in range(len(valid_boxes)):
                x_center, y_center, width, height = valid_boxes[i]
                
                x_center *= scale_x
                y_center *= scale_y
                width *= scale_x
                height *= scale_y
                
                class_id = class_ids[i]
                # 调整框大小
                if class_id == 1:
                    width *= TriggerConfig.ENEMY_HEAD_SIZE_MULTIPLIER
                    height *= TriggerConfig.ENEMY_HEAD_SIZE_MULTIPLIER
                
                # 转为边界框
                x1, y1 = x_center - width / 2, y_center - height / 2
                x2, y2 = x_center + width / 2, y_center + height / 2
                
                detections.append({
                    'class_id': class_ids[i],
                    'confidence': confidences[i],
                    'bbox': [x1, y1, x2, y2],
                    'center': [x_center, y_center]
                })
            
            return detections
            
        except Exception:
            return []
    
    
    def check_crosshair_on_target(self, detections):
        """检查准星是否在目标框内"""
        if not detections:
            return None
        
        crosshair_x = self.capture_width // 2
        crosshair_y = self.capture_height // 2
        
        best_target = None
        min_distance = float('inf')
        
        for detection in detections:
            x1, y1, x2, y2 = detection['bbox']
            cx, cy = detection['center']
            
            # 准星在框内
            if x1 <= crosshair_x <= x2 and y1 <= crosshair_y <= y2:
                distance = ((crosshair_x - cx)**2 + (crosshair_y - cy)**2)**0.5
                if distance < min_distance:
                    min_distance = distance
                    best_target = detection
        
        return best_target

    @staticmethod
    def is_crosshair_on_detection(detection, crosshair_x: float, crosshair_y: float) -> bool:
        x1, y1, x2, y2 = detection['bbox']
        return x1 <= crosshair_x <= x2 and y1 <= crosshair_y <= y2
    
    def process_frame(self):
        """处理帧"""
        frame = self.capture_screen()
        detections = self.detect_targets(frame)
        target = self.select_enemy_head_target(detections)

        if not target:
            return

        crosshair_x = self.capture_width / 2
        crosshair_y = self.capture_height / 2

        target_x, target_y = target['center']
        dx = target_x - crosshair_x
        dy = target_y - crosshair_y

        move_x = int(round(dx))
        move_y = int(round(dy))

        if move_x == 0 and abs(dx) >= 1.0:
            move_x = 1 if dx > 0 else -1
        if move_y == 0 and abs(dy) >= 1.0:
            move_y = 1 if dy > 0 else -1

        moved = False
        if move_x != 0 or move_y != 0:
            if self.mouse.move_relative(move_x, move_y):
                moved = True
                self._movement_cooldown_until = max(
                    self._movement_cooldown_until,
                    self.mouse.last_move_time + TriggerConfig.MOVE_INTERVAL
                )
                dx -= move_x
                dy -= move_y

        # 检查是否对齐，对齐后立即点击
        if abs(dx) <= self.alignment_tolerance and abs(dy) <= self.alignment_tolerance :#and TriggerConfig.auto_aim:
            self.mouse.trigger_post_message_click()

    def select_enemy_head_target(self, detections):
        """
        选择enemy_head目标
        策略：
        1. 只选择在鼠标响应范围内的head
        2. 从左到右排序，选择最左边的
        """
        if not detections:
            return None

        crosshair_x = self.capture_width / 2
        crosshair_y = self.capture_height / 2

        # 计算鼠标响应范围
        response_x1 = crosshair_x - TriggerConfig.MOUSE_RESPONSE_WIDTH / 2
        response_y1 = crosshair_y - TriggerConfig.MOUSE_RESPONSE_HEIGHT / 2
        response_x2 = crosshair_x + TriggerConfig.MOUSE_RESPONSE_WIDTH / 2
        response_y2 = crosshair_y + TriggerConfig.MOUSE_RESPONSE_HEIGHT / 2

        # 筛选所有head检测
        head_detections = [
            detection for detection in detections
            if detection['class_id'] == TriggerConfig.ENEMY_HEAD_CLASS_ID
        ]

        if not head_detections:
            return None

        # 过滤：只保留在响应范围内的head
        heads_in_range = []
        for head in head_detections:
            cx, cy = head['center']
            if response_x1 <= cx <= response_x2 and response_y1 <= cy <= response_y2:
                heads_in_range.append(head)

        if not heads_in_range:
            return None

        # 从左到右排序（按x坐标），选择最左边的
        heads_in_range.sort(key=lambda det: det['center'][0])
        return heads_in_range[0]
    
    def toggle_enabled(self):
        """切换启用状态"""
        self.is_enabled = not self.is_enabled
        print(f"触发器: {'ON' if self.is_enabled else 'OFF'}")
    
    def run(self):
        """主循环"""
        keyboard.on_press_key(TriggerConfig.TOGGLE_KEY, lambda _: self.toggle_enabled())
        keyboard.on_press_key(TriggerConfig.EXIT_KEY, lambda _: self.stop())
        
        print("运行中... 按F5开关，按END退出\n")
        
        frame_time = 1.0 / TriggerConfig.FPS_LIMIT
        last_fps_update = time.time()
        frame_count = 0
        
        try:
            while self.is_running:
                start_time = time.time()
                
                if self.is_enabled and time.time() >= self._movement_cooldown_until:
                    self.process_frame()
                
                # FPS统计
                frame_count += 1
                if time.time() - last_fps_update >= 1.0:
                    self.fps = frame_count
                    frame_count = 0
                    last_fps_update = time.time()
                    if self.is_enabled:
                        print(f"\rFPS: {self.fps}", end='')
                
                # 限制帧率
                elapsed = time.time() - start_time
                if elapsed < frame_time:
                    time.sleep(frame_time - elapsed)
        
        except KeyboardInterrupt:
            pass
        finally:
            self.cleanup()
    
    def stop(self):
        """停止系统"""
        self.is_running = False
    
    def cleanup(self):
        """清理资源"""
        print("\n\n退出中...")
        keyboard.unhook_all()
        try:
            self.mouse.close()
        except Exception:
            pass
        print("已退出")


def main():
    trigger_bot = TriggerBot()
    trigger_bot.run()


if __name__ == "__main__":
    main()