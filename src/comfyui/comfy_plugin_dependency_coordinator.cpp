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

ComfyPluginDependencyCompletion ComfyPluginDependencyCoordinator::complete(
    const QString &name, const QString &customNodesPath, bool success, bool canceled,
    bool failedToStart, const QString &failureSummary, bool offerDirectory) {
    ComfyPluginDependencyCompletion result;
    result.pluginPath = QDir(customNodesPath).filePath(name);
    result.shouldOfferDirectory = offerDirectory && success;
    if (failedToStart)
        result.statusMessage = "无法启动指定的 ComfyUI Python，请确认路径有效且该环境可以运行。 ";
    else if (canceled)
        result.statusMessage = "已取消插件依赖安装：" + name;
    else if (success)
        result.statusMessage = "插件依赖安装完成：" + name;
    else
        result.statusMessage = "插件依赖安装失败：" + name + "。" + failureSummary;
    return result;
}
