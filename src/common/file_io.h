#pragma once

#include <QIODevice>
#include <QFile>
#include <QFileInfo>
#include <QUuid>

inline bool writeAll(QIODevice &device, const QByteArray &bytes) {
    qsizetype offset = 0;
    while (offset < bytes.size()) {
        const qint64 written = device.write(bytes.constData() + offset, bytes.size() - offset);
        if (written <= 0) return false;
        offset += written;
    }
    return true;
}

inline bool placeDownloadedFile(const QString &temporaryPath, const QString &destination,
                               bool overwrite) {
    if (!QFileInfo::exists(destination)) return QFile::rename(temporaryPath, destination);
    if (!overwrite) return false;

    const QString backupPath = destination + ".aicraft-backup-" +
                               QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!QFile::rename(destination, backupPath)) return false;
    if (!QFile::rename(temporaryPath, destination)) {
        QFile::rename(backupPath, destination);
        return false;
    }
    QFile::remove(backupPath);
    return true;
}

inline bool startsWithHtmlDocument(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return false;
    QByteArray prefix = file.read(512);
    if (prefix.startsWith("\xEF\xBB\xBF")) prefix.remove(0, 3);
    prefix = prefix.trimmed().toLower();
    return prefix.startsWith("<!doctype html") || prefix.startsWith("<html") ||
           prefix.startsWith("<head") || prefix.startsWith("<body");
}
