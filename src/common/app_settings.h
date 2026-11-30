#pragma once

#include <QSettings>
#include <QString>
#include <QUrl>
#include <QUrlQuery>
#include <QDir>
#include <QHash>
#include <QSet>
#include <QStandardPaths>
#include <QVector>
#include <algorithm>

inline QSet<int> remapRowSet(const QSet<int> &values, const QVector<int> &oldToNew) {
    QSet<int> remapped;
    for (int oldRow : values) {
        if (oldRow >= 0 && oldRow < oldToNew.size() && oldToNew[oldRow] >= 0)
            remapped.insert(oldToNew[oldRow]);
    }
    return remapped;
}

inline QHash<int, int> remapRowCounts(const QHash<int, int> &values,
                                     const QVector<int> &oldToNew) {
    QHash<int, int> remapped;
    for (auto it = values.cbegin(); it != values.cend(); ++it) {
        if (it.key() >= 0 && it.key() < oldToNew.size() && oldToNew[it.key()] >= 0)
            remapped.insert(oldToNew[it.key()], it.value());
    }
    return remapped;
}

inline void saveDownloadDirectory(QSettings &settings, const QString &directory) {
    settings.setValue(QStringLiteral("downloadDirectory"), directory.trimmed());
}

inline QString defaultDownloadDirectory() {
    const QString downloads = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    return downloads.isEmpty() ? QDir::home().filePath(QStringLiteral("Downloads"))
                               : QDir::cleanPath(downloads);
}

inline QString effectiveDownloadDirectory(const QString &configuredDirectory) {
    const QString configured = configuredDirectory.trimmed();
    if (configured.isEmpty()) return defaultDownloadDirectory();
    const QString normalized = QDir::cleanPath(QDir::fromNativeSeparators(configured));
    const QString tempRoot = QDir::cleanPath(QDir::fromNativeSeparators(QDir::tempPath()));
    if (normalized.compare(tempRoot, Qt::CaseInsensitive) == 0 ||
        normalized.startsWith(tempRoot + QLatin1Char('/'), Qt::CaseInsensitive))
        return defaultDownloadDirectory();
    return configured;
}

inline bool hasEnoughAvailableSpace(qint64 availableBytes, qint64 requiredBytes) {
    return requiredBytes <= 0 || availableBytes >= requiredBytes;
}

inline QString formatDownloadSpeed(double bytesPerSecond) {
    const double speed = std::max(0.0, bytesPerSecond);
    constexpr double kib = 1024.0;
    constexpr double mib = kib * 1024.0;
    constexpr double gib = mib * 1024.0;
    if (speed >= gib) return QString::number(speed / gib, 'f', 1) + " GB/s";
    if (speed >= mib) return QString::number(speed / mib, 'f', 1) + " MB/s";
    if (speed >= kib) return QString::number(speed / kib, 'f', 1) + " KB/s";
    return QString::number(speed, 'f', 0) + " B/s";
}

inline bool sameWindowsPath(const QString &left, const QString &right) {
    return QDir::cleanPath(left).replace('/', '\\').compare(
        QDir::cleanPath(right).replace('/', '\\'), Qt::CaseInsensitive) == 0;
}

inline bool isActiveDownloadState(const QString &state) {
    return state == QStringLiteral("排队中") || state == QStringLiteral("下载中") ||
           state == QStringLiteral("已暂停") || state == QStringLiteral("校验中") ||
           state == QStringLiteral("取消中") ||
           state.startsWith(QStringLiteral("等待自动重试"));
}

inline bool isSafeToPersistDownloadUrl(const QUrl &url) {
    if (!url.isValid() || !url.userInfo().isEmpty()) return false;
    const QUrlQuery query(url);
    for (const auto &item : query.queryItems()) {
        const QString key = item.first.toLower();
        for (const QString &sensitive : {QStringLiteral("token"), QStringLiteral("key"),
                                         QStringLiteral("secret"), QStringLiteral("sig"),
                                         QStringLiteral("auth"), QStringLiteral("password"),
                                         QStringLiteral("credential")})
            if (key.contains(sensitive)) return false;
    }
    return true;
}

inline QString taskSourceLabel(const QString &source, const QString &endpoint) {
    if (source != QStringLiteral("Hugging Face")) return source;
    const QUrl url(endpoint);
    return url.isValid() && !url.host().isEmpty()
        ? source + QStringLiteral(" · ") + url.host() : source;
}
