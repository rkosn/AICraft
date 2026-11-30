#pragma once

#include <QString>
#include <QStringList>

class ComfyDependencyInstaller;

struct ComfyPluginDependencyInstall {
    enum class Status { Ready, InvalidPlugin, NoRequirements, MissingPython, AlreadyRunning };
    Status status = Status::InvalidPlugin;
    QString name;
    QString pluginPath;
    QString pythonPath;
    QStringList arguments;
};

struct ComfyPluginDependencyCompletion {
    QString pluginPath;
    QString statusMessage;
    bool shouldOfferDirectory = false;
};

class ComfyPluginDependencyCoordinator final {
public:
    static ComfyPluginDependencyInstall prepare(const QString &name,
                                                const QString &customNodesPath,
                                                const QString &pythonPath,
                                                const ComfyDependencyInstaller *installer);
    static bool start(const ComfyPluginDependencyInstall &install,
                      ComfyDependencyInstaller *installer);
    static ComfyPluginDependencyCompletion complete(const QString &name,
        const QString &customNodesPath, bool success, bool canceled, bool failedToStart,
        const QString &failureSummary, bool offerDirectory);
};
