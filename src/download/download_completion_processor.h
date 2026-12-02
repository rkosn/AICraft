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

enum class DownloadFileFinalizationStatus {
    Placed,
    HtmlResponse,
    HashUnavailable,
    HashMismatch,
    PlacementFailed
};

struct DownloadFileFinalizationResult {
    DownloadFileFinalizationStatus status = DownloadFileFinalizationStatus::PlacementFailed;
    qint64 temporaryBytes = 0;
};

class DownloadCompletionProcessor final {
public:
    static DownloadCompletionDecision processSingle(const DownloadTransferResult &result,
                                                     DownloadTaskController &controller);
    static DownloadCompletionDecision processRange(const RangeTransferResult &result);
    static bool rejectHtmlResponse(const QString &temporaryPath,
                                   const QStringList &metadataFiles);
    static DownloadFileFinalizationResult finalizeFile(const QString &temporaryPath,
                                                       const QString &destination,
                                                       bool overwrite,
                                                       const QString &expectedSha256,
                                                       const QString &actualSha256,
                                                       const QStringList &metadataFiles);
};
