# AICraft 需求文档

| 项目 | 内容 |
| --- | --- |
| 文档用途 | 描述 AICraft 当前已实现的功能行为，作为维护、测试与验收依据 |
| 功能基线 | AICraft v0.2.0（Windows x64） |
| 技术栈 | Rust 2021、eframe/egui 0.31（glow）、Tokio、reqwest（rustls） |
| 目标平台 | Windows 10/11 x64，中文界面 |
| 文档状态 | v2.3 定稿（与当前代码实现一致，2027-01-01） |

---

## 1. 产品定位与范围

### 1.1 产品目标

AICraft 是面向本地 AI 工作流用户的 Windows 桌面工具箱，核心解决四件事：

1. **模型获取**：从 Hugging Face、魔塔（ModelScope）、Civitai 或通用直链解析模型仓库/文件，浏览并下载模型文件。
2. **模型发现**：按关键词同时搜索多个平台的模型仓库，自动定位仓库中最匹配的权重文件。
3. **ComfyUI 扩展管理**：搜索、安装、更新、卸载 ComfyUI 自定义节点，并按需安装其 Python 依赖。
4. **工作流依赖补齐**：解析 ComfyUI 工作流 JSON，找出缺失的模型、VAE、LoRA 与自定义节点，并跳转搜索/下载补齐。

### 1.2 核心能力

- 五页面桌面应用：**模型解析、工作流依赖、下载任务、ComfyUI 插件、设置**。
- 三平台链接解析 + 通用直链；关键词搜索与 `owner/repo` 仓库浏览（支持整仓库勾选并保留仓库内相对目录）。
- ComfyUI 工作流依赖解析：支持拖入/粘贴 UI 与 API 格式工作流 JSON，识别 Checkpoint、LoRA、VAE、CLIP、UNET、ControlNet、放大模型与自定义节点；配置 ComfyUI 目录后扫描本地 `models` 与 `custom_nodes` 标记已找到/缺失，并可跳转模型搜索或插件搜索。
- 下载队列（并发 1–8）、单连接断点续传与分块并行（最多 32 连接）、暂停/继续/取消/自动重试。
- 下载可靠性增强：单任务限速（KB/s）、Hugging Face 官网/镜像失败自动回退、失败原因分类、同来源/同模型重复检测、下载队列 JSON 导入导出；启动时按设置自动恢复上次未完成任务（默认开启）。
- 大小校验、HTML 错误页拦截与权重伪装 JSON 拦截（`.json` 辅助文件允许保存）、可选 SHA-256 校验、原子落盘与失败回滚。
- 任务历史跨重启保存；重启后未完成任务标记为“已中断”，开启“自动恢复未完成任务”时启动后自动重新入队续传。
- ComfyUI 插件的 Git 安装/更新/卸载与 pip 依赖安装，操作可取消。
- 访问凭据与 Git 代理以 Windows DPAPI（当前用户作用域）加密保存于本机；日志和任务历史不写入凭据。
- 启动时检查 GitHub Releases 新版本并在侧栏提示，可点击打开发布页；可通过设置关闭。

### 1.3 非目标（明确不做）

- 不启动、不托管、不更新 ComfyUI 本体，不实现推理或模型加载。
- 不执行插件仓库中的任意 Python 脚本；依赖安装仅执行 `<python> -m pip install -r requirements.txt`。
- 不提供应用级 HTTP 下载代理设置：模型下载走系统代理，仅 Git 操作提供独立代理开关。
- 不实现账号登录/OAuth；令牌由用户手动粘贴，经 DPAPI 加密持久化。
- 首版仅中文界面。

---

## 2. 运行环境与工程结构

### 2.1 运行环境

- 操作系统：Windows 10/11 x64。
- 发布方式：单一 `Aicraft.exe`，无额外运行时依赖；界面字体读取系统 `C:\Windows\Fonts\msyh.ttc`（微软雅黑），不可用时回退 `simsun.ttc`。
- 外部依赖（仅插件功能需要）：系统可用的 `git`；用户在设置中配置的 ComfyUI Python 解释器。
- 发布构建：`cargo build --release --locked --target x86_64-pc-windows-msvc`，打包脚本为 `scripts/package-windows.ps1`。

### 2.2 模块划分

| 模块 | 职责 |
| --- | --- |
| `src/main.rs` | 入口、窗口配置、图标、字体加载 |
| `src/lib.rs` | 应用状态、页面导航、各页面组装、设置卡片、凭据交互、状态栏 |
| `src/window.rs` | 启动时按显示器工作区居中窗口 |
| `src/theme.rs` | 亮/暗主题配色与语义色 |
| `src/search.rs` | 输入识别、平台接口、仓库文件清单、权重筛选、匹配率与排序 |
| `src/search_ui.rs` | 模型解析/搜索页交互、结果表格、浏览模式 |
| `src/workflow.rs` | ComfyUI 工作流 JSON 解析、本地依赖扫描、工作流依赖页 UI |
| `src/download.rs` | 下载队列、重试、单连接/分块传输、限速、镜像回退、校验落盘、冲突处理、队列导入导出、历史、任务页 UI |
| `src/plugins.rs` | 插件搜索、Git 安装/更新/卸载、pip 依赖、取消、输出解析 |
| `src/settings.rs` | 设置模型、默认值、校验、读写、日志读写 |
| `src/credentials.rs` | DPAPI 凭据存储（v1/v2）、旧配置迁移、令牌有效性校验 |
| `src/update.rs` | GitHub Releases 版本检查与版本号比较 |
| `build.rs` | 生成应用图标与 Windows 资源 |

### 2.3 启动流程

1. 写入启动日志 `AICraft 启动`，加载图标并创建主窗口。
2. 加载设置 `settings.json`（缺失或字段缺失时使用默认值并归一化范围）。
3. 读取 DPAPI 凭据文件；若存在旧版 `settings.json` 中的明文 Git 代理，迁移到加密凭据文件并清除明文。
4. 读取任务历史 `tasks.json`，把上次退出时处于等待中/下载中/自动重试/已暂停的任务改为“已中断”。
5. 若设置 `auto_resume` 为真（默认），把“已中断”任务重新置为等待中并调度续传。
6. 对非空访问凭据在后台发起有效性校验。
7. 若设置 `check_updates` 为真（默认），在后台请求 GitHub Releases 最新版本。
8. 进入主界面，窗口在显示器工作区内居中显示。

---

## 3. 界面与交互

### 3.1 窗口与主题

- 标题：`AICraft · AI 工具箱`；默认尺寸 1160×760，最小 900×600；带应用图标。
- 支持亮色/暗色主题（设置项 `dark`，默认亮色）。
- 左侧导航固定为五个页面，底部状态栏显示 `AICraft | 下载中 N`（N 为活动任务数）；发现新版本时在侧栏底部显示“发现新版本 vX.Y.Z”链接。

### 3.2 页面导航

| 页面 | 说明 |
| --- | --- |
| 模型解析（默认） | 解析链接/仓库标识/关键词，浏览并勾选模型文件加入下载队列 |
| 工作流依赖 | 粘贴或拖入 ComfyUI 工作流 JSON，列出模型/自定义节点依赖并检查本地缺失，跳转搜索补齐 |
| 下载任务 | 查看、筛选、排序、暂停/继续/取消/删除下载任务，导入导出队列 |
| ComfyUI 插件 | 搜索插件，管理已安装插件与依赖，查看任务日志 |
| 设置 | 保存目录、搜索平台、ComfyUI 环境、并发、限速、自动恢复、镜像回退、更新检查、访问凭据、外观、日志 |

---

## 4. 功能需求

### FR-01 模型解析与搜索（P0）

#### 4.1.1 输入类型

页面顶部为搜索输入框（提示“搜索模型名称、仓库或文件名”）与“搜索”按钮，支持：

| 输入形式 | 识别与处理 |
| --- | --- |
| 关键词 | 在已启用的平台（Hugging Face / 魔塔 / Civitai）中搜索仓库，并解析各仓库文件后按匹配率筛选权重文件 |
| `owner/repo` | 仅 2 段、字符限字母数字与 `-_.`、非 `.`/`..`；同时向已启用的 Hugging Face（`main`）与魔塔（`master`）读取仓库清单，进入仓库浏览模式；未启用任何仓库平台时提示“请至少启用 Hugging Face 或魔塔平台” |
| Hugging Face 链接 | 支持 `huggingface.co`、`hf.co`；仓库、树目录、`blob` 文件、`resolve` 直链均识别 |
| 魔塔链接 | 支持 `modelscope.cn`、`www.modelscope.cn`；仓库、目录、`blob`、`resolve` 直链均识别 |
| Civitai 链接 | 支持 `civitai.com`、`www.civitai.com`、`civitai.red`、`www.civitai.red`；识别 `/models/{id}`（可带 `modelVersionId`）与 `/api/download/models/...` 直链 |
| 其他 HTTP(S) 链接 | 作为通用直链，通过 HEAD/GET 探测文件名与大小 |

- 仅接受 `http`/`https`；其他协议提示“仅支持 HTTP 或 HTTPS 链接”。
- 无法识别的平台链接提示“暂不支持此平台链接”。
- 模型仓库/文件链接只保留链接指向的文件（`blob`/`resolve`）或列出整个仓库（仓库/目录链接）；通用直链通过 HEAD 探测文件名与大小，HEAD 返回 405/501 时改用 `GET Range: bytes=0-0`。

#### 4.1.2 平台选择与优先级

- “显示平台”复选框：Hugging Face、魔塔、Civitai，默认全部启用；状态保存到设置。
- “优先平台 · <来源>”下拉框决定关键词搜索时结果的优先来源（0=Hugging Face，1=魔塔，2=Civitai），保存到设置。
- `owner/repo` 与通用直链不受平台复选框影响；仓库浏览仅针对 Hugging Face / 魔塔。

#### 4.1.3 关键词搜索流程

1. 三个平台并发发起搜索（每个平台独立返回结果与告警，一个平台失败不影响其他平台）：
   - Hugging Face：`GET https://huggingface.co/api/models?search=<q>&limit=20&sort=downloads&direction=-1`。
   - 魔塔：`GET https://modelscope.cn/openapi/v1/models?search=<q>&page_size=20&page_number=1&sort=downloads`。
   - Civitai：`GET https://civitai.com/api/v1/models?query=<q>&limit=20&sort=Most Downloaded&nsfw=false`；配置 Civitai 令牌时附加 `token` 查询参数。
2. 每个平台最多取前 20 个仓库；仓库文件清单以 5 并发解析，每个仓库最多读取 5 页（Hugging Face 递归树 `/tree/main`，魔塔 `/repo/files?Revision=...&Recursive=true`）；解析失败的仓库计入告警，不影响其他仓库。
3. 魔塔超大仓库使用目录树分页（单次 `Recursive=true` 返回条目 ≥3000 时改为非递归逐目录读取；单层仍 ≥3000 时报“清单不完整”；总请求超过 5000 次中止）。
4. Civitai 从模型版本的文件列表生成候选文件，权重文件仅保留给定扩展名。
5. 对所有候选文件计算匹配率并过滤：
   - 权重扩展名：`safetensors`、`gguf`、`ckpt`、`pt`、`pth`、`bin`（大小写不敏感，仅按路径扩展名判断）。
   - 匹配率：把关键词按非字母数字切分为小写词项，在 `模型名 + 仓库名 + 文件路径`（转小写）中命中的词项数 × 100 / 词项总数；空关键词为 0，并在筛选中被去除。
6. 排序：匹配率降序 → 下载量降序 → 来源枚举序 → 仓库名升序 → 路径升序。

#### 4.1.4 结果表格与操作

- 表格列：**文件名、模型 / 仓库、来源、大小、匹配**。
- 行单击切换勾选；“全选”“清除选择”“加入下载队列”按钮位于工具栏；未勾选时“加入下载队列”禁用。
- 行右键菜单：下载所选、打开链接、复制文件链接。
- 结果状态提示：正在搜索、输入关键词开始搜索、没有找到匹配的权重文件、已完成 x/y 个来源、共 N 个文件。
- 点击“搜索”或在输入框按 Enter 重新提交；新提交会替换并取消上一次搜索，清空已选与结果后重新加载。

#### 4.1.5 仓库浏览模式

- 输入链接或 `owner/repo` 后进入浏览模式：显示当前目录（`目录：/...`）、“显示辅助文件”复选框、“上一级”按钮。
- 默认只显示权重文件；勾选“显示辅助文件”后显示仓库内全部文件（包括配置、文档等）。
- 目录按路径汇总分行展示，单击进入；文件行可勾选后加入下载队列。
- 浏览模式下“全选”覆盖当前仓库全部文件（含子目录）：勾选“显示辅助文件”时同时选择权重与辅助文件，未勾选时只选择权重文件。
- 仓库/目录链接与 `owner/repo` 最多读取 1000 页；魔塔在超过 5 页时走目录树读取（单次 3000 条拆分目录，总请求上限 5000）；Hugging Face 读取 `/api/models/{owner}/{repo}/tree/main?recursive=true` 并跟随同源 `Link: rel="next"` 分页。

#### 4.1.6 平台解析细节与修复规则

- 魔塔下载地址统一改写为官方 SDK 接口：
  `https://modelscope.cn/api/v1/models/{owner}/{repo}/repo?Revision={revision}&FilePath={URL 编码路径}`
  （原 `/models/{owner}/{repo}/resolve/{rev}/{path}` 链接及旧任务记录在发起请求前自动改写）。
- Civitai 下载地址在请求前将主机改写为镜像域（`civitai.com → civitai.red`，`www.civitai.com → www.civitai.red`）。
- 所有平台请求与下载统一使用浏览器 User-Agent：
  `Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/126.0.0.0 Safari/537.36`。
- 令牌携带方式：Hugging Face / 魔塔使用 `Authorization: Bearer`；Civitai 使用 URL 查询参数 `token`。
- Civitai 下载/接口返回 401/403 或跳转登录页时，提示在设置中填写 Civitai 令牌后重试。

### FR-02 模型下载（P0）

#### 4.2.1 加入下载队列

- 默认保存目录为 `%USERPROFILE%\Downloads`，可在设置中修改（必须为绝对路径）。
- 文件名经安全化处理：去除路径分隔符与非法字符，过滤 Windows 保留名（CON/PRN/AUX/NUL/COM1–9/LPT1–9），空名或异常名拒绝；无效时提示“文件名无效”/“请输入有效文件名”。
- 目标路径：普通搜索与直链为 `<保存目录>\<安全文件名>`；仓库浏览下载为 `<保存目录>\<仓库名>\<仓库内相对目录>\<安全文件名>`，并逐段校验目录名。
- 同名或重复任务触发冲突处理弹窗：
  - 本地文件已存在（ExistingFile）；
  - 存在相同目标的活动任务（ActiveTask）；
  - 存在 SHA-256 一致的相同模型任务（SameModel）；
  - 存在相同下载地址的活动任务（SameSource）。
- 冲突处理选项：跳过（Skip）、覆盖（Overwrite，仅本地文件已存在时提供）、重命名（自动在文件名后追加递增序号）。
- 下载前检查保存目录可用空间，不足时报错。

#### 4.2.2 并发与任务状态

- 同时活动任务数：1–8，默认 3（设置项 `concurrency`）。
- 单文件分块线程数：1–32，默认 4（设置项 `chunk_threads`，上限常量 `MAX_SEGMENT_THREADS = 32`）。
- 任务状态：

| 状态 | 含义 |
| --- | --- |
| 等待中 | 已入队等待调度 |
| 下载中 | 正在传输 |
| 等待自动重试 | 可重试错误后等待下一次重试（最多 3 次） |
| 已暂停 | 用户暂停，保留临时文件 |
| 已中断 | 上次退出时未完成，重启后标记；开启自动恢复时自动重新入队 |
| 已完成 | 下载并校验落盘成功 |
| 失败 | 不可重试或重试耗尽，显示失败分类与错误原因 |
| 已取消 | 用户取消，已清理临时文件 |

#### 4.2.3 传输引擎

**单连接传输（默认）**

- 临时文件：`<目标>.part`，ETag/校验标签记录在 `<目标>.part.etag`。
- 首次请求探测大小与 ETag；续传使用 `Range: bytes=<offset>-` 与 `If-Range: <etag>`；服务器不支持 Range 时从头下载。
- 可重试错误（网络/超时等）自动重试最多 3 次，退避 `500ms × 重试次数`；HTTP 错误按状态码分类提示（含 HTTP 状态码）。
- 限速：设置 `speed_limit_kbps` > 0 时，单连接按平均速率节流；分块并行时按线程数均分限速额度；等待期间可响应暂停/取消。
- 镜像回退：设置 `mirror_fallback` 开启时，重试前在 `huggingface.co` 与 `hf-mirror.com` 之间切换下载地址（仅 HTTPS 且主机为这两者时生效），并写入日志。
- 失败原因分类（`FailureKind`）：磁盘或写入错误、文件校验失败、内容校验失败、连接或传输超时、权限或凭据问题、资源不存在、触发服务器限流、服务器错误、网络连接错误、其他错误；失败任务行显示“分类：原始错误”。
- 响应内容类型为 HTML 时一律拒绝；非 `.json` 权重文件遇到 JSON 响应或 JSON 内容时拒绝（提示“下载内容是网页或 JSON，无法作为模型保存”）；`.json` 辅助文件允许保存 JSON 响应与内容。

**分块并行传输**

- 启用条件：已知总大小且 ≥ 16 MiB、`chunk_threads > 1`，且探测请求 `Range: bytes=0-0` 返回 206、带精确 `Content-Range` 与强 ETag。
- 分段文件存放在目标文件旁的隐藏目录 `.aicraft`：
  - 分段：`<文件名>.part.segment-N`
  - 清单：`<文件名>.part.segments.json`（记录总大小、线程数、ETag 及已完成分段）
- 分段按总大小均分为 N 段，各段独立请求 `Range: bytes=start-end` + `If-Range`；根据清单与已有分段文件大小续传。
- 所有分段完成后按顺序流式合并到 `.part`，再执行统一校验与落盘。
- 任一分段失败、服务器不符条件或合并出错时，清理分段并回退单连接传输。
- 取消时同时清理分段文件与清单；旧版本遗留在目标目录根下的分段文件也会被清理。

**校验与落盘**

1. 校验文件大小与声明一致（大小不符报“文件大小校验失败”）。
2. 拒绝网页内容；非 `.json` 文件还会拒绝 JSON 错误响应或伪装成模型的内容（按 Content-Type 与内容开头检测），`.json` 辅助文件允许 JSON。
3. 若任务带 SHA-256，流式计算校验，失败报“SHA-256 校验失败，请重新下载”。
4. 原子落盘：先写入临时文件，再替换目标；若目标已存在则先改名为 `<目标>.aicraft-backup-<时间戳>`，替换失败时恢复原文件并提示备份位置；替换成功后删除备份。

#### 4.2.4 下载任务页 UI

- 顶部工具栏：全部暂停、全部继续、取消全部（二次确认，提示“取消全部将清理未完成任务的临时文件。”）、清除已完成、导出队列、导入队列。
- 队列导入导出：导出把未完成（含暂停、中断、失败）任务写为 JSON（`{"version":1,"tasks":[...]}`，每项含 `name`、`url`、`target`、`total`、`sha256`、`chunk_threads`）；导入接受该格式或任务数组，校验 URL 为 http/https、目标为绝对路径、文件名为安全名，跳过与现有任务目标或地址重复的条目，新任务以等待中状态入队并开始调度，完成后提示导入/跳过重复/忽略无效数量。
- 查找文件输入框；筛选下拉：全部任务、下载中、排队中、已暂停、已完成、失败 / 中断、已取消。
- 选择与批量操作：全选可见、清除选择、暂停所选、继续所选、删除所选记录；支持表格空白区框选。
- 任务表格可排序（文件名、已下载大小、总大小、状态、进度、速度等，点击表头切换方向）；表头固定在滚动区域上方，纵向滚动任务行时保持可见，横向滚动时与各列对齐；列宽可拖动并随设置保存（`task_columns`）；支持表格式/卡片式视图偏好（默认表格式）。
- 行内操作：暂停、继续/重试、取消、删除记录、打开文件所在目录；行右键菜单提供相同操作。
- 删除记录弹窗选项：
  - 默认仅删除任务记录（已下载的本地文件保留）；
  - 可选“同时删除本地文件”；
  - 可选“同时清理下载临时文件”。
  删除或取消任务并清理本地文件/临时文件后，会自下而上移除保存根目录内因此变空的仓库和子目录，但不会删除保存根目录本身。
  删除完成后若部分本地文件删除失败会列出失败项。
- 任务进度显示已下载/总大小、百分比、速度与剩余时间（`HH:MM:SS`）。

#### 4.2.5 历史持久化与恢复

- 历史文件：`%LOCALAPPDATA%\AICraft\tasks.json`，任务状态变化时保存。
- 持久化字段：`id`、`name`、`url`、`target`、`state`、`received`、`total`、`sha256`、`overwrite`、`chunk_threads`、`error`（速度等运行时字段不保存）。
- 启动时修正无效/重复任务 ID；未完成状态统一改为“已中断”。设置 `auto_resume` 开启（默认）时，启动后自动把“已中断”任务重新入队续传并写入日志；关闭时等待用户手动点击“继续/重试”。
- 应用退出时通知下载线程停止并保存历史。

### FR-03 ComfyUI 插件管理（P0）

#### 4.3.1 页面与搜索

- 页面分两个标签：“搜索插件”“已安装插件”。
- 搜索输入提示“关键词或 GitHub / GitLab 仓库地址”，右侧“搜索”按钮。
- 输入 GitHub/GitLab HTTPS 仓库地址或 `git clone <url>` 时，不请求搜索接口，直接生成一条“手动输入的仓库”结果。
- 关键词搜索：并发请求 GitHub `GET https://api.github.com/search/repositories?q=<q> ComfyUI&per_page=20` 与 GitLab `GET https://gitlab.com/api/v4/projects?search=<q>&simple=true&per_page=20`，合并结果，单个来源失败以“；”合并报错。
- 搜索兜底：当 GitHub 与 GitLab 均无结果且 GitHub 请求成功时，依次用 `<q> ComfyUI in:readme`（README 全文检索）重试；若关键词含中文（CJK 字符）且去重后不同，再尝试取前两个汉字拼成 `<前2字> ComfyUI in:readme`，首个非空结果即采用（例如中文前端节点名“孤海注释”可搜到 `goohai/Goohaitools-comfyui`）。
- 搜索引擎兜底：若以上仍为空（或 GitHub 请求失败），再通过必应 RSS 搜索 `"<q>" site:github.com`（超时 8 秒），解析结果中的 GitHub 仓库链接（`/owner/repo`、`/blob/...`、`/tree/...` 归一化为仓库主页，跳过 search/topics 等保留路径，最多 8 个并去重）；用于发现节点名只出现在编译产物文件名中的插件（如 `TE_text_display` 对应 `tl2012tl/TE_MAN` 的 `TE_Text_Display.pyd`）。兜底请求失败或仍为空时静默保持空结果。
- 模型文件名搜索增强：当关键词是单个权重文件名（`.safetensors`、`.ckpt`、`.pt`、`.pth`、`.bin`、`.gguf`、`.onnx`、`.sft`）时，各平台仓库搜索使用去掉扩展名的名称（如 `realism_engine_krea2_v2.safetensors` → `realism_engine_krea2_v2`）；Hugging Face 还会通过必应 RSS 搜索 `"<文件名>" site:huggingface.co` 发现包含该文件的仓库（最多 8 个，8 秒超时），再通过 HF API 读取这些仓库的权重文件。必应搜索失败或不可达时自动忽略，不影响按仓库名的搜索结果。
- 结果表格列：仓库（含简介）、操作；每行提供“安装插件”与“打开链接”（浏览器打开仓库页）。
- 搜索进行中隐藏底部“插件任务日志”面板，结果列表填满剩余高度；搜索结束显示“找到 N 个仓库”。

#### 4.3.2 仓库地址校验

- 仅允许 `https` 且主机为 `github.com` 或 `gitlab.com`；
- 不允许用户名/密码、查询参数、片段；
- 路径至少 2 段，不允许 `.`、`..`、包含 `%` 的段；
- 插件名取最后一段并去掉后缀 `.git`，仅允许字母数字与 `-_.`，为空或含其他字符拒绝。

#### 4.3.3 安装、更新、依赖与卸载

- **单任务约束**：同一时刻只允许一个插件操作（搜索/安装/更新/卸载/依赖），操作期间相关按钮禁用；可取消的操作显示“取消操作”。
- **安装**：`git clone --depth 1 --progress -- <url> <ComfyUI>/custom_nodes/<name>`；目标目录已存在时拒绝（提示“插件目录已存在”）；安装前需找到 ComfyUI 根目录（`<root>/main.py` 或 `<root>/ComfyUI/main.py`）。
- **依赖**：设置中开启“自动安装 ComfyUI 依赖”且配置了 Python 时，克隆成功后若目标目录存在 `requirements.txt`，自动执行：
  `<python> -m pip --disable-pip-version-check --no-input install -r <requirements.txt>`。
  手动为插件安装依赖时也只使用 `requirements.txt`，未找到时提示“未找到 requirements.txt”。
- **更新**：对 Git 插件执行 `git -C <插件目录> pull --ff-only`。
- **卸载**：弹出确认框，确认后删除插件目录及其文件。
- **取消**：取消标志置位后终止 Git/pip 子进程树（Windows 使用 `taskkill /PID <pid> /T /F`）；取消后不会继续启动后续 pip。
- **Git 代理**：设置中启用 Git 代理时，通过环境变量传给 git 子进程：
  `GIT_CONFIG_COUNT=1`、`GIT_CONFIG_KEY_0=http.proxy`、`GIT_CONFIG_VALUE_0=<代理地址>`（不修改全局 git 配置）。
- **输出与反馈**：
  - 输出区保留最近约 16 KiB 的 Git/pip 输出（“安装输出”折叠面板）；
  - 进度条从输出中解析百分比；
  - 成功/失败/取消会显示结果弹窗与日志面板提示；失败原因由 `git_failure` / `pip_failure` 归纳（如无法连接、认证失败、缺少 pip、网络代理错误等），并保留原始输出供展开查看。
  - 安装、更新、卸载、依赖安装等操作会写入应用日志。

#### 4.3.4 已安装插件

- 扫描 `<ComfyUI>/custom_nodes`，跳过隐藏目录、`__pycache__` 和不符合插件目录条件的项；识别是否为 Git 仓库（存在 `.git`）、修改时间、`requirements*.txt`。
- 表格列：名称、修改时间、操作（打开目录、更新、依赖、卸载）；支持按列排序与拖动列宽（`installed_widths` 持久化）。
- “更新”仅对 Git 插件启用；“依赖”在未配置有效 Python 时提示配置路径；无 `requirements.txt` 时提示未找到。
- 卸载需确认，完成后刷新列表；插件操作结束后自动刷新已安装列表。

### FR-04 设置与凭据（P0）

#### 4.4.1 设置卡片与字段

页面以两列卡片布局组织（宽度不足时单列堆叠）：文件保存与来源、搜索平台、ComfyUI 环境、下载并发、访问凭据、界面外观、日志；开关行右侧对齐，凭据状态以胶囊显示，界面外观卡片提供亮/暗主题预览切换；底部有“恢复默认设置”与“应用并保存”。

| 字段 | 默认值 | 规则/校验 |
| --- | --- | --- |
| `search_huggingface` | true | 搜索页显示平台 |
| `search_modelscope` | true | 同上 |
| `search_civitai` | true | 同上 |
| `search_priority` | 0 | 0–2，对应优先平台 |
| `directory` | `%USERPROFILE%\Downloads` | 必须为绝对路径；保存时去除首尾空白 |
| `concurrency` | 3 | 1–8；设置页为下拉框，逐项列出 1–8，也可直接输入数字 |
| `chunk_threads` | 4 | 1–32；设置页下拉框提供 1、2、4、8、16、32 六档 |
| `hf_mirror` | false | 开启后将 `https://huggingface.co` 下载地址改写为 `https://hf-mirror.com` |
| `speed_limit_kbps` | 0 | 0–1048576（KB/s），单任务下载限速，0 为不限速 |
| `auto_resume` | true | 启动时自动恢复“已中断”的下载任务 |
| `mirror_fallback` | true | Hugging Face 官网/镜像重试时自动切换另一站点 |
| `check_updates` | true | 启动时检查 GitHub Releases 新版本 |
| `extra_model_paths` | 空 | 共享模型目录（单个路径），保存时规范化；设置页提供“选择目录…”按钮，用于扫描 ComfyUI 目录外的共享模型 |
| `dark` | false | 亮/暗主题 |
| `comfy_root` | 空 | 非空时必须存在 `main.py` 或 `ComfyUI/main.py` |
| `comfy_python` | 空 | 非空时必须指向存在的文件 |
| `auto_install_comfy_dependencies` | false | 开启时要求已配置 `comfy_python` |
| `git_proxy_enabled` | false | 开启时必须为合法 URL 且协议为 http/https/socks4/socks5、含主机 |
| `git_proxy` | 空 | 序列化时跳过，实际以 DPAPI 加密保存于凭据文件；旧明文配置启动时自动迁移 |
| `task_columns` | 见表下 | 排序索引、方向、表格视图、列显示、列顺序、列宽（归一化范围） |
| `installed_widths` | [340,190,480] | 每列 64–1000 |

- `task_columns` 默认：`sort=0`、`descending=false`、`table_view=true`、`size/speed/remaining=true`、`order=[0,1,2]`、`widths=[320,100,120]`、`main_widths=[280,110,260]`；主表列宽范围 48–900，其余列宽 60–600；兼容旧版含选择列的宽度数组与 `location` 别名。
- 保存方式：校验并归一化后写入 `settings.tmp` 再原子重命名为 `settings.json`；读取时对越界值归一化，非法下载目录回退默认值。
- “恢复默认设置”仅把表单恢复为默认值并提示“已恢复默认值，请应用并保存以生效”；“应用并保存”校验通过后保存设置，并把当前凭据与 Git 代理一并写入加密凭据文件（凭据写入失败时提示“设置已保存，但 Git 代理凭据保存失败”，设置本身仍已保存），随后同步下载并发、目录、镜像、限速、镜像回退、列偏好等运行状态；校验失败时显示错误信息，不覆盖磁盘上的有效配置。
- 输入框中的凭据和 Git 代理在点击“保存凭据”或“应用并保存”前只驻留内存。

#### 4.4.2 访问凭据存储

- 文件：`%LOCALAPPDATA%\AICraft\credentials.bin`；内容为 `StoredSecrets { credentials{huggingface, modelscope, civitai}, git_proxy }` 的 JSON 经 Windows DPAPI 加密后的二进制。
- 格式版本：
  - v2（当前写入）：魔数 `AICRAFT-CREDENTIALS\0\x02` + DPAPI 密文；DPAPI 使用当前用户作用域、`CRYPTPROTECT_UI_FORBIDDEN`，并绑定应用级附加熵 `AICraft.DPAPI.Credentials.v2`。
  - v1（历史读取）：魔数 `AICRAFT-CREDENTIALS\0\x01`；读取后自动升级为 v2 并回写。
- 读取失败（其他 Windows 账户、文件损坏、系统错误）时显示明确错误并提示确认在已登录的桌面用户下运行；加载失败时不会用空数据覆盖原文件。
- 全部凭据与 Git 代理清空后，凭据文件会被删除。
- 写入采用临时文件 + 重命名原子替换；单元测试通过 `Crypto` 后端抽象使用模拟加密验证（真实 DPAPI 另有一项探测式测试）。
- Git 代理旧配置迁移：如果加密存储中 Git 代理为空而旧 `settings.json` 含明文 `git_proxy`，启动时加密写入凭据文件并从设置中移除明文。

#### 4.4.3 凭据校验与状态

- 设置页三个密码输入框（可切换显示明文）：Hugging Face Token、魔塔 Token、Civitai API Key；输入变化后状态变为“修改后需重新验证”。
- 保存凭据：写入 DPAPI 凭据文件后立即在后台校验（包含当前 Git 代理值一并加密保存）。
- 校验端点（超时 12 秒，浏览器 UA，Bearer 认证）：
  - Hugging Face：`GET https://huggingface.co/api/whoami-v2`
  - 魔塔：`GET https://www.modelscope.cn/api/v1/user/info`
  - Civitai：`GET https://civitai.red/api/v1/me`
- 状态标签：未设置、正在验证…、修改后需重新验证、凭据有效、凭据无效、过期或权限不足、暂时无法验证（网络/服务异常）。
- 启动时加载非空凭据并自动校验；“重新验证”按钮可手动触发校验。
- 应用使用凭据的方式：搜索/文件清单与下载请求按平台携带；Civitai 令牌用于搜索查询参数与下载 URL 的 `token` 参数（同时支持 Bearer 校验接口）。

#### 4.4.4 日志与诊断

- 日志文件：`%LOCALAPPDATA%\AICraft\logs\aicraft.log`，每行格式 `[Unix 秒] 消息`，只追加不覆盖。
- 设置页显示日志路径，提供“打开日志目录”和“查看最近日志”（读取文件末尾最多 64 KiB）。
- 日志记录关键动作（启动、插件安装/更新/下载等），不写入令牌、密码等敏感信息。

#### 4.4.5 更新检查

- 设置 `check_updates` 开启时，启动后在后台请求 `GET https://api.github.com/repos/rkosn/AICraft/releases/latest`（10 秒超时、浏览器 UA）。
- 解析 `tag_name` 与 `html_url`，把版本号按 `major.minor.patch` 与当前 `CARGO_PKG_VERSION` 比较；远端更新时在侧栏底部显示“发现新版本 vX.Y.Z”，点击用系统浏览器打开发布页。
- 检查失败只写入日志，不打断使用；`check_updates` 关闭时不发起请求。

### FR-05 ComfyUI 工作流依赖解析（P0）

#### 4.5.1 输入方式

- “工作流依赖”页提供 JSON 多行输入框、“解析工作流”与“清空”按钮。
- 支持把 `.json` 文件拖入窗口：自动读取并解析，成功时切换到“工作流依赖”页；仅支持 `.json`，文件超过 4 MB 时提示“工作流文件过大（超过 4 MB）”。
- 解析结果顶部显示来源文件名、工作流格式（UI 工作流 / API 工作流）与依赖统计；解析失败显示具体原因。
- 页面内容可纵向滚动：依赖较多时可用滚轮或滚动条查看全部模型与自定义节点条目。

#### 4.5.2 解析规则

- 支持两种 ComfyUI 工作流格式：
  - UI 格式：顶层包含 `nodes` 数组，读取每个节点的 `type`、`widgets_values`（数组、对象或字符串）与 `properties.aux_id`；
  - API 格式：顶层为节点对象映射，每个节点含 `class_type` 与 `inputs`。
- 忽略 ComfyUI 内置前端专用节点（Note、MarkdownNote、Reroute、PrimitiveNode、GetNode、SetNode）；第三方插件提供的前端 JS 节点（如 Goohaitools 的“孤海注释”，由 `web/js/GoohaiNote.js` 注册、无 Python 后端）仍属于自定义节点依赖，需要安装对应插件，不自动忽略。
- 未列入内置节点表（`CORE_NODES`）且 `properties.cnr_id` 不为 `comfy-core` 的节点类型视为自定义节点依赖并去重，`properties.aux_id` 归一化为 `owner/repo` 仓库提示；`ResolutionSelector` 等已加入内置节点表，`properties.cnr_id == "comfy-core"` 的节点也会被识别为核心节点。
- 模型文件引用识别：文件名以 `.safetensors`、`.ckpt`、`.pt`、`.pth`、`.bin`、`.gguf`、`.onnx`、`.sft` 结尾，且不含 URL、空白或控制字符、长度不超过 260。
- 依赖类型推断：优先按输入键名（`ckpt_name`→Checkpoint、`lora_name`→LoRA、`vae_name`→VAE、`clip_name*`/`clip_vision*`→CLIP、`unet_name`/`diffusion_model*`→UNET、`control_net_name*`→ControlNet、`upscale_model*`→Upscale），否则按节点类型关键词推断，默认“其他模型”；同一（类型，文件名）去重。
- 嵌套数组/对象中的模型引用同样会被收集。

#### 4.5.3 本地依赖检查

- 扫描在后台线程执行，页面打开不阻塞；扫描进行中显示“正在后台扫描本地 ComfyUI 与共享模型目录…”，完成后自动刷新依赖状态。
- 模型目录来源（合并去重后扫描，最多 8 层、总计最多 50,000 个文件，跟随符号链接/联接点）：
  - `<ComfyUI>/models`；
  - `<ComfyUI>/extra_model_paths.yaml`（或 `.yml`）中各分组的 `base_path` 与模型目录条目（支持 `|` 多行块、引号与 `#` 注释）；
  - 设置项 `extra_model_paths` 指定的共享模型目录（单个路径，设置页可通过“选择目录…”选择），用于共享模型不在 ComfyUI 内的场景；旧版多行/分号配置只保留第一个有效路径。
- 自定义节点扫描 `<ComfyUI>/custom_nodes`：优先匹配 `.py` 与前端 `.js`/`.mjs`/`.cjs`/`.ts` 源码中的标识符与字符串字面量（最多 3 层、单文件 512 KB、每节点目录 2 MB），从而识别仅在 JS 中注册的中文前端节点（如“孤海注释”）；同时收集 `.pyd`/`.dll`/`.so` 编译产物的文件名（去掉分隔符后匹配，如 `TE_Text_Display.pyd` 匹配节点 `TE_text_display`）；并辅以目录名匹配，无源码命中时按节点类型关键词匹配目录名。
- 模型按相对路径或文件名（忽略大小写）匹配，标记“本地已找到 / 本地缺失”；未配置任何目录时状态显示“未检查”，并提示“未配置 ComfyUI 目录或额外模型目录：仅列出依赖，不检查本地是否已有文件”；仅配置额外模型目录时模型可检查、自定义节点显示“未检查”；配置目录无效时给出警告。“重新检查”按钮可在后台重新扫描。
- 汇总条显示本地缺失的模型与节点数量。

#### 4.5.4 一键补齐

- 每个模型依赖提供“搜索模型”按钮：切到“模型解析”页并以该模型文件名发起搜索；
- 若工作流节点 `properties.models` 中带有模型下载链接，解析时按文件名（忽略大小写，匹配完整名称或路径末段）关联到模型依赖；本地未找到（状态不是“已找到”）时额外显示“直接下载”按钮，点击后解析链接（支持 Hugging Face `/resolve/`、`/blob/` 链接与通用 http(s) 直链）并加入下载队列，切换到“下载管理”页；链接无效时在页面提示错误；
- 每个自定义节点依赖提供“搜索插件”按钮：切到“ComfyUI 插件”页并以仓库提示（无则节点类型）发起插件搜索；
- 用户可在搜索结果中直接加入下载队列或安装插件完成补齐。

### FR-06 GitHub 发布自动化（P1）

#### 4.6.1 持续集成（CI）

- `.github/workflows/ci.yml` 在 `windows-latest` 上运行，触发条件为推送到 `main` 分支与所有拉取请求。
- 步骤：检出代码、安装 Rust 稳定工具链（`rustfmt`、`clippy`）、缓存依赖、执行 `cargo fmt -- --check`、`cargo clippy --all-targets -- -D warnings` 与 `cargo test --locked`；任一步失败即视为检查失败。

#### 4.6.2 自动发布（Release）

- `.github/workflows/release.yml` 由推送 `v*` 标签触发，权限为 `contents: write`，运行在 `windows-latest`。
- 版本校验：读取 `Cargo.toml` 的 `version`，去掉标签前缀 `v` 后与标签版本比较，不一致则失败退出，避免版本与标签错配。
- 构建与校验：依次执行格式检查、Clippy 严格检查、`cargo test --locked`，再调用 `scripts/package-windows.ps1 -Version <版本>` 生成 `target/packages/Aicraft-<版本>-windows-x64.zip`（内含 `Aicraft.exe` 与 `使用说明.txt`）。
- 发布：使用 `softprops/action-gh-release@v2` 创建 GitHub Release，上传该 ZIP 并自动生成 Release Notes（`generate_release_notes: true`）。
- 失败处理：版本不一致、格式/静态检查/测试失败或打包失败都会中止发布，不会创建 Release。

#### 4.6.3 本地打包与发布步骤

- 本地等价命令：`powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts/package-windows.ps1 -Version 0.2.0`；脚本拒绝覆盖已存在的同名 ZIP。
- 标准发布流程：确认 `Cargo.toml` 版本与待发布版本一致 → 运行本地格式/静态检查/测试 → 提交并推送 `main` → 创建并推送标签 `v<版本>`（如 `v0.2.0`）→ 等待 Release 工作流完成并确认 Release 资产为 `Aicraft-<版本>-windows-x64.zip`。
- 本地开发也可先执行 `cargo build --release --locked` 更新默认目标目录的 `target\release\Aicraft.exe`，与打包脚本使用的 `target\x86_64-pc-windows-msvc\release\Aicraft.exe` 区分。

---

## 5. 关键规则与常量速查

### 5.1 网络请求

| 项 | 值 |
| --- | --- |
| User-Agent | `Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/126.0.0.0 Safari/537.36` |
| HF 搜索 | `https://huggingface.co/api/models`（search, limit=20, sort=downloads, direction=-1） |
| 魔塔搜索 | `https://modelscope.cn/openapi/v1/models`（search, page_size=20, page_number=1, sort=downloads） |
| Civitai 搜索 | `https://civitai.com/api/v1/models`（query, limit=20, sort=Most Downloaded, nsfw=false, token 可选） |
| HF 文件清单 | `https://huggingface.co/api/models/{owner}/{repo}/tree/main?recursive=true` |
| 魔塔文件清单 | `https://www.modelscope.cn/api/v1/models/{owner}/{repo}/repo/files?Revision=...&Recursive=true` |
| 魔塔下载 | `https://modelscope.cn/api/v1/models/{owner}/{repo}/repo?Revision=...&FilePath=...` |
| Civitai 下载 | 主机改写为 `civitai.red` / `www.civitai.red`，可附 `token` |
| HF 镜像 | 开启 `hf_mirror` 时 `huggingface.co` → `hf-mirror.com`；开启 `mirror_fallback` 时重试自动在两站点间切换 |
| 校验请求 | 超时 12 秒，见 4.4.3 |
| 更新检查 | `https://api.github.com/repos/rkosn/AICraft/releases/latest`（超时 10 秒） |
| 文件名搜索 | `https://www.bing.com/search?format=rss&q="<文件名>" site:huggingface.co`（超时 8 秒，仅 Hugging Face 文件名查询使用） |
| 插件搜索 | GitHub `https://api.github.com/search/repositories` 与 GitLab `https://gitlab.com/api/v4/projects`；无结果时 GitHub 依次回退 `<q> ComfyUI in:readme` 与中文前 2 字 `<前缀> ComfyUI in:readme`，仍为空时用必应 RSS `https://www.bing.com/search?format=rss&q="<q>" site:github.com`（超时 8 秒）发现仓库 |
| 工作流模型直链 | 使用节点 `properties.models[].url`（Hugging Face 文件页或 http(s) 直链），下载沿用下载引擎与镜像设置 |
| 下载 | 走系统代理；Git 代理仅作用于 git 子进程 |

### 5.2 路径与文件名安全

- 文件名去除路径分隔符与 Windows 非法字符，过滤保留设备名（CON、PRN、AUX、NUL、COM1–9、LPT1–9），空名/非法名拒绝。
- 仓库解析时拒绝路径段 `.`、`..` 与包含 `%` 的段（插件仓库校验同样适用）。
- 魔塔目录树遍历拒绝包含 `..` 的路径。
- 目标路径通过原子重命名替换，失败时回滚到备份文件。
- 分段数据统一放在目标旁的 `.aicraft` 目录，避免污染下载目录。

### 5.3 格式化

- 大小：B / KiB / MiB / GiB，非字节单位保留 1 位小数（1024 进制）。
- 剩余时间：`HH:MM:SS`。
- 匹配率：0–100 的整数百分比。
- 任务进度与速度显示在任务表格/详情中。

### 5.4 本地文件布局

| 路径 | 内容 |
| --- | --- |
| `%LOCALAPPDATA%\AICraft\settings.json` | 设置（含界面列宽/排序偏好） |
| `%LOCALAPPDATA%\AICraft\tasks.json` | 下载任务历史 |
| `%LOCALAPPDATA%\AICraft\credentials.bin` | DPAPI 加密的访问凭据与 Git 代理 |
| `%LOCALAPPDATA%\AICraft\logs\aicraft.log` | 运行日志（追加） |
| `<保存目录>\<文件名>` | 普通搜索/直链下载完成的模型文件 |
| `<保存目录>\<仓库名>\<仓库内相对目录>\<文件名>` | 整仓库浏览下载完成的文件（保留仓库内目录结构） |
| `<目标>.part` / `<目标>.part.etag` | 单连接临时文件与续传标签 |
| `<保存目录>\.aicraft\<文件名>.part.segment-N` | 分块临时分段 |
| `<保存目录>\.aicraft\<文件名>.part.segments.json` | 分块清单 |
| `<目标>.aicraft-backup-<时间戳>` | 覆盖落盘时的临时备份（成功后删除） |

### 5.5 持久化数据项

- `Settings`：`search_huggingface`、`search_modelscope`、`search_civitai`、`search_priority`、`task_columns`、`installed_widths`、`directory`、`concurrency`、`chunk_threads`、`hf_mirror`、`speed_limit_kbps`、`auto_resume`、`mirror_fallback`、`check_updates`、`extra_model_paths`、`dark`、`comfy_root`、`comfy_python`、`auto_install_comfy_dependencies`、`git_proxy_enabled`（`git_proxy` 解密后仅驻留内存，不写入 JSON）。
- `Task`：见 4.2.5。
- `StoredSecrets`：`credentials`（三个平台令牌）与 `git_proxy`，整体 DPAPI 加密。
- 缺失字段用默认值补齐；旧字段自动兼容迁移（如任务列宽、`location` 别名、旧版明文 Git 代理、v1 凭据）。

---

## 6. 非功能需求

| 类别 | 要求 |
| --- | --- |
| 平台 | Windows 10/11 x64；支持中文路径与文件名；窗口最小 900×600。 |
| 响应性 | 搜索、清单解析、下载、校验、哈希、子进程均在后台线程运行，不阻塞 UI；大文件分段合并使用多线程流式复制。 |
| 性能 | 搜索清单 5 并发；大文件（≥16 MiB 且满足条件）分块并行最多 32 连接；任务页进度刷新有节流（egui 重绘按需）。 |
| 资源 | 网络响应流式读写，不在内存中缓存整个模型；插件输出保留约 16 KiB；日志与凭据文件读写有界。 |
| 可靠性 | 下载失败不产生“完成”假象；临时/分段文件可清理；覆盖失败回滚；崩溃/退出后任务历史可恢复为“已中断”，开启自动恢复时启动后自动续传；失败原因分类展示；镜像失败自动回退；队列可导入导出；设置与凭据原子写入。 |
| 安全 | 凭据与 Git 代理以当前用户 DPAPI 加密，绑定应用熵；日志/历史不写敏感信息；仅允许 HTTPS GitHub/GitLab 插件仓库；不执行插件脚本；仅 pip 安装 `requirements.txt`；工作流文件仅本地解析、不执行其中内容；更新检查只读公开 Release 接口。 |
| 可维护性 | 搜索、下载、插件、设置、凭据分层；关键规则为纯函数并配有自动化测试。 |
| 测试 | `cargo test`、`cargo clippy --all-targets`、`cargo fmt -- --check` 通过；真实网络测试默认忽略，发布前人工验收。 |

---

## 7. 测试与验收

### 7.1 自动化测试分布（当前 200 项通过，5 项忽略）

| 模块 | 测试数 | 覆盖重点 |
| --- | --- | --- |
| `search.rs` | 12（3 项联网测试忽略） | 链接识别、直链探测、仓库清单/分页、匹配率与排序、Civitai 链接、文件名仓库查询、必应 RSS 仓库链接解析、工作流模型直链解析、联网文件名搜索 |
| `search_ui.rs` | 17 | 平台过滤、选择/复制、浏览目录、结果展示、整仓库全选与保存子目录 |
| `download.rs` | 66 | 状态/重试、单连接续传、分段与合并、HTML/JSON 校验、落盘回滚、冲突（含同来源）、历史恢复、自动恢复（含无效来源跳过）、限速、镜像回退、失败分类、队列导入导出、测试历史隔离、筛选/排序/框选、固定表头、空目录清理、URL 改写、UA |
| `plugins.rs` | 17（2 项联网测试忽略） | 仓库校验、搜索地址、中文插件名 README 兜底查询、必应 RSS 仓库链接解析、安装/更新命令、取消、代理、输出与失败归纳、已安装扫描、联网中文节点名与 `.pyd` 节点名搜索 |
| `credentials.rs` | 8 | v2 往返与篡改检测、v1 升级、Git 代理迁移、清除文件、校验端点与状态标签、DPAPI 探测测试 |
| `settings.rs` | 14 | 默认值、校验（含限速钳制）、列宽迁移、Git 代理校验、共享模型目录规范化、日志追加 |
| `lib.rs` | 45 | 页面、凭据交互、插件页状态、设置卡片、日志查看、并发下拉框交互等 |
| `window.rs` | 4 | 工作区居中与边界钳制 |
| `theme.rs` | 2 | 亮暗主题表面区分 |
| `workflow.rs` | 16 | UI/API 工作流解析、模型分类与去重、自定义节点与仓库提示、前端 JS 节点依赖识别、`cnr_id` 核心节点识别、`properties.models` 下载链接关联、本地 models/custom_nodes 扫描、Python 标识符与 JS 字符串字面量匹配、`.pyd` 编译节点文件名匹配、额外模型目录与 `extra_model_paths.yaml` 解析、后台扫描、依赖列表滚动、文件加载校验 |
| `update.rs` | 2 | 版本号比较、GitHub Releases 响应解析与回退 |
| `tests/release_naming.rs` | 2 | 发布可执行文件、压缩包与版本文档命名一致性；GitHub Actions CI/Release 工作流配置 |

### 7.2 发布流程

1. 运行 `cargo fmt -- --check`、`cargo test --locked`、`cargo clippy --all-targets -- -D warnings`，全部通过。
2. 发布方式：
   - **自动（推荐）**：提交并推送 `main` 后，推送与 `Cargo.toml` 版本一致的标签（如 `v0.2.0`）。`.github/workflows/release.yml` 在 `windows-latest` 上校验标签版本、运行格式/静态检查/测试，调用 `scripts/package-windows.ps1 -Version 0.2.0` 生成 `target\packages\Aicraft-0.2.0-windows-x64.zip`，并创建 GitHub Release 上传该压缩包（自动生成 Release Notes）；
   - **手动**：运行 `scripts/package-windows.ps1 -Version 0.2.0`（默认版本号与 `Cargo.toml` 保持一致），脚本执行 `cargo build --release --locked --target x86_64-pc-windows-msvc`，生成包含 `Aicraft.exe` 与 `使用说明.txt` 的 `target\packages\Aicraft-0.2.0-windows-x64.zip`；若目标 ZIP 已存在则脚本报错，要求更换版本号或清理旧包。
3. 推送与合并请求由 `.github/workflows/ci.yml` 在 `windows-latest` 上运行格式检查、`cargo clippy --all-targets -- -D warnings` 与 `cargo test --locked`。
4. 解压 ZIP 到独立临时目录，启动 `Aicraft.exe`，确认进程存活且响应正常后关闭。

### 7.3 验收要求

- 每轮发布需在干净 Windows 10/11 x64 机器上完成独立运行、中文字体/图标/主题检查和真实下载/插件人工验收；开发机启动检查不能替代上述人工验收。

### 7.4 已知边界

- 魔塔公开下载需使用浏览器 UA 与 SDK 接口（已在下载前自动改写）；若平台接口策略变化，需重新验证。
- Civitai 部分模型需要 API Key（401/403 时按提示在设置中填写并保存后重试）。
- Hugging Face 私有/受限仓库需有效令牌；下载走系统代理。
- 开启“自动恢复未完成任务”时重启后会自动续传；若服务器 ETag 变化或分段清单不匹配，则回退从头下载。关闭该设置时需用户手动继续。
- 插件依赖仅支持 `requirements.txt`，不识别其他依赖清单。
- 工作流依赖识别基于节点类型、输入键名、文件扩展名与 `properties.cnr_id` 启发式判断；未带 `cnr_id` 的新增内置节点或非标准加载器仍可能被误报为自定义节点或“其他模型”，需人工确认。
- 第三方前端 JS 节点（如“孤海注释”）没有 `aux_id` 仓库提示时，自定义节点条目按节点类型名发起插件搜索；本地扫描通过匹配 JS 字符串字面量判断是否已安装，若插件源码经过压缩/混淆导致节点名被拆分，可能仍显示“本地缺失”。
- 模型直链仅在 `properties.models` 的名称与节点控件文件名一致（忽略大小写/路径）时关联；名称不一致时仍可手动“搜索模型”。
- 插件搜索兜底依赖 GitHub README 全文检索与必应 RSS 搜索；未认证 GitHub 搜索接口有速率限制（约 10 次/分钟），必应也可能不可达或限流，此时兜底静默返回空结果。
- 仅存在于编译产物 `.pyd`/`.dll` 且文件名与节点类型不一致的节点，本地扫描可能无法判断已安装；`TE_MAN` 等插件若要求特定 Python 版本或额外运行库，需按插件 README 配置。
- 自动更新检查仅提示新版本并打开发布页，不自动下载或安装更新。
- 下载限速为平均速率节流，实际速度可能因分块并行与网络抖动略有偏差。
- 文件名搜索依赖必应 RSS 发现“仓库名与文件名不同”的 Hugging Face 仓库；若必应不可达或被限流，仅能按去掉扩展名后的仓库名搜索。

---

## 8. 变更摘要（相对 v1.1 草案）

- 删除“待确认/草案”状态，文档与当前已实现行为对齐。
- 明确凭据与 Git 代理以 Windows DPAPI v2 加密持久化（含应用熵、v1 自动升级、旧明文迁移）；删除“凭据仅内存、仅本次运行有效”的旧描述。
- 更新平台接口与下载地址规则：魔塔 SDK 接口与浏览器 UA、Civitai 镜像域改写与 `token` 参数、Hugging Face 镜像开关。
- 更新搜索行为：三平台并发搜索、每平台前 20 个仓库、5 并发读取、匹配率算法与权重扩展名、`owner/repo` 浏览模式。
- 更新下载引擎：16 MiB 分块阈值、最多 32 连接、`.aicraft` 分段目录与清单、失败回退单连接、重试策略、备份回滚与冲突处理。
- 更新插件管理：仅支持 `requirements.txt`、单任务约束、取消终止进程树、Git 代理环境变量注入、结果弹窗与失败归纳。
- 更新设置字段默认值/校验规则、本地文件布局与测试矩阵。
- 记录“待办事项”两项（魔塔 403、Civitai 401）已解决并移除该文件。
- v0.1.1 更新：整仓库下载按仓库名与相对目录保存，支持辅助文件勾选并在删除/取消后清理空子目录；`.json` 辅助文件允许保存，HTML 始终拦截且权重伪装 JSON 仍拦截；下载列表表头固定；设置页改为两列卡片布局；可执行文件与压缩包统一命名为 `Aicraft`。
- v0.2.0 更新：新增“工作流依赖”页（解析 ComfyUI UI/API 工作流、检查本地模型与自定义节点缺失、跳转搜索补齐）；下载可靠性增强（单任务限速、自动恢复未完成任务、Hugging Face 镜像自动回退、失败原因分类、同来源重复检测、队列导入导出）；新增 GitHub Actions CI/Release 自动构建与发布、启动时检查新版本；设置项新增 `speed_limit_kbps`、`auto_resume`、`mirror_fallback`、`check_updates`、`extra_model_paths`。
- v0.2.0 发布自动化：`ci.yml` 在推送到 `main` 与 PR 时执行格式、Clippy 与测试；`release.yml` 在推送 `v*` 标签时校验标签与 `Cargo.toml` 版本一致、执行检查、调用 `scripts/package-windows.ps1` 生成 `Aicraft-<版本>-windows-x64.zip`，并通过 `softprops/action-gh-release@v2` 创建 Release 与自动生成说明。
- v0.2.0 修复：工作流依赖的本地扫描改为后台线程，打开页面不再卡顿；支持 `extra_model_paths.yaml`、共享模型目录设置与符号链接/联接点以识别共享模型目录；自动恢复仅处理带有效 http(s) 来源的任务；测试不再写入真实 `%LOCALAPPDATA%\AICraft\tasks.json`；模型文件名搜索按去掉扩展名的仓库名检索，并通过必应 RSS 发现包含同名文件的 Hugging Face 仓库。
- v0.2.0 修复：第三方前端 JS 节点（如“孤海注释”）继续作为自定义节点依赖提示安装对应插件（如 `goohai/Goohaitools-comfyui`），本地扫描支持匹配 JS 源码中的节点类型字符串与 `.pyd` 编译节点文件名（如 `TE_Text_Display.pyd` → `TE_text_display`）；通过 `properties.cnr_id == "comfy-core"` 与补充 `ResolutionSelector` 内置节点识别核心节点；读取 `properties.models` 中的下载链接为缺失模型提供“直接下载”按钮；插件搜索无结果时通过 GitHub README 全文检索、中文前缀与必应 RSS 兜底，可搜到“孤海注释”所属插件 `goohai/Goohaitools-comfyui` 及 `TE_text_display` 所属插件 `tl2012tl/TE_MAN`。
