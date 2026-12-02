#pragma once

#include "../download/download_job.h"

#include <QUrl>

class DownloadLinkRefresher final {
public:
    static QUrl refresh(const DownloadJob &job);
};
