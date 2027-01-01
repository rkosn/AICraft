# AICraft

面向本地 AI 工作流用户的 Windows 桌面工具箱，使用 Rust 与 egui/eframe 构建。

## 功能

- **模型解析与搜索**：支持 Hugging Face、魔塔（ModelScope）、Civitai 链接解析与关键词搜索，也支持 `owner/repo` 仓库浏览和整仓库勾选下载；按模型文件名搜索时会自动用去掉扩展名的仓库名检索，并通过必应索引发现包含该文件的 Hugging Face 仓库。
- **工作流依赖解析**：拖入或粘贴 ComfyUI 工作流 JSON，自动识别模型、VAE、LoRA、CLIP、UNET、ControlNet、放大模型与自定义节点（识别 `cnr_id` 为 `comfy-core` 的核心节点，第三方前端 JS 节点如“孤海注释”会作为插件依赖提示安装）；配置 ComfyUI 目录后可检查本地缺失（后台扫描不阻塞界面，支持匹配 Python 与 JS 节点注册名），支持 `extra_model_paths.yaml` 与设置中的共享模型目录（可点“选择目录…”）以识别共享模型，并一键跳转搜索模型或插件补齐；工作流节点标注了下载链接的缺失模型可“直接下载”。
- **下载管理**：队列并发、断点续传、分块并行、暂停/继续/取消、自动重试、SHA-256 校验、冲突处理与任务历史恢复；支持单任务限速、启动自动恢复未完成任务、Hugging Face 镜像失败自动回退、失败原因分类、重复来源检测与队列 JSON 导入导出。
- **ComfyUI 插件管理**：搜索、安装、更新、卸载自定义节点，并按需安装 `requirements.txt` 依赖；关键词无结果时自动通过 GitHub README 全文检索、中文前缀与必应 RSS 兜底，便于搜索中文节点名及仅存在于 `.pyd` 文件名的节点（如 `TE_text_display` → `tl2012tl/TE_MAN`）。
- **设置与凭据**：保存目录、搜索平台、并发数、限速、自动恢复、镜像回退、更新检查、代理与访问凭据；凭据通过 Windows DPAPI 加密保存在本机。
- **更新检查**：启动时检查 GitHub Releases 新版本并在侧栏提示，可点击打开发布页。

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
.\scripts\package-windows.ps1 -Version 0.2.0
```

产物输出到 `target\packages\Aicraft-<版本>-windows-x64.zip`。

## 发布自动化

- `.github/workflows/ci.yml`：推送到 `main` 与合并请求时在 `windows-latest` 上运行 `cargo fmt -- --check`、`cargo clippy --all-targets -- -D warnings`、`cargo test --locked`。
- `.github/workflows/release.yml`：推送与 `Cargo.toml` 版本一致的 `v*` 标签时校验版本、运行检查与测试、调用打包脚本，并通过 `softprops/action-gh-release@v2` 创建 GitHub Release，上传 `Aicraft-<版本>-windows-x64.zip` 并自动生成 Release Notes。
- 发布步骤：提交并推送 `main`，然后推送版本标签：

```powershell
git tag v0.2.0
git push origin v0.2.0
```

## 本地数据

设置、下载历史、日志与加密凭据保存在 `%LOCALAPPDATA%\AICraft`；下载临时分段文件保存在目标文件旁的 `.aicraft` 目录。

## 文档

- [需求文档](AICraft-重写需求文档.md)

## 目录结构

- `src/`：应用源码
- `tests/`：发布命名与工作流配置等集成测试
- `scripts/`：Windows 打包脚本与使用说明
- `.github/workflows/`：GitHub Actions CI 与 Release 工作流
- `build.rs`、`aiji.png`：Windows 图标与应用图标
