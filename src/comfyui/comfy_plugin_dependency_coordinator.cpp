#include "comfy_plugin_dependency_coordinator.h"

#include "comfy_dependency_installer.h"
#include "comfy_plugin_utils.h"
#include "hf_tree.h"

#include <QDir>
#include <QFileInfo>

ComfyPluginDependencyInstall ComfyPluginDependencyCoordinator::prepare(
    const QString &name, const QString &customNodesPath, const QString &pythonPath,
    const ComfyDependencyInstaller *installer) {
    ComfyPluginDependencyInstall result;
    if (name.isEmpty() || safeLeafName(name) != name) return result;
    result.name = name;
    result.pluginPath = QDir(customNodesPath).filePath(name);
    if (installer && installer->isRunning(name)) {
        result.status = ComfyPluginDependencyInstall::Status::AlreadyRunning;
        return result;
    }
    const QStringList requirements = ComfyPluginUtils::requirementFiles(result.pluginPath);
    if (requirements.isEmpty()) {
        result.status = ComfyPluginDependencyInstall::Status::NoRequirements;
        return result;
    }
    result.pythonPath = pythonPath.trimmed();
    if (result.pythonPath.isEmpty() || !QFileInfo(result.pythonPath).isFile()) {
        result.status = ComfyPluginDependencyInstall::Status::MissingPython;
        return result;
    }
    result.arguments = {"-m", "pip", "--disable-pip-version-check", "--no-input", "install"};
    for (const QString &file : requirements)
        result.arguments << "-r" << QDir(result.pluginPath).filePath(file);
    result.status = ComfyPluginDependencyInstall::Status::Ready;
    return result;
}

bool ComfyPluginDependencyCoordinator::start(const ComfyPluginDependencyInstall &install,
                                             ComfyDependencyInstaller *installer) {
    return install.status == ComfyPluginDependencyInstall::Status::Ready && installer &&
           installer->start(install.name, install.pythonPath, install.arguments, install.pluginPath);
}
