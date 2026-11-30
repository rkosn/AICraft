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

class ComfyPluginDependencyCoordinator final {
public:
    static ComfyPluginDependencyInstall prepare(const QString &name,
                                                const QString &customNodesPath,
                                                const QString &pythonPath,
                                                const ComfyDependencyInstaller *installer);
    static bool start(const ComfyPluginDependencyInstall &install,
                      ComfyDependencyInstaller *installer);
};
