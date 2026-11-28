#pragma once
#include <QByteArray>
#include <QVector>
#include "hf_tree.h"
inline constexpr int kModelScopeTreeEntryLimit = 3000;
inline constexpr int kModelScopeTreeRequestLimit = 5000;
bool modelScopeTreeNeedsSplit(int entryCount);
bool modelScopeTreePageIsIncomplete(int entryCount, bool recursive);
QString modelScopePartialQueueMessage(int queuedCount, int duplicateSkipped);
QString modelScopeTreeProgressMessage(int requestCount, int fileCount);
QUrl modelScopeTreeUrl(const QString &repository, const QString &revision,
                       const QString &root, bool recursive);
bool parseModelScopeTree(const QByteArray &json, QVector<RemoteFile> &files,
                         QStringList *directories = nullptr, int *entryCount = nullptr);
QUrl modelScopeResolveUrl(const QString &repository, const QString &revision,
                          const QString &path);
bool findModelScopeFileMetadata(const QByteArray &json, const QString &path,
                                RemoteFile &metadata);
bool findModelScopeFileSize(const QByteArray &json, const QString &path, qint64 &size,
                            QString *sha256 = nullptr);
