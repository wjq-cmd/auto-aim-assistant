"""
YOLO 模型可视化脚本 — 查看 v8s_320_fp16.onnx 的输出
用法:
    python visualize_model.py                      # 实时截屏推理
    python visualize_model.py --image test.jpg     # 对指定图片推理
    python visualize_model.py --video              # 实时摄像头/截屏连续推理
"""
import argparse
import time
import numpy as np
import onnxruntime as ort
import cv2

# ============================================================
# 配置
# ============================================================
MODEL_PATH = r"E:\mouse\v8s_320_fp16.onnx"
INPUT_SIZE = 320                        # 模型输入尺寸
IOU_THRESHOLD = 0.45                    # NMS IoU 阈值

# 用可变容器替代 global，避免 Python global 声明的作用域问题
_CFG = {"conf": 0.25}                   # 显示阈值



def get_conf():
    return _CFG["conf"]


def set_conf(v):
    _CFG["conf"] = max(0.05, min(1.0, v))

# 类别 — 来自 类别与介绍.txt
CLASS_NAMES = {
    0: "敌人",
    1: "头",
    2: "友军",
    3: "人机",
    4: "倒地",
    5: "道具",
}

# 每类的 BGR 颜色
CLASS_COLORS = {
    0: (0, 0, 255),      # 敌人 — 红色
    1: (0, 255, 255),    # 头   — 黄色
    2: (0, 255, 0),      # 友军 — 绿色
    3: (255, 0, 0),      # 人机 — 蓝色
    4: (0, 165, 255),    # 倒地 — 橙色
    5: (255, 0, 255),    # 道具 — 紫色
}


def load_model(model_path: str, use_gpu: bool = True):
    """加载 ONNX 模型"""
    providers = []
    if use_gpu:
        available = ort.get_available_providers()
        if 'CUDAExecutionProvider' in available:
            providers.append('CUDAExecutionProvider')
        elif 'TensorrtExecutionProvider' in available:
            providers.append('TensorrtExecutionProvider')

    providers.append('CPUExecutionProvider')

    session = ort.InferenceSession(model_path, providers=providers)
    print(f"[模型] {model_path}")
    print(f"[加速] {session.get_providers()[0]}")

    # 打印模型信息
    inp = session.get_inputs()[0]
    out = session.get_outputs()[0]
    print(f"[输入] {inp.name}: {inp.shape}  ({inp.type})")
    print(f"[输出] {out.name}: {out.shape}  ({out.type})")
    print(f"[类别] {len(CLASS_NAMES)} 类: {CLASS_NAMES}")
    print()

    return session, inp.name, [o.name for o in session.get_outputs()]


def preprocess(frame: np.ndarray):
    """
    预处理: BGR → RGB, resize to 320x320, normalize to [0,1], NCHW
    """
    img = cv2.cvtColor(frame, cv2.COLOR_BGR2RGB)
    img = cv2.resize(img, (INPUT_SIZE, INPUT_SIZE), interpolation=cv2.INTER_LINEAR)
    img = img.astype(np.float32) / 255.0
    img = np.transpose(img, (2, 0, 1))        # HWC -> CHW
    img = np.expand_dims(img, axis=0)          # CHW -> NCHW
    return img


def raw_output_stats(output: np.ndarray):
    """打印原始输出的统计信息"""
    print("=" * 60)
    print("  原始输出分析")
    print("=" * 60)
    print(f"原始 shape: {output.shape}")

    # 拆解
    if len(output.shape) == 3:
        output = output[0]                     # [1, 10, 2100] -> [10, 2100]
    if output.shape[0] < output.shape[1]:
        output = output.transpose()            # [10, 2100] -> [2100, 10]

    num_anchors = output.shape[0]
    num_dims = output.shape[1]

    boxes = output[:, :4]                      # [N, 4] — cx, cy, w, h
    scores = output[:, 4:]                     # [N, 6] — 每类分数

    print(f"展平后: {output.shape}  ({num_anchors} 个 anchor, {num_dims} 维)")
    print(f"  Boxes (前4列)  — cx, cy, w, h (归一化到 0~1)")
    print(f"  Scores (后6列) — 每类置信度")

    # 原始 boxes 统计
    print(f"\n--- Boxes 统计 (归一化值) ---")
    print(f"  cx: min={boxes[:,0].min():.4f}  max={boxes[:,0].max():.4f}  mean={boxes[:,0].mean():.4f}")
    print(f"  cy: min={boxes[:,1].min():.4f}  max={boxes[:,1].max():.4f}  mean={boxes[:,1].mean():.4f}")
    print(f"  w:  min={boxes[:,2].min():.4f}  max={boxes[:,2].max():.4f}  mean={boxes[:,2].mean():.4f}")
    print(f"  h:  min={boxes[:,3].min():.4f}  max={boxes[:,3].max():.4f}  mean={boxes[:,3].mean():.4f}")

    # 每类最大置信度统计
    print(f"\n--- 每类最大置信度 ---")
    for cls_id, cls_name in CLASS_NAMES.items():
        cls_scores = scores[:, cls_id]
        top5_idx = np.argsort(cls_scores)[-5:][::-1]
        top5_vals = cls_scores[top5_idx]
        print(f"  {cls_name}({cls_id}): max={cls_scores.max():.4f}  "
              f"mean={cls_scores.mean():.4f}  "
              f"top5={[f'{v:.4f}' for v in top5_vals]}")

    # 高于阈值的检测数
    max_scores = np.max(scores, axis=1)
    above_thresh = np.sum(max_scores >= get_conf())
    print(f"\n置信度 >= {get_conf()} 的 anchor 数: {above_thresh} / {num_anchors}")
    print()

    return output, boxes, scores


def nms(boxes_xyxy, scores, iou_threshold=0.45):
    """
    简单的 NMS (非极大值抑制)
    boxes_xyxy: [N, 4] — x1, y1, x2, y2 (像素坐标)
    scores: [N] — 置信度
    """
    if len(boxes_xyxy) == 0:
        return []

    # 按置信度降序
    order = np.argsort(scores)[::-1]
    keep = []

    while len(order) > 0:
        idx = order[0]
        keep.append(idx)
        if len(order) == 1:
            break

        # 计算 IoU
        xx1 = np.maximum(boxes_xyxy[idx, 0], boxes_xyxy[order[1:], 0])
        yy1 = np.maximum(boxes_xyxy[idx, 1], boxes_xyxy[order[1:], 1])
        xx2 = np.minimum(boxes_xyxy[idx, 2], boxes_xyxy[order[1:], 2])
        yy2 = np.minimum(boxes_xyxy[idx, 3], boxes_xyxy[order[1:], 3])

        inter_w = np.maximum(0, xx2 - xx1)
        inter_h = np.maximum(0, yy2 - yy1)
        inter_area = inter_w * inter_h

        area_i = (boxes_xyxy[idx, 2] - boxes_xyxy[idx, 0]) * (boxes_xyxy[idx, 3] - boxes_xyxy[idx, 1])
        area_j = (boxes_xyxy[order[1:], 2] - boxes_xyxy[order[1:], 0]) * (boxes_xyxy[order[1:], 3] - boxes_xyxy[order[1:], 1])
        union_area = area_i + area_j - inter_area

        iou = inter_area / np.maximum(union_area, 1e-6)
        order = order[1:][iou <= iou_threshold]

    return keep


def decode_detections(output: np.ndarray, frame_w: int, frame_h: int):
    """
    解析模型输出 → 筛选 + NMS → 最终检测框
    返回: [(x1, y1, x2, y2, cls_id, confidence), ...]
    """
    if len(output.shape) == 3:
        output = output[0]
    if output.shape[0] < output.shape[1]:
        output = output.transpose()

    boxes = output[:, :4]       # cx, cy, w, h (归一化)
    scores = output[:, 4:]      # [N, 6]

    max_scores = np.max(scores, axis=1)
    class_ids = np.argmax(scores, axis=1)

    # 置信度筛选
    mask = max_scores >= get_conf()
    if not np.any(mask):
        return []

    boxes_f = boxes[mask]
    scores_f = max_scores[mask]
    class_ids_f = class_ids[mask]

    # cxcywh → xyxy (归一化 → 像素)
    cx, cy, w, h = boxes_f[:, 0], boxes_f[:, 1], boxes_f[:, 2], boxes_f[:, 3]
    x1 = (cx - w / 2) * frame_w / INPUT_SIZE
    y1 = (cy - h / 2) * frame_h / INPUT_SIZE
    x2 = (cx + w / 2) * frame_w / INPUT_SIZE
    y2 = (cy + h / 2) * frame_h / INPUT_SIZE
    boxes_xyxy = np.stack([x1, y1, x2, y2], axis=1)

    # 按类 NMS
    final = []
    for cls_id in np.unique(class_ids_f):
        cls_mask = class_ids_f == cls_id
        cls_boxes = boxes_xyxy[cls_mask]
        cls_scores = scores_f[cls_mask]

        keep_idx = nms(cls_boxes, cls_scores, IOU_THRESHOLD)
        for idx in keep_idx:
            x1, y1, x2, y2 = cls_boxes[idx]
            final.append((int(x1), int(y1), int(x2), int(y2),
                          int(cls_id), float(cls_scores[idx])))

    return final


def draw_detections(frame: np.ndarray, detections: list, show_raw_output: bool = True):
    """在帧上绘制检测框和信息面板"""
    disp = frame.copy()
    h, w = disp.shape[:2]

    # --- 检测框 ---
    for det in detections:
        x1, y1, x2, y2, cls_id, conf = det
        color = CLASS_COLORS.get(cls_id, (255, 255, 255))
        cls_name = CLASS_NAMES.get(cls_id, str(cls_id))

        cv2.rectangle(disp, (x1, y1), (x2, y2), color, 2)
        label = f"{cls_name} {conf:.2f}"
        (tw, th), _ = cv2.getTextSize(label, cv2.FONT_HERSHEY_SIMPLEX, 0.5, 1)
        cv2.rectangle(disp, (x1, y1 - th - 4), (x1 + tw + 2, y1), color, -1)
        cv2.putText(disp, label, (x1 + 1, y1 - 2),
                    cv2.FONT_HERSHEY_SIMPLEX, 0.5, (255, 255, 255), 1)

    # --- 中心十字 ---
    cx, cy = w // 2, h // 2
    cv2.drawMarker(disp, (cx, cy), (0, 0, 255), cv2.MARKER_CROSS, 20, 2)

    # --- 信息面板 ---
    panel_h = 110
    overlay = disp.copy()
    cv2.rectangle(overlay, (0, 0), (w, panel_h), (0, 0, 0), -1)
    cv2.addWeighted(overlay, 0.45, disp, 0.55, 0, disp)

    y = 22
    cv2.putText(disp, f"Model: v8s_320_fp16.onnx  |  Input: {INPUT_SIZE}x{INPUT_SIZE}",
                (10, y), cv2.FONT_HERSHEY_SIMPLEX, 0.45, (200, 200, 200), 1)
    y += 20
    cv2.putText(disp, f"Conf >= {get_conf()}  |  Detections: {len(detections)}",
                (10, y), cv2.FONT_HERSHEY_SIMPLEX, 0.5, (255, 255, 255), 1)
    y += 20

    # 每类计数
    cls_counts = {}
    for det in detections:
        cid = det[4]
        cls_counts[cid] = cls_counts.get(cid, 0) + 1
    count_str = "  ".join(
        f"{CLASS_NAMES.get(k, k)}:{v}"
        for k, v in sorted(cls_counts.items())
    )
    if count_str:
        cv2.putText(disp, count_str, (10, y),
                    cv2.FONT_HERSHEY_SIMPLEX, 0.5, (0, 255, 200), 1)
    y += 22

    cv2.putText(disp, "Q=退出 | S=截图保存 | +/- 调整阈值",
                (10, y), cv2.FONT_HERSHEY_SIMPLEX, 0.4, (160, 160, 160), 1)

    return disp


def run_image(image_path: str, session, input_name, output_names):
    """对单张图片推理并显示"""
    print(f"[图片] {image_path}")
    frame = cv2.imread(image_path)
    if frame is None:
        print(f"无法读取图片: {image_path}")
        return

    run_once(frame, session, input_name, output_names)


def run_once(frame, session, input_name, output_names):
    """单次推理 + 可视化 (自动保存图片)"""
    h, w = frame.shape[:2]
    print(f"原始尺寸: {w}x{h}")

    # 预处理
    tensor = preprocess(frame)
    print(f"输入 tensor: {tensor.shape}  dtype={tensor.dtype}  "
          f"range=[{tensor.min():.3f}, {tensor.max():.3f}]")

    # 推理
    t0 = time.time()
    outputs = session.run(output_names, {input_name: tensor})
    elapsed = (time.time() - t0) * 1000
    print(f"推理耗时: {elapsed:.1f}ms")

    # --- 原始输出分析 ---
    raw_output_stats(outputs[0])

    # --- 解码检测 ---
    detections = decode_detections(outputs[0], w, h)

    print(f"最终检测数 (NMS后): {len(detections)}")
    for det in detections:
        x1, y1, x2, y2, cls_id, conf = det
        bw, bh = x2 - x1, y2 - y1
        print(f"  {CLASS_NAMES.get(cls_id, cls_id):4s}  "
              f"conf={conf:.3f}  "
              f"box=({x1:4d},{y1:4d},{x2:4d},{y2:4d})  "
              f"size=({bw:3d}x{bh:3d})")

    if not detections:
        print("  (无检测 — 可能画面中无目标，或阈值偏高)")

    # --- 可视化 ---
    disp = draw_detections(frame, detections)

    # 自动保存结果图片
    out_path = r"E:\mouse\model_output_visualization.png"
    cv2.imwrite(out_path, disp)
    print(f"\n结果已保存: {out_path}")

    cv2.imshow("YOLOv8s 320x320 fp16 — 模型输出可视化", disp)
    print("按任意键关闭窗口...")
    cv2.waitKey(0)
    cv2.destroyAllWindows()


def run_interactive(session, input_name, output_names):
    """交互式实时推理 (截屏/摄像头)"""
    import mss

    print("=" * 60)
    print("  交互模式 — 实时截屏推理")
    print("  Q=退出 | S=保存截图 | +/-=调整阈值 | 空格=暂停")
    print("=" * 60)

    sct = mss.mss()
    # 屏幕中心 640x640 区域
    monitor = sct.monitors[1]  # 主显示器
    capture_w, capture_h = 640, 640
    mon_left = (monitor["width"] - capture_w) // 2
    mon_top = (monitor["height"] - capture_h) // 2
    region = {
        "left": mon_left,
        "top": mon_top,
        "width": capture_w,
        "height": capture_h,
    }

    paused = False
    fps_history = []

    while True:
        if not paused:
            t0 = time.time()

            # 截屏
            img = np.array(sct.grab(region))[:, :, :3]

            # 推理
            tensor = preprocess(img)
            outputs = session.run(output_names, {input_name: tensor})
            detections = decode_detections(outputs[0], capture_w, capture_h)

            # FPS
            fps = 1.0 / max(time.time() - t0, 0.001)
            fps_history.append(fps)
            if len(fps_history) > 60:
                fps_history.pop(0)
            avg_fps = np.mean(fps_history)

            # 绘制
            disp = draw_detections(img, detections)
            # FPS 覆盖
            cv2.putText(disp, f"FPS: {avg_fps:.0f}",
                        (capture_w - 120, 40),
                        cv2.FONT_HERSHEY_SIMPLEX, 0.6, (0, 255, 0), 2)

            cv2.imshow("YOLOv8s 320x320 fp16 — 实时推理 (截屏中心640x640)", disp)

        key = cv2.waitKey(1) & 0xFF
        if key == ord('q') or key == 27:  # Q / ESC
            break
        elif key == ord('s'):
            ts = time.strftime("%Y%m%d_%H%M%S")
            fname = f"capture_{ts}.png"
            cv2.imwrite(fname, disp)
            print(f"已保存: {fname}")
        elif key == ord('+') or key == ord('='):
            set_conf(get_conf() + 0.05)
            print(f"阈值: {get_conf():.2f}")
        elif key == ord('-') or key == ord('_'):
            set_conf(get_conf() - 0.05)
            print(f"阈值: {get_conf():.2f}")
        elif key == ord(' '):
            paused = not paused
            print(f"{'暂停' if paused else '继续'}")

    cv2.destroyAllWindows()


def main():
    parser = argparse.ArgumentParser(description="YOLO 模型输出可视化")
    parser.add_argument("--image", "-i", type=str, default=None,
                        help="对指定图片推理")
    parser.add_argument("--interactive", "-I", action="store_true",
                        help="交互式实时推理")
    parser.add_argument("--cpu", action="store_true",
                        help="强制使用 CPU")
    parser.add_argument("--conf", type=float, default=0.25,
                        help=f"置信度阈值 (默认: {get_conf()})")
    args = parser.parse_args()

    set_conf(args.conf)

    # 加载模型
    session, input_name, output_names = load_model(MODEL_PATH, use_gpu=not args.cpu)

    if args.image:
        run_image(args.image, session, input_name, output_names)
    elif args.interactive:
        run_interactive(session, input_name, output_names)
    else:
        # 默认：截一帧屏，推理并显示
        print("无参数 → 截取屏幕中心一帧推理")
        print("(可用 --image 指定图片，或用 --interactive 进入实时模式)")
        print()

        import mss
        sct = mss.mss()
        monitor = sct.monitors[1]
        cap_w = min(640, monitor["width"])
        cap_h = min(640, monitor["height"])
        region = {
            "left": (monitor["width"] - cap_w) // 2,
            "top": (monitor["height"] - cap_h) // 2,
            "width": cap_w,
            "height": cap_h,
        }
        img = np.array(sct.grab(region))[:, :, :3]
        run_once(img, session, input_name, output_names)


if __name__ == "__main__":
    main()
