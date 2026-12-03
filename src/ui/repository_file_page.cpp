#include "repository_file_page.h"

#include <QApplication>
#include <QAction>
#include <QCryptographicHash>
#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QFileInfo>
#include <QPainter>
#include <QMenu>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QStyle>
#include <QStyleOptionButton>
#include <QTableWidget>
#include <QItemSelectionModel>
#include <QColor>
#include <QVBoxLayout>
#include <QMouseEvent>
#include <algorithm>
#include <functional>

namespace {
class FileSelectionHeader final : public QHeaderView {
public:
    explicit FileSelectionHeader(QWidget *parent = nullptr) : QHeaderView(Qt::Horizontal, parent) {
        setObjectName("fileSelectAllHeader");
    }
    void setCheckState(Qt::CheckState state) { checkState_ = state; viewport()->update(); }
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
}

RepositoryFilePage::RepositoryFilePage(QWidget *parent) : QWidget(parent) {
    setObjectName("repositoryFilePage");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(12);

    search_ = new QLineEdit(this);
    search_->setObjectName("fileSearch");
    search_->setPlaceholderText("搜索当前文件夹");
    auto *all = new QPushButton("全选", this);
    all->setObjectName("selectAllFiles");
    auto *none = new QPushButton("清除选择", this);
    none->setObjectName("clearFileSelection");
    auto *download = new QPushButton("下载所选文件", this);
    download->setProperty("primaryAction", true);
    download->setObjectName("downloadSelectedFiles");
    auto *toolbar = new QWidget(this);
    toolbar->setObjectName("fileSelectionToolbar");
    auto *toolbarLayout = new QHBoxLayout(toolbar);
    toolbarLayout->setContentsMargins(0, 0, 0, 0);
    toolbarLayout->addWidget(search_, 1);
    toolbarLayout->addWidget(all);
    toolbarLayout->addWidget(none);
    toolbarLayout->addWidget(download);
    layout->addWidget(toolbar);

    version_ = new QComboBox(this);
    version_->setObjectName("civitaiVersion");
    version_->addItem("全部版本");
    version_->hide();
    layout->addWidget(version_);

    auto *folderBar = new QWidget(this);
    folderBar->setObjectName("repositoryFolderBar");
    auto *folderLayout = new QHBoxLayout(folderBar);
    folderLayout->setContentsMargins(0, 0, 0, 0);
    folderPath_ = new QLabel("仓库根目录", folderBar);
    folderPath_->setObjectName("repositoryFolderPath");
    auto *parentFolder = new QPushButton("上一级", folderBar);
    parentFolder->setObjectName("parentRepositoryFolder");
    folderLayout->addWidget(folderPath_, 1);
    folderLayout->addWidget(parentFolder);
    layout->addWidget(folderBar);

    table_ = new FileListTable(0, 4, this);
    table_->setObjectName("fileTable");
    table_->setHorizontalHeader(new FileSelectionHeader(table_));
    table_->setHorizontalHeaderLabels({"", "名称", "大小", "类型"});
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    table_->horizontalHeader()->resizeSection(0, 54);
    for (int column = 1; column < 4; ++column)
        table_->horizontalHeader()->setSectionResizeMode(column, QHeaderView::Interactive);
    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
    const int defaults[] = {54, 420, 120, 160};
    for (int column = 1; column < 4; ++column)
        table_->horizontalHeader()->resizeSection(column,
            qBound(48, settings.value(QString("modelAnalysis/columnWidth%1").arg(column),
                                      defaults[column]).toInt(), 2400));
    table_->horizontalHeader()->setSectionsClickable(true);
    table_->horizontalHeader()->setMinimumSectionSize(48);
    table_->setIconSize(QSize(20, 20));
    table_->verticalHeader()->hide();
    table_->verticalHeader()->setDefaultSectionSize(42);
    table_->setAlternatingRowColors(true);
    table_->setShowGrid(false);
    table_->setMouseTracking(true);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::NoSelection);
    table_->setContextMenuPolicy(Qt::CustomContextMenu);

    auto *results = new QWidget(this);
    results->setObjectName("fileResultsContainer");
    auto *resultsLayout = new QGridLayout(results);
    resultsLayout->setContentsMargins(0, 0, 0, 0);
    resultsLayout->addWidget(table_, 0, 0);
    emptyState_ = new QLabel("解析链接后，文件清单会显示在这里。", results);
    emptyState_->setObjectName("fileEmptyState");
    emptyState_->setAlignment(Qt::AlignCenter);
    emptyState_->setAttribute(Qt::WA_TransparentForMouseEvents);
    resultsLayout->addWidget(emptyState_, 0, 0, Qt::AlignCenter);
    layout->addWidget(results, 1);

    auto *footer = new QHBoxLayout;
    selectionSummary_ = new QLabel("已选 0 个文件", this);
    selectionSummary_->setObjectName("selectionSummary");
    footer->addWidget(selectionSummary_);
    footer->addStretch();
    footer->addWidget(new QLabel("确认后才会开始写入文件", this));
    layout->addLayout(footer);

    connect(search_, &QLineEdit::textChanged, this, &RepositoryFilePage::filterFiles);
    connect(all, &QPushButton::clicked, this, &RepositoryFilePage::selectAllFiles);
    connect(download, &QPushButton::clicked, this, &RepositoryFilePage::downloadRequested);
    connect(none, &QPushButton::clicked, this, [this] {
        listing_.selectedIndexes.clear();
        for (int row = 0; row < table_->rowCount(); ++row)
            if (auto *check = qobject_cast<QCheckBox*>(table_->cellWidget(row, 0))) check->setChecked(false);
        emit selectionChanged(listing_.selectedIndexes);
        updateSelectionSummary();
    });
    connect(parentFolder, &QPushButton::clicked, this, [this] {
        const int separator = listing_.currentDirectory.lastIndexOf('/');
        navigateTo(separator < 0 ? QString() : listing_.currentDirectory.left(separator));
    });
    connect(version_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
        listing_.selectedIndexes.clear();
        navigateTo(version_->currentText() == "全部版本" ? QString() : version_->currentText());
        emit selectionChanged(listing_.selectedIndexes);
    });
    connect(table_, &QTableWidget::customContextMenuRequested,
            this, &RepositoryFilePage::showContextMenu);
    connect(table_, &QTableWidget::cellClicked, this, [this](int row, int column) {
        Q_UNUSED(column);
        auto *name = table_->item(row, 1);
        if (!name) return;
        const QVariant directory = name->data(Qt::UserRole + 2);
        if (directory.isValid()) {
            navigateTo(directory.toString());
            return;
        }
        if (auto *check = qobject_cast<QCheckBox*>(table_->cellWidget(row, 0)))
            check->setChecked(!check->isChecked());
    });
    if (auto *header = static_cast<FileSelectionHeader*>(table_->horizontalHeader()))
        header->toggleRequested = [this] {
            if (listing_.source == "ModelScope" && !listing_.complete) {
                emit selectAllRejected();
                return;
            }
            const bool select = headerState() != Qt::Checked;
            for (int row = 0; row < table_->rowCount(); ++row)
                if (auto *check = qobject_cast<QCheckBox*>(table_->cellWidget(row, 0)))
                    check->setChecked(select);
        };
    static_cast<FileListTable*>(table_)->hoverChanged = [this](int oldRow, int newRow) {
        for (const int row : {oldRow, newRow}) {
            if (row < 0 || row >= table_->rowCount()) continue;
            const QBrush background = row == newRow
                ? QBrush(listing_.darkTheme ? QColor("#52788a") : QColor("#9fc6d0")) : QBrush();
            for (int column = 0; column < table_->columnCount(); ++column)
                if (auto *item = table_->item(row, column)) item->setBackground(background);
        }
    };
    connect(table_->horizontalHeader(), &QHeaderView::sectionResized, this,
            [this](int section, int, int newSize) {
        if (section < 1 || section > 3) return;
        const auto *header = table_->horizontalHeader();
        int otherWidth = header->sectionSize(0);
        for (int column = 1; column < 4; ++column)
            if (column != section) otherWidth += header->sectionSize(column);
        const int available = qMax(header->minimumSectionSize(), table_->viewport()->width() - otherWidth);
        if (newSize > available) {
            QSignalBlocker blocker(table_->horizontalHeader());
            table_->horizontalHeader()->resizeSection(section, available);
        }
        emit columnsResized();
    });
}

void RepositoryFilePage::setListing(const RepositoryFileListing &listing) {
    QByteArray fingerprint = listing.source.toUtf8() + '\0' + listing.repository.toUtf8() + '\0' +
                             listing.revision.toUtf8();
    for (const auto &file : listing.files)
        fingerprint += '\0' + file.path.toUtf8() + ':' + QByteArray::number(file.size);
    fingerprint = QCryptographicHash::hash(fingerprint, QCryptographicHash::Sha256);
    if (directoryCacheFileCount_ != listing.files.size() || directoryCacheFingerprint_ != fingerprint) {
        directoryCache_.clear();
        directoryCacheFileCount_ = listing.files.size();
        directoryCacheFingerprint_ = fingerprint;
    }
    listing_ = listing;
    setSelectAllEnabled(listing.complete);
    render();
}

void RepositoryFilePage::setSelectAllEnabled(bool enabled) {
    if (auto *button = findChild<QPushButton*>("selectAllFiles")) button->setEnabled(enabled);
}

void RepositoryFilePage::setDarkTheme(bool darkTheme) {
    listing_.darkTheme = darkTheme;
    const int hoveredRow = table_->property("hoveredRow").toInt();
    if (hoveredRow < 0 || hoveredRow >= table_->rowCount()) return;
    const QBrush hover = darkTheme ? QBrush(QColor("#52788a")) : QBrush(QColor("#9fc6d0"));
    for (int column = 0; column < table_->columnCount(); ++column)
        if (auto *item = table_->item(hoveredRow, column)) item->setBackground(hover);
}

void RepositoryFilePage::clearDirectoryCache() {
    directoryCache_.clear();
    directoryCacheFileCount_ = -1;
    directoryCacheFingerprint_.clear();
}

void RepositoryFilePage::setVersions(const QStringList &versions) {
    version_->blockSignals(true);
    version_->clear();
    version_->addItem("全部版本");
    for (const QString &version : versions) version_->addItem(version);
    version_->setCurrentIndex(0);
    version_->blockSignals(false);
    version_->setVisible(versions.size() > 1);
}

void RepositoryFilePage::navigateTo(const QString &directory) {
    listing_.currentDirectory = directory;
    render();
    emit directoryChanged(directory);
}

void RepositoryFilePage::setSelected(int fileIndex, bool selected) {
    if (selected) listing_.selectedIndexes.insert(fileIndex);
    else listing_.selectedIndexes.remove(fileIndex);
    emit selectionChanged(listing_.selectedIndexes);
    updateSelectionSummary();
}

void RepositoryFilePage::showContextMenu(const QPoint &position) {
    const int row = table_->rowAt(position.y());
    if (row < 0) return;
    auto *name = table_->item(row, 1);
    if (!name || name->data(Qt::UserRole + 2).isValid()) return;
    const int fileIndex = name->data(Qt::UserRole + 1).toInt();
    if (fileIndex < 0 || fileIndex >= listing_.files.size()) return;

    QMenu menu(this);
    menu.setObjectName("repositoryFileContextMenu");
    auto *downloadFile = menu.addAction("下载此文件");
    downloadFile->setObjectName("downloadModelFileAction");
    auto *openAddress = menu.addAction("打开文件地址");
    openAddress->setObjectName("openModelFileAddressAction");
    connect(downloadFile, &QAction::triggered, this, [this, fileIndex] {
        if (!listing_.selectedIndexes.contains(fileIndex)) {
            listing_.selectedIndexes.clear();
            for (int currentRow = 0; currentRow < table_->rowCount(); ++currentRow) {
                auto *item = table_->item(currentRow, 1);
                if (auto *check = qobject_cast<QCheckBox*>(table_->cellWidget(currentRow, 0)))
                    check->setChecked(item && item->data(Qt::UserRole + 1).toInt() == fileIndex);
            }
        }
        emit downloadRequested();
    });
    connect(openAddress, &QAction::triggered, this, [this, fileIndex] {
        const auto &file = listing_.files[fileIndex];
        QUrl address(listing_.source == "ModelScope"
                         ? "https://www.modelscope.cn" : listing_.huggingFaceEndpoint);
        if (listing_.source == "ModelScope")
            address.setPath(QString("/models/%1/file/view/%2/%3")
                                .arg(listing_.repository, listing_.revision, file.path));
        else if (listing_.source == "Hugging Face")
            address.setPath(QString("/%1/blob/%2/%3")
                                .arg(listing_.repository, listing_.revision, file.path));
        else
            address = file.downloadUrl;
        emit openFileAddressRequested(address);
    });
    menu.exec(table_->viewport()->mapToGlobal(position));
}

void RepositoryFilePage::selectAllFiles() {
    if (listing_.source == "ModelScope" && !listing_.complete) {
        emit selectAllRejected();
        return;
    }
    for (int row = 0; row < table_->rowCount(); ++row)
        if (auto *check = qobject_cast<QCheckBox*>(table_->cellWidget(row, 0))) check->setChecked(true);
}

void RepositoryFilePage::render() {
    static constexpr int fileIndexRole = Qt::UserRole + 1;
    static constexpr int directoryRole = Qt::UserRole + 2;
    const QIcon folderIcon = QApplication::style()->standardIcon(QStyle::SP_DirIcon);
    const QIcon fileIcon = QApplication::style()->standardIcon(QStyle::SP_FileIcon);
    QStringList directories;
    QVector<int> directFiles;
    const auto cached = directoryCache_.constFind(listing_.currentDirectory);
    if (cached != directoryCache_.cend()) {
        directories = cached->first;
        directFiles = cached->second;
    } else {
        QSet<QString> directorySet;
        const QString prefix = listing_.currentDirectory.isEmpty()
            ? QString() : listing_.currentDirectory + '/';
        for (int index = 0; index < listing_.files.size(); ++index) {
            const QString path = listing_.files[index].path;
            if (!path.startsWith(prefix)) continue;
            const QString remainder = path.mid(prefix.size());
            const int slash = remainder.indexOf('/');
            if (slash >= 0) directorySet.insert(prefix + remainder.left(slash));
            else directFiles.append(index);
        }
        directories = directorySet.values();
        std::sort(directories.begin(), directories.end(), [](const QString &left, const QString &right) {
            return QString::compare(left, right, Qt::CaseInsensitive) < 0;
        });
        directoryCache_.insert(listing_.currentDirectory, qMakePair(directories, directFiles));
    }
    table_->clearContents();
    const int rowCount = directories.size() + directFiles.size() +
                         (listing_.currentDirectory.isEmpty() ? 0 : 1);
    table_->setRowCount(rowCount);
    for (int row = 0; row < rowCount; ++row)
        for (int column = 0; column < table_->columnCount(); ++column)
            table_->setItem(row, column, new QTableWidgetItem);
    QString location = listing_.repository.isEmpty() ? QString("文件") : listing_.repository;
    if (!listing_.currentDirectory.isEmpty()) location += '/' + listing_.currentDirectory;
    folderPath_->setText(location);
    if (auto *parent = findChild<QPushButton*>("parentRepositoryFolder"))
        parent->setEnabled(!listing_.currentDirectory.isEmpty());

    int row = 0;
    if (!listing_.currentDirectory.isEmpty()) {
        auto *name = new QTableWidgetItem("..");
        name->setData(directoryRole, listing_.currentDirectory.section('/', 0, -2));
        name->setIcon(folderIcon);
        table_->setItem(row++, 1, name);
        table_->setItem(row - 1, 3, new QTableWidgetItem("上一级"));
    }
    for (const QString &directory : directories) {
        auto *name = new QTableWidgetItem(directory.section('/', -1));
        name->setData(directoryRole, directory);
        name->setIcon(folderIcon);
        table_->setItem(row, 1, name);
        table_->setItem(row, 3, new QTableWidgetItem("文件夹"));
        ++row;
    }
    for (const int index : directFiles) {
        auto *check = new CenteredFileCheckBox;
        check->setFocusPolicy(Qt::TabFocus);
        check->setAttribute(Qt::WA_TransparentForMouseEvents);
        check->setStyleSheet("QCheckBox{background:transparent}");
        check->setChecked(listing_.selectedIndexes.contains(index));
        connect(check, &QCheckBox::toggled, this, [this, index](bool checked) {
            setSelected(index, checked);
            auto *currentCheck = qobject_cast<QCheckBox*>(sender());
            const auto modelIndex = currentCheck
                ? table_->model()->index(table_->indexAt(currentCheck->pos()).row(), 0) : QModelIndex();
            if (modelIndex.isValid())
                table_->selectionModel()->select(modelIndex,
                    (checked ? QItemSelectionModel::Select : QItemSelectionModel::Deselect) |
                    QItemSelectionModel::Rows);
        });
        table_->setCellWidget(row, 0, check);
        auto *name = new QTableWidgetItem(QFileInfo(listing_.files[index].path).fileName());
        name->setData(fileIndexRole, index);
        name->setIcon(fileIcon);
        table_->setItem(row, 1, name);
        table_->setItem(row, 2, new QTableWidgetItem(formatFileSize(listing_.files[index].size)));
        table_->setItem(row, 3, new QTableWidgetItem(fileTypeForPath(listing_.files[index].path)));
        ++row;
    }
    emit statusMessage(QString("已加载文件清单：%1 个文件（版本 %2）。单击文件夹进入，点击文件行选择文件。")
                           .arg(listing_.files.size()).arg(listing_.revision));
    filterFiles(search_->text());
    updateSelectionSummary();
}

void RepositoryFilePage::filterFiles(const QString &text) {
    int visibleCount = 0;
    for (int row = 0; row < table_->rowCount(); ++row) {
        const auto *item = table_->item(row, 1);
        const QString path = item ? item->text() : QString();
        const bool isDirectory = item && item->data(Qt::UserRole + 2).isValid();
        const bool visible = text.isEmpty() || path.contains(text, Qt::CaseInsensitive) || isDirectory;
        table_->setRowHidden(row, !visible);
        if (visible) ++visibleCount;
    }
    emptyState_->setText(table_->rowCount() == 0
        ? "解析链接后，文件清单会显示在这里。" : "没有匹配的文件，试试其他名称或版本。");
    emptyState_->setVisible(visibleCount == 0);
}

void RepositoryFilePage::updateSelectionSummary() {
    const QVector<int> selected = listing_.selectedIndexes.values().toVector();
    const FileSelectionSummary summary = summarizeFileSelection(listing_.files, selected);
    QString text = QString("已选 %1 个文件").arg(summary.selectedCount);
    if (summary.selectedCount > 0) {
        text += QString(" · 已知大小 %1").arg(formatFileSize(summary.knownBytes));
        if (summary.unknownSizeCount > 0) text += QString(" · %1 个大小未知").arg(summary.unknownSizeCount);
        else text.replace("已知大小", "总大小");
    }
    selectionSummary_->setText(text);
    int visibleFiles = 0;
    int selectedFiles = 0;
    for (int row = 0; row < table_->rowCount(); ++row) {
        if (auto *check = qobject_cast<QCheckBox*>(table_->cellWidget(row, 0))) {
            ++visibleFiles;
            if (check->isChecked()) ++selectedFiles;
        }
    }
    const auto state = selectedFiles == 0 ? Qt::Unchecked
        : (selectedFiles == visibleFiles ? Qt::Checked : Qt::PartiallyChecked);
    if (auto *header = static_cast<FileSelectionHeader*>(table_->horizontalHeader()))
        header->setCheckState(state);
}

Qt::CheckState RepositoryFilePage::headerState() const {
    return static_cast<FileSelectionHeader*>(table_->horizontalHeader())->checkState();
}
