# 📤 GitHub 仓库创建与代码上传指南

## 📋 前置准备

### 1. 注册 GitHub 账号
- 访问 [GitHub.com](https://github.com/)
- 点击 **Sign up** 注册账号
- 验证邮箱并完成注册

### 2. 安装 Git
- **Windows**: 下载 [Git for Windows](https://git-scm.com/download/win)
- **Mac**: `brew install git`
- **Linux**: `sudo apt-get install git`

验证安装：
```bash
git --version
```

### 3. 配置 Git 用户信息
```bash
git config --global user.name "你的GitHub用户名"
git config --global user.email "你的GitHub邮箱"
```

---

## 🚀 方法一：通过 GitHub 网站创建仓库（推荐新手）

### 步骤 1：在 GitHub 创建新仓库

1. 登录 GitHub
2. 点击右上角 **+** 号，选择 **New repository**
3. 填写仓库信息：
   - **Repository name**: `auto-aim-assistant` （仓库名称）
   - **Description**: `基于 YOLOv8 的实时目标检测与自动瞄准系统`
   - **Public/Private**: 选择 **Public** 公开仓库
   - **不要勾选** "Initialize this repository with a README"（因为我们本地已有文件）
4. 点击 **Create repository**

### 步骤 2：在本地初始化 Git 并上传

打开终端/命令提示符，进入你的项目目录：

```bash
cd E:\work
```

执行以下命令：

```bash
# 初始化 Git 仓库
git init

# 添加远程仓库（替换成你的 GitHub 用户名）
git remote add origin https://github.com/你的用户名/auto-aim-assistant.git

# 添加所有文件到暂存区
git add .

# 提交代码
git commit -m "Initial commit: Auto Aim Assistant"

# 推送到 GitHub（首次推送）
git branch -M main
git push -u origin main
```

---

## 🔄 方法二：使用 Git 命令行（推荐熟练者）

### 完整流程

```bash
# 1. 进入项目目录
cd E:\work

# 2. 初始化 Git
git init

# 3. 创建 .gitignore 文件（排除不需要上传的文件）
# （见下文）

# 4. 添加所有文件
git add .

# 5. 首次提交
git commit -m "Initial commit: Auto Aim Assistant"

# 6. 在 GitHub 创建仓库后，添加远程地址
git remote add origin https://github.com/你的用户名/auto-aim-assistant.git

# 7. 推送到 GitHub
git branch -M main
git push -u origin main
```

---

## 📝 创建 .gitignore 文件

在上传前，建议创建 `.gitignore` 文件，排除不需要上传的文件：

```gitignore
# Python
__pycache__/
*.py[cod]
*$py.class
*.so
.Python
venv/
env/
ENV/
*.egg-info/
dist/
build/

# Jupyter Notebook
.ipynb_checkpoints

# PyCharm
.idea/

# VS Code
.vscode/

# 模型文件（太大，建议单独提供下载链接）
*.onnx
*.pt
*.pth
*.weights
*.h5

# 数据集
dataset/
data/
*.jpg
*.png
*.jpeg
*.mp4
*.avi

# 系统文件
.DS_Store
Thumbs.db
*.log

# 编译文件
*.exe
*.dll
*.obj
*.pdb
*.idb

# 临时文件
*.tmp
*.bak
*.swp
*~
```

创建方法：
```bash
# Windows
echo. > .gitignore
# 然后用记事本编辑，粘贴上面的内容

# Linux/Mac
touch .gitignore
# 然后用文本编辑器编辑
```

---

## 🔐 认证方式

GitHub 已不再支持密码认证，需要使用以下方式之一：

### 方式一：Personal Access Token（推荐）

1. 登录 GitHub，点击右上角头像
2. **Settings** → **Developer settings** → **Personal access tokens** → **Tokens (classic)**
3. 点击 **Generate new token (classic)**
4. 设置：
   - **Note**: `Auto Aim Project`
   - **Expiration**: 选择过期时间（建议 90 天）
   - **Select scopes**: 勾选 `repo` 完整权限
5. 点击 **Generate token**
6. **复制生成的 token**（只显示一次！）

使用 token 推送：
```bash
git push -u origin main
# 用户名：你的GitHub用户名
# 密码：粘贴刚才复制的 token
```

保存凭据（避免每次输入）：
```bash
git config --global credential.helper store
```

### 方式二：SSH Key（推荐长期使用）

1. 生成 SSH 密钥：
```bash
ssh-keygen -t ed25519 -C "你的GitHub邮箱"
# 一路回车，使用默认设置
```

2. 复制公钥：
```bash
# Windows
type %USERPROFILE%\.ssh\id_ed25519.pub

# Linux/Mac
cat ~/.ssh/id_ed25519.pub
```

3. 添加到 GitHub：
   - GitHub → **Settings** → **SSH and GPG keys** → **New SSH key**
   - 粘贴公钥内容
   - 点击 **Add SSH key**

4. 修改远程地址为 SSH：
```bash
git remote set-url origin git@github.com:你的用户名/auto-aim-assistant.git
```

5. 测试连接：
```bash
ssh -T git@github.com
```

---

## 📦 完整上传流程示例

```bash
# ========== 第一步：准备项目文件 ==========
cd E:\work

# 确保项目结构正确
# auto-aim-assistant/
# ├── auto-aim-assistant.py
# ├── mouse_controller.py
# ├── README.md
# ├── requirements.txt
# └── ...

# ========== 第二步：创建 .gitignore ==========
# （创建并编辑 .gitignore 文件，内容见上文）

# ========== 第三步：初始化 Git ==========
git init

# ========== 第四步：添加文件 ==========
git add .

# 查看状态
git status

# ========== 第五步：提交 ==========
git commit -m "Initial commit: Auto Aim Assistant - YOLOv8 目标检测与自动瞄准系统"

# ========== 第六步：在 GitHub 创建仓库 ==========
# 在浏览器中操作，创建名为 auto-aim-assistant 的仓库

# ========== 第七步：关联远程仓库 ==========
git remote add origin https://github.com/你的用户名/auto-aim-assistant.git

# ========== 第八步：推送代码 ==========
git branch -M main
git push -u origin main
```

---

## 🎯 推送成功后的操作

### 1. 完善仓库信息

在 GitHub 仓库页面：
- 点击 **About** 旁边的齿轮图标
- 添加：
  - **Description**: `基于 YOLOv8 的实时目标检测与自动瞄准系统`
  - **Website**: 你的个人网站（可选）
  - **Topics**: `yolov8`, `computer-vision`, `object-detection`, `auto-aim`, `onnx`, `deep-learning`, `python`

### 2. 添加 License

```bash
# 在项目根目录创建 LICENSE 文件
# 内容见 README.md 中的 MIT License
```

然后提交：
```bash
git add LICENSE
git commit -m "Add MIT License"
git push
```

### 3. 添加 Release（发布版本）

1. 在仓库页面点击 **Releases** → **Create a new release**
2. 填写：
   - **Tag version**: `v1.0.0`
   - **Release title**: `v1.0.0 - Initial Release`
   - **Description**: 描述功能特性
3. 点击 **Publish release**

### 4. 分享项目

获取项目链接：
```
https://github.com/你的用户名/auto-aim-assistant
```

---

## 🔄 后续更新代码

当你修改了代码，想要更新到 GitHub：

```bash
# 1. 查看修改的文件
git status

# 2. 添加修改的文件
git add .

# 3. 提交修改
git commit -m "修改描述，例如：优化鼠标移动速度"

# 4. 推送到 GitHub
git push
```

### 常用 Git 命令

```bash
# 查看状态
git status

# 查看提交历史
git log

# 查看远程仓库
git remote -v

# 拉取最新代码
git pull

# 创建新分支
git checkout -b 分支名

# 切换分支
git checkout 分支名

# 合并分支
git merge 分支名

# 撤销修改（未提交）
git checkout -- 文件名

# 撤销上次提交（保留修改）
git reset --soft HEAD^
```

---

## ⚠️ 常见问题

### Q1: 推送时提示 "Permission denied"

**原因**：认证失败

**解决**：
- 使用 Personal Access Token 替代密码
- 或配置 SSH Key（见上文）

### Q2: 推送时提示 "remote: Repository not found"

**原因**：远程仓库地址错误或不存在

**解决**：
```bash
# 检查远程地址
git remote -v

# 修改远程地址
git remote set-url origin https://github.com/正确的用户名/仓库名.git
```

### Q3: 文件太大无法推送

**原因**：单个文件超过 100MB 限制

**解决**：
- 将大文件（如模型文件）添加到 `.gitignore`
- 使用 Git LFS 管理大文件：
```bash
# 安装 Git LFS
git lfs install

# 追踪大文件
git lfs track "*.onnx"
git add .gitattributes
git commit -m "Add Git LFS tracking"
```

### Q4: 推送时提示 "Updates were rejected"

**原因**：本地代码落后于远程仓库

**解决**：
```bash
# 先拉取远程代码
git pull origin main

# 解决冲突（如果有）
# 然后再推送
git push origin main
```

### Q5: 中文文件名显示乱码

**解决**：
```bash
git config --global core.quotepath false
```

---

## 📚 推荐资源

- [Git 官方文档](https://git-scm.com/doc)
- [GitHub 官方指南](https://docs.github.com/cn)
- [Git 简明指南](https://rogerdudler.github.io/git-guide/index.zh.html)
- [廖雪峰 Git 教程](https://www.liaoxuefeng.com/wiki/896043488029600)

---

## 🎉 上传成功！

恭喜！你的代码已经成功上传到 GitHub！

现在你可以：
- ✅ 在任何地方访问你的代码
- ✅ 与他人分享你的项目
- ✅ 接收其他开发者的贡献
- ✅ 追踪代码版本历史
- ✅ 展示你的技术实力

**项目地址示例**：
```
https://github.com/你的用户名/auto-aim-assistant
```

记得在 README.md 中替换所有的 `yourusername` 为你的实际 GitHub 用户名！

---

<div align="center">

**祝你的开源项目获得更多 ⭐️ Star！**

Made with ❤️ for Open Source

</div>

