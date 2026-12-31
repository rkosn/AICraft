# AICraft 界面模拟（HTML / CSS / JS）

用于评估 AICraft 桌面端界面方向的高保真原型，视觉基准来自 Stitch 生成稿（`.stitch/designs/aicraft-model-parser.png` / `.html`）。

## 打开方式

直接用浏览器打开 `index.html` 即可，无需构建或本地服务器。

## 说明

- 所有数据（模型仓库、下载进度、插件安装日志、凭据校验）均为本地模拟，不会发起真实网络请求。
- 四个页面：模型解析（链接解析 / 关键词搜索 / 仓库浏览）、下载任务（表格 / 卡片、筛选排序、批量操作）、ComfyUI 插件（搜索、安装、更新、依赖、卸载、任务日志）、设置（保存目录、搜索平台、ComfyUI 环境、并发、DPAPI 凭据、亮/暗主题、日志）。
- 右下角“设置 → 重置演示数据”可随时恢复初始状态。
- 文件结构：`index.html`、`styles.css`、`js/data.js`（共享状态与工具）、`js/models.js`、`js/downloads.js`、`js/plugins.js`、`js/settings.js`、`js/main.js`。