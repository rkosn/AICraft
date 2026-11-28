#pragma once
#include <QByteArray>
#include <QVector>
#include <QStringList>
#include "hf_tree.h"
bool parseCivitaiFiles(const QByteArray &json, QVector<RemoteFile> &files,
                       QStringList *versionNames = nullptr);
QString civitaiDownloadFileName(const QByteArray &contentDisposition, const QString &fallback);
QString civitaiModelDisplayName(const QByteArray &json);
