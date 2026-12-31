(function () {
  "use strict";
  const { esc, icon, fmtDate, uid, sleep } = AC.util;
  const S = AC.state;

  const CATALOG = [
    { id: "cat-manager", repo: "ltdrdata/ComfyUI-Manager", pluginName: "ComfyUI-Manager", url: "https://github.com/ltdrdata/ComfyUI-Manager", desc: "ComfyUI 扩展管理器，提供节点安装、更新与缺失节点检测。", stars: "10.8k", lang: "Python", updated: "2 天前", req: true },
    { id: "cat-impact", repo: "ltdrdata/ComfyUI-Impact-Pack", pluginName: "ComfyUI-Impact-Pack", url: "https://github.com/ltdrdata/ComfyUI-Impact-Pack", desc: "常用节点合集：检测器、细节修复与工作流增强。", stars: "5.6k", lang: "Python", updated: "5 天前", req: true },
    { id: "cat-wanvideo", repo: "kijai/ComfyUI-WanVideoWrapper", pluginName: "ComfyUI-WanVideoWrapper", url: "https://github.com/kijai/ComfyUI-WanVideoWrapper", desc: "Wan 视频模型相关节点与工作流封装。", stars: "3.4k", lang: "Python", updated: "昨天", req: true },
    { id: "cat-everywhere", repo: "chrisgoringe/cg-use-everywhere", pluginName: "cg-use-everywhere", url: "https://github.com/chrisgoringe/cg-use-everywhere", desc: "让节点自动共享上游输出，减少工作流连线。", stars: "1.9k", lang: "Python", updated: "3 周前", req: false },
    { id: "cat-tagger", repo: "pythongosssss/ComfyUI-WD14-Tagger", pluginName: "ComfyUI-WD14-Tagger", url: "https://github.com/pythongosssss/ComfyUI-WD14-Tagger", desc: "WD14 反推标签节点，支持批量图片打标。", stars: "2.2k", lang: "Python", updated: "1 个月前", req: true },
    { id: "cat-gguf", repo: "city96/ComfyUI-GGUF", pluginName: "ComfyUI-GGUF", url: "https://github.com/city96/ComfyUI-GGUF", desc: "GGUF 量化模型加载节点，降低显存占用。", stars: "2.7k", lang: "Python", updated: "4 天前", req: true },
    { id: "cat-ipadapter", repo: "cubiq/ComfyUI_IPAdapter_plus", pluginName: "ComfyUI_IPAdapter_plus", url: "https://github.com/cubiq/ComfyUI_IPAdapter_plus", desc: "IP-Adapter 节点合集，支持参考图风格迁移。", stars: "4.6k", lang: "Python", updated: "2 周前", req: true },
    { id: "cat-was", repo: "WASasquatch/was-node-suite-comfyui", pluginName: "was-node-suite-comfyui", url: "https://github.com/WASasquatch/was-node-suite-comfyui", desc: "WAS Node Suite，大量图像处理与文本工具节点。", stars: "2.9k", lang: "Python", updated: "1 年前", req: true }
  ];

  const INSTALLED_INITIAL = [
    { id: "plg-manager", name: "ComfyUI-Manager", url: "https://github.com/ltdrdata/ComfyUI-Manager", git: true, req: true, mtime: Date.now() - 2 * 86400000 },
    { id: "plg-impact", name: "ComfyUI-Impact-Pack", url: "https://github.com/ltdrdata/ComfyUI-Impact-Pack", git: true, req: true, mtime: Date.now() - 11 * 86400000 },
    { id: "plg-tagger", name: "ComfyUI-WD14-Tagger", url: "https://github.com/pythongosssss/ComfyUI-WD14-Tagger", git: true, req: true, mtime: Date.now() - 27 * 86400000 },
    { id: "plg-was", name: "was-node-suite-comfyui", url: "https://github.com/WASasquatch/was-node-suite-comfyui", git: false, req: false, mtime: Date.now() - 44 * 86400000 }
  ];

  const P = {
    tab: "search",
    lastQuery: "",
    results: CATALOG.slice(),
    totalLabel: "全部仓库 · 共 8 个仓库",
    searching: false,
    installed: INSTALLED_INITIAL.map((p) => Object.assign({}, p)),
    sort: { key: null, dir: 1 },
    log: ["[就绪] 等待插件操作。单次仅允许一个插件任务运行。"],
    task: null,
    searchToken: 0
  };

  function comfyRoot() {
    return (S.settings.comfyRoot || "D:\\ComfyUI").replace(/[\\/]+$/, "");
  }
  function isBusy() { return Boolean(P.task && P.task.running); }
  function isInstalled(pluginName) {
    return P.installed.some((p) => p.name.toLowerCase() === String(pluginName).toLowerCase());
  }
  function stamp() { return new Date().toTimeString().slice(0, 8); }
  function pushLog(msg) {
    P.log.push("[" + stamp() + "] " + msg);
    if (P.log.length > 240) P.log = P.log.slice(-200);
    renderLog();
  }

  function parseRepoUrl(raw) {
    let value = String(raw || "").trim().replace(/^git\s+clone\s+/i, "").trim();
    if (!/^https?:\/\//i.test(value)) return { error: "仅允许 https 的 GitHub / GitLab 仓库地址" };
    let u;
    try { u = new URL(value); } catch (e) { return { error: "仓库地址格式无效" }; }
    if (u.protocol !== "https:") return { error: "仓库地址必须使用 https" };
    if (u.username || u.password) return { error: "仓库地址不允许包含用户名或密码" };
    if (u.search || u.hash) return { error: "仓库地址不允许包含查询参数或片段" };
    const host = u.hostname.toLowerCase().replace(/^www\./, "");
    if (host !== "github.com" && host !== "gitlab.com") return { error: "仅支持 github.com 或 gitlab.com 仓库" };
    const segs = u.pathname.split("/").filter(Boolean);
    if (segs.length < 2) return { error: "仓库地址至少需要包含 owner/repo 两段路径" };
    for (const s of segs) {
      if (s === "." || s === ".." || s.includes("%")) return { error: "仓库地址包含非法路径段" };
    }
    const last = segs[segs.length - 1];
    const pluginName = last.replace(/\.git$/i, "");
    if (!pluginName || !/^[A-Za-z0-9._-]+$/.test(pluginName)) return { error: "插件名仅允许字母、数字与 - _ ." };
    const repoPath = segs.slice(0, -1).join("/") + "/" + pluginName;
    return { url: "https://" + host + "/" + repoPath, repo: repoPath, pluginName: pluginName };
  }

  async function runSearch() {
    const input = document.getElementById("pluginQuery");
    const q = input ? input.value.trim() : "";
    const token = ++P.searchToken;
    if (!q) {
      P.results = CATALOG.slice();
      P.lastQuery = "";
      P.searching = false;
      P.totalLabel = "全部仓库 · 共 " + P.results.length + " 个仓库";
      render();
      return;
    }
    if (/^git\s+clone\s+/i.test(q) || /^[a-z][a-z0-9+.-]*:\/\//i.test(q)) {
      const parsed = parseRepoUrl(q);
      if (parsed.error) { AC.ui.toast(parsed.error, "error"); return; }
      P.results = [{
        id: "manual-" + Date.now(), repo: parsed.repo, pluginName: parsed.pluginName, url: parsed.url,
        desc: "手动输入的仓库 · 不请求搜索接口，直接以 git clone 方式安装。", stars: null, lang: "", updated: "手动输入", req: true, manual: true
      }];
      P.lastQuery = q;
      P.searching = false;
      P.totalLabel = "找到 1 个仓库（手动输入）";
      render();
      return;
    }
    P.lastQuery = q;
    P.searching = true;
    P.results = [];
    render();
    await sleep(520);
    if (token !== P.searchToken) return;
    const terms = q.toLowerCase().split(/\s+/).filter(Boolean);
    const results = CATALOG.filter((r) => {
      const hay = (r.repo + " " + r.pluginName + " " + r.desc).toLowerCase();
      return terms.every((t) => hay.includes(t));
    }).map((r) => Object.assign({}, r));
    P.results = results;
    P.searching = false;
    P.totalLabel = "找到 " + results.length + " 个仓库";
    render();
  }

  function installedSorted() {
    const list = P.installed.slice();
    if (P.sort.key === "name") list.sort((a, b) => a.name.localeCompare(b.name, "en") * P.sort.dir);
    else if (P.sort.key === "mtime") list.sort((a, b) => (a.mtime - b.mtime) * P.sort.dir);
    return list;
  }

  function renderSearchResults() {
    const el = document.getElementById("pluginSearchResults");
    if (!el) return;
    if (P.searching) {
      el.innerHTML = '<div class="searching-state" style="border:0;border-radius:0"><span class="spinner"></span><span>正在并发搜索 GitHub 与 GitLab…</span></div>';
      return;
    }
    if (!P.results.length) {
      el.innerHTML = '<div class="empty-state" style="border:0;border-radius:0;background:transparent"><span class="empty-ico">' + icon("plugins") + '</span><strong>未找到相关插件</strong><p>没有匹配“' + esc(P.lastQuery) + '”的 ComfyUI 仓库。可直接粘贴 GitHub / GitLab 仓库地址安装，或尝试其他关键词。</p></div>';
      return;
    }
    const busy = isBusy();
    const rows = P.results.map((r) => {
      const inst = isInstalled(r.pluginName);
      const installing = busy && P.task && P.task.repoId === r.id;
      const meta = (r.stars ? "★ " + r.stars + " · " : "") + (r.lang ? r.lang + " · " : "") + "更新于 " + r.updated + (r.manual ? " · 手动输入" : "");
      return '<tr data-plugin-row="' + esc(r.id) + '">' +
        '<td><div class="plugin-repo">' + icon(r.manual ? "link" : "cube", "file-ico") + '<div><div class="cell-title">' + esc(r.repo) + (inst ? ' <span class="pill accent" style="margin-left:4px;vertical-align:1px">已安装</span>' : '') + '</div><div class="cell-sub">' + esc(r.desc) + '</div><div class="cell-sub" style="opacity:.82">' + esc(meta) + '</div></div></div></td>' +
        '<td class="col-actions">' +
          (inst
            ? '<button class="btn ghost small" type="button" disabled>' + icon("check") + '已安装</button>'
            : '<button class="btn primary small" type="button" data-plugin-action="install" data-id="' + esc(r.id) + '"' + (busy ? " disabled" : "") + '>' + icon(installing ? "refresh" : "downloads") + (installing ? "安装中…" : "安装插件") + '</button>') +
          '<button class="btn ghost small" type="button" data-plugin-action="open" data-id="' + esc(r.id) + '" style="margin-left:6px">' + icon("external") + '打开链接</button>' +
        '</td></tr>';
    }).join("");
    el.innerHTML = '<div class="table-scroll"><table class="data-table"><thead><tr><th>仓库</th><th class="col-actions">操作</th></tr></thead><tbody>' + rows + '</tbody></table></div>' +
      '<div class="table-foot"><span class="foot-info">' + esc(P.totalLabel) + ' · 已安装 <strong>' + P.installed.length + '</strong> 个插件</span><span class="spacer"></span><span class="muted">安装位置：' + esc(comfyRoot() + "\\custom_nodes") + '</span></div>';
  }

  function renderInstalled() {
    const el = document.getElementById("pluginInstalledTable");
    if (!el) return;
    const list = installedSorted();
    if (!list.length) {
      el.innerHTML = '<div class="empty-state" style="border:0;border-radius:0;background:transparent"><span class="empty-ico">' + icon("plugins") + '</span><strong>尚未安装任何插件</strong><p>在“搜索插件”中找到喜欢的自定义节点并安装，安装后会显示在这里。</p></div>';
      return;
    }
    const busy = isBusy();
    const py = (S.settings.comfyPython || "").trim();
    const dir = comfyRoot() + "\\custom_nodes";
    const th = (key, label, cls) => {
      const sorted = P.sort.key === key;
      return '<th class="' + (cls || "") + ' sortable' + (sorted ? " sorted" : "") + '" data-plugin-sort="' + key + '" title="点击排序">' + label + '<span class="sort-ind">' + (sorted ? (P.sort.dir > 0 ? "▲" : "▼") : "↕") + '</span></th>';
    };
    const rows = list.map((p) => {
      const updating = busy && P.task && P.task.type === "update" && P.task.name === p.name;
      return '<tr data-installed-row="' + esc(p.id) + '">' +
        '<td><div class="cell-main">' + icon("plugins", "file-ico") + '<div><div class="cell-title">' + esc(p.name) + '</div><div class="cell-sub">' + (p.git ? "Git 仓库" : "普通目录（不支持更新）") + ' · ' + (p.req ? "含 requirements.txt" : "无 requirements.txt") + '</div></div></div></td>' +
        '<td class="muted" style="white-space:nowrap">' + fmtDate(p.mtime) + '</td>' +
        '<td class="col-actions">' +
          '<button class="btn subtle small" type="button" data-installed-action="open" data-id="' + esc(p.id) + '" title="打开插件目录">' + icon("folder") + '打开目录</button>' +
          '<button class="btn subtle small" type="button" data-installed-action="update" data-id="' + esc(p.id) + '"' + (!p.git || busy ? " disabled" : "") + ' title="' + (p.git ? "git pull --ff-only" : "非 Git 仓库无法更新") + '">' + icon("refresh") + (updating ? "更新中…" : "更新") + '</button>' +
          '<button class="btn subtle small" type="button" data-installed-action="deps" data-id="' + esc(p.id) + '"' + (busy ? " disabled" : "") + ' title="' + (py ? "使用 pip 安装 requirements.txt" : "请先在设置中配置 ComfyUI Python 路径") + '">' + icon("terminal") + '依赖</button>' +
          '<button class="btn subtle small danger-text" type="button" data-installed-action="uninstall" data-id="' + esc(p.id) + '"' + (busy ? " disabled" : "") + '>' + icon("trash") + '卸载</button>' +
        '</td></tr>';
    }).join("");
    el.innerHTML = '<div class="table-scroll"><table class="data-table"><thead><tr>' + th("name", "名称") + th("mtime", "修改时间") + '<th class="col-actions">操作</th></tr></thead><tbody>' + rows + '</tbody></table></div>' +
      '<div class="table-foot"><span class="foot-info">已安装 <strong>' + list.length + '</strong> 个插件 · 扫描目录 <code>' + esc(dir) + '</code></span><span class="spacer"></span><span class="muted">' + (py ? "Python：已配置" : "Python：未配置") + '</span></div>';
  }

  function renderLog() {
    const pre = document.getElementById("pluginLog");
    if (!pre) return;
    pre.textContent = P.log.join("\n");
    pre.scrollTop = pre.scrollHeight;
  }
  function renderTaskUI() {
    const task = P.task;
    const busy = isBusy();
    const statusEl = document.getElementById("pluginTaskStatus");
    if (statusEl) {
      let label = "空闲", cls = "";
      if (task) {
        if (task.running) {
          label = ({ install: "安装中", update: "更新中", deps: "安装依赖", uninstall: "卸载中" }[task.type] || "处理中") + " · " + task.progress + "%";
          cls = "running";
        } else if (task.canceled) { label = "已取消"; cls = "error"; }
        else if (task.success) { label = "已完成"; cls = "success"; }
        else if (task.error) { label = "失败"; cls = "error"; }
      }
      statusEl.textContent = label;
      statusEl.className = "plugin-task-status " + cls;
    }
    const wrap = document.getElementById("pluginProgressWrap");
    const showProgress = Boolean(task && (task.running || task.progress > 0));
    if (wrap) wrap.hidden = !showProgress;
    const fill = document.getElementById("pluginProgressFill");
    if (fill) fill.style.width = (task ? task.progress : 0) + "%";
    const txt = document.getElementById("pluginProgressText");
    if (txt) txt.textContent = (task ? task.progress : 0) + "%";
    const cancel = document.getElementById("pluginCancelBtn");
    if (cancel) cancel.hidden = !busy;
  }

  function syncChrome() {
    AC.util.$$(".mode-tab[data-plugin-tab]").forEach((b) => b.classList.toggle("active", b.dataset.pluginTab === P.tab));
    const searchPane = document.getElementById("pluginSearchPane");
    const instPane = document.getElementById("pluginInstalledPane");
    if (searchPane) searchPane.hidden = P.tab !== "search";
    if (instPane) instPane.hidden = P.tab !== "installed";
    const meta = document.getElementById("pluginMeta");
    if (meta) meta.textContent = P.tab === "search" ? (P.searching ? "正在搜索…" : P.totalLabel) : "已安装 " + P.installed.length + " 个插件";
    const count = document.getElementById("pluginInstalledCount");
    if (count) count.textContent = String(P.installed.length);
    const searchBtn = document.getElementById("pluginSearchBtn");
    if (searchBtn) searchBtn.disabled = isBusy();
  }

  function render() {
    syncChrome();
    renderSearchResults();
    renderInstalled();
    renderLog();
    renderTaskUI();
    AC.updateStatus();
  }

  function failTask(task, message) {
    task.running = false;
    task.error = message;
    task.success = false;
    pushLog("[失败] " + message);
    AC.ui.toast(message, "error");
    render();
  }

  async function startTask(type, payload) {
    if (isBusy()) { AC.ui.toast("同一时刻只允许一个插件操作", "warn"); return; }
    const name = payload.pluginName || payload.name;
    if (type === "install" && isInstalled(name)) {
      AC.ui.toast("插件目录已存在：" + name, "warn");
      return;
    }
    if ((type === "update" || type === "deps") && !payload.plugin) return;
    if (type === "deps") {
      if (!payload.plugin.req) { AC.ui.toast("未找到 requirements.txt", "warn"); return; }
      if (!(S.settings.comfyPython || "").trim()) { AC.ui.toast("请先在设置中配置 ComfyUI Python 路径", "warn"); return; }
    }
    const target = comfyRoot() + "\\custom_nodes\\" + name;
    const task = { running: true, type: type, name: name, repo: payload.repo || (payload.plugin && payload.plugin.url) || "", repoId: payload.id || "", progress: 0, cancelRequested: false, success: false, error: "", canceled: false };
    P.task = task;
    const py = (S.settings.comfyPython || "").trim();
    const autoDeps = type === "install" && S.settings.autoDeps && payload.req !== false;
    const totalSteps = autoDeps && py ? 20 : 12;
    if (type === "install") {
      pushLog("$ git clone --depth 1 --progress -- " + payload.url + " \"" + target + "\"");
    } else if (type === "update") {
      pushLog("$ git -C \"" + target + "\" pull --ff-only");
    } else if (type === "deps") {
      pushLog("$ \"" + py + "\" -m pip --disable-pip-version-check --no-input install -r \"" + target + "\\requirements.txt\"");
    } else if (type === "uninstall") {
      pushLog("正在删除插件目录：" + target);
    }
    AC.updateStatus();
    render();

    for (let step = 1; step <= totalSteps; step += 1) {
      await sleep(170 + Math.random() * 130);
      if (P.task !== task) return;
      if (task.cancelRequested) {
        task.running = false; task.canceled = true; task.progress = Math.min(96, task.progress);
        pushLog("[取消] 用户取消操作，已终止 git / pip 子进程树。");
        AC.ui.toast("已取消插件操作：" + name, "info");
        render();
        return;
      }
      task.progress = Math.round((step / totalSteps) * 100);
      if (step === Math.max(1, Math.round(totalSteps * 0.22))) {
        if (type === "install") pushLog("Cloning into '" + target + "'...");
        else if (type === "update") pushLog("From https://github.com/" + (payload.plugin.url || "").split("/").slice(3).join("/"));
        else if (type === "deps") pushLog("Collecting packages from requirements.txt ...");
        else if (type === "uninstall") pushLog("已删除 " + name + " 目录及缓存文件。");
      } else if (step === Math.max(2, Math.round(totalSteps * 0.55))) {
        if (type === "install") pushLog("remote: Enumerating objects: 248, done.");
        else if (type === "update") pushLog("Updating 8f31c2a..b74e9d1\nFast-forward");
        else if (type === "deps") pushLog("Installing collected packages: insightface, onnxruntime-gpu, opencv-python-headless");
        else if (type === "uninstall") pushLog("正在清理自定义节点残留文件…");
      } else if (step === Math.max(3, Math.round(totalSteps * 0.82))) {
        if (type === "install") pushLog("Receiving objects: " + Math.min(99, Math.round(task.progress * 0.9)) + "% ...");
        else if (type === "update") pushLog("Already up to date.");
        else if (type === "deps") pushLog("Successfully installed insightface-0.7.3 onnxruntime-gpu-1.20.1 opencv-python-headless-4.10.0.84");
        else if (type === "uninstall") pushLog("npm cache / __pycache__ 清理完成。");
      }
      if (autoDeps && py && step === 13) {
        pushLog("requirements.txt 已检测到，开始自动安装 Python 依赖…");
        pushLog("$ \"" + py + "\" -m pip --disable-pip-version-check --no-input install -r \"" + target + "\\requirements.txt\"");
      }
      if (autoDeps && py && step === 17) {
        pushLog("Successfully installed -r requirements.txt dependencies");
      }
      renderTaskUI();
      renderLog();
    }

    task.progress = 100;
    task.running = false;
    if (type === "install") {
      P.installed.push({ id: uid("plg"), name: name, url: payload.url, git: true, req: payload.req !== false, mtime: Date.now() });
      task.success = true;
      pushLog("[完成] 插件已安装：" + name + (autoDeps && py ? "（含依赖安装）" : ""));
      AC.ui.toast("插件安装完成：" + name, "success");
    } else if (type === "update") {
      payload.plugin.mtime = Date.now();
      task.success = true;
      pushLog("[完成] 插件已更新：" + name);
      AC.ui.toast("插件已更新：" + name, "success");
    } else if (type === "deps") {
      task.success = true;
      pushLog("[完成] 依赖安装完成：" + name);
      AC.ui.toast("依赖安装完成：" + name, "success");
    } else if (type === "uninstall") {
      P.installed = P.installed.filter((p) => p.id !== payload.plugin.id);
      task.success = true;
      pushLog("[完成] 已卸载插件：" + name);
      AC.ui.toast("已卸载插件：" + name, "info");
    }
    render();
  }

  function actionInstall(id) {
    const repo = P.results.find((r) => r.id === id);
    if (!repo) return;
    if (!/^https:\/\/(www\.)?(github\.com|gitlab\.com)\//i.test(repo.url)) {
      AC.ui.toast("仅支持 github.com 或 gitlab.com 的 https 仓库", "error");
      return;
    }
    startTask("install", { pluginName: repo.pluginName, url: repo.url, repo: repo.repo, req: repo.req !== false, id: repo.id });
  }
  function actionUninstall(plugin) {
    AC.ui.confirmModal({
      title: "卸载插件",
      body: '<p>即将卸载插件 <strong>' + esc(plugin.name) + '</strong>。</p><p>将删除插件目录及其全部文件：</p><p><code>' + esc(comfyRoot() + "\\custom_nodes\\" + plugin.name) + '</code></p><p>此操作不可撤销。</p>',
      confirmLabel: "确认卸载", cancelLabel: "取消", danger: true,
      onConfirm: () => { startTask("uninstall", { pluginName: plugin.name, plugin: plugin, repo: plugin.url }); }
    });
  }

  function init() {
    const searchBtn = document.getElementById("pluginSearchBtn");
    if (searchBtn) searchBtn.addEventListener("click", runSearch);
    const input = document.getElementById("pluginQuery");
    if (input) {
      input.addEventListener("keydown", (e) => { if (e.key === "Enter") { e.preventDefault(); runSearch(); } });
    }
    const tabs = AC.util.$$(".mode-tab[data-plugin-tab]");
    tabs.forEach((tab) => tab.addEventListener("click", () => {
      P.tab = tab.dataset.pluginTab;
      if (P.tab === "installed") P.sort.key = P.sort.key || null;
      render();
    }));
    const logToggle = document.getElementById("pluginLogToggle");
    if (logToggle) {
      logToggle.addEventListener("click", () => {
        const card = document.getElementById("pluginLogCard");
        const collapsed = card.classList.toggle("collapsed");
        logToggle.setAttribute("aria-expanded", collapsed ? "false" : "true");
      });
    }
    const clearLog = document.getElementById("pluginClearLog");
    if (clearLog) clearLog.addEventListener("click", () => { P.log = ["[已清空] 插件任务日志已清空。"]; renderLog(); });
    const cancel = document.getElementById("pluginCancelBtn");
    if (cancel) cancel.addEventListener("click", () => {
      if (P.task && P.task.running) {
        P.task.cancelRequested = true;
        pushLog("收到取消请求，正在终止子进程树…");
        cancel.disabled = true;
        setTimeout(() => { cancel.disabled = false; }, 500);
      }
    });
    const searchPane = document.getElementById("pluginSearchPane");
    if (searchPane) {
      searchPane.addEventListener("click", (e) => {
        const t = e.target instanceof Element ? e.target : null;
        if (!t) return;
        const btn = t.closest("[data-plugin-action]");
        if (!btn) return;
        const id = btn.dataset.id;
        if (btn.dataset.pluginAction === "open") {
          const repo = P.results.find((r) => r.id === id);
          if (repo) AC.ui.toast("已在浏览器打开：" + repo.url + "（模拟）", "info");
        } else if (btn.dataset.pluginAction === "install") {
          actionInstall(id);
        }
      });
    }
    const instPane = document.getElementById("pluginInstalledTable");
    if (instPane) {
      instPane.addEventListener("click", (e) => {
        const t = e.target instanceof Element ? e.target : null;
        if (!t) return;
        const sortEl = t.closest("[data-plugin-sort]");
        if (sortEl) {
          const key = sortEl.dataset.pluginSort;
          if (P.sort.key === key) P.sort.dir *= -1; else { P.sort.key = key; P.sort.dir = 1; }
          render();
          return;
        }
        const btn = t.closest("[data-installed-action]");
        if (!btn) return;
        const plugin = P.installed.find((p) => p.id === btn.dataset.id);
        if (!plugin) return;
        const action = btn.dataset.installedAction;
        if (action === "open") {
          AC.ui.toast("已在资源管理器中打开：" + comfyRoot() + "\\custom_nodes\\" + plugin.name + "（模拟）", "info");
        } else if (action === "update") {
          if (!plugin.git) { AC.ui.toast("非 Git 插件无法更新", "warn"); return; }
          startTask("update", { pluginName: plugin.name, plugin: plugin, repo: plugin.url });
        } else if (action === "deps") {
          startTask("deps", { pluginName: plugin.name, plugin: plugin, repo: plugin.url });
        } else if (action === "uninstall") {
          actionUninstall(plugin);
        }
      });
    }
  }

  function resetDemo() {
    P.tab = "search";
    P.lastQuery = "";
    P.results = CATALOG.slice();
    P.totalLabel = "全部仓库 · 共 8 个仓库";
    P.searching = false;
    P.installed = INSTALLED_INITIAL.map((p) => Object.assign({}, p));
    P.sort = { key: null, dir: 1 };
    P.log = ["[就绪] 等待插件操作。单次仅允许一个插件任务运行。"];
    P.task = null;
    P.searchToken += 1;
    const input = document.getElementById("pluginQuery");
    if (input) input.value = "";
    const card = document.getElementById("pluginLogCard");
    if (card) card.classList.remove("collapsed");
    const toggle = document.getElementById("pluginLogToggle");
    if (toggle) toggle.setAttribute("aria-expanded", "true");
    render();
  }

  AC.plugins = {
    init: init,
    render: render,
    resetDemo: resetDemo,
    isRunning: isBusy,
    installedCount: function () { return P.installed.length; }
  };
})();