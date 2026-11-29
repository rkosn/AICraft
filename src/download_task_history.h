#pragma once

#include "download_job.h"

#include <QSettings>
#include <QVector>
#include <optional>

struct DownloadTaskHistoryRecord {
    QString name;
    QString source;
    QString progress;
    QString state;
    QString destination;
    QString transferred;
    QString speed;
    QString addedAt;
    std::optional<DownloadJob> job;
};

QVector<DownloadTaskHistoryRecord> loadDownloadTaskHistory(QSettings &settings);
void saveDownloadTaskHistory(QSettings &settings,
                             const QVector<DownloadTaskHistoryRecord> &records);
