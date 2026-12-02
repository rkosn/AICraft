#pragma once

#include "download_job.h"

#include <QString>

enum class DownloadStartMode { SingleConnection, Ranged, InsufficientDiskSpace };

struct DownloadStartPlan {
    DownloadStartMode mode = DownloadStartMode::SingleConnection;
    int rangeThreads = 1;
    qint64 resumedBytes = 0;
    qint64 remainingBytes = -1;
};

class DownloadStartPlanner final {
public:
    static DownloadStartPlan plan(const DownloadJob &job, const QString &temporaryPath,
                                  qint64 availableDiskBytes, int configuredThreads,
                                  int requestBudget, int maximumFiles,
                                  bool rangedDownloadsDisabled);
};
