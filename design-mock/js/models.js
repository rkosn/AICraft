(function () {
  "use strict";
  const { esc, icon, fmtBytes, fmtTotal, uid, GB, MB, KB } = AC.util;
  const S = AC.state;

  const KW_FILES = [
    { id: "kw-1", name: "Qwen2.5-VL-7B-Instruct-Q4_K_M.gguf", repo: "Qwen/Qwen2.5-VL-7B-Instruct-GGUF", platform: "hf", path: "Qwen2.5-VL-7B-Instruct-Q4_K_M.gguf", size: 4.68 * GB, downloads: 186400, tags: "qwen 千问 通义 视觉 多模态 vl gguf" },
    { id: "kw-2", name: "qwen2.5-vl-7b-instruct-q8_0.gguf", repo: "Qwen/Qwen2.5-VL-7B-Instruct-GGUF", platform: "hf", path: "qwen2.5-vl-7b-instruct-q8_0.gguf", size: 8.14 * GB, downloads: 92300, tags: "qwen 千问 通义 视觉 多模态 vl gguf" },
    { id: "kw-3", name: "model-00001-of-00004.safetensors", repo: "Qwen/Qwen2.5-VL-7B-Instruct", platform: "hf", path: "model-00001-of-00004.safetensors", size: 3.8 * GB, downloads: 241000, tags: "qwen 千问 通义 视觉 多模态 vl safetensors" },
    { id: "kw-4", name: "model-00002-of-00004.safetensors", repo: "Qwen/Qwen2.5-VL-7B-Instruct", platform: "hf", path: "model-00002-of-00004.safetensors", size: 3.8 * GB, downloads: 241000, tags: "qwen 千问 通义 视觉 多模态 vl safetensors" },
    { id: "kw-5", name: "Qwen2.5-7B-Instruct-Q4_K_M.gguf", repo: "Qwen/Qwen2.5-7B-Instruct-GGUF", platform: "ms", path: "Qwen2.5-7B-Instruct-Q4_K_M.gguf", size: 4.68 * GB, downloads: 152800, tags: "qwen 千问 通义 文本 instruct gguf" },
    { id: "kw-6", name: "qwen_image_bf16.safetensors", repo: "Qwen/Qwen-Image", platform: "ms", path: "qwen_image_bf16.safetensors", size: 20.4 * GB, downloads: 88600, tags: "qwen 千问 通义 图像 生图 image safetensors" },
    { id: "kw-7", name: "Qwen2.5-Coder-7B-Instruct-Q5_K_M.gguf", repo: "Qwen/Qwen2.5-Coder-7B-Instruct-GGUF", platform: "hf", path: "qwen2.5-coder-7b-instruct-q5_k_m.gguf", size: 5.44 * GB, downloads: 61200, tags: "qwen 千问 通义 coder 代码 coding gguf" },
    { id: "kw-8", name: "qwen3-8b-q4_k_m.gguf", repo: "unsloth/Qwen3-8B-GGUF", platform: "civitai", path: "Qwen3-8B-Q4_K_M.gguf", size: 5.03 * GB, downloads: 44300, tags: "qwen 千问 通义 qwen3 gguf" },
    { id: "kw-9", name: "flux1-dev.safetensors", repo: "black-forest-labs/FLUX.1-dev", platform: "hf", path: "flux1-dev.safetensors", size: 23.8 * GB, downloads: 328000, tags: "flux 图像 生图 dev safetensors" },
    { id: "kw-10", name: "flux1-schnell.safetensors", repo: "black-forest-labs/FLUX.1-schnell", platform: "hf", path: "flux1-schnell.safetensors", size: 23.8 * GB, downloads: 214000, tags: "flux 图像 生图 schnell safetensors" },
    { id: "kw-11", name: "flux-fill-dev.safetensors", repo: "black-forest-labs/FLUX.1-Fill-dev", platform: "hf", path: "flux-fill-dev.safetensors", size: 23.8 * GB, downloads: 76400, tags: "flux 图像 修补 fill safetensors" },
    { id: "kw-12", name: "FLUX.1-dev-LoRA-add-details.safetensors", repo: "XLabs-AI/flux-lora-collection", platform: "civitai", path: "FLUX.1-dev-LoRA-add-details.safetensors", size: 172 * MB, downloads: 39800, tags: "flux 图像 lora 细节 safetensors" },
    { id: "kw-13", name: "sd_xl_base_1.0.safetensors", repo: "stabilityai/stable-diffusion-xl-base-1.0", platform: "hf", path: "sd_xl_base_1.0.safetensors", size: 6.94 * GB, downloads: 512000, tags: "sdxl sd xl 图像 生图 base safetensors" },
    { id: "kw-14", name: "sd_xl_refiner_1.0.safetensors", repo: "stabilityai/stable-diffusion-xl-refiner-1.0", platform: "hf", path: "sd_xl_refiner_1.0.safetensors", size: 6.08 * GB, downloads: 268000, tags: "sdxl sd xl 图像 生图 refiner safetensors" },
    { id: "kw-15", name: "dreamshaperXL_v21TurboDPMSDE.safetensors", repo: "Lykon/dreamshaper-xl-v2-turbo", platform: "civitai", path: "dreamshaperXL_v21TurboDPMSDE.safetensors", size: 6.46 * GB, downloads: 142000, tags: "sdxl dreamshaper dream 图像 生图 safetensors" },
    { id: "kw-16", name: "juggernautXL_v9Rundiffusion.safetensors", repo: "RunDiffusion/Juggernaut-XL-v9", platform: "civitai", path: "juggernautXL_v9Rundiffusion.safetensors", size: 7.11 * GB, downloads: 119000, tags: "sdxl juggernaut 图像 生图 safetensors" }
  ];

  const QWEN = {
    key: "qwen", name: "Qwen/Qwen2.5-VL-7B-Instruct", platform: "hf", revision: "main",
    meta: "7B · 许可证 Apache-2.0 · 18 个文件",
    files: [
      { id: "qwen-1", name: "model-00001-of-00004.safetensors", path: "model-00001-of-00004.safetensors", format: "safetensors", size: 3.8 * GB, precision: "bf16", weight: true, recommended: true },
      { id: "qwen-2", name: "model-00002-of-00004.safetensors", path: "model-00002-of-00004.safetensors", format: "safetensors", size: 3.8 * GB, precision: "bf16", weight: true, recommended: true },
      { id: "qwen-3", name: "model-00003-of-00004.safetensors", path: "model-00003-of-00004.safetensors", format: "safetensors", size: 3.8 * GB, precision: "bf16", weight: true, recommended: true },
      { id: "qwen-4", name: "model-00004-of-00004.safetensors", path: "model-00004-of-00004.safetensors", format: "safetensors", size: 1.2 * GB, precision: "bf16", weight: true, recommended: true },
      { id: "qwen-5", name: "model.safetensors.index.json", path: "model.safetensors.index.json", format: "json", size: 18 * KB, precision: "—", weight: false, recommended: false },
      { id: "qwen-6", name: "tokenizer.json", path: "tokenizer.json", format: "json", size: 7 * MB, precision: "—", weight: false, recommended: false }
    ],
    extraTree: [
      { path: "text_encoder/model.safetensors", size: 1.2 * GB, weight: true, format: "safetensors" },
      { path: "vae/diffusion_pytorch_model.safetensors", size: 168 * MB, weight: true, format: "safetensors" },
      { path: "config.json", size: 2 * KB, weight: false, format: "json" },
      { path: "README.md", size: 24 * KB, weight: false, format: "md" }
    ],
    defaultSelected: ["qwen-1", "qwen-2", "qwen-3"]
  };

  const FLUX = {
    key: "flux", name: "black-forest-labs/FLUX.1-dev", platform: "hf", revision: "main",
    meta: "12B · 许可证 FLUX.1-dev · 9 个文件",
    files: [
      { id: "flux-1", name: "flux1-dev.safetensors", path: "flux1-dev.safetensors", format: "safetensors", size: 23.8 * GB, precision: "bf16", weight: true, recommended: true },
      { id: "flux-2", name: "ae.safetensors", path: "ae.safetensors", format: "safetensors", size: 335 * MB, precision: "fp32", weight: true, recommended: true },
      { id: "flux-3", name: "text_encoder/model.safetensors", path: "text_encoder/model.safetensors", format: "safetensors", size: 9.2 * GB, precision: "bf16", weight: true, recommended: true },
      { id: "flux-4", name: "text_encoder_2/model.safetensors", path: "text_encoder_2/model.safetensors", format: "safetensors", size: 6.9 * GB, precision: "bf16", weight: true, recommended: true },
      { id: "flux-5", name: "vae/diffusion_pytorch_model.safetensors", path: "vae/diffusion_pytorch_model.safetensors", format: "safetensors", size: 168 * MB, precision: "fp32", weight: true, recommended: false },
      { id: "flux-6", name: "model_index.json", path: "model_index.json", format: "json", size: 1 * KB, precision: "—", weight: false, recommended: false },
      { id: "flux-7", name: "README.md", path: "README.md", format: "md", size: 18 * KB, precision: "—", weight: false, recommended: false }
    ],
    extraTree: [
      { path: "scheduler/scheduler_config.json", size: 3 * KB, weight: false, format: "json" },
      { path: "tokenizer/vocab.json", size: 840 * KB, weight: false, format: "json" }
    ],
    defaultSelected: ["flux-1", "flux-2", "flux-3"]
  };

  const SDXL = {
    key: "sdxl", name: "stabilityai/stable-diffusion-xl-base-1.0", platform: "hf", revision: "main",
    meta: "SDXL 1.0 · 许可证 CreativeML OpenRAIL++-M · 7 个文件",
    files: [
      { id: "sdxl-1", name: "sd_xl_base_1.0.safetensors", path: "sd_xl_base_1.0.safetensors", format: "safetensors", size: 6.94 * GB, precision: "fp16", weight: true, recommended: true },
      { id: "sdxl-2", name: "sd_xl_base_1.0_0.9vae.safetensors", path: "sd_xl_base_1.0_0.9vae.safetensors", format: "safetensors", size: 6.94 * GB, precision: "fp16", weight: true, recommended: false },
      { id: "sdxl-3", name: "sd_xl_offset_example-lora_1.0.safetensors", path: "sd_xl_offset_example-lora_1.0.safetensors", format: "safetensors", size: 50 * MB, precision: "fp16", weight: true, recommended: false },
      { id: "sdxl-4", name: "sd_xl_base_1.0.safetensors.index.json", path: "sd_xl_base_1.0.safetensors.index.json", format: "json", size: 21 * KB, precision: "—", weight: false, recommended: false },
      { id: "sdxl-5", name: "README.md", path: "README.md", format: "md", size: 16 * KB, precision: "—", weight: false, recommended: false }
    ],
    extraTree: [
      { path: "unet/diffusion_pytorch_model.safetensors", size: 5.14 * GB, weight: true, format: "safetensors" },
      { path: "vae/diffusion_pytorch_model.safetensors", size: 335 * MB, weight: true, format: "safetensors" },
      { path: "model_index.json", size: 2 * KB, weight: false, format: "json" }
    ],
    defaultSelected: ["sdxl-1"]
  };

  const DREAM = {
    key: "dream", name: "Lykon/dreamshaper-xl-v2-turbo", platform: "civitai", revision: "v2.0",
    meta: "SDXL · 许可证 CreativeML OpenRAIL++-M · 4 个文件",
    files: [
      { id: "dream-1", name: "dreamshaperXL_v21TurboDPMSDE.safetensors", path: "dreamshaperXL_v21TurboDPMSDE.safetensors", format: "safetensors", size: 6.46 * GB, precision: "fp16", weight: true, recommended: true },
      { id: "dream-2", name: "dreamshaperXL_v21TurboDPMSDE_bf16.safetensors", path: "dreamshaperXL_v21TurboDPMSDE_bf16.safetensors", format: "safetensors", size: 6.46 * GB, precision: "bf16", weight: true, recommended: false },
      { id: "dream-3", name: "model-metadata.json", path: "model-metadata.json", format: "json", size: 6 * KB, precision: "—", weight: false, recommended: false }
    ],
    extraTree: [],
    defaultSelected: ["dream-1"]
  };

  const MODELSC_7B = {
    key: "ms7b", name: "Qwen/Qwen2.5-7B-Instruct", platform: "ms", revision: "master",
    meta: "7.6B · 许可证 Apache-2.0 · 12 个文件",
    files: [
      { id: "ms-1", name: "model-00001-of-00004.safetensors", path: "model-00001-of-00004.safetensors", format: "safetensors", size: 3.86 * GB, precision: "bf16", weight: true, recommended: true },
      { id: "ms-2", name: "model-00002-of-00004.safetensors", path: "model-00002-of-00004.safetensors", format: "safetensors", size: 3.86 * GB, precision: "bf16", weight: true, recommended: true },
      { id: "ms-3", name: "model-00003-of-00004.safetensors", path: "model-00003-of-00004.safetensors", format: "safetensors", size: 3.86 * GB, precision: "bf16", weight: true, recommended: true },
      { id: "ms-4", name: "model-00004-of-00002.safetensors", path: "model-00004-of-00002.safetensors", format: "safetensors", size: 0.42 * GB, precision: "bf16", weight: true, recommended: true },
      { id: "ms-5", name: "model.safetensors.index.json", path: "model.safetensors.index.json", format: "json", size: 24 * KB, precision: "—", weight: false, recommended: false }
    ],
    extraTree: [
      { path: "configuration.json", size: 2 * KB, weight: false, format: "json" },
      { path: "README.md", size: 21 * KB, weight: false, format: "md" }
    ],
    defaultSelected: ["ms-1", "ms-2", "ms-3"]
  };

  function cloneRepo(repo, overrides) {
    const out = JSON.parse(JSON.stringify(repo));
    return Object.assign(out, overrides || {});
  }
  function genericRepoFromInput(raw, platform) {
    const safe = raw.replace(/[^\w.\-]+/g, "-").slice(0, 40) || "model";
    return {
      key: "generic", name: raw, platform: platform, revision: platform === "ms" ? "master" : "main",
      meta: "通用仓库 · 演示解析结果",
      files: [
        { id: "gen-1", name: "model.safetensors", path: "model.safetensors", format: "safetensors", size: 6.4 * GB, precision: "fp16", weight: true, recommended: true },
        { id: "gen-2", name: safe + ".gguf", path: safe + ".gguf", format: "gguf", size: 4.1 * GB, precision: "Q4_K_M", weight: true, recommended: false },
        { id: "gen-3", name: "config.json", path: "config.json", format: "json", size: 2 * KB, precision: "—", weight: false, recommended: false },
        { id: "gen-4", name: "README.md", path: "README.md", format: "md", size: 12 * KB, precision: "—", weight: false, recommended: false }
      ],
      extraTree: [],
      defaultSelected: ["gen-1"]
    };
  }
  function directRepoFromUrl(url) {
    let filename = "model.safetensors";
    try {
      const u = new URL(url);
      const seg = u.pathname.split("/").filter(Boolean).pop();
      if (seg) filename = decodeURIComponent(seg);
    } catch (e) { /* keep default */ }
    const ext = (filename.split(".").pop() || "bin").toLowerCase();
    const precision = ext === "gguf" ? "Q4_K_M" : "fp16";
    const total = ext === "gguf" ? 4.1 * GB : 6.4 * GB;
    const id = "direct-1";
    return {
      key: "direct", name: filename, platform: "direct", revision: "直链", meta: "通用直链 · HEAD 探测 · 单文件",
      isDirect: true,
      files: [{ id: id, name: filename, path: filename, format: ext, size: total, precision: precision, weight: true, recommended: true }],
      extraTree: [], defaultSelected: [id]
    };
  }

  function treeOf(repo) {
    if (repo._tree) return repo._tree;
    const map = {};
    const add = (f) => {
      const key = f.path || f.name;
      const prev = map[key];
      if (!prev || (f.weight && !prev.weight)) {
        map[key] = { path: key, name: key.split("/").pop(), size: f.size, weight: Boolean(f.weight), format: f.format || (key.split(".").pop() || "bin") };
      }
    };
    (repo.files || []).forEach(add);
    (repo.extraTree || []).forEach(add);
    repo._tree = Object.values(map).sort((a, b) => a.path.localeCompare(b.path));
    return repo._tree;
  }

  const ms = {
    mode: "link",
    query: "https://huggingface.co/Qwen/Qwen2.5-VL-7B-Instruct",
    linkResult: cloneRepo(QWEN),
    selection: new Set(QWEN.defaultSelected),
    selCtx: "link:qwen",
    searching: false,
    keyword: { status: "idle", results: [], lastQuery: "", completed: 0, total: 0, terms: [] },
    browse: { repo: null, currentDir: "", showAux: false }
  };

  const MODE_COPY = {
    link: {
      label: "解析链接",
      placeholder: "粘贴 Hugging Face / 魔塔 / Civitai 链接，或输入 owner/repo",
      helper: "支持 safetensors / ckpt / gguf / pt / bin 等模型文件，解析后可勾选文件加入下载队列。"
    },
    keyword: {
      label: "搜索",
      placeholder: "搜索模型名称、仓库或文件名",
      helper: "在已启用的平台中并发搜索仓库并解析文件，按关键词匹配率筛选权重文件。"
    },
    browse: {
      label: "浏览仓库",
      placeholder: "输入 owner/repo，或粘贴 Hugging Face / 魔塔 仓库链接",
      helper: "默认仅显示权重文件，可勾选“显示辅助文件”查看配置、文档等全部内容。"
    }
  };

  function enabledPlatforms() {
    const p = S.settings.platforms;
    return ["hf", "ms", "civitai"].filter((k) => p[k]);
  }
  function setMode(mode) {
    ms.mode = mode;
    syncModeUI();
    render();
  }
  function syncModeUI() {
    const copy = MODE_COPY[ms.mode];
    AC.util.$$(".mode-tab[data-mode]").forEach((btn) => btn.classList.toggle("active", btn.dataset.mode === ms.mode));
    const label = document.getElementById("modelSubmitLabel");
    const input = document.getElementById("modelQuery");
    const helper = document.getElementById("modelHelper");
    if (label) label.textContent = copy.label;
    if (helper) helper.textContent = copy.helper;
    if (input) {
      input.placeholder = copy.placeholder;
      if (document.activeElement !== input) input.value = ms.query;
    }
  }

  function resetSelection(ctx, ids) {
    ms.selCtx = ctx;
    ms.selection = new Set(ids || []);
  }
  function currentFiles() {
    if (ms.mode === "link") return ms.linkResult ? ms.linkResult.files : [];
    if (ms.mode === "keyword") return ms.keyword.results;
    if (ms.mode === "browse" && ms.browse.repo) return treeOf(ms.browse.repo).filter((f) => !f.path.includes("/"));
    return [];
  }
  function selectedItems() {
    const items = [];
    if (ms.mode === "browse" && ms.browse.repo) {
      const repo = ms.browse.repo;
      treeOf(repo).forEach((f) => {
        if (ms.selection.has(f.path)) items.push({ name: f.name, sizeBytes: f.size, platform: repo.platform, repo: repo.name, path: f.path, weight: f.weight });
      });
      return items;
    }
    currentFiles().forEach((f) => {
      if (!ms.selection.has(f.id)) return;
      if (ms.mode === "keyword") {
        items.push({ name: f.name, sizeBytes: f.size, platform: f.platform, repo: f.repo, path: f.path, weight: true, url: keywordUrl(f) });
      } else {
        items.push({ name: f.name, sizeBytes: f.size, platform: ms.linkResult.platform, repo: ms.linkResult.name, path: f.path || f.name, weight: Boolean(f.weight) });
      }
    });
    return items;
  }
  function keywordUrl(f) {
    if (f.platform === "hf") return "https://huggingface.co/" + f.repo + "/resolve/main/" + f.path;
    if (f.platform === "ms") return "https://modelscope.cn/api/v1/models/" + f.repo + "/repo?Revision=master&FilePath=" + encodeURIComponent(f.path);
    return "https://civitai.com/api/download/models/" + f.id.replace(/\D/g, "");
  }
  function enqueue(items, opts) {
    const options = opts || {};
    const dl = AC.downloads;
    if (!dl) return 0;
    const added = dl.enqueue(items.map((it) => ({
      name: it.name, sizeBytes: it.sizeBytes, platform: it.platform, repo: it.repo,
      url: it.url || "", path: it.path || it.name, chunkThreads: S.settings.chunkThreads
    })));
    if (added > 0 && options.goToDownloads) {
      AC.setPage("downloads");
    }
    return added;
  }

  function tokenize(q) {
    return String(q || "").toLowerCase().split(/[^\p{L}\p{N}]+/u).filter(Boolean);
  }
  function matchScore(f, terms) {
    if (!terms.length) return 0;
    const hay = (f.name + " " + f.repo + " " + f.path + " " + f.tags).toLowerCase();
    const hits = terms.filter((t) => hay.includes(t)).length;
    return Math.round((hits * 100) / terms.length);
  }
  async function runKeyword(query) {
    const q = String(query || "").trim();
    if (!q) { AC.ui.toast("请输入关键词", "warn"); return; }
    const platforms = enabledPlatforms();
    if (!platforms.length) { AC.ui.toast("请至少启用一个搜索平台", "error"); return; }
    const terms = tokenize(q);
    ms.keyword.status = "searching";
    ms.keyword.lastQuery = q;
    ms.keyword.results = [];
    ms.keyword.terms = terms;
    ms.searching = true;
    resetSelection("keyword:" + q, []);
    render();
    await AC.util.sleep(700);
    if (ms.keyword.lastQuery !== q || ms.mode !== "keyword") return;
    const priority = S.settings.priority;
    const order = ["hf", "ms", "civitai"];
    const pOrder = [priority].concat(order.filter((x) => x !== priority));
    const results = KW_FILES
      .filter((f) => S.settings.platforms[f.platform])
      .map((f) => ({ item: f, score: matchScore(f, terms) }))
      .filter((x) => x.score > 0)
      .sort((a, b) => b.score - a.score || b.item.downloads - a.item.downloads || pOrder.indexOf(a.item.platform) - pOrder.indexOf(b.item.platform) || a.item.repo.localeCompare(b.item.repo) || a.item.path.localeCompare(b.item.path))
      .map((x) => Object.assign({}, x.item, { score: x.score, size: x.item.size }));
    ms.keyword.results = results;
    ms.keyword.completed = platforms.length;
    ms.keyword.total = platforms.length;
    ms.keyword.status = "done";
    ms.searching = false;
    resetSelection("keyword:" + q, []);
    render();
  }

  function parseUrlLike(raw) {
    let value = raw.trim();
    if (/^git\s+clone\s+/i.test(value)) value = value.replace(/^git\s+clone\s+/i, "").trim();
    if (!/^https?:\/\//i.test(value)) {
      if (/^[a-z][a-z0-9+.-]*:\/\//i.test(value)) return { kind: "error", message: "仅支持 HTTP 或 HTTPS 链接" };
      return null;
    }
    let u;
    try { u = new URL(value); } catch (e) { return { kind: "error", message: "链接格式无效" }; }
    const host = u.hostname.toLowerCase();
    const isHf = /(^|\.)huggingface\.co$|(^|\.)hf\.co$/.test(host);
    const isMs = /(^|\.)modelscope\.cn$/.test(host);
    const isCivitai = /(^|\.)civitai\.(com|red)$/.test(host);
    const lower = value.toLowerCase();
    if (isHf || isMs || isCivitai) {
      const platform = isHf ? "hf" : isMs ? "ms" : "civitai";
      let repo;
      if (lower.includes("qwen") && lower.includes("2.5-vl")) repo = cloneRepo(QWEN);
      else if (lower.includes("flux")) repo = cloneRepo(FLUX);
      else if (lower.includes("sdxl") || lower.includes("stable-diffusion-xl")) repo = cloneRepo(SDXL);
      else if (lower.includes("dreamshaper") || isCivitai) repo = cloneRepo(DREAM);
      else if (isMs) repo = cloneRepo(MODELSC_7B, { name: (() => { const m = value.match(/models\/([^/]+\/[^/?#]+)/); return m ? m[1] : "Qwen/Qwen2.5-7B-Instruct"; })() });
      else {
        const seg = u.pathname.split("/").filter(Boolean);
        const rname = seg.length >= 2 ? seg[0] + "/" + seg[1] : seg[0] || "unknown/repo";
        repo = genericRepoFromInput(rname, platform);
      }
      if (platform === "ms") repo.platform = "ms";
      if (platform === "hf") repo.platform = "hf";
      if (platform === "civitai") repo.platform = "civitai";
      repo.revision = platform === "ms" ? "master" : platform === "civitai" ? "v2.0" : "main";
      const isRepoLink = /\/(tree|resolve|blob)\//.test(u.pathname) || seg2(u.pathname) >= 2;
      if (isCivitai && /\/models\/\d+/.test(u.pathname)) {
        return { kind: "repo", repo: cloneRepo(DREAM, { key: "civitai-" + (u.pathname.match(/\d+/) || ["0"])[0] }) };
      }
      if (isRepoLink) return { kind: "repo", repo: repo };
      return { kind: "repo", repo: repo };
    }
    return { kind: "direct", repo: directRepoFromUrl(value) };
  }
  function seg2(pathname) {
    return pathname.split("/").filter(Boolean).length;
  }

  async function resolveLink(raw) {
    const value = String(raw || "").trim();
    if (!value) { AC.ui.toast("请输入模型链接、owner/repo 或关键词", "warn"); return; }
    const parsed = parseUrlLike(value);
    if (parsed && parsed.kind === "error") { AC.ui.toast(parsed.message, "error"); return; }
    if (!parsed) {
      const repoMatch = value.match(/^([A-Za-z0-9][\w.-]*)\/([A-Za-z0-9][\w.-]*)$/);
      if (repoMatch) {
        const platforms = enabledPlatforms().filter((p) => p === "hf" || p === "ms");
        if (!platforms.length) { AC.ui.toast("请至少启用 Hugging Face 或魔塔平台", "warn"); return; }
        const platform = platforms.includes(S.settings.priority) ? S.settings.priority : platforms[0];
        const lower = value.toLowerCase();
        let repo;
        if (lower.includes("qwen") && lower.includes("2.5-vl")) repo = cloneRepo(QWEN);
        else if (lower.includes("flux")) repo = cloneRepo(FLUX);
        else if (lower.includes("sdxl")) repo = cloneRepo(SDXL);
        else if (lower.includes("qwen") && lower.includes("7b")) repo = cloneRepo(MODELSC_7B, { name: value });
        else repo = genericRepoFromInput(value, platform);
        repo.platform = platform;
        repo.revision = platform === "ms" ? "master" : "main";
        openBrowseRepo(repo);
        AC.ui.toast("已载入仓库：" + repo.name, "success");
        return;
      }
      ms.mode = "keyword";
      ms.query = value;
      syncModeUI();
      runKeyword(value);
      return;
    }
    // simulate async parse
    ms.mode = "link";
    ms.linkResult = null;
    ms.searching = true;
    resetSelection("link:pending", []);
    render();
    const input = document.getElementById("modelQuery");
    if (input) input.value = value;
    await AC.util.sleep(520);
    ms.searching = false;
    const repo = parsed.repo;
    ms.linkResult = repo;
    resetSelection("link:" + repo.key + ":" + repo.name, repo.defaultSelected || (repo.files.filter((f) => f.weight).slice(0, 1).map((f) => f.id)));
    ms.query = value;
    render();
    AC.ui.toast("解析完成：" + repo.name + " · " + repo.files.length + " 个文件", "success");
  }

  function openBrowseRepo(repo) {
    ms.mode = "browse";
    ms.browse.repo = repo;
    ms.browse.currentDir = "";
    ms.browse.showAux = false;
    resetSelection("browse:" + repo.key + ":/", []);
    syncModeUI();
    render();
  }

  function renderLink() {
    const repo = ms.linkResult;
    if (!repo) {
      return '<div class="empty-state"><span class="empty-ico">' + icon("link") + '</span><strong>粘贴模型链接或仓库标识开始解析</strong><p>支持 Hugging Face、魔塔、Civitai 链接与通用直链；也可以直接输入 owner/repo 浏览仓库。</p><div class="example-chips"><button class="btn subtle" data-example="https://huggingface.co/Qwen/Qwen2.5-VL-7B-Instruct" type="button">Qwen2.5-VL-7B-Instruct</button><button class="btn subtle" data-example="https://huggingface.co/black-forest-labs/FLUX.1-dev" type="button">FLUX.1-dev</button><button class="btn subtle" data-example="https://modelscope.cn/models/Qwen/Qwen2.5-7B-Instruct" type="button">魔塔仓库示例</button></div></div>';
    }
    const files = repo.files;
    const selectedCount = ms.selection.size;
    const selectedBytes = files.filter((f) => ms.selection.has(f.id)).reduce((sum, f) => sum + f.size, 0);
    const rows = files.map((f) => {
      const checked = ms.selection.has(f.id);
      return '<tr class="' + (checked ? "selected " : "") + 'clickable" data-file-row="' + esc(f.id) + '">' +
        '<td class="col-check"><input type="checkbox" data-check-file="' + esc(f.id) + '" ' + (checked ? "checked" : "") + ' aria-label="选择 ' + esc(f.name) + '" /></td>' +
        '<td><div class="cell-main">' + icon("file", "file-ico") + '<div><div class="cell-title" title="' + esc(f.name) + '">' + esc(f.name) + '</div><div class="cell-sub">' + esc(repo.name) + '</div></div></div></td>' +
        '<td><span class="pill mono">' + esc(f.format || "—") + '</span></td>' +
        '<td class="col-num size-strong">' + fmtBytes(f.size) + '</td>' +
        '<td class="muted">' + esc(f.precision || "—") + '</td>' +
        '<td class="col-actions"><button class="link-btn" type="button" data-add-file="' + esc(f.id) + '">加入下载</button></td>' +
        '</tr>';
    }).join("");
    return '<div class="repo-strip">' +
        '<span class="repo-icon">' + icon(repo.platform === "direct" ? "link" : "cube") + '</span>' +
        '<span class="repo-title">' + esc(repo.name) + '</span>' +
        '<span class="pill accent">' + esc(AC.data.PLATFORM_LABEL[repo.platform] || repo.platform) + '</span>' +
        (repo.revision ? '<span class="pill mono">' + esc(repo.revision) + '</span>' : '') +
        '<span class="repo-meta">' + esc(repo.meta || "") + '</span>' +
      '</div>' +
      '<div class="card table-card"><div class="table-scroll"><table class="data-table"><thead><tr>' +
        '<th class="col-check"><input type="checkbox" data-check-all="link" ' + (selectedCount === files.length && files.length ? "checked" : "") + ' aria-label="全选" /></th>' +
        '<th>文件名</th><th>格式</th><th class="col-num">大小</th><th>量化/精度</th><th class="col-actions">操作</th>' +
      '</tr></thead><tbody>' + rows + '</tbody></table></div>' +
      '<div class="table-foot"><span class="foot-info">已选择 <strong>' + selectedCount + '</strong> 个文件 · 共 <strong>' + fmtTotal(selectedBytes) + '</strong></span><span class="spacer"></span>' +
        '<button class="btn ghost small" type="button" data-action="select-recommended">' + icon("check") + '全选推荐文件</button>' +
        '<button class="btn primary" type="button" data-action="enqueue-selected"' + (selectedCount === 0 ? " disabled" : "") + '>' + icon("downloads") + '加入下载队列</button>' +
      '</div></div>';
  }

  function renderKeyword() {
    const kw = ms.keyword;
    if (kw.status === "searching" || ms.searching) {
      return '<div class="searching-state"><span class="spinner"></span><span>正在搜索 Hugging Face / 魔塔 / Civitai，并解析仓库文件…</span></div>';
    }
    if (kw.status === "idle") {
      return '<div class="empty-state"><span class="empty-ico">' + icon("search") + '</span><strong>输入关键词开始搜索</strong><p>例如模型名称、系列名或文件名片段。多个平台会并发搜索并解析权重文件，再按匹配率排序。</p><div class="example-chips"><button class="btn subtle" data-example-kw="qwen" type="button">qwen</button><button class="btn subtle" data-example-kw="flux" type="button">flux</button><button class="btn subtle" data-example-kw="sdxl lora" type="button">sdxl lora</button><button class="btn subtle" data-example-kw="千问" type="button">千问</button></div></div>';
    }
    const results = kw.results;
    if (!results.length) {
      return '<div class="empty-state"><span class="empty-ico">' + icon("search") + '</span><strong>没有找到匹配的权重文件</strong><p>已完成 ' + kw.completed + '/' + kw.total + ' 个来源 · 共 0 个文件。试试更短的关键词，或检查平台是否已启用。</p><div class="example-chips"><button class="btn subtle" data-example-kw="qwen" type="button">试试 qwen</button><button class="btn subtle" data-example-kw="flux" type="button">试试 flux</button></div></div>';
    }
    const selCount = ms.selection.size;
    const rows = results.map((f) => {
      const checked = ms.selection.has(f.id);
      const cls = f.score >= 100 ? "" : f.score >= 50 ? "mid" : "low";
      return '<tr class="' + (checked ? "selected " : "") + 'clickable" data-kw-row="' + esc(f.id) + '">' +
        '<td class="col-check"><input type="checkbox" data-check-file="' + esc(f.id) + '" ' + (checked ? "checked" : "") + ' aria-label="选择 ' + esc(f.name) + '" /></td>' +
        '<td><div class="cell-main">' + icon("file", "file-ico") + '<div><div class="cell-title" title="' + esc(f.name) + '">' + esc(f.name) + '</div><div class="cell-sub">' + esc(f.path) + '</div></div></div></td>' +
        '<td><div class="cell-title" style="font-weight:550;max-width:230px" title="' + esc(f.repo) + '">' + esc(f.repo) + '</div><div class="cell-sub">下载量 ' + f.downloads.toLocaleString("en-US") + '</div></td>' +
        '<td><span class="pill ' + (f.platform === "hf" ? "accent" : "") + '">' + esc(AC.data.PLATFORM_LABEL[f.platform]) + '</span></td>' +
        '<td class="col-num size-strong">' + fmtBytes(f.size) + '</td>' +
        '<td><span class="match-badge ' + cls + '">' + f.score + '%</span></td>' +
        '</tr>';
    }).join("");
    return '<div class="card table-card">' +
      '<div class="sel-toolbar">' +
        '<span class="sel-count">已完成 ' + kw.completed + '/' + kw.total + ' 个来源 · 共 ' + results.length + ' 个文件</span>' +
        '<span class="spacer"></span>' +
        '<button class="btn subtle" type="button" data-action="select-all-kw">全选</button>' +
        '<button class="btn subtle" type="button" data-action="clear-selection"' + (selCount === 0 ? " disabled" : "") + '>清除选择</button>' +
        '<button class="btn primary small" type="button" data-action="enqueue-selected"' + (selCount === 0 ? " disabled" : "") + '>' + icon("downloads") + '加入下载队列' + (selCount ? '（' + selCount + '）' : '') + '</button>' +
      '</div>' +
      '<div class="table-scroll"><table class="data-table"><thead><tr>' +
        '<th class="col-check"><input type="checkbox" data-check-all="keyword" ' + (selCount === results.length && results.length ? "checked" : "") + ' aria-label="全选" /></th>' +
        '<th>文件名</th><th>模型 / 仓库</th><th>来源</th><th class="col-num">大小</th><th>匹配</th>' +
      '</tr></thead><tbody>' + rows + '</tbody></table></div>' +
      '<div class="table-foot"><span class="foot-info">关键词 <strong>' + esc(kw.lastQuery) + '</strong> · 已选择 <strong>' + selCount + '</strong> 个文件</span><span class="spacer"></span><span class="muted">行单击可切换勾选</span></div>' +
    '</div>';
  }

  function browseEntries(repo, dir, showAux) {
    const tree = treeOf(repo);
    const prefix = dir ? dir + "/" : "";
    const childDirs = new Map();
    const files = [];
    tree.forEach((f) => {
      if (prefix && !f.path.startsWith(prefix)) return;
      const rest = prefix ? f.path.slice(prefix.length) : f.path;
      if (!rest) return;
      const slash = rest.indexOf("/");
      if (slash >= 0) {
        const dname = rest.slice(0, slash);
        const entry = childDirs.get(dname) || { name: dname, path: prefix + dname, size: 0, hasWeight: false, hasAux: false };
        entry.size += f.size;
        if (f.weight) entry.hasWeight = true; else entry.hasAux = true;
        childDirs.set(dname, entry);
      } else {
        if (!showAux && !f.weight) return;
        files.push(f);
      }
    });
    const dirs = Array.from(childDirs.values())
      .filter((d) => showAux || d.hasWeight)
      .sort((a, b) => a.name.localeCompare(b.name));
    return { dirs: dirs, files: files };
  }

  function renderBrowse() {
    const b = ms.browse;
    const repo = b.repo;
    if (!repo) {
      return '<div class="empty-state"><span class="empty-ico">' + icon("folder") + '</span><strong>输入 owner/repo 开始浏览仓库</strong><p>仅支持 Hugging Face 与魔塔仓库。仓库浏览默认只显示权重文件，可勾选“显示辅助文件”查看全部文件。</p><div class="example-chips"><button class="btn subtle" data-example-repo="Qwen/Qwen2.5-VL-7B-Instruct" type="button">Qwen/Qwen2.5-VL-7B-Instruct</button><button class="btn subtle" data-example-repo="black-forest-labs/FLUX.1-dev" type="button">black-forest-labs/FLUX.1-dev</button></div></div>';
    }
    const entries = browseEntries(repo, b.currentDir, b.showAux);
    const selFiles = treeOf(repo).filter((f) => ms.selection.has(f.path));
    const selBytes = selFiles.reduce((sum, f) => sum + f.size, 0);
    const allVisibleFiles = entries.files;
    const allFilesChecked = allVisibleFiles.length > 0 && allVisibleFiles.every((f) => ms.selection.has(f.path));
    let rows = "";
    entries.dirs.forEach((d) => {
      rows += '<tr class="dir-row clickable" data-dir="' + esc(d.path) + '">' +
        '<td class="col-check"></td>' +
        '<td><div class="cell-main">' + icon("folder", "file-ico") + '<div class="cell-title">' + esc(d.name) + '/</div></div></td>' +
        '<td><span class="pill">目录</span></td><td class="col-num muted">' + fmtBytes(d.size) + '</td>' +
        '<td class="col-actions"><button class="link-btn" type="button" data-dir-enter="' + esc(d.path) + '">进入</button></td></tr>';
    });
    entries.files.forEach((f) => {
      const checked = ms.selection.has(f.path);
      rows += '<tr class="' + (checked ? "selected " : "") + 'clickable" data-browse-file="' + esc(f.path) + '">' +
        '<td class="col-check"><input type="checkbox" data-check-browse="' + esc(f.path) + '" ' + (checked ? "checked" : "") + ' aria-label="选择 ' + esc(f.name) + '" /></td>' +
        '<td><div class="cell-main">' + icon("file", "file-ico") + '<div class="cell-title" title="' + esc(f.path) + '">' + esc(f.name) + '</div></div></td>' +
        '<td><span class="pill ' + (f.weight ? "accent" : "") + '">' + (f.weight ? "权重文件" : "辅助文件") + '</span></td>' +
        '<td class="col-num size-strong">' + fmtBytes(f.size) + '</td>' +
        '<td class="col-actions">' + (f.weight ? '<button class="link-btn" type="button" data-add-browse="' + esc(f.path) + '">加入下载</button>' : '<span class="muted">—</span>') + '</td></tr>';
    });
    if (!rows) {
      rows = '<tr><td colspan="5"><div class="empty-state compact" style="border:0;background:transparent"><span class="empty-ico">' + icon("folder") + '</span><strong>此目录暂无' + (b.showAux ? "文件" : "权重文件") + '</strong><p>' + (b.showAux ? "当前目录为空。" : "勾选“显示辅助文件”可查看配置、文档等文件。") + '</p></div></td></tr>';
    }
    return '<div class="repo-strip">' +
        '<span class="repo-icon">' + icon("cube") + '</span><span class="repo-title">' + esc(repo.name) + '</span>' +
        '<span class="pill accent">' + esc(AC.data.PLATFORM_LABEL[repo.platform] || repo.platform) + '</span>' +
        '<span class="pill mono">' + esc(repo.revision) + '</span>' +
        '<span class="repo-meta">' + esc(repo.meta || "") + '</span>' +
      '</div>' +
      '<div class="card table-card">' +
        '<div class="sel-toolbar">' +
          '<button class="btn subtle" type="button" data-action="browse-up"' + (b.currentDir ? "" : " disabled") + '>' + icon("up") + '上一级</button>' +
          '<label class="check-chip" style="margin-left:4px"><input type="checkbox" data-browse-aux ' + (b.showAux ? "checked" : "") + ' /><span>显示辅助文件</span></label>' +
          '<span class="sel-count">目录：<code>' + esc("/" + b.currentDir) + '</code></span>' +
          '<span class="spacer"></span>' +
          '<button class="btn subtle" type="button" data-action="clear-selection"' + (selFiles.length === 0 ? " disabled" : "") + '>清除选择</button>' +
          '<button class="btn primary small" type="button" data-action="enqueue-selected"' + (selFiles.length === 0 ? " disabled" : "") + '>' + icon("downloads") + '加入下载队列' + (selFiles.length ? '（' + selFiles.length + '）' : '') + '</button>' +
        '</div>' +
        '<div class="table-scroll"><table class="data-table"><thead><tr>' +
          '<th class="col-check"><input type="checkbox" data-check-all="browse" ' + (allFilesChecked ? "checked" : "") + ' aria-label="全选当前目录文件" /></th>' +
          '<th>名称</th><th>类型</th><th class="col-num">大小</th><th class="col-actions">操作</th>' +
        '</tr></thead><tbody>' + rows + '</tbody></table></div>' +
        '<div class="table-foot"><span class="foot-info">当前目录文件 <strong>' + entries.files.length + '</strong> 个 · 已选择 <strong>' + selFiles.length + '</strong> 个文件 · 共 <strong>' + fmtTotal(selBytes) + '</strong></span><span class="spacer"></span><span class="muted">单击目录进入，单击文件行切换勾选</span></div>' +
      '</div>';
  }

  function render() {
    syncModeUI();
    const area = document.getElementById("modelResultArea");
    if (!area) return;
    let html = "";
    if (ms.searching) {
      html = '<div class="searching-state"><span class="spinner"></span><span>' + (ms.mode === "link" ? "正在解析链接并读取仓库文件清单…" : "正在搜索…") + '</span></div>';
    } else if (ms.mode === "link") {
      html = renderLink();
    } else if (ms.mode === "keyword") {
      html = renderKeyword();
    } else {
      html = renderBrowse();
    }
    area.innerHTML = html;
    const meta = document.getElementById("modelModeMeta");
    if (meta) {
      if (ms.mode === "keyword") {
        const n = enabledPlatforms().length;
        meta.textContent = "已启用 " + n + " 个搜索来源" + (ms.keyword.status === "done" ? " · 上次搜索：" + ms.keyword.lastQuery : "");
      } else if (ms.mode === "browse") {
        meta.textContent = "仅支持 Hugging Face / 魔塔";
      } else if (ms.linkResult) {
        meta.textContent = "已解析 " + ms.linkResult.files.length + " 个文件";
      } else {
        meta.textContent = "";
      }
    }
    AC.updateStatus();
  }

  function selectedBytesOfCurrent() {
    if (ms.mode === "browse" && ms.browse.repo) {
      return treeOf(ms.browse.repo).filter((f) => ms.selection.has(f.path)).reduce((s, f) => s + f.size, 0);
    }
    return selectedItems().reduce((s, f) => s + f.sizeBytes, 0);
  }

  function enqueueSelected() {
    const items = selectedItems();
    if (!items.length) { AC.ui.toast("请先选择要下载的文件", "warn"); return; }
    const count = items.filter((it) => it.weight !== false).length;
    const weighted = items.filter((it) => it.weight !== false);
    if (!weighted.length) { AC.ui.toast("请选择至少一个权重文件", "warn"); return; }
    const added = enqueue(weighted, { goToDownloads: true });
    if (added > 0) {
      ms.selection = new Set();
      AC.ui.toast("已加入下载队列：" + added + " 个文件，共 " + fmtTotal(weighted.reduce((s, f) => s + f.sizeBytes, 0)), "success");
    }
  }
  function enqueueSingle(item) {
    if (!item || item.weight === false) { AC.ui.toast("辅助文件无需加入下载", "info"); return; }
    const added = enqueue([item], { goToDownloads: false });
    if (added > 0) AC.ui.toast("已加入下载队列：" + item.name, "success");
  }

  function handleAreaClick(event) {
    const target = event.target;
    if (!(target instanceof Element)) return;
    const example = target.closest("[data-example]");
    if (example) {
      const input = document.getElementById("modelQuery");
      ms.mode = "link";
      if (input) input.value = example.dataset.example;
      syncModeUI();
      resolveLink(example.dataset.example);
      return;
    }
    const exKw = target.closest("[data-example-kw]");
    if (exKw) {
      ms.mode = "keyword";
      ms.query = exKw.dataset.exampleKw;
      const input = document.getElementById("modelQuery");
      if (input) input.value = ms.query;
      syncModeUI();
      runKeyword(ms.query);
      return;
    }
    const exRepo = target.closest("[data-example-repo]");
    if (exRepo) {
      const input = document.getElementById("modelQuery");
      ms.query = exRepo.dataset.exampleRepo;
      if (input) input.value = ms.query;
      resolveLink(ms.query);
      return;
    }
    if (target.closest("input[type=checkbox]")) return;
    const actionBtn = target.closest("[data-action]");
    if (actionBtn) {
      const action = actionBtn.dataset.action;
      if (action === "select-recommended") {
        if (ms.linkResult) {
          const rec = ms.linkResult.files.filter((f) => f.recommended).map((f) => f.id);
          ms.selection = new Set(rec);
          render();
        }
      } else if (action === "select-all-kw") {
        ms.selection = new Set(ms.keyword.results.map((f) => f.id));
        render();
      } else if (action === "clear-selection") {
        ms.selection = new Set();
        render();
      } else if (action === "enqueue-selected") {
        enqueueSelected();
      } else if (action === "browse-up") {
        if (ms.browse.currentDir) {
          ms.browse.currentDir = ms.browse.currentDir.split("/").slice(0, -1).join("/");
          resetSelection("browse:" + ms.browse.repo.key + ":" + ms.browse.currentDir, []);
          render();
        }
      }
      return;
    }
    const addLink = target.closest("[data-add-file]");
    if (addLink && ms.linkResult) {
      const f = ms.linkResult.files.find((x) => x.id === addLink.dataset.addFile);
      if (f) enqueueSingle({ name: f.name, sizeBytes: f.size, platform: ms.linkResult.platform, repo: ms.linkResult.name, path: f.path, weight: f.weight, url: "" });
      return;
    }
    const addBrowse = target.closest("[data-add-browse]");
    if (addBrowse && ms.browse.repo) {
      const f = treeOf(ms.browse.repo).find((x) => x.path === addBrowse.dataset.addBrowse);
      if (f) enqueueSingle({ name: f.name, sizeBytes: f.size, platform: ms.browse.repo.platform, repo: ms.browse.repo.name, path: f.path, weight: f.weight, url: "" });
      return;
    }
    const dirEnter = target.closest("[data-dir-enter], [data-dir]");
    if (dirEnter && ms.browse.repo) {
      const path = dirEnter.dataset.dirEnter || dirEnter.dataset.dir;
      ms.browse.currentDir = path;
      resetSelection("browse:" + ms.browse.repo.key + ":" + path, []);
      render();
      return;
    }
    const linkRow = target.closest("[data-file-row]");
    if (linkRow) {
      const id = linkRow.dataset.fileRow;
      if (ms.selection.has(id)) ms.selection.delete(id); else ms.selection.add(id);
      render();
      return;
    }
    const kwRow = target.closest("[data-kw-row]");
    if (kwRow) {
      const id = kwRow.dataset.kwRow;
      if (ms.selection.has(id)) ms.selection.delete(id); else ms.selection.add(id);
      render();
      return;
    }
    const browseRow = target.closest("[data-browse-file]");
    if (browseRow) {
      const p = browseRow.dataset.browseFile;
      if (ms.selection.has(p)) ms.selection.delete(p); else ms.selection.add(p);
      render();
    }
  }

  function handleAreaChange(event) {
    const target = event.target;
    if (!(target instanceof HTMLInputElement)) return;
    if (target.matches("[data-browse-aux]")) {
      ms.browse.showAux = target.checked;
      render();
      return;
    }
    if (target.matches("[data-check-all]")) {
      const scope = target.dataset.checkAll;
      if (scope === "link" && ms.linkResult) {
        ms.selection = target.checked ? new Set(ms.linkResult.files.map((f) => f.id)) : new Set();
      } else if (scope === "keyword") {
        ms.selection = target.checked ? new Set(ms.keyword.results.map((f) => f.id)) : new Set();
      } else if (scope === "browse" && ms.browse.repo) {
        const visible = browseEntries(ms.browse.repo, ms.browse.currentDir, ms.browse.showAux).files;
        if (target.checked) visible.forEach((f) => ms.selection.add(f.path));
        else visible.forEach((f) => ms.selection.delete(f.path));
      }
      render();
      return;
    }
    if (target.matches("[data-check-file]")) {
      const id = target.dataset.checkFile;
      if (target.checked) ms.selection.add(id); else ms.selection.delete(id);
      render();
      return;
    }
    if (target.matches("[data-check-browse]")) {
      const p = target.dataset.checkBrowse;
      if (target.checked) ms.selection.add(p); else ms.selection.delete(p);
      render();
    }
  }

  async function handleSubmit() {
    const input = document.getElementById("modelQuery");
    const value = input ? input.value.trim() : "";
    if (!value) { AC.ui.toast(ms.mode === "keyword" ? "请输入关键词" : "请输入链接或 owner/repo", "warn"); return; }
    if (ms.mode === "keyword") {
      ms.query = value;
      await runKeyword(value);
      return;
    }
    if (ms.mode === "browse" && /^[A-Za-z0-9][\w.-]*\/[A-Za-z0-9][\w.-]*$/.test(value)) {
      ms.query = value;
      await resolveLink(value);
      return;
    }
    ms.query = value;
    await resolveLink(value);
  }

  function init() {
    const tabs = AC.util.$$(".mode-tab[data-mode]");
    tabs.forEach((tab) => tab.addEventListener("click", () => {
      const mode = tab.dataset.mode;
      if (mode === ms.mode) return;
      if (mode === "browse" && ms.browse.repo) ms.browse.currentDir = ms.browse.currentDir || "";
      if (mode === "keyword" && ms.keyword.status === "idle") ms.selection = new Set();
      setMode(mode);
    }));
    const submit = document.getElementById("modelSubmitBtn");
    if (submit) submit.addEventListener("click", handleSubmit);
    const input = document.getElementById("modelQuery");
    if (input) {
      input.addEventListener("keydown", (e) => { if (e.key === "Enter") { e.preventDefault(); handleSubmit(); } });
    }
    const paste = document.getElementById("pasteModelBtn");
    if (paste) {
      paste.addEventListener("click", async () => {
        try {
          const text = await navigator.clipboard.readText();
          if (text && text.trim()) {
            input.value = text.trim();
            AC.ui.toast("已粘贴剪贴板内容", "info");
          } else {
            input.value = "https://huggingface.co/Qwen/Qwen2.5-VL-7B-Instruct";
            AC.ui.toast("剪贴板为空，已填入示例链接", "info");
          }
        } catch (err) {
          input.value = "https://huggingface.co/Qwen/Qwen2.5-VL-7B-Instruct";
          AC.ui.toast("浏览器未授权读取剪贴板，已填入示例链接", "info");
        }
        input.focus();
      });
    }
    document.querySelectorAll(".search-options input[data-platform]").forEach((cb) => {
      cb.addEventListener("change", () => {
        S.settings.platforms[cb.dataset.platform] = cb.checked;
        if (ms.mode === "keyword" && ms.keyword.lastQuery && ms.keyword.status === "done") runKeyword(ms.keyword.lastQuery);
        else render();
      });
    });
    const priority = document.getElementById("modelPriority");
    if (priority) priority.addEventListener("change", () => { S.settings.priority = priority.value; });
    const area = document.getElementById("modelResultArea");
    if (area) {
      area.addEventListener("click", handleAreaClick);
      area.addEventListener("change", handleAreaChange);
    }
  }

  function syncOptionsUI() {
    const p = S.settings.platforms;
    document.querySelectorAll(".search-options input[data-platform]").forEach((cb) => { cb.checked = Boolean(p[cb.dataset.platform]); });
    const priority = document.getElementById("modelPriority");
    if (priority) priority.value = S.settings.priority;
  }

  AC.models = {
    init: init,
    render: render,
    syncModeUI: syncModeUI,
    syncOptionsUI: syncOptionsUI,
    setMode: setMode,
    resetDemo: function () {
      ms.mode = "link";
      ms.query = "https://huggingface.co/Qwen/Qwen2.5-VL-7B-Instruct";
      ms.linkResult = cloneRepo(QWEN);
      ms.selection = new Set(QWEN.defaultSelected);
      ms.selCtx = "link:qwen";
      ms.searching = false;
      ms.keyword = { status: "idle", results: [], lastQuery: "", completed: 0, total: 0, terms: [] };
      ms.browse = { repo: null, currentDir: "", showAux: false };
      const input = document.getElementById("modelQuery");
      if (input) input.value = ms.query;
      syncOptionsUI();
      render();
    }
  };
})();