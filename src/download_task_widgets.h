#pragma once

#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QSettings>
#include <functional>

class TaskProgressDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override;
};

class TaskTableItem final : public QTableWidgetItem {
public:
    using QTableWidgetItem::QTableWidgetItem;
    bool operator<(const QTableWidgetItem &other) const override;
};

class TaskTableWidget final : public QTableWidget {
public:
    using QTableWidget::QTableWidget;
    bool isSelectingBlankArea() const { return selectingBlankArea_; }
    std::function<void()> selectionDragFinished;
    void restoreColumnLayout(QSettings &settings);
    void saveColumnLayout(QSettings &settings) const;
    void applyStatusFilter(const QString &filter, bool darkTheme);
    void showColumnMenu(const QPoint &position, const std::function<void()> &onChanged);

protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    QPoint selectionOrigin_;
    QRubberBand *rubberBand_ = nullptr;
    int lastSelectedFirstRow_ = -1;
    int lastSelectedLastRow_ = -1;
    bool selectingBlankArea_ = false;
};
