#include "mainwindow.h"
#include "../comfyui/comfy_dependency_installer.h"
#include "../comfyui/comfy_plugin_utils.h"
#include "../comfyui/comfy_plugin_page.h"
#include "../comfyui/comfy_plugin_search_coordinator.h"
#include "../comfyui/comfy_plugin_repository_coordinator.h"
#include "../comfyui/comfy_plugin_dependency_coordinator.h"
#include "../repository/hf_tree.h"

#include <QCheckBox>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QStackedWidget>
#include <QUrl>

void MainWindow::searchComfyPlugins() {
    const QString term = pluginSearch_->text().trimmed();
    if (term.isEmpty()) { status_->setText("请输入插件名称或关键词。 "); return; }
    if(term.startsWith("git clone ",Qt::CaseInsensitive)||term.startsWith("https://",Qt::CaseInsensitive)) {
        installComfyPlugin(term);
        return;
    }
    comfyPluginPage_->clearSearchResults();
    status_->setText("正在搜索 GitHub 与 GitLab 公开仓库…");
    pluginSearchCoordinator_->search(term);
}

void MainWindow::refreshComfyPlugins() {
    const QString root = QDir(comfyRoot_->text().trimmed()).filePath("custom_nodes");
    QDir directory(root);
    QVector<InstalledComfyPlugin> plugins;
    if (directory.exists()) {
        for (const QString &name : directory.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            const QString path = directory.filePath(name);
            plugins.append({name, path,
                QFileInfo(path).lastModified().toString("yyyy-MM-dd HH:mm:ss"),
                !ComfyPluginUtils::requirementFiles(path).isEmpty(),
                ComfyPluginUtils::isGitRepository(path),
                pluginRepositoryCoordinator_->isUpdating(name),
                dependencyInstaller_->isRunning(name)});
        }
    }
    comfyPluginPage_->setInstalledPlugins(plugins, comfyPluginSortColumn_, comfyPluginSortOrder_);
}

void MainWindow::installComfyPluginDependencies(const QString &name) {
    const QString customNodesPath = QDir(comfyRoot_->text().trimmed()).filePath("custom_nodes");
    const auto install = ComfyPluginDependencyCoordinator::prepare(
        name, customNodesPath, comfyPython_->text(), dependencyInstaller_);
    using Status = ComfyPluginDependencyInstall::Status;
    if (install.status == Status::InvalidPlugin) {
        comfyPluginPage_->showInstallNotice(name, "依赖安装状态：失败", "找不到插件目录或插件名称无效。");
        return;
    }
    if (install.status == Status::AlreadyRunning) {
        comfyPluginPage_->showInstallNotice(name, "依赖安装状态：进行中", "该插件的依赖安装任务已在运行。");
        return;
    }
    if (install.status == Status::NoRequirements) {
        status_->setText("该插件没有 requirements.txt 或 requirements*.txt，无需安装依赖。");
        comfyPluginPage_->showInstallNotice(
            name, "依赖安装状态：无需安装", "仓库没有 requirements.txt 或 requirements*.txt。");
        if (openInstallDialogAfterDependencies_.remove(name))
            showInstalledPluginDialog(name, install.pluginPath);
        return;
    }
    if (install.status == Status::MissingPython) {
        openInstallDialogAfterDependencies_.remove(name);
        promptForComfyPythonPath();
        return;
    }
    comfyPluginPage_->beginDependencyInstall(name);
    status_->setText("正在为插件安装 Python 依赖："+name+"…");
    if (!ComfyPluginDependencyCoordinator::start(install, dependencyInstaller_)) {
        status_->setText("该插件的依赖安装任务已在运行。 ");
        return;
    }
    refreshComfyPlugins();
}

void MainWindow::cancelComfyPluginDependencies() {
    if(!dependencyInstaller_||dependencyInstaller_->activeCount()==0)return;
    dependencyInstaller_->cancelAll();
    comfyPluginPage_->cancelDependencyInstall();
    status_->setText("正在取消插件依赖安装…");
}

void MainWindow::showComfyDependencyOutput(const QString &name,const QString &text) {
    comfyPluginPage_->appendDependencyOutput(name, text);
    QString visibleText=text;
    visibleText.replace('\r','\n');
    const QStringList lines=visibleText.split(QRegularExpression("[\\r\\n]+"),Qt::SkipEmptyParts);
    if(!lines.isEmpty())status_->setText(QString("依赖安装（%1）：%2").arg(name,lines.last().trimmed().left(140)));
}

void MainWindow::finishComfyDependencyUi(const QString &name,bool success,bool canceled,
                                         bool failedToStart,const QString &failureSummary) {
    const auto completion = ComfyPluginDependencyCoordinator::complete(
        name, QDir(comfyRoot_->text().trimmed()).filePath("custom_nodes"),
        success, canceled, failedToStart, failureSummary,
        openInstallDialogAfterDependencies_.remove(name));
    status_->setText(completion.statusMessage);
    comfyPluginPage_->finishDependencyInstall(name, success, canceled,
                                               dependencyInstaller_->activeCount(),
                                               completion.statusMessage);
    refreshComfyPlugins();
    if(completion.shouldOfferDirectory)
        showInstalledPluginDialog(name, completion.pluginPath);
}

void MainWindow::showInstalledPluginDialog(const QString &name,const QString &path) {
    QMessageBox installedDialog(this);
    installedDialog.setWindowTitle("插件安装完成");
    installedDialog.setText(QString("“%1”已安装到 ComfyUI/custom_nodes。是否现在打开插件目录？").arg(name));
    auto *openDirectory=installedDialog.addButton("打开插件目录",QMessageBox::ActionRole);
    installedDialog.addButton("稍后",QMessageBox::AcceptRole);
    installedDialog.setDefaultButton(qobject_cast<QPushButton*>(installedDialog.buttons().last()));
    installedDialog.exec();
    if(installedDialog.clickedButton()==openDirectory)QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void MainWindow::promptForComfyPythonPath() {
    const QString message="需要先配置 ComfyUI Python 路径，才能安装插件依赖。请指定 ComfyUI 环境中的 python.exe。";
    status_->setText(message);
    QMessageBox::warning(this,"需要配置 Python 路径",message,QMessageBox::Ok);
    pages_->setCurrentIndex(3);
    navigationSidebar_->setCurrentPage(3);
    if(comfyPython_)comfyPython_->setFocus();
}

QStringList MainWindow::gitArguments(const QStringList &arguments) const {
    return ComfyPluginUtils::gitArguments(arguments,
        gitProxyEnabled_&&gitProxyEnabled_->isChecked(),
        gitProxyUrl_?gitProxyUrl_->text():QString());
}

void MainWindow::updateComfyPlugin(const QString &name) {
    if (name.isEmpty() || safeLeafName(name) != name) return;
    const QString path = QDir(QDir(comfyRoot_->text().trimmed()).filePath("custom_nodes")).filePath(name);
    if (!ComfyPluginUtils::isGitRepository(path)) {
        comfyPluginPage_->finishPluginOperation(name, "更新", "失败", "该插件不是 Git 仓库，无法自动更新。");
        status_->setText("该插件不是 Git 仓库，无法自动更新。 ");
        return;
    }
    if (!pluginRepositoryCoordinator_->update(name, path,
        gitProxyEnabled_ && gitProxyEnabled_->isChecked(),
        gitProxyUrl_ ? gitProxyUrl_->text() : QString())) {
        comfyPluginPage_->showInstallNotice(name, "更新状态：进行中", "该插件的更新任务已在运行。");
        return;
    }
    comfyPluginPage_->beginPluginOperation(name, "更新");
    status_->setText("正在更新插件：" + name + "…");
}

void MainWindow::uninstallComfyPlugin(const QString &name) {
    if (safeLeafName(name) != name || name.isEmpty()) return;
    const QString target=QDir(comfyRoot_->text().trimmed()).filePath("custom_nodes/"+name);
    if (QMessageBox::question(this,"卸载插件",QString("删除插件目录并卸载“%1”？此操作不可撤销。依赖不会自动移除。 ").arg(name),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes) {
        comfyPluginPage_->finishPluginOperation(name, "卸载", "已取消", "未删除插件文件。");
        return;
    }
    comfyPluginPage_->beginPluginOperation(name, "卸载");
    const bool removed = ComfyPluginRepositoryCoordinator::removeDirectory(target);
    const QString details = removed
        ? QString("已删除插件目录：%1").arg(target)
        : QString("删除插件目录失败，请检查文件占用或权限：%1").arg(target);
    comfyPluginPage_->finishPluginOperation(name, "卸载", removed ? "成功" : "失败", details);
    status_->setText(removed ? "已卸载插件：" + name : "删除插件目录失败，请检查占用或权限。");
    refreshComfyPlugins();
}

void MainWindow::installComfyPlugin(const QString &repositoryUrl) {
    ComfyPluginUtils::Repository parsedRepository;
    if(!ComfyPluginUtils::parseRepository(repositoryUrl,parsedRepository)) {
        status_->setText(parsedRepository.error);
        return;
    }
    const QString repository=parsedRepository.name;
    const QString root=comfyRoot_->text().trimmed();
    if (!QFileInfo(QDir(root).filePath("ComfyUI/main.py")).exists() && !QFileInfo(QDir(root).filePath("main.py")).exists()) {
        status_->setText("请选择 ComfyUI 根目录（需要包含 main.py）。"); return;
    }
    const QString destination=QDir(root).filePath("custom_nodes/"+repository);
    if (QFileInfo::exists(destination)) {
        status_->setText("目标插件目录已存在，请先卸载或手动处理："+destination);
        comfyPluginPage_->showRepositoryInstallResult(
            repository, "仓库状态：已存在", QString("未重复安装，现有目录：%1").arg(destination));
        QMessageBox::information(this,"插件已存在",QString("插件“%1”已经存在，未重复安装。\n\n位置：%2").arg(repository,destination));
        return;
    }
    auto *autoInstallCheck=findChild<QCheckBox*>("autoInstallComfyDependencies");
    const bool autoInstall=autoInstallCheck?autoInstallCheck->isChecked():QSettings("AICraft","Downloader").value("autoInstallComfyDependencies",false).toBool();
    if(autoInstall&&(comfyPython_->text().trimmed().isEmpty()||!QFileInfo(comfyPython_->text().trimmed()).isFile())) {
        promptForComfyPythonPath();
        return;
    }
    comfyPluginPage_->showRepositoryInstallProgress(
        repository, 0, "正在克隆到 ComfyUI/custom_nodes。");
    status_->setText("正在使用 Git 克隆插件仓库…");
    pluginRepositoryCoordinator_->clone(parsedRepository.cloneUrl, repository, destination,
        gitProxyEnabled_ && gitProxyEnabled_->isChecked(),
        gitProxyUrl_ ? gitProxyUrl_->text() : QString());
}

