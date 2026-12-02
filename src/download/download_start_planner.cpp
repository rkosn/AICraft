#include "download_start_planner.h"

#include "download_resource_policy.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>

namespace {
qint64 resumedBytes(const DownloadJob &job, const QString &temporaryPath) {
    if (job.size <= 0) return 0;
    qint64 downloaded = 0;
    QFile chunkStateFile(temporaryPath + ".chunks.json");
    if (chunkStateFile.open(QIODevice::ReadOnly)) {
        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(chunkStateFile.readAll(), &parseError);
        const QJsonObject state = document.object();
        const int savedThreads = state.value("threads").toInt();
        const QJsonArray progress = state.value("progress").toArray();
        const qint64 segmentSize = DownloadResourcePolicy::rangeSegmentSize(job.size, savedThreads);
        bool validState = parseError.error == QJsonParseError::NoError &&
            state.value("size").toVariant().toLongLong() == job.size &&
            progress.size() == DownloadResourcePolicy::rangeSegmentCount(job.size, savedThreads);
        for (int i = 0; validState && i < progress.size(); ++i) {
            const qint64 segmentStart = qint64(i) * segmentSize;
            const qint64 segmentLength = qMin(segmentSize, job.size - segmentStart);
            const qint64 received = progress[i].toVariant().toLongLong();
            if (!progress[i].isDouble() || received < 0 || received > segmentLength) validState = false;
            else downloaded += received;
        }
        return validState ? downloaded : 0;
    }
    if (!QFileInfo::exists(temporaryPath + ".chunks.json") &&
        QFileInfo::exists(temporaryPath + ".etag"))
        return qMax<qint64>(0, QFileInfo(temporaryPath).size());
    return 0;
}
}

DownloadStartPlan DownloadStartPlanner::plan(const DownloadJob &job, const QString &temporaryPath,
                                             qint64 availableDiskBytes, int configuredThreads,
                                             int requestBudget, int maximumFiles,
                                             bool rangedDownloadsDisabled) {
    DownloadStartPlan result;
    result.resumedBytes = resumedBytes(job, temporaryPath);
    if (job.size > 0 && availableDiskBytes >= 0 &&
        !DownloadResourcePolicy::hasEnoughDiskSpace(availableDiskBytes, job.size, result.resumedBytes)) {
        result.mode = DownloadStartMode::InsufficientDiskSpace;
        result.remainingBytes = DownloadResourcePolicy::remainingDownloadBytes(job.size, result.resumedBytes);
        return result;
    }

    result.rangeThreads = DownloadResourcePolicy::rangeThreadCount(
        job.size, configuredThreads, requestBudget, maximumFiles);
    const bool hasChunkState = QFileInfo::exists(temporaryPath + ".chunks.json");
    if (job.size >= DownloadResourcePolicy::rangeThresholdBytes() && result.rangeThreads > 1 &&
        !rangedDownloadsDisabled && (!QFileInfo::exists(temporaryPath) || hasChunkState))
        result.mode = DownloadStartMode::Ranged;
    return result;
}
