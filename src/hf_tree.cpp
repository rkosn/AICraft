#include "hf_tree.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFileInfo>
#include <QDir>
#include <QRegularExpression>
#include <limits>
#include <utility>
bool parseHfTreePage(const QByteArray &json, QVector<RemoteFile> &files) {
    constexpr qsizetype maxPayloadBytes = 128 * 1024 * 1024;
    constexpr qsizetype maxFilesPerPage = 100000;
    if (json.size() > maxPayloadBytes) return false;
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError || !doc.isArray()) return false;
    const QJsonArray items = doc.array();
    if (items.size() > maxFilesPerPage) return false;
    QVector<RemoteFile> parsed;
    parsed.reserve(items.size());
    for (const auto &value : items) {
        const auto object = value.toObject();
        const QString type = object.value("type").toString(object.value("Type").toString());
        if (type.compare("file", Qt::CaseInsensitive) != 0 &&
            type.compare("blob", Qt::CaseInsensitive) != 0) continue;
        RemoteFile entry;
        entry.path = object.value("path").toString(object.value("Path").toString());
        const QJsonValue size = object.contains("size") ? object.value("size") : object.value("Size");
        if (size.isDouble() && size.toDouble() >= 0)
            entry.size = size.toVariant().toLongLong();
        entry.sha256 = normalizeSha256(object.value("lfs").toObject().value("oid").toString());
        if (entry.sha256.isEmpty()) entry.sha256 = normalizeSha256(object.value("sha256").toString());
        entry.path.replace('\\', '/');
        if (!isSafeRelativePath(entry.path)) continue;
        parsed.append(std::move(entry));
    }
    files += parsed;
    return true;
}
QUrl nextHfTreePage(const QByteArray &header) {
    for (const auto &part : header.split(',')) {
        if (!part.contains("rel=\"next\"")) continue;
        const int start = part.indexOf('<'), end = part.indexOf('>');
        if (start >= 0 && end > start) return QUrl(QString::fromUtf8(part.mid(start + 1, end - start - 1)));
    }
    return {};
}
QUrl huggingFaceResolveUrl(const QString &endpoint, const QString &repository,
                           const QString &revision, const QString &path) {
    const auto encodePath = [](const QString &value) {
        QStringList encodedParts;
        const QStringList parts = value.split('/', Qt::KeepEmptyParts);
        encodedParts.reserve(parts.size());
        for (const QString &part : parts)
            encodedParts.append(QString::fromLatin1(QUrl::toPercentEncoding(part)));
        return encodedParts.join('/');
    };
    const QString url = endpoint + "/" + encodePath(repository) + "/resolve/" +
                        encodePath(revision) + "/" + encodePath(path);
    return QUrl::fromEncoded(url.toUtf8(), QUrl::StrictMode);
}
QString safeLeafName(const QString &name) {
    const QString trimmed = name.trimmed();
    if (trimmed.contains(QRegularExpression(R"(^[A-Za-z]:)"))) return {};
    QString leaf = QFileInfo(QString(trimmed).replace('\\', '/')).fileName();
    for (QChar &character : leaf)
        if (QStringLiteral("<>:\"|?*").contains(character)) character = '_';
    while (leaf.endsWith(' ') || leaf.endsWith('.')) leaf.chop(1);
    if (leaf.isEmpty() || leaf == "." || leaf == "..") return {};
    const QString stem = leaf.section('.', 0, 0).toUpper();
    static const QRegularExpression numberedDevice(R"(^(COM|LPT)[1-9]$)");
    if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" ||
        numberedDevice.match(stem).hasMatch()) return {};
    return leaf;
}
QString normalizeSha256(const QString &hash) {
    QString normalized = hash.trimmed();
    if (normalized.startsWith("sha256:", Qt::CaseInsensitive)) normalized.remove(0, 7);
    normalized = normalized.toLower();
    static const QRegularExpression sha256Pattern("^[0-9a-f]{64}$");
    return sha256Pattern.match(normalized).hasMatch() ? normalized : QString();
}
QString sha256FromHuggingFaceEtag(const QByteArray &etag) {
    QString value = QString::fromLatin1(etag).trimmed();
    if (value.startsWith("W/", Qt::CaseInsensitive)) value.remove(0, 2);
    if (value.size() >= 2 && value.startsWith('"') && value.endsWith('"'))
        value = value.mid(1, value.size() - 2);
    return normalizeSha256(value);
}
QString huggingFaceListingStatus(int fileCount, bool complete, const QString &failure) {
    const int safeCount = qMax(0, fileCount);
    if (complete) {
        return safeCount == 0
            ? QStringLiteral("解析完成，但仓库没有可下载文件；请检查仓库权限或分支。")
            : QString("已加载 Hugging Face 完整清单：%1 个文件。").arg(safeCount);
    }
    if (safeCount == 0)
        return failure.isEmpty() ? QStringLiteral("Hugging Face 文件清单加载失败，未发现文件。")
                                 : QString("Hugging Face 文件清单加载失败：%1").arg(failure);
    QString message = QString("Hugging Face 清单不完整：已加载 %1 个文件。").arg(safeCount);
    if (!failure.isEmpty()) message += failure + "；";
    message += "可手动选择已显示的文件，全选已禁用。";
    return message;
}
QString formatFileSize(qint64 size) {
    if (size < 0) return QStringLiteral("未知");
    constexpr qint64 bytesPerMegabyte = 1024LL * 1024LL;
    constexpr qint64 bytesPerGigabyte = 1024LL * bytesPerMegabyte;
    if (size >= bytesPerGigabyte)
        return QString::number(size / static_cast<double>(bytesPerGigabyte), 'f', 2) + QStringLiteral(" GB");
    return QString::number(size / static_cast<double>(bytesPerMegabyte), 'f', 2) + QStringLiteral(" MB");
}
QString formatTransferProgress(qint64 received, qint64 total) {
    const auto format = [](qint64 bytes) {
        if (bytes < 0) return QStringLiteral("未知");
        constexpr double kib = 1024.0;
        constexpr double mib = kib * 1024.0;
        constexpr double gib = mib * 1024.0;
        if (bytes >= static_cast<qint64>(gib)) return QString::number(bytes / gib, 'f', 2) + " GB";
        if (bytes >= static_cast<qint64>(mib)) return QString::number(bytes / mib, 'f', 2) + " MB";
        if (bytes >= static_cast<qint64>(kib)) return QString::number(bytes / kib, 'f', 2) + " KB";
        return QString::number(bytes) + " B";
    };
    return format(received) + " / " + format(total);
}
QString fileTypeForPath(const QString &path) {
    const QString extension = QFileInfo(path).suffix();
    return extension.isEmpty() ? QStringLiteral("—") : extension.toUpper();
}
bool isSafeRelativePath(const QString &path) {
    if (path.isEmpty() || path.startsWith('/') || path.startsWith('\\') ||
        path.contains(QChar::Null) || (path.size() > 1 && path[1] == ':'))
        return false;
    const QString normalized = QString(path).replace('\\', '/');
    const QStringList components = normalized.split('/', Qt::KeepEmptyParts);
    for (const QString &component : components)
        if (component.isEmpty() || safeLeafName(component) != component) return false;
    return true;
}
QString targetFilePath(const QString &directory, const QString &repository, const QString &relativePath) {
    const QString normalizedRepository = QString(repository).replace('\\', '/');
    if (!normalizedRepository.isEmpty() && !isSafeRelativePath(normalizedRepository)) return {};
    const QString repositoryName = normalizedRepository.section('/', -1);
    const QString relativeTarget = repositoryName.isEmpty()
        ? relativePath : repositoryName + "/" + relativePath;
    if (!isSafeRelativePath(relativeTarget)) return {};
    return QDir(directory).filePath(relativeTarget);
}
bool removeEmptyParentDirectories(const QString &directory, const QString &rootDirectory) {
    QString current = QDir::cleanPath(QFileInfo(directory).absoluteFilePath());
    const QString root = QDir::cleanPath(QFileInfo(rootDirectory).absoluteFilePath());
    if (current.compare(root, Qt::CaseInsensitive) == 0) return true;
    const QString rootPrefix = root.endsWith('/') ? root : root + '/';
    if (!current.startsWith(rootPrefix, Qt::CaseInsensitive)) return true;

    while (current.compare(root, Qt::CaseInsensitive) != 0) {
        QDir currentDirectory(current);
        if (!currentDirectory.exists() || !currentDirectory.isEmpty(QDir::AllEntries | QDir::NoDotAndDotDot))
            break;
        if (!QDir().rmdir(current)) return false;
        current = QDir::cleanPath(QFileInfo(current).dir().absolutePath());
    }
    return true;
}
FileSelectionSummary summarizeFileSelection(const QVector<RemoteFile> &files,
                                            const QVector<int> &selectedIndexes) {
    FileSelectionSummary summary;
    summary.selectedCount = selectedIndexes.size();
    for (int index : selectedIndexes) {
        if (index < 0 || index >= files.size()) continue;
        if (files[index].size < 0) {
            ++summary.unknownSizeCount;
        } else if (summary.knownBytes <= std::numeric_limits<qint64>::max() - files[index].size) {
            summary.knownBytes += files[index].size;
        } else {
            summary.unknownSizeCount = summary.selectedCount;
            summary.knownBytes = 0;
            break;
        }
    }
    return summary;
}
