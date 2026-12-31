(function () {
  "use strict";
  const { esc, icon, $$, sleep } = AC.util;
  const S = AC.state;

  const CONCURRENCY_OPTIONS = [1, 2, 3, 4, 5, 6, 7, 8];
  const THREAD_OPTIONS = [1, 2, 4, 8, 16, 32];

  const CRED_META = {
    hf: { input: "credHf", label: "Hugging Face Token", validate: (v) => /^hf_[A-Za-z0-9]{10,}$/.test(v), hint: "应以 hf_ 开头，且长度不少于 13 位" },
    ms: { input: "credMs", label: "魔塔 Token", validate: (v) => /^[A-Za-z0-9._-]{8,}$/.test(v), hint: "长度至少 8 位，仅允许字母、数字与 . _ -" },
    civitai: { input: "credCivitai", label: "Civitai API Key", validate: (v) => /^[A-Za-z0-9_-]{16,}$/.test(v), hint: "长度至少 16 位，仅允许字母、数字与 _ -" }
  };
  const CRED_KEYS = ["hf", "ms", "civitai"];
  const STATUS_TEXT = { none: "未设置", valid: "有效", verifying: "验证中…", modified: "已修改 · 未保存", invalid: "无效" };

  const LOG_SAMPLE = [
    "[2026-12-31 09:12:04.118] INFO  aicraft: AICraft v0.1.0 starting (windows x86_64, debug)",
    "[2026-12-31 09:12:04.230] INFO  aicraft::config: loaded settings from %APPDATA%\\AICraft\\config.json",
    "[2026-12-31 09:12:04.231] INFO  aicraft::config: default download directory = D:\\Models",
    "[2026-12-31 09:12:04.402] INFO  aicraft::credential: DPAPI store ready (3 slots, 0 configured)",
    "[2026-12-31 09:12:04.611] INFO  aicraft::download: task manager resumed, 7 task records loaded",
    "[2026-12-31 09:12:04.612] INFO  aicraft::download: task-flux resume from 14.2 GB / 23.8 GB, 4 chunk threads",
    "[2026-12-31 09:12:04.790] INFO  aicraft::plugins: custom_nodes scan finished, 4 directories found",
    "[2026-12-31 09:13:22.045] INFO  aicraft::models: parse link https://huggingface.co/Qwen/Qwen2.5-VL-7B-Instruct",
    "[2026-12-31 09:13:22.588] INFO  aicraft::models: repository resolved, 6 files listed, 3 pre-selected",
    "[2026-12-31 09:13:40.102] INFO  aicraft::download: enqueue 3 files (11.4 GB) -> D:\\Models",
    "[2026-12-31 09:13:40.104] INFO  aicraft::download: task-... queued, chunk_threads=4",
    "[2026-12-31 09:15:07.337] WARN  aicraft::download: task-controlnet HTTP 403, access token lacks permission",
    "[2026-12-31 09:16:11.512] INFO  aicraft::plugins: git clone --depth 1 -- https://github.com/city96/ComfyUI-GGUF",
    "[2026-12-31 09:16:19.842] INFO  aicraft::plugins: requirements.txt detected, auto pip install enabled",
    "[2026-12-31 09:16:19.843] INFO  aicraft::plugins: python -m pip install -r requirements.txt (D:\\ComfyUI\\python_embeded\\python.exe)",
    "[2026-12-31 09:17:02.771] INFO  aicraft::plugins: plugin installed: ComfyUI-GGUF",
    "[2026-12-31 09:17:02.772] INFO  aicraft::ui: settings applied: platform_priority=hf, concurrency=3, chunk_threads=4",
    "[2026-12-31 09:17:02.772] WARN  aicraft::log: token / password fields are never written to this file"
  ].join("\n");

  let credDraft = { hf: "", ms: "", civitai: "" };
  let uiStatus = { hf: "none", ms: "none", civitai: "none" };
  let credBusy = false;

  function $(id) { return document.getElementById(id); }
  function settings() { return S.settings; }

  function normalizeDir(value) {
    let v = String(value || "").trim();
    if (/^[A-Za-z]:[\\/]?$/.test(v)) return v.slice(0, 2) + "\\";
    if (/^\\\\[^\\]+\\[^\\]+$/.test(v)) return v + "\\";
    return v.replace(/[\\/]+$/, "");
  }
  function badPathChars(value) {
    return /[<>"|?*\x00-\x1f]/.test(value);
  }
  function validProxyUrl(value) {
    try {
      const u = new URL(value);
      if (u.protocol !== "http:" && u.protocol !== "https:") return false;
      if (!u.hostname) return false;
      if (u.username || u.password) return false;
      if (u.search || u.hash) return false;
      return true;
    } catch (e) { return false; }
  }

  // ---------- form sync ----------
  function populateSelects() {
    const conc = $("setConcurrency");
    if (conc && !conc.options.length) {
      conc.innerHTML = CONCURRENCY_OPTIONS.map((n) => '<option value="' + n + '">' + n + " 个任务</option>").join("");
    }
    const threads = $("setChunkThreads");
    if (threads && !threads.options.length) {
      threads.innerHTML = THREAD_OPTIONS.map((n) => '<option value="' + n + '">' + n + " 线程</option>").join("");
    }
  }
  function fillForm() {
    const st = settings();
    populateSelects();
    const setVal = (id, value) => { const el = $(id); if (el) el.value = value; };
    const setChecked = (id, value) => { const el = $(id); if (el) el.checked = Boolean(value); };
    setVal("setDirectory", st.directory || "");
    setVal("setHfMirror", st.hfMirror ? "mirror" : "official");
    setChecked("setPlatformHf", st.platforms.hf);
    setChecked("setPlatformMs", st.platforms.ms);
    setChecked("setPlatformCivitai", st.platforms.civitai);
    setVal("setPriority", st.priority || "hf");
    setVal("setComfyRoot", st.comfyRoot || "");
    setVal("setComfyPython", st.comfyPython || "");
    setChecked("setAutoDeps", st.autoDeps);
    setChecked("setGitProxy", st.gitProxyEnabled);
    setVal("setGitProxyUrl", st.gitProxy || "");
    const proxyField = $("gitProxyField");
    if (proxyField) proxyField.style.display = st.gitProxyEnabled ? "" : "none";
    setVal("setConcurrency", String(st.concurrency));
    setVal("setChunkThreads", String(st.chunkThreads));
    CRED_KEYS.forEach((key) => {
      const el = $(CRED_META[key].input);
      if (el) { el.value = credDraft[key]; el.type = "password"; }
    });
    renderCredStatus();
    $$("#themeOptions .theme-option").forEach((btn) => btn.classList.toggle("active", btn.dataset.themeChoice === S.theme));
  }
  function clearInvalid() {
    $$("#page-settings .invalid").forEach((el) => el.classList.remove("invalid"));
  }
  function markInvalid(id, message) {
    const el = $(id);
    if (el) {
      el.classList.add("invalid");
      if (typeof el.focus === "function") el.focus();
    }
    AC.ui.toast(message, "error");
  }

  function renderCredStatus() {
    $$(".cred-status[data-cred-status]").forEach((el) => {
      const key = el.dataset.credStatus;
      const status = uiStatus[key] || "none";
      el.textContent = STATUS_TEXT[status] || STATUS_TEXT.none;
      el.className = "cred-status " + status;
    });
    const busy = credBusy;
    const saveBtn = $("credSaveBtn");
    if (saveBtn) saveBtn.disabled = busy;
    const verifyBtn = $("credVerifyBtn");
    if (verifyBtn) verifyBtn.disabled = busy;
  }

  // ---------- apply settings ----------
  function applySettings(values) {
    const st = settings();
    st.directory = values.directory;
    st.hfMirror = values.hfMirror;
    st.platforms = { hf: values.platforms.hf, ms: values.platforms.ms, civitai: values.platforms.civitai };
    if (!st.platforms[st.priority]) st.priority = ["hf", "ms", "civitai"].find((k) => st.platforms[k]) || st.priority;
    st.priority = values.priority;
    st.comfyRoot = values.comfyRoot;
    st.comfyPython = values.comfyPython;
    st.autoDeps = values.autoDeps;
    st.gitProxyEnabled = values.gitProxyEnabled;
    st.gitProxy = values.gitProxy;
    st.concurrency = values.concurrency;
    st.chunkThreads = values.chunkThreads;
  }
  function syncDependents() {
    if (AC.models) AC.models.syncOptionsUI();
    if (AC.downloads) {
      AC.downloads.schedule();
      AC.downloads.render();
    }
    if (AC.plugins) AC.plugins.render();
    AC.updateStatus();
  }

  function collectAndValidate() {
    clearInvalid();
    const platforms = {
      hf: Boolean($("setPlatformHf") && $("setPlatformHf").checked),
      ms: Boolean($("setPlatformMs") && $("setPlatformMs").checked),
      civitai: Boolean($("setPlatformCivitai") && $("setPlatformCivitai").checked)
    };
    let directory = normalizeDir($("setDirectory").value);
    const hfMirror = $("setHfMirror").value === "mirror";
    let priority = $("setPriority").value;
    let comfyRoot = normalizeDir($("setComfyRoot").value);
    const comfyPython = $("setComfyPython").value.trim();
    const autoDeps = Boolean($("setAutoDeps").checked);
    const gitProxyEnabled = Boolean($("setGitProxy").checked);
    const gitProxy = $("setGitProxyUrl").value.trim();
    const concurrency = Number($("setConcurrency").value);
    const chunkThreads = Number($("setChunkThreads").value);

    if (!directory) { markInvalid("setDirectory", "请填写默认保存目录"); return null; }
    if (badPathChars(directory)) { markInvalid("setDirectory", "保存目录包含非法字符：< > \" | ? *"); return null; }
    if (directory.length > 240) { markInvalid("setDirectory", "保存目录过长（最多 240 个字符）"); return null; }
    if (!platforms.hf && !platforms.ms && !platforms.civitai) {
      markInvalid("setPlatformHf", "请至少启用一个搜索平台");
      return null;
    }
    if (!platforms[priority]) {
      markInvalid("setPriority", "优先平台必须是已启用的搜索平台");
      return null;
    }
    if (comfyRoot && badPathChars(comfyRoot)) { markInvalid("setComfyRoot", "ComfyUI 根目录包含非法字符：< > \" | ? *"); return null; }
    if (comfyPython) {
      if (badPathChars(comfyPython)) { markInvalid("setComfyPython", "ComfyUI Python 路径包含非法字符"); return null; }
      if (!/(^|[\\/])python3?(\.exe)?$/i.test(comfyPython)) {
        markInvalid("setComfyPython", "ComfyUI Python 路径需指向 python.exe，例如 D:\\ComfyUI\\python_embeded\\python.exe");
        return null;
      }
    }
    if (autoDeps && !comfyPython) {
      markInvalid("setComfyPython", "开启“自动安装 ComfyUI 依赖”前，请先配置 ComfyUI Python 路径");
      return null;
    }
    if (gitProxyEnabled) {
      if (!gitProxy) { markInvalid("setGitProxyUrl", "已开启 Git 代理，请填写代理地址"); return null; }
      if (!validProxyUrl(gitProxy)) { markInvalid("setGitProxyUrl", "代理地址需为 http:// 或 https:// 地址，且不能包含用户名、密码或查询参数"); return null; }
    }
    if (!Number.isInteger(concurrency) || concurrency < 1 || concurrency > 8) {
      markInvalid("setConcurrency", "同时活动任务数必须在 1–8 之间");
      return null;
    }
    if (!THREAD_OPTIONS.includes(chunkThreads)) {
      markInvalid("setChunkThreads", "分块线程数仅支持 1 / 2 / 4 / 8 / 16 / 32");
      return null;
    }
    return {
      directory: directory, hfMirror: hfMirror, platforms: platforms, priority: priority,
      comfyRoot: comfyRoot, comfyPython: comfyPython, autoDeps: autoDeps,
      gitProxyEnabled: gitProxyEnabled, gitProxy: gitProxyEnabled ? gitProxy : (gitProxy || "http://127.0.0.1:7890"),
      concurrency: concurrency, chunkThreads: chunkThreads
    };
  }

  function handleSave() {
    const values = collectAndValidate();
    if (!values) return;
    applySettings(values);
    fillForm();
    syncDependents();
    AC.ui.toast("设置已保存并应用", "success");
  }

  // ---------- credentials ----------
  function savedCred(key) { return (settings().credentials[key] || "").trim(); }
  function syncCredDraftFromInputs() {
    CRED_KEYS.forEach((key) => {
      const el = $(CRED_META[key].input);
      credDraft[key] = el ? el.value.trim() : "";
    });
  }
  function handleCredInput(key) {
    if (credBusy) return;
    const el = $(CRED_META[key].input);
    const value = el ? el.value.trim() : "";
    credDraft[key] = value;
    if (value === savedCred(key)) {
      uiStatus[key] = settings().credStatus[key] || "none";
      if (uiStatus[key] === "invalid") uiStatus[key] = savedCred(key) ? "invalid" : "none";
    } else {
      uiStatus[key] = "modified";
    }
    const row = el ? el.closest(".cred-row") : null;
    if (row) row.classList.remove("invalid");
    renderCredStatus();
  }

  async function saveCredentials() {
    if (credBusy) return;
    syncCredDraftFromInputs();
    const pending = [];
    const cleared = [];
    let unchanged = 0;
    CRED_KEYS.forEach((key) => {
      const value = credDraft[key];
      if (!value) {
        if (savedCred(key)) cleared.push(key);
        settings().credentials[key] = "";
        settings().credStatus[key] = "none";
        uiStatus[key] = "none";
      } else if (value === savedCred(key) && settings().credStatus[key] === "valid") {
        unchanged += 1;
      } else {
        pending.push(key);
        uiStatus[key] = "verifying";
      }
    });
    renderCredStatus();
    if (!pending.length) {
      const parts = [];
      if (cleared.length) parts.push("已清除 " + cleared.length + " 项凭据");
      if (unchanged) parts.push(unchanged + " 项凭据未变化");
      AC.ui.toast(parts.join("，") || "没有需要保存的凭据", cleared.length ? "info" : "info");
      syncCredDraftFromInputs();
      return;
    }
    credBusy = true;
    renderCredStatus();
    try {
      await Promise.all(pending.map(async (key) => {
        await sleep(620 + Math.random() * 320);
        const value = credDraft[key];
        const valid = CRED_META[key].validate(value);
        if (valid) {
          settings().credentials[key] = value;
          settings().credStatus[key] = "valid";
          uiStatus[key] = "valid";
        } else {
          if (!savedCred(key)) settings().credStatus[key] = "none";
          uiStatus[key] = "invalid";
        }
        renderCredStatus();
        const el = $(CRED_META[key].input);
        const row = el ? el.closest(".cred-row") : null;
        if (row) row.classList.toggle("invalid", !valid);
      }));
    } finally {
      credBusy = false;
    }
    const invalidKeys = pending.filter((k) => uiStatus[k] === "invalid");
    const validKeys = pending.filter((k) => uiStatus[k] === "valid");
    if (invalidKeys.length) {
      const hints = invalidKeys.map((k) => CRED_META[k].label + "（" + CRED_META[k].hint + "）").join("；");
      AC.ui.toast("凭据校验未通过：" + hints, "error");
    }
    if (validKeys.length) {
      AC.ui.toast("凭据已通过校验并经 DPAPI 加密保存（" + validKeys.length + " 项）", "success");
    }
    renderCredStatus();
  }

  async function reverifyCredentials() {
    if (credBusy) return;
    syncCredDraftFromInputs();
    const keys = CRED_KEYS.filter((k) => Boolean(savedCred(k)));
    if (!keys.length) { AC.ui.toast("没有已保存的凭据可验证", "info"); return; }
    credBusy = true;
    keys.forEach((k) => { uiStatus[k] = "verifying"; });
    renderCredStatus();
    try {
      await Promise.all(keys.map(async (key) => {
        await sleep(650 + Math.random() * 350);
        const valid = CRED_META[key].validate(savedCred(key));
        settings().credStatus[key] = valid ? "valid" : "invalid";
        if (credDraft[key] === savedCred(key)) uiStatus[key] = valid ? "valid" : "invalid";
        renderCredStatus();
      }));
    } finally {
      credBusy = false;
    }
    const bad = keys.filter((k) => settings().credStatus[k] === "invalid");
    AC.ui.toast(bad.length ? "重新验证完成：" + bad.length + " 项凭据无效" : "重新验证完成：全部凭据有效", bad.length ? "warn" : "success");
    renderCredStatus();
  }

  // ---------- modals ----------
  function pickPath(title, hint, options, onPick) {
    const body = "<p>" + esc(hint) + "</p>" + options.map((opt, idx) =>
      '<label class="modal-option"><input type="radio" name="pickPath" value="' + esc(opt) + '"' + (idx === 0 ? " checked" : "") + ' /><span>' + esc(opt) + '</span></label>'
    ).join("") + '<p class="field-hint" style="margin-top:10px">仅用于界面模拟，不会真正调用系统文件对话框。</p>';
    AC.ui.openModal({
      title: title,
      body: body,
      actions: [
        { label: "取消", kind: "ghost" },
        {
          label: "使用此路径", kind: "primary",
          onClick: (root) => {
            const sel = root.querySelector('input[name="pickPath"]:checked');
            if (!sel) return;
            onPick(sel.value);
            AC.ui.toast("已选择：" + sel.value + "（模拟）", "info");
          }
        }
      ]
    });
  }

  function showRecentLog() {
    AC.ui.openModal({
      title: "最近日志",
      wide: true,
      body: '<p>来自 <code>%LOCALAPPDATA%\\AICraft\\logs\\aicraft.log</code> 的最近 18 条记录（模拟数据）。</p><pre class="log-modal-pre">' + esc(LOG_SAMPLE) + "</pre>",
      actions: [
        { label: "打开日志目录", kind: "ghost", onClick: () => { AC.ui.toast("已在资源管理器中打开日志目录（模拟）", "info"); return false; } },
        { label: "关闭", kind: "primary" }
      ]
    });
  }

  function clearCredUi() {
    credDraft = { hf: "", ms: "", civitai: "" };
    uiStatus = { hf: "none", ms: "none", civitai: "none" };
    credBusy = false;
  }

  function restoreDefaults(themeToo) {
    const def = AC.data.createDefaultSettings();
    S.settings = def;
    clearCredUi();
    clearInvalid();
    if (themeToo) AC.setTheme("dark");
    fillForm();
    syncDependents();
    if (themeToo) AC.models.render();
  }

  function init() {
    populateSelects();

    const save = $("settingsSave");
    if (save) save.addEventListener("click", handleSave);

    $$("#page-settings input, #page-settings select").forEach((el) => {
      el.addEventListener("input", () => el.classList.remove("invalid"));
      el.addEventListener("change", () => el.classList.remove("invalid"));
    });

    const gitToggle = $("setGitProxy");
    if (gitToggle) {
      gitToggle.addEventListener("change", () => {
        const field = $("gitProxyField");
        if (field) field.style.display = gitToggle.checked ? "" : "none";
        if (gitToggle.checked) {
          const input = $("setGitProxyUrl");
          if (input && !input.value.trim()) input.value = "http://127.0.0.1:7890";
        }
      });
    }

    const autoDeps = $("setAutoDeps");
    if (autoDeps) {
      autoDeps.addEventListener("change", () => {
        if (autoDeps.checked) {
          const py = $("setComfyPython");
          if (py && !py.value.trim()) {
            py.classList.add("invalid");
            py.focus();
            AC.ui.toast("开启自动安装依赖前，请先填写 ComfyUI Python 路径", "warn");
          }
        }
      });
    }

    const mirror = $("setHfMirror");
    if (mirror) {
      mirror.addEventListener("change", () => {
        AC.ui.toast(mirror.value === "mirror" ? "下载源已切换为 hf-mirror.com（保存后生效）" : "下载源已切换为 Hugging Face 官方站点（保存后生效）", "info");
      });
    }

    // directory pickers
    const browseDir = $("setBrowseDir");
    if (browseDir) browseDir.addEventListener("click", () => pickPath("选择默认保存目录", "请选择模型文件的默认保存目录：", ["D:\\Models", "E:\\AI\\Models", "C:\\Users\\Public\\Documents\\Models"], (p) => { $("setDirectory").value = p; $("setDirectory").classList.remove("invalid"); }));
    const browseRoot = $("setBrowseRoot");
    if (browseRoot) browseRoot.addEventListener("click", () => pickPath("选择 ComfyUI 根目录", "请选择 ComfyUI 的安装根目录：", ["D:\\ComfyUI", "E:\\ComfyUI", "C:\\ComfyUI"], (p) => { $("setComfyRoot").value = p; $("setComfyRoot").classList.remove("invalid"); }));
    const browsePython = $("setBrowsePython");
    if (browsePython) browsePython.addEventListener("click", () => pickPath("选择 ComfyUI Python", "请选择用于安装插件依赖的 Python 可执行文件：", ["D:\\ComfyUI\\python_embeded\\python.exe", "D:\\ComfyUI\\.venv\\Scripts\\python.exe", "C:\\Python311\\python.exe"], (p) => { $("setComfyPython").value = p; $("setComfyPython").classList.remove("invalid"); }));

    // credentials
    CRED_KEYS.forEach((key) => {
      const el = $(CRED_META[key].input);
      if (el) el.addEventListener("input", () => handleCredInput(key));
    });
    $$(".toggle-vis[data-vis]").forEach((btn) => {
      btn.addEventListener("click", () => {
        const input = $(btn.dataset.vis);
        if (!input) return;
        input.type = input.type === "password" ? "text" : "password";
        btn.classList.toggle("active", input.type === "text");
        btn.title = input.type === "text" ? "隐藏" : "显示";
      });
    });
    const credSave = $("credSaveBtn");
    if (credSave) credSave.addEventListener("click", saveCredentials);
    const credVerify = $("credVerifyBtn");
    if (credVerify) credVerify.addEventListener("click", reverifyCredentials);

    // theme
    const themeBox = $("themeOptions");
    if (themeBox) {
      themeBox.addEventListener("click", (e) => {
        const btn = e.target instanceof Element ? e.target.closest(".theme-option[data-theme-choice]") : null;
        if (!btn) return;
        const choice = btn.dataset.themeChoice;
        if (S.theme === choice) return;
        AC.setTheme(choice);
        AC.ui.toast("已切换为" + (choice === "light" ? "亮色" : "暗色") + "主题", "info");
      });
    }

    // log actions
    const openLog = $("openLogDirBtn");
    if (openLog) openLog.addEventListener("click", () => AC.ui.toast("已在资源管理器中打开 %LOCALAPPDATA%\\AICraft\\logs（模拟）", "info"));
    const viewLog = $("viewRecentLogBtn");
    if (viewLog) viewLog.addEventListener("click", showRecentLog);

    // reset defaults
    const resetBtn = $("settingsReset");
    if (resetBtn) resetBtn.addEventListener("click", () => {
      AC.ui.confirmModal({
        title: "恢复默认设置",
        body: "<p>将把所有设置恢复为默认值：</p><p>保存目录 <code>D:\\Models</code>、启用全部搜索平台、ComfyUI 根目录 <code>D:\\ComfyUI</code>、并发 3、分块线程 4，并<strong>清除已保存的访问凭据</strong>。</p><p>下载任务与已安装插件不会受到影响。</p>",
        confirmLabel: "恢复默认", cancelLabel: "取消", danger: true,
        onConfirm: () => {
          restoreDefaults(false);
          AC.ui.toast("已恢复默认设置", "success");
        }
      });
    });

    // reset demo
    const resetDemo = $("resetDemoBtn");
    if (resetDemo) resetDemo.addEventListener("click", () => {
      AC.ui.confirmModal({
        title: "重置演示数据",
        body: "<p>将重置本模拟界面中的全部演示数据：</p><p>设置与凭据、模型解析结果、下载任务、已安装插件、插件日志，并把主题恢复为暗色。</p><p>当前已打开页面上的未保存修改也会丢失。</p>",
        confirmLabel: "重置演示数据", cancelLabel: "取消", danger: true,
        onConfirm: () => {
          restoreDefaults(true);
          AC.models.resetDemo();
          AC.downloads.resetDemo();
          AC.plugins.resetDemo();
          AC.setPage("models");
          AC.ui.toast("演示数据已重置", "success");
        }
      });
    });
  }

  function render() {
    fillForm();
  }

  AC.settings = {
    init: init,
    render: render,
    showRecentLog: showRecentLog,
    resetDemo: function () {
      restoreDefaults(true);
      fillForm();
    }
  };
})();