#include "range_transfer_session.h"

#include "download_resource_policy.h"

#include <QNetworkAccessManager>

RangeTransferSession::RangeTransferSession(QNetworkAccessManager *network, DownloadJob job,
                                           QString temporaryPath, int threadCount,
                                           QHash<QByteArray, QByteArray> headers,
                                           int maximumActiveRequests, bool startAtMaximum,
                                           QObject *parent)
    : QObject(parent), job_(std::move(job)) {
    worker_ = new RangeDownloader(network, job_.url, std::move(temporaryPath), job_.size,
                                  threadCount, std::move(headers), this,
                                  maximumActiveRequests, startAtMaximum);
    connect(worker_, &RangeDownloader::ioMetrics, this,
            [this](qint64 received, qint64 written, double diskSpeed) {
        const qint64 elapsed = ioTimer_.restart();
        const qint64 delta = qMax<qint64>(0, received - previousNetworkBytes_);
        const double sample = elapsed > 0 ? double(delta) * 1000.0 / double(elapsed) : 0.0;
        smoothedNetworkSpeed_ = DownloadResourcePolicy::smoothDownloadSpeed(smoothedNetworkSpeed_, sample);
        previousNetworkBytes_ = received;
        emit ioMetrics(job_.row, received, written, smoothedNetworkSpeed_, diskSpeed);
    });
    connect(worker_, &RangeDownloader::throttled, this,
            [this](int status, int limit, const QString &host) {
        throttled_ = true;
        emit throttled(job_.row, status, limit, host, smoothedNetworkSpeed_);
    });
    connect(worker_, &RangeDownloader::finished, this,
            [this](bool success, bool unsupported, bool canceled, const QString &error) {
        RangeTransferResult result;
        result.job = job_;
        result.temporaryPath = job_.destination + ".part";
        result.success = success;
        result.unsupportedRange = unsupported;
        result.canceled = canceled;
        result.error = error;
        result.connectionHost = worker_->connectionHost();
        result.maximumObservedRequests = worker_->maximumObservedActiveRequestCount();
        result.throttled = throttled_;
        result.networkBytesPerSecond = smoothedNetworkSpeed_;
        emit finished(result);
    });
    connect(worker_, &RangeDownloader::shutdownComplete, this, &RangeTransferSession::shutdownComplete);
}

void RangeTransferSession::start() {
    ioTimer_.start();
    worker_->start();
}

void RangeTransferSession::setPaused(bool paused) { worker_->setPaused(paused); }
void RangeTransferSession::cancel() { worker_->cancel(); }
void RangeTransferSession::shutdown(bool waitForPendingWrite) { worker_->shutdown(waitForPendingWrite); }
qint64 RangeTransferSession::receivedBytes() const { return worker_->receivedBytes(); }
int RangeTransferSession::activeRequestCount() const { return worker_->activeRequestCount(); }
