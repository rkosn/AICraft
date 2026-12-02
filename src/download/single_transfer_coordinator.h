#pragma once

#include "download_transfer_session.h"

#include <QHash>
#include <QObject>

class SingleTransferCoordinator final : public QObject {
    Q_OBJECT
public:
    explicit SingleTransferCoordinator(QNetworkAccessManager *network, QObject *parent = nullptr);

    DownloadTransferSession *start(const DownloadJob &job, const QString &temporaryPath,
                                   const QString &etagPath, const QByteArray &authorizationHeader,
                                   bool paused = false);
    DownloadTransferSession *session(int row) const { return sessions_.value(row); }
    QList<DownloadTransferSession *> sessions() const { return sessions_.values(); }
    int activeCount() const { return sessions_.size(); }
    void cancelAll(bool preservePartial = false);
    void forget(int row, bool preservePartial = false);
    void shutdown();

signals:
    void progress(int row, qint64 received, qint64 total,
                  double networkSpeed, double diskSpeed);
    void completed(DownloadTransferSession *session, const DownloadTransferResult &result);

private:
    QNetworkAccessManager *network_ = nullptr;
    QHash<int, DownloadTransferSession *> sessions_;
};
