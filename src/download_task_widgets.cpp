#include "download_task_widgets.h"

#include <QMouseEvent>
#include <QMenu>
#include <QColor>
#include <QHeaderView>
#include <QPainter>
#include <QPalette>
#include <QRegularExpression>
#include <QRubberBand>
#include <QStyle>
#include <QStyleOptionProgressBar>
#include <cmath>

void TaskTableWidget::restoreColumnLayout(QSettings &settings) {
    auto *header = horizontalHeader();
    const int defaultWidths[] = {330, 105, 78, 150, 0, 145, 125, 145, 105};
    if (settings.value("downloadTable/layoutVersion", 0).toInt() < 4) {
        for (int visual = 0; visual < columnCount(); ++visual)
            settings.remove(QString("downloadTable/visualOrder%1").arg(visual));
        settings.setValue("downloadTable/layoutVersion", 4);
    }
    for (int column = 0; column < columnCount(); ++column) {
        if (column == 4) continue;
        const int width = settings.value(QString("downloadTable/columnWidth%1").arg(column),
                                         defaultWidths[column]).toInt();
        header->resizeSection(column, qBound(48, width, 1600));
        if (settings.contains(QString("downloadTable/columnVisible%1").arg(column)))
            setColumnHidden(column, !settings.value(QString("downloadTable/columnVisible%1").arg(column)).toBool());
    }
    for (int visual = 0; visual < columnCount(); ++visual) {
        const int logical = settings.value(QString("downloadTable/visualOrder%1").arg(visual),
            QVector<int>{0, 6, 8, 2, 5, 3, 1, 7, 4}.value(visual)).toInt();
        if (logical < 0 || logical >= columnCount()) continue;
        const int current = header->visualIndex(logical);
        if (current != visual) header->moveSection(current, visual);
    }
    setColumnHidden(4, true);
}

void TaskTableWidget::saveColumnLayout(QSettings &settings) const {
    for (int column = 0; column < columnCount(); ++column) {
        if (column == 4) continue;
        settings.setValue(QString("downloadTable/columnWidth%1").arg(column), columnWidth(column));
        settings.setValue(QString("downloadTable/columnVisible%1").arg(column), !isColumnHidden(column));
    }
    for (int visual = 0; visual < columnCount(); ++visual)
        settings.setValue(QString("downloadTable/visualOrder%1").arg(visual), horizontalHeader()->logicalIndex(visual));
    settings.setValue("downloadTable/layoutVersion", 4);
}

void TaskTableWidget::applyStatusFilter(const QString &filter, bool darkTheme) {
    for (int row = 0; row < rowCount(); ++row) {
        auto *statusItem = item(row, 3);
        if (!statusItem) continue;
        const QString state = statusItem->text();
        const bool failed = state.startsWith("失败") || state.startsWith("上次运行中断");
        const bool visible = filter == "全部任务" ||
            (filter == "下载中" && (state == "下载中" || state == "校验中")) ||
            (filter == "排队中" && (state == "排队中" || state.startsWith("等待自动重试"))) ||
            (filter == "已暂停" && state == "已暂停") ||
            (filter == "已完成" && state == "完成") ||
            (filter == "失败" && failed) ||
            (filter == "已取消" && state == "已取消");
        setRowHidden(row, !visible);
        QColor background = darkTheme ? QColor("#22323d") : QColor(Qt::white);
        QColor foreground = darkTheme ? QColor("#e7eef0") : QColor("#20323d");
        if (state == "完成") {
            background = darkTheme ? QColor("#1c7a5b") : QColor("#d7eee5");
            foreground = darkTheme ? QColor(Qt::white) : QColor("#174f3b");
        } else if (state == "已暂停" || state == "排队中" || state.startsWith("等待自动重试")) {
            background = darkTheme ? QColor("#aa7419") : QColor("#fff0c2");
            foreground = darkTheme ? QColor(Qt::white) : QColor("#624300");
        } else if (failed || state == "已取消") {
            background = darkTheme ? QColor("#a63a3a") : QColor("#f8d9d9");
            foreground = darkTheme ? QColor(Qt::white) : QColor("#721f1f");
        } else if (state == "下载中" || state == "校验中" || state == "取消中" ||
                   state.startsWith("正在跟随安全重定向") || state.startsWith("服务器不支持分块")) {
            background = darkTheme ? QColor("#137782") : QColor("#d4edf0");
            foreground = darkTheme ? QColor(Qt::white) : QColor("#0e555e");
        }
        statusItem->setBackground(background);
        statusItem->setForeground(foreground);
    }
}

void TaskTableWidget::showColumnMenu(const QPoint &position,
                                    const std::function<void()> &onChanged) {
    QMenu menu(this);
    for (int column : {0, 1, 2, 3, 5, 6, 7, 8}) {
        auto *action = menu.addAction(horizontalHeaderItem(column)->text());
        action->setCheckable(true);
        action->setChecked(!isColumnHidden(column));
        action->setEnabled(column != 0 || isColumnHidden(column));
        connect(action, &QAction::toggled, this, [this, column, onChanged](bool visible) {
            setColumnHidden(column, !visible);
            if (onChanged) onChanged();
        });
    }
    menu.exec(horizontalHeader()->viewport()->mapToGlobal(position));
}

void TaskProgressDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                                 const QModelIndex &index) const {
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
    if (option.state & QStyle::State_Selected)
        progress.palette.setColor(QPalette::Highlight, option.palette.color(QPalette::Highlight));
    option.widget->style()->drawControl(QStyle::CE_ProgressBar, &progress, painter, option.widget);
}

bool TaskTableItem::operator<(const QTableWidgetItem &other) const {
    const int itemColumn = column();
    const QString left = text();
    const QString right = other.text();
    if (itemColumn == 2) {
        static const QRegularExpression percent("^(\\d{1,3})%");
        const auto leftMatch = percent.match(left), rightMatch = percent.match(right);
        const int leftValue = leftMatch.hasMatch() ? leftMatch.captured(1).toInt() : -1;
        const int rightValue = rightMatch.hasMatch() ? rightMatch.captured(1).toInt() : -1;
        return leftValue == rightValue ? QString::localeAwareCompare(left, right) < 0 : leftValue < rightValue;
    }
    if (itemColumn == 5 || itemColumn == 6) {
        static const QRegularExpression amount("^([0-9]+(?:\\.[0-9]+)?)\\s*(B|KB|MB|GB)(?:/s)?",
                                               QRegularExpression::CaseInsensitiveOption);
        auto bytes = [](const QString &value) {
            const auto match = amount.match(value);
            if (!match.hasMatch()) return -1.0;
            const double number = match.captured(1).toDouble();
            const QString unit = match.captured(2).toUpper();
            const int power = unit == "GB" ? 3 : unit == "MB" ? 2 : unit == "KB" ? 1 : 0;
            return number * std::pow(1024.0, power);
        };
        const double leftValue = bytes(left), rightValue = bytes(right);
        if (leftValue >= 0 && rightValue >= 0 && leftValue != rightValue)
            return leftValue < rightValue;
    }
    if (itemColumn == 8) {
        auto seconds = [](const QString &value) {
            static const QRegularExpression parts("(?:(\\d+)天)?(?:(\\d+)小时)?(?:(\\d+)分)?(?:(\\d+)秒)?");
            const auto match = parts.match(value);
            if (!match.hasMatch()) return qint64(-1);
            return match.captured(1).toLongLong() * 86400 + match.captured(2).toLongLong() * 3600 +
                   match.captured(3).toLongLong() * 60 + match.captured(4).toLongLong();
        };
        const qint64 leftValue = seconds(left), rightValue = seconds(right);
        if (leftValue >= 0 && rightValue >= 0 && leftValue != rightValue)
            return leftValue < rightValue;
    }
    return QString::localeAwareCompare(left, right) < 0;
}

void TaskTableWidget::mousePressEvent(QMouseEvent *event) {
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

void TaskTableWidget::mouseMoveEvent(QMouseEvent *event) {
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

void TaskTableWidget::mouseReleaseEvent(QMouseEvent *event) {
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
