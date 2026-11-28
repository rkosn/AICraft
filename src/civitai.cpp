#include "civitai.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QUrl>
bool parseCivitaiFiles(const QByteArray &json, QVector<RemoteFile> &files,
                       QStringList *versionNames) {
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject()) return false;
    const auto root = doc.object();
    QJsonArray versions = root.value("modelVersions").toArray();
    if (versions.isEmpty() && root.contains("files")) versions.append(root);
    for (const auto &versionValue : versions) {
        const auto version = versionValue.toObject();
        const QString versionName = version.value("name").toString(version.value("id").toVariant().toString());
        if (versionNames && !versionName.isEmpty() && !versionNames->contains(versionName))
            versionNames->append(versionName);
        for (const auto &fileValue : version.value("files").toArray()) {
            const auto item = fileValue.toObject();
            RemoteFile file;
            file.path = versionName.isEmpty() ? item.value("name").toString() : versionName + "/" + item.value("name").toString();
            const double kb = item.value("sizeKB").toDouble(-1);
            if (kb >= 0) file.size = qint64(kb * 1024.0);
            file.sha256 = normalizeSha256(item.value("hashes").toObject().value("SHA256").toString());
            file.downloadUrl = QUrl(item.value("downloadUrl").toString());
            if (isSafeRelativePath(file.path) && file.downloadUrl.isValid()) files.append(file);
        }
    }
    return true;
}

QString civitaiDownloadFileName(const QByteArray &contentDisposition, const QString &fallback) {
    const QString header = QString::fromLatin1(contentDisposition);
    static const QRegularExpression extended(R"(filename\*\s*=\s*(?:UTF-8'')?([^;]+))",
                                              QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression regular(R"rx(filename\s*=\s*(?:"([^"]*)"|([^;]+)))rx",
                                             QRegularExpression::CaseInsensitiveOption);
    QString candidate;
    const auto extendedMatch = extended.match(header);
    if (extendedMatch.hasMatch()) {
        QString encoded = extendedMatch.captured(1).trimmed();
        if (encoded.size() >= 2 && encoded.startsWith('"') && encoded.endsWith('"'))
            encoded = encoded.mid(1, encoded.size() - 2);
        candidate = QUrl::fromPercentEncoding(encoded.toLatin1());
    } else {
        const auto match = regular.match(header);
        if (match.hasMatch()) candidate = (match.captured(1).isEmpty() ? match.captured(2) : match.captured(1)).trimmed();
    }
    const QString safeCandidate = safeLeafName(candidate);
    return safeCandidate.isEmpty() ? safeLeafName(fallback) : safeCandidate;
}

QString civitaiModelDisplayName(const QByteArray &json) {
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) return {};
    const QJsonObject root = document.object();
    const QString nestedName = root.value("model").toObject().value("name").toString().trimmed();
    return nestedName.isEmpty() ? root.value("name").toString().trimmed() : nestedName;
}
