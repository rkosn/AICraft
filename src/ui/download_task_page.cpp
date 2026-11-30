#include "download_task_page.h"

#include "download_task_widgets.h"

#include <QComboBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QVBoxLayout>

DownloadTaskPage::DownloadTaskPage(QWidget *parent) : QWidget(parent) {
    setObjectName("downloadTasksPage");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);

    auto *filterRow = new QHBoxLayout;
    auto *filterLabel = new QLabel("状态", this);
    filterLabel->setObjectName("taskFilterLabel");
    statusFilter_ = new QComboBox(this);
    statusFilter_->setObjectName("taskStatusFilter");
    statusFilter_->addItems({"全部任务", "下载中", "排队中", "已暂停", "已完成", "失败", "已取消"});
    selectionSummary_ = new QLabel("已选 0 项", this);
    selectionSummary_->setObjectName("taskSelectionSummary");
    auto *hint = new QLabel("右键管理任务 · 拖动表头调整列宽", this);
    hint->setObjectName("taskHint");
    filterRow->addWidget(filterLabel);
    filterRow->addWidget(statusFilter_);
    filterRow->addWidget(selectionSummary_);
    filterRow->addStretch();
    filterRow->addWidget(hint);
    layout->addLayout(filterRow);

    table_ = new TaskTableWidget(0, 9, this);
    table_->setObjectName("taskTable");
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table_->setDragEnabled(false);
    table_->setDragDropMode(QAbstractItemView::NoDragDrop);
    table_->setHorizontalHeaderLabels({"文件", "来源", "完成率", "状态", "保存位置",
                                       "已下载/总大小", "下载速度", "时间", "剩余时间"});
    table_->setColumnHidden(4, true);
    table_->setContextMenuPolicy(Qt::CustomContextMenu);
    table_->verticalHeader()->hide();
    table_->setAlternatingRowColors(true);
    table_->setMouseTracking(true);
    layout->addWidget(table_, 1);
    table_->setItemDelegateForColumn(2, new TaskProgressDelegate(table_));

    auto *header = table_->horizontalHeader();
    header->setSectionsMovable(true);
    header->setSectionsClickable(true);
    header->setSortIndicatorShown(true);
    header->setMinimumSectionSize(48);
    header->setSectionResizeMode(QHeaderView::Interactive);
    header->setContextMenuPolicy(Qt::CustomContextMenu);
    header->moveSection(6, 1);
    header->moveSection(3, 2);
    header->moveSection(6, 3);
    header->moveSection(5, 4);
    header->moveSection(7, 6);
    header->moveSection(8, 2);
    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
    table_->restoreColumnLayout(settings);

    auto *actions = new QWidget(this);
    actions->setObjectName("taskActions");
    auto *actionsLayout = new QVBoxLayout(actions);
    actionsLayout->setContentsMargins(0, 0, 0, 0);
    actionsLayout->setSpacing(6);
    auto *selectedActions = new QHBoxLayout;
    selectedActions->setObjectName("taskSelectionActions");
    auto *globalActions = new QHBoxLayout;
    globalActions->setObjectName("taskGlobalActions");

    auto *selectedLabel = new QLabel("批量操作", actions);
    selectedLabel->setObjectName("taskActionGroupLabel");
    selectedActions->addWidget(selectedLabel);
    pauseSelectedButton_ = new QPushButton("暂停任务", actions);
    pauseSelectedButton_->setObjectName("pauseSelectedTasks");
    resumeSelectedButton_ = new QPushButton("继续/重试", actions);
    resumeSelectedButton_->setToolTip("暂停任务从已有进度继续；失败或取消任务会重新获取下载链接后重试。");
    resumeSelectedButton_->setObjectName("resumeSelectedTasks");
    removeSelectedButton_ = new QPushButton("删除任务", actions);
    removeSelectedButton_->setObjectName("removeSelectedTasks");
    for (auto *button : {pauseSelectedButton_, resumeSelectedButton_, removeSelectedButton_})
        selectedActions->addWidget(button);
    selectedActions->addStretch();

    auto *globalLabel = new QLabel("全部任务", actions);
    globalLabel->setObjectName("taskActionGroupLabel");
    globalActions->addWidget(globalLabel);
    startAllButton_ = new QPushButton("全部开始下载", actions);
    startAllButton_->setObjectName("allStartDownloads");
    deleteAllButton_ = new QPushButton("全部删除", actions);
    deleteAllButton_->setObjectName("deleteAllTasks");
    clearFinishedButton_ = new QPushButton("清除已完成", actions);
    clearFinishedButton_->setObjectName("clearFinishedTasks");
    pauseAllButton_ = new QPushButton("暂停全部下载", actions);
    pauseAllButton_->setToolTip("暂停所有正在下载的任务；再次点击后继续全部任务。");
    pauseAllButton_->setObjectName("pauseDownloads");
    cancelAllButton_ = new QPushButton("取消全部下载", actions);
    cancelAllButton_->setObjectName("cancelDownloads");
    for (auto *button : {startAllButton_, deleteAllButton_, clearFinishedButton_, pauseAllButton_, cancelAllButton_})
        globalActions->addWidget(button);
    globalActions->addStretch();
    actionsLayout->addLayout(selectedActions);
    actionsLayout->addLayout(globalActions);
    layout->insertWidget(1, actions);

    connect(pauseSelectedButton_, &QPushButton::clicked, this, &DownloadTaskPage::pauseSelectedRequested);
    connect(resumeSelectedButton_, &QPushButton::clicked, this, &DownloadTaskPage::resumeSelectedRequested);
    connect(removeSelectedButton_, &QPushButton::clicked, this, &DownloadTaskPage::removeSelectedRequested);
    connect(startAllButton_, &QPushButton::clicked, this, &DownloadTaskPage::startAllRequested);
    connect(deleteAllButton_, &QPushButton::clicked, this, &DownloadTaskPage::deleteAllRequested);
    connect(clearFinishedButton_, &QPushButton::clicked, this, &DownloadTaskPage::clearFinishedRequested);
    connect(pauseAllButton_, &QPushButton::clicked, this, &DownloadTaskPage::pauseAllRequested);
    connect(cancelAllButton_, &QPushButton::clicked, this, &DownloadTaskPage::cancelAllRequested);
}
