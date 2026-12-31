(function () {
  "use strict";

  const $ = (sel, root = document) => root.querySelector(sel);
  const $$ = (sel, root = document) => Array.from(root.querySelectorAll(sel));

  const escapeMap = { "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" };
  function esc(value) {
    return String(value == null ? "" : value).replace(/[&<>"']/g, (ch) => escapeMap[ch]);
  }
  function icon(name, cls) {
    return '<svg class="icon' + (cls ? " " + cls : "") + '"><use href="#i-' + name + '"/></svg>';
  }

  const KB = 1024;
  const MB = KB * 1024;
  const GB = MB * 1024;

  function fmtBytes(bytes) {
    if (bytes == null || Number.isNaN(bytes)) return "—";
    if (bytes >= GB) return (bytes / GB).toFixed(bytes / GB >= 10 ? 1 : 2) + " GB";
    if (bytes >= MB) return (bytes / MB).toFixed(bytes / MB >= 10 ? 0 : 1) + " MB";
    if (bytes >= KB) return Math.round(bytes / KB) + " KB";
    return Math.round(bytes) + " B";
  }
  function fmtTotal(bytes) {
    if (bytes >= GB) return (bytes / GB).toFixed(1) + " GB";
    if (bytes >= MB) return (bytes / MB).toFixed(1) + " MB";
    return fmtBytes(bytes);
  }
  function fmtSpeed(bytesPerSec) {
    if (!bytesPerSec) return "0 MB/s";
    const mb = bytesPerSec / MB;
    return (mb >= 10 ? mb.toFixed(1) : mb.toFixed(2)) + " MB/s";
  }
  function fmtEta(seconds) {
    if (!Number.isFinite(seconds) || seconds <= 0) return "--:--:--";
    const s = Math.round(seconds);
    const h = String(Math.floor(s / 3600)).padStart(2, "0");
    const m = String(Math.floor((s % 3600) / 60)).padStart(2, "0");
    const sec = String(s % 60).padStart(2, "0");
    return h + ":" + m + ":" + sec;
  }
  function fmtDate(ts) {
    const d = new Date(ts);
    const p = (n) => String(n).padStart(2, "0");
    return d.getFullYear() + "-" + p(d.getMonth() + 1) + "-" + p(d.getDate()) + " " + p(d.getHours()) + ":" + p(d.getMinutes());
  }
  function uid(prefix) {
    return (prefix || "id") + "-" + Math.random().toString(36).slice(2, 9);
  }
  function sleep(ms) {
    return new Promise((resolve) => setTimeout(resolve, ms));
  }

  const PLATFORM_LABEL = { hf: "Hugging Face", ms: "魔塔", civitai: "Civitai", direct: "通用直链" };

  const DOWNLOAD_STATE_LABEL = {
    queued: "等待中",
    downloading: "下载中",
    paused: "已暂停",
    completed: "已完成",
    failed: "失败",
    interrupted: "已中断",
    canceled: "已取消"
  };

  function createDefaultSettings() {
    return {
      directory: "D:\\Models",
      hfMirror: false,
      platforms: { hf: true, ms: true, civitai: true },
      priority: "hf",
      comfyRoot: "D:\\ComfyUI",
      comfyPython: "D:\\ComfyUI\\python_embeded\\python.exe",
      autoDeps: false,
      gitProxyEnabled: false,
      gitProxy: "http://127.0.0.1:7890",
      concurrency: 3,
      chunkThreads: 4,
      credentials: { hf: "", ms: "", civitai: "" },
      credStatus: { hf: "none", ms: "none", civitai: "none" }
    };
  }

  function createTasks() {
    const t = (over) => Object.assign({
      received: 0, speed: 0, error: "", sha256: "", chunkThreads: 4, addedAt: Date.now()
    }, over);
    return [
      t({
        id: "task-flux", name: "flux1-dev.safetensors", repo: "black-forest-labs/FLUX.1-dev",
        platform: "hf", url: "https://huggingface.co/black-forest-labs/FLUX.1-dev/resolve/main/flux1-dev.safetensors",
        target: "D:\\Models\\flux1-dev.safetensors", state: "downloading",
        received: 14.2 * GB, total: 23.8 * GB, speed: 42.6 * MB
      }),
      t({
        id: "task-qwen-gguf", name: "qwen2.5-vl-7b-instruct-q4_k_m.gguf", repo: "Qwen/Qwen2.5-VL-7B-Instruct-GGUF",
        platform: "hf", url: "https://huggingface.co/Qwen/Qwen2.5-VL-7B-Instruct-GGUF/resolve/main/qwen2.5-vl-7b-instruct-q4_k_m.gguf",
        target: "D:\\Models\\qwen2.5-vl-7b-instruct-q4_k_m.gguf", state: "queued",
        received: 0, total: 4.7 * GB
      }),
      t({
        id: "task-dreamshaper", name: "dreamshaperXL_v21TurboDPMSDE.safetensors", repo: "Lykon/dreamshaper-xl-v2-turbo",
        platform: "civitai", url: "https://civitai.com/api/download/models/310000",
        target: "D:\\Models\\dreamshaperXL_v21TurboDPMSDE.safetensors", state: "queued",
        received: 0, total: 6.46 * GB
      }),
      t({
        id: "task-sdxl-base", name: "sd_xl_base_1.0.safetensors", repo: "stabilityai/stable-diffusion-xl-base-1.0",
        platform: "hf", url: "https://huggingface.co/stabilityai/stable-diffusion-xl-base-1.0/resolve/main/sd_xl_base_1.0.safetensors",
        target: "D:\\Models\\sd_xl_base_1.0.safetensors", state: "paused",
        received: 3.1 * GB, total: 6.94 * GB
      }),
      t({
        id: "task-vae", name: "vae-ft-mse-840000-ema-pruned.safetensors", repo: "stabilityai/sd-vae-ft-mse",
        platform: "hf", url: "https://huggingface.co/stabilityai/sd-vae-ft-mse/resolve/main/vae-ft-mse-840000-ema-pruned.safetensors",
        target: "D:\\Models\\vae-ft-mse-840000-ema-pruned.safetensors", state: "completed",
        received: 334 * MB, total: 334 * MB
      }),
      t({
        id: "task-controlnet", name: "control_v11p_sd15_openpose.pth", repo: "lllyasviel/ControlNet-v1-1",
        platform: "hf", url: "https://huggingface.co/lllyasviel/ControlNet-v1-1/resolve/main/control_v11p_sd15_openpose.pth",
        target: "D:\\Models\\control_v11p_sd15_openpose.pth", state: "failed",
        received: 712 * MB, total: 1.45 * GB, error: "HTTP 403：请检查访问令牌权限"
      }),
      t({
        id: "task-text-encoder", name: "text_encoder_old.safetensors", repo: "Qwen/Qwen2.5-VL-7B-Instruct",
        platform: "hf", url: "https://huggingface.co/Qwen/Qwen2.5-VL-7B-Instruct/resolve/main/text_encoder/model.safetensors",
        target: "D:\\Models\\text_encoder_old.safetensors", state: "interrupted",
        received: 820 * MB, total: 1.2 * GB, error: "上次退出时未完成，点击继续可断点续传"
      })
    ];
  }

  const state = {
    page: "models",
    theme: "dark",
    settings: createDefaultSettings(),
    downloads: {
      tasks: createTasks(),
      filter: "all",
      search: "",
      view: "table",
      sort: { key: null, dir: 1 },
      selected: new Set()
    }
  };

  // ---------- Toast ----------
  const TOAST_ICON = { info: "bell", success: "check", warn: "bell", error: "x" };
  function toast(message, type, timeout) {
    const stack = $("#toastStack");
    if (!stack) return;
    const el = document.createElement("div");
    el.className = "toast " + (type || "info");
    el.innerHTML = icon(TOAST_ICON[type] || "bell") + "<span>" + esc(message) + "</span>";
    stack.appendChild(el);
    const ms = timeout == null ? 3200 : timeout;
    setTimeout(() => {
      el.classList.add("leaving");
      setTimeout(() => el.remove(), 220);
    }, ms);
  }

  // ---------- Modal ----------
  let modalActions = [];
  function openModal(opts) {
    const backdrop = $("#modalBackdrop");
    const modal = $(".modal", backdrop);
    $("#modalTitle").textContent = opts.title || "";
    $("#modalBody").innerHTML = opts.body || "";
    const foot = $("#modalFoot");
    foot.innerHTML = "";
    modalActions = [];
    const actions = opts.actions || [{ label: "关闭", kind: "ghost" }];
    actions.forEach((action, index) => {
      const btn = document.createElement("button");
      btn.type = "button";
      btn.className = "btn " + (action.kind || "ghost");
      btn.textContent = action.label;
      btn.addEventListener("click", () => {
        let keep = false;
        if (action.onClick) keep = action.onClick(backdrop) === false;
        if (!keep && action.keepOpen !== true) closeModal();
      });
      foot.appendChild(btn);
      modalActions[index] = action;
    });
    modal.classList.toggle("wide", Boolean(opts.wide));
    backdrop.hidden = false;
    if (typeof opts.onMount === "function") opts.onMount(backdrop);
    const focusable = modal.querySelector("input, button, select, textarea");
    if (focusable) focusable.focus();
  }
  function closeModal() {
    const backdrop = $("#modalBackdrop");
    if (backdrop) backdrop.hidden = true;
    modalActions = [];
  }
  function confirmModal(opts) {
    openModal({
      title: opts.title,
      body: opts.body,
      wide: opts.wide,
      actions: [
        { label: opts.cancelLabel || "取消", kind: "ghost" },
        { label: opts.confirmLabel || "确定", kind: opts.danger ? "danger-solid" : "primary", onClick: opts.onConfirm }
      ]
    });
  }

  function setTheme(theme) {
    state.theme = theme === "light" ? "light" : "dark";
    document.documentElement.dataset.theme = state.theme;
    $$("#themeOptions .theme-option").forEach((btn) => {
      btn.classList.toggle("active", btn.dataset.themeChoice === state.theme);
    });
  }

  function setPage(page) {
    state.page = page;
    $$(".page").forEach((el) => el.classList.toggle("active", el.dataset.page === page));
    $$(".nav-item").forEach((el) => el.classList.toggle("active", el.dataset.nav === page));
    if (page === "models" && AC.models) AC.models.render();
    if (page === "downloads" && AC.downloads) AC.downloads.render();
    if (page === "plugins" && AC.plugins) AC.plugins.render();
    if (page === "settings" && AC.settings) AC.settings.render();
    const scroller = $("#page-" + page + " .page-body");
    if (scroller) scroller.scrollTop = 0;
    updateStatus();
  }

  function updateStatus() {
    const dl = state.downloads.tasks;
    const downloading = dl.filter((t) => t.state === "downloading").length;
    const queued = dl.filter((t) => t.state === "queued").length;
    const active = downloading + queued;
    const badge = $("#navDownloadBadge");
    badge.textContent = String(active);
    badge.classList.toggle("zero", active === 0);
    const queue = $("#statusQueue");
    queue.textContent = active === 0
      ? "下载队列空闲"
      : "下载队列 " + downloading + " 进行中" + (queued ? " · " + queued + " 等待中" : "");
    const pluginBusy = AC.plugins && AC.plugins.isRunning ? AC.plugins.isRunning() : false;
    const dot = $("#statusDot");
    dot.className = "dot " + (pluginBusy ? "busy" : "ok");
    $("#statusReady").textContent = pluginBusy ? "插件任务进行中" : "就绪";
    const statusPlugin = $("#statusPlugin");
    statusPlugin.hidden = !pluginBusy;
    const installedCount = AC.plugins && AC.plugins.installedCount ? AC.plugins.installedCount() : 0;
    const pb = $("#navPluginBadge");
    pb.textContent = String(installedCount);
    pb.classList.toggle("zero", installedCount === 0);
    const hint = $("#pluginRootHint");
    if (hint) {
      const root = state.settings.comfyRoot || "D:\\ComfyUI";
      hint.textContent = root.replace(/[\\/]+$/, "") + "\\custom_nodes";
    }
    const saveDir = $("#modelSaveDir");
    if (saveDir) saveDir.textContent = state.settings.directory || "%USERPROFILE%\\Downloads";
    const net = $("#statusNetwork");
    if (net) net.textContent = "网络：" + (state.settings.gitProxyEnabled ? "系统代理 + Git 代理" : "系统代理");
  }

  window.AC = {
    state: state,
    data: {
      PLATFORM_LABEL: PLATFORM_LABEL,
      DOWNLOAD_STATE_LABEL: DOWNLOAD_STATE_LABEL,
      createDefaultSettings: createDefaultSettings,
      createTasks: createTasks
    },
    util: {
      $: $, $$: $$, esc: esc, icon: icon, fmtBytes: fmtBytes, fmtTotal: fmtTotal,
      fmtSpeed: fmtSpeed, fmtEta: fmtEta, fmtDate: fmtDate, uid: uid, sleep: sleep,
      KB: KB, MB: MB, GB: GB
    },
    ui: {
      toast: toast, openModal: openModal, closeModal: closeModal, confirmModal: confirmModal
    },
    setTheme: setTheme,
    setPage: setPage,
    updateStatus: updateStatus
  };
})();