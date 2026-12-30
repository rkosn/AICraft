# Windows x64 验收记录

## 已验证（2026-12-31，v0.1.0 发布包）

- Windows x64 MSVC 发布构建成功：`cargo build --release --locked --target x86_64-pc-windows-msvc`。
- 打包脚本 `scripts/package-windows.ps1 -Version 0.1.0` 生成 `target\packages\AICraft-0.1.0-windows-x64.zip`（4,906,528 字节）。
- 压缩包内容检查：`aicraft.exe`（10,319,360 字节）与 `使用说明.txt`（369 字节），无多余文件。
- 解压到独立临时目录并启动 `aicraft.exe`：运行 5 秒后进程仍在运行（PID 9812），系统报告进程响应正常，主窗口标题为 `AICraft · AI 工具箱`。
- 测试结束后关闭本次启动的进程（确认已退出）。
- 自动化检查：`cargo test` 128 项通过、0 失败、2 项联网测试跳过（含“下载并发”下拉框与输入交互测试）；`cargo clippy --all-targets` 与 `cargo fmt -- --check` 通过。
- 本发布包包含“同时下载文件数 / 单文件分块线程数”下拉框改动。

## 已解决的历史待办

- 魔塔公开模型文件下载：改用官方 SDK 接口地址并统一浏览器 User-Agent，已通过 curl 验证返回 HTTP 200，并有对应的 URL 改写单元测试。
- CivitAI 部分下载 HTTP 401：已支持 Civitai API Key 保存（DPAPI 加密）、`/api/v1/me` 校验与下载 `token` 参数，失败时提示到设置页填写令牌。

## 待人工验收

- 在未安装开发工具的 Windows 10/11 x64 机器上独立运行发布包。
- 人工检查窗口、中文字体、图标、亮/暗主题和路径选择。
- 人工检查设置页“下载并发”两个下拉框的显示与交互。
- 使用真实模型验证下载、暂停、退出重启和续传，以及魔塔/Civitai 受限资源。
- 使用独立 ComfyUI 环境验证插件安装、依赖安装与取消。

当前开发机的启动结果不能替代干净系统和界面验收。
