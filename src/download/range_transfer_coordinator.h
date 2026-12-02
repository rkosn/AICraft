#pragma once

#include "range_transfer_session.h"

#include <QHash>
#include <QObject>

class QNetworkAccessManager;
class QSettings;

class RangeTransferCoordinator final : public QObject {
    Q_OBJECT
public:
    explicit RangeTransferCoordinator(QNetworkAccessManager *network, QSettings *settings = nullptr,
                                     QObject *parent = nullptr);

    RangeTransferSession *start(const DownloadJob &job, int threadCount,
                                const QHash<QByteArray, QByteArray> &headers);
    RangeTransferSession *session(int row) const { return sessions_.value(row); }
    QList<RangeTransferSession *> sessions() const { return sessions_.values(); }
    QList<int> rows() const { return sessions_.keys(); }
    int activeCount() const { return sessions_.size(); }
    int activeRequestCount() const;
    qint64 stop(int row);
    void setPaused(int row, bool paused);
    void cancelAll();
    void shutdown();

signals:
    void progress(int row, qint64 diskWritten, double networkSpeed, double diskSpeed);
    void completed(const RangeTransferResult &result);

private:
    QNetworkAccessManager *network_ = nullptr;
    QSettings *settings_ = nullptr;
    QHash<int, RangeTransferSession *> sessions_;
};
