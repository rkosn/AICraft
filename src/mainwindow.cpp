#include "mainwindow.h"
#include "model_link.h"
#include "modelscope_tree.h"
#include "civitai.h"
#include "network_error.h"
#include "network_request.h"
#include "download_resource_policy.h"
#include "app_settings.h"
#include "app_log.h"
#include "range_downloader.h"
#include "file_integrity.h"
#include "file_io.h"
#include <QtConcurrent/QtConcurrentRun>
#include <QLineEdit>
#include <QApplication>
#include <QPushButton>
#include <QLabel>
#include <QTableWidget>
#include <QHeaderView>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QDir>
#include <QFile>
#include <QNetworkAccessManager>
#include <QNetworkCookieJar>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QNetworkProxyFactory>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QWidget>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QSettings>
#include <QSignalBlocker>
#include <QTimer>
#include <QDesktopServices>
#include <QProcess>
#include <QRegularExpression>
#include <QSharedPointer>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QCheckBox>
#include <QUrl>
#include <QUrlQuery>
#include <QSpinBox>
#include <QComboBox>
#include <QStackedWidget>
#include <QTabBar>
#include <QProgressBar>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QButtonGroup>
#include <QFormLayout>
#include <QGridLayout>
#include <QFrame>
#include <QMenu>
#include <QElapsedTimer>
#include <QCryptographicHash>
#include <QThread>
#include <QDateTime>
#include <QStyledItemDelegate>
#include <QStyleOptionProgressBar>
#include <QIcon>
#include <functional>
#include <QPainter>
#include <QRubberBand>
#include <QMouseEvent>
#include <QMessageBox>
#include <QInputDialog>
#include <algorithm>
#include <cmath>
#include <utility>
#ifdef Q_OS_WIN
#include <objbase.h>
#include <shlobj.h>
#endif

namespace {
QString connectionProfileGroup(const QString &host) {
    const QByteArray normalized = host.trimmed().toLower().toUtf8();
    return QStringLiteral("downloadHostProfiles/%1")
        .arg(QString::fromLatin1(QCryptographicHash::hash(normalized, QCryptographicHash::Sha256).toHex()));
}

QString formatRemainingTime(qint64 bytesRemaining, double bytesPerSecond) {
    if (bytesRemaining <= 0 || bytesPerSecond <= 0.0) return {};
    const qint64 seconds = qint64(double(bytesRemaining) / bytesPerSecond);
    if (seconds >= 86400) return QString("%1天%2小时").arg(seconds / 86400).arg((seconds % 86400) / 3600);
    if (seconds >= 3600) return QString("%1小时%2分").arg(seconds / 3600).arg((seconds % 3600) / 60);
    if (seconds >= 60) return QString("%1分%2秒").arg(seconds / 60).arg(seconds % 60);
    return QString("%1秒").arg(seconds);
}

class TaskProgressDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override {
        static const QRegularExpression percentPattern("^(\\d{1,3})%$");
        const QString value = index.data(Qt::DisplayRole).toString();
        const auto match = percentPattern.match(value);
        if (!match.hasMatch()) {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }
        QStyleOptionProgressBar progress;
        progress.rect = option.rect.adjusted(5, 7, -5, -7);
        progress.minimum = 0;
        progress.maximum = 100;
        progress.progress = qBound(0, match.captured(1).toInt(), 100);
        progress.palette = option.palette;
        progress.text = value;
        progress.textVisible = true;
        progress.textAlignment = Qt::AlignCenter;
        progress.state = QStyle::State_Enabled;
        if (option.state & QStyle::State_Selected) progress.palette.setColor(QPalette::Highlight, option.palette.color(QPalette::Highlight));
        option.widget->style()->drawControl(QStyle::CE_ProgressBar, &progress, painter, option.widget);
    }
};

class FileSelectionHeader final : public QHeaderView {
public:
    explicit FileSelectionHeader(QWidget *parent = nullptr)
        : QHeaderView(Qt::Horizontal, parent) {
        setObjectName("fileSelectAllHeader");
    }

    void setCheckState(Qt::CheckState state) {
        checkState_ = state;
        viewport()->update();
    }
    Qt::CheckState checkState() const { return checkState_; }

    std::function<void()> toggleRequested;

protected:
    void paintSection(QPainter *painter, const QRect &rect, int logicalIndex) const override {
        QHeaderView::paintSection(painter, rect, logicalIndex);
        if (logicalIndex != 0) return;
        QStyleOptionButton option;
        option.rect = QRect(rect.center().x() - 7, rect.center().y() - 7, 14, 14);
        option.state = QStyle::State_Enabled;
        if (checkState_ == Qt::Checked) option.state |= QStyle::State_On;
        else if (checkState_ == Qt::PartiallyChecked) option.state |= QStyle::State_NoChange;
        else option.state |= QStyle::State_Off;
        style()->drawPrimitive(QStyle::PE_IndicatorCheckBox, &option, painter, this);
    }

    void mouseReleaseEvent(QMouseEvent *event) override {
        if (logicalIndexAt(event->pos()) == 0 && toggleRequested) {
            toggleRequested();
            event->accept();
            return;
        }
        QHeaderView::mouseReleaseEvent(event);
    }

private:
    Qt::CheckState checkState_ = Qt::Unchecked;
};

class CenteredFileCheckBox final : public QCheckBox {
public:
    using QCheckBox::QCheckBox;

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        QStyleOptionButton option;
        initStyleOption(&option);
        option.rect = QRect((width() - 16) / 2, (height() - 16) / 2, 16, 16);
        style()->drawControl(QStyle::CE_CheckBox, &option, &painter, this);
    }
};

class FileListTable final : public QTableWidget {
public:
    using QTableWidget::QTableWidget;
    int hoveredRow() const { return hoveredRow_; }
    std::function<void(int, int)> hoverChanged;

protected:
    void mouseMoveEvent(QMouseEvent *event) override {
        const int row = indexAt(event->pos()).row();
        if (row != hoveredRow_) {
            const int previous = hoveredRow_;
            hoveredRow_ = row;
            setProperty("hoveredRow", hoveredRow_);
            if (hoverChanged) hoverChanged(previous, hoveredRow_);
            viewport()->update();
        }
        QTableWidget::mouseMoveEvent(event);
    }
    void leaveEvent(QEvent *event) override {
        const int previous = hoveredRow_;
        hoveredRow_ = -1;
        setProperty("hoveredRow", hoveredRow_);
        if (hoverChanged) hoverChanged(previous, hoveredRow_);
        viewport()->update();
        QTableWidget::leaveEvent(event);
    }

private:
    int hoveredRow_ = -1;
};

class TaskTableItem final : public QTableWidgetItem {
public:
    using QTableWidgetItem::QTableWidgetItem;
    bool operator<(const QTableWidgetItem &other) const override {
        const int column = this->column();
        const QString left = text();
        const QString right = other.text();
        if (column == 2) {
            static const QRegularExpression percent("^(\\d{1,3})%");
            const auto leftMatch = percent.match(left), rightMatch = percent.match(right);
            const int leftValue = leftMatch.hasMatch() ? leftMatch.captured(1).toInt() : -1;
            const int rightValue = rightMatch.hasMatch() ? rightMatch.captured(1).toInt() : -1;
            return leftValue == rightValue ? QString::localeAwareCompare(left, right) < 0 : leftValue < rightValue;
        }
        if (column == 5 || column == 6) {
            static const QRegularExpression amount("^([0-9]+(?:\\.[0-9]+)?)\\s*(B|KB|MB|GB)(?:/s)?", QRegularExpression::CaseInsensitiveOption);
            auto bytes = [](const QString &value) {
                const auto match = amount.match(value);
                if (!match.hasMatch()) return -1.0;
                const double number = match.captured(1).toDouble();
                const QString unit = match.captured(2).toUpper();
                const int power = unit == "GB" ? 3 : unit == "MB" ? 2 : unit == "KB" ? 1 : 0;
                return number * std::pow(1024.0, power);
            };
            const double leftValue = bytes(left), rightValue = bytes(right);
            if (leftValue >= 0 && rightValue >= 0 && leftValue != rightValue) return leftValue < rightValue;
        }
        if (column == 8) {
            auto seconds = [](const QString &value) {
                static const QRegularExpression parts("(?:(\\d+)天)?(?:(\\d+)小时)?(?:(\\d+)分)?(?:(\\d+)秒)?");
                const auto match = parts.match(value);
                if (!match.hasMatch()) return qint64(-1);
                return match.captured(1).toLongLong() * 86400 + match.captured(2).toLongLong() * 3600 +
                       match.captured(3).toLongLong() * 60 + match.captured(4).toLongLong();
            };
            const qint64 leftValue = seconds(left), rightValue = seconds(right);
            if (leftValue >= 0 && rightValue >= 0 && leftValue != rightValue) return leftValue < rightValue;
        }
        return QString::localeAwareCompare(left, right) < 0;
    }
};

class TaskTableWidget final : public QTableWidget {
public:
    using QTableWidget::QTableWidget;
    bool isSelectingBlankArea() const { return selectingBlankArea_; }
    std::function<void()> selectionDragFinished;
protected:
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton && !indexAt(event->position().toPoint()).isValid()) {
            selectingBlankArea_ = true;
            selectionOrigin_ = event->position().toPoint();
            lastSelectedFirstRow_ = -1;
            lastSelectedLastRow_ = -1;
            selectionModel()->clearSelection();
            if (!rubberBand_) rubberBand_ = new QRubberBand(QRubberBand::Rectangle, viewport());
            rubberBand_->setGeometry(QRect(selectionOrigin_, QSize()));
            rubberBand_->show();
            event->accept();
            return;
        }
        QTableWidget::mousePressEvent(event);
    }
    void mouseMoveEvent(QMouseEvent *event) override {
        if (!selectingBlankArea_) {
            QTableWidget::mouseMoveEvent(event);
            return;
        }
        const QRect selectionRect = QRect(selectionOrigin_, event->position().toPoint()).normalized();
        rubberBand_->setGeometry(selectionRect);
        int firstVisibleRow = rowAt(selectionRect.top());
        int lastVisibleRow = rowAt(selectionRect.bottom());
        if (firstVisibleRow < 0 && selectionRect.top() < 0) {
            for (int row = 0; row < rowCount(); ++row) {
                if (!isRowHidden(row)) { firstVisibleRow = row; break; }
            }
        }
        if (lastVisibleRow < 0) {
            for (int row = rowCount() - 1; row >= 0; --row) {
                if (!isRowHidden(row)) { lastVisibleRow = row; break; }
            }
        }
        QItemSelection selection;
        if (firstVisibleRow >= 0 && lastVisibleRow >= 0) {
            const int first = qMin(firstVisibleRow, lastVisibleRow);
            const int last = qMax(firstVisibleRow, lastVisibleRow);
            if (first == lastSelectedFirstRow_ && last == lastSelectedLastRow_) {
                event->accept();
                return;
            }
            int rangeStart = -1;
            for (int row = first; row <= last + 1; ++row) {
                const bool included = row <= last && !isRowHidden(row);
                if (included && rangeStart < 0) rangeStart = row;
                if (!included && rangeStart >= 0) {
                    selection.select(model()->index(rangeStart, 0), model()->index(row - 1, columnCount() - 1));
                    rangeStart = -1;
                }
            }
            lastSelectedFirstRow_ = first;
            lastSelectedLastRow_ = last;
        } else if (lastSelectedFirstRow_ >= 0 || lastSelectedLastRow_ >= 0) {
            selectionModel()->clearSelection();
            lastSelectedFirstRow_ = -1;
            lastSelectedLastRow_ = -1;
        }
        selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        event->accept();
    }
    void mouseReleaseEvent(QMouseEvent *event) override {
        if (!selectingBlankArea_ || event->button() != Qt::LeftButton) {
            QTableWidget::mouseReleaseEvent(event);
            return;
        }
        selectingBlankArea_ = false;
        lastSelectedFirstRow_ = -1;
        lastSelectedLastRow_ = -1;
        if (rubberBand_) rubberBand_->hide();
        if (selectionDragFinished) selectionDragFinished();
        event->accept();
    }
private:
    QPoint selectionOrigin_;
    QRubberBand *rubberBand_ = nullptr;
    int lastSelectedFirstRow_ = -1;
    int lastSelectedLastRow_ = -1;
    bool selectingBlankArea_ = false;
};
}

MainWindow::MainWindow() : network_(new QNetworkAccessManager(this)) {
 setWindowIcon(QIcon(QStringLiteral(":/icons/aiji.ico")));
 network_->setObjectName("networkManager");
 network_->setCookieJar(new ModelScopeCookieJar);
 static const bool systemProxyEnabled = [] {
  QNetworkProxyFactory::setUseSystemConfiguration(true);
  return true;
 }();
 Q_UNUSED(systemProxyEnabled);
 setWindowTitle("AICraft · AI 工具箱"); resize(1160,760); setMinimumSize(900,600);
 auto *root=new QWidget(this); auto *shell=new QHBoxLayout(root); shell->setContentsMargins(0,0,0,0); shell->setSpacing(0);
 auto *side=new QWidget(root); side->setObjectName("sidebar"); side->setFixedWidth(200); auto *sl=new QVBoxLayout(side); sl->setContentsMargins(18,24,18,18); sl->setSpacing(8);
 auto *brand=new QLabel("AICraft"); brand->setObjectName("brand"); sl->addWidget(brand); auto *sub=new QLabel("AI 模型下载器"); sub->setObjectName("muted"); sl->addWidget(sub); sl->addSpacing(24);
 auto *main=new QWidget(root); auto *ml=new QVBoxLayout(main); ml->setContentsMargins(28,24,28,24); ml->setSpacing(16); auto *heading=new QLabel("模型解析"); heading->setObjectName("heading"); ml->addWidget(heading); status_=new QLabel("输入仓库名、平台链接或直接文件 URL。"); status_->setObjectName("status"); status_->setWordWrap(true); ml->addWidget(status_);
 pages_=new QStackedWidget(main); ml->addWidget(pages_,1);
 auto *parsePage=new QWidget; parsePage->setObjectName("modelAnalysisPage"); auto *pl=new QVBoxLayout(parsePage); pl->setContentsMargins(0,0,0,0); pl->setSpacing(12); auto *inputRow=new QHBoxLayout; repositoryPlatform_=new QComboBox;repositoryPlatform_->setObjectName("repositoryPlatform");repositoryPlatform_->addItem("自动识别","auto");repositoryPlatform_->addItem("Hugging Face","Hugging Face");repositoryPlatform_->addItem("魔塔 ModelScope","ModelScope");repositoryPlatform_->setCurrentIndex(0);inputRow->addWidget(repositoryPlatform_);input_=new QLineEdit; input_->setPlaceholderText("粘贴 Hugging Face、ModelScope、Civitai 或文件直链"); input_->setMinimumHeight(42); auto *parse=new QPushButton("解析链接"); parse->setObjectName("primary"); inputRow->addWidget(input_,1); inputRow->addWidget(parse); pl->addLayout(inputRow);
 search_=new QLineEdit; search_->setObjectName("fileSearch"); search_->setPlaceholderText("搜索当前文件夹"); auto *all=new QPushButton("全选"); all->setObjectName("selectAllFiles"); auto *none=new QPushButton("清除选择"); none->setObjectName("clearFileSelection"); auto *start=new QPushButton("下载所选文件"); start->setObjectName("downloadSelectedFiles"); auto *fileToolbar=new QWidget(parsePage); fileToolbar->setObjectName("fileSelectionToolbar"); auto *filterRow=new QHBoxLayout(fileToolbar); filterRow->setContentsMargins(0,0,0,0); filterRow->addWidget(search_,1); filterRow->addWidget(all); filterRow->addWidget(none); filterRow->addWidget(start); pl->addWidget(fileToolbar); civitaiVersion_=new QComboBox; civitaiVersion_->setObjectName("civitaiVersion"); civitaiVersion_->addItem("全部版本"); civitaiVersion_->hide(); pl->addWidget(civitaiVersion_); auto *folderBar=new QWidget(parsePage); folderBar->setObjectName("repositoryFolderBar"); auto *folderBarLayout=new QHBoxLayout(folderBar); folderBarLayout->setContentsMargins(0,0,0,0); repositoryFolderPath_=new QLabel("仓库根目录"); repositoryFolderPath_->setObjectName("repositoryFolderPath"); auto *parentFolder=new QPushButton("上一级"); parentFolder->setObjectName("parentRepositoryFolder"); folderBarLayout->addWidget(repositoryFolderPath_,1); folderBarLayout->addWidget(parentFolder); pl->addWidget(folderBar); connect(parentFolder,&QPushButton::clicked,this,[this]{const int separator=currentRepositoryDirectory_.lastIndexOf('/');currentRepositoryDirectory_=separator<0?QString():currentRepositoryDirectory_.left(separator);showRepositoryFiles({});}); connect(civitaiVersion_,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{selectedRemoteFileIndexes_.clear();currentRepositoryDirectory_=civitaiVersion_->currentText()=="全部版本"?QString():civitaiVersion_->currentText();showRepositoryFiles({});});
 files_=new FileListTable(0,4); files_->setObjectName("fileTable"); files_->setHorizontalHeader(new FileSelectionHeader(files_)); files_->setHorizontalHeaderLabels({"","名称","大小","类型"}); files_->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Fixed); files_->horizontalHeader()->resizeSection(0,54); files_->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Interactive); files_->horizontalHeader()->resizeSection(1,420); files_->horizontalHeader()->setSectionResizeMode(2,QHeaderView::Interactive); files_->horizontalHeader()->resizeSection(2,120); files_->horizontalHeader()->setSectionResizeMode(3,QHeaderView::Interactive); files_->horizontalHeader()->resizeSection(3,160); QSettings modelColumnSettings(QSettings::IniFormat,QSettings::UserScope,"AICraft","Downloader"); const int defaultModelWidths[]={54,420,120,160}; for(int column=1;column<4;++column) files_->horizontalHeader()->resizeSection(column,qBound(48,modelColumnSettings.value(QString("modelAnalysis/columnWidth%1").arg(column),defaultModelWidths[column]).toInt(),2400)); files_->horizontalHeader()->setSectionsClickable(true); files_->horizontalHeader()->setMinimumSectionSize(48); files_->setIconSize(QSize(20,20)); files_->verticalHeader()->hide(); files_->verticalHeader()->setDefaultSectionSize(42); files_->setAlternatingRowColors(true); files_->setShowGrid(false); files_->setMouseTracking(true); files_->setEditTriggers(QAbstractItemView::NoEditTriggers); files_->setSelectionBehavior(QAbstractItemView::SelectRows); files_->setSelectionMode(QAbstractItemView::NoSelection); files_->setContextMenuPolicy(Qt::CustomContextMenu); connect(files_,&QTableWidget::customContextMenuRequested,this,&MainWindow::showModelFileContextMenu); static_cast<FileListTable*>(files_)->hoverChanged=[this](int oldRow,int newRow){for(int row:{oldRow,newRow}){if(row<0||row>=files_->rowCount())continue;const QBrush background=row==newRow?QBrush(darkTheme_?QColor("#52788a"):QColor("#9fc6d0")):QBrush();for(int column=0;column<files_->columnCount();++column)if(auto *item=files_->item(row,column))item->setBackground(background);}}; connect(files_->horizontalHeader(),&QHeaderView::sectionResized,this,[this](int section,int,int newSize){if(section<1||section>3)return;const auto *header=files_->horizontalHeader();int otherWidth=header->sectionSize(0);for(int column=1;column<4;++column)if(column!=section)otherWidth+=header->sectionSize(column);const int available=qMax(header->minimumSectionSize(),files_->viewport()->width()-otherWidth);if(newSize>available){QSignalBlocker blocker(files_->horizontalHeader());files_->horizontalHeader()->resizeSection(section,available);}if(columnWidthSaveTimer_)columnWidthSaveTimer_->start();}); connect(files_,&QTableWidget::cellClicked,this,[this](int row,int column){Q_UNUSED(column);auto *name=files_->item(row,1);if(!name)return;const QVariant directoryData=name->data(Qt::UserRole+2);if(directoryData.isValid()){currentRepositoryDirectory_=directoryData.toString();showRepositoryFiles({});return;}if(auto *check=qobject_cast<QCheckBox*>(files_->cellWidget(row,0)))check->setChecked(!check->isChecked());});
 auto *fileResults=new QWidget(parsePage); fileResults->setObjectName("fileResultsContainer"); auto *fileResultsLayout=new QGridLayout(fileResults); fileResultsLayout->setContentsMargins(0,0,0,0); fileResultsLayout->addWidget(files_,0,0); auto *fileEmptyState=new QLabel("解析链接后，文件清单会显示在这里。",fileResults); fileEmptyState->setObjectName("fileEmptyState"); fileEmptyState->setAlignment(Qt::AlignCenter); fileEmptyState->setAttribute(Qt::WA_TransparentForMouseEvents); fileResultsLayout->addWidget(fileEmptyState,0,0,Qt::AlignCenter); pl->addWidget(fileResults,1); auto *pf=new QHBoxLayout; selectionSummary_=new QLabel("已选 0 个文件"); selectionSummary_->setObjectName("selectionSummary"); pf->addWidget(selectionSummary_); pf->addStretch(); pf->addWidget(new QLabel("确认后才会开始写入文件")); pl->addLayout(pf); pages_->addWidget(parsePage);
 auto *taskPage=new QWidget; taskPage->setObjectName("downloadTasksPage"); auto *tl=new QVBoxLayout(taskPage); tl->setContentsMargins(0,0,0,0); tl->setSpacing(8);
 auto *taskFilters = new QHBoxLayout; taskFilter_ = new QComboBox; taskFilter_->setObjectName("taskStatusFilter"); taskFilter_->addItems({"全部任务", "下载中", "排队中", "已暂停", "已完成", "失败", "已取消"}); auto *taskFilterLabel=new QLabel("状态"); taskFilterLabel->setObjectName("taskFilterLabel"); taskFilters->addWidget(taskFilterLabel); taskFilters->addWidget(taskFilter_); taskSelectionSummary_ = new QLabel("已选 0 项"); taskSelectionSummary_->setObjectName("taskSelectionSummary"); taskFilters->addWidget(taskSelectionSummary_); taskFilters->addStretch(); auto *taskHint=new QLabel("右键管理任务 · 拖动表头调整列宽"); taskHint->setObjectName("taskHint"); taskFilters->addWidget(taskHint); tl->addLayout(taskFilters);
 tasks_=new TaskTableWidget(0,9); tasks_->setObjectName("taskTable"); tasks_->setEditTriggers(QAbstractItemView::NoEditTriggers); tasks_->setSelectionBehavior(QAbstractItemView::SelectRows); tasks_->setSelectionMode(QAbstractItemView::ExtendedSelection); tasks_->setDragEnabled(false); tasks_->setDragDropMode(QAbstractItemView::NoDragDrop); tasks_->setHorizontalHeaderLabels({"文件","来源","完成率","状态","保存位置","已下载/总大小","下载速度","时间","剩余时间"}); tasks_->setColumnHidden(4,true); tasks_->setContextMenuPolicy(Qt::CustomContextMenu); tasks_->verticalHeader()->hide(); tasks_->setAlternatingRowColors(true); tasks_->setMouseTracking(true); tl->addWidget(tasks_,1);
 tasks_->setItemDelegateForColumn(2, new TaskProgressDelegate(tasks_));
 auto *taskHeader=tasks_->horizontalHeader(); taskHeader->setSectionsMovable(true); taskHeader->setSectionsClickable(true); taskHeader->setSortIndicatorShown(true); taskHeader->setMinimumSectionSize(48); taskHeader->setSectionResizeMode(QHeaderView::Interactive); taskHeader->setContextMenuPolicy(Qt::CustomContextMenu); taskHeader->moveSection(6,1); taskHeader->moveSection(3,2); taskHeader->moveSection(6,3); taskHeader->moveSection(5,4); taskHeader->moveSection(7,6); taskHeader->moveSection(8,2);
 const int defaultTaskWidths[] = {330, 105, 78, 150, 0, 145, 125, 145, 105};
 QSettings taskTableSettings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
 if (taskTableSettings.value("downloadTable/layoutVersion", 0).toInt() < 4) {
     for (int visual = 0; visual < tasks_->columnCount(); ++visual)
         taskTableSettings.remove(QString("downloadTable/visualOrder%1").arg(visual));
     taskTableSettings.setValue("downloadTable/layoutVersion", 4);
 }
 for (int column = 0; column < tasks_->columnCount(); ++column) {
     if (column == 4) continue;
     const int width = taskTableSettings.value(QString("downloadTable/columnWidth%1").arg(column), defaultTaskWidths[column]).toInt();
     taskHeader->resizeSection(column, qBound(48, width, 1600));
     if (taskTableSettings.contains(QString("downloadTable/columnVisible%1").arg(column)))
         tasks_->setColumnHidden(column, !taskTableSettings.value(QString("downloadTable/columnVisible%1").arg(column)).toBool());
 }
 for (int visual = 0; visual < tasks_->columnCount(); ++visual) {
     const int logical = taskTableSettings.value(QString("downloadTable/visualOrder%1").arg(visual),
     QVector<int>{0, 6, 8, 2, 5, 3, 1, 7, 4}.value(visual)).toInt();
     if (logical < 0 || logical >= tasks_->columnCount()) continue;
     const int current = taskHeader->visualIndex(logical);
     if (current != visual) taskHeader->moveSection(current, visual);
 }
 tasks_->setColumnHidden(4, true);
 columnWidthSaveTimer_ = new QTimer(this);
 columnWidthSaveTimer_->setSingleShot(true);
 columnWidthSaveTimer_->setInterval(350);
 connect(taskHeader, &QHeaderView::sectionResized, this, [this] { columnWidthSaveTimer_->start(); });
 connect(taskHeader, &QHeaderView::sectionMoved, this, [this] { columnWidthSaveTimer_->start(); });
 connect(taskHeader, &QHeaderView::customContextMenuRequested, this, &MainWindow::showTaskHeaderContextMenu);
 connect(columnWidthSaveTimer_, &QTimer::timeout, this, [this] { saveTaskTableColumnWidths(); });
 connect(taskHeader, &QHeaderView::sectionClicked, this, [this, taskHeader](int section) {
     if (section == 4 || tasks_->isColumnHidden(section)) return;
     const auto order = lastSortedTaskColumn_ == section
         ? (lastTaskSortOrder_ == Qt::AscendingOrder ? Qt::DescendingOrder : Qt::AscendingOrder)
         : Qt::AscendingOrder;
     if (!sortTasksByColumn(section, order)) {
         status_->setText("下载、排队或暂停任务存在时暂不排序；任务结束后可按表头排序。");
         return;
     }
     taskHeader->setSortIndicator(section, order);
     lastSortedTaskColumn_ = section;
     lastTaskSortOrder_ = order;
 });
 connect(taskFilter_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { updateTaskFilter(); });
 connect(tasks_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
     if (item->column() == 0) item->setToolTip(item->text());
     if (item->column() == 3) { item->setToolTip(item->text()); updateTaskFilter(); }
 });
 auto *taskTable = static_cast<TaskTableWidget*>(tasks_);
 taskTable->selectionDragFinished = [this] { updateTaskSelectionActions(); };
 connect(tasks_->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this, taskTable] {
     if (!taskTable->isSelectingBlankArea()) updateTaskSelectionActions();
 });
 auto *taWidget=new QWidget(taskPage); taWidget->setObjectName("taskActions"); auto *ta=new QVBoxLayout(taWidget); ta->setContentsMargins(0,0,0,0); ta->setSpacing(6);
 auto *selectedActions=new QHBoxLayout; selectedActions->setObjectName("taskSelectionActions"); auto *globalActions=new QHBoxLayout; globalActions->setObjectName("taskGlobalActions");
 auto *pauseSelected=new QPushButton("暂停任务"); pauseSelected->setObjectName("pauseSelectedTasks");
 auto *resumeSelected=new QPushButton("继续/重试"); resumeSelected->setToolTip("暂停任务从已有进度继续；失败或取消任务会重新获取下载链接后重试。"); resumeSelected->setObjectName("resumeSelectedTasks");
 auto *removeSelected=new QPushButton("删除任务"); removeSelected->setObjectName("removeSelectedTasks");
 auto *allStart=new QPushButton("全部开始下载"); allStart->setObjectName("allStartDownloads");
 auto *allDelete=new QPushButton("全部删除"); allDelete->setObjectName("deleteAllTasks");
 auto *clearFinished=new QPushButton("清除已完成"); clearFinished->setObjectName("clearFinishedTasks");
 auto *pause=new QPushButton("暂停全部下载"); pause->setToolTip("暂停所有正在下载的任务；再次点击后继续全部任务。"); pause->setObjectName("pauseDownloads");
 auto *cancel=new QPushButton("取消全部下载"); cancel->setObjectName("cancelDownloads");
 auto *selectedLabel=new QLabel("批量操作"); selectedLabel->setObjectName("taskActionGroupLabel"); selectedActions->addWidget(selectedLabel);
 for (auto *button : {pauseSelected, resumeSelected, removeSelected}) selectedActions->addWidget(button);
 selectedActions->addStretch();
 auto *globalLabel=new QLabel("全部任务"); globalLabel->setObjectName("taskActionGroupLabel"); globalActions->addWidget(globalLabel);
 for (auto *button : {allStart, allDelete, clearFinished}) globalActions->addWidget(button);
 globalActions->addWidget(pause); globalActions->addWidget(cancel); globalActions->addStretch();
 ta->addLayout(selectedActions); ta->addLayout(globalActions);
 connect(pauseSelected,&QPushButton::clicked,this,&MainWindow::pauseSelectedTasks);
 connect(resumeSelected,&QPushButton::clicked,this,&MainWindow::resumeSelectedTasks);
 connect(removeSelected,&QPushButton::clicked,this,&MainWindow::removeSelectedTasks);
 connect(allStart,&QPushButton::clicked,this,&MainWindow::startAllDownloads);
 connect(allDelete,&QPushButton::clicked,this,&MainWindow::deleteAllTasks);
 connect(tasks_,&QTableWidget::customContextMenuRequested,this,&MainWindow::showTaskContextMenu);
 tl->insertWidget(1,taWidget); pages_->addWidget(taskPage); updateTaskSelectionActions();
 auto *pluginPage=new QWidget; pluginPage->setObjectName("comfyPluginPage"); auto *cpl=new QVBoxLayout(pluginPage); cpl->setContentsMargins(0,0,0,0); cpl->setSpacing(12);
 comfyPluginTabs_=new QTabBar(pluginPage); comfyPluginTabs_->setObjectName("comfyPluginTabs"); comfyPluginTabs_->setExpanding(false); comfyPluginTabs_->addTab("插件"); comfyPluginTabs_->addTab("已安装插件"); cpl->addWidget(comfyPluginTabs_);
 auto *pluginProgressRow=new QWidget(pluginPage); auto *pluginProgressLayout=new QHBoxLayout(pluginProgressRow); pluginProgressLayout->setContentsMargins(0,0,0,0); pluginProgressLayout->setSpacing(8);
 pluginInstallProgress_=new QProgressBar(pluginProgressRow); pluginInstallProgress_->setObjectName("comfyPluginInstallProgress"); pluginInstallProgress_->setRange(0,100); pluginInstallProgress_->setValue(0); pluginInstallProgress_->setFormat("%p%  正在安装插件"); pluginInstallProgress_->setTextVisible(true); pluginInstallProgress_->hide(); pluginProgressLayout->addWidget(pluginInstallProgress_,1);
 cancelPluginDependenciesButton_=new QPushButton("取消依赖安装",pluginProgressRow); cancelPluginDependenciesButton_->setObjectName("cancelComfyDependencyInstall"); cancelPluginDependenciesButton_->hide(); pluginProgressLayout->addWidget(cancelPluginDependenciesButton_); connect(cancelPluginDependenciesButton_,&QPushButton::clicked,this,&MainWindow::cancelComfyPluginDependencies); cpl->addWidget(pluginProgressRow);
 pluginDependencyOutput_=new QPlainTextEdit(pluginPage); pluginDependencyOutput_->setObjectName("comfyDependencyOutput"); pluginDependencyOutput_->setReadOnly(true); pluginDependencyOutput_->setPlaceholderText("pip 安装输出会显示在这里"); pluginDependencyOutput_->setMaximumBlockCount(120); pluginDependencyOutput_->setMaximumHeight(140); pluginDependencyOutput_->hide(); cpl->addWidget(pluginDependencyOutput_);
 comfyPluginViews_=new QStackedWidget(pluginPage); comfyPluginViews_->setObjectName("comfyPluginViews"); cpl->addWidget(comfyPluginViews_,1);
 auto *searchView=new QWidget; auto *searchLayout=new QVBoxLayout(searchView); searchLayout->setContentsMargins(0,0,0,0); searchLayout->setSpacing(10);
 auto *searchRow=new QHBoxLayout; pluginSearch_=new QLineEdit; pluginSearch_->setObjectName("comfyPluginSearch"); pluginSearch_->setPlaceholderText("搜索关键词，或粘贴 GitHub / GitLab 仓库地址或 git clone 命令"); auto *searchPlugins=new QPushButton("搜索 / 安装"); searchPlugins->setObjectName("searchComfyPlugins"); searchRow->addWidget(pluginSearch_,1); searchRow->addWidget(searchPlugins); searchLayout->addLayout(searchRow);
 auto *pluginCaption=new QLabel("搜索 GitHub 与 GitLab 的公开仓库；安装前确认仓库确实是 ComfyUI 插件。不会自动运行插件脚本或安装依赖。"); pluginCaption->setWordWrap(true); pluginCaption->setObjectName("muted"); searchLayout->addWidget(pluginCaption);
 pluginResults_=new QTableWidget(0,3); pluginResults_->setObjectName("comfyPluginResults"); pluginResults_->setHorizontalHeaderLabels({"仓库","简介","操作"}); pluginResults_->horizontalHeader()->setSectionResizeMode(0,QHeaderView::ResizeToContents); pluginResults_->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Stretch); pluginResults_->horizontalHeader()->setSectionResizeMode(2,QHeaderView::ResizeToContents); pluginResults_->setEditTriggers(QAbstractItemView::NoEditTriggers); pluginResults_->verticalHeader()->hide(); searchLayout->addWidget(pluginResults_,1); comfyPluginViews_->addWidget(searchView);
 installedPlugins_=new QTableWidget(0,3); installedPlugins_->setObjectName("installedComfyPlugins"); installedPlugins_->setHorizontalHeaderLabels({"名称","修改时间","操作"}); installedPlugins_->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Stretch); installedPlugins_->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Fixed); installedPlugins_->setColumnWidth(1,170); installedPlugins_->horizontalHeader()->setSectionResizeMode(2,QHeaderView::Fixed); installedPlugins_->setColumnWidth(2,360); installedPlugins_->setSortingEnabled(false); installedPlugins_->horizontalHeader()->setSortIndicatorShown(true); installedPlugins_->horizontalHeader()->setSortIndicator(0,Qt::AscendingOrder); installedPlugins_->verticalHeader()->setDefaultSectionSize(56); installedPlugins_->verticalHeader()->hide(); installedPlugins_->setAlternatingRowColors(true); installedPlugins_->setEditTriggers(QAbstractItemView::NoEditTriggers); connect(installedPlugins_->horizontalHeader(),&QHeaderView::sectionClicked,this,[this](int column){if(column!=0&&column!=1)return;comfyPluginSortOrder_=comfyPluginSortColumn_==column&&comfyPluginSortOrder_==Qt::AscendingOrder?Qt::DescendingOrder:Qt::AscendingOrder;comfyPluginSortColumn_=column;installedPlugins_->sortItems(column,comfyPluginSortOrder_);installedPlugins_->horizontalHeader()->setSortIndicator(column,comfyPluginSortOrder_);}); comfyPluginViews_->addWidget(installedPlugins_); connect(comfyPluginTabs_,&QTabBar::currentChanged,this,[this](int index){comfyPluginViews_->setCurrentIndex(index);if(index==1)refreshComfyPlugins();}); pages_->addWidget(pluginPage);
 auto *settingsPage = new QWidget;
 settingsPage->setObjectName("settingsPage");
 auto *stl = new QVBoxLayout(settingsPage);
 stl->setContentsMargins(0, 4, 0, 12);
 stl->setSpacing(0);

 auto makeField = [](const QString &title, QWidget *control, const QString &hint = QString()) {
     auto *field = new QWidget;
     auto *layout = new QVBoxLayout(field);
     layout->setContentsMargins(0, 0, 0, 0);
     layout->setSpacing(6);
     auto *label = new QLabel(title);
     label->setObjectName("settingsFieldLabel");
     layout->addWidget(label);
     layout->addWidget(control);
     if (!hint.isEmpty()) {
         auto *description = new QLabel(hint);
         description->setObjectName("settingsHint");
         description->setWordWrap(true);
         layout->addWidget(description);
     }
     return field;
 };
 auto addSection = [stl](const QString &title, const QString &description, QWidget *panel) {
     auto *row = new QWidget;
     row->setObjectName("settingsSection");
     auto *layout = new QHBoxLayout(row);
     layout->setContentsMargins(0, 18, 0, 18);
     layout->setSpacing(24);
     auto *copy = new QWidget(row);
     copy->setObjectName("settingsSectionCopy");
     auto *copyLayout = new QVBoxLayout(copy);
     copyLayout->setContentsMargins(0, 2, 0, 0);
     copyLayout->setSpacing(8);
     auto *heading = new QLabel(title, copy);
     heading->setObjectName("settingsSectionTitle");
     auto *body = new QLabel(description, copy);
     body->setObjectName("settingsDescription");
     body->setWordWrap(true);
     copyLayout->addWidget(heading);
     copyLayout->addWidget(body);
     copyLayout->addStretch();
     layout->addWidget(copy, 1, Qt::AlignTop);
     panel->setObjectName("settingsPanel");
     panel->setAttribute(Qt::WA_StyledBackground);
     layout->addWidget(panel, 4);
     stl->addWidget(row);
     auto *separator = new QFrame;
     separator->setObjectName("settingsDivider");
     separator->setFrameShape(QFrame::HLine);
     separator->setFrameShadow(QFrame::Plain);
     separator->setFixedHeight(1);
     stl->addWidget(separator);
 };

 QSettings settings("AICraft", "Downloader");
 endpoint_ = new QComboBox;
 endpoint_->setObjectName("hfSource");
 endpoint_->addItem("Hugging Face 官网", "https://huggingface.co");
 endpoint_->addItem("hf-mirror.com", "https://hf-mirror.com");
 const int savedSource = endpoint_->findData(settings.value("hfEndpoint", "https://huggingface.co").toString());
 endpoint_->setCurrentIndex(savedSource < 0 ? 0 : savedSource);
 connect(endpoint_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
     QSettings("AICraft", "Downloader").setValue("hfEndpoint", endpoint_->currentData().toString());
 });
 folder_ = new QLineEdit(settings.value("downloadDirectory", QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)).toString());
 folder_->setObjectName("downloadDirectory");
 auto *browse = new QPushButton("选择目录");
 auto *directoryRow = new QHBoxLayout;
 directoryRow->setContentsMargins(0, 0, 0, 0);
 directoryRow->setSpacing(8);
 directoryRow->addWidget(folder_, 1);
 directoryRow->addWidget(browse);
 auto *locationPanel = new QWidget;
 auto *locationLayout = new QFormLayout(locationPanel);
 locationLayout->setContentsMargins(16, 16, 16, 16);
 locationLayout->setHorizontalSpacing(16);
 locationLayout->setVerticalSpacing(14);
 locationLayout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
 locationLayout->addRow("默认保存目录", directoryRow);
 locationLayout->addRow("Hugging Face 下载源", endpoint_);
 addSection("文件保存与来源", "设置模型文件的默认位置，并选择 Hugging Face 官方站点或镜像。", locationPanel);

 comfyRoot_=new QLineEdit(settings.value("comfyUiRoot").toString()); comfyRoot_->setObjectName("comfyRootDirectory"); comfyRoot_->setPlaceholderText("选择 ComfyUI 根目录");
 auto *browseComfy=new QPushButton("浏览…"); browseComfy->setObjectName("chooseComfyDirectory");
 auto *comfyRootRow=new QHBoxLayout; comfyRootRow->addWidget(comfyRoot_,1); comfyRootRow->addWidget(browseComfy);
 comfyPython_=new QLineEdit(settings.value("comfyPythonPath").toString()); comfyPython_->setObjectName("comfyPythonPath"); comfyPython_->setPlaceholderText("例如 ComfyUI\\python_embeded\\python.exe");
 auto *browsePython=new QPushButton("浏览…"); browsePython->setObjectName("chooseComfyPython");
 auto *pythonRow=new QHBoxLayout; pythonRow->addWidget(comfyPython_,1); pythonRow->addWidget(browsePython);
 auto *comfyPanel=new QWidget; auto *comfyLayout=new QFormLayout(comfyPanel); comfyLayout->setContentsMargins(16,16,16,16); comfyLayout->setVerticalSpacing(14);
 comfyLayout->addRow("ComfyUI 目录",comfyRootRow); comfyLayout->addRow("ComfyUI Python",pythonRow);
 auto *autoInstallDependencies=new QCheckBox("安装插件后自动安装 requirements.txt 依赖"); autoInstallDependencies->setObjectName("autoInstallComfyDependencies"); autoInstallDependencies->setChecked(settings.value("autoInstallComfyDependencies",false).toBool()); comfyLayout->addRow("自动安装依赖",autoInstallDependencies);
 connect(autoInstallDependencies,&QCheckBox::toggled,this,[](bool enabled){QSettings("AICraft","Downloader").setValue("autoInstallComfyDependencies",enabled);});
 gitProxyEnabled_=new QCheckBox("Git 操作使用代理"); gitProxyEnabled_->setObjectName("gitProxyEnabled"); gitProxyEnabled_->setChecked(settings.value("gitProxyEnabled",false).toBool());
 gitProxyUrl_=new QLineEdit(settings.value("gitProxyUrl","http://127.0.0.1:7897").toString()); gitProxyUrl_->setObjectName("gitProxyUrl"); gitProxyUrl_->setPlaceholderText("http://127.0.0.1:7897");
 comfyLayout->addRow("Git 代理",gitProxyEnabled_); comfyLayout->addRow("代理地址",gitProxyUrl_); gitProxyUrl_->setEnabled(gitProxyEnabled_->isChecked());
 connect(gitProxyEnabled_,&QCheckBox::toggled,this,[this](bool enabled){gitProxyUrl_->setEnabled(enabled);QSettings("AICraft","Downloader").setValue("gitProxyEnabled",enabled);});
 connect(gitProxyUrl_,&QLineEdit::editingFinished,this,[this]{QSettings("AICraft","Downloader").setValue("gitProxyUrl",gitProxyUrl_->text().trimmed());});
 addSection("ComfyUI 环境", "配置 ComfyUI 安装目录和它使用的 Python，用于管理插件及安装插件依赖。",comfyPanel);
 connect(searchPlugins,&QPushButton::clicked,this,&MainWindow::searchComfyPlugins);
 connect(pluginSearch_,&QLineEdit::returnPressed,this,&MainWindow::searchComfyPlugins);
 connect(browseComfy,&QPushButton::clicked,this,[this]{const QString dir=QFileDialog::getExistingDirectory(this,"选择 ComfyUI 根目录",comfyRoot_->text());if(!dir.isEmpty()){comfyRoot_->setText(dir);QSettings("AICraft","Downloader").setValue("comfyUiRoot",dir);refreshComfyPlugins();}});
 connect(comfyRoot_,&QLineEdit::editingFinished,this,[this]{QSettings("AICraft","Downloader").setValue("comfyUiRoot",comfyRoot_->text().trimmed());refreshComfyPlugins();});
 connect(browsePython,&QPushButton::clicked,this,[this]{const QString file=QFileDialog::getOpenFileName(this,"选择 ComfyUI Python",comfyPython_->text(),"Python (python.exe)");if(!file.isEmpty()){comfyPython_->setText(file);QSettings("AICraft","Downloader").setValue("comfyPythonPath",file);}});
 connect(comfyPython_,&QLineEdit::editingFinished,this,[this]{QSettings("AICraft","Downloader").setValue("comfyPythonPath",comfyPython_->text().trimmed());});

 concurrency_ = new QSpinBox;
 concurrency_->setObjectName("fileConcurrency");
 concurrency_->setRange(1, 8);
 concurrency_->setValue(settings.value("fileConcurrency", 3).toInt());
 chunkThreads_ = new QSpinBox;
 chunkThreads_->setObjectName("chunkThreads");
 chunkThreads_->setRange(1, 8);
 chunkThreads_->setValue(qBound(1, settings.value("chunkThreads", 4).toInt(), 8));
 auto *transferPanel = new QWidget;
 auto *transferLayout = new QGridLayout(transferPanel);
 transferLayout->setContentsMargins(16, 16, 16, 16);
 transferLayout->setHorizontalSpacing(18);
 transferLayout->setVerticalSpacing(16);
 transferLayout->addWidget(makeField("同时下载文件数", concurrency_, "控制并行下载的文件数量。"), 0, 0);
 transferLayout->addWidget(makeField("单文件分块线程数", chunkThreads_, "仅对支持 Range 的大文件生效。"), 0, 1);
 auto *adaptiveInfo = new QLabel("文件达到 1 MB 后才启用分块；HTTP 请求数按处理器和并发文件数自动限制，超大文件最多使用 2 个分块。每个网络回复最多缓冲 256 KB。");
 adaptiveInfo->setObjectName("settingsHint");
 adaptiveInfo->setWordWrap(true);
 transferLayout->addWidget(adaptiveInfo, 1, 0, 1, 2);
 transferLayout->setColumnStretch(0, 1);
 transferLayout->setColumnStretch(1, 1);
 addSection("下载并发", "平衡下载速度与电脑响应。大文件可分块并行传输。", transferPanel);
 connect(chunkThreads_, qOverload<int>(&QSpinBox::valueChanged), this, [](int value) {
     QSettings("AICraft", "Downloader").setValue("chunkThreads", value);
 });

 token_ = new QLineEdit;
 token_->setObjectName("hfToken");
 token_->setEchoMode(QLineEdit::Password);
 token_->setPlaceholderText("粘贴访问令牌");
 civitaiKey_ = new QLineEdit;
 civitaiKey_->setObjectName("civitaiKey");
 civitaiKey_->setEchoMode(QLineEdit::Password);
 civitaiKey_->setPlaceholderText("粘贴 API Key");
 modelScopeToken_ = new QLineEdit;
 modelScopeToken_->setObjectName("modelScopeToken");
 modelScopeToken_->setEchoMode(QLineEdit::Password);
 modelScopeToken_->setPlaceholderText("粘贴 Access Token");
 auto *credentialPanel = new QWidget;
 auto *credentialLayout = new QGridLayout(credentialPanel);
 credentialLayout->setContentsMargins(16, 16, 16, 16);
 credentialLayout->setHorizontalSpacing(18);
 credentialLayout->setVerticalSpacing(14);
 credentialLayout->addWidget(makeField("Hugging Face Token", token_, "仅本次运行有效；访问私有仓库时填写。"), 0, 0);
 credentialLayout->addWidget(makeField("ModelScope Access Token", modelScopeToken_, "仅本次运行有效；访问受限仓库时填写。"), 0, 1);
 credentialLayout->addWidget(makeField("Civitai API Key", civitaiKey_, "访问受限模型时填写。"), 1, 0, 1, 2);
 credentialLayout->setColumnStretch(0, 1);
 credentialLayout->setColumnStretch(1, 1);
 addSection("访问凭据", "私有仓库或受限模型需要令牌时，在此临时提供。输入内容不会保存到设置中。", credentialPanel);
 connect(modelScopeToken_, &QLineEdit::textChanged, this, [this] { applyModelScopeToken(); });

 auto *appearancePanel = new QWidget;
 auto *appearanceLayout = new QVBoxLayout(appearancePanel);
 appearanceLayout->setContentsMargins(16, 14, 16, 14);
 appearanceLayout->setSpacing(12);
 auto *themeRow = new QHBoxLayout;
 auto *themeCopy = new QVBoxLayout;
 themeCopy->setSpacing(3);
 auto *themeLabel = new QLabel("颜色主题");
 themeLabel->setObjectName("settingsFieldLabel");
 auto *themeDescription = new QLabel("在浅色和深色界面之间切换");
 themeDescription->setObjectName("settingsHint");
 themeCopy->addWidget(themeLabel);
 themeCopy->addWidget(themeDescription);
 auto *theme = new QPushButton("切换浅色主题");
 theme->setObjectName("themeToggle");
 themeRow->addLayout(themeCopy, 1);
 themeRow->addWidget(theme);
 appearanceLayout->addLayout(themeRow);
 auto *logRow = new QHBoxLayout;
 logRow->setSpacing(12);
 auto *logPath = new QLabel("日志文件：" + appLogFilePath());
 logPath->setObjectName("logFilePath");
 logPath->setWordWrap(true);
 logRow->addWidget(logPath, 1);
 auto *openLog = new QPushButton("打开日志目录");
 openLog->setObjectName("openLogDirectory");
 logRow->addWidget(openLog);
 appearanceLayout->addLayout(logRow);
 addSection("界面与日志", "主题设置会保留；日志文件可用于排查下载和连接问题。", appearancePanel);
 connect(openLog, &QPushButton::clicked, this, [] {
     const QString path = appLogFilePath();
     if (!path.isEmpty()) QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
 });
 connect(theme, &QPushButton::clicked, this, [this, theme] {
     darkTheme_ = !darkTheme_;
     QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
     settings.setValue("darkTheme", darkTheme_);
     settings.sync();
     applyTheme();
     theme->setText(darkTheme_ ? "切换浅色主题" : "切换深色主题");
 });
 auto *settingsScroll = new QScrollArea;
 settingsScroll->setObjectName("settingsScroll");
 settingsScroll->setWidgetResizable(true);
 settingsScroll->setFrameShape(QFrame::NoFrame);
 settingsScroll->setWidget(settingsPage);
 pages_->addWidget(settingsScroll);
 const QStringList names{"模型解析","下载任务","ComfyUI 插件","设置"}; const QStringList descriptions{"粘贴链接，检查文件清单并确认下载。","查看下载进度与任务状态。","搜索、安装和管理 ComfyUI 自定义节点。","配置凭据、来源和默认保存目录。"}; auto *group=new QButtonGroup(this); group->setExclusive(true); for(int i=0;i<names.size();++i){auto *nav=new QPushButton(names[i],side);nav->setObjectName("nav");nav->setCheckable(true);group->addButton(nav,i);navButtons_.append(nav);sl->addWidget(nav);connect(nav,&QPushButton::clicked,this,[this,i,heading,nav,names,descriptions]{if(i==2&&!QFileInfo(QDir(comfyRoot_->text().trimmed()).filePath("main.py")).exists()&&!QFileInfo(QDir(comfyRoot_->text().trimmed()).filePath("ComfyUI/main.py")).exists()){QMessageBox::warning(this,"需要设置 ComfyUI 目录","尚未设置 ComfyUI 根目录。请在接下来的设置页面选择包含 main.py 的 ComfyUI 文件夹。",QMessageBox::Ok);pages_->setCurrentIndex(3);status_->setText("请在设置页配置 ComfyUI 目录后再使用插件管理。");return;}pages_->setCurrentIndex(i);heading->setText(names[i]);nav->setChecked(true);status_->setText(descriptions[i]);});if(i==0)nav->setChecked(true);} connect(pages_,&QStackedWidget::currentChanged,this,[this,heading,names](int index){if(index>=0&&index<names.size()){heading->setText(names[index]);if(index<navButtons_.size())navButtons_[index]->setChecked(true);}}); sl->addStretch(); auto *foot=new QLabel("Windows · Qt 6"); foot->setObjectName("muted"); sl->addWidget(foot); shell->addWidget(side); shell->addWidget(main,1); setCentralWidget(root);for(auto *button:findChildren<QPushButton*>())button->setFocusPolicy(Qt::TabFocus);for(auto *table:{files_,tasks_,pluginResults_,installedPlugins_}){table->setFocusPolicy(Qt::TabFocus);table->horizontalHeader()->setFocusPolicy(Qt::TabFocus);table->verticalHeader()->setFocusPolicy(Qt::TabFocus);}historySaveTimer_=new QTimer(this);historySaveTimer_->setSingleShot(true);historySaveTimer_->setInterval(5000);connect(historySaveTimer_,&QTimer::timeout,this,[this]{persistTaskHistory();});
 taskUiRefreshTimer_ = new QTimer(this);
 taskUiRefreshTimer_->setObjectName("taskUiRefreshTimer");
 taskUiRefreshTimer_->setSingleShot(true);
 taskUiRefreshTimer_->setInterval(250);
 connect(taskUiRefreshTimer_, &QTimer::timeout, this, &MainWindow::flushTaskProgress);
 connect(parse,&QPushButton::clicked,this,&MainWindow::resolve); connect(input_,&QLineEdit::returnPressed,this,&MainWindow::resolve); connect(start,&QPushButton::clicked,this,[this]{const int previousTaskCount=tasks_->rowCount();download();if(tasks_->rowCount()>previousTaskCount)pages_->setCurrentIndex(1);}); connect(search_,&QLineEdit::textChanged,this,&MainWindow::filterFiles); connect(all,&QPushButton::clicked,this,[this]{if(source_=="ModelScope"&&!modelScopeListingComplete_){status_->setText("ModelScope 清单尚未确认完整，无法全选；可手动选择当前已加载的文件。");return;}for(int i=0;i<files_->rowCount();++i)if(auto *check=qobject_cast<QCheckBox*>(files_->cellWidget(i,0)))check->setChecked(true);}); connect(none,&QPushButton::clicked,this,[this]{selectedRemoteFileIndexes_.clear();for(int i=0;i<files_->rowCount();++i)if(auto *check=qobject_cast<QCheckBox*>(files_->cellWidget(i,0)))check->setChecked(false);updateSelectionSummary();}); if(auto *header=static_cast<FileSelectionHeader*>(files_->horizontalHeader()))header->toggleRequested=[this,header]{if(source_=="ModelScope"&&!modelScopeListingComplete_){status_->setText("ModelScope 清单尚未确认完整，无法全选；可手动选择当前已加载的文件。");return;}const bool select=header->checkState()!=Qt::Checked;for(int i=0;i<files_->rowCount();++i)if(auto *check=qobject_cast<QCheckBox*>(files_->cellWidget(i,0)))check->setChecked(select);updateSelectionSummary();}; connect(browse,&QPushButton::clicked,this,[this]{const auto d=QFileDialog::getExistingDirectory(this,"选择保存目录",folder_->text());if(!d.isEmpty()){folder_->setText(d);QSettings settings("AICraft","Downloader");saveDownloadDirectory(settings,d);}}); connect(folder_,&QLineEdit::textChanged,this,[this](const QString &path){QSettings settings("AICraft","Downloader");saveDownloadDirectory(settings,path);}); connect(concurrency_,qOverload<int>(&QSpinBox::valueChanged),this,[](int n){QSettings("AICraft","Downloader").setValue("fileConcurrency",n);});
 connect(cancel,&QPushButton::clicked,this,[this,pause]{downloadsPaused_=false;pause->setText("暂停全部下载");while(!pendingDownloads_.isEmpty()){const auto job=pendingDownloads_.dequeue();tasks_->item(job.row,3)->setText("已取消");tasks_->item(job.row,2)->setText("—");}for(int row=0;row<tasks_->rowCount();++row)if(tasks_->item(row,3)->text().startsWith("等待自动重试")){tasks_->item(row,2)->setText("—");tasks_->item(row,3)->setText("已取消");}for(int row=0;row<tasks_->rowCount();++row)if(tasks_->item(row,3)->text()=="校验中"){canceledVerificationRows_.insert(row);tasks_->item(row,3)->setText("取消中");}const auto rangeWorkers=rangeDownloads_.values();for(auto *worker:rangeWorkers)worker->cancel();for(auto *reply:activeFiles_.keys()){canceledDownloadReplies_.insert(reply);reply->abort();}status_->setText("已取消下载任务。");persistTaskHistory();}); connect(pause,&QPushButton::clicked,this,[this,pause]{downloadsPaused_=!downloadsPaused_;for(auto *worker:rangeDownloads_)worker->setPaused(downloadsPaused_);for(auto *reply:activeFiles_.keys()){if(downloadsPaused_)reply->setReadBufferSize(1);else{reply->setReadBufferSize(DownloadResourcePolicy::replyBufferBytes);if(activeFiles_.contains(reply))writeReplyData(reply);}}for(int row=0;row<tasks_->rowCount();++row){const QString state=tasks_->item(row,3)->text();if(state!="下载中"&&state!="已暂停")continue;const bool rowPaused=downloadsPaused_||(individuallyPausedRows_.contains(row)&&!resumedWhileGloballyPausedRows_.contains(row));tasks_->item(row,3)->setText(rowPaused?"已暂停":"下载中");if(rowPaused){tasks_->item(row,6)->setText("—");tasks_->item(row,8)->setText("—");}}pause->setText(downloadsPaused_?"继续全部下载":"暂停全部下载");status_->setText(downloadsPaused_?"所有下载已暂停。":"所有下载已继续。");if(!downloadsPaused_)startQueuedDownloads();persistTaskHistory();}); connect(clearFinished,&QPushButton::clicked,this,[this]{bool hasUnsettled=false;for(int row=0;row<tasks_->rowCount();++row){const QString state=tasks_->item(row,3)->text();if(state=="下载中"||state=="校验中"||state=="取消中"||state=="排队中"||state=="已暂停"||state.startsWith("等待自动重试")){hasUnsettled=true;break;}}if(hasUnsettled){status_->setText("请等待活动任务结束后再清理已完成任务。");return;}int removableCount=0;for(int row=0;row<tasks_->rowCount();++row){const QString state=tasks_->item(row,3)->text();if(state=="完成"||state=="已取消")++removableCount;}if(!removableCount){status_->setText("没有已完成或已取消的任务。");return;}if(QMessageBox::question(this,"清除已完成任务",QString("将删除 %1 条已完成或已取消记录；失败任务会保留。是否继续？").arg(removableCount),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes){status_->setText("已取消清理。");return;}pendingTaskProgress_.clear();if(taskUiRefreshTimer_)taskUiRefreshTimer_->stop();const auto oldJobs=downloadJobs_;QVector<bool> removed(tasks_->rowCount(),false);for(int row=tasks_->rowCount()-1;row>=0;--row){const QString state=tasks_->item(row,3)->text();if(state=="完成"||state=="已取消"){removed[row]=true;tasks_->removeRow(row);}}QHash<int,DownloadJob> remapped;QVector<int> oldToNew(removed.size(),-1);int newRow=0;for(int oldRow=0;oldRow<removed.size();++oldRow){if(removed[oldRow])continue;oldToNew[oldRow]=newRow;if(oldJobs.contains(oldRow)){auto job=oldJobs.value(oldRow);job.row=newRow;remapped.insert(newRow,job);}++newRow;}downloadJobs_=remapped;rangeDisabledRows_=remapRowSet(rangeDisabledRows_,oldToNew);automaticRetryCounts_=remapRowCounts(automaticRetryCounts_,oldToNew);status_->setText("已清除完成和已取消的任务。");persistTaskHistory();});
  theme->setObjectName("themeToggle");for(auto *field:{token_,civitaiKey_,modelScopeToken_,folder_})field->setMinimumHeight(40);endpoint_->setMinimumHeight(40);for(auto *field:{concurrency_,chunkThreads_})field->setMinimumHeight(40);theme->setMinimumHeight(40);QSettings uiSettings(QSettings::IniFormat,QSettings::UserScope,"AICraft","Downloader");darkTheme_=uiSettings.value("darkTheme",false).toBool();theme->setText(darkTheme_?"切换浅色主题":"切换深色主题");applyTheme();restoreTaskHistory();
}
void MainWindow::searchComfyPlugins() {
    const QString term = pluginSearch_->text().trimmed();
    if (term.isEmpty()) { status_->setText("请输入插件名称或关键词。 "); return; }
    if(term.startsWith("git clone ",Qt::CaseInsensitive)||term.startsWith("https://",Qt::CaseInsensitive)) {
        installComfyPlugin(term);
        return;
    }
    pluginResults_->setRowCount(0);
    status_->setText("正在搜索 GitHub 与 GitLab 公开仓库…");
    const auto addResults = [this](QNetworkReply *reply, const QString &platform) {
        const QByteArray payload = reply->readAll();
        const QJsonDocument doc = QJsonDocument::fromJson(payload);
        const QJsonArray values = platform == "GitHub" ? doc.object().value("items").toArray() : doc.array();
        for (const auto &value : values) {
            const auto object = value.toObject();
            const QString name = platform == "GitHub" ? object.value("full_name").toString() : object.value("path_with_namespace").toString();
            const QString url = platform == "GitHub" ? object.value("html_url").toString() : object.value("web_url").toString();
            if (name.isEmpty() || url.isEmpty()) continue;
            const int row = pluginResults_->rowCount(); pluginResults_->insertRow(row);
            pluginResults_->setItem(row,0,new QTableWidgetItem(name));
            QString description = object.value("description").toString();
            if (platform == "GitHub") description += QString("  ★ %1").arg(object.value("stargazers_count").toInt());
            pluginResults_->setItem(row,1,new QTableWidgetItem(description));
            auto *install = new QPushButton("安装"); install->setObjectName("installComfyPlugin");
            pluginResults_->setCellWidget(row,2,install);
            connect(install,&QPushButton::clicked,this,[this,url]{installComfyPlugin(url);});
        }
        status_->setText(QString("%1 搜索完成，找到 %2 个公开仓库。").arg(platform).arg(values.size()));
        reply->deleteLater();
    };
    QNetworkRequest github(QUrl("https://api.github.com/search/repositories?q=" + QString::fromLatin1(QUrl::toPercentEncoding(term + " ComfyUI")) + "&per_page=20"));
    github.setRawHeader("Accept","application/vnd.github+json"); github.setRawHeader("User-Agent","AICraft");
    auto *gh=network_->get(github); connect(gh,&QNetworkReply::finished,this,[this,gh,addResults]{if(gh->error()==QNetworkReply::NoError)addResults(gh,"GitHub");else{status_->setText("GitHub 搜索失败："+gh->errorString());gh->deleteLater();}});
    QNetworkRequest gitlab(QUrl("https://gitlab.com/api/v4/projects?simple=true&visibility=public&per_page=20&search=" + QString::fromLatin1(QUrl::toPercentEncoding(term + " ComfyUI"))));
    auto *gl=network_->get(gitlab); connect(gl,&QNetworkReply::finished,this,[this,gl,addResults]{if(gl->error()==QNetworkReply::NoError)addResults(gl,"GitLab");else{status_->setText("GitLab 搜索失败："+gl->errorString());gl->deleteLater();}});
}

void MainWindow::refreshComfyPlugins() {
    auto *header=installedPlugins_->horizontalHeader();
    const int sortColumn=comfyPluginSortColumn_;
    const Qt::SortOrder sortOrder=comfyPluginSortOrder_;
    installedPlugins_->setRowCount(0);
    const QString root = QDir(comfyRoot_->text().trimmed()).filePath("custom_nodes");
    QDir dir(root);
    if (!dir.exists()) return;
    for (const QString &name : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        const int row=installedPlugins_->rowCount(); installedPlugins_->insertRow(row);
        const QString path=dir.filePath(name);
        installedPlugins_->setItem(row,0,new QTableWidgetItem(name));
        installedPlugins_->setItem(row,1,new QTableWidgetItem(QFileInfo(path).lastModified().toString("yyyy-MM-dd HH:mm:ss")));
        auto *actions=new QWidget; auto *layout=new QHBoxLayout(actions); layout->setContentsMargins(4,4,4,4); layout->setSpacing(8);
        auto *open=new QPushButton("打开目录"); auto *update=new QPushButton("更新"); auto *dependencies=new QPushButton("依赖"); auto *remove=new QPushButton("卸载");
        const QStringList requirementFiles=QDir(path).entryList({"requirements.txt","requirements*.txt"},QDir::Files,QDir::Name);
        open->setFixedSize(90,36); update->setFixedSize(58,36); dependencies->setFixedSize(58,36); remove->setFixedSize(58,36); update->setEnabled(QFileInfo(QDir(path).filePath(".git")).exists()&&!updatingComfyPlugins_.contains(name));
        dependencies->setStyleSheet("QPushButton:disabled{color:#849197;background:#e5e9eb;border-color:#d1d8db;}");
        dependencies->setEnabled(!requirementFiles.isEmpty()&&!installingComfyDependencies_.contains(name)); dependencies->setToolTip(requirementFiles.isEmpty()?"该插件没有 requirements.txt 或 requirements*.txt":"使用设置中指定的 ComfyUI Python 安装插件依赖");
        layout->addWidget(open); layout->addWidget(update); layout->addWidget(dependencies); layout->addWidget(remove);
        connect(open,&QPushButton::clicked,this,[path]{QDesktopServices::openUrl(QUrl::fromLocalFile(path));});
        connect(update,&QPushButton::clicked,this,[this,name]{updateComfyPlugin(name);});
        connect(dependencies,&QPushButton::clicked,this,[this,name]{installComfyPluginDependencies(name);});
        connect(remove,&QPushButton::clicked,this,[this,name]{uninstallComfyPlugin(name);});
        installedPlugins_->setCellWidget(row,2,actions);
        installedPlugins_->setRowHeight(row,56);
    }
    if(sortColumn==0||sortColumn==1) installedPlugins_->sortItems(sortColumn,sortOrder);
}

void MainWindow::installComfyPluginDependencies(const QString &name) {
    if(name.isEmpty()||safeLeafName(name)!=name||installingComfyDependencies_.contains(name))return;
    const QString pluginPath=QDir(QDir(comfyRoot_->text().trimmed()).filePath("custom_nodes")).filePath(name);
    const QStringList requirementFiles=QDir(pluginPath).entryList({"requirements.txt","requirements*.txt"},QDir::Files,QDir::Name);
    const QString python=comfyPython_->text().trimmed();
    if(requirementFiles.isEmpty()){status_->setText("该插件没有 requirements.txt 或 requirements*.txt，无需安装依赖。");if(openInstallDialogAfterDependencies_.remove(name))showInstalledPluginDialog(name,pluginPath);return;}
    if(python.isEmpty()||!QFileInfo(python).isFile()){openInstallDialogAfterDependencies_.remove(name);promptForComfyPythonPath();return;}
    installingComfyDependencies_.insert(name);
    status_->setText("正在为插件安装 Python 依赖："+name+"…");
    pluginInstallProgress_->setRange(0,0); pluginInstallProgress_->setFormat("正在安装依赖："+name); pluginInstallProgress_->show();
    pluginDependencyOutput_->clear(); pluginDependencyOutput_->show();
    cancelPluginDependenciesButton_->setText("取消依赖安装"); cancelPluginDependenciesButton_->setEnabled(true); cancelPluginDependenciesButton_->show();
    refreshComfyPlugins();
    QStringList pipArguments{"-m","pip","--disable-pip-version-check","--no-input","install"};
    for(const QString &file:requirementFiles)pipArguments<<"-r"<<QDir(pluginPath).filePath(file);
    auto *process=new QProcess(this);
    process->setProgram(python);
    process->setArguments(pipArguments);
    process->setWorkingDirectory(pluginPath);
    process->setProcessChannelMode(QProcess::SeparateChannels);
    comfyDependencyProcesses_.insert(name,process);

    const auto capturedOutput=QSharedPointer<QString>::create();
    auto displayOutput=[this,process,name,capturedOutput](bool standardError) {
        const QByteArray bytes=standardError?process->readAllStandardError():process->readAllStandardOutput();
        if(bytes.isEmpty())return;
        QString text=QString::fromLocal8Bit(bytes);
        text.remove(QRegularExpression("\\x1b\\[[0-?]*[ -/]*[@-~]"));
        *capturedOutput+=text;
        if(capturedOutput->size()>16384)capturedOutput->remove(0,capturedOutput->size()-16384);
        text.replace('\r','\n');
        const QStringList lines=text.split(QRegularExpression("[\\r\\n]+"),Qt::SkipEmptyParts);
        for(const QString &line:lines)pluginDependencyOutput_->appendPlainText(line.left(512));
        if(!lines.isEmpty())status_->setText(QString("依赖安装（%1）：%2").arg(name,lines.last().trimmed().left(140)));
    };
    connect(process,&QProcess::readyReadStandardOutput,this,[displayOutput]{displayOutput(false);});
    connect(process,&QProcess::readyReadStandardError,this,[displayOutput]{displayOutput(true);});

    const auto finishProcess=[this,process,name,pluginPath,capturedOutput,displayOutput](int code,QProcess::ExitStatus exitStatus,bool failedToStart=false) {
        if(process->property("completionHandled").toBool())return;
        process->setProperty("completionHandled",true);
        displayOutput(false);
        displayOutput(true);
        const bool canceled=process->property("cancelRequested").toBool();
        const bool success=!failedToStart&&!canceled&&exitStatus==QProcess::NormalExit&&code==0;
        installingComfyDependencies_.remove(name);
        if(comfyDependencyProcesses_.value(name)==process)comfyDependencyProcesses_.remove(name);
        const QString output=capturedOutput->trimmed();
        if(failedToStart)
            status_->setText("无法启动指定的 ComfyUI Python，请确认路径有效且该环境可以运行。 ");
        else if(canceled)
            status_->setText("已取消插件依赖安装："+name);
        else if(success)
            status_->setText("插件依赖安装完成："+name);
        else
            status_->setText("插件依赖安装失败："+name+"。"+classifyComfyDependencyFailure(output));

        if(comfyDependencyProcesses_.isEmpty()) {
            pluginInstallProgress_->setRange(0,100);
            pluginInstallProgress_->setValue(success?100:0);
            pluginInstallProgress_->setFormat(canceled?"依赖安装已取消":success?"依赖安装完成":"依赖安装失败");
            cancelPluginDependenciesButton_->hide();
            cancelPluginDependenciesButton_->setEnabled(true);
        } else {
            pluginInstallProgress_->setRange(0,0);
            pluginInstallProgress_->setFormat(QString("仍有 %1 项依赖安装运行中").arg(comfyDependencyProcesses_.size()));
            cancelPluginDependenciesButton_->setText("取消全部依赖安装");
            cancelPluginDependenciesButton_->setEnabled(true);
        }
        const bool openAfter=openInstallDialogAfterDependencies_.remove(name);
        process->deleteLater();
        refreshComfyPlugins();
        if(openAfter&&success)showInstalledPluginDialog(name,pluginPath);
    };
    connect(process,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,
            [finishProcess](int code,QProcess::ExitStatus status){finishProcess(code,status);});
    connect(process,&QProcess::errorOccurred,this,[finishProcess](QProcess::ProcessError error){
        if(error==QProcess::FailedToStart)finishProcess(-1,QProcess::CrashExit,true);
    });
    process->start();
}

void MainWindow::cancelComfyPluginDependencies() {
    QStringList stopping;
    for(auto it=comfyDependencyProcesses_.cbegin();it!=comfyDependencyProcesses_.cend();++it) {
        QProcess *process=it.value();
        if(!process||process->state()==QProcess::NotRunning)continue;
        process->setProperty("cancelRequested",true);
        process->terminate();
        stopping.append(it.key());
        QTimer::singleShot(1500,process,[process]{
            if(process->state()!=QProcess::NotRunning)process->kill();
        });
    }
    if(stopping.isEmpty())return;
    cancelPluginDependenciesButton_->setEnabled(false);
    pluginInstallProgress_->setFormat("正在取消依赖安装…");
    status_->setText("正在取消插件依赖安装："+stopping.join("、"));
}

QString MainWindow::classifyComfyDependencyFailure(const QString &output) {
    const QString lower=output.toLower();
    if(lower.contains("no module named pip")||lower.contains("no module named 'pip'")||lower.contains("no module named \"pip\""))
        return "此 Python 环境未安装 pip，请先修复 pip 后重试。";
    if(lower.contains("no matching distribution found")||lower.contains("could not find a version that satisfies")||lower.contains("requires-python"))
        return "依赖版本与当前 Python 不兼容，或包源没有可用版本；请查看上方 pip 输出。";
    if(lower.contains("proxyerror")||lower.contains("name resolution")||lower.contains("temporary failure in name resolution")||
       lower.contains("readtimeout")||lower.contains("connecttimeout")||lower.contains("connectionerror")||
       lower.contains("sslerror")||lower.contains("connection reset")||lower.contains("network is unreachable"))
        return "无法连接 Python 包源，请检查网络、代理或包源地址。";
    if(lower.contains("winerror 5")||lower.contains("permissionerror")||lower.contains("access is denied")||lower.contains("permission denied"))
        return "当前权限不足，无法写入 ComfyUI Python 环境。";
    if(lower.contains("failed building wheel")||lower.contains("subprocess-exited-with-error")||lower.contains("microsoft visual c++"))
        return "依赖需要本地构建但构建失败，请查看上方 pip 输出中的缺失组件。";
    return "请查看上方 pip 输出和指定 Python 环境。";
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
    if(navButtons_.size()>3)navButtons_[3]->setChecked(true);
    if(comfyPython_)comfyPython_->setFocus();
}

QStringList MainWindow::gitArguments(const QStringList &arguments) const {
    if(!gitProxyEnabled_||!gitProxyEnabled_->isChecked())return arguments;
    const QUrl proxy(gitProxyUrl_->text().trimmed());
    if((proxy.scheme()!="http"&&proxy.scheme()!="https")||proxy.host().isEmpty())return arguments;
    QString proxyUrl=proxy.toString();
    if(proxyUrl.endsWith('/'))proxyUrl.chop(1);
    QStringList result{"-c","http.proxy="+proxyUrl};
    return result+arguments;
}

void MainWindow::updateComfyPlugin(const QString &name) {
    if(name.isEmpty()||safeLeafName(name)!=name)return;
    const QString path=QDir(QDir(comfyRoot_->text().trimmed()).filePath("custom_nodes")).filePath(name);
    if(!QFileInfo(QDir(path).filePath(".git")).exists()) { status_->setText("该插件不是 Git 仓库，无法自动更新。 "); return; }
    if(updatingComfyPlugins_.contains(name))return;
    updatingComfyPlugins_.insert(name);
    status_->setText("正在更新插件："+name+"…");
    auto *process=new QProcess(this); process->setProgram("git"); process->setArguments(gitArguments({"-C",path,"pull","--ff-only"}));
    connect(process,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this,process,name](int code,QProcess::ExitStatus exitStatus){
        updatingComfyPlugins_.remove(name);
        const QString output=QString::fromLocal8Bit(process->readAllStandardOutput()+process->readAllStandardError()).trimmed();
        if(exitStatus==QProcess::NormalExit&&code==0) status_->setText("插件已更新："+name+(output.isEmpty()?QString():"。"+output));
        else status_->setText("插件更新失败："+name+(output.isEmpty()?QString("。请检查网络、Git 状态或本地修改。 "):"。"+output));
        process->deleteLater();
        refreshComfyPlugins();
    });
    connect(process,&QProcess::errorOccurred,this,[this,process,name](QProcess::ProcessError error){
        if(error!=QProcess::FailedToStart)return;
        updatingComfyPlugins_.remove(name); status_->setText("找不到 Git，请安装 Git for Windows 并确认 git 已加入 PATH。"); process->deleteLater(); refreshComfyPlugins();
    });
    process->start();
}

void MainWindow::uninstallComfyPlugin(const QString &name) {
    if (safeLeafName(name) != name || name.isEmpty()) return;
    const QString target=QDir(comfyRoot_->text().trimmed()).filePath("custom_nodes/"+name);
    const QString base=QDir(comfyRoot_->text().trimmed()).filePath("custom_nodes");
    if (QMessageBox::question(this,"卸载插件",QString("删除插件目录并卸载“%1”？此操作不可撤销。依赖不会自动移除。 ").arg(name),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
    if (!QDir(target).removeRecursively()) status_->setText("删除插件目录失败，请检查占用或权限。");
    else status_->setText("已卸载插件："+name);
    Q_UNUSED(base); refreshComfyPlugins();
}

void MainWindow::installComfyPlugin(const QString &repositoryUrl) {
    QString normalizedRepositoryUrl=repositoryUrl.trimmed();
    if(normalizedRepositoryUrl.startsWith("git clone ",Qt::CaseInsensitive))
        normalizedRepositoryUrl=normalizedRepositoryUrl.mid(10).trimmed();
    const QUrl repo(normalizedRepositoryUrl);
    const QString host=repo.host().toLower();
    const bool github=host=="github.com", gitlab=host=="gitlab.com";
    const QStringList parts=repo.path().split('/',Qt::SkipEmptyParts);
    if ((!github&&!gitlab) || parts.size()<2 || repo.scheme()!="https" || !repo.userInfo().isEmpty()) { status_->setText("只支持 HTTPS 的 GitHub/GitLab 仓库地址。 "); return; }
    if (repo.query().size() || repo.hasFragment() || parts.contains("..")) { status_->setText("仓库地址格式不正确。 "); return; }
    QString repositoryName=parts.last(); if(repositoryName.endsWith(".git")) repositoryName.chop(4);
    const QString repository=safeLeafName(repositoryName);
    if (repository.isEmpty()) { status_->setText("仓库地址格式不正确。 "); return; }
    const QString root=comfyRoot_->text().trimmed();
    if (!QFileInfo(QDir(root).filePath("ComfyUI/main.py")).exists() && !QFileInfo(QDir(root).filePath("main.py")).exists()) {
        status_->setText("请选择 ComfyUI 根目录（需要包含 main.py）。"); return;
    }
    const QString destination=QDir(root).filePath("custom_nodes/"+repository);
    if (QFileInfo::exists(destination)) {
        status_->setText("目标插件目录已存在，请先卸载或手动处理："+destination);
        QMessageBox::information(this,"插件已存在",QString("插件“%1”已经存在，未重复安装。\n\n位置：%2").arg(repository,destination));
        return;
    }
    auto *autoInstallCheck=findChild<QCheckBox*>("autoInstallComfyDependencies");
    const bool autoInstall=autoInstallCheck?autoInstallCheck->isChecked():QSettings("AICraft","Downloader").value("autoInstallComfyDependencies",false).toBool();
    if(autoInstall&&(comfyPython_->text().trimmed().isEmpty()||!QFileInfo(comfyPython_->text().trimmed()).isFile())) {
        promptForComfyPythonPath();
        return;
    }
    auto *process=new QProcess(this); process->setProgram("git");
    process->setArguments(gitArguments({"clone","--depth","1","--progress","--",repo.toString(QUrl::RemoveQuery|QUrl::RemoveFragment),destination}));
    process->setProcessChannelMode(QProcess::SeparateChannels);
    pluginInstallProgress_->setValue(0); pluginInstallProgress_->setFormat("%p%  正在克隆插件仓库"); pluginInstallProgress_->show();
    const auto cloneOutput=QSharedPointer<QString>::create();
    status_->setText("正在使用 Git 克隆插件仓库…");
    connect(process,&QProcess::readyReadStandardError,this,[this,process,cloneOutput]{
        const QString output=QString::fromLocal8Bit(process->readAllStandardError());
        *cloneOutput+=output;
        static const QRegularExpression percentPattern("(\\d{1,3})%");
        auto match=percentPattern.globalMatch(output);
        int latest=-1;
        while(match.hasNext()) latest=match.next().captured(1).toInt();
        if(latest>=0) pluginInstallProgress_->setValue(qBound(0,latest,100));
        const QString line=output.section(QRegularExpression("[\\r\\n]"),-1).trimmed();
        if(!line.isEmpty()) pluginInstallProgress_->setFormat(QString("%p%  %1").arg(line.left(64)));
    });
    connect(process,&QProcess::errorOccurred,this,[this,process,destination](QProcess::ProcessError){
        if(process->error()==QProcess::FailedToStart){pluginInstallProgress_->hide();status_->setText("找不到 Git，请安装 Git for Windows 并确认 git 已加入 PATH。");QDir(destination).removeRecursively();process->deleteLater();}
    });
    connect(process,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this,process,destination,repository,cloneOutput](int code,QProcess::ExitStatus exitStatus){
        *cloneOutput+=QString::fromLocal8Bit(process->readAllStandardError());
        const QString output=cloneOutput->trimmed();
        if(exitStatus!=QProcess::NormalExit||code!=0){pluginInstallProgress_->setFormat("安装失败");QDir(destination).removeRecursively();status_->setText("Git 克隆失败："+(output.isEmpty()?QString("请确认仓库公开且网络可访问。 "):output));}
        else {
            pluginInstallProgress_->setValue(100);pluginInstallProgress_->setFormat("安装完成");
            auto *autoInstallCheck=findChild<QCheckBox*>("autoInstallComfyDependencies");
            const bool autoInstall=autoInstallCheck?autoInstallCheck->isChecked():QSettings("AICraft","Downloader").value("autoInstallComfyDependencies",false).toBool();
            status_->setText("插件安装完成："+repository+(autoInstall?"。正在按设置自动安装依赖。":"。可在已安装插件页手动安装依赖。"));
            refreshComfyPlugins();
            if(autoInstall) {
                const QString pluginName=QFileInfo(destination).fileName();
                openInstallDialogAfterDependencies_.insert(pluginName);
                installComfyPluginDependencies(pluginName);
            } else {
                showInstalledPluginDialog(repository,destination);
            }
        }
        process->deleteLater();
    });
    process->start();
}

void MainWindow::applyTheme() {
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
    setStyleSheet(styleSheet() + settingsStyle + operationalStyle);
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
    for (int column = 0; column < tasks_->columnCount(); ++column) {
        if (column == 4) continue;
        settings.setValue(QString("downloadTable/columnWidth%1").arg(column),
                          tasks_->columnWidth(column));
        settings.setValue(QString("downloadTable/columnVisible%1").arg(column), !tasks_->isColumnHidden(column));
    }
 for (int visual = 0; visual < tasks_->columnCount(); ++visual)
        settings.setValue(QString("downloadTable/visualOrder%1").arg(visual), tasks_->horizontalHeader()->logicalIndex(visual));
    settings.setValue("downloadTable/layoutVersion", 4);
    settings.sync();
}

bool MainWindow::sortTasksByColumn(int column, Qt::SortOrder order) {
    if (column < 0 || column >= tasks_->columnCount() || column == 4 || tasks_->isColumnHidden(column)) return false;
    if (activeDownloads_ > 0 || !pendingDownloads_.isEmpty() ||
        !activeFiles_.isEmpty() || !rangeDownloads_.isEmpty()) return false;
    for (int row = 0; row < tasks_->rowCount(); ++row)
        if (isActiveDownloadState(tasks_->item(row, 3)->text())) return false;

    pendingTaskProgress_.clear();
    if (taskUiRefreshTimer_) taskUiRefreshTimer_->stop();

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
    resumedWhileGloballyPausedRows_ = remapRowSet(resumedWhileGloballyPausedRows_, oldToNew);
    individuallyPausedRows_ = remapRowSet(individuallyPausedRows_, oldToNew);
    automaticRetryCounts_ = remapRowCounts(automaticRetryCounts_, oldToNew);
    status_->setText(QString("已按“%1”%2排列。")
        .arg(tasks_->horizontalHeaderItem(column)->text(), order == Qt::AscendingOrder ? "升序" : "降序"));
    persistTaskHistory();
    return true;
}

void MainWindow::updateTaskFilter() {
    if (!tasks_ || !taskFilter_) return;
    const QString filter = taskFilter_->currentText();
    for (int row = 0; row < tasks_->rowCount(); ++row) {
        auto *statusItem = tasks_->item(row, 3);
        if (!statusItem) continue;
        const QString state = statusItem->text();
        const bool failed = state.startsWith("失败") || state.startsWith("上次运行中断");
        bool visible = filter == "全部任务" ||
            (filter == "下载中" && (state == "下载中" || state == "校验中")) ||
            (filter == "排队中" && (state == "排队中" || state.startsWith("等待自动重试"))) ||
            (filter == "已暂停" && state == "已暂停") ||
            (filter == "已完成" && state == "完成") ||
            (filter == "失败" && failed) ||
            (filter == "已取消" && state == "已取消");
        tasks_->setRowHidden(row, !visible);
        QColor background = darkTheme_ ? QColor("#22323d") : QColor(Qt::white);
        QColor foreground = darkTheme_ ? QColor("#e7eef0") : QColor("#20323d");
        if (state == "完成") {
            background = darkTheme_ ? QColor("#1c7a5b") : QColor("#d7eee5");
            foreground = darkTheme_ ? QColor(Qt::white) : QColor("#174f3b");
        } else if (state == "已暂停" || state == "排队中" || state.startsWith("等待自动重试")) {
            background = darkTheme_ ? QColor("#aa7419") : QColor("#fff0c2");
            foreground = darkTheme_ ? QColor(Qt::white) : QColor("#624300");
        } else if (failed || state == "已取消") {
            background = darkTheme_ ? QColor("#a63a3a") : QColor("#f8d9d9");
            foreground = darkTheme_ ? QColor(Qt::white) : QColor("#721f1f");
        } else if (state == "下载中" || state == "校验中" || state == "取消中" ||
                   state.startsWith("正在跟随安全重定向") || state.startsWith("服务器不支持分块")) {
            background = darkTheme_ ? QColor("#137782") : QColor("#d4edf0");
            foreground = darkTheme_ ? QColor(Qt::white) : QColor("#0e555e");
        }
        statusItem->setBackground(background);
        statusItem->setForeground(foreground);
    }
}

void MainWindow::updateTaskSelectionActions() {
    if (!tasks_ || !taskSelectionSummary_) return;
    const auto selected = tasks_->selectionModel()->selectedRows();
    taskSelectionSummary_->setText(QString("已选 %1 项").arg(selected.size()));
    bool canPause = false, canContinue = false, canRemove = !selected.isEmpty();
    for (const auto &index : selected) {
        const auto *statusItem = tasks_->item(index.row(), 3);
        if (!statusItem) continue;
        const QString state = statusItem->text();
        canPause |= state == "下载中" || state == "排队中" || state.startsWith("等待自动重试");
        canContinue |= state == "已暂停" || state == "已取消" || state.startsWith("失败") || state.startsWith("上次运行中断");
        canRemove &= state != "校验中" && state != "取消中";
    }
    if (auto *button = findChild<QPushButton*>("pauseSelectedTasks")) button->setEnabled(canPause);
    if (auto *button = findChild<QPushButton*>("resumeSelectedTasks")) button->setEnabled(canContinue);
    if (auto *button = findChild<QPushButton*>("removeSelectedTasks")) button->setEnabled(canRemove);
}

void MainWindow::queueTaskProgress(int row, qint64 received, qint64 total,
                                  double networkBytesPerSecond, double diskBytesPerSecond) {
    if (!tasks_ || row < 0 || row >= tasks_->rowCount()) return;
    pendingTaskProgress_.insert(row, {received, total, networkBytesPerSecond, diskBytesPerSecond});
    if (taskUiRefreshTimer_ && !taskUiRefreshTimer_->isActive()) {
        const int requestBudget = effectiveRequestLimit(QThread::idealThreadCount());
        taskUiRefreshTimer_->setInterval(taskProgressRefreshInterval(activeNetworkRequestCount(), requestBudget));
        taskUiRefreshTimer_->start();
    }
    if (historySaveTimer_ && !historySaveTimer_->isActive()) historySaveTimer_->start();
}

int MainWindow::effectiveRequestLimit(int logicalThreadCount) const {
    return DownloadResourcePolicy::httpRequestLimit(logicalThreadCount);
}

int MainWindow::effectiveRangeThreadCount(int logicalThreadCount, qint64 fileSize) const {
    const int requestBudget = effectiveRequestLimit(logicalThreadCount);
    const int maximumFiles = qMin(concurrency_->value(), requestBudget);
    return DownloadResourcePolicy::rangeThreadCount(fileSize, chunkThreads_->value(),
                                                    requestBudget, maximumFiles);
}

int MainWindow::savedHostRangeThreadLimit(const QString &host, int calculatedLimit, bool *known) const {
    if (known) *known = false;
    if (host.trimmed().isEmpty()) return calculatedLimit;
    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
    settings.beginGroup(connectionProfileGroup(host));
    const bool matches = settings.value("host").toString().compare(host, Qt::CaseInsensitive) == 0;
    const int savedLimit = matches ? settings.value("rangeLimit", 0).toInt() : 0;
    if (known) *known = savedLimit > 0;
    return DownloadResourcePolicy::hostRangeThreadLimit(calculatedLimit, savedLimit);
}

void MainWindow::saveHostRangeProfile(const QString &host, int requestLimit,
                                      double networkBytesPerSecond, bool rateLimited) {
    if (host.trimmed().isEmpty()) return;
    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
    settings.beginGroup(connectionProfileGroup(host));
    const bool matches = settings.value("host").toString().compare(host, Qt::CaseInsensitive) == 0;
    const int previousLimit = matches ? settings.value("rangeLimit", 0).toInt() : 0;
    int nextLimit = qMax(1, requestLimit);
    if (rateLimited) {
        settings.setValue("rateLimitCount", settings.value("rateLimitCount", 0).toInt() + 1);
    } else if (previousLimit > 0) {
        nextLimit = DownloadResourcePolicy::nextHostRangeThreadLimit(previousLimit, requestLimit, false);
    }
    settings.setValue("host", host.toLower());
    settings.setValue("rangeLimit", nextLimit);
    if (networkBytesPerSecond >= 0.0)
        settings.setValue("lastNetworkBytesPerSecond", networkBytesPerSecond);
    settings.setValue("lastUpdated", QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    settings.endGroup();
    settings.sync();
}

int MainWindow::activeNetworkRequestCount() const {
    int activeRequests = activeFiles_.size();
    for (const auto *worker : rangeDownloads_) activeRequests += worker->activeRequestCount();
    return activeRequests;
}

int MainWindow::taskProgressRefreshInterval(int activeRequests, int requestBudget) const {
    if (requestBudget <= 0 || activeRequests <= 0) return 250;
    const int load = qMin(activeRequests, requestBudget);
    return 250 + (750 * load) / requestBudget;
}

void MainWindow::flushTaskProgress() {
    if (!tasks_ || pendingTaskProgress_.isEmpty()) return;
    const auto updates = std::move(pendingTaskProgress_);
    pendingTaskProgress_.clear();
    const bool wasEnabled = tasks_->updatesEnabled();
    tasks_->setUpdatesEnabled(false);
    auto setTextIfChanged = [](QTableWidgetItem *item, const QString &text) {
        if (item && item->text() != text) item->setText(text);
    };
    for (auto it = updates.cbegin(); it != updates.cend(); ++it) {
        const int row = it.key();
        if (row < 0 || row >= tasks_->rowCount()) continue;
        const TaskProgressUpdate &update = it.value();
        const qint64 total = update.total;
        const QString completion = total > 0
            ? QString::number(qBound(0, int(double(update.received) * 100.0 / double(total)), 100)) + "%"
            : QString("—");
        const QString remaining = total > update.received
            ? formatRemainingTime(total - update.received, update.networkBytesPerSecond) : QString();
        setTextIfChanged(tasks_->item(row, 2), completion);
        setTextIfChanged(tasks_->item(row, 5), formatTransferProgress(update.received, total));
        setTextIfChanged(tasks_->item(row, 6), formatDownloadSpeed(update.networkBytesPerSecond));
        setTextIfChanged(tasks_->item(row, 8), remaining.isEmpty() ? QString("—") : remaining);
    }
    tasks_->setUpdatesEnabled(wasEnabled);
}

void MainWindow::resolve(){
 setModelScopeSelectAllEnabled(true);
 ++resolveGeneration_;visitedHfPages_.clear();huggingFaceListingComplete_=false;modelScopeFiles_.clear();pendingModelScopeRoots_.clear();visitedModelScopeRoots_.clear();modelScopeTreeRequests_=0;modelScopeListingIncomplete_=false;modelScopeListingComplete_=false;selectedRemoteFileIndexes_.clear();currentRepositoryDirectory_.clear();repositoryDirectoryCache_.clear();repositoryDirectoryCacheFileCount_=-1;civitaiVersion_->blockSignals(true);civitaiVersion_->setCurrentIndex(0);civitaiVersion_->blockSignals(false);civitaiVersion_->hide();const QString rawInput=input_->text();auto r=parseModelLink(rawInput);if(!rawInput.contains(QStringLiteral("://"))){const QString selectedPlatform=repositoryPlatform_->currentData().toString();r=withRepositoryPlatform(r,selectedPlatform=="auto"?QString("ModelScope"):selectedPlatform);}if(!r.valid()){status_->setText(r.error);return;}source_=r.source;repository_=r.identifier;explicitRepositoryRevision_=!r.revision.isEmpty();revisionValue_=r.revision;if(revisionValue_.isEmpty())revisionValue_=source_=="ModelScope"?"master":"main";files_->setRowCount(0);remoteFiles_.clear();loadedPages_=0;updateSelectionSummary();
  if(r.kind=="direct"){
   if(r.fileName.isEmpty()&&source_!="Civitai"){status_->setText("无法从直链识别文件名，请使用包含文件名的下载 URL。");return;}
   repository_.clear();const QString fallbackName=r.fileName.isEmpty()?QString("civitai-model-%1").arg(r.identifier):r.fileName;RemoteFile file;file.path=fallbackName;file.downloadUrl=r.url;remoteFiles_.append(file);showRepositoryFiles(QByteArray());status_->setText("已识别单个直链文件；正在获取文件信息，勾选后确认下载。");
   const quint64 generation=resolveGeneration_;QNetworkRequest head(r.url);configureNetworkRequest(head);if(source_=="Civitai"){head.setHeader(QNetworkRequest::UserAgentHeader,"AICraft/0.1");if(isCivitaiHost(r.url.host())&&!civitaiKey_->text().isEmpty()){head.setRawHeader("Authorization",("Bearer "+civitaiKey_->text()).toUtf8());head.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::SameOriginRedirectPolicy);}}else if(source_=="ModelScope")applyModelScopeToken();auto *reply=network_->head(head);connect(reply,&QNetworkReply::finished,this,[this,reply,generation,fallbackName]{if(generation!=resolveGeneration_){reply->deleteLater();return;}const int httpStatus=reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();if(source_=="Civitai"&&!remoteFiles_.isEmpty()&&files_->rowCount()>0){const QString fileName=civitaiDownloadFileName(reply->rawHeader("Content-Disposition"),fallbackName);remoteFiles_[0].path=fileName;files_->item(0,1)->setText(fileName);files_->item(0,3)->setText(fileTypeForPath(fileName));}bool ok=false;qint64 size=reply->header(QNetworkRequest::ContentLengthHeader).toLongLong(&ok);if(ok&&size>=0&&!remoteFiles_.isEmpty()){remoteFiles_[0].size=size;files_->item(0,2)->setText(formatFileSize(size));status_->setText("直链文件信息已解析，可勾选并确认下载。");}else if(source_=="Civitai"&&isCivitaiAuthenticationFailure(reply->error(),httpStatus)){status_->setText("Civitai 要求认证：请填写有效 API Key，并确认账号有权访问此文件。");}else status_->setText("已识别直链文件；服务器未提供文件大小（未知），仍可确认下载。");reply->deleteLater();});return;
 }
 if(r.source!="Hugging Face"&&r.source!="ModelScope"&&r.source!="Civitai"){status_->setText("该链接不是可识别的直接文件 URL；目前支持 Hugging Face、ModelScope 和 Civitai。");return;}
 if(source_=="Civitai") {const QStringList ids=r.identifier.split('/');const bool version=r.kind=="civitai version"&&ids.size()==2;const QString civitaiHost=r.url.host().toLower();const QUrl api(version?"https://"+civitaiHost+"/api/v1/model-versions/"+ids.value(1):"https://"+civitaiHost+"/api/v1/models/"+ids.value(0));QNetworkRequest request(api);configureNetworkRequest(request);request.setHeader(QNetworkRequest::UserAgentHeader,"AICraft/0.1");request.setRawHeader("Accept","application/json");if(!civitaiKey_->text().isEmpty()){request.setRawHeader("Authorization",("Bearer "+civitaiKey_->text()).toUtf8());request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::SameOriginRedirectPolicy);}status_->setText("正在加载 Civitai 模型版本和文件…");auto *reply=network_->get(request);connect(reply,&QNetworkReply::finished,this,[this,reply,civitaiHost]{if(reply->error()!=QNetworkReply::NoError){const int httpStatus=reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();status_->setText(isCivitaiAuthenticationFailure(reply->error(),httpStatus)?"Civitai 要求认证：请在顶部填写有效 API Key，并确认账号有权访问此模型。":"Civitai 解析失败："+reply->errorString());reply->deleteLater();return;}const QByteArray payload=reply->readAll();const QString modelName=civitaiModelDisplayName(payload);QStringList versionNames;if(!parseCivitaiFiles(payload,remoteFiles_,&versionNames)){status_->setText("Civitai 返回的版本或文件格式无法识别。");reply->deleteLater();return;}civitaiVersion_->blockSignals(true);civitaiVersion_->clear();civitaiVersion_->addItem("全部版本");for(const QString &versionName:versionNames)civitaiVersion_->addItem(versionName);civitaiVersion_->setCurrentIndex(0);civitaiVersion_->blockSignals(false);civitaiVersion_->setVisible(versionNames.size()>1);for(auto &file:remoteFiles_){const QString host=file.downloadUrl.host().toLower();if(isCivitaiHost(host))file.downloadUrl.setHost(civitaiHost);}files_->setRowCount(0);showRepositoryFiles(QByteArray());status_->setText(modelName.isEmpty()?QString("已加载 %1 个 Civitai 版本文件，请勾选后确认下载。").arg(remoteFiles_.size()):QString("已加载 Civitai 模型“%1”：共 %2 个版本文件，请勾选后确认下载。").arg(modelName).arg(remoteFiles_.size()));reply->deleteLater();});return;}
 if(r.kind=="file"){
  revisionValue_=r.revision;
  if(source_=="ModelScope"){
   const quint64 generation=resolveGeneration_;
   const QString filePath=r.relativePath;
   QUrl fileUrl=modelScopeResolveUrl(repository_,revisionValue_,r.relativePath);
   RemoteFile entry;entry.path=r.relativePath;entry.downloadUrl=fileUrl;remoteFiles_.append(entry);
   showRepositoryFiles(QByteArray());status_->setText("已识别 ModelScope 单个文件，正在获取文件大小；勾选后确认下载。");
   const int parentSeparator = filePath.lastIndexOf('/');
   const QString fileDirectory = parentSeparator < 0 ? QString() : filePath.left(parentSeparator);
   const QUrl metadataUrl = modelScopeTreeUrl(repository_, revisionValue_, fileDirectory, false);
   QNetworkRequest metadataRequest(metadataUrl);configureNetworkRequest(metadataRequest);metadataRequest.setRawHeader("Accept","application/json");applyModelScopeToken();
   auto *sizeReply=network_->get(metadataRequest);
   connect(sizeReply,&QNetworkReply::finished,this,[this,sizeReply,generation,filePath]{
    if(generation!=resolveGeneration_){sizeReply->deleteLater();return;}
    RemoteFile metadata;const bool found=sizeReply->error()==QNetworkReply::NoError&&findModelScopeFileMetadata(sizeReply->readAll(),filePath,metadata);
    if(found&&!remoteFiles_.isEmpty()&&files_->rowCount()>0){remoteFiles_[0].size=metadata.size;remoteFiles_[0].sha256=metadata.sha256;files_->item(0,2)->setText(formatFileSize(metadata.size));status_->setText(metadata.size>=0?"ModelScope 单文件信息已获取，可勾选并确认下载。":(!metadata.sha256.isEmpty()?"文件大小未知，已获取 SHA-256 校验值；可勾选并确认下载。":"已识别 ModelScope 单文件；大小未知，仍可确认下载。"));}
    else status_->setText("已识别 ModelScope 单个文件；未能从仓库元数据获取大小，仍可确认下载。");
    sizeReply->deleteLater();
   });
   return;
  }
  RemoteFile entry;entry.path=r.relativePath;entry.downloadUrl=huggingFaceResolveUrl(endpoint_->currentData().toString(),repository_,revisionValue_,r.relativePath);remoteFiles_.append(entry);showRepositoryFiles(QByteArray());status_->setText("已识别单个文件，正在获取文件大小；勾选后确认下载。");
  const quint64 generation=resolveGeneration_;QNetworkRequest head(entry.downloadUrl);configureNetworkRequest(head);if(sameRequestHost(entry.downloadUrl,QUrl(endpoint_->currentData().toString()).host())&&!token_->text().isEmpty()){head.setRawHeader("Authorization",("Bearer "+token_->text()).toUtf8());head.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::SameOriginRedirectPolicy);}auto *sizeReply=network_->head(head);
  connect(sizeReply,&QNetworkReply::finished,this,[this,sizeReply,generation]{if(generation!=resolveGeneration_){sizeReply->deleteLater();return;}if(sizeReply->error()!=QNetworkReply::NoError){status_->setText(networkFailureMessage("Hugging Face 文件信息请求失败，文件大小未知",sizeReply->url(),sizeReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(),sizeReply->errorString())+"；仍可尝试下载。");sizeReply->deleteLater();return;}bool ok=false;qint64 size=sizeReply->rawHeader("x-linked-size").toLongLong(&ok);if(!ok)size=sizeReply->header(QNetworkRequest::ContentLengthHeader).toLongLong(&ok);if(!remoteFiles_.isEmpty())remoteFiles_[0].sha256=sha256FromHuggingFaceEtag(sizeReply->rawHeader("x-linked-etag"));if(ok&&size>=0&&!remoteFiles_.isEmpty()){remoteFiles_[0].size=size;files_->item(0,2)->setText(formatFileSize(size));status_->setText("单文件信息已解析，可确认下载。");}else status_->setText("已识别单个文件；服务器未提供文件大小（未知），仍可确认下载。");sizeReply->deleteLater();});return;
 }
 if(r.kind!="repository"){status_->setText("暂不支持该平台输入类型。");return;}
 if(source_=="ModelScope"){

  setModelScopeSelectAllEnabled(false);
  status_->setText("正在加载 ModelScope 文件清单…");
  fetchModelScopeTree({}, true);
  return;
 }
 status_->setText(QString("正在加载 Hugging Face 文件清单（%1）…").arg(revisionValue_));QUrl root(endpoint_->currentData().toString());if(!root.isValid()||root.scheme()!="https"||root.host().isEmpty()){status_->setText("HF 源必须是有效的 HTTPS 地址。");return;}huggingFaceListingComplete_=false;setModelScopeSelectAllEnabled(false);QSettings("AICraft","Downloader").setValue("hfEndpoint",root.toString(QUrl::RemovePath|QUrl::RemoveQuery|QUrl::RemoveFragment));fetchTreePage(QUrl(root.toString(QUrl::RemovePath|QUrl::RemoveQuery|QUrl::RemoveFragment)+"/api/models/"+repository_+"/tree/"+QString::fromLatin1(QUrl::toPercentEncoding(revisionValue_))+"?recursive=true"));
}

void MainWindow::fetchModelScopeTree(const QString &root, bool recursive, int retryCount) {
    if (modelScopeTreeRequests_ >= kModelScopeTreeRequestLimit) {
        modelScopeListingIncomplete_ = true;
        finishModelScopeTree("已达到目录读取安全上限");
        return;
    }
    ++modelScopeTreeRequests_;
    const QUrl api = modelScopeTreeUrl(repository_, revisionValue_, root, recursive);

    const quint64 generation = resolveGeneration_;
    QNetworkRequest request(api);
    configureNetworkRequest(request);
    request.setRawHeader("Accept", "application/json");
    applyModelScopeToken();
    auto *reply = network_->get(request);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, generation, root, recursive, retryCount] {
        if (generation != resolveGeneration_) { reply->deleteLater(); return; }
        if (reply->error() != QNetworkReply::NoError) {
            const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QString failure = modelScopeListingFailureMessage(
                reply->url(), httpStatus,
                reply->errorString());
            const auto networkError = reply->error();
            reply->deleteLater();
            if (httpStatus == 404 && root.isEmpty()) {
                source_ = "Hugging Face";
                revisionValue_ = repositoryFallbackRevision(revisionValue_, explicitRepositoryRevision_);
                modelScopeFiles_.clear();
                remoteFiles_.clear();
                loadedPages_ = 0;
                const QUrl hfRoot(endpoint_->currentData().toString());
                status_->setText("ModelScope 未找到该仓库，正在尝试 Hugging Face…");
                fetchTreePage(QUrl(hfRoot.toString(QUrl::RemovePath | QUrl::RemoveQuery | QUrl::RemoveFragment) +
                    "/api/models/" + repository_ + "/tree/" +
                    QString::fromLatin1(QUrl::toPercentEncoding(revisionValue_)) + "?recursive=true"));
                return;
            }
            if (shouldRetryModelScopeTreeRequest(networkError, httpStatus, retryCount)) {
                status_->setText(QString("ModelScope 目录请求暂时失败，%1/3 次重试中…")
                                     .arg(retryCount + 1));
                QTimer::singleShot(500 * (retryCount + 1), this,
                    [this, generation, root, recursive, retryCount] {
                    if (generation == resolveGeneration_)
                        fetchModelScopeTree(root, recursive, retryCount + 1);
                });
                return;
            }
            modelScopeListingIncomplete_ = true;
            finishModelScopeTree(failure);
            return;
        }

        QVector<RemoteFile> pageFiles;
        QStringList directories;
        int entryCount = 0;
        const QByteArray payload = reply->readAll();
        reply->deleteLater();
        if (!parseModelScopeTree(payload, pageFiles, &directories, &entryCount)) {
            modelScopeListingIncomplete_ = true;
            finishModelScopeTree("服务器返回的目录清单格式无法识别");
            return;
        }
        for (RemoteFile &file : pageFiles) {
            if (!modelScopeFiles_.contains(file.path))
                modelScopeFiles_.insert(file.path, std::move(file));
        }
        status_->setText(modelScopeTreeProgressMessage(modelScopeTreeRequests_,
                                                       modelScopeFiles_.size()));

        if (recursive && modelScopeTreeNeedsSplit(entryCount)) {
            fetchModelScopeTree(root, false);
            return;
        }
        if (modelScopeTreePageIsIncomplete(entryCount, recursive)) {
            modelScopeListingIncomplete_ = true;
            if (directories.isEmpty())
                qWarning("ModelScope directory exceeded the entry limit without child directories");
        }
        for (const QString &directory : directories) {
            if (visitedModelScopeRoots_.contains(directory)) continue;
            visitedModelScopeRoots_.insert(directory);
            pendingModelScopeRoots_.enqueue(directory);
        }
        if (!pendingModelScopeRoots_.isEmpty()) {
            const QString nextRoot = pendingModelScopeRoots_.dequeue();
            fetchModelScopeTree(nextRoot, true);
            return;
        }
        finishModelScopeTree();
    });
}

void MainWindow::finishModelScopeTree(const QString &failure) {
    remoteFiles_.clear();
    remoteFiles_.reserve(modelScopeFiles_.size());
    for (auto it = modelScopeFiles_.cbegin(); it != modelScopeFiles_.cend(); ++it)
        remoteFiles_.append(it.value());
    std::sort(remoteFiles_.begin(), remoteFiles_.end(), [](const RemoteFile &left, const RemoteFile &right) {
        return left.path.compare(right.path, Qt::CaseInsensitive) < 0;
    });
    loadedPages_ = modelScopeTreeRequests_;
    files_->setRowCount(0);
    showRepositoryFiles(QByteArray());
    modelScopeListingComplete_ = !modelScopeListingIncomplete_ && failure.isEmpty();
    setModelScopeSelectAllEnabled(modelScopeListingComplete_);
    if (modelScopeListingComplete_) {
        status_->setText(remoteFiles_.isEmpty()
            ? "ModelScope 仓库清单为空或没有可下载文件。"
            : QString("已加载完整 ModelScope 文件清单：%1 个文件（版本 %2）。")
                  .arg(remoteFiles_.size()).arg(revisionValue_));
    } else {
        QString message = QString("ModelScope 清单不完整：目前读取到 %1 个文件。")
                              .arg(remoteFiles_.size());
        if (!failure.isEmpty()) message += failure + "；";
        message += "可能是单目录超过接口上限或请求未完成；可手动选择已显示的文件，全选已禁用。";
        status_->setText(message);
    }
}

void MainWindow::setModelScopeSelectAllEnabled(bool enabled) {
    for (auto *button : findChildren<QPushButton*>())
        if (button->text() == "全选") button->setEnabled(enabled);
}

void MainWindow::applyModelScopeToken() {
    auto *jar = dynamic_cast<ModelScopeCookieJar*>(network_->cookieJar());
    if (!jar) {
        jar = new ModelScopeCookieJar;
        network_->setCookieJar(jar);
    }
    jar->setModelScopeToken(modelScopeToken_->text());
}

void MainWindow::fetchTreePage(const QUrl &url, int retryAttempt) {
    const QUrl trustedEndpoint(endpoint_->currentData().toString());
    if (!isSameHttpsOrigin(url, trustedEndpoint)) {
        finishHuggingFaceTree(false, "分页链接指向了非当前 HTTPS 源地址，已拒绝请求");
        return;
    }
    const QString pageKey = url.toString(QUrl::FullyEncoded);
    if (retryAttempt == 0 && visitedHfPages_.contains(pageKey)) {
        finishHuggingFaceTree(false, "分页链接重复，已停止解析以避免循环请求");
        return;
    }
    if (loadedPages_ >= 1000) {
        finishHuggingFaceTree(false, "文件清单页数超过安全上限，已停止解析");
        return;
    }
    visitedHfPages_.insert(pageKey);
    const quint64 generation = resolveGeneration_;
    QNetworkRequest request(url);configureNetworkRequest(request);
    const QByteArray authorization = providerAuthorizationHeader(
        "Hugging Face", url, trustedEndpoint.host(), token_->text(), QString());
    if (!authorization.isEmpty()) {
        request.setRawHeader("Authorization", authorization);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    }
    auto *reply = network_->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation, url, retryAttempt] {
        if (generation != resolveGeneration_) { reply->deleteLater(); return; }
        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError) {
            if (retryAttempt < 2 && shouldRetryDownload(reply->error(), httpStatus, retryAttempt, 2)) {
                reply->deleteLater();
                status_->setText(QString("Hugging Face 清单连接中断，正在重试（%1/2）…").arg(retryAttempt + 1));
                QTimer::singleShot(350 * (retryAttempt + 1), this, [this, generation, url, retryAttempt] {
                    if (generation == resolveGeneration_) fetchTreePage(url, retryAttempt + 1);
                });
                return;
            }
            finishHuggingFaceTree(false, networkFailureMessage("仓库清单加载失败", reply->url(), httpStatus, reply->errorString()));
            reply->deleteLater();
            return;
        }
        const QByteArray body = reply->readAll();
        const QUrl nextLink = nextHfTreePage(reply->rawHeader("Link"));
        const QUrl next = nextLink.isEmpty() ? QUrl() : reply->url().resolved(nextLink);
        reply->deleteLater();
        if (!parseHfTreePage(body, remoteFiles_)) {
            finishHuggingFaceTree(false, "Hugging Face 文件清单响应格式无效");
            return;
        }
        ++loadedPages_;
        if (!next.isEmpty()) {
            status_->setText(QString("正在加载文件清单…已读取 %1 页、%2 个文件").arg(loadedPages_).arg(remoteFiles_.size()));
            fetchTreePage(next);
            return;
        }
        finishHuggingFaceTree(true);
    });
}
void MainWindow::finishHuggingFaceTree(bool complete, const QString &failure) {
    huggingFaceListingComplete_ = complete;
    if (!remoteFiles_.isEmpty()) showRepositoryFiles(QByteArray("[]"));
    setModelScopeSelectAllEnabled(complete);
    QString message = huggingFaceListingStatus(remoteFiles_.size(), complete, failure);
    if (complete && !remoteFiles_.isEmpty())
        message = QString("已加载 Hugging Face 完整清单：%1 个文件，共 %2 页。")
                      .arg(remoteFiles_.size()).arg(loadedPages_);
    status_->setText(message);
}
void MainWindow::showRepositoryFiles(const QByteArray &) {
    static constexpr int fileIndexRole = Qt::UserRole + 1;
    static constexpr int directoryRole = Qt::UserRole + 2;
    const QIcon folderIcon = QApplication::style()->standardIcon(QStyle::SP_DirIcon);
    const QIcon fileIcon = QApplication::style()->standardIcon(QStyle::SP_FileIcon);
    if (repositoryDirectoryCacheFileCount_ != remoteFiles_.size()) {
        repositoryDirectoryCache_.clear();
        repositoryDirectoryCacheFileCount_ = remoteFiles_.size();
    }
    QStringList orderedDirectories;
    QVector<int> directFiles;
    const auto cached = repositoryDirectoryCache_.constFind(currentRepositoryDirectory_);
    if (cached != repositoryDirectoryCache_.cend()) {
        orderedDirectories = cached->first;
        directFiles = cached->second;
    } else {
        QSet<QString> directories;
        const QString prefix = currentRepositoryDirectory_.isEmpty()
            ? QString() : currentRepositoryDirectory_ + '/';
        for (int index = 0; index < remoteFiles_.size(); ++index) {
            const QString path = remoteFiles_[index].path;
            if (!path.startsWith(prefix)) continue;
            const QString remainder = path.mid(prefix.size());
            const int slash = remainder.indexOf('/');
            if (slash >= 0) directories.insert(prefix + remainder.left(slash));
            else directFiles.append(index);
        }
        orderedDirectories = directories.values();
        std::sort(orderedDirectories.begin(), orderedDirectories.end(), [](const QString &left, const QString &right) {
            return QString::compare(left, right, Qt::CaseInsensitive) < 0;
        });
        repositoryDirectoryCache_.insert(currentRepositoryDirectory_,
                                         qMakePair(orderedDirectories, directFiles));
    }
    files_->clearContents();
    const int rowCount = orderedDirectories.size() + directFiles.size() + (currentRepositoryDirectory_.isEmpty() ? 0 : 1);
    files_->setRowCount(rowCount);
    for (int r = 0; r < rowCount; ++r)
        for (int column = 0; column < files_->columnCount(); ++column)
            files_->setItem(r, column, new QTableWidgetItem);
    if (repositoryFolderPath_) {
        QString location = repository_.isEmpty() ? QString("文件") : repository_;
        if (!currentRepositoryDirectory_.isEmpty()) location += '/' + currentRepositoryDirectory_;
        repositoryFolderPath_->setText(location);
    }
    if (auto *parent = findChild<QPushButton*>("parentRepositoryFolder"))
        parent->setEnabled(!currentRepositoryDirectory_.isEmpty());
    int row = 0;
    if (!currentRepositoryDirectory_.isEmpty()) {
        auto *name = new QTableWidgetItem("..");
        name->setData(directoryRole, currentRepositoryDirectory_.section('/', 0, -2));
        name->setIcon(folderIcon);
        files_->setItem(row++, 1, name);
        files_->setItem(row - 1, 3, new QTableWidgetItem("上一级"));
    }
    for (const QString &directory : orderedDirectories) {
        const QString nameText = directory.section('/', -1);
        auto *name = new QTableWidgetItem(nameText);
        name->setData(directoryRole, directory);
        name->setIcon(folderIcon);
        files_->setItem(row, 1, name);
        files_->setItem(row, 3, new QTableWidgetItem("文件夹"));
        ++row;
    }
    for (int index : directFiles) {
        auto *check = new CenteredFileCheckBox;
        check->setFocusPolicy(Qt::TabFocus);
        check->setAttribute(Qt::WA_TransparentForMouseEvents);
        check->setStyleSheet("QCheckBox{background:transparent}");
        check->setChecked(selectedRemoteFileIndexes_.contains(index));
        check->setProperty("remoteFileIndex", index);
        files_->setCellWidget(row, 0, check);
        connect(check, &QCheckBox::toggled, this, [this, index](bool checked) {
            if (checked) selectedRemoteFileIndexes_.insert(index);
            else selectedRemoteFileIndexes_.remove(index);
            auto *currentCheck = qobject_cast<QCheckBox*>(sender());
            const auto modelIndex = currentCheck ? files_->model()->index(files_->indexAt(currentCheck->pos()).row(), 0) : QModelIndex();
            if (modelIndex.isValid()) files_->selectionModel()->select(modelIndex,
                (checked ? QItemSelectionModel::Select : QItemSelectionModel::Deselect) | QItemSelectionModel::Rows);
            updateSelectionSummary();
        });
        auto *name = new QTableWidgetItem(QFileInfo(remoteFiles_[index].path).fileName());
        name->setData(fileIndexRole, index);
        name->setIcon(fileIcon);
        files_->setItem(row, 1, name);
        files_->setItem(row, 2, new QTableWidgetItem(formatFileSize(remoteFiles_[index].size)));
        files_->setItem(row, 3, new QTableWidgetItem(fileTypeForPath(remoteFiles_[index].path)));
        ++row;
    }
    status_->setText(QString("已加载文件清单：%1 个文件（版本 %2）。单击文件夹进入，点击文件行选择文件。")
                         .arg(remoteFiles_.size()).arg(revisionValue_));
    filterFiles(search_->text());
    updateSelectionSummary();
}
void MainWindow::updateSelectionSummary(){
    const QVector<int> selected = selectedRemoteFileIndexes_.values().toVector();
    const FileSelectionSummary summary = summarizeFileSelection(remoteFiles_, selected);
    QString text = QString("已选 %1 个文件").arg(summary.selectedCount);
    if (summary.selectedCount > 0) {
        text += QString(" · 已知大小 %1").arg(formatFileSize(summary.knownBytes));
        if (summary.unknownSizeCount > 0) text += QString(" · %1 个大小未知").arg(summary.unknownSizeCount);
        else text.replace("已知大小", "总大小");
    }
    selectionSummary_->setText(text);

    int visibleFiles = 0;
    int selectedFiles = 0;
    for (int row = 0; row < files_->rowCount(); ++row) {
        if (auto *check = qobject_cast<QCheckBox*>(files_->cellWidget(row, 0))) {
            ++visibleFiles;
            if (check->isChecked()) ++selectedFiles;
        }
    }
    const auto state = selectedFiles == 0 ? Qt::Unchecked
        : (selectedFiles == visibleFiles ? Qt::Checked : Qt::PartiallyChecked);
    if (auto *header = static_cast<FileSelectionHeader*>(files_->horizontalHeader()))
        header->setCheckState(state);
}
void MainWindow::filterFiles(const QString &text){int visibleCount=0;for(int i=0;i<files_->rowCount();++i){const auto *item=files_->item(i,1);const QString path=item?item->text():QString();const bool isDirectory=item&&item->data(Qt::UserRole+2).isValid();const bool visible=text.isEmpty()||path.contains(text,Qt::CaseInsensitive)||isDirectory;files_->setRowHidden(i,!visible);if(visible)++visibleCount;}if(auto *emptyState=findChild<QLabel*>("fileEmptyState")){emptyState->setText(files_->rowCount()==0?"解析链接后，文件清单会显示在这里。":"没有匹配的文件，试试其他名称或版本。");emptyState->setVisible(visibleCount==0);}}
void MainWindow::download(){
 QDir base(folder_->text());if(!base.exists()||!QFileInfo(folder_->text()).isWritable()){status_->setText("保存目录不存在或不可写。");return;}QVector<int> selectedIndexes=selectedRemoteFileIndexes_.values().toVector();std::sort(selectedIndexes.begin(),selectedIndexes.end());int selected=0;int duplicateSkipped=0;
 for(int i : selectedIndexes){if(i<0||i>=remoteFiles_.size())continue;const QString rel=remoteFiles_[i].path;QString dest=targetFilePath(folder_->text(),repository_,rel);if(dest.isEmpty()){status_->setText("文件路径不安全，已跳过此项。");continue;}bool duplicateTarget=false;for(int taskRow=0;taskRow<tasks_->rowCount();++taskRow){if(isActiveDownloadState(tasks_->item(taskRow,3)->text())&&sameWindowsPath(tasks_->item(taskRow,4)->text(),dest)){duplicateTarget=true;break;}}if(duplicateTarget){++duplicateSkipped;continue;}QDir().mkpath(QFileInfo(dest).absolutePath());bool overwrite=false;if(QFileInfo::exists(dest)){QMessageBox box(this);box.setWindowTitle("文件已存在");box.setText("目标文件已存在：\n"+dest);auto *skip=box.addButton("跳过",QMessageBox::RejectRole);auto *replace=box.addButton("覆盖",QMessageBox::DestructiveRole);auto *saveAs=box.addButton("另存为…",QMessageBox::ActionRole);box.setDefaultButton(skip);box.exec();if(box.clickedButton()==skip)continue;if(box.clickedButton()==saveAs){bool ok=false;const QString name=QInputDialog::getText(this,"另存为","文件名",QLineEdit::Normal,QFileInfo(dest).fileName(),&ok);if(!ok||name.trimmed().isEmpty())continue;const QString safeName=safeLeafName(name);if(safeName.isEmpty())continue;dest=QFileInfo(dest).absolutePath()+"/"+safeName;if(QFileInfo::exists(dest)){status_->setText("另存为目标也已存在，已跳过。");continue;}}else if(box.clickedButton()==replace)overwrite=true;}++selected;const int row=tasks_->rowCount();tasks_->insertRow(row);tasks_->setItem(row,0,new TaskTableItem(QFileInfo(rel).fileName()));tasks_->setItem(row,1,new TaskTableItem(taskSourceLabel(source_,endpoint_->currentData().toString())));tasks_->setItem(row,2,new TaskTableItem("排队中"));tasks_->setItem(row,3,new TaskTableItem("排队中"));tasks_->setItem(row,4,new TaskTableItem(dest));tasks_->setItem(row,5,new TaskTableItem(formatTransferProgress(0,remoteFiles_[i].size)));tasks_->setItem(row,6,new TaskTableItem("—"));tasks_->setItem(row,7,new TaskTableItem(QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss")));tasks_->setItem(row,8,new TaskTableItem("—"));tasks_->setItem(row,9,new TaskTableItem("—"));QUrl url=remoteFiles_[i].downloadUrl.isValid()?remoteFiles_[i].downloadUrl:(source_=="ModelScope"?modelScopeResolveUrl(repository_,revisionValue_,rel):QUrl(huggingFaceResolveUrl(endpoint_->currentData().toString(),repository_,revisionValue_,rel).toString(QUrl::FullyEncoded)+"?download=true"));DownloadJob job{rel,dest,url,remoteFiles_[i].size,row,overwrite,source_};job.repository=source_=="直接链接"?url.authority()+url.path():(source_=="Civitai"&&repository_.isEmpty()?url.path():repository_);job.revision=source_=="Civitai"?(repository_.isEmpty()?QString():civitaiVersion_->currentText()):(source_=="直接链接"?QString():revisionValue_);job.sha256=remoteFiles_[i].sha256;downloadJobs_.insert(row,job);appendAppLogEntry(appLogFilePath(),"queued",source_+" | "+QFileInfo(rel).fileName());pendingDownloads_.enqueue(job);}
 if (source_ == "ModelScope" && !modelScopeListingComplete_)
  status_->setText(modelScopePartialQueueMessage(selected, duplicateSkipped));
 else
  status_->setText(selected?(duplicateSkipped?QString("已加入 %1 个文件；%2 个目标重复的任务已跳过。").arg(selected).arg(duplicateSkipped):QString("已加入 %1 个文件，按并发限制开始下载。").arg(selected)):(duplicateSkipped?QString("所选目标路径已有未完成任务，未重复加入。"):QString("请先选择文件。")));
 if (historySaveTimer_) historySaveTimer_->start();
 QTimer::singleShot(0, this, &MainWindow::startQueuedDownloads);
}
void MainWindow::resumeSelectedTasks() {
    const auto rows = tasks_->selectionModel()->selectedRows();
    if (rows.isEmpty()) {
        status_->setText("请先选择要继续的任务。");
        return;
    }
    int resumed = 0;
    for (const auto &index : rows) {
        const QString before = tasks_->item(index.row(), 3)->text();
        continueTask(index.row());
        if (before != tasks_->item(index.row(), 3)->text() || before == "已暂停") ++resumed;
    }
    status_->setText(resumed ? QString("已继续 %1 个所选任务。").arg(resumed)
                              : QString("所选任务无需继续；请选择已暂停、失败或上次中断的任务。"));
    persistTaskHistory();
    startQueuedDownloads();
}
void MainWindow::pauseSelectedTasks() {
    const auto rows = tasks_->selectionModel()->selectedRows();
    if (rows.isEmpty()) {
        status_->setText("请先选择要暂停的任务。");
        return;
    }
    int paused = 0;
    for (const auto &index : rows) {
        const QString before = tasks_->item(index.row(), 3)->text();
        pauseTask(index.row());
        if (before != tasks_->item(index.row(), 3)->text() && tasks_->item(index.row(), 3)->text() == "已暂停") ++paused;
    }
    status_->setText(paused ? QString("已暂停 %1 个所选任务。").arg(paused) : "所选任务当前无需暂停。");
    updateTaskSelectionActions();
}
void MainWindow::pauseTask(int row) {
    if (row < 0 || row >= tasks_->rowCount()) return;
    const QString state = tasks_->item(row, 3)->text();
    if (state != "下载中" && state != "排队中" && state != "正在跟随安全重定向…") return;
    if (auto *globalPause = findChild<QPushButton*>("pauseDownloads");
        globalPause && !globalPause->property("individualPauseSyncConnected").toBool()) {
        globalPause->setProperty("individualPauseSyncConnected", true);
        connect(globalPause, &QPushButton::clicked, this, [this] {
            if (downloadsPaused_) resumedWhileGloballyPausedRows_.clear();
            for (auto it = rangeDownloads_.cbegin(); it != rangeDownloads_.cend(); ++it) {
                it.value()->setPaused((downloadsPaused_ && !resumedWhileGloballyPausedRows_.contains(it.key())) ||
                                      individuallyPausedRows_.contains(it.key()));
            }
            for (auto it = activeFiles_.cbegin(); it != activeFiles_.cend(); ++it) {
                int row = -1;
                for (auto job = downloadJobs_.cbegin(); job != downloadJobs_.cend(); ++job)
                    if (sameWindowsPath(it.value()->fileName(), job.value().destination + ".part")) {
                        row = job.key();
                        break;
                    }
                const bool paused = (downloadsPaused_ && !resumedWhileGloballyPausedRows_.contains(row)) ||
                                    individuallyPausedRows_.contains(row);
                it.key()->setReadBufferSize(paused ? 1 : DownloadResourcePolicy::replyBufferBytes);
                if (!paused && activeFiles_.contains(it.key())) writeReplyData(it.key());
            }
            for (int row = 0; row < tasks_->rowCount(); ++row) {
                if (tasks_->item(row, 3)->text() != "已暂停" && tasks_->item(row, 3)->text() != "下载中") continue;
                const bool paused = (downloadsPaused_ && !resumedWhileGloballyPausedRows_.contains(row)) ||
                                    individuallyPausedRows_.contains(row);
                tasks_->item(row, 3)->setText(paused ? "已暂停" : "下载中");
            }
        });
    }
    individuallyPausedRows_.insert(row);
    if (rangeDownloads_.contains(row)) {
        auto *worker = rangeDownloads_.take(row);
        tasks_->item(row, 5)->setText(formatTransferProgress(worker->receivedBytes(),
                                                            downloadJobs_.value(row).size));
        connect(worker, &RangeDownloader::shutdownComplete, worker, &QObject::deleteLater);
        worker->shutdown(false);
        activeDownloads_ = qMax(0, activeDownloads_ - 1);
    }
    if (downloadJobs_.contains(row)) {
        const QString partialPath = downloadJobs_.value(row).destination + ".part";
        for (auto it = activeFiles_.begin(); it != activeFiles_.end(); ++it) {
            if (!sameWindowsPath(it.value()->fileName(), partialPath)) continue;
            auto *reply = it.key();
            auto *file = it.value();
            activeFiles_.erase(it);
            disconnect(reply, nullptr, this, nullptr);
            canceledDownloadReplies_.remove(reply);
            invalidRangeReplies_.remove(reply);
            writeFailedReplies_.remove(reply);
            reply->abort();
            if (file->isOpen()) {
                file->flush();
                file->close();
            }
            file->deleteLater();
            reply->deleteLater();
            activeDownloads_ = qMax(0, activeDownloads_ - 1);
            tasks_->item(row, 5)->setText(formatTransferProgress(QFileInfo(partialPath).size(), downloadJobs_.value(row).size));
            break;
        }
    }
    QQueue<DownloadJob> remaining;
    while (!pendingDownloads_.isEmpty()) {
        const DownloadJob queued = pendingDownloads_.dequeue();
        if (queued.row != row) remaining.enqueue(queued);
    }
    pendingDownloads_ = std::move(remaining);
    tasks_->item(row, 3)->setText("已暂停");
    tasks_->item(row, 6)->setText("—");
    
    tasks_->item(row, 8)->setText("—");
    status_->setText(QString("已暂停：%1").arg(tasks_->item(row, 0)->text()));
    persistTaskHistory();
    startQueuedDownloads();
}
void MainWindow::continueTask(int row) {
    if (row < 0 || row >= tasks_->rowCount() || !downloadJobs_.contains(row)) return;
    const QString state = tasks_->item(row, 3)->text();
    DownloadJob job = downloadJobs_.value(row);
    if (state != "已暂停" && state != "已取消" && !state.startsWith("失败") && !state.startsWith("上次运行中断")) return;
    job.url = refreshedTaskDownloadUrl(job);
    downloadJobs_.insert(row, job);
    automaticRetryCounts_.remove(row);
    for (int otherRow = 0; otherRow < tasks_->rowCount(); ++otherRow) {
        if (otherRow != row && isActiveDownloadState(tasks_->item(otherRow, 3)->text()) &&
            sameWindowsPath(tasks_->item(otherRow, 4)->text(), job.destination)) {
            status_->setText("相同目标文件已有活动任务，未重复启动。");
            return;
        }
    }
    individuallyPausedRows_.remove(row);
    const bool hasRangeWorker = rangeDownloads_.contains(row);
    QNetworkReply *activeReply = nullptr;
    if (state == "已暂停" && downloadJobs_.contains(row)) {
        const QString partialPath = job.destination + ".part";
        for (auto it = activeFiles_.cbegin(); it != activeFiles_.cend(); ++it)
            if (sameWindowsPath(it.value()->fileName(), partialPath)) { activeReply = it.key(); break; }
    }
    if (state == "已暂停" && (hasRangeWorker || activeReply)) {
        if (downloadsPaused_) resumedWhileGloballyPausedRows_.insert(row);
        const bool remainPaused = downloadsPaused_ && !resumedWhileGloballyPausedRows_.contains(row);
        if (hasRangeWorker) rangeDownloads_.value(row)->setPaused(remainPaused);
        if (activeReply) {
            activeReply->setReadBufferSize(remainPaused ? 1 : DownloadResourcePolicy::replyBufferBytes);
            if (!remainPaused && activeFiles_.contains(activeReply)) writeReplyData(activeReply);
        }
        tasks_->item(row, 3)->setText(remainPaused ? "已暂停" : "下载中");
        status_->setText(remainPaused ? "下载队列仍处于暂停状态。" : QString("已继续：%1").arg(tasks_->item(row, 0)->text()));
    } else {
        bool alreadyQueued = false;
        for (const DownloadJob &queued : pendingDownloads_)
            if (queued.row == row) { alreadyQueued = true; break; }
        if (!alreadyQueued) pendingDownloads_.prepend(job);
        tasks_->item(row, 2)->setText("排队中");
        tasks_->item(row, 3)->setText("排队中");
        tasks_->item(row, 6)->setText("—");
    
        tasks_->item(row, 8)->setText("—");
        status_->setText(QString("已加入继续队列：%1").arg(tasks_->item(row, 0)->text()));
    }
    persistTaskHistory();
    startQueuedDownloads();
}
QUrl MainWindow::refreshedTaskDownloadUrl(const DownloadJob &job) const {
    if (job.source == "Hugging Face" && !job.repository.isEmpty() &&
        !job.revision.isEmpty() && isSafeRelativePath(job.path)) {
        QUrl endpoint = job.url;
        endpoint.setPath(QString());
        endpoint.setQuery(QString());
        endpoint.setFragment(QString());
        const QString root = endpoint.toString(QUrl::RemovePath | QUrl::RemoveQuery |
                                               QUrl::RemoveFragment);
        if (!root.isEmpty()) {
            QUrl refreshed = huggingFaceResolveUrl(root, job.repository, job.revision, job.path);
            QUrlQuery query;
            query.addQueryItem("download", "true");
            refreshed.setQuery(query);
            return refreshed;
        }
    }
    if (job.source == "ModelScope" && !job.repository.isEmpty() &&
        !job.revision.isEmpty() && isSafeRelativePath(job.path))
        return modelScopeResolveUrl(job.repository, job.revision, job.path);
    if (job.source == "Civitai" && isCivitaiHost(job.url.host())) {
        const QStringList identity = job.repository.split('/');
        if (identity.size() == 2 && !identity[1].isEmpty())
            return QUrl(QString("https://%1/api/download/models/%2")
                            .arg(job.url.host(), QString::fromLatin1(QUrl::toPercentEncoding(identity[1]))));
    }
    return job.url;
}
void MainWindow::openTaskLocation(int row) {
    if (row < 0 || row >= tasks_->rowCount()) return;
    const QString destination = tasks_->item(row, 4)->text();
    if (destination.isEmpty()) {
        status_->setText("此任务没有可打开的保存位置。");
        return;
    }
#ifdef Q_OS_WIN
    const QString nativePath = QDir::toNativeSeparators(destination);
    const QString partialPath = nativePath + ".part";
    const QString targetPath = QFileInfo::exists(nativePath) ? nativePath
        : (QFileInfo::exists(partialPath) ? partialPath : QString());
    const QString folderPath = QFileInfo(nativePath).absolutePath();
    const QString state = tasks_->item(row, 3)->text();
    const bool active = state == "下载中" || state == "已暂停" || state == "排队中" || state.startsWith("等待自动重试");
    const bool opened = targetPath.isEmpty() || active
        ? QProcess::startDetached("explorer.exe", {QDir::toNativeSeparators(folderPath)})
        : QProcess::startDetached("explorer.exe", {"/select," + QDir::toNativeSeparators(targetPath)});
    if (!opened) QDesktopServices::openUrl(QUrl::fromLocalFile(folderPath));
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(destination).absolutePath()));
#endif
}
void MainWindow::showModelFileContextMenu(const QPoint &position) {
    const int row = files_->rowAt(position.y());
    if (row < 0) return;
    auto *name = files_->item(row, 1);
    if (!name || name->data(Qt::UserRole + 2).isValid()) return;
    const int fileIndex = name->data(Qt::UserRole + 1).toInt();
    if (fileIndex < 0 || fileIndex >= remoteFiles_.size()) return;

    QMenu menu(this);
    auto *downloadFile = menu.addAction("下载此文件");
    downloadFile->setObjectName("downloadModelFileAction");
    auto *openAddress = menu.addAction("打开文件地址");
    openAddress->setObjectName("openModelFileAddressAction");
    connect(downloadFile, &QAction::triggered, this, [this, fileIndex] {
        if (!selectedRemoteFileIndexes_.contains(fileIndex)) selectedRemoteFileIndexes_.clear();
        selectedRemoteFileIndexes_.insert(fileIndex);
        for (int currentRow = 0; currentRow < files_->rowCount(); ++currentRow) {
            auto *item = files_->item(currentRow, 1);
            if (auto *check = qobject_cast<QCheckBox*>(files_->cellWidget(currentRow, 0)))
                check->setChecked(item && selectedRemoteFileIndexes_.contains(item->data(Qt::UserRole + 1).toInt()));
        }
        updateSelectionSummary();
        const int previousCount = tasks_->rowCount();
        download();
        if (tasks_->rowCount() > previousCount) pages_->setCurrentIndex(1);
    });
    connect(openAddress, &QAction::triggered, this, [this, fileIndex] {
        const auto &file = remoteFiles_[fileIndex];
        QUrl address(source_ == "ModelScope" ? "https://www.modelscope.cn" : endpoint_->currentData().toString());
        if (source_ == "ModelScope")
            address.setPath(QString("/models/%1/file/view/%2/%3").arg(repository_, revisionValue_, file.path));
        else if (source_ == "Hugging Face")
            address.setPath(QString("/%1/blob/%2/%3").arg(repository_, revisionValue_, file.path));
        else
            address = file.downloadUrl;
        QDesktopServices::openUrl(address);
    });
    menu.exec(files_->viewport()->mapToGlobal(position));
}

void MainWindow::showTaskContextMenu(const QPoint &position) {
    const int row = tasks_->rowAt(position.y());
    if (row < 0) return;
    if (!tasks_->selectionModel()->isRowSelected(row, QModelIndex())) {
        tasks_->clearSelection();
        tasks_->selectRow(row);
    }
    const QString state = tasks_->item(row, 3)->text();
    QMenu menu(this);
    menu.setObjectName("taskContextMenu");
    auto *open = menu.addAction("打开文件位置");
    open->setObjectName("openTaskLocationAction");
    const bool multipleRowsSelected = tasks_->selectionModel()->selectedRows().size() > 1;
    open->setEnabled(!multipleRowsSelected);
    menu.addSeparator();
    if (multipleRowsSelected) {
        auto *pause = menu.addAction("暂停所选任务");
        pause->setObjectName("pauseSelectedTasksAction");
        connect(pause, &QAction::triggered, this, &MainWindow::pauseSelectedTasks);
        auto *resume = menu.addAction("开始/重新下载所选任务");
        resume->setObjectName("resumeSelectedTasksAction");
        connect(resume, &QAction::triggered, this, &MainWindow::resumeSelectedTasks);
        auto *remove = menu.addAction("删除所选记录");
        remove->setObjectName("removeSelectedTasksAction");
        connect(remove, &QAction::triggered, this, &MainWindow::removeSelectedTasks);
    } else {
        if (state == "下载中" || state == "排队中" || state == "正在跟随安全重定向…") {
            auto *pause = menu.addAction("暂停此任务");
            pause->setObjectName("pauseTaskAction");
            connect(pause, &QAction::triggered, this, [this, row] { pauseTask(row); });
        } else if (state == "已暂停") {
            auto *resume = menu.addAction("继续此任务");
            resume->setObjectName("continueTaskAction");
            connect(resume, &QAction::triggered, this, [this, row] { continueTask(row); });
        } else if (state.startsWith("失败") || state.startsWith("上次运行中断") || state == "已取消") {
            auto *retry = menu.addAction(state == "已取消" ? "重新下载此任务" : "开始/重试此任务");
            retry->setObjectName("retryTaskAction");
            connect(retry, &QAction::triggered, this, [this, row] { continueTask(row); });
        }
        if (state != "校验中" && state != "取消中") {
            auto *remove = menu.addAction(isActiveDownloadState(state) && state != "已暂停"
                ? "停止并删除此任务" : "删除此记录");
            remove->setObjectName("removeTaskRecordAction");
            connect(remove, &QAction::triggered, this, &MainWindow::removeSelectedTasks);
        }
    }
    connect(open, &QAction::triggered, this, [this, row] { openTaskLocation(row); });
    menu.exec(tasks_->viewport()->mapToGlobal(position));
}

void MainWindow::showTaskHeaderContextMenu(const QPoint &position) {
    QMenu menu(this);
    for (int column : {0, 1, 2, 3, 5, 6, 7, 8}) {
        auto *action = menu.addAction(tasks_->horizontalHeaderItem(column)->text());
        action->setCheckable(true);
        action->setChecked(!tasks_->isColumnHidden(column));
        action->setEnabled(column != 0 || tasks_->isColumnHidden(column));
        connect(action, &QAction::toggled, this, [this, column](bool visible) {
            tasks_->setColumnHidden(column, !visible);
            saveTaskTableColumnWidths();
        });
    }
    menu.exec(tasks_->horizontalHeader()->viewport()->mapToGlobal(position));
}
void MainWindow::removeSelectedTasks() {
    const auto rows = tasks_->selectionModel()->selectedRows();
    if (rows.isEmpty()) {
        status_->setText("请先选择要删除的任务记录。");
        return;
    }
    QSet<int> selectedRows;
    for (const auto &index : rows) selectedRows.insert(index.row());
    for (const int row : selectedRows) {
        const QString state = tasks_->item(row, 3)->text();
        if (state == "校验中" || state == "取消中") {
            status_->setText("所选任务正在校验或取消，请等待该操作完成后再删除。");
            return;
        }
    }
    pendingTaskProgress_.clear();
    if (taskUiRefreshTimer_) taskUiRefreshTimer_->stop();
    QMessageBox confirmation(QMessageBox::Question, "确认删除任务",
                             QString("删除选中的 %1 条任务记录和未完成的临时下载文件？活动下载会立即停止。")
                                 .arg(selectedRows.size()),
                             QMessageBox::Yes | QMessageBox::No, this);
    auto *deleteLocalFiles = new QCheckBox("同时删除已下载的本地文件（释放磁盘空间）", &confirmation);
    confirmation.setCheckBox(deleteLocalFiles);
    confirmation.setDefaultButton(QMessageBox::No);
    if (confirmation.exec() != QMessageBox::Yes) {
        status_->setText("已取消删除。");
        return;
    }
    pendingTaskProgress_.clear();
    if (taskUiRefreshTimer_) taskUiRefreshTimer_->stop();
    bool localFileRemovalFailed = false;
    int stoppedTasks = 0;
    QQueue<DownloadJob> remainingQueue;
    while (!pendingDownloads_.isEmpty()) {
        const DownloadJob queued = pendingDownloads_.dequeue();
        if (!selectedRows.contains(queued.row)) remainingQueue.enqueue(queued);
    }
    pendingDownloads_ = std::move(remainingQueue);
    for (const int row : selectedRows) {
        const QString destination = downloadJobs_.contains(row)
            ? downloadJobs_.value(row).destination : tasks_->item(row, 4)->text();
        if (destination.isEmpty()) continue;
        const QString partialPath = destination + ".part";
        const QString state = tasks_->item(row, 3)->text();
        if (state == "下载中" || state == "排队中" || state.startsWith("等待自动重试"))
            ++stoppedTasks;
        if (rangeDownloads_.contains(row)) {
            auto *worker = rangeDownloads_.take(row);
            connect(worker, &RangeDownloader::shutdownComplete, worker, &QObject::deleteLater);
            worker->shutdown(false);
            activeDownloads_ = qMax(0, activeDownloads_ - 1);
        }
        for (auto it = activeFiles_.begin(); it != activeFiles_.end(); ++it) {
            if (!sameWindowsPath(it.value()->fileName(), partialPath)) continue;
            auto *reply = it.key();
            auto *file = it.value();
            activeFiles_.erase(it);
            disconnect(reply, nullptr, this, nullptr);
            reply->abort();
            file->close();
            file->deleteLater();
            reply->deleteLater();
            activeDownloads_ = qMax(0, activeDownloads_ - 1);
            break;
        }
        auto removeIfPresent = [&localFileRemovalFailed](const QString &path) {
            if (QFileInfo::exists(path) && !QFile::remove(path)) localFileRemovalFailed = true;
        };
        removeIfPresent(partialPath);
        removeIfPresent(partialPath + ".etag");
        removeIfPresent(partialPath + ".chunks.json");
        if (deleteLocalFiles->isChecked() && QFileInfo::exists(destination) && !QFile::remove(destination))
            localFileRemovalFailed = true;
        if (!removeEmptyParentDirectories(QFileInfo(destination).absolutePath(), folder_->text()))
            localFileRemovalFailed = true;
    }
    const auto oldJobs = downloadJobs_;
    QVector<int> oldToNew(tasks_->rowCount(), -1);
    for (int row = tasks_->rowCount() - 1; row >= 0; --row)
        if (selectedRows.contains(row)) tasks_->removeRow(row);
    QHash<int, DownloadJob> remapped;
    int newRow = 0;
    for (int oldRow = 0; oldRow < oldToNew.size(); ++oldRow) {
        if (selectedRows.contains(oldRow)) continue;
        oldToNew[oldRow] = newRow;
        if (oldJobs.contains(oldRow)) {
            auto job = oldJobs.value(oldRow);
            job.row = newRow;
            remapped.insert(newRow, job);
        }
        ++newRow;
    }
    downloadJobs_ = remapped;
    rangeDisabledRows_ = remapRowSet(rangeDisabledRows_, oldToNew);
    resumedWhileGloballyPausedRows_ = remapRowSet(resumedWhileGloballyPausedRows_, oldToNew);
    individuallyPausedRows_ = remapRowSet(individuallyPausedRows_, oldToNew);
    automaticRetryCounts_ = remapRowCounts(automaticRetryCounts_, oldToNew);
    status_->setText(localFileRemovalFailed
        ? QString("已停止 %1 个任务并删除 %2 条记录，但部分本地文件无法删除，请检查文件占用或权限。")
              .arg(stoppedTasks).arg(selectedRows.size())
        : QString("已停止 %1 个任务并删除 %2 条记录。").arg(stoppedTasks).arg(selectedRows.size()));
    persistTaskHistory();
    startQueuedDownloads();
}
void MainWindow::startAllDownloads() {
    if (downloadsPaused_) {
        if (auto *globalPause = findChild<QPushButton*>("pauseDownloads")) globalPause->click();
        else downloadsPaused_ = false;
    }
    int started = 0;
    int duplicateSkipped = 0;
    for (int row = 0; row < tasks_->rowCount(); ++row) {
        const QString state = tasks_->item(row, 3)->text();
        if (state != "已暂停" && state != "已取消" && !state.startsWith("失败") &&
            !state.startsWith("上次运行中断")) continue;
        const QString before = state;
        status_->clear();
        continueTask(row);
        const QString after = tasks_->item(row, 3)->text();
        if (after != before && (after == "排队中" || after == "下载中")) ++started;
        else if (status_->text().contains("相同目标文件已有活动任务")) ++duplicateSkipped;
    }
    if (started && duplicateSkipped)
        status_->setText(QString("已开始 %1 个任务；重复目标已跳过 %2 项。").arg(started).arg(duplicateSkipped));
    else if (started)
        status_->setText(QString("已开始 %1 个任务。").arg(started));
    else if (duplicateSkipped)
        status_->setText(QString("重复目标已跳过 %1 项；活动或已完成任务已跳过。").arg(duplicateSkipped));
    else
        status_->setText("没有可开始的任务；活动或已完成任务已跳过。");
    persistTaskHistory();
    startQueuedDownloads();
}
void MainWindow::deleteAllTasks() {
    if (!tasks_->rowCount()) {
        status_->setText("当前没有任务记录。");
        return;
    }
    tasks_->selectAll();
    removeSelectedTasks();
}
void MainWindow::startQueuedDownloads() {
    const int requestBudget = effectiveRequestLimit(QThread::idealThreadCount());
    const int maximumFiles = qMin(concurrency_->value(), requestBudget);
    while (!downloadsPaused_ && activeDownloads_ < maximumFiles && !pendingDownloads_.isEmpty()) {
        const DownloadJob job = pendingDownloads_.dequeue();
        if (job.row < 0 || job.row >= tasks_->rowCount() || tasks_->item(job.row, 3)->text() == "已暂停")
            continue;
        ++activeDownloads_;
        const QString temp = job.destination + ".part";
        if (!QFileInfo::exists(temp)) {
            tasks_->item(job.row, 2)->setText(job.size >= 0 ? "0%" : "—");
            tasks_->item(job.row, 5)->setText(formatTransferProgress(0, job.size));
        }
        tasks_->item(job.row, 3)->setText("下载中");
        tasks_->item(job.row, 6)->setText("—");
        
        tasks_->item(job.row, 8)->setText("—");

        if (!QDir().mkpath(QFileInfo(job.destination).absolutePath())) {
            tasks_->item(job.row, 3)->setText("失败：无法创建保存目录");
            --activeDownloads_;
            persistTaskHistory();
            continue;
        }
        if (job.size > 0) {
            qint64 downloadedBytes = 0;
            QFile chunkStateFile(temp + ".chunks.json");
            if (chunkStateFile.open(QIODevice::ReadOnly)) {
                QJsonParseError parseError;
                const QJsonDocument document = QJsonDocument::fromJson(chunkStateFile.readAll(), &parseError);
                const QJsonObject state = document.object();
                const int savedThreads = state.value("threads").toInt();
                const QJsonArray progress = state.value("progress").toArray();
                const qint64 segmentSize = DownloadResourcePolicy::rangeSegmentSize(job.size, savedThreads);
                bool validState = parseError.error == QJsonParseError::NoError &&
                    state.value("size").toVariant().toLongLong() == job.size &&
                    progress.size() == DownloadResourcePolicy::rangeSegmentCount(job.size, savedThreads);
                for (int i = 0; validState && i < progress.size(); ++i) {
                    const qint64 segmentStart = qint64(i) * segmentSize;
                    const qint64 segmentLength = qMin(segmentSize, job.size - segmentStart);
                    const qint64 received = progress[i].toVariant().toLongLong();
                    if (!progress[i].isDouble() || received < 0 || received > segmentLength) validState = false;
                    else downloadedBytes += received;
                }
                if (!validState) downloadedBytes = 0;
            } else if (!QFileInfo::exists(temp + ".chunks.json") && QFileInfo::exists(temp + ".etag")) {
                downloadedBytes = qMax<qint64>(0, QFileInfo(temp).size());
            }
            QStorageInfo destinationStorage(QFileInfo(job.destination).absolutePath());
            destinationStorage.refresh();
            if (destinationStorage.isValid() && destinationStorage.isReady() &&
                !DownloadResourcePolicy::hasEnoughDiskSpace(destinationStorage.bytesAvailable(), job.size, downloadedBytes)) {
                tasks_->item(job.row, 3)->setText(QString("失败：磁盘空间不足，还需 %1 可用空间")
                    .arg(formatFileSize(DownloadResourcePolicy::remainingDownloadBytes(job.size, downloadedBytes))));
                --activeDownloads_;
                persistTaskHistory();
                continue;
            }
        }
        const qint64 threshold = DownloadResourcePolicy::rangeThresholdBytes();
        const int rangeThreads = effectiveRangeThreadCount(QThread::idealThreadCount(), job.size);
        const bool hasChunkState = QFileInfo::exists(temp + ".chunks.json");
        if (job.size >= threshold && rangeThreads > 1 && !rangeDisabledRows_.contains(job.row) &&
            (!QFileInfo::exists(temp) || hasChunkState)) {
            startRangeDownload(job);
            continue;
        }
        QFile::remove(temp + ".chunks.json");
        const QString etagPath = temp + ".etag";
        auto *file = new QFile(temp, this);
        if (!file->open(QIODevice::ReadWrite)) {
            tasks_->item(job.row, 3)->setText("失败：无法创建临时文件");
            appendAppLogEntry(appLogFilePath(), "download", job.source + " | " +
                              QFileInfo(job.destination).fileName() + " | 失败：无法创建临时文件");
            file->deleteLater();
            --activeDownloads_;
            persistTaskHistory();
            continue;
        }
        qint64 offset = file->size();
        QString savedEtag;
        QFile etagFile(etagPath);
        if (offset > 0 && etagFile.open(QIODevice::ReadOnly))
            savedEtag = QString::fromUtf8(etagFile.readAll()).trimmed();
        const bool resume = offset > 0 && !savedEtag.isEmpty() && (job.size < 0 || offset < job.size);
        if (!resume) {
            file->resize(0);
            offset = 0;
            QFile::remove(etagPath);
        }
        file->seek(offset);

        const auto timer = QSharedPointer<QElapsedTimer>::create();
        const auto previousNetworkBytes = QSharedPointer<qint64>::create(0);
        const auto previousDiskBytes = QSharedPointer<qint64>::create(offset);
        const auto smoothedNetworkSpeed = QSharedPointer<double>::create(0.0);
        const auto smoothedDiskSpeed = QSharedPointer<double>::create(0.0);
        timer->start();
        QNetworkRequest request(job.url);
        configureDownloadRequest(request);
        if (resume) {
            request.setRawHeader("Range", QByteArray("bytes=") + QByteArray::number(offset) + "-");
            request.setRawHeader("If-Range", savedEtag.toUtf8());
        }
        if (job.source == "Civitai") {
            request.setHeader(QNetworkRequest::UserAgentHeader, "AICraft/0.1");
            request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
            request.setRawHeader("Accept", "application/octet-stream");
        }
        const QByteArray authorization = providerAuthorizationHeader(
            job.source, job.url, QUrl(endpoint_->currentData().toString()).host(),
            token_->text(), civitaiKey_->text());
        if (!authorization.isEmpty()) {
            request.setRawHeader("Authorization", authorization);
            request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        }
        else if (job.source == "ModelScope") {
            applyModelScopeToken();
        }

        auto *reply = network_->get(request);
        reply->setReadBufferSize(DownloadResourcePolicy::replyBufferBytes);
        reply->setProperty("diskBytesWritten", offset);
        activeFiles_.insert(reply, file);
        if (downloadsPaused_ || individuallyPausedRows_.contains(job.row)) reply->setReadBufferSize(1);
        auto responseOffset = QSharedPointer<qint64>::create(offset);
        auto rangeValidated = QSharedPointer<bool>::create(!resume);
        auto discardBody = QSharedPointer<bool>::create(false);
        connect(reply, &QNetworkReply::metaDataChanged, this,
                [this, reply, file, etagPath, job, resume, savedEtag, responseOffset, rangeValidated,
                 discardBody, previousDiskBytes] {
            const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (code == 0 || (code >= 300 && code < 400)) return;
            if (code >= 400) {
                *discardBody = true;
                *rangeValidated = true;
                file->resize(0);
                file->seek(0);
                QFile::remove(etagPath);
                return;
            }
            if (resume && code == 200) {
                file->resize(0);
                file->seek(0);
                *responseOffset = 0;
                *previousDiskBytes = 0;
                reply->setProperty("diskBytesWritten", 0);
                *rangeValidated = true;
                QFile::remove(etagPath);
            } else if (code == 206) {
                const QString contentRange = QString::fromLatin1(reply->rawHeader("Content-Range"));
                static const QRegularExpression rangePattern("^bytes (\\d+)-(\\d+)/(\\d+|\\*)$");
                const auto match = rangePattern.match(contentRange);
                bool rangeOk = match.hasMatch() && match.captured(1).toLongLong() == *responseOffset;
                if (rangeOk && job.size >= 0 && match.captured(3) != QStringLiteral("*") &&
                    match.captured(3).toLongLong() != job.size)
                    rangeOk = false;
                if (!rangeOk) {
                    *discardBody = true;
                    invalidRangeReplies_.insert(reply);
                    reply->abort();
                    return;
                }
                *rangeValidated = true;
                file->seek(*responseOffset);
            } else if (code == 200) {
                *rangeValidated = true;
            } else {
                *discardBody = true;
                reply->abort();
                return;
            }
            const QByteArray etag = reply->rawHeader("ETag");
            if (!etag.isEmpty()) {
                QFile metadata(etagPath);
                if (metadata.open(QIODevice::WriteOnly | QIODevice::Truncate)) metadata.write(etag);
            }
        });
        connect(reply, &QNetworkReply::readyRead, this,
                [this, reply, file, rangeValidated, discardBody, row = job.row] {
            if (individuallyPausedRows_.contains(row) || (downloadsPaused_ && !resumedWhileGloballyPausedRows_.contains(row)) || !*rangeValidated || *discardBody ||
                canceledDownloadReplies_.contains(reply)) return;
            writeReplyData(reply);
        });
        connect(reply, &QNetworkReply::downloadProgress, this,
                [this, reply, row = job.row, timer, expected = job.size, responseOffset,
                 previousNetworkBytes, previousDiskBytes, smoothedNetworkSpeed, smoothedDiskSpeed]
                (qint64 received, qint64 total) {
            const qint64 downloaded = *responseOffset + received;
            const qint64 elapsed = timer->restart();
            const qint64 diskBytes = reply->property("diskBytesWritten").toLongLong();
            const qint64 networkDelta = qMax<qint64>(0, received - *previousNetworkBytes);
            const qint64 diskDelta = qMax<qint64>(0, diskBytes - *previousDiskBytes);
            const double networkSample = elapsed > 0 ? double(networkDelta) * 1000.0 / double(elapsed) : 0.0;
            const double diskSample = elapsed > 0 ? double(diskDelta) * 1000.0 / double(elapsed) : 0.0;
            *smoothedNetworkSpeed = DownloadResourcePolicy::smoothDownloadSpeed(*smoothedNetworkSpeed, networkSample);
            *smoothedDiskSpeed = DownloadResourcePolicy::smoothDownloadSpeed(*smoothedDiskSpeed, diskSample);
            *previousNetworkBytes = received;
            *previousDiskBytes = diskBytes;
            const qint64 totalBytes = total > 0 ? total + *responseOffset : expected;
            queueTaskProgress(row, diskBytes, totalBytes, *smoothedNetworkSpeed, *smoothedDiskSpeed);
        });
        connect(reply, &QNetworkReply::finished, this,
                [this, reply, file, job, temp, etagPath, timer, rangeValidated, discardBody, responseOffset] {
            const bool canceled = canceledDownloadReplies_.remove(reply) > 0;
            const bool invalidRange = invalidRangeReplies_.remove(reply) > 0;
            const int responseStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (!canceled && !invalidRange && responseStatus >= 300 && responseStatus < 400 &&
                reply->request().attribute(QNetworkRequest::RedirectPolicyAttribute).toInt() == int(QNetworkRequest::ManualRedirectPolicy)) {
                const QUrl location = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
                const QUrl target = reply->url().resolved(location);
                DownloadJob redirected = job;
                const auto redirectDecision = advanceSafeDownloadRedirect(
                    redirected.url, redirected.redirectCount, responseStatus, target);
                const bool rewindSucceeded = file->resize(*responseOffset) && file->flush();
                file->close();
                activeFiles_.remove(reply);
                file->deleteLater();
                reply->deleteLater();
                if (!rewindSucceeded || location.isEmpty() ||
                    redirectDecision != DownloadRedirectDecision::Follow) {
                    QFile::remove(temp);
                    QFile::remove(etagPath);
                    tasks_->item(job.row, 3)->setText(rewindSucceeded
                        ? "失败：下载重定向地址不安全、无效或超过 5 次。"
                        : "失败：无法回退重定向响应数据，临时文件已丢弃。");
                    appendAppLogEntry(appLogFilePath(), "download", job.source + " | " + QFileInfo(job.destination).fileName() + " | 重定向失败");
                    --activeDownloads_;
                    persistTaskHistory();
                    startQueuedDownloads();
                    return;
                }
                pendingDownloads_.prepend(redirected);
                tasks_->item(job.row, 3)->setText("正在跟随安全重定向…");
                --activeDownloads_;
                persistTaskHistory();
                startQueuedDownloads();
                return;
            }
            tasks_->item(job.row, 6)->setText("—");
        
            tasks_->item(job.row, 8)->setText("—");
            if (!canceled && *rangeValidated && !*discardBody) writeReplyData(reply);
            bool writeFailed = writeFailedReplies_.remove(reply) > 0;
            if (!file->flush()) writeFailed = true;
            const qint64 size = file->size();
            file->close();
            const QString contentType = reply->header(QNetworkRequest::ContentTypeHeader).toString().toLower();
            const bool isWebPage = contentType.contains("text/html") || contentType.contains("application/json");
            if (canceled) {
                QFile::remove(temp); QFile::remove(etagPath);
                tasks_->item(job.row, 2)->setText("—");
                tasks_->item(job.row, 3)->setText("已取消");
            } else if (invalidRange) {
                QFile::remove(temp); QFile::remove(etagPath);
                tasks_->item(job.row, 3)->setText("失败：服务器返回的 Content-Range 与请求区间不匹配，临时文件已丢弃。");
            } else if (writeFailed) {
                QFile::remove(temp); QFile::remove(etagPath);
                tasks_->item(job.row, 3)->setText("失败：写入下载文件失败，请检查磁盘空间和目录权限。");
            } else if (reply->error() != QNetworkReply::NoError) {
                const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                if (shouldRetryDownload(reply->error(), httpStatus, automaticRetryCounts_.value(job.row))) {
                    const int attempt = automaticRetryCounts_.value(job.row) + 1;
                    automaticRetryCounts_.insert(job.row, attempt);
                    tasks_->item(job.row, 3)->setText(QString("等待自动重试（%1/3）").arg(attempt));
                    QTimer::singleShot(500 * attempt, this, [this, job] {
                        if (job.row < 0 || job.row >= tasks_->rowCount() || tasks_->item(job.row, 3)->text() == "已取消") return;
                        pendingDownloads_.enqueue(job); persistTaskHistory(); startQueuedDownloads();
                    });
                } else {
                    QFile::remove(temp); QFile::remove(etagPath);
                    const QString networkFailure = networkFailureMessage("下载失败", reply->url(),
                                                                           httpStatus, reply->errorString());
                    const QString failure = job.source == "Civitai" && isCivitaiAuthenticationFailure(reply->error(), httpStatus)
                        ? "失败：Civitai 要求认证，请填写有效 API Key 并确认账号有权访问此模型。"
                        : job.source == "ModelScope"
                            ? "失败：" + modelScopeDownloadFailureMessage(httpStatus, networkFailure)
                            : networkFailure;
                    const int retried = automaticRetryCounts_.take(job.row);
                    tasks_->item(job.row, 3)->setText(retried ? QString("失败（已自动重试 %1 次）：%2").arg(retried).arg(failure) : failure);
                }
            } else if (isWebPage) {
                QFile::remove(temp); QFile::remove(etagPath);
                const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                const QString hint = job.source == "Civitai" ? "请检查 Civitai API Key、模型访问权限及镜像下载状态。" : "请检查下载链接和服务器响应。";
                tasks_->item(job.row, 3)->setText(QString("失败：服务器返回网页或 API 数据（HTTP %1，%2），不是模型文件；%3").arg(httpStatus).arg(contentType).arg(hint));
            } else if (job.size >= 0 && size != job.size) {
                QFile::remove(temp); QFile::remove(etagPath);
                tasks_->item(job.row, 3)->setText("失败：文件大小校验不匹配");
            } else {
                verifyAndPlaceFile(job, temp, {etagPath});
            }
            appendAppLogEntry(appLogFilePath(), "download", job.source + " | " + QFileInfo(job.destination).fileName() + " | " + tasks_->item(job.row, 3)->text());
            activeFiles_.remove(reply);
            file->deleteLater();
            reply->deleteLater();
            --activeDownloads_;
            persistTaskHistory();
            startQueuedDownloads();
        });
    }
}
bool MainWindow::writeReplyData(QNetworkReply *reply) {
    if (!activeFiles_.contains(reply)) return false;
    const QByteArray bytes = reply->readAll();
    if (writeAll(*activeFiles_.value(reply), bytes)) {
        if (!bytes.isEmpty())
            reply->setProperty("diskBytesWritten", reply->property("diskBytesWritten").toLongLong() + bytes.size());
        return true;
    }
    writeFailedReplies_.insert(reply);
    reply->abort();
    return false;
}

void MainWindow::startRangeDownload(const DownloadJob &job) {
    QHash<QByteArray, QByteArray> headers;
    if (job.source == "Civitai") {
        headers.insert("User-Agent", "AICraft/0.1");
        headers.insert("Accept", "application/octet-stream");
    }
    const QByteArray authorization = providerAuthorizationHeader(
        job.source, job.url, QUrl(endpoint_->currentData().toString()).host(),
        token_->text(), civitaiKey_->text());
    if (!authorization.isEmpty()) {
        headers.insert("Authorization", authorization);
    } else if (job.source == "ModelScope") {
        applyModelScopeToken();
    }

    const int rangeThreads = effectiveRangeThreadCount(QThread::idealThreadCount(), job.size);
    bool knownHostProfile = false;
    const QString downloadHost = job.url.host().toLower();
    const int hostRequestLimit = savedHostRangeThreadLimit(downloadHost, rangeThreads, &knownHostProfile);
    auto *worker = new RangeDownloader(network_, job.url, job.destination + ".part",
                                       job.size, rangeThreads, headers, this,
                                       hostRequestLimit, knownHostProfile);
    rangeDownloads_.insert(job.row, worker);
    const auto ioTimer = QSharedPointer<QElapsedTimer>::create();
    const auto previousNetworkBytes = QSharedPointer<qint64>::create(0);
    const auto smoothedNetworkSpeed = QSharedPointer<double>::create(0.0);
    const auto throttled = QSharedPointer<bool>::create(false);
    ioTimer->start();
    connect(worker, &RangeDownloader::ioMetrics, this,
        [this, row = job.row, ioTimer, previousNetworkBytes, smoothedNetworkSpeed]
        (qint64 networkReceived, qint64 diskWritten, double diskWriteSpeed) {
        const qint64 elapsed = ioTimer->restart();
        const qint64 delta = qMax<qint64>(0, networkReceived - *previousNetworkBytes);
        const double sampleSpeed = elapsed > 0 ? double(delta) * 1000.0 / double(elapsed) : 0.0;
        *smoothedNetworkSpeed = DownloadResourcePolicy::smoothDownloadSpeed(*smoothedNetworkSpeed, sampleSpeed);
        *previousNetworkBytes = networkReceived;
        const auto job = downloadJobs_.value(row);
        queueTaskProgress(row, diskWritten, job.size, *smoothedNetworkSpeed, diskWriteSpeed);
    });
    connect(worker, &RangeDownloader::throttled, this,
        [this, downloadHost, smoothedNetworkSpeed, throttled]
        (int, int recommendedLimit, const QString &responseHost) {
        *throttled = true;
        const QString normalizedResponseHost = responseHost.trimmed().toLower();
        saveHostRangeProfile(normalizedResponseHost, recommendedLimit, *smoothedNetworkSpeed, true);
        if (normalizedResponseHost != downloadHost)
            saveHostRangeProfile(downloadHost, recommendedLimit, *smoothedNetworkSpeed, true);
    });
    connect(worker, &RangeDownloader::finished, this,
            [this, worker, job, downloadHost, smoothedNetworkSpeed, throttled]
            (bool success, bool unsupported, bool canceled, const QString &error) {
        if (success && !unsupported && !canceled && !*throttled) {
            const QString responseHost = worker->connectionHost().toLower();
            const int observedLimit = worker->maximumObservedActiveRequestCount();
            saveHostRangeProfile(responseHost, observedLimit, *smoothedNetworkSpeed, false);
            if (responseHost != downloadHost)
                saveHostRangeProfile(downloadHost, observedLimit, *smoothedNetworkSpeed, false);
        }
        rangeDownloads_.remove(job.row);
        worker->deleteLater();
        tasks_->item(job.row, 6)->setText("—");
        
        tasks_->item(job.row, 8)->setText("—");
        const QString temp = job.destination + ".part";
        if (unsupported) {
            rangeDisabledRows_.insert(job.row);
            QFile::remove(temp + ".chunks.json");
            tasks_->item(job.row, 2)->setText("排队中");
            tasks_->item(job.row, 3)->setText("服务器不支持分块，改用单连接下载");
            pendingDownloads_.enqueue(job);
        } else if (canceled) {
            QFile::remove(temp);
            QFile::remove(temp + ".chunks.json");
            tasks_->item(job.row, 2)->setText("—");
            tasks_->item(job.row, 3)->setText("已取消");
        } else if (!success) {
            QString failure = error;
            if (job.source == "ModelScope") {
                static const QRegularExpression statusPattern("HTTP (\\d{3})");
                const auto match = statusPattern.match(error);
                if (match.hasMatch())
                    failure = modelScopeDownloadFailureMessage(match.captured(1).toInt(), error);
            }
            tasks_->item(job.row, 3)->setText("失败：" + failure);
        } else if (QFileInfo(temp).size() != job.size) {
            QFile::remove(temp);
            QFile::remove(temp + ".chunks.json");
            tasks_->item(job.row, 3)->setText("失败：分块文件大小校验不匹配");
        } else {
            verifyAndPlaceFile(job, temp, {temp + ".chunks.json"});
        }
        appendAppLogEntry(appLogFilePath(), "download", job.source + " | " +
                          QFileInfo(job.destination).fileName() + " | " + tasks_->item(job.row, 3)->text());
        --activeDownloads_;
        persistTaskHistory();
        startQueuedDownloads();
    });
    worker->setPaused(downloadsPaused_);
    worker->start();
}

void MainWindow::verifyAndPlaceFile(const DownloadJob &job, const QString &temp,
                                   const QStringList &metadataFiles) {
    if (startsWithHtmlDocument(temp)) {
        QFile::remove(temp);
        for (const QString &metadata : metadataFiles) QFile::remove(metadata);
        tasks_->item(job.row, 3)->setText("失败：服务器返回网页内容，不是模型文件");
        return;
    }
    if (job.sha256.isEmpty()) {
        if (!placeDownloadedFile(temp, job.destination, job.overwrite)) {
            QFile::remove(temp);
            for (const QString &metadata : metadataFiles) QFile::remove(metadata);
            tasks_->item(job.row, 3)->setText("失败：目标冲突或放置失败");
        } else {
            for (const QString &metadata : metadataFiles) QFile::remove(metadata);
            automaticRetryCounts_.remove(job.row);
            tasks_->item(job.row, 2)->setText("完成");
            tasks_->item(job.row, 3)->setText("完成");
            tasks_->item(job.row, 5)->setText(formatTransferProgress(job.size, job.size));
            status_->setText(QString("下载完成：%1").arg(QFileInfo(job.destination).fileName()));
            QApplication::alert(this, 5000);
        }
        return;
    }

    tasks_->item(job.row, 2)->setText("校验中");
    tasks_->item(job.row, 3)->setText("校验中");
    auto *watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this,
            [this, watcher, job, temp, metadataFiles] {
        const QString actualHash = watcher->result();
        watcher->deleteLater();
        if (canceledVerificationRows_.remove(job.row) > 0) {
            QFile::remove(temp);
            for (const QString &metadata : metadataFiles) QFile::remove(metadata);
            tasks_->item(job.row, 2)->setText("—");
            tasks_->item(job.row, 3)->setText("已取消");
            appendAppLogEntry(appLogFilePath(), "download", job.source + " | " +
                              QFileInfo(job.destination).fileName() + " | 已取消");
            persistTaskHistory();
            return;
        }
        if (actualHash.isEmpty() || actualHash != job.sha256) {
            tasks_->item(job.row, 2)->setText(formatTransferProgress(QFileInfo(temp).size(), job.size));
            QFile::remove(temp);
            for (const QString &metadata : metadataFiles) QFile::remove(metadata);
            tasks_->item(job.row, 3)->setText(actualHash.isEmpty()
                ? "失败：无法读取下载文件进行 SHA-256 校验"
                : "失败：SHA-256 校验不匹配");
        } else if (!placeDownloadedFile(temp, job.destination, job.overwrite)) {
            tasks_->item(job.row, 2)->setText(formatTransferProgress(QFileInfo(temp).size(), job.size));
            for (const QString &metadata : metadataFiles) QFile::remove(metadata);
            tasks_->item(job.row, 3)->setText("失败：目标冲突或放置失败");
        } else {
            for (const QString &metadata : metadataFiles) QFile::remove(metadata);
            automaticRetryCounts_.remove(job.row);
            tasks_->item(job.row, 2)->setText("完成");
            tasks_->item(job.row, 3)->setText("完成");
            tasks_->item(job.row, 5)->setText(formatTransferProgress(job.size, job.size));
            status_->setText(QString("下载完成：%1（SHA-256 已验证）").arg(QFileInfo(job.destination).fileName()));
            QApplication::alert(this, 5000);
        }
        appendAppLogEntry(appLogFilePath(), "download", job.source + " | " +
                          QFileInfo(job.destination).fileName() + " | " + tasks_->item(job.row, 3)->text());
        persistTaskHistory();
    });
    watcher->setFuture(QtConcurrent::run([temp] { return sha256File(temp); }));
}

void MainWindow::restoreTaskHistory() {
    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
    const int count = settings.beginReadArray("downloadTasks");
    for (int i = 0; i < count; ++i) {
        settings.setArrayIndex(i);
        const QString name = settings.value("name").toString();
        const QString source = settings.value("source").toString();
        const QString jobSource = settings.value("jobSource", source).toString();
        QString progress = settings.value("progress").toString();
        QString state = settings.value("state").toString();
        if (state == "下载中" || state == "校验中" || state == "取消中" || state == "已暂停" || state == "排队中") {
            state = "上次运行中断（未自动恢复）";
            progress = settings.value("transferred").toString();
        }
        const int row = tasks_->rowCount();
        tasks_->insertRow(row);
        tasks_->setItem(row, 0, new TaskTableItem(name));
        tasks_->setItem(row, 1, new TaskTableItem(source));
        tasks_->setItem(row, 2, new TaskTableItem(progress));
        tasks_->setItem(row, 3, new TaskTableItem(state));
        tasks_->setItem(row, 4, new TaskTableItem(settings.value("destination").toString()));
        tasks_->setItem(row, 5, new TaskTableItem(settings.value("transferred").toString()));
        tasks_->setItem(row, 6, new TaskTableItem(settings.value("speed", "—").toString()));
        tasks_->setItem(row, 7, new TaskTableItem(settings.value("addedAt", "—").toString()));
        tasks_->setItem(row, 8, new TaskTableItem("—"));
        const QUrl url(settings.value("url").toString());
        const QString path = settings.value("path").toString();
        const QString destination = settings.value("destination").toString();
        if (url.isValid() && (url.scheme() == "http" || url.scheme() == "https") &&
            isSafeRelativePath(path) && !destination.isEmpty()) {
            DownloadJob job{path, destination, url, settings.value("size", -1).toLongLong(), row,
                            settings.value("overwrite", false).toBool(), jobSource};
            job.repository = settings.value("repository").toString();
            job.revision = settings.value("revision").toString();
            job.sha256 = normalizeSha256(settings.value("sha256").toString());
            downloadJobs_.insert(row, job);
        } else if (state == "下载中" || state == "已暂停" || state == "排队中") {
            tasks_->item(row, 3)->setText("上次运行中断（需重新解析后重试）");
        }
    }
    settings.endArray();
}

void MainWindow::persistTaskHistory() const {
    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
    settings.beginWriteArray("downloadTasks", tasks_->rowCount());
    for (int row = 0; row < tasks_->rowCount(); ++row) {
        settings.setArrayIndex(row);
        settings.setValue("name", tasks_->item(row, 0)->text());
        settings.setValue("source", tasks_->item(row, 1)->text());
        settings.setValue("progress", tasks_->item(row, 2)->text());
        settings.setValue("state", tasks_->item(row, 3)->text());
        settings.setValue("destination", tasks_->item(row, 4)->text());
        settings.setValue("transferred", tasks_->item(row, 5)->text());
        settings.setValue("speed", tasks_->item(row, 6)->text());
        settings.setValue("addedAt", tasks_->item(row, 7)->text());
        if (downloadJobs_.contains(row)) {
            const DownloadJob &job = downloadJobs_[row];
            settings.setValue("jobSource", job.source);
            settings.setValue("path", job.path);
            settings.setValue("repository", job.repository);
            settings.setValue("revision", job.revision);
            settings.setValue("sha256", job.sha256);
            settings.setValue("size", job.size);
            settings.setValue("overwrite", job.overwrite);
            const QUrl url = job.url;
            if (isSafeToPersistDownloadUrl(url))
                settings.setValue("url", url.toString(QUrl::FullyEncoded));
            else
                settings.remove("url");
        } else {
            settings.remove("jobSource");
            settings.remove("url");
            settings.remove("path");
            settings.remove("repository");
            settings.remove("revision");
            settings.remove("sha256");
            settings.remove("size");
            settings.remove("overwrite");
        }
    }
    settings.endArray();
    settings.sync();
}
