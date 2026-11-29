#pragma once

#include "download_job.h"
#include "range_downloader.h"

#include <QObject>
#include <QElapsedTimer>
#include <QSharedPointer>

struct RangeTransferResult {
    DownloadJob job;
    QString temporaryPath;
    bool success = false;
    bool unsupportedRange = false;
    bool canceled = false;
    QString error;
    QString connectionHost;
    int maximumObservedRequests = 0;
    bool throttled = false;
    double networkBytesPerSecond = 0.0;
};

class RangeTransferSession final : public QObject {
    Q_OBJECT
public:
    RangeTransferSession(QNetworkAccessManager *network, DownloadJob job, QString temporaryPath,
                         int threadCount, QHash<QByteArray, QByteArray> headers,
                         int maximumActiveRequests, bool startAtMaximum,
                         QObject *parent = nullptr);
    void start();
    void setPaused(bool paused);
    void cancel();
    void shutdown(bool waitForPendingWrite = false);
    qint64 receivedBytes() const;
    int activeRequestCount() const;

signals:
    void ioMetrics(int row, qint64 networkReceived, qint64 diskWritten,
                   double networkBytesPerSecond, double diskWriteBytesPerSecond);
    void throttled(int row, int httpStatus, int recommendedRequestLimit,
                   const QString &host, double networkBytesPerSecond);
    void finished(const RangeTransferResult &result);
    void shutdownComplete();

private:
    DownloadJob job_;
    RangeDownloader *worker_ = nullptr;
    QElapsedTimer ioTimer_;
    qint64 previousNetworkBytes_ = 0;
    double smoothedNetworkSpeed_ = 0.0;
    bool throttled_ = false;
};
