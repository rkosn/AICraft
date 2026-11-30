#include "comfy_plugin_page.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QTableWidgetItem>
#include <QStackedWidget>
#include <QTabBar>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QHeaderView>
#include <QRegularExpression>
#include <QHBoxLayout>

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

    auto *progressRow = new QWidget(this);
    auto *progressLayout = new QHBoxLayout(progressRow);
    progressLayout->setContentsMargins(0, 0, 0, 0);
    progressLayout->setSpacing(8);
    installProgress_ = new QProgressBar(progressRow);
    installProgress_->setObjectName("comfyPluginInstallProgress");
    installProgress_->setRange(0, 100);
    installProgress_->setValue(0);
    installProgress_->setFormat("%p%  正在安装插件");
    installProgress_->setTextVisible(true);
    installProgress_->hide();
    progressLayout->addWidget(installProgress_, 1);
    cancelDependenciesButton_ = new QPushButton("取消依赖安装", progressRow);
    cancelDependenciesButton_->setObjectName("cancelComfyDependencyInstall");
    cancelDependenciesButton_->hide();
    progressLayout->addWidget(cancelDependenciesButton_);
    layout->addWidget(progressRow);

    dependencyOutput_ = new QPlainTextEdit(this);
    dependencyOutput_->setObjectName("comfyDependencyOutput");
    dependencyOutput_->setReadOnly(true);
    dependencyOutput_->setPlaceholderText("pip 安装输出会显示在这里");
    dependencyOutput_->setMaximumBlockCount(120);
    dependencyOutput_->setMaximumHeight(140);
    dependencyOutput_->hide();
    layout->addWidget(dependencyOutput_);

    views_ = new QStackedWidget(this);
    views_->setObjectName("comfyPluginViews");
    layout->addWidget(views_, 1);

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
    dependencyOutput_->show();
    installProgress_->setRange(0, 0);
    installProgress_->setFormat("正在安装依赖：" + name);
    installProgress_->show();
    cancelDependenciesButton_->setText("取消依赖安装");
    cancelDependenciesButton_->setEnabled(true);
    cancelDependenciesButton_->show();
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
    installProgress_->setFormat("正在取消依赖安装…");
}

void ComfyPluginPage::appendDependencyOutput(const QString &name, const QString &text) {
    QString visibleText = text;
    visibleText.replace('\r', '\n');
    const QStringList lines = visibleText.split(QRegularExpression("[\\r\\n]+"), Qt::SkipEmptyParts);
    for (const QString &line : lines) dependencyOutput_->appendPlainText(line.left(512));
    if (!lines.isEmpty())
        installProgress_->setToolTip(QString("依赖安装（%1）：%2").arg(name, lines.last().trimmed().left(140)));
}

void ComfyPluginPage::finishDependencyInstall(bool success, bool canceled, int activeCount) {
    if (activeCount == 0) {
        installProgress_->setRange(0, 100);
        installProgress_->setValue(success ? 100 : 0);
        installProgress_->setFormat(canceled ? "依赖安装已取消" : success ? "依赖安装完成" : "依赖安装失败");
        cancelDependenciesButton_->hide();
        cancelDependenciesButton_->setEnabled(true);
        return;
    }
    installProgress_->setRange(0, 0);
    installProgress_->setFormat(QString("仍有 %1 项依赖安装运行中").arg(activeCount));
    cancelDependenciesButton_->setText("取消全部依赖安装");
    cancelDependenciesButton_->setEnabled(true);
}
