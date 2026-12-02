#pragma once

#include <QWidget>

class QLabel;
class QComboBox;
class QPushButton;
class TaskTableWidget;

class DownloadTaskPage final : public QWidget {
    Q_OBJECT
public:
    explicit DownloadTaskPage(QWidget *parent = nullptr);

    TaskTableWidget *table() const { return table_; }
    QComboBox *statusFilter() const { return statusFilter_; }
    QLabel *selectionSummary() const { return selectionSummary_; }
    QPushButton *pauseSelectedButton() const { return pauseSelectedButton_; }
    QPushButton *resumeSelectedButton() const { return resumeSelectedButton_; }
    QPushButton *removeSelectedButton() const { return removeSelectedButton_; }
    QPushButton *startAllButton() const { return startAllButton_; }
    QPushButton *deleteAllButton() const { return deleteAllButton_; }
    QPushButton *clearFinishedButton() const { return clearFinishedButton_; }
    QPushButton *pauseAllButton() const { return pauseAllButton_; }
    QPushButton *cancelAllButton() const { return cancelAllButton_; }

signals:
    void pauseSelectedRequested();
    void resumeSelectedRequested();
    void removeSelectedRequested();
    void startAllRequested();
    void deleteAllRequested();
    void clearFinishedRequested();
    void pauseAllRequested();
    void cancelAllRequested();
    void openTaskLocationRequested(int row);
    void pauseTaskRequested(int row);
    void continueTaskRequested(int row);

private slots:
    void showContextMenu(const QPoint &position);

private:
    TaskTableWidget *table_ = nullptr;
    QComboBox *statusFilter_ = nullptr;
    QLabel *selectionSummary_ = nullptr;
    QPushButton *pauseSelectedButton_ = nullptr;
    QPushButton *resumeSelectedButton_ = nullptr;
    QPushButton *removeSelectedButton_ = nullptr;
    QPushButton *startAllButton_ = nullptr;
    QPushButton *deleteAllButton_ = nullptr;
    QPushButton *clearFinishedButton_ = nullptr;
    QPushButton *pauseAllButton_ = nullptr;
    QPushButton *cancelAllButton_ = nullptr;
};
