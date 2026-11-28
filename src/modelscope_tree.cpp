#include "modelscope_tree.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>
#include <QUrlQuery>
#include <QStringList>
#include <utility>

namespace {
bool fileArrayFromObject(const QJsonObject &object, QJsonArray &items) {
    for (const QString &key : {QStringLiteral("Files"), QStringLiteral("files")}) {
        const QJsonValue value = object.value(key);
        if (value.isArray()) { items = value.toArray(); return true; }
        if (!value.isObject()) continue;

        const QJsonObject nested = value.toObject();
        for (const QString &listKey : {QStringLiteral("FileList"), QStringLiteral("Files"),
                                       QStringLiteral("files"), QStringLiteral("fileList")}) {
            if (nested.value(listKey).isArray()) {
                items = nested.value(listKey).toArray();
                return true;
            }
        }
    }
    return false;
}

bool isSafeModelScopeRelativePath(QString path) {
    path.replace('\\', '/');
    return isSafeRelativePath(path);
}
}

bool modelScopeTreeNeedsSplit(int entryCount) {
    return entryCount >= kModelScopeTreeEntryLimit;
}

bool modelScopeTreePageIsIncomplete(int entryCount, bool recursive) {
    return !recursive && modelScopeTreeNeedsSplit(entryCount);
}

QString modelScopePartialQueueMessage(int queuedCount, int duplicateSkipped) {
    if (queuedCount <= 0)
        return duplicateSkipped > 0 ? "重复目标已在队列中，没有重复启动任务。" : "请先选择文件。";
    QString message = QString("ModelScope 清单不完整，已按手动选择加入 %1 个文件。")
                          .arg(queuedCount);
    if (duplicateSkipped > 0)
        message += QString("%1 个重复目标已跳过。").arg(duplicateSkipped);
    return message;
}

QString modelScopeTreeProgressMessage(int requestCount, int fileCount) {
    return QString("正在加载 ModelScope 文件清单…已读取 %1 个目录请求，发现 %2 个文件。")
        .arg(qMax(0, requestCount)).arg(qMax(0, fileCount));
}

QUrl modelScopeTreeUrl(const QString &repository, const QString &revision,
                       const QString &root, bool recursive) {
    QUrl url("https://www.modelscope.cn/api/v1/models/" + repository + "/repo/files");
    QUrlQuery query;
    query.addQueryItem("Revision", revision);
    query.addQueryItem("Recursive", recursive ? "true" : "false");
    if (!root.isEmpty()) query.addQueryItem("Root", root);
    url.setQuery(query);
    return url;
}

QUrl modelScopeResolveUrl(const QString &repository, const QString &revision,
                          const QString &path) {
    const auto encodePath = [](const QString &value) {
        QStringList encodedParts;
        for (const QString &part : value.split('/', Qt::KeepEmptyParts))
            encodedParts.append(QString::fromLatin1(QUrl::toPercentEncoding(part)));
        return encodedParts.join('/');
    };
    const QString encoded = "https://www.modelscope.cn/models/" + encodePath(repository) +
                            "/resolve/" + encodePath(revision) + "/" + encodePath(path);
    return QUrl::fromEncoded(encoded.toUtf8(), QUrl::StrictMode);
}

bool parseModelScopeTree(const QByteArray &json, QVector<RemoteFile> &files,
                         QStringList *directories, int *entryCount) {
    constexpr qsizetype maxPayloadBytes = 128 * 1024 * 1024;
    constexpr qsizetype maxFilesPerPage = 100000;
    if (json.size() > maxPayloadBytes) return false;

    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError) return false;

    QJsonArray items;
    if (document.isArray()) {
        items = document.array();
    } else if (document.isObject()) {
        const QJsonObject root = document.object();
        const QJsonValue success = root.contains("Success") ? root.value("Success")
                                                              : root.value("success");
        if (success.isBool() && !success.toBool()) return false;
        const QJsonValue dataValue = root.value("Data").isObject() ? root.value("Data")
                                                                    : root.value("data");
        const QJsonObject data = dataValue.isObject() ? dataValue.toObject() : root;
        if (!fileArrayFromObject(data, items)) return false;
    } else {
        return false;
    }
    if (items.size() > maxFilesPerPage) return false;
    if (entryCount) *entryCount = items.size();

    QVector<RemoteFile> parsed;
    parsed.reserve(items.size());
    for (const QJsonValue &value : items) {
        if (!value.isObject()) continue;
        const QJsonObject item = value.toObject();
        const QString type = item.value("Type").toString(item.value("type").toString());
        if (type.compare("tree", Qt::CaseInsensitive) == 0 ||
            type.compare("directory", Qt::CaseInsensitive) == 0 ||
            type.compare("folder", Qt::CaseInsensitive) == 0) {
            QString path = item.value("Path").toString(item.value("path").toString());
            path.replace('\\', '/');
            while (path.endsWith('/')) path.chop(1);
            if (directories && isSafeModelScopeRelativePath(path) && !path.isEmpty() &&
                !directories->contains(path)) directories->append(path);
            continue;
        }
        if (!type.isEmpty() && type.compare("blob", Qt::CaseInsensitive) != 0 &&
            type.compare("file", Qt::CaseInsensitive) != 0) continue;

        RemoteFile entry;
        entry.path = item.value("Path").toString(item.value("path").toString());
        entry.path.replace('\\', '/');
        if (!isSafeModelScopeRelativePath(entry.path)) continue;
        const QJsonValue size = item.contains("Size") ? item.value("Size") : item.value("size");
        if (size.isDouble() && size.toDouble() >= 0)
            entry.size = size.toVariant().toLongLong();
        for (const QString &key : {QStringLiteral("Sha256"), QStringLiteral("SHA256"),
                                   QStringLiteral("sha256")}) {
            entry.sha256 = normalizeSha256(item.value(key).toString());
            if (!entry.sha256.isEmpty()) break;
        }
        parsed.append(std::move(entry));
    }

    files += parsed;
    return true;
}

bool findModelScopeFileMetadata(const QByteArray &json, const QString &path,
                                RemoteFile &metadata) {
    QVector<RemoteFile> files;
    if (!parseModelScopeTree(json, files)) return false;
    for (const RemoteFile &entry : files) {
        if (entry.path == path) {
            metadata = entry;
            return true;
        }
    }
    return false;
}

bool findModelScopeFileSize(const QByteArray &json, const QString &path, qint64 &size,
                            QString *sha256) {
    RemoteFile metadata;
    if (!findModelScopeFileMetadata(json, path, metadata) || metadata.size < 0) return false;
    size = metadata.size;
    if (sha256) *sha256 = metadata.sha256;
    return true;
}
