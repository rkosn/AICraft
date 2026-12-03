#include "download_task_page.h"

#include "download_task_widgets.h"
#include "../common/app_settings.h"

#include <QAction>
#include <QComboBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QItemSelectionModel>
#include <QLayoutItem>
#include <QSettings>
#include <QSizePolicy>
#include <QTableWidgetItem>
#include <QVBoxLayout>

namespace {
class FlowLayout final : public QLayout {
public:
    explicit FlowLayout(QWidget *parent, int spacing = 8) : QLayout(parent), spacing_(spacing) {
        setContentsMargins(0, 0, 0, 0);
    }
    ~FlowLayout() override {
        while (auto *item = takeAt(0)) delete item;
    }
    void addItem(QLayoutItem *item) override { items_.append(item); }
    int count() const override { return items_.size(); }
    QLayoutItem *itemAt(int index) const override { return items_.value(index); }
    QLayoutItem *takeAt(int index) override {
        return index >= 0 && index < items_.size() ? items_.takeAt(index) : nullptr;
    }
    Qt::Orientations expandingDirections() const override { return {}; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override { return doLayout(QRect(0, 0, width, 0), true); }
    QSize sizeHint() const override { return minimumSize(); }
    QSize minimumSize() const override {
        QSize size;
        for (const auto *item : items_) size = size.expandedTo(item->minimumSize());
        const auto margins = contentsMargins();
        return size + QSize(margins.left() + margins.right(), margins.top() + margins.bottom());
    }
    void setGeometry(const QRect &rect) override {
        QLayout::setGeometry(rect);
        doLayout(rect, false);
    }

private:
    int doLayout(const QRect &rect, bool testOnly) const {
        const auto margins = contentsMargins();
        QRect area = rect.adjusted(margins.left(), margins.top(), -margins.right(), -margins.bottom());
        int x = area.x();
        int y = area.y();
        int lineHeight = 0;
        for (auto *item : items_) {
            const QSize size = item->sizeHint();
            const int nextX = x + size.width() + spacing_;
            if (nextX - spacing_ > area.right() + 1 && lineHeight > 0) {
                x = area.x();
                y += lineHeight + spacing_;
                lineHeight = 0;
            }
            if (!testOnly) item->setGeometry(QRect(QPoint(x, y), size));
            x += size.width() + spacing_;
            lineHeight = qMax(lineHeight, size.height());
        }
        return y + lineHeight - rect.y() + margins.bottom();
    }

    QList<QLayoutItem *> items_;
    int spacing_;
};
}

DownloadTaskPage::DownloadTaskPage(QWidget *parent) : QWidget(parent) {
    setObjectName("downloadTasksPage");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);

    auto *actions = new QWidget(this);
    actions->setObjectName("taskActions");
    auto *actionsLayout = new FlowLayout(actions, 8);
    auto *filterGroup = new QWidget(actions);
    filterGroup->setObjectName("taskFilterGroup");
    auto *filterLayout = new QHBoxLayout(filterGroup);
    filterLayout->setContentsMargins(0, 0, 0, 0);
    filterLayout->setSpacing(6);
    auto *filterLabel = new QLabel("状态", filterGroup);
    filterLabel->setObjectName("taskFilterLabel");
    statusFilter_ = new QComboBox(filterGroup);
    statusFilter_->setObjectName("taskStatusFilter");
    statusFilter_->addItems({"全部任务", "下载中", "排队中", "已暂停", "已完成", "失败", "已取消"});
    selectionSummary_ = new QLabel("已选 0 项", filterGroup);
    selectionSummary_->setObjectName("taskSelectionSummary");
    filterLayout->addWidget(filterLabel);
    filterLayout->addWidget(statusFilter_);
    filterLayout->addWidget(selectionSummary_);
    actionsLayout->addWidget(filterGroup);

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
    connect(table_, &QTableWidget::customContextMenuRequested,
            this, &DownloadTaskPage::showContextMenu);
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

    auto *selectedGroup = new QWidget(actions);
    selectedGroup->setObjectName("taskSelectionActions");
    auto *selectedActions = new QHBoxLayout(selectedGroup);
    selectedActions->setContentsMargins(0, 0, 0, 0);
    selectedActions->setSpacing(6);
    auto *selectedLabel = new QLabel("批量操作", selectedGroup);
    selectedLabel->setObjectName("taskActionGroupLabel");
    selectedActions->addWidget(selectedLabel);
    pauseSelectedButton_ = new QPushButton("暂停任务", selectedGroup);
    pauseSelectedButton_->setObjectName("pauseSelectedTasks");
    resumeSelectedButton_ = new QPushButton("继续/重试", selectedGroup);
    resumeSelectedButton_->setToolTip("暂停任务从已有进度继续；失败或取消任务会重新获取下载链接后重试。");
    resumeSelectedButton_->setObjectName("resumeSelectedTasks");
    removeSelectedButton_ = new QPushButton("删除任务", selectedGroup);
    removeSelectedButton_->setObjectName("removeSelectedTasks");
    removeSelectedButton_->setProperty("destructiveAction", true);
    for (auto *button : {pauseSelectedButton_, resumeSelectedButton_, removeSelectedButton_})
        selectedActions->addWidget(button);
    actionsLayout->addWidget(selectedGroup);

    auto *globalGroup = new QWidget(actions);
    globalGroup->setObjectName("taskGlobalActions");
    auto *globalActions = new QHBoxLayout(globalGroup);
    globalActions->setContentsMargins(0, 0, 0, 0);
    globalActions->setSpacing(6);
    auto *globalLabel = new QLabel("全部任务", globalGroup);
    globalLabel->setObjectName("taskActionGroupLabel");
    globalActions->addWidget(globalLabel);
    startAllButton_ = new QPushButton("全部开始下载", globalGroup);
    startAllButton_->setObjectName("allStartDownloads");
    startAllButton_->setProperty("primaryAction", true);
    deleteAllButton_ = new QPushButton("全部删除", globalGroup);
    deleteAllButton_->setObjectName("deleteAllTasks");
    deleteAllButton_->setProperty("destructiveAction", true);
    clearFinishedButton_ = new QPushButton("清除已完成", globalGroup);
    clearFinishedButton_->setObjectName("clearFinishedTasks");
    pauseAllButton_ = new QPushButton("暂停全部下载", globalGroup);
    pauseAllButton_->setToolTip("暂停所有正在下载的任务；再次点击后继续全部任务。");
    pauseAllButton_->setObjectName("pauseDownloads");
    cancelAllButton_ = new QPushButton("取消全部下载", globalGroup);
    cancelAllButton_->setObjectName("cancelDownloads");
    cancelAllButton_->setProperty("destructiveAction", true);
    for (auto *button : {startAllButton_, deleteAllButton_, clearFinishedButton_, pauseAllButton_, cancelAllButton_})
        globalActions->addWidget(button);
    actionsLayout->addWidget(globalGroup);
    auto *hint = new QLabel("右键管理 · 拖动表头调整列宽", actions);
    hint->setObjectName("taskHint");
    actionsLayout->addWidget(hint);
    layout->insertWidget(0, actions);
    table_->setMinimumHeight(220);

    connect(pauseSelectedButton_, &QPushButton::clicked, this, &DownloadTaskPage::pauseSelectedRequested);
    connect(resumeSelectedButton_, &QPushButton::clicked, this, &DownloadTaskPage::resumeSelectedRequested);
    connect(removeSelectedButton_, &QPushButton::clicked, this, &DownloadTaskPage::removeSelectedRequested);
    connect(startAllButton_, &QPushButton::clicked, this, &DownloadTaskPage::startAllRequested);
    connect(deleteAllButton_, &QPushButton::clicked, this, &DownloadTaskPage::deleteAllRequested);
    connect(clearFinishedButton_, &QPushButton::clicked, this, &DownloadTaskPage::clearFinishedRequested);
    connect(pauseAllButton_, &QPushButton::clicked, this, &DownloadTaskPage::pauseAllRequested);
    connect(cancelAllButton_, &QPushButton::clicked, this, &DownloadTaskPage::cancelAllRequested);
}

void DownloadTaskPage::showContextMenu(const QPoint &position) {
    const int row = table_->rowAt(position.y());
    if (row < 0) return;
    if (!table_->selectionModel()->isRowSelected(row, QModelIndex())) {
        table_->clearSelection();
        table_->selectRow(row);
    }
    const auto *statusItem = table_->item(row, 3);
    if (!statusItem) return;
    const QString state = statusItem->text();
    QMenu menu(this);
    menu.setObjectName("taskContextMenu");
    auto *open = menu.addAction("打开文件位置");
    open->setObjectName("openTaskLocationAction");
    const bool multipleRowsSelected = table_->selectionModel()->selectedRows().size() > 1;
    open->setEnabled(!multipleRowsSelected);
    menu.addSeparator();
    if (multipleRowsSelected) {
        auto *pause = menu.addAction("暂停所选任务");
        pause->setObjectName("pauseSelectedTasksAction");
        connect(pause, &QAction::triggered, this, &DownloadTaskPage::pauseSelectedRequested);
        auto *resume = menu.addAction("开始/重新下载所选任务");
        resume->setObjectName("resumeSelectedTasksAction");
        connect(resume, &QAction::triggered, this, &DownloadTaskPage::resumeSelectedRequested);
        auto *remove = menu.addAction("删除所选记录");
        remove->setObjectName("removeSelectedTasksAction");
        connect(remove, &QAction::triggered, this, &DownloadTaskPage::removeSelectedRequested);
    } else {
        if (state == "下载中" || state == "排队中" || state == "正在跟随安全重定向…") {
            auto *pause = menu.addAction("暂停此任务");
            pause->setObjectName("pauseTaskAction");
            connect(pause, &QAction::triggered, this,
                    [this, row] { emit pauseTaskRequested(row); });
        } else if (state == "已暂停") {
            auto *resume = menu.addAction("继续此任务");
            resume->setObjectName("continueTaskAction");
            connect(resume, &QAction::triggered, this,
                    [this, row] { emit continueTaskRequested(row); });
        } else if (state.startsWith("失败") || state.startsWith("上次运行中断") || state == "已取消") {
            auto *retry = menu.addAction(state == "已取消" ? "重新下载此任务" : "开始/重试此任务");
            retry->setObjectName("retryTaskAction");
            connect(retry, &QAction::triggered, this,
                    [this, row] { emit continueTaskRequested(row); });
        }
        if (state != "校验中" && state != "取消中") {
            auto *remove = menu.addAction(isActiveDownloadState(state) && state != "已暂停"
                ? "停止并删除此任务" : "删除此记录");
            remove->setObjectName("removeTaskRecordAction");
            connect(remove, &QAction::triggered, this, &DownloadTaskPage::removeSelectedRequested);
        }
    }
    connect(open, &QAction::triggered, this,
            [this, row] { emit openTaskLocationRequested(row); });
    menu.exec(table_->viewport()->mapToGlobal(position));
}
