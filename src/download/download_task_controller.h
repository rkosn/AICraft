#pragma once

#include "download_job.h"

#include <QHash>
#include <QNetworkReply>
#include <QQueue>
#include <QSet>
#include <QStringList>
#include <QVector>

struct DownloadTaskSelectionActions {
    bool canPause = false;
    bool canContinue = false;
    bool canRemove = false;
};

enum class DownloadTaskAction { Pause, Continue, Remove };

struct DownloadTaskRemovalPlan {
    QVector<int> rows;
    bool blockedByActiveOperation = false;
};

struct DownloadTaskRowRemap {
    QVector<int> oldToNew;
    QHash<int, DownloadJob> jobsByNewRow;
};

struct DownloadTaskClearFinishedPlan {
    QVector<int> rows;
    bool blockedByActiveTasks = false;
};

class DownloadTaskController final {
public:
    static DownloadTaskSelectionActions selectionActions(const QStringList &states);
    static QVector<int> actionableSelection(const QStringList &states, DownloadTaskAction action);
    static DownloadTaskRemovalPlan removalPlan(const QVector<int> &rows,
                                               const QStringList &states);
    static QString removalConfirmationText(int count);
    static QVector<int> restartableRows(const QStringList &states);
    static QString startAllSummary(int started, int duplicateSkipped);
    static DownloadTaskRowRemap remapRemainingJobs(const QHash<int, DownloadJob> &jobsByOldRow,
                                                   int oldRowCount,
                                                   const QSet<int> &removedRows);
    static DownloadTaskClearFinishedPlan clearFinishedPlan(const QStringList &states);
    bool isGloballyPaused() const { return globallyPaused_; }
    void setGloballyPaused(bool paused);
    void toggleGlobalPause();
    void clearGlobalResumeExceptions() { resumedDuringGlobalPause_.clear(); }
    bool isTaskPaused(int row) const;
    void pauseTask(int row);
    void resumeTask(int row, bool activeTransfer);
    void remapRows(const QVector<int> &oldToNew);

    bool canStart(int maximumCount) const;
    bool takeNextForStart(int maximumCount, DownloadJob &job);
    void releaseActiveSlot(int row);
    int activeCount() const { return activeRows_.size(); }
    int retryCount(int row) const { return retryCounts_.value(row); }
    int recordRetry(int row);
    int retryDelay(int row, QNetworkReply::NetworkError error, int httpStatus);
    int clearRetryCount(int row) { return retryCounts_.take(row); }
    bool hasPending() const { return !pending_.isEmpty(); }
    int pendingCount() const { return pending_.size(); }
    const DownloadJob &firstPending() const { return pending_.head(); }
    void enqueue(const DownloadJob &job) { pending_.enqueue(job); }
    void prepend(const DownloadJob &job) { pending_.prepend(job); }
    DownloadJob takeNext() { return pending_.dequeue(); }
    bool containsQueuedRow(int row) const;
    void removeQueuedRow(int row);
    void removeQueuedRows(const QSet<int> &rows);

private:
    QQueue<DownloadJob> pending_;
    QSet<int> activeRows_;
    QSet<int> resumedDuringGlobalPause_;
    QSet<int> individuallyPaused_;
    QHash<int, int> retryCounts_;
    bool globallyPaused_ = false;
};
