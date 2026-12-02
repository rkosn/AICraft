#include "range_transfer_coordinator.h"

#include "download_host_profile.h"

#include <QNetworkAccessManager>
#include <QSettings>

RangeTransferCoordinator::RangeTransferCoordinator(QNetworkAccessManager *network, QSettings *settings,
                                                   QObject *parent)
    : QObject(parent), network_(network), settings_(settings) {}

RangeTransferSession *RangeTransferCoordinator::start(
    const DownloadJob &job, int threadCount, const QHash<QByteArray, QByteArray> &headers) {
    if (!network_ || sessions_.contains(job.row)) return nullptr;

    const QString downloadHost = job.url.host().toLower();
    QSettings defaultSettings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
    QSettings &settings = settings_ ? *settings_ : defaultSettings;
    const DownloadHostProfile hostProfile = DownloadHostProfileStore::load(
        settings, downloadHost, threadCount);
    auto *session = new RangeTransferSession(network_, job, job.destination + ".part", threadCount,
                                             headers, hostProfile.rangeLimit, hostProfile.known, this);
    sessions_.insert(job.row, session);
    connect(session, &RangeTransferSession::ioMetrics, this,
            [this](int row, qint64, qint64 written, double networkSpeed, double diskSpeed) {
        emit progress(row, written, networkSpeed, diskSpeed);
    });
    connect(session, &RangeTransferSession::throttled, this,
            [this, downloadHost](int, int, int limit, const QString &host, double networkSpeed) {
        const QString normalizedHost = host.trimmed().toLower();
        QSettings defaultSettings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
        QSettings &settings = settings_ ? *settings_ : defaultSettings;
        DownloadHostProfileStore::record(settings, normalizedHost, limit, networkSpeed, true);
        if (normalizedHost != downloadHost)
            DownloadHostProfileStore::record(settings, downloadHost, limit, networkSpeed, true);
    });
    connect(session, &RangeTransferSession::finished, this,
            [this, session, downloadHost](const RangeTransferResult &result) {
        if (sessions_.value(result.job.row) != session) return;
        sessions_.remove(result.job.row);
        if (result.success && !result.unsupportedRange && !result.canceled && !result.throttled) {
            const QString host = result.connectionHost.toLower();
            QSettings defaultSettings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
            QSettings &settings = settings_ ? *settings_ : defaultSettings;
            DownloadHostProfileStore::record(settings, host, result.maximumObservedRequests,
                                              result.networkBytesPerSecond, false);
            if (host != downloadHost)
                DownloadHostProfileStore::record(settings, downloadHost,
                                                  result.maximumObservedRequests,
                                                  result.networkBytesPerSecond, false);
        }
        emit completed(result);
        session->deleteLater();
    });
    session->start();
    return session;
}

int RangeTransferCoordinator::activeRequestCount() const {
    int count = 0;
    for (const auto *session : sessions_) if (session) count += session->activeRequestCount();
    return count;
}

qint64 RangeTransferCoordinator::stop(int row) {
    auto *session = sessions_.take(row);
    if (!session) return 0;
    const qint64 received = session->receivedBytes();
    disconnect(session, nullptr, this, nullptr);
    connect(session, &RangeTransferSession::shutdownComplete, session, &QObject::deleteLater);
    session->shutdown(false);
    return received;
}

void RangeTransferCoordinator::setPaused(int row, bool paused) {
    if (auto *session = sessions_.value(row)) session->setPaused(paused);
}

void RangeTransferCoordinator::cancelAll() {
    const auto activeSessions = sessions_.values();
    for (auto *session : activeSessions) if (session) session->cancel();
}

void RangeTransferCoordinator::shutdown() {
    const auto activeSessions = sessions_.values();
    sessions_.clear();
    for (auto *session : activeSessions) {
        if (!session) continue;
        disconnect(session, nullptr, this, nullptr);
        session->shutdown();
    }
}
