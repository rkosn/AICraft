#pragma once

#include <QFutureWatcher>
#include <QObject>
#include <QHash>
#include <QSet>
#include <QStringList>

class DownloadVerificationCoordinator final : public QObject {
    Q_OBJECT
public:
    explicit DownloadVerificationCoordinator(QObject *parent = nullptr) : QObject(parent) {}

    bool verify(int row, const QString &path, const QStringList &metadataFiles);
    bool cancel(int row);
    bool contains(int row) const { return watchers_.contains(row); }

signals:
    void completed(int row, const QString &path, const QStringList &metadataFiles,
                   const QString &sha256, bool canceled);

private:
    QHash<int, QFutureWatcher<QString> *> watchers_;
    QSet<int> canceledRows_;
};
