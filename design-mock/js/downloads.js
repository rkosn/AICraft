(function () {
  "use strict";
  const { esc, icon, fmtBytes, fmtTotal, fmtSpeed, fmtEta, uid, MB } = AC.util;
  const S = AC.state;
  const D = S.downloads;
  const LABEL = AC.data.DOWNLOAD_STATE_LABEL;
  const UNFINISHED = ["queued", "downloading", "paused", "interrupted"];
  let autoPromote = false;

  function platformLabel(p) { return AC.data.PLATFORM_LABEL[p] || p || "未知来源"; }
  function safeFileName(name) {
    let out = String(name || "").replace(/[<>:"/\\|?*\x00-\x1f]/g, "_").replace(/[. ]+$/g, "").trim();
    if (!out || out === "." || out === "..") return "";
    if (/^(con|prn|aux|nul|com[1-9]|lpt[1-9])(\.|$)/i.test(out)) out = "_" + out;
    return out;
  }
  function visibleTasks() {
    const q = D.search.trim().toLowerCase();
    let list = D.tasks.filter((t) => {
      if (D.filter !== "all") {
        if (D.filter === "failed") { if (t.state !== "failed" && t.state !== "interrupted") return false; }
        else if (t.state !== D.filter) return false;
      }
      if (q && !(t.name + " " + t.repo + " " + t.target).toLowerCase().includes(q)) return false;
      return true;
    });
    if (D.sort.key) {
      const { key, dir } = D.sort;
      const val = (t) => {
        if (key === "name") return t.name.toLowerCase();
        if (key === "received") return t.received;
        if (key === "total") return t.total;
        if (key === "progress") return t.total ? t.received / t.total : 0;
        if (key === "state") return LABEL[t.state] || t.state;
        return 0;
      };
      list = list.slice().sort((a, b) => {
        const va = val(a), vb = val(b);
        if (typeof va === "string") return va.localeCompare(vb, "zh-Hans-CN") * dir;
        return (va - vb) * dir || a.name.localeCompare(b.name);
      });
    }
    return list;
  }
  function activeCount() {
    return D.tasks.filter((t) => t.state === "downloading" || t.state === "queued").length;
  }
  function schedule() {
    let downloading = D.tasks.filter((t) => t.state === "downloading").length;
    const limit = Math.max(1, Math.min(8, Number(S.settings.concurrency) || 3));
    for (const t of D.tasks) {
      if (downloading >= limit) break;
      if (t.state === "queued") {
        t.state = "downloading";
        t.speed = (16 + Math.random() * 26) * MB;
        t.error = "";
        downloading += 1;
      }
    }
  }
  function refresh() {
    render();
    AC.updateStatus();
  }

  function enqueue(items) {
    const dir = (S.settings.directory || "D:\\Models").replace(/[\\/]+$/, "");
    let added = 0;
    items.forEach((it) => {
      const name = safeFileName(it.name);
      if (!name) { AC.ui.toast("文件名无效：" + (it.name || "（空）"), "warn"); return; }
      const target = dir + "\\" + name;
      const dupActive = D.tasks.some((t) => t.target.toLowerCase() === target.toLowerCase() && ["queued", "downloading", "paused"].includes(t.state));
      if (dupActive) { AC.ui.toast("相同目标已有活动任务，已跳过：" + name, "warn"); return; }
      D.tasks.push({
        id: uid("task"), name: name, repo: it.repo || "", platform: it.platform || "direct",
        url: it.url || "", target: target, state: "queued", received: 0,
        total: Math.max(0, it.sizeBytes || 0), speed: 0, error: "",
        chunkThreads: it.chunkThreads || S.settings.chunkThreads || 4, addedAt: Date.now()
      });
      added += 1;
    });
    if (added > 0) {
      autoPromote = true;
      schedule();
      refresh();
    }
    return added;
  }

  function tick() {
    let changed = false;
    let keepAuto = autoPromote;
    for (const t of D.tasks) {
      if (t.state !== "downloading") continue;
      const base = t.speed || 20 * MB;
      t.speed = Math.max(6 * MB, Math.min(64 * MB, base * (0.93 + Math.random() * 0.14)));
      t.received = Math.min(t.total, t.received + t.speed * 0.45);
      changed = true;
      if (t.received >= t.total) {
        t.received = t.total;
        t.state = "completed";
        t.speed = 0;
        t.error = "";
        autoPromote = true;
        AC.ui.toast("下载完成：" + t.name, "success");
      }
    }
    if (!changed && !keepAuto) return;
    if (autoPromote) schedule();
    if (changed) {
      if (S.page === "downloads") render();
      AC.updateStatus();
    }
  }

  function progressPct(t) {
    if (!t.total) return t.state === "completed" ? 100 : 0;
    return Math.max(0, Math.min(100, Math.round((t.received / t.total) * 100)));
  }
  function fillClass(state) {
    if (state === "completed") return "success";
    if (state === "failed" || state === "interrupted") return "danger";
    if (state === "paused") return "paused";
    if (state === "queued" || state === "canceled") return "paused";
    return "";
  }
  function progressMeta(t) {
    if (t.state === "downloading") {
      const remain = t.speed > 0 ? (t.total - t.received) / t.speed : 0;
      return fmtSpeed(t.speed) + " · 剩余 " + fmtEta(remain) + (t.chunkThreads > 1 ? " · " + t.chunkThreads + " 线程" : "");
    }
    if (t.state === "completed") return "大小校验通过 · 已原子落盘";
    if (t.state === "paused") return "已保留临时文件 · 已下载 " + fmtBytes(t.received);
    if (t.state === "queued") return "等待调度 · 分块线程 " + t.chunkThreads;
    if (t.state === "failed") return t.error || "下载失败";
    if (t.state === "interrupted") return t.error || "上次退出时未完成，点击继续可断点续传";
    if (t.state === "canceled") return "已取消并清理临时文件";
    return "";
  }

  function rowActions(t) {
    const id = esc(t.id);
    const btn = (action, iconName, title, extra) => '<button class="btn subtle small icon-only ' + (extra || "") + '" type="button" data-dl-action="' + action + '" data-id="' + id + '" title="' + title + '" aria-label="' + title + '">' + icon(iconName) + '</button>';
    if (t.state === "downloading" || t.state === "queued") {
      return btn("pause", "pause", "暂停") + btn("cancel", "x", "取消") + btn("delete", "trash", "删除记录", "danger-text");
    }
    if (t.state === "paused") {
      return btn("resume", "play", "继续") + btn("cancel", "x", "取消") + btn("delete", "trash", "删除记录", "danger-text");
    }
    if (t.state === "completed") {
      return btn("open", "folder", "打开文件所在目录") + btn("delete", "trash", "删除记录", "danger-text");
    }
    if (t.state === "failed" || t.state === "interrupted" || t.state === "canceled") {
      const label = t.state === "interrupted" ? "继续" : "重试";
      return btn("resume", "refresh", label) + btn("delete", "trash", "删除记录", "danger-text");
    }
    return btn("delete", "trash", "删除记录", "danger-text");
  }
  function labeledActions(t) {
    const id = esc(t.id);
    const btn = (action, iconName, label, extra) => '<button class="btn subtle small ' + (extra || "") + '" type="button" data-dl-action="' + action + '" data-id="' + id + '">' + icon(iconName) + label + '</button>';
    if (t.state === "downloading" || t.state === "queued") {
      return btn("pause", "pause", "暂停") + btn("cancel", "x", "取消") + btn("delete", "trash", "删除", "danger-text");
    }
    if (t.state === "paused") return btn("resume", "play", "继续") + btn("cancel", "x", "取消") + btn("delete", "trash", "删除", "danger-text");
    if (t.state === "completed") return btn("open", "folder", "打开目录") + btn("delete", "trash", "删除", "danger-text");
    const label = t.state === "interrupted" ? "继续" : "重试";
    return btn("resume", "refresh", label) + btn("delete", "trash", "删除", "danger-text");
  }

  function renderStats() {
    const el = document.getElementById("dlStats");
    if (!el) return;
    const c = (state) => D.tasks.filter((t) => t.state === state).length;
    const failed = D.tasks.filter((t) => t.state === "failed" || t.state === "interrupted").length;
    const cards = [
      { label: "下载中", value: c("downloading"), cls: "accent", ico: "downloads" },
      { label: "等待中", value: c("queued"), cls: "", ico: "list" },
      { label: "已完成", value: c("completed"), cls: "success", ico: "check" },
      { label: "失败 / 已中断", value: failed, cls: failed ? "warning" : "", ico: "x" }
    ];
    el.innerHTML = cards.map((s) => '<div class="stat-card"><span class="stat-ico ' + s.cls + '">' + icon(s.ico) + '</span><div><div class="stat-value">' + s.value + '</div><div class="stat-label">' + s.label + '</div></div></div>').join("");
  }

  function renderTable(list) {
    const allChecked = list.length > 0 && list.every((t) => D.selected.has(t.id));
    const th = (key, label, cls) => {
      const sorted = D.sort.key === key;
      const ind = sorted ? (D.sort.dir > 0 ? "▲" : "▼") : "↕";
      return '<th class="' + (cls || "") + ' sortable' + (sorted ? " sorted" : "") + '" data-sort="' + key + '" title="点击排序">' + label + '<span class="sort-ind">' + ind + '</span></th>';
    };
    const rows = list.map((t) => {
      const checked = D.selected.has(t.id);
      const pct = progressPct(t);
      return '<tr class="' + (checked ? "selected" : "") + '" data-task-row="' + esc(t.id) + '">' +
        '<td class="col-check"><input type="checkbox" data-dl-check="' + esc(t.id) + '" ' + (checked ? "checked" : "") + ' aria-label="选择 ' + esc(t.name) + '" /></td>' +
        '<td><div class="cell-main">' + icon(t.state === "completed" ? "check" : "file", "file-ico") + '<div><div class="cell-title" title="' + esc(t.name) + '">' + esc(t.name) + '</div><div class="cell-sub" title="' + esc(t.target) + '">' + esc(t.repo || "—") + ' · ' + esc(platformLabel(t.platform)) + '</div></div></div></td>' +
        '<td class="col-num size-strong">' + fmtBytes(t.received) + '</td>' +
        '<td class="col-num muted">' + fmtTotal(t.total) + '</td>' +
        '<td><span class="status-badge ' + t.state + '">' + esc(LABEL[t.state]) + '</span></td>' +
        '<td><div class="progress-cell"><div class="progress-line"><div class="progress-track"><div class="progress-fill ' + fillClass(t.state) + '" style="width:' + pct + '%"></div></div><span class="progress-pct">' + pct + '%</span></div><div class="progress-meta' + (t.state === "failed" || t.state === "interrupted" ? " error-text" : "") + '" title="' + esc(progressMeta(t)) + '">' + esc(progressMeta(t)) + '</div></div></td>' +
        '<td class="col-actions">' + rowActions(t) + '</td>' +
      '</tr>';
    }).join("");
    return '<div class="table-scroll"><table class="data-table dl-table"><thead><tr>' +
      '<th class="col-check"><input type="checkbox" data-dl-check-all ' + (allChecked ? "checked" : "") + ' aria-label="全选可见任务" /></th>' +
      th("name", "文件名") + th("received", "已下载", "col-num") + th("total", "总大小", "col-num") + th("state", "状态") + th("progress", "进度") +
      '<th class="col-actions">操作</th>' +
    '</tr></thead><tbody>' + rows + '</tbody></table></div>' +
    '<div class="table-foot"><span class="foot-info">显示 <strong>' + list.length + '</strong> / ' + D.tasks.length + ' 条任务 · 已选择 <strong>' + D.selected.size + '</strong> 条</span><span class="spacer"></span><span class="muted">点击表头可切换排序方向</span></div>';
  }

  function renderCards(list) {
    const cards = list.map((t) => {
      const checked = D.selected.has(t.id);
      const pct = progressPct(t);
      return '<div class="task-card' + (checked ? " selected" : "") + '" data-task-row="' + esc(t.id) + '">' +
        '<div class="task-card-head"><input type="checkbox" data-dl-check="' + esc(t.id) + '" ' + (checked ? "checked" : "") + ' aria-label="选择 ' + esc(t.name) + '" /><div style="flex:1;min-width:0"><div class="cell-title" title="' + esc(t.name) + '">' + esc(t.name) + '</div><div class="cell-sub" title="' + esc(t.target) + '">' + esc(t.repo || "—") + ' · ' + esc(platformLabel(t.platform)) + '</div></div><span class="status-badge ' + t.state + '">' + esc(LABEL[t.state]) + '</span></div>' +
        '<div><div class="progress-line"><div class="progress-track"><div class="progress-fill ' + fillClass(t.state) + '" style="width:' + pct + '%"></div></div><span class="progress-pct">' + pct + '%</span></div><div class="progress-meta' + (t.state === "failed" || t.state === "interrupted" ? " error-text" : "") + '">' + esc(progressMeta(t)) + '</div></div>' +
        '<div class="task-card-meta"><span>已下载 ' + fmtBytes(t.received) + ' / ' + fmtTotal(t.total) + '</span><span>' + t.chunkThreads + ' 线程</span></div>' +
        '<div class="task-card-actions">' + labeledActions(t) + '</div>' +
      '</div>';
    }).join("");
    return '<div class="cards-view">' + cards + '</div><div class="table-foot"><span class="foot-info">显示 <strong>' + list.length + '</strong> / ' + D.tasks.length + ' 条任务 · 已选择 <strong>' + D.selected.size + '</strong> 条</span><span class="spacer"></span><span class="muted">卡片视图</span></div>';
  }

  function render() {
    renderStats();
    const toggle = document.getElementById("dlViewToggle");
    if (toggle) AC.util.$$("button[data-view]", toggle).forEach((b) => b.classList.toggle("active", b.dataset.view === D.view));
    const filter = document.getElementById("dlFilter");
    if (filter && filter.value !== D.filter) filter.value = D.filter;
    const search = document.getElementById("dlSearch");
    if (search && search.value !== D.search) search.value = D.search;
    const container = document.getElementById("dlContainer");
    if (container) {
      const list = visibleTasks();
      if (!list.length) {
        const hasFilter = D.filter !== "all" || D.search.trim() !== "";
        container.innerHTML = '<div class="empty-state" style="border:0;border-radius:0;background:transparent;min-height:220px"><span class="empty-ico">' + icon("downloads") + '</span><strong>' + (D.tasks.length ? "没有符合条件的下载任务" : "暂无下载任务") + '</strong><p>' + (hasFilter ? "当前筛选或搜索条件下没有任务，可调整条件或清除筛选。" : "在“模型解析”页勾选模型文件并加入下载队列后，任务会显示在这里。") + '</p>' + (hasFilter ? '<button class="btn ghost small" type="button" data-dl-action="clear-filters">清除筛选条件</button>' : "") + '</div>';
      } else {
        container.innerHTML = D.view === "cards" ? renderCards(list) : renderTable(list);
      }
    }
    const selCount = document.getElementById("dlSelCount");
    if (selCount) selCount.textContent = D.selected.size ? "已选择 " + D.selected.size + " 条任务" : "未选择任务";
    const setDisabled = (id, disabled) => { const b = document.getElementById(id); if (b) b.disabled = disabled; };
    setDisabled("dlPauseSel", D.selected.size === 0);
    setDisabled("dlResumeSel", D.selected.size === 0);
    setDisabled("dlDeleteSel", D.selected.size === 0);
    setDisabled("dlClearSelection", D.selected.size === 0);
    setDisabled("dlClearDone", D.tasks.every((t) => t.state !== "completed"));
    const hasActive = D.tasks.some((t) => t.state === "downloading" || t.state === "queued");
    const hasPaused = D.tasks.some((t) => ["paused", "interrupted"].includes(t.state));
    setDisabled("dlPauseAll", !hasActive);
    setDisabled("dlResumeAll", !hasPaused);
    setDisabled("dlCancelAll", !D.tasks.some((t) => UNFINISHED.includes(t.state)));
    AC.updateStatus();
  }

  function pauseOne(t) {
    if (t.state !== "downloading" && t.state !== "queued") return false;
    t.state = "paused";
    t.speed = 0;
    return true;
  }
  function resumeOne(t) {
    if (!["paused", "interrupted", "failed", "canceled"].includes(t.state)) return false;
    t.state = "queued";
    t.error = "";
    t.speed = 0;
    return true;
  }
  function cancelOne(t) {
    if (!UNFINISHED.includes(t.state)) return false;
    t.state = "canceled";
    t.speed = 0;
    t.error = "";
    return true;
  }
  function openDeleteModal(ids) {
    const tasks = D.tasks.filter((t) => ids.includes(t.id));
    if (!tasks.length) return;
    const hasCompleted = tasks.some((t) => t.state === "completed");
    const hasUnfinished = tasks.some((t) => UNFINISHED.includes(t.state) || t.state === "failed");
    const body = '<p>即将删除 <strong>' + tasks.length + '</strong> 条任务记录' + (tasks.length === 1 ? '（<strong>' + esc(tasks[0].name) + '</strong>）' : '') + '。默认只删除记录，已下载的本地文件会保留。</p>' +
      (hasCompleted ? '<label class="modal-option"><input type="checkbox" id="delLocalFile" /><span>同时删除本地文件<small>仅删除这些任务对应的已下载完成文件</small></span></label>' : '') +
      (hasUnfinished ? '<label class="modal-option"><input type="checkbox" id="delTempFile" /><span>同时清理下载临时文件<small>清理 .part、.aicraft 分段目录及 ETag 文件</small></span></label>' : '');
    AC.ui.openModal({
      title: "删除下载任务",
      body: body,
      actions: [
        { label: "取消", kind: "ghost" },
        {
          label: "确认删除", kind: "danger-solid",
          onClick: (root) => {
            const local = root.querySelector("#delLocalFile");
            const temp = root.querySelector("#delTempFile");
            const localChecked = Boolean(local && local.checked);
            const tempChecked = Boolean(temp && temp.checked);
            ids.forEach((id) => {
              const idx = D.tasks.findIndex((t) => t.id === id);
              if (idx >= 0) D.tasks.splice(idx, 1);
              D.selected.delete(id);
            });
            let suffix = "";
            if (localChecked) suffix += "，并删除本地文件";
            if (tempChecked) suffix += "，并清理临时文件";
            AC.ui.toast("已删除 " + ids.length + " 条任务记录" + suffix + "（模拟）", "success");
            refresh();
          }
        }
      ]
    });
  }
  function pauseAll() {
    let n = 0;
    D.tasks.forEach((t) => { if (pauseOne(t)) n += 1; });
    if (!n) { AC.ui.toast("没有可暂停的任务", "info"); return; }
    AC.ui.toast("已暂停 " + n + " 个任务", "info");
    refresh();
  }
  function resumeAll() {
    let n = 0;
    D.tasks.forEach((t) => { if (resumeOne(t)) n += 1; });
    if (!n) { AC.ui.toast("没有可继续的任务", "info"); return; }
    autoPromote = true;
    schedule();
    AC.ui.toast("已继续 " + n + " 个任务", "success");
    refresh();
  }
  function selectedTasks() {
    return D.tasks.filter((t) => D.selected.has(t.id));
  }

  function handleAction(action, id) {
    const t = D.tasks.find((x) => x.id === id);
    if (action === "clear-filters") {
      D.filter = "all";
      D.search = "";
      render();
      return;
    }
    if (!t) return;
    if (action === "pause") {
      if (pauseOne(t)) { autoPromote = true; schedule(); AC.ui.toast("已暂停：" + t.name, "info"); refresh(); }
    } else if (action === "resume") {
      if (resumeOne(t)) { autoPromote = true; schedule(); AC.ui.toast("已加入调度：" + t.name, "info"); refresh(); }
    } else if (action === "cancel") {
      if (cancelOne(t)) { autoPromote = true; schedule(); AC.ui.toast("已取消并清理临时文件：" + t.name, "info"); refresh(); }
    } else if (action === "delete") {
      openDeleteModal([t.id]);
    } else if (action === "open") {
      AC.ui.toast("已在资源管理器中打开：" + t.target + "（模拟）", "info");
    }
  }

  function init() {
    const bind = (id, fn) => { const el = document.getElementById(id); if (el) el.addEventListener("click", fn); };
    bind("dlPauseAll", pauseAll);
    bind("dlResumeAll", resumeAll);
    bind("dlClearDone", () => {
      const before = D.tasks.length;
      D.tasks = D.tasks.filter((t) => t.state !== "completed");
      D.selected = new Set();
      const n = before - D.tasks.length;
      AC.ui.toast(n ? "已清除 " + n + " 条已完成任务记录" : "没有已完成的任务", n ? "success" : "info");
      refresh();
    });
    bind("dlCancelAll", () => {
      const targets = D.tasks.filter((t) => UNFINISHED.includes(t.state));
      if (!targets.length) { AC.ui.toast("没有未完成的任务", "info"); return; }
      AC.ui.confirmModal({
        title: "取消全部未完成任务",
        body: '<p>将取消 <strong>' + targets.length + '</strong> 个未完成任务。</p><p><strong>取消全部将清理未完成任务的临时文件。</strong>已下载的文件不会被删除，之后可重新下载。</p>',
        confirmLabel: "取消全部", cancelLabel: "保留任务", danger: true,
        onConfirm: () => {
          targets.forEach(cancelOne);
          AC.ui.toast("已取消 " + targets.length + " 个任务并清理临时文件", "info");
          refresh();
        }
      });
    });
    bind("dlSelectVisible", () => {
      visibleTasks().forEach((t) => D.selected.add(t.id));
      render();
    });
    bind("dlClearSelection", () => { D.selected.clear(); render(); });
    bind("dlPauseSel", () => {
      const list = selectedTasks();
      let n = 0;
      list.forEach((t) => { if (pauseOne(t)) n += 1; });
      if (n) { autoPromote = true; schedule(); AC.ui.toast("已暂停所选 " + n + " 个任务", "info"); }
      else AC.ui.toast("所选任务中没有可暂停的任务", "info");
      refresh();
    });
    bind("dlResumeSel", () => {
      const list = selectedTasks();
      let n = 0;
      list.forEach((t) => { if (resumeOne(t)) n += 1; });
      if (n) { autoPromote = true; schedule(); AC.ui.toast("已继续所选 " + n + " 个任务", "success"); }
      else AC.ui.toast("所选任务中没有可继续的任务", "info");
      refresh();
    });
    bind("dlDeleteSel", () => {
      if (!D.selected.size) return;
      openDeleteModal(Array.from(D.selected));
    });
    const filter = document.getElementById("dlFilter");
    if (filter) filter.addEventListener("change", () => { D.filter = filter.value; render(); });
    const search = document.getElementById("dlSearch");
    if (search) search.addEventListener("input", () => { D.search = search.value; render(); });
    const toggle = document.getElementById("dlViewToggle");
    if (toggle) {
      toggle.addEventListener("click", (e) => {
        const btn = e.target instanceof Element ? e.target.closest("button[data-view]") : null;
        if (!btn) return;
        D.view = btn.dataset.view;
        render();
      });
    }
    const container = document.getElementById("dlContainer");
    if (container) {
      container.addEventListener("click", (e) => {
        const t = e.target instanceof Element ? e.target : null;
        if (!t) return;
        const actionEl = t.closest("[data-dl-action]");
        if (actionEl) { handleAction(actionEl.dataset.dlAction, actionEl.dataset.id); return; }
        const th = t.closest("th[data-sort]");
        if (th) {
          const key = th.dataset.sort;
          if (D.sort.key === key) D.sort.dir *= -1; else { D.sort.key = key; D.sort.dir = 1; }
          render();
          return;
        }
        if (t.closest("input[type=checkbox]")) return;
        const row = t.closest("[data-task-row]");
        if (row) {
          const id = row.dataset.taskRow;
          if (D.selected.has(id)) D.selected.delete(id); else D.selected.add(id);
          render();
        }
      });
      container.addEventListener("change", (e) => {
        const t = e.target;
        if (!(t instanceof HTMLInputElement)) return;
        if (t.matches("[data-dl-check-all]")) {
          const list = visibleTasks();
          if (t.checked) list.forEach((x) => D.selected.add(x.id));
          else list.forEach((x) => D.selected.delete(x.id));
          render();
        } else if (t.matches("[data-dl-check]")) {
          if (t.checked) D.selected.add(t.dataset.dlCheck); else D.selected.delete(t.dataset.dlCheck);
          render();
        }
      });
    }
  }

  function resetDemo() {
    D.tasks = AC.data.createTasks();
    D.filter = "all";
    D.search = "";
    D.view = "table";
    D.sort = { key: null, dir: 1 };
    D.selected = new Set();
    autoPromote = false;
    render();
  }

  AC.downloads = {
    init: init,
    render: render,
    enqueue: enqueue,
    schedule: schedule,
    tick: tick,
    resetDemo: resetDemo,
    activeCount: activeCount
  };
})();