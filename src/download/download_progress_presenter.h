#pragma once

#include <QObject>
#include <QHash>

class QTableWidget;
class QTimer;

class DownloadProgressPresenter final : public QObject {
    Q_OBJECT
public:
    explicit DownloadProgressPresenter(QTableWidget *taskTable, QObject *parent = nullptr);

    void queue(int row, qint64 received, qint64 total, double networkBytesPerSecond,
               int activeRequests, int requestBudget);
    void clearPending();
    void stop();
    int pendingCount() const;
    static int refreshInterval(int activeRequests, int requestBudget);

signals:
    void historySaveRequested();

private slots:
    void flush();

private:
    struct Update {
        qint64 received = 0;
        qint64 total = -1;
        double networkBytesPerSecond = 0.0;
    };

    QTableWidget *taskTable_ = nullptr;
    QTimer *refreshTimer_ = nullptr;
    QHash<int, Update> pending_;
};
