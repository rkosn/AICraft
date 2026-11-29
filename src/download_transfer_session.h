#pragma once

#include "download_job.h"

#include <QObject>
#include <QFile>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QElapsedTimer>

struct DownloadTransferResult {
    DownloadJob job;
    QString temporaryPath;
    QString etagPath;
    QNetworkReply::NetworkError networkError = QNetworkReply::NoError;
    int httpStatus = 0;
    QString errorString;
    QString contentType;
    QUrl replyUrl;
    QUrl redirectTarget;
    int redirectPolicy = 0;
    qint64 responseOffset = 0;
    bool canceled = false;
    bool paused = false;
    bool invalidRange = false;
    bool writeFailed = false;
};

class DownloadTransferSession final : public QObject {
    Q_OBJECT
public:
    DownloadTransferSession(QNetworkAccessManager *network, DownloadJob job,
                            QString temporaryPath, QString etagPath, QObject *parent = nullptr);
    bool start(const QByteArray &authorizationHeader);
    void setPaused(bool paused);
    void cancel(bool preservePartial = true);
    void pauseForResume();
    bool isFinished() const { return finished_; }
    QNetworkReply *reply() const { return reply_; }
    QFile *file() const { return file_; }
    qint64 bytesWritten() const;

signals:
    void progress(int row, qint64 received, qint64 total, double networkSpeed, double diskSpeed);
    void completed(const DownloadTransferResult &result);

private:
    void writeAvailable();
    void finish();

    QNetworkAccessManager *network_ = nullptr;
    DownloadJob job_;
    QString temporaryPath_;
    QString etagPath_;
    QFile *file_ = nullptr;
    QNetworkReply *reply_ = nullptr;
    QElapsedTimer timer_;
    qint64 responseOffset_ = 0;
    qint64 previousNetworkBytes_ = 0;
    qint64 previousDiskBytes_ = 0;
    double networkSpeed_ = 0.0;
    double diskSpeed_ = 0.0;
    bool rangeValidated_ = false;
    bool discardBody_ = false;
    bool canceled_ = false;
    bool paused_ = false;
    bool flowPaused_ = false;
    bool preservePartial_ = true;
    bool invalidRange_ = false;
    bool writeFailed_ = false;
    bool resume_ = false;
    bool finished_ = false;
    qint64 startingOffset_ = 0;
};

Q_DECLARE_METATYPE(DownloadTransferResult)
