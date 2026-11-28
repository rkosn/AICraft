#pragma once

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>

inline bool appendAppLogEntry(const QString &filePath, const QString &event,
                              const QString &details) {
    const QFileInfo info(filePath);
    if (!QDir().mkpath(info.absolutePath())) return false;
    QFile file(filePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) return false;
    QString safeDetails = details;
    safeDetails.replace('\r', ' ');
    safeDetails.replace('\n', ' ');
    const QByteArray line = QDateTime::currentDateTime().toString(Qt::ISODateWithMs).toUtf8()
        + " [" + event.toUtf8() + "] " + safeDetails.toUtf8() + "\n";
    return file.write(line) == line.size();
}

inline QString appLogFilePath() {
    const QString root = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    return root.isEmpty() ? QString() : QDir(root).filePath("logs/aicraft.log");
}
