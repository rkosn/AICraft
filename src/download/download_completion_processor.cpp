#include "download_completion_processor.h"

#include "file_io.h"
#include "hf_tree.h"
#include "network_error.h"
#include "network_request.h"

#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <utility>

namespace {
void removeFiles(const QString &temporaryPath, const QStringList &metadataFiles) {
    QFile::remove(temporaryPath);
    for (const QString &metadata : metadataFiles) QFile::remove(metadata);
}

DownloadCompletionDecision failed(DownloadJob job, const QString &temporaryPath,
                                   const QStringList &metadataFiles, const QString &message,
                                   bool removeTemporaryFiles) {
    if (removeTemporaryFiles) removeFiles(temporaryPath, metadataFiles);
    DownloadCompletionDecision decision;
    decision.action = DownloadCompletionAction::Failed;
    decision.job = std::move(job);
    decision.temporaryPath = temporaryPath;
    decision.status = message;
    return decision;
}
}

DownloadCompletionDecision DownloadCompletionProcessor::processSingle(
    const DownloadTransferResult &result, DownloadTaskController &controller) {
    DownloadJob job = result.job;
    const QStringList metadataFiles{result.etagPath};
    const auto fail = [&job, &result, &metadataFiles](const QString &message, bool cleanup) {
        return failed(job, result.temporaryPath, metadataFiles, message, cleanup);
    };

    if (result.httpStatus >= 300 && result.httpStatus < 400 &&
        result.redirectPolicy == int(QNetworkRequest::ManualRedirectPolicy) && !result.canceled) {
        const auto redirect = advanceSafeDownloadRedirect(job.url, job.redirectCount, result.httpStatus,
                                                           result.replyUrl.resolved(result.redirectTarget));
        QFile partial(result.temporaryPath);
        const bool rewound = partial.open(QIODevice::ReadWrite) &&
                             partial.resize(result.responseOffset) && partial.flush();
        partial.close();
        if (rewound && !result.redirectTarget.isEmpty() && redirect == DownloadRedirectDecision::Follow) {
            DownloadCompletionDecision decision;
            decision.action = DownloadCompletionAction::Requeue;
            decision.job = std::move(job);
            decision.temporaryPath = result.temporaryPath;
            decision.status = "正在跟随安全重定向…";
            return decision;
        }
        return fail("失败：下载重定向地址不安全、无效或超过 5 次。", true);
    }
    if (result.paused) {
        DownloadCompletionDecision decision;
        decision.action = DownloadCompletionAction::Paused;
        decision.job = std::move(job);
        decision.temporaryPath = result.temporaryPath;
        decision.progress = formatTransferProgress(QFileInfo(result.temporaryPath).size(), result.job.size);
        decision.status = "已暂停";
        return decision;
    }
    if (result.invalidRange || result.writeFailed)
        return fail(result.invalidRange
                        ? "失败：服务器返回的 Content-Range 与请求区间不匹配，临时文件已丢弃。"
                        : "失败：写入下载文件失败，请检查磁盘空间和目录权限。", true);
    if (result.canceled) {
        DownloadCompletionDecision decision;
        decision.action = DownloadCompletionAction::Canceled;
        decision.job = std::move(job);
        decision.temporaryPath = result.temporaryPath;
        decision.status = "已取消";
        return decision;
    }
    if (result.networkError != QNetworkReply::NoError) {
        const int delay = controller.retryDelay(job.row, result.networkError, result.httpStatus);
        if (delay > 0) {
            DownloadCompletionDecision decision;
            decision.action = DownloadCompletionAction::Retry;
            decision.job = std::move(job);
            decision.temporaryPath = result.temporaryPath;
            decision.retryDelayMs = delay;
            decision.status = QString("等待自动重试（%1/3）").arg(controller.retryCount(result.job.row));
            return decision;
        }
        return fail(networkFailureMessage("下载失败", result.replyUrl, result.httpStatus,
                                          result.errorString), true);
    }
    if (result.contentType.contains("text/html") || result.contentType.contains("application/json"))
        return fail("失败：服务器返回网页或 API 数据，不是模型文件", true);
    if (result.job.size >= 0 && QFileInfo(result.temporaryPath).size() != result.job.size)
        return fail("失败：文件大小校验不匹配", true);
    if (startsWithHtmlDocument(result.temporaryPath))
        return fail("失败：服务器返回网页内容，不是模型文件", true);

    DownloadCompletionDecision decision;
    decision.action = DownloadCompletionAction::Verify;
    decision.job = std::move(job);
    decision.temporaryPath = result.temporaryPath;
    decision.metadataFiles = metadataFiles;
    return decision;
}

DownloadCompletionDecision DownloadCompletionProcessor::processRange(const RangeTransferResult &result) {
    DownloadCompletionDecision decision;
    decision.job = result.job;
    decision.temporaryPath = result.temporaryPath;
    decision.metadataFiles = {result.temporaryPath + ".chunks.json"};
    if (result.unsupportedRange) {
        QFile::remove(result.temporaryPath + ".chunks.json");
        decision.action = DownloadCompletionAction::FallbackToSingle;
        decision.status = "服务器不支持分块，改用单连接下载";
        return decision;
    }
    if (result.canceled) {
        removeFiles(result.temporaryPath, decision.metadataFiles);
        decision.action = DownloadCompletionAction::Canceled;
        decision.status = "已取消";
        return decision;
    }
    if (!result.success) {
        QString message = result.error;
        if (result.job.source == "ModelScope") {
            static const QRegularExpression statusPattern("HTTP (\\d{3})");
            const auto match = statusPattern.match(message);
            if (match.hasMatch()) message = modelScopeDownloadFailureMessage(match.captured(1).toInt(), message);
        }
        decision.action = DownloadCompletionAction::Failed;
        decision.status = "失败：" + message;
        return decision;
    }
    if (result.job.size >= 0 && QFileInfo(result.temporaryPath).size() != result.job.size)
        return failed(result.job, result.temporaryPath, decision.metadataFiles,
                      "失败：分块文件大小校验不匹配", true);
    if (startsWithHtmlDocument(result.temporaryPath))
        return failed(result.job, result.temporaryPath, decision.metadataFiles,
                      "失败：服务器返回网页内容，不是模型文件", true);
    decision.action = DownloadCompletionAction::Verify;
    return decision;
}

DownloadFileFinalizationResult DownloadCompletionProcessor::finalizeFile(
    const QString &temporaryPath, const QString &destination, bool overwrite,
    const QString &expectedSha256, const QString &actualSha256,
    const QStringList &metadataFiles) {
    DownloadFileFinalizationResult result;
    result.temporaryBytes = QFileInfo(temporaryPath).size();
    if (startsWithHtmlDocument(temporaryPath)) {
        result.status = DownloadFileFinalizationStatus::HtmlResponse;
    } else if (!expectedSha256.isEmpty() && actualSha256.isEmpty()) {
        result.status = DownloadFileFinalizationStatus::HashUnavailable;
    } else if (!expectedSha256.isEmpty() &&
               actualSha256.compare(expectedSha256, Qt::CaseInsensitive) != 0) {
        result.status = DownloadFileFinalizationStatus::HashMismatch;
    } else if (!placeDownloadedFile(temporaryPath, destination, overwrite)) {
        result.status = DownloadFileFinalizationStatus::PlacementFailed;
    } else {
        result.status = DownloadFileFinalizationStatus::Placed;
        for (const QString &metadata : metadataFiles) QFile::remove(metadata);
        return result;
    }
    removeFiles(temporaryPath, metadataFiles);
    return result;
}

bool DownloadCompletionProcessor::rejectHtmlResponse(const QString &temporaryPath,
                                                     const QStringList &metadataFiles) {
    if (!startsWithHtmlDocument(temporaryPath)) return false;
    removeFiles(temporaryPath, metadataFiles);
    return true;
}
