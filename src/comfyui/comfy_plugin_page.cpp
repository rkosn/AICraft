#include "comfy_plugin_page.h"

#include <QHBoxLayout>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidgetItem>
#include <QStackedWidget>
#include <QTabBar>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QHeaderView>
#include <QRegularExpression>

namespace {
QString dependencyNameFromRequirement(const QString &requirement) {
    static const QRegularExpression namePattern(R"(^([A-Za-z0-9_.-]+))");
    const auto match = namePattern.match(requirement.trimmed());
    return match.hasMatch() ? match.captured(1) : requirement.trimmed();
}

QString formatDependencySummary(const QString &name, const QString &output,
                                bool finished, bool success, bool canceled,
                                const QString &failureSummary) {
    QHash<QString, QString> packages;
    QStringList errors;
    const QStringList lines = output.split(QRegularExpression("[\\r\\n]+"), Qt::SkipEmptyParts);
    static const QRegularExpression satisfiedPattern(
        R"(^Requirement already satisfied:\s*(\S+).*?\(([^()]*)\)\s*$)",
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression installedPattern(
        R"(^Successfully installed\s+(.+)$)", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression packageVersionPattern(
        R"(^([A-Za-z0-9_.-]+)-([0-9][A-Za-z0-9.+!_-]*)$)");

    for (const QString &line : lines) {
        const auto satisfied = satisfiedPattern.match(line.trimmed());
        if (satisfied.hasMatch()) {
            packages.insert(dependencyNameFromRequirement(satisfied.captured(1)),
                            satisfied.captured(2).trimmed());
            continue;
        }
        const auto installed = installedPattern.match(line.trimmed());
        if (installed.hasMatch()) {
            for (const QString &entry : installed.captured(1).split(' ', Qt::SkipEmptyParts)) {
                const auto package = packageVersionPattern.match(entry);
                if (package.hasMatch()) packages.insert(package.captured(1), package.captured(2));
            }
            continue;
        }
        const QString trimmed = line.trimmed();
        if (trimmed.contains("ERROR", Qt::CaseInsensitive) ||
            trimmed.contains("failed", Qt::CaseInsensitive) ||
            trimmed.contains("error:", Qt::CaseInsensitive))
            errors.append(trimmed.left(180));
    }

    QStringList result;
    if (!finished) {
        result << QString("依赖安装状态：进行中")
               << QString("插件：%1").arg(name)
               << (packages.isEmpty()
                       ? QString("正在检查或安装依赖…")
                       : QString("已有 %1 项依赖就绪，正在继续检查…").arg(packages.size()));
    } else if (canceled) {
        result << "依赖安装状态：已取消" << QString("插件：%1").arg(name);
    } else if (success) {
        result << "依赖安装状态：成功" << QString("插件：%1").arg(name);
        if (packages.isEmpty()) {
            result << "依赖安装完成，所需依赖均已满足。";
        } else {
            result << QString("共有 %1 项依赖已就绪：").arg(packages.size());
            QStringList names = packages.keys();
            names.sort(Qt::CaseInsensitive);
            const int visibleCount = qMin(names.size(), 14);
            for (int i = 0; i < visibleCount; ++i)
                result << QString("• %1（版本 %2）").arg(names.at(i), packages.value(names.at(i)));
            if (names.size() > visibleCount)
                result << QString("另有 %1 项依赖已就绪。").arg(names.size() - visibleCount);
        }
    } else {
        result << "依赖安装状态：失败" << QString("插件：%1").arg(name);
        if (!failureSummary.isEmpty()) result << failureSummary;
        for (int i = qMax(0, errors.size() - 5); i < errors.size(); ++i) result << errors.at(i);
    }
    return result.join('\n');
}
}

void ComfyPluginPage::setInstalledPlugins(const QVector<InstalledComfyPlugin> &plugins,
                                          int sortColumn, Qt::SortOrder sortOrder) {
    installedPlugins_->setRowCount(0);
    for (const InstalledComfyPlugin &plugin : plugins) {
        const int row = installedPlugins_->rowCount();
        installedPlugins_->insertRow(row);
        installedPlugins_->setItem(row, 0, new QTableWidgetItem(plugin.name));
        installedPlugins_->setItem(row, 1, new QTableWidgetItem(plugin.modified));
        auto *actions = new QWidget(installedPlugins_);
        auto *rowLayout = new QHBoxLayout(actions);
        rowLayout->setContentsMargins(4, 4, 4, 4);
        rowLayout->setSpacing(8);
        auto *open = new QPushButton("打开目录", actions);
        auto *update = new QPushButton("更新", actions);
        auto *dependencies = new QPushButton("依赖", actions);
        auto *remove = new QPushButton("卸载", actions);
        remove->setProperty("destructiveAction", true);
        open->setFixedSize(90, 36);
        update->setFixedSize(58, 36);
        dependencies->setFixedSize(58, 36);
        remove->setFixedSize(58, 36);
        update->setEnabled(plugin.isGitRepository && !plugin.updating);
        dependencies->setStyleSheet("QPushButton:disabled{color:#849197;background:#e5e9eb;border-color:#d1d8db;}");
        dependencies->setEnabled(plugin.hasRequirements && !plugin.installingDependencies);
        dependencies->setToolTip(plugin.hasRequirements
            ? "使用设置中指定的 ComfyUI Python 安装插件依赖"
            : "该插件没有 requirements.txt 或 requirements*.txt");
        rowLayout->addWidget(open);
        rowLayout->addWidget(update);
        rowLayout->addWidget(dependencies);
        rowLayout->addWidget(remove);
        connect(open, &QPushButton::clicked, this, [this, path = plugin.path] {
            emit openPluginDirectory(path);
        });
        connect(update, &QPushButton::clicked, this, [this, name = plugin.name] {
            emit updatePluginRequested(name);
        });
        connect(dependencies, &QPushButton::clicked, this, [this, name = plugin.name] {
            emit installDependenciesRequested(name);
        });
        connect(remove, &QPushButton::clicked, this, [this, name = plugin.name] {
            emit uninstallPluginRequested(name);
        });
        installedPlugins_->setCellWidget(row, 2, actions);
        installedPlugins_->setRowHeight(row, 56);
    }
    if (sortColumn == 0 || sortColumn == 1)
        installedPlugins_->sortItems(sortColumn, sortOrder);
}

ComfyPluginPage::ComfyPluginPage(QWidget *parent) : QWidget(parent) {
    setObjectName("comfyPluginPage");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(12);

    tabs_ = new QTabBar(this);
    tabs_->setObjectName("comfyPluginTabs");
    tabs_->setExpanding(false);
    tabs_->addTab("插件");
    tabs_->addTab("已安装插件");
    layout->addWidget(tabs_);

    auto *dependencyPanel = new QWidget(this);
    dependencyPanel->setObjectName("comfyDependencyLogPanel");
    auto *dependencyLayout = new QVBoxLayout(dependencyPanel);
    dependencyLayout->setContentsMargins(0, 0, 0, 0);
    dependencyLayout->setSpacing(5);
    auto *dependencyHeader = new QWidget(dependencyPanel);
    auto *dependencyHeaderLayout = new QHBoxLayout(dependencyHeader);
    dependencyHeaderLayout->setContentsMargins(0, 0, 0, 0);
    dependencyHeaderLayout->setSpacing(8);
    dependencyOutputTitle_ = new QLabel("插件安装结果", dependencyHeader);
    dependencyOutputTitle_->setObjectName("comfyDependencyOutputTitle");
    dependencyHeaderLayout->addWidget(dependencyOutputTitle_, 1);
    cancelDependenciesButton_ = new QPushButton("取消依赖安装", dependencyHeader);
    cancelDependenciesButton_->setObjectName("cancelComfyDependencyInstall");
    cancelDependenciesButton_->hide();
    dependencyHeaderLayout->addWidget(cancelDependenciesButton_);
    dependencyLayout->addWidget(dependencyHeader);

    dependencyOutput_ = new QPlainTextEdit(dependencyPanel);
    dependencyOutput_->setObjectName("comfyDependencyOutput");
    dependencyOutput_->setReadOnly(true);
    dependencyOutput_->setPlaceholderText("安装插件依赖后，结果会固定显示在这里");
    dependencyOutput_->setMaximumBlockCount(20);
    dependencyOutput_->setFixedHeight(132);
    dependencyLayout->addWidget(dependencyOutput_);

    views_ = new QStackedWidget(this);
    views_->setObjectName("comfyPluginViews");
    layout->addWidget(views_, 1);
    layout->addWidget(dependencyPanel);

    auto *searchView = new QWidget(views_);
    auto *searchLayout = new QVBoxLayout(searchView);
    searchLayout->setContentsMargins(0, 0, 0, 0);
    searchLayout->setSpacing(10);
    auto *searchRow = new QHBoxLayout;
    searchInput_ = new QLineEdit(searchView);
    searchInput_->setObjectName("comfyPluginSearch");
    searchInput_->setPlaceholderText("搜索关键词，或粘贴 GitHub / GitLab 仓库地址或 git clone 命令");
    searchButton_ = new QPushButton("搜索 / 安装", searchView);
    searchButton_->setObjectName("searchComfyPlugins");
    searchButton_->setProperty("primaryAction", true);
    searchRow->addWidget(searchInput_, 1);
    searchRow->addWidget(searchButton_);
    searchLayout->addLayout(searchRow);
    auto *caption = new QLabel("搜索 GitHub 与 GitLab 的公开仓库；安装前确认仓库确实是 ComfyUI 插件。不会自动运行插件脚本或安装依赖。", searchView);
    caption->setWordWrap(true);
    caption->setObjectName("muted");
    searchLayout->addWidget(caption);
    searchResults_ = new QTableWidget(0, 3, searchView);
    searchResults_->setObjectName("comfyPluginResults");
    searchResults_->setHorizontalHeaderLabels({"仓库", "简介", "操作"});
    searchResults_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    searchResults_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    searchResults_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    searchResults_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    searchResults_->verticalHeader()->hide();
    searchLayout->addWidget(searchResults_, 1);
    views_->addWidget(searchView);

    installedPlugins_ = new QTableWidget(0, 3, views_);
    installedPlugins_->setObjectName("installedComfyPlugins");
    installedPlugins_->setHorizontalHeaderLabels({"名称", "修改时间", "操作"});
    installedPlugins_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    installedPlugins_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    installedPlugins_->setColumnWidth(1, 170);
    installedPlugins_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
    installedPlugins_->setColumnWidth(2, 360);
    installedPlugins_->setSortingEnabled(false);
    installedPlugins_->horizontalHeader()->setSortIndicatorShown(true);
    installedPlugins_->horizontalHeader()->setSortIndicator(0, Qt::AscendingOrder);
    installedPlugins_->verticalHeader()->setDefaultSectionSize(56);
    installedPlugins_->verticalHeader()->hide();
    installedPlugins_->setAlternatingRowColors(true);
    installedPlugins_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    views_->addWidget(installedPlugins_);
}

void ComfyPluginPage::beginDependencyInstall(const QString &name) {
    dependencyOutput_->clear();
    dependencyOutputByPlugin_.insert(name, {});
    dependencyOutputTitle_->setText("安装结果 · " + name);
    QString summary = formatDependencySummary(name, {}, false, false, false, {});
    const QString repositoryResult = repositoryResultByPlugin_.value(name);
    if (!repositoryResult.isEmpty()) summary = repositoryResult + "\n\n" + summary;
    dependencyOutput_->setPlainText(summary);
    cancelDependenciesButton_->setText("取消依赖安装");
    cancelDependenciesButton_->setEnabled(true);
    cancelDependenciesButton_->show();
}

void ComfyPluginPage::showRepositoryInstallProgress(const QString &name, int percent,
                                                    const QString &message) {
    QString result = QString("仓库安装状态：进行中\n插件：%1").arg(name);
    if (percent >= 0) result += QString("\n进度：%1%").arg(qBound(0, percent, 100));
    if (!message.trimmed().isEmpty()) result += "\n" + message.trimmed();
    repositoryResultByPlugin_.insert(name, result);
    dependencyOutputTitle_->setText("安装结果 · " + name);
    dependencyOutput_->setPlainText(result);
}

void ComfyPluginPage::showRepositoryInstallResult(const QString &name, const QString &status,
                                                  const QString &details) {
    QString result = QString("%1\n插件：%2").arg(status, name);
    if (!details.isEmpty()) result += "\n" + details;
    repositoryResultByPlugin_.insert(name, result);
    dependencyOutputTitle_->setText("安装结果 · " + name);
    dependencyOutput_->setPlainText(result);
}

void ComfyPluginPage::showInstallNotice(const QString &name, const QString &status,
                                       const QString &details) {
    QString result = QString("%1\n插件：%2").arg(status, name);
    if (!details.isEmpty()) result += "\n" + details;
    dependencyOutputTitle_->setText("安装结果 · " + name);
    dependencyOutput_->setPlainText(result);
}

void ComfyPluginPage::beginPluginOperation(const QString &name, const QString &operation) {
    pluginOperationLogs_.insert(name, {});
    dependencyOutputTitle_->setText("插件操作 · " + name);
    dependencyOutput_->setPlainText(QString("操作：%1\n插件：%2\n状态：进行中").arg(operation, name));
}

void ComfyPluginPage::appendPluginOperationLog(const QString &name, const QString &operation,
                                               const QString &text) {
    QString &log = pluginOperationLogs_[name];
    log += text;
    if (log.size() > 16384) log.remove(0, log.size() - 16384);
    QString visibleLog = log;
    visibleLog.replace('\r', '\n');
    dependencyOutputTitle_->setText("插件操作 · " + name);
    dependencyOutput_->setPlainText(QString("操作：%1\n插件：%2\n状态：进行中\n\n操作日志：\n%3")
                                        .arg(operation, name, visibleLog.trimmed()));
}

void ComfyPluginPage::finishPluginOperation(const QString &name, const QString &operation,
                                            const QString &status, const QString &details) {
    QString log = pluginOperationLogs_.take(name);
    log.replace('\r', '\n');
    QString result = QString("操作：%1\n插件：%2\n状态：%3").arg(operation, name, status);
    const QString visibleLog = log.trimmed();
    const QString visibleDetails = details.trimmed();
    if (!visibleLog.isEmpty()) result += "\n\n操作日志：\n" + visibleLog;
    if (!visibleDetails.isEmpty() && visibleDetails != visibleLog)
        result += "\n\n结果：\n" + visibleDetails;
    dependencyOutputTitle_->setText("插件操作 · " + name);
    dependencyOutput_->setPlainText(result);
}

void ComfyPluginPage::clearSearchResults() {
    searchResults_->setRowCount(0);
}

void ComfyPluginPage::appendSearchResult(const QString &name, const QString &description,
                                         const QString &url) {
    const int row = searchResults_->rowCount();
    searchResults_->insertRow(row);
    searchResults_->setItem(row, 0, new QTableWidgetItem(name));
    searchResults_->setItem(row, 1, new QTableWidgetItem(description));
    auto *install = new QPushButton("安装", searchResults_);
    install->setObjectName("installComfyPlugin");
    connect(install, &QPushButton::clicked, this, [this, url] {
        emit installRepositoryRequested(url);
    });
    searchResults_->setCellWidget(row, 2, install);
}

void ComfyPluginPage::cancelDependencyInstall() {
    cancelDependenciesButton_->setEnabled(false);
    dependencyOutput_->setPlainText("依赖安装状态：正在取消\n正在停止依赖安装进程…");
}

void ComfyPluginPage::appendDependencyOutput(const QString &name, const QString &text) {
    QString visibleText = text;
    visibleText.replace('\r', '\n');
    QString &captured = dependencyOutputByPlugin_[name];
    captured += visibleText;
    if (captured.size() > 16384) captured.remove(0, captured.size() - 16384);
    dependencyOutputTitle_->setText("安装结果 · " + name);
    QString summary = formatDependencySummary(name, captured, false, false, false, {});
    const QString repositoryResult = repositoryResultByPlugin_.value(name);
    if (!repositoryResult.isEmpty()) summary = repositoryResult + "\n\n" + summary;
    dependencyOutput_->setPlainText(summary);
}

void ComfyPluginPage::finishDependencyInstall(const QString &name, bool success, bool canceled,
                                             int activeCount, const QString &failureSummary) {
    dependencyOutputTitle_->setText("安装结果 · " + name);
    QString summary = formatDependencySummary(
        name, dependencyOutputByPlugin_.value(name), true, success, canceled, failureSummary);
    const QString repositoryResult = repositoryResultByPlugin_.value(name);
    if (!repositoryResult.isEmpty()) summary = repositoryResult + "\n\n" + summary;
    dependencyOutput_->setPlainText(summary);
    dependencyOutputByPlugin_.remove(name);
    if (activeCount == 0) {
        cancelDependenciesButton_->hide();
        cancelDependenciesButton_->setEnabled(true);
        return;
    }
    dependencyOutput_->appendPlainText(QString("另有 %1 项依赖安装仍在运行。").arg(activeCount));
    cancelDependenciesButton_->setText("取消全部依赖安装");
    cancelDependenciesButton_->setEnabled(true);
}
