# AICraft

面向本地 AI 工作流用户的 Windows 桌面工具箱，使用 Rust 与 egui/eframe 构建。

## 功能

- **模型解析与搜索**：支持 Hugging Face、魔塔（ModelScope）、Civitai 链接解析与关键词搜索，也支持 `owner/repo` 仓库浏览和整仓库勾选下载。
- **下载管理**：队列并发、断点续传、分块并行、暂停/继续/取消、自动重试、SHA-256 校验、冲突处理与任务历史恢复。
- **ComfyUI 插件管理**：搜索、安装、更新、卸载自定义节点，并按需安装 `requirements.txt` 依赖。
- **设置与凭据**：保存目录、搜索平台、并发数、代理与访问凭据；凭据通过 Windows DPAPI 加密保存在本机。

## 运行

发布包面向 Windows 10/11 x64。解压 `Aicraft-<版本>-windows-x64.zip` 后运行 `Aicraft.exe`，无需额外运行时。

## 构建与测试

需要 Rust 工具链与 Windows MSVC 构建环境：

```powershell
cargo test
cargo clippy --all-targets
cargo build --release
```

生成 Windows 发布包：

```powershell
.\scripts\package-windows.ps1 -Version 0.1.1
```

产物输出到 `target\packages\Aicraft-<版本>-windows-x64.zip`。

## 本地数据

设置、下载历史、日志与加密凭据保存在 `%LOCALAPPDATA%\AICraft`；下载临时分段文件保存在目标文件旁的 `.aicraft` 目录。

## 文档

- [需求文档](AICraft-重写需求文档.md)
- [Windows 验收记录](Windows验收记录.md)

## 目录结构

- `src/`：应用源码
- `tests/`：发布命名等集成测试
- `scripts/`：Windows 打包脚本与使用说明
- `build.rs`、`aiji.png`：Windows 图标与应用图标
