#include "download_task_controller.h"
#include "network_error.h"

#include <algorithm>
#include <utility>

DownloadTaskSelectionActions DownloadTaskController::selectionActions(const QStringList &states) {
    DownloadTaskSelectionActions actions;
    actions.canRemove = !states.isEmpty();
    actions.canPause = !actionableSelection(states, DownloadTaskAction::Pause).isEmpty();
    actions.canContinue = !actionableSelection(states, DownloadTaskAction::Continue).isEmpty();
    for (const QString &state : states)
        actions.canRemove &= state != "校验中" && state != "取消中";
    return actions;
}

QVector<int> DownloadTaskController::actionableSelection(const QStringList &states,
                                                          DownloadTaskAction action) {
    QVector<int> rows;
    for (int row = 0; row < states.size(); ++row) {
        const QString &state = states[row];
        const bool actionable = action == DownloadTaskAction::Pause
            ? state == "下载中" || state == "排队中" || state.startsWith("等待自动重试") ||
              state == "正在跟随安全重定向…"
            : action == DownloadTaskAction::Continue
                ? state == "已暂停" || state == "已取消" || state.startsWith("失败") ||
                  state.startsWith("上次运行中断")
                : state != "校验中" && state != "取消中";
        if (actionable) rows.append(row);
    }
    return rows;
}

DownloadTaskRemovalPlan DownloadTaskController::removalPlan(const QVector<int> &rows,
                                                             const QStringList &states) {
    DownloadTaskRemovalPlan plan;
    if (rows.size() != states.size()) {
        plan.blockedByActiveOperation = true;
        return plan;
    }
    for (int i = 0; i < rows.size(); ++i) {
        if (states[i] == "校验中" || states[i] == "取消中") {
            plan.blockedByActiveOperation = true;
            plan.rows.clear();
            return plan;
        }
        plan.rows.append(rows[i]);
    }
    return plan;
}

QString DownloadTaskController::removalConfirmationText(int count) {
    return QString("删除选中的 %1 条任务记录和未完成的临时下载文件？活动下载会立即停止。")
        .arg(qMax(0, count));
}

QVector<int> DownloadTaskController::restartableRows(const QStringList &states) {
    return actionableSelection(states, DownloadTaskAction::Continue);
}

QString DownloadTaskController::startAllSummary(int started, int duplicateSkipped) {
    if (started && duplicateSkipped)
        return QString("已开始 %1 个任务；重复目标已跳过 %2 项。").arg(started).arg(duplicateSkipped);
    if (started) return QString("已开始 %1 个任务。").arg(started);
    if (duplicateSkipped)
        return QString("重复目标已跳过 %1 项；活动或已完成任务已跳过。").arg(duplicateSkipped);
    return "没有可开始的任务；活动或已完成任务已跳过。";
}

DownloadTaskRowRemap DownloadTaskController::remapRemainingJobs(
    const QHash<int, DownloadJob> &jobsByOldRow, int oldRowCount,
    const QSet<int> &removedRows) {
    DownloadTaskRowRemap result;
    result.oldToNew.resize(qMax(0, oldRowCount));
    result.oldToNew.fill(-1);
    int nextRow = 0;
    for (int oldRow = 0; oldRow < result.oldToNew.size(); ++oldRow) {
        if (removedRows.contains(oldRow)) continue;
        result.oldToNew[oldRow] = nextRow;
        if (jobsByOldRow.contains(oldRow)) {
            DownloadJob job = jobsByOldRow.value(oldRow);
            job.row = nextRow;
            result.jobsByNewRow.insert(nextRow, std::move(job));
        }
        ++nextRow;
    }
    return result;
}

DownloadTaskClearFinishedPlan DownloadTaskController::clearFinishedPlan(const QStringList &states) {
    DownloadTaskClearFinishedPlan plan;
    for (int row = 0; row < states.size(); ++row) {
        const QString &state = states[row];
        if (state == "下载中" || state == "校验中" || state == "取消中" || state == "排队中" ||
            state == "已暂停" || state.startsWith("等待自动重试")) {
            plan.blockedByActiveTasks = true;
            plan.rows.clear();
            return plan;
        }
        if (state == "完成" || state == "已取消") plan.rows.append(row);
    }
    std::reverse(plan.rows.begin(), plan.rows.end());
    return plan;
}

void DownloadTaskController::setGloballyPaused(bool paused) {
    globallyPaused_ = paused;
}

void DownloadTaskController::toggleGlobalPause() {
    globallyPaused_ = !globallyPaused_;
    if (globallyPaused_) resumedDuringGlobalPause_.clear();
}

bool DownloadTaskController::isTaskPaused(int row) const {
    return individuallyPaused_.contains(row) ||
           (globallyPaused_ && !resumedDuringGlobalPause_.contains(row));
}

void DownloadTaskController::pauseTask(int row) {
    individuallyPaused_.insert(row);
}

void DownloadTaskController::resumeTask(int row, bool activeTransfer) {
    individuallyPaused_.remove(row);
    if (globallyPaused_ && activeTransfer) resumedDuringGlobalPause_.insert(row);
}

void DownloadTaskController::remapRows(const QVector<int> &oldToNew) {
    QSet<int> remappedIndividual;
    for (const int oldRow : individuallyPaused_) {
        if (oldRow >= 0 && oldRow < oldToNew.size() && oldToNew[oldRow] >= 0)
            remappedIndividual.insert(oldToNew[oldRow]);
    }
    individuallyPaused_ = remappedIndividual;

    QSet<int> remappedGlobalResume;
    for (const int oldRow : resumedDuringGlobalPause_) {
        if (oldRow >= 0 && oldRow < oldToNew.size() && oldToNew[oldRow] >= 0)
            remappedGlobalResume.insert(oldToNew[oldRow]);
    }
    resumedDuringGlobalPause_ = remappedGlobalResume;

    QHash<int, int> remappedRetries;
    for (auto it = retryCounts_.cbegin(); it != retryCounts_.cend(); ++it) {
        if (it.key() >= 0 && it.key() < oldToNew.size() && oldToNew[it.key()] >= 0)
            remappedRetries.insert(oldToNew[it.key()], it.value());
    }
    retryCounts_ = remappedRetries;

    QQueue<DownloadJob> remappedQueue;
    while (!pending_.isEmpty()) {
        DownloadJob job = pending_.dequeue();
        if (job.row < 0 || job.row >= oldToNew.size() || oldToNew[job.row] < 0) continue;
        job.row = oldToNew[job.row];
        remappedQueue.enqueue(std::move(job));
    }
    pending_ = std::move(remappedQueue);
}

bool DownloadTaskController::canStart(int maximumCount) const {
    return !globallyPaused_ && activeCount() < maximumCount && !pending_.isEmpty();
}

bool DownloadTaskController::takeNextForStart(int maximumCount, DownloadJob &job) {
    if (!canStart(maximumCount)) return false;
    job = pending_.dequeue();
    activeRows_.insert(job.row);
    return true;
}

void DownloadTaskController::releaseActiveSlot(int row) {
    activeRows_.remove(row);
}

int DownloadTaskController::recordRetry(int row) {
    const int attempt = retryCounts_.value(row) + 1;
    retryCounts_.insert(row, attempt);
    return attempt;
}

int DownloadTaskController::retryDelay(int row, QNetworkReply::NetworkError error, int httpStatus) {
    if (!shouldRetryDownload(error, httpStatus, retryCount(row))) return 0;
    return 500 * recordRetry(row);
}

bool DownloadTaskController::containsQueuedRow(int row) const {
    for (const DownloadJob &job : pending_)
        if (job.row == row) return true;
    return false;
}

void DownloadTaskController::removeQueuedRow(int row) {
    QSet<int> rows{row};
    removeQueuedRows(rows);
}

void DownloadTaskController::removeQueuedRows(const QSet<int> &rows) {
    QQueue<DownloadJob> remaining;
    while (!pending_.isEmpty()) {
        DownloadJob job = pending_.dequeue();
        if (!rows.contains(job.row)) remaining.enqueue(std::move(job));
    }
    pending_ = std::move(remaining);
}
