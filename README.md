# AICraft（AI 工具箱）

AICraft 是一款面向 Windows 的 Qt 6 桌面应用，帮助用户解析和下载 AI 模型文件，也可搜索、安装和管理 ComfyUI 自定义节点。

## 功能简介

- **模型解析与浏览：** 支持 Hugging Face、ModelScope（魔塔）和 Civitai 的仓库、模型或文件链接；仓库文件按目录浏览，可搜索、选择并确认下载。
- **下载管理：** 支持并发任务、分块下载、暂停/继续、取消、重试、断点恢复、进度与速度显示，以及文件完整性检查。
- **ComfyUI 插件：** 搜索 GitHub/GitLab 公开仓库，通过 Git 安装、更新或卸载插件；可安装插件 requirements 依赖。
- **设置：** 配置保存位置、站点令牌/API Key、Hugging Face 官方站点或镜像、ComfyUI 路径、Python 环境和 Git 代理。
- **界面：** 提供模型解析、下载任务、ComfyUI 插件和设置页面，并支持浅色/深色主题。

## 使用教程

### 下载模型

1. 打开 **设置**，选择默认保存目录。访问受限内容时，按需填写 Hugging Face Token、ModelScope Token 或 Civitai API Key。
2. 进入 **模型解析**，在平台选择框中选择自动识别或指定 Hugging Face/ModelScope。
3. 粘贴仓库标识、仓库/模型网页地址、单文件页面地址或可识别的直链，然后点击 **解析链接**。
4. 在文件列表中搜索并浏览目录。点击文件行选择或取消选择，也可使用全选/清除选择。
5. 点击 **下载所选文件**。任务会出现在 **下载任务** 页面。
6. 在任务页面查看进度、速度和状态。可通过选择任务或右键菜单暂停、继续、重试、删除任务，并按需打开本地文件位置。

提示：仓库或服务未提供文件大小时会显示未知；部分仓库清单需要时间加载。下载失败时先检查网络、访问权限、令牌和剩余磁盘空间，再重试。

### 安装 ComfyUI 插件

1. 进入 **设置**，设置 ComfyUI 根目录。使用依赖安装时，还需设置 ComfyUI 环境对应的 `python.exe`。
2. 可选：开启 **安装插件后自动安装 requirements.txt 依赖**。
3. 可选：开启 **Git 操作使用代理**，并填写代理地址，例如 `http://127.0.0.1:7897`。
4. 进入 **ComfyUI 插件**，在搜索框输入关键词，或粘贴 GitHub/GitLab 仓库地址（也支持 `git clone <地址>`），再点击 **搜索 / 安装**。
5. 查看页面顶部安装进度。插件安装后可在 **已安装插件** 标签页打开目录、更新、安装依赖或卸载。

如果启用了自动依赖安装但 Python 路径无效，程序会在克隆插件前提示并转到设置。没有 `requirements.txt` 或 `requirements*.txt` 的插件不能通过依赖按钮安装依赖。Git 代理仅用于 AICraft 发起的插件 Git 操作，不修改全局 Git 配置。

## 下载与运行

已发布的安装包可直接运行并按向导安装。若从源码构建，项目需要 Windows x64、CMake、Ninja、Visual Studio C++ 工具链及 Qt 6.11.1 MSVC 2022 x64。

安装 Qt 6.11.1 MSVC 2022 x64、CMake、Ninja 和 Visual Studio C++ 工具链后，在 Visual Studio x64 开发者终端设置 Qt 安装目录并构建：

```powershell
$env:QTDIR = "C:\Qt\6.11.1\msvc2022_64"
cmake --preset AICraft-Release
cmake --build --preset AICraft-Release --target AICraft
```

可将示例路径替换为本机 Qt 安装路径。可执行文件位于 `out/build/release/AICraft.exe`。项目的 Windows Release 构建会在构建后部署匹配的 Qt 运行库；分发时应将输出目录中的程序和依赖文件一起打包，不能只复制 EXE。

## 运行测试

配置好 Qt 环境并完成上面的 CMake 配置后运行：

```powershell
ctest --preset AICraft-Release
```

## 许可与第三方服务

本项目会访问 Hugging Face、ModelScope、Civitai、GitHub 和 GitLab 等服务。用户需遵守相应平台的条款、访问权限和模型许可。仓库未声明的开源许可不应视为已授予。
