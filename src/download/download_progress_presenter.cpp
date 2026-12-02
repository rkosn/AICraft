#include "download_progress_presenter.h"

#include "../ui/download_task_widgets.h"
#include "../common/app_settings.h"
#include "../repository/hf_tree.h"

#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTimer>
#include <utility>

namespace {
QString formatRemainingTime(qint64 bytesRemaining, double bytesPerSecond) {
    if (bytesRemaining <= 0 || bytesPerSecond <= 0.0) return {};
    const qint64 seconds = qint64(double(bytesRemaining) / bytesPerSecond);
    if (seconds >= 86400) return QString("%1天%2小时").arg(seconds / 86400).arg((seconds % 86400) / 3600);
    if (seconds >= 3600) return QString("%1小时%2分").arg(seconds / 3600).arg((seconds % 3600) / 60);
    if (seconds >= 60) return QString("%1分%2秒").arg(seconds / 60).arg(seconds % 60);
    return QString("%1秒").arg(seconds);
}
}

DownloadProgressPresenter::DownloadProgressPresenter(QTableWidget *taskTable, QObject *parent)
    : QObject(parent), taskTable_(taskTable), refreshTimer_(new QTimer(this)) {
    refreshTimer_->setObjectName("taskUiRefreshTimer");
    refreshTimer_->setSingleShot(true);
    refreshTimer_->setInterval(250);
    connect(refreshTimer_, &QTimer::timeout, this, &DownloadProgressPresenter::flush);
}

void DownloadProgressPresenter::queue(int row, qint64 received, qint64 total,
                                      double networkBytesPerSecond, int activeRequests,
                                      int requestBudget) {
    if (!taskTable_ || row < 0 || row >= taskTable_->rowCount()) return;
    pending_.insert(row, {received, total, networkBytesPerSecond});
    if (!refreshTimer_->isActive()) {
        refreshTimer_->setInterval(refreshInterval(activeRequests, requestBudget));
        refreshTimer_->start();
    }
    emit historySaveRequested();
}

void DownloadProgressPresenter::clearPending() {
    pending_.clear();
    refreshTimer_->stop();
}

void DownloadProgressPresenter::stop() {
    clearPending();
}

int DownloadProgressPresenter::pendingCount() const {
    return pending_.size();
}

int DownloadProgressPresenter::refreshInterval(int activeRequests, int requestBudget) {
    if (requestBudget <= 0 || activeRequests <= 0) return 250;
    const int load = qMin(activeRequests, requestBudget);
    return 250 + (750 * load) / requestBudget;
}

void DownloadProgressPresenter::flush() {
    if (!taskTable_ || pending_.isEmpty()) return;
    const auto updates = std::move(pending_);
    pending_.clear();
    const bool wasEnabled = taskTable_->updatesEnabled();
    taskTable_->setUpdatesEnabled(false);
    auto setTextIfChanged = [](QTableWidgetItem *item, const QString &text) {
        if (item && item->text() != text) item->setText(text);
    };
    for (auto it = updates.cbegin(); it != updates.cend(); ++it) {
        const int row = it.key();
        if (row < 0 || row >= taskTable_->rowCount()) continue;
        const Update &update = it.value();
        const qint64 total = update.total;
        const QString completion = total > 0
            ? QString::number(qBound(0, int(double(update.received) * 100.0 / double(total)), 100)) + "%"
            : QString("—");
        const QString remaining = total > update.received
            ? formatRemainingTime(total - update.received, update.networkBytesPerSecond) : QString();
        setTextIfChanged(taskTable_->item(row, 2), completion);
        setTextIfChanged(taskTable_->item(row, 5), formatTransferProgress(update.received, total));
        setTextIfChanged(taskTable_->item(row, 6), formatDownloadSpeed(update.networkBytesPerSecond));
        setTextIfChanged(taskTable_->item(row, 8), remaining.isEmpty() ? QString("—") : remaining);
    }
    taskTable_->setUpdatesEnabled(wasEnabled);
}
