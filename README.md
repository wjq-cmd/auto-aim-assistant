# 🎯 AI-Powered Auto Aim Assistant

<div align="center">

![Python](https://img.shields.io/badge/Python-3.8+-blue.svg)
![ONNX](https://img.shields.io/badge/ONNX-Runtime-green.svg)
![YOLOv8](https://img.shields.io/badge/YOLOv8-Object%20Detection-orange.svg)
![License](https://img.shields.io/badge/License-MIT-yellow.svg)

**基于深度学习的实时目标检测与自动瞄准系统**

[English](README_EN.md) | 简体中文

</div>

---

## ⚠️ 重要声明 | DISCLAIMER

```
本项目仅供学习和研究目的使用。
严禁将本项目用于任何商业用途或在线游戏中。
使用本项目可能违反游戏服务条款，导致账号被封禁。
开发者不对任何滥用行为或由此产生的后果承担责任。

THIS PROJECT IS FOR EDUCATIONAL AND RESEARCH PURPOSES ONLY.
DO NOT USE THIS PROJECT IN ONLINE GAMES OR FOR COMMERCIAL PURPOSES.
USING THIS PROJECT MAY VIOLATE GAME TERMS OF SERVICE AND RESULT IN ACCOUNT BANS.
THE DEVELOPER IS NOT RESPONSIBLE FOR ANY MISUSE OR CONSEQUENCES.
```

---

## 📋 目录

- [项目简介](#项目简介)
- [核心特性](#核心特性)
- [技术架构](#技术架构)
- [环境要求](#环境要求)
- [安装步骤](#安装步骤)
- [使用方法](#使用方法)
- [配置说明](#配置说明)
- [项目结构](#项目结构)
- [工作原理](#工作原理)
- [性能优化](#性能优化)
- [常见问题](#常见问题)
- [开发计划](#开发计划)
- [贡献指南](#贡献指南)
- [开源协议](#开源协议)

---

## 🎮 项目简介

这是一个基于 **YOLOv8** 深度学习模型的实时目标检测与自动瞄准系统。通过计算机视觉技术识别屏幕中的目标（敌人身体和头部），并通过驱动级鼠标控制实现精确的自动瞄准。

### 应用场景

- 🔬 **深度学习研究**：研究实时目标检测在动态场景中的应用
- 🎓 **计算机视觉学习**：学习图像处理、目标检测和追踪算法
- 🛠️ **游戏 AI 开发**：探索游戏 AI 辅助系统的实现原理
- 📊 **性能优化研究**：研究 ONNX Runtime、TensorRT 等推理加速技术

---

## ✨ 核心特性

### 🤖 智能检测
- ✅ **YOLOv8 目标检测**：高精度识别敌人身体和头部
- ✅ **几何头部计算**：当无法直接检测头部时，基于身体位置几何推算
- ✅ **置信度过滤**：可配置的置信度阈值，减少误检
- ✅ **优先级排序**：智能选择最优目标（从左到右排序）

### ⚡ 高性能
- ✅ **GPU 加速**：支持 CUDA 和 TensorRT 加速推理
- ✅ **向量化计算**：NumPy 向量化操作，提升后处理速度
- ✅ **帧率限制**：可配置 FPS 限制，平衡性能和资源占用
- ✅ **内存优化**：高效的内存管理，支持长时间运行

### 🎯 精确控制
- ✅ **驱动级鼠标控制**：使用 IbInputSimulator.dll 实现底层鼠标模拟
- ✅ **响应范围限制**：可配置的瞄准响应区域
- ✅ **对齐检测**：精确的准星对齐判断
- ✅ **智能点击**：防止与手动操作冲突

### 🔧 灵活配置
- ✅ **热键控制**：F5 开关，0 退出
- ✅ **参数可调**：所有关键参数均可通过配置类修改
- ✅ **多模式支持**：支持仅追踪、追踪+自动射击等多种模式

---

## 🏗️ 技术架构

```
┌─────────────────────────────────────────────────────────────┐
│                     AI Auto Aim System                      │
└─────────────────────────────────────────────────────────────┘
                              │
        ┌─────────────────────┼─────────────────────┐
        │                     │                     │
        ▼                     ▼                     ▼
┌──────────────┐    ┌──────────────┐    ┌──────────────┐
│Screen Capture│    │ YOLO Detect  │    │Mouse Control │
│    (MSS)     │───▶│(ONNX Runtime)│───▶│   (DLL)      │
└──────────────┘    └──────────────┘    └──────────────┘
                            │
                            ▼
                   ┌──────────────┐
                   │ Post Process │
                   │  (Vectorize) │
                   └──────────────┘
                            │
                            ▼
                   ┌──────────────┐
                   │  Geometric   │
                   │Head Calculate│
                   └──────────────┘
```

### 核心技术栈

| 技术 | 用途 | 说明 |
|------|------|------|
| **YOLOv8** | 目标检测 | 业界领先的实时目标检测模型 |
| **ONNX Runtime** | 模型推理 | 跨平台高性能推理引擎 |
| **TensorRT** | GPU 加速 | NVIDIA 深度学习推理加速器 |
| **NumPy** | 数值计算 | 高效的多维数组计算 |
| **OpenCV** | 图像处理 | 图像预处理和坐标转换 |
| **MSS** | 屏幕捕获 | 跨平台快速屏幕截图 |
| **IbInputSimulator** | 输入模拟 | 驱动级鼠标控制 |

---

## 💻 环境要求

### 硬件要求
- **CPU**: Intel i5 或更高（推荐 i7/Ryzen 5 以上）
- **内存**: 8GB RAM 以上（推荐 16GB）
- **GPU**: NVIDIA GTX 1060 或更高（支持 CUDA）
- **显示器**: 1080p 或更高分辨率

### 软件要求
- **操作系统**: Windows 10/11 (64-bit)
- **Python**: 3.8 或更高版本
- **CUDA**: 11.x 或更高（GPU 加速必需）
- **cuDNN**: 对应 CUDA 版本

---

## 📦 安装步骤

### 1. 克隆仓库

```bash
git clone https://github.com/yourusername/auto-aim-assistant.git
cd auto-aim-assistant
```

### 2. 创建虚拟环境

```bash
python -m venv venv #推荐conda
venv\Scripts\activate  # Windows
```

### 3. 安装依赖

```bash
pip install -r requirements.txt
```

### 4. 下载模型文件

将训练好的 YOLOv8 模型放置到项目根目录：

```
auto-aim-assistant/
├── yolov8s.onnx          # YOLOv8 ONNX 模型文件
├── auto-aim-assistant.py                  # 主程序
└── ...
```

### 5. 编译鼠标驱动

如果需要重新编译 `IbInputSimulator.dll`：

```bash
cd IbInputSimulator
# 使用 Visual Studio 编译项目
```

---

## 🚀 使用方法

### 基础使用

```bash
python auto-aim-assistant.py
```

### 热键控制

| 热键 | 功能 |
|------|------|
| **F5** | 开启/关闭自动瞄准 |
| **0** | 退出程序 |

### 使用流程

1. **启动程序**：运行 `python auto-aim-assistant.py`
2. **进入游戏**：切换到目标应用窗口
3. **开启功能**：按下 `F5` 开启自动瞄准
4. **开始使用**：准星对准目标区域，系统自动追踪并射击
5. **关闭功能**：再次按下 `F5` 关闭，或按 `0` 退出程序

### 运行日志示例

```
==================================================
  触发机器人 - Trigger Bot
==================================================
模型: yolov8s.onnx
加速: TensorrtExecutionProvider
屏幕: 1920x1080
捕获: 256x256
热键: F5=开关 | 0=退出
==================================================
运行中... 按F5开关，按0退出

触发器: ON
FPS: 120
```

---

## ⚙️ 配置说明

所有配置参数都在 `TriggerConfig` 类中，可根据需求调整：

### 核心配置

```python
class TriggerConfig:
    # 模型配置
    MODEL_PATH = "yolov8s.onnx"              # 模型文件路径
    CONFIDENCE_THRESHOLD = 0.4                # 置信度阈值 (0.0-1.0)
    
    # 屏幕捕获
    CAPTURE_WIDTH = 256                       # 捕获区域宽度（像素）
    CAPTURE_HEIGHT = 256                      # 捕获区域高度（像素）
    
    # 鼠标响应范围
    MOUSE_RESPONSE_WIDTH = 256                # 鼠标响应宽度（像素）
    MOUSE_RESPONSE_HEIGHT = 256               # 鼠标响应高度（像素）
    
    # 性能配置
    FPS_LIMIT = 15                            # 帧率限制
    USE_GPU = True                            # 启用 GPU 加速
    USE_TENSORRT = True                       # 启用 TensorRT 加速
    
    # 几何头部计算
    USE_GEOMETRIC_HEAD = True                 # 启用几何头部计算
    GEOMETRIC_HEAD_CONFIDENCE_THRESHOLD = 0.5 # 几何计算置信度阈值
    HEAD_WIDTH_RATIO = 0.6                    # 头部宽度比例
    HEAD_HEIGHT_RATIO = 0.6                   # 头部高度比例
    HEAD_OFFSET_Y = -0.4                      # 头部 Y 轴偏移
```

### 性能调优建议

| 参数 | 低配置 | 中配置 | 高配置 |
|------|--------|--------|--------|
| `CAPTURE_WIDTH/HEIGHT` | 128x128 | 256x256 | 512x512 |
| `FPS_LIMIT` | 30 | 60 | 120 |
| `CONFIDENCE_THRESHOLD` | 0.5 | 0.4 | 0.3 |
| `USE_TENSORRT` | False | True | True |

---

## 📁 项目结构

```
auto-aim-assistant/
│
├── auto-aim-assistant.py                          # 主程序（完整版）
│
├── mouse_controller.py           # 鼠标控制器封装
├── IbInputSimulator.dll          # 鼠标驱动 DLL
│
├── yolov8s.onnx                  # YOLOv8 ONNX 模型（需自行训练）
│
├── IbInputSimulator/             # 鼠标驱动源码（C++）
│   ├── InputSimulator.hpp        # 头文件
│   ├── main.cpp                  # 主文件
│   └── ...
│
├── requirements.txt              # Python 依赖
├── README.md                     # 项目说明（中文）
└── LICENSE                       # 开源协议
```

---

## 🔍 工作原理

### 1. 屏幕捕获

使用 **MSS** 库捕获屏幕中心区域（默认 256x256 像素）：

```python
screenshot = self.sct.grab(self.monitor)
img_array = np.array(screenshot)[:, :, :3]
```

### 2. 目标检测

将截图输入 **YOLOv8 ONNX 模型**进行推理：

```python
# 图像预处理
img_array = cv2.resize(frame, (input_width, input_height))
img_array = img_array.astype(np.float32) * (1.0 / 255.0)
img_array = np.transpose(img_array, (2, 0, 1))

# ONNX 推理
outputs = self.ort_session.run(self.output_names, {self.input_name: img_array})
```

### 3. 结果后处理

向量化处理检测结果，过滤低置信度目标：

```python
# 置信度过滤
max_scores = np.max(scores, axis=1)
valid_mask = max_scores >= CONFIDENCE_THRESHOLD

# 坐标缩放
scale_x = original_width / input_width
scale_y = original_height / input_height
```

### 4. 几何头部计算

当无法直接检测到头部时，基于身体位置几何推算：

```python
head_center_y = body_center_y + (body_height * HEAD_OFFSET_Y)
head_width = body_width * HEAD_WIDTH_RATIO
head_height = head_width * HEAD_HEIGHT_RATIO
```

### 5. 目标选择

从检测结果中选择最优目标（响应范围内，从左到右排序）：

```python
# 过滤响应范围内的目标
if response_x1 <= cx <= response_x2 and response_y1 <= cy <= response_y2:
    heads_in_range.append(head)

# 从左到右排序
heads_in_range.sort(key=lambda det: det['center'][0])
```

### 6. 鼠标控制

计算偏移量，通过驱动级 DLL 移动鼠标：

```python
dx = target_x - crosshair_x
dy = target_y - crosshair_y

self._mouse_driver.move_relative(move_x, move_y)
```

### 7. 自动射击

当准星对齐目标时，自动触发点击：

```python
if abs(dx) <= alignment_tolerance and abs(dy) <= alignment_tolerance:
    self.mouse.trigger_post_message_click()
```

---

## 🚀 性能优化

### 已实现的优化

1. **TensorRT 加速**：使用 NVIDIA TensorRT 优化推理速度
2. **向量化计算**：NumPy 向量化操作替代 Python 循环
3. **FP16 推理**：启用半精度浮点运算，提升 GPU 性能
4. **图优化**：ONNX Runtime 图级别优化
5. **内存复用**：减少不必要的内存分配

### 性能基准测试

| 配置 | GPU | FPS | 延迟 |
|------|-----|-----|------|
| GTX 1060 6GB | CUDA | 60-80 | ~15ms |
| RTX 2060 6GB | TensorRT | 100-120 | ~10ms |
| RTX 3070 8GB | TensorRT | 150-180 | ~6ms |
| RTX 4090 24GB | TensorRT | 200+ | ~4ms |

---

## ❓ 常见问题

### Q1: 使用会不会导致账号封禁？
- 此外挂已进入ACE特征库，用多了必封，仅供交流学习使用

### Q2: 为什么 FPS 很低？

- 电脑性能较差

### Q3: 鼠标移动不生效？

- 需要安装razar鼠标驱动

### Q4: 如何训练自己的模型？

1. 收集游戏截图数据集
2. 使用 LabelImg 等工具标注目标（body 和 head）
3. 使用 Ultralytics YOLOv8 训练模型
4. 导出为 ONNX 格式
5. 替换项目中的 `yolov8s.onnx`

参考：[YOLOv8 官方文档](https://docs.ultralytics.com/)

### Q5: 为什么会被反作弊检测？

- ACE牛逼

**注意**：
- ⚠️ 本项目仅供学习研究，请勿在在线游戏中使用
- 使用辅助工具可能导致账号被永久封禁
---

## 🤝 贡献指南

欢迎所有形式的贡献！

## 📜 开源协议

本项目采用 [MIT License](LICENSE) 开源协议。

```
MIT License

Copyright (c) 2026 Auto Aim Assistant

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
```

---

## 📞 联系方式
QQ:2198443680

---

## 🙏 致谢

- https://github.com/Fragmentaim/Auto_aim -C++版本
- https://github.com/Chaoses-Ib/IbInputSimulator - 实现驱动级的鼠标输入模拟

---

## ⚖️ 法律声明

**本项目仅用于技术研究和学习交流。**

使用本项目即表示您同意：
1. 仅将本项目用于个人学习和研究目的
2. 不在任何在线游戏中使用本项目
3. 不用于任何商业用途
4. 自行承担使用本项目的所有风险
5. 开发者不对任何直接或间接损失负责

**请遵守相关法律法规和游戏服务条款。**

---

<div align="center">

**如果这个项目对你有帮助，请给一个 ⭐️ Star！**

Made with ❤️ by Auto Aim Assistant Team

</div>
