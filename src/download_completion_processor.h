#pragma once

#include "download_transfer_session.h"
#include "range_transfer_session.h"
#include "download_task_controller.h"

#include <QStringList>

enum class DownloadCompletionAction {
    Retry,
    Requeue,
    Paused,
    Canceled,
    FallbackToSingle,
    Failed,
    Verify
};

struct DownloadCompletionDecision {
    DownloadCompletionAction action = DownloadCompletionAction::Failed;
    DownloadJob job;
    QString temporaryPath;
    QString status;
    QString progress;
    QStringList metadataFiles;
    int retryDelayMs = 0;
};

class DownloadCompletionProcessor final {
public:
    static DownloadCompletionDecision processSingle(const DownloadTransferResult &result,
                                                     DownloadTaskController &controller);
    static DownloadCompletionDecision processRange(const RangeTransferResult &result);
};
