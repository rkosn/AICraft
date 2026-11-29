#include "download_task_widgets.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QRegularExpression>
#include <QRubberBand>
#include <QStyle>
#include <QStyleOptionProgressBar>
#include <cmath>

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
