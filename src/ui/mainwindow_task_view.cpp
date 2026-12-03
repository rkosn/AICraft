#include "mainwindow.h"
#include "download_task_widgets.h"
#include "../common/app_settings.h"

#include <QComboBox>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QTableWidget>

void MainWindow::applyTheme() {
    if (repositoryFilePage_) repositoryFilePage_->setDarkTheme(darkTheme_);
    if (navigationSidebar_) navigationSidebar_->setDarkTheme(darkTheme_);
    if (darkTheme_) {
        setStyleSheet("QMainWindow{background:#17232c;color:#e7eef0} #sidebar{background:#101b22} #brand{font-size:26px;font-weight:700;color:#f2f7f6} #muted{color:#a6bbc3;font-size:12px} #heading{font-size:25px;font-weight:650;color:#e7eef0} #status{color:#a6b8bf;padding-bottom:6px} QLabel{color:#d0dcdf} QLineEdit,QTableWidget,QSpinBox,QComboBox,QPlainTextEdit{background:#22323d;color:#e7eef0;border:1px solid #3a4d58;border-radius:4px;padding:8px} QTableWidget{alternate-background-color:#1e2c35;gridline-color:#33444e} QHeaderView::section{background:#2a3b45;color:#d4e0e2;border:0;padding:9px;font-weight:600} QTableWidget#taskTable QHeaderView::section{background:#22323d;color:#e7eef0;border-right:1px solid #33444e;border-bottom:1px solid #33444e;padding:6px 8px;font-weight:600} QTableWidget#taskTable QHeaderView::section:hover{background:#344b56;color:#ffffff} QTableWidget#taskTable::item:hover{background:#2b414d;color:#e7eef0} QTableWidget#taskTable::item:selected{background:#087e83;color:#ffffff} QPushButton{background:#263943;color:#e7eef0;border:1px solid #40545f;border-radius:4px;padding:9px 14px} QPushButton:hover{background:#344c58} QPushButton#primary{background:#087e83;color:white;border:0;font-weight:600} QPushButton#nav{background:transparent;color:#c2d1d6;border:0;text-align:left;padding:12px} QPushButton#nav:hover{background:#203d4a;color:white} QPushButton#nav:checked{background:transparent;color:#ffffff;border-left:3px solid #51c5b0;padding-left:9px;font-weight:600} QLineEdit:focus,QSpinBox:focus,QComboBox:focus{border:1px solid #51c5b0}");
    } else {
        setStyleSheet("QMainWindow{background:#f1f4f5;color:#20323d} #sidebar{background:#172b37} #brand{font-size:26px;font-weight:700;color:#f2f7f6} #muted{color:#a6bbc3;font-size:12px} #heading{font-size:25px;font-weight:650;color:#20343f} #status{color:#647984;padding-bottom:6px} QLabel{color:#354b56} QLineEdit,QTableWidget,QSpinBox,QComboBox,QPlainTextEdit{background:white;color:#20323d;border:1px solid #cbd5d9;border-radius:4px;padding:8px} QTableWidget{alternate-background-color:#f7f9f9;gridline-color:#e5eaec} QHeaderView::section{background:#e8eef0;color:#435863;border:0;padding:9px;font-weight:600} QTableWidget#taskTable QHeaderView::section{background:#ffffff;color:#435863;border-right:1px solid #e5eaec;border-bottom:1px solid #d7e0e3;padding:6px 8px;font-weight:600} QTableWidget#taskTable QHeaderView::section:hover{background:#e3edef;color:#20323d} QTableWidget#taskTable::item:hover{background:#edf4f5;color:#20323d} QTableWidget#taskTable::item:selected{background:#087e83;color:#ffffff} QPushButton{background:white;color:#293f4b;border:1px solid #c8d3d7;border-radius:4px;padding:9px 14px} QPushButton:hover{background:#edf3f4} QPushButton#primary{background:#087e83;color:white;border:0;font-weight:600} QPushButton#primary:hover{background:#066d72} QPushButton#nav{background:transparent;color:#c2d1d6;border:0;text-align:left;padding:12px} QPushButton#nav:hover{background:#203d4a;color:white} QPushButton#nav:checked{background:transparent;color:#ffffff;border-left:3px solid #51c5b0;padding-left:9px;font-weight:600} QLineEdit:focus,QSpinBox:focus,QComboBox:focus{border:1px solid #087e83}");
    }
    const QString settingsStyle = darkTheme_
        ? "#settingsPanel{background:#1d2b34;border-radius:12px} #settingsFieldLabel{font-size:13px;font-weight:600;color:#e7eef0} #settingsHint{font-size:13px;color:#d0dce1} #settingsDivider{color:#354650;background:#354650;border:0}"
        : "#settingsPanel{background:#ffffff;border-radius:12px} #settingsFieldLabel{font-size:13px;font-weight:600;color:#20323d} #settingsHint{font-size:12px;color:#596f7a} #settingsDivider{color:#d9e1e3;background:#d9e1e3;border:0}";
    const QString operationalStyle = darkTheme_
        ? "#fileEmptyState{color:#9db1ba;font-size:14px;padding:24px} #repositoryFolderPath{background:#1b2a32;border:1px solid #344752;border-radius:4px;padding:8px 12px;color:#c8d7dc} #taskHint{color:#91a6af;font-size:12px} #taskActionGroupLabel{color:#91a6af;font-size:12px;font-weight:600;min-width:64px} #taskFilterLabel{color:#b6c7cd;font-size:13px} QTableWidget#fileTable,QTableWidget#taskTable{border:1px solid #344752;border-radius:6px;selection-background-color:#087e83;selection-color:#ffffff} QTableWidget#fileTable QHeaderView::section,QTableWidget#taskTable QHeaderView::section{background:#22323d;color:#c8d7dc;border:0;border-bottom:1px solid #354953;padding:9px 10px;font-weight:600} QTableWidget#fileTable QHeaderView::section:hover,QTableWidget#taskTable QHeaderView::section:hover{background:#344b56;color:#ffffff}  QTableWidget#fileTable::item:selected{background:#087e83;color:#ffffff} QTableWidget#installedComfyPlugins{background:#22323d;alternate-background-color:#2b3d47;gridline-color:#3b4e58;border:1px solid #344752} QTableWidget#installedComfyPlugins::item{padding:7px 10px} QPushButton#pauseSelectedTasks:enabled:hover,QPushButton#resumeSelectedTasks:enabled:hover,QPushButton#removeSelectedTasks:enabled:hover{background:#3b6570;border:1px solid #51c5b0;color:#ffffff}"
        : "#fileEmptyState{color:#71848d;font-size:14px;padding:24px} #repositoryFolderPath{background:#f7f9fa;border:1px solid #d6e0e3;border-radius:4px;padding:8px 12px;color:#435863} #taskHint{color:#71848d;font-size:12px} #taskActionGroupLabel{color:#71848d;font-size:12px;font-weight:600;min-width:64px} #taskFilterLabel{color:#435863;font-size:13px} QTableWidget#fileTable,QTableWidget#taskTable{border:1px solid #d6e0e3;border-radius:6px;selection-background-color:#087e83;selection-color:#ffffff} QTableWidget#fileTable QHeaderView::section,QTableWidget#taskTable QHeaderView::section{background:#e9eff1;color:#435863;border:0;border-bottom:1px solid #d6e0e3;padding:9px 10px;font-weight:600} QTableWidget#fileTable QHeaderView::section:hover,QTableWidget#taskTable QHeaderView::section:hover{background:#dce8eb;color:#20323d}  QTableWidget#fileTable::item:selected{background:#087e83;color:#ffffff} QTableWidget#installedComfyPlugins{background:#ffffff;alternate-background-color:#edf3f4;gridline-color:#d8e1e4;border:1px solid #d6e0e3} QTableWidget#installedComfyPlugins::item{padding:7px 10px} QPushButton#pauseSelectedTasks:enabled:hover,QPushButton#resumeSelectedTasks:enabled:hover,QPushButton#removeSelectedTasks:enabled:hover{background:#ddf2ef;border:1px solid #087e83;color:#20323d}";
    const QString actionStyle = darkTheme_
        ? "QPushButton[primaryAction=\"true\"]{background:#087e83;color:#ffffff;border:0;font-weight:600} QPushButton[primaryAction=\"true\"]:hover{background:#066d72} QPushButton[destructiveAction=\"true\"]{color:#f1b8b8;border-color:#805252} QPushButton[destructiveAction=\"true\"]:hover{background:#53363a;color:#ffffff}"
        : "QPushButton[primaryAction=\"true\"]{background:#087e83;color:#ffffff;border:0;font-weight:600} QPushButton[primaryAction=\"true\"]:hover{background:#066d72} QPushButton[destructiveAction=\"true\"]{color:#8b3030;border-color:#d7aaaa} QPushButton[destructiveAction=\"true\"]:hover{background:#f8e4e4;color:#721f1f}";
    setStyleSheet(styleSheet() + settingsStyle + operationalStyle + actionStyle);
    if (comfyPluginTabs_) {
        comfyPluginTabs_->setStyleSheet(darkTheme_
            ? "QTabBar::tab{font-size:15px;font-weight:600;padding:11px 24px;margin-right:6px;color:#bdcbd0;background:#22323d;border:1px solid #3a4d58;border-bottom:3px solid transparent;border-top-left-radius:6px;border-top-right-radius:6px} QTabBar::tab:hover{background:#304651;color:#ffffff} QTabBar::tab:selected{background:#087e83;color:#ffffff;border-bottom:3px solid #65d6bd}"
            : "QTabBar::tab{font-size:15px;font-weight:600;padding:11px 24px;margin-right:6px;color:#435863;background:#e5ecee;border:1px solid #cbd5d9;border-bottom:3px solid transparent;border-top-left-radius:6px;border-top-right-radius:6px} QTabBar::tab:hover{background:#d8e5e8;color:#20323d} QTabBar::tab:selected{background:#d5efec;color:#075f63;border-bottom:3px solid #087e83}");
    }
    const QString sectionTitleStyle = darkTheme_
        ? "color:#ffffff; font-size:17px; font-weight:600;"
        : "color:#20323d; font-size:16px; font-weight:600;";
    const QString sectionDescriptionStyle = darkTheme_
        ? "color:#f0f5f7; font-size:14px; font-weight:500;"
        : "color:#596f7a; font-size:13px;";
    for (auto *label : findChildren<QLabel*>("settingsSectionTitle"))
        label->setStyleSheet(sectionTitleStyle);
    for (auto *label : findChildren<QLabel*>("settingsDescription"))
        label->setStyleSheet(sectionDescriptionStyle);
    const QString pageBackground = darkTheme_ ? "#17232c" : "#f1f4f5";
    const QString panelBackground = darkTheme_ ? "#1d2b34" : "#ffffff";
    if (auto *settingsPage = findChild<QWidget*>("settingsPage"))
        settingsPage->setStyleSheet(QString("background-color:%1;").arg(pageBackground));
    if (auto *settingsScroll = findChild<QScrollArea*>("settingsScroll")) {
        settingsScroll->setStyleSheet(QString("QScrollArea{background-color:%1;border:0;}").arg(pageBackground));
        settingsScroll->viewport()->setStyleSheet(QString("background-color:%1;").arg(pageBackground));
    }
    for (auto *panel : findChildren<QWidget*>("settingsPanel"))
        panel->setStyleSheet(QString("background-color:%1;border-radius:12px;").arg(panelBackground));
    updateTaskFilter();
}
void MainWindow::saveTaskTableColumnWidths() const {
    if (!tasks_) return;
    if (columnWidthSaveTimer_) columnWidthSaveTimer_->stop();
    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
    for (int column = 1; column < files_->columnCount(); ++column)
        settings.setValue(QString("modelAnalysis/columnWidth%1").arg(column), files_->columnWidth(column));
    static_cast<TaskTableWidget*>(tasks_)->saveColumnLayout(settings);
    settings.sync();
}

bool MainWindow::sortTasksByColumn(int column, Qt::SortOrder order) {
    if (column < 0 || column >= tasks_->columnCount() || column == 4 || tasks_->isColumnHidden(column)) return false;
    if (taskController_.activeCount() > 0 || taskController_.hasPending() ||
        singleTransferCoordinator_->activeCount() > 0 || rangeTransferCoordinator_->activeCount() > 0) return false;
    for (int row = 0; row < tasks_->rowCount(); ++row)
        if (isActiveDownloadState(tasks_->item(row, 3)->text())) return false;

    if (progressPresenter_) progressPresenter_->clearPending();

    QHash<QTableWidgetItem*, int> oldRows;
    for (int row = 0; row < tasks_->rowCount(); ++row)
        oldRows.insert(tasks_->item(row, 0), row);
    const int rowCount = tasks_->rowCount();
    tasks_->sortItems(column, order);

    QVector<int> oldToNew(rowCount, -1);
    QHash<int, DownloadJob> remappedJobs;
    for (int newRow = 0; newRow < rowCount; ++newRow) {
        const int oldRow = oldRows.value(tasks_->item(newRow, 0), -1);
        if (oldRow < 0) continue;
        oldToNew[oldRow] = newRow;
        if (downloadJobs_.contains(oldRow)) {
            auto job = downloadJobs_.value(oldRow);
            job.row = newRow;
            remappedJobs.insert(newRow, job);
        }
    }
    downloadJobs_ = remappedJobs;
    rangeDisabledRows_ = remapRowSet(rangeDisabledRows_, oldToNew);
    taskController_.remapRows(oldToNew);
    status_->setText(QString("已按“%1”%2排列。")
        .arg(tasks_->horizontalHeaderItem(column)->text(), order == Qt::AscendingOrder ? "升序" : "降序"));
    persistTaskHistory();
    return true;
}

void MainWindow::updateTaskFilter() {
    if (!tasks_ || !taskFilter_) return;
    static_cast<TaskTableWidget*>(tasks_)->applyStatusFilter(taskFilter_->currentText(), darkTheme_);
}

void MainWindow::updateTaskSelectionActions() {
    if (!tasks_ || !taskSelectionSummary_) return;
    const auto selected = tasks_->selectionModel()->selectedRows();
    taskSelectionSummary_->setText(QString("已选 %1 项").arg(selected.size()));
    QStringList states;
    for (const auto &index : selected) {
        const auto *statusItem = tasks_->item(index.row(), 3);
        if (!statusItem) continue;
        states.append(statusItem->text());
    }
    const auto actions = DownloadTaskController::selectionActions(states);
    if (auto *button = findChild<QPushButton*>("pauseSelectedTasks")) {
        const bool pausing = actions.canPause;
        button->setText(pausing ? "暂停" : "开始/重试");
        button->setToolTip(pausing ? "暂停所选活动任务。" : "继续暂停任务，或重新获取链接重试失败/取消任务。");
        button->setEnabled(actions.canPause || actions.canContinue);
    }
    if (auto *button = findChild<QPushButton*>("removeSelectedTasks")) button->setEnabled(actions.canRemove);

    QStringList allStates;
    for (int row = 0; row < tasks_->rowCount(); ++row) {
        const auto *item = tasks_->item(row, 3);
        if (item) allStates.append(item->text());
    }
    const auto globalActions = DownloadTaskController::selectionActions(allStates);
    if (auto *button = findChild<QPushButton*>("allStartDownloads")) {
        const bool pausing = !taskController_.isGloballyPaused() && globalActions.canPause;
        button->setText(pausing ? "暂停全部" : "开始全部");
        button->setToolTip(pausing ? "暂停全部活动任务。" : "开始或继续全部可运行任务。");
    }
}

