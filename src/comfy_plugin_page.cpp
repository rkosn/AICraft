#include "comfy_plugin_page.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QStackedWidget>
#include <QTabBar>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QHeaderView>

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
