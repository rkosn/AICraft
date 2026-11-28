#pragma once
#include <QByteArray>
#include <QUrl>
#include <QVector>
struct RemoteFile { QString path; qint64 size = -1; QUrl downloadUrl; QString sha256; };
struct FileSelectionSummary { int selectedCount = 0; int unknownSizeCount = 0; qint64 knownBytes = 0; };
bool parseHfTreePage(const QByteArray &json, QVector<RemoteFile> &files);
QUrl nextHfTreePage(const QByteArray &linkHeader);
QUrl huggingFaceResolveUrl(const QString &endpoint, const QString &repository,
                           const QString &revision, const QString &path);
QString safeLeafName(const QString &name);
QString formatFileSize(qint64 size);
QString formatTransferProgress(qint64 received, qint64 total);
QString fileTypeForPath(const QString &path);
QString targetFilePath(const QString &directory, const QString &repository, const QString &relativePath);
bool removeEmptyParentDirectories(const QString &directory, const QString &rootDirectory);
bool isSafeRelativePath(const QString &path);
QString normalizeSha256(const QString &hash);
QString sha256FromHuggingFaceEtag(const QByteArray &etag);
QString huggingFaceListingStatus(int fileCount, bool complete, const QString &failure = {});
FileSelectionSummary summarizeFileSelection(const QVector<RemoteFile> &files, const QVector<int> &selectedIndexes);
