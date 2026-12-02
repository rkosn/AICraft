#include "download_verification_coordinator.h"

#include "../common/file_integrity.h"

#include <QtConcurrent/QtConcurrentRun>

bool DownloadVerificationCoordinator::verify(int row, const QString &path,
                                              const QStringList &metadataFiles) {
    if (row < 0 || path.isEmpty() || watchers_.contains(row)) return false;

    auto *watcher = new QFutureWatcher<QString>(this);
    watchers_.insert(row, watcher);
    connect(watcher, &QFutureWatcher<QString>::finished, this,
            [this, row, path, metadataFiles, watcher] {
        const QString hash = watcher->result();
        watchers_.remove(row);
        const bool canceled = canceledRows_.remove(row);
        watcher->deleteLater();
        emit completed(row, path, metadataFiles, hash, canceled);
    });
    watcher->setFuture(QtConcurrent::run([path] { return sha256File(path); }));
    return true;
}

bool DownloadVerificationCoordinator::cancel(int row) {
    if (!watchers_.contains(row)) return false;
    canceledRows_.insert(row);
    return true;
}
