(function () {
  "use strict";
  const { $, $$ } = AC.util;
  const S = AC.state;

  function bindNavigation() {
    $$(".nav-item[data-nav]").forEach((btn) => {
      btn.addEventListener("click", () => {
        const page = btn.dataset.nav;
        if (page && page !== S.page) AC.setPage(page);
      });
    });
  }

  function bindModal() {
    const close = $("#modalClose");
    if (close) close.addEventListener("click", () => AC.ui.closeModal());
    const backdrop = $("#modalBackdrop");
    if (backdrop) {
      backdrop.addEventListener("mousedown", (e) => {
        if (e.target === backdrop) AC.ui.closeModal();
      });
    }
    document.addEventListener("keydown", (e) => {
      if (e.key === "Escape" && backdrop && !backdrop.hidden) AC.ui.closeModal();
    });
  }

  function bindStatusBar() {
    const logBtn = $("#statusOpenLog");
    if (logBtn) logBtn.addEventListener("click", () => AC.settings.showRecentLog());
  }

  function startDownloadTimer() {
    // 每 500ms 推进 0.45s 的模拟下载量 ≈ 0.9 倍实时速度，数值变化清晰但不会很快跑完
    setInterval(() => {
      if (document.hidden) return;
      AC.downloads.tick();
    }, 500);
  }

  function init() {
    bindNavigation();
    bindModal();
    bindStatusBar();

    AC.models.init();
    AC.downloads.init();
    AC.plugins.init();
    AC.settings.init();

    AC.setTheme(S.theme);
    AC.setPage(S.page);
    AC.models.syncOptionsUI();
    AC.downloads.render();
    AC.plugins.render();
    AC.settings.render();

    startDownloadTimer();
  }

  if (document.readyState === "loading") {
    document.addEventListener("DOMContentLoaded", init);
  } else {
    init();
  }
})();