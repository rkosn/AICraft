#pragma once

#include <QString>
#include <QStringList>

namespace ComfyPluginUtils {

struct Repository {
    QString cloneUrl;
    QString name;
    QString error;
};

bool parseRepository(const QString &input, Repository &repository);
QStringList gitArguments(const QStringList &arguments, bool proxyEnabled,
                         const QString &proxyUrl);
QStringList requirementFiles(const QString &pluginPath);
bool isGitRepository(const QString &pluginPath);

}
