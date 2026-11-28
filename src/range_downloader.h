#pragma once

#include <QObject>
#include <QByteArray>
#include <QFile>
#include <QElapsedTimer>
#include <QHash>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QQueue>
#include <QUrl>
#include <QVector>
#include <QThreadPool>
#include <memory>

class QTimer;
struct RangeFileWriterState;
template <typename T> class QFutureWatcher;

class RangeDownloader final : public QObject {
    Q_OBJECT
public:
    RangeDownloader(QNetworkAccessManager *network, QUrl url, QString temporaryPath,
                    qint64 expectedSize, int threadCount,
                    QHash<QByteArray, QByteArray> headers, QObject *parent = nullptr,
                    int maximumActiveRequests = -1, bool startAtMaximum = false);
    void start();
    ~RangeDownloader() override;
    void setPaused(bool paused);
    void cancel();
    void shutdown();
    void shutdown(bool waitForPendingWrite);
    qint64 receivedBytes() const;
    int activeRequestCount() const { return active_.size(); }
    int maximumObservedActiveRequestCount() const { return maximumObservedActiveRequestCount_; }
    QString connectionHost() const { return observedHost_.isEmpty() ? url_.host() : observedHost_; }

signals:
    void progress(qint64 received, qint64 total);
    void ioMetrics(qint64 networkReceived, qint64 diskWritten, double diskWriteBytesPerSecond);
    void throttled(int httpStatus, int recommendedRequestLimit, const QString &host);
    void finished(bool success, bool unsupportedRange, bool canceled, const QString &error);
    void shutdownComplete();

private:
    struct Part {
        qint64 start = 0;
        qint64 end = 0;
        qint64 received = 0;
        int retries = 0;
        bool validated = false;
    };
    void startPart(int index);
    void consume(QNetworkReply *reply, int index);
    void finishPart(QNetworkReply *reply, int index);
    void finishWrite(bool success);
    void reportProgress(bool force = false);
    void pump();
    void fail(const QString &message);
    void unsupported(const QString &message);
    void persistState(bool flushData = false);
    void finishCanceled();
    bool validateRange(QNetworkReply *reply, qint64 start, qint64 end);

    QNetworkAccessManager *network_;
    QUrl url_;
    QString temporaryPath_;
    qint64 expectedSize_;
    int threadCount_;
    int activeThreadLimit_ = 1;
    int maximumActiveThreadLimit_ = 1;
    int maximumObservedActiveRequestCount_ = 0;
    qint64 networkReceivedBytes_ = 0;
    QString observedHost_;
    QTimer *threadRampTimer_ = nullptr;
    QHash<QByteArray, QByteArray> headers_;
    QFile file_;
    QFutureWatcher<bool> *writeWatcher_ = nullptr;
    QThreadPool diskWriterPool_;
    std::shared_ptr<RangeFileWriterState> writerState_;
    QNetworkReply *writingReply_ = nullptr;
    int writingPart_ = -1;
    qint64 writingOffset_ = 0;
    QByteArray writingBytes_;
    QHash<QNetworkReply*, int> active_;
    QVector<Part> parts_;
    QQueue<int> pending_;
    QString etag_;
    QString savedEtag_;
    QVector<qint64> savedProgress_;
    QElapsedTimer stateTimer_;
    QElapsedTimer progressTimer_;
    QTimer *progressNotifyTimer_ = nullptr;
    QTimer *progressWatchdogTimer_ = nullptr;
    QTimer *retryBackoffTimer_ = nullptr;
    qint64 lastReportedBytes_ = -1;
    bool progressNotificationPending_ = false;
    bool paused_ = false;
    bool canceled_ = false;
    bool finished_ = false;
    bool shutdownRequested_ = false;
    bool finalFlushPending_ = false;
    bool retryBackoffActive_ = false;
};
