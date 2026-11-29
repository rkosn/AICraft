#pragma once

#include <QString>
#include <QUrl>

struct DownloadJob {
    QString path;
    QString destination;
    QUrl url;
    qint64 size = -1;
    int row = -1;
    bool overwrite = false;
    QString source;
    QString repository;
    QString revision;
    QString sha256;
    int redirectCount = 0;
};
