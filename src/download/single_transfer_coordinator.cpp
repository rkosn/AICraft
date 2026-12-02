#include "single_transfer_coordinator.h"

#include <utility>

SingleTransferCoordinator::SingleTransferCoordinator(QNetworkAccessManager *network, QObject *parent)
    : QObject(parent), network_(network) {}

DownloadTransferSession *SingleTransferCoordinator::start(
    const DownloadJob &job, const QString &temporaryPath, const QString &etagPath,
    const QByteArray &authorizationHeader, bool paused) {
    if (!network_ || sessions_.contains(job.row)) return nullptr;
    auto *session = new DownloadTransferSession(network_, job, temporaryPath, etagPath, this);
    connect(session, &DownloadTransferSession::progress, this, &SingleTransferCoordinator::progress);
    connect(session, &DownloadTransferSession::completed, this,
            [this, session, row = job.row](const DownloadTransferResult &result) {
        if (sessions_.value(row) == session) sessions_.remove(row);
        emit completed(session, result);
        session->deleteLater();
    });
    sessions_.insert(job.row, session);
    if (!session->start(authorizationHeader)) {
        sessions_.remove(job.row);
        disconnect(session, nullptr, this, nullptr);
        session->deleteLater();
        return nullptr;
    }
    if (paused) session->setPaused(true);
    return session;
}

void SingleTransferCoordinator::cancelAll(bool preservePartial) {
    const auto activeSessions = sessions_.values();
    for (auto *session : activeSessions)
        if (session) session->cancel(preservePartial);
}

void SingleTransferCoordinator::forget(int row, bool preservePartial) {
    auto *session = sessions_.take(row);
    if (!session) return;
    disconnect(session, nullptr, this, nullptr);
    session->cancel(preservePartial);
    session->deleteLater();
}

void SingleTransferCoordinator::shutdown() {
    const auto activeSessions = sessions_.values();
    sessions_.clear();
    for (auto *session : activeSessions) {
        if (!session) continue;
        disconnect(session, nullptr, this, nullptr);
        session->cancel(true);
    }
}
