#include "range_downloader.h"

#include "network_request.h"
#include "network_error.h"
#include "download_resource_policy.h"
#include "sparse_file.h"

#include <QFileInfo>
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTimer>
#include <QDir>
#include <QDateTime>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>
#include <atomic>
#ifdef Q_OS_WIN
#include <windows.h>
#include <winioctl.h>
#endif

struct RangeFileWriterState {
    explicit RangeFileWriterState(QString filePath)
        : path(std::move(filePath)), file(path) {}
    QString path;
    QFile file;
    bool sparseAttempted = false;
    bool sparseMarked = false;
    bool ioPriorityAttempted = false;
    qint64 unflushedBytes = 0;
    double writeBytesPerSecond = 0.0;
    qint64 lastWriteAtMs = 0;
    std::atomic<double> publishedWriteBytesPerSecond{0.0};
    std::atomic<qint64> publishedLastWriteAtMs{0};
    QElapsedTimer writebackTimer;
};


static QString urlFingerprint(const QUrl &url) {
    const QByteArray encoded = url.toString(QUrl::FullyEncoded).toUtf8();
    return QString::fromLatin1(QCryptographicHash::hash(encoded, QCryptographicHash::Sha256).toHex());
}

RangeDownloader::RangeDownloader(QNetworkAccessManager *network, QUrl url, QString temporaryPath,
                                 qint64 expectedSize, int threadCount,
                                 QHash<QByteArray, QByteArray> headers, QObject *parent,
                                 int maximumActiveRequests, bool startAtMaximum)
    : QObject(parent), network_(network), url_(std::move(url)),
      temporaryPath_(std::move(temporaryPath)), expectedSize_(expectedSize),
      threadCount_(qBound(1, threadCount, 8)),
      activeThreadLimit_(startAtMaximum ? qBound(1, maximumActiveRequests > 0 ? maximumActiveRequests : threadCount_, threadCount_) : 1),
      maximumActiveThreadLimit_(qBound(1, maximumActiveRequests > 0 ? maximumActiveRequests : threadCount_, threadCount_)),
      headers_(std::move(headers)), file_(temporaryPath_) {
    writerState_ = std::make_shared<RangeFileWriterState>(temporaryPath_);
    diskWriterPool_.setMaxThreadCount(1);
    diskWriterPool_.setExpiryTimeout(-1);
    writeWatcher_ = new QFutureWatcher<bool>(this);
    connect(writeWatcher_, &QFutureWatcher<bool>::finished, this, [this] {
        const bool success = writeWatcher_->result();
        if (canceled_) {
            if (writingReply_) {
                QNetworkReply *reply = writingReply_;
                const int index = writingPart_;
                writingReply_ = nullptr;
                writingPart_ = -1;
                writingBytes_.clear();
                if (reply->property("networkFinished").toBool() && active_.contains(reply))
                    finishPart(reply, index);
            }
            finishCanceled();
            return;
        }
        if (finalFlushPending_) {
            finalFlushPending_ = false;
            if (!success) { fail("无法完成临时文件写入。"); return; }
            if (shutdownRequested_) {
                if (file_.isOpen()) file_.close();
                finished_ = true;
                emit shutdownComplete();
            } else {
                if (file_.isOpen()) file_.close();
                finished_ = true;
                QFile::remove(temporaryPath_ + ".chunks.json");
                emit finished(true, false, false, {});
            }
            return;
        }
        finishWrite(success);
    });
    threadRampTimer_ = new QTimer(this);
    threadRampTimer_->setInterval(3000);
    connect(threadRampTimer_, &QTimer::timeout, this, [this] {
        if (activeThreadLimit_ < maximumActiveThreadLimit_) {
            ++activeThreadLimit_;
            pump();
        }
        if (activeThreadLimit_ >= maximumActiveThreadLimit_) threadRampTimer_->stop();
    });
    progressNotifyTimer_ = new QTimer(this);
    progressNotifyTimer_->setSingleShot(true);
    connect(progressNotifyTimer_, &QTimer::timeout, this, [this] {
        progressNotificationPending_ = false;
        reportProgress(true);
    });
    progressWatchdogTimer_ = new QTimer(this);
    progressWatchdogTimer_->setInterval(1000);
    connect(progressWatchdogTimer_, &QTimer::timeout, this, [this] {
        if (finished_) progressWatchdogTimer_->stop();
        else reportProgress(true);
    });
    retryBackoffTimer_ = new QTimer(this);
    retryBackoffTimer_->setSingleShot(true);
    connect(retryBackoffTimer_, &QTimer::timeout, this, [this] {
        retryBackoffActive_ = false;
        if (activeThreadLimit_ < maximumActiveThreadLimit_ && !paused_) threadRampTimer_->start();
        pump();
    });
}

RangeDownloader::~RangeDownloader() {
    if (writeWatcher_ && writeWatcher_->isRunning()) writeWatcher_->waitForFinished();
    if (!finished_) {
        persistState(true);
        for (auto *reply : active_.keys()) {
            disconnect(reply, nullptr, this, nullptr);
            reply->abort();
        }
        if (file_.isOpen()) file_.close();
    }
}

void RangeDownloader::start() {
    if (!network_ || !url_.isValid() || expectedSize_ <= 0) {
        fail("无法启动分块下载：下载地址或文件大小无效。");
        return;
    }
    QFile stateFile(temporaryPath_ + ".chunks.json");
    if (stateFile.open(QIODevice::ReadOnly)) {
        QJsonParseError parseError;
        const QJsonDocument state = QJsonDocument::fromJson(stateFile.readAll(), &parseError);
        const QJsonObject object = state.object();
        const QJsonArray progress = object.value("progress").toArray();
        const qint64 savedFileSize = QFileInfo(temporaryPath_).size();
        bool valid = savedFileSize >= 0 && parseError.error == QJsonParseError::NoError && object.value("size").toVariant().toLongLong() == expectedSize_ &&
            object.value("threads").toInt() == threadCount_ && !object.value("etag").toString().isEmpty() &&
            object.value("urlHash").toString() == urlFingerprint(url_) &&
            progress.size() == DownloadResourcePolicy::rangeSegmentCount(expectedSize_, threadCount_);
        QVector<qint64> restored;
        const qint64 chunkSize = DownloadResourcePolicy::rangeSegmentSize(expectedSize_, threadCount_);
        for (const QJsonValue &value : progress) {
            const qint64 bytes = value.toVariant().toLongLong();
            const qint64 chunkStart = restored.size() * chunkSize;
            const qint64 chunkLength = qMin(chunkSize, expectedSize_ - chunkStart);
            if (!value.isDouble() || bytes < 0 || bytes > chunkLength) valid = false;
            if (bytes > 0 && savedFileSize < chunkStart + bytes) valid = false;
            restored.append(bytes);
        }
        if (valid) {
            savedEtag_ = object.value("etag").toString();
            savedProgress_ = restored;
        } else {
            QFile::remove(temporaryPath_ + ".chunks.json");
        }
    }
    stateTimer_.start();
    progressTimer_.start();
    progressWatchdogTimer_->start();
    const bool canResume = !savedEtag_.isEmpty() && !savedProgress_.isEmpty();
    auto beginParts = [this](bool resume) {
        const QString parent = QFileInfo(temporaryPath_).absolutePath();
        if (!QDir().mkpath(parent)) {
            fail("无法创建分块临时文件所在目录。");
            return;
        }
        const QIODevice::OpenMode mode = QFileInfo::exists(temporaryPath_)
            ? QIODevice::ReadWrite
            : QIODevice::ReadWrite | QIODevice::NewOnly;
        if (!file_.open(mode)) {
            fail("无法创建分块临时文件。");
            return;
        }
        if (!resume) {
            savedEtag_.clear();
            savedProgress_.clear();
            file_.resize(0);
            QFile::remove(temporaryPath_ + ".chunks.json");
        }
        const qint64 chunkSize = (expectedSize_ + threadCount_ - 1) / threadCount_;
        const int segmentCount = DownloadResourcePolicy::rangeSegmentCount(expectedSize_, threadCount_);
        for (int i = 0; i < segmentCount; ++i) {
            const qint64 begin = qint64(i) * chunkSize;
            if (begin >= expectedSize_) break;
            Part part;
            part.start = begin;
            part.end = qMin(expectedSize_ - 1, begin + chunkSize - 1);
            if (resume && i < savedProgress_.size()) {
                const qint64 length = part.end - part.start + 1;
                if (savedProgress_[i] <= length) part.received = savedProgress_[i];
            }
            parts_.append(part);
            if (part.received < part.end - part.start + 1) pending_.enqueue(parts_.size() - 1);
        }
        persistState();
        reportProgress(true);
        if (pending_.isEmpty()) {
            file_.flush();
            file_.close();
            finished_ = true;
            QFile::remove(temporaryPath_ + ".chunks.json");
            emit finished(true, false, false, {});
            return;
        }
        if (activeThreadLimit_ < maximumActiveThreadLimit_ && maximumActiveThreadLimit_ > 1 &&
            pending_.size() + active_.size() > 1)
            threadRampTimer_->start();
        pump();
    };
    if (!canResume) {
        etag_.clear();
        beginParts(false);
        return;
    }
    // Resume directly with If-Range on each missing chunk. A serial 0-0 probe can
    // stall behind CDN negotiation before any useful bytes are requested.
    etag_ = savedEtag_;
    beginParts(true);
}

bool RangeDownloader::validateRange(QNetworkReply *reply, qint64 start, qint64 end) {
    const QString contentType = reply->header(QNetworkRequest::ContentTypeHeader).toString().toLower();
    if (contentType.contains("text/html") || contentType.contains("application/json")) return false;
    if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 206 ||
        QString::fromLatin1(reply->rawHeader("Content-Range")) !=
            QString("bytes %1-%2/%3").arg(start).arg(end).arg(expectedSize_)) return false;
    const QByteArray responseEtag = reply->rawHeader("ETag");
    if (responseEtag.isEmpty() || responseEtag.startsWith("W/")) return false;
    if (etag_.isEmpty()) etag_ = QString::fromLatin1(responseEtag);
    return QString::fromLatin1(responseEtag) == etag_;
}

void RangeDownloader::startPart(int index) {
    Part &part = parts_[index];
    QNetworkRequest request(url_);
    configureDownloadRequest(request);
    request.setRawHeader("Range", QByteArray("bytes=") + QByteArray::number(part.start + part.received) + "-" + QByteArray::number(part.end));
    if (!etag_.isEmpty()) request.setRawHeader("If-Range", etag_.toLatin1());
    for (auto it = headers_.cbegin(); it != headers_.cend(); ++it)
        request.setRawHeader(it.key(), it.value());
    if (headers_.contains("Authorization"))
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    auto *reply = network_->get(request);
    reply->setReadBufferSize(paused_ ? 1 : DownloadResourcePolicy::replyBufferBytes);
    active_.insert(reply, index);
    auto *responseTimer = new QTimer(reply);
    responseTimer->setSingleShot(true);
    connect(responseTimer, &QTimer::timeout, this, [this, reply] {
        if (active_.contains(reply))
            unsupported("分块连接 10 秒内没有响应，已切换为单连接下载。");
    });
    responseTimer->start(10000);
    connect(reply, &QNetworkReply::metaDataChanged, this, [this, reply, index, responseTimer] {
        if (!reply->url().host().isEmpty()) observedHost_ = reply->url().host().toLower();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status >= 300) {
            if (status < 400) return;
            responseTimer->stop();
            return;
        }
        if (status >= 200) responseTimer->stop();
        Part &current = parts_[index];
        if (!validateRange(reply, current.start + current.received, current.end)) {
            reply->setProperty("invalidRange", true);
            reply->abort();
        } else {
            current.validated = true;
        }
    });
    connect(reply, &QNetworkReply::readyRead, this, [this, reply, index] {
        if (!paused_ && active_.contains(reply) && parts_[index].validated) consume(reply, index);
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, index] {
        reply->setProperty("networkFinished", true);
        if (writingReply_) return;
        if (!canceled_ && !reply->property("invalidRange").toBool() && parts_[index].validated) consume(reply, index);
        if (writingReply_ == reply) return;
        finishPart(reply, index);
    });
}

void RangeDownloader::consume(QNetworkReply *reply, int index) {
    if (writingReply_) return;
    const QByteArray bytes = reply->readAll();
    if (bytes.isEmpty()) return;
    Part &part = parts_[index];
    const qint64 remaining = part.end - part.start + 1 - part.received;
    if (bytes.size() > remaining) {
        fail("分块响应数据超过请求的字节区间，已停止写入。");
        return;
    }
    networkReceivedBytes_ += bytes.size();
    writingReply_ = reply;
    writingPart_ = index;
    writingOffset_ = part.start + part.received;
    writingBytes_ = bytes;
    const qint64 offset = writingOffset_;
    const auto writer = writerState_;
    writeWatcher_->setFuture(QtConcurrent::run(&diskWriterPool_, [writer, offset, bytes] {
        QElapsedTimer writeTimer;
        writeTimer.start();
        if (!writer->file.isOpen() && !writer->file.open(QIODevice::ReadWrite)) return false;
        if (!writer->ioPriorityAttempted) {
            lowerFileIoPriority(writer->file);
            writer->ioPriorityAttempted = true;
        }
        if (!writer->sparseAttempted) {
            writer->sparseMarked = markFileSparse(writer->file);
            writer->sparseAttempted = true;
        }
        if (!writer->file.seek(offset) || writer->file.write(bytes) != bytes.size()) return false;
        const qint64 writeElapsed = qMax<qint64>(1, writeTimer.elapsed());
        double writeSpeed = double(bytes.size()) * 1000.0 / double(writeElapsed);
        if (writer->unflushedBytes == 0) writer->writebackTimer.start();
        writer->unflushedBytes += bytes.size();
        const qint64 batchLimit = DownloadResourcePolicy::writebackBatchBytesForSpeed(
            writer->writeBytesPerSecond);
        if (writer->unflushedBytes >= batchLimit) {
            if (!writer->file.flush()) return false;
            const qint64 batchElapsed = qMax<qint64>(1, writer->writebackTimer.elapsed());
            writeSpeed = double(writer->unflushedBytes) * 1000.0 / double(batchElapsed);
            writer->unflushedBytes = 0;
        }
        writer->writeBytesPerSecond = DownloadResourcePolicy::smoothDownloadSpeed(
            writer->writeBytesPerSecond, writeSpeed);
        writer->lastWriteAtMs = QDateTime::currentMSecsSinceEpoch();
        writer->publishedWriteBytesPerSecond.store(writer->writeBytesPerSecond, std::memory_order_relaxed);
        writer->publishedLastWriteAtMs.store(writer->lastWriteAtMs, std::memory_order_relaxed);
        return true;
    }));
}

void RangeDownloader::finishWrite(bool success) {
    QNetworkReply *reply = writingReply_;
    const int index = writingPart_;
    if (!reply || index < 0) return;
    if (!success) { writingReply_ = nullptr; writingPart_ = -1; writingBytes_.clear(); fail("写入分块临时文件失败。"); return; }
    parts_[index].received += writingBytes_.size();
    const qint64 bufferBytes = DownloadResourcePolicy::replyBufferBytesForDiskSpeed(
        writerState_->writeBytesPerSecond);
    for (auto *activeReply : active_.keys()) {
        if (!paused_) activeReply->setReadBufferSize(bufferBytes);
    }
    writingReply_ = nullptr;
    writingPart_ = -1;
    writingBytes_.clear();
    if (shutdownRequested_) {
        if (reply) reply->deleteLater();
        persistState();
        finalFlushPending_ = true;
        const auto writer = writerState_;
        writeWatcher_->setFuture(QtConcurrent::run(&diskWriterPool_, [writer] {
            const bool ok = !writer->file.isOpen() || writer->file.flush();
            writer->file.close();
            return ok;
        }));
        return;
    }
    reportProgress();
    if (stateTimer_.elapsed() >= 10000) { persistState(); stateTimer_.restart(); }
    if (active_.contains(reply)) {
        if (!paused_ && !canceled_ && parts_[index].validated && reply->bytesAvailable() > 0) consume(reply, index);
        if (writingReply_ == reply) return;
        if (reply->property("networkFinished").toBool()) finishPart(reply, index);
    }
    for (auto *waitingReply : active_.keys()) {
        if (waitingReply == reply) continue;
        const int waitingIndex = active_.value(waitingReply);
        if (!paused_ && !canceled_ && parts_[waitingIndex].validated && waitingReply->bytesAvailable() > 0)
            consume(waitingReply, waitingIndex);
        if (writingReply_) break;
        if (waitingReply->property("networkFinished").toBool()) finishPart(waitingReply, waitingIndex);
    }
}

void RangeDownloader::finishPart(QNetworkReply *reply, int index) {
    const int partIndex = active_.take(reply);
    const bool invalidRange = reply->property("invalidRange").toBool();
    if (partIndex < 0) { reply->deleteLater(); pump(); return; }
    const bool success = !canceled_ && !invalidRange && reply->error() == QNetworkReply::NoError &&
        parts_[index].validated && parts_[index].received == parts_[index].end - parts_[index].start + 1;
    if (success) persistState();
    if (success && activeThreadLimit_ < maximumActiveThreadLimit_ && !retryBackoffActive_ && !paused_ &&
        !threadRampTimer_->isActive()) threadRampTimer_->start();
    if (!success && !canceled_) {
        Part &part = parts_[index];
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (!invalidRange && shouldRetryDownload(reply->error(), status, part.retries)) {
            ++part.retries; part.validated = false; pending_.enqueue(index);
            if (status == 429 || status == 503) {
                threadRampTimer_->stop();
                maximumActiveThreadLimit_ = DownloadResourcePolicy::nextHostRangeThreadLimit(
                    activeThreadLimit_, maximumActiveThreadLimit_, true);
                activeThreadLimit_ = qMin(activeThreadLimit_, maximumActiveThreadLimit_);
                emit throttled(status, maximumActiveThreadLimit_, reply->url().host().toLower());
                const int delayMs = qMin(8000, 1000 * (1 << qMin(part.retries - 1, 3)));
                retryBackoffActive_ = true;
                retryBackoffTimer_->start(delayMs);
            }
        } else {
            const QString reason = invalidRange ? "Range 分块响应与请求区间或 ETag 不匹配。" : QString("分块下载失败：%1").arg(reply->errorString());
            reply->deleteLater();
            if (invalidRange || status == 200) unsupported("服务器未能保持 Range 响应一致，回退到单连接下载。");
            else fail(reason);
            return;
        }
    }
    reply->deleteLater(); reportProgress(true);
    if (canceled_ && active_.isEmpty()) { finishCanceled(); return; }
    if (!canceled_ && pending_.isEmpty() && active_.isEmpty()) {
        threadRampTimer_->stop();
        finalFlushPending_ = true;
        const auto writer = writerState_;
        writeWatcher_->setFuture(QtConcurrent::run(&diskWriterPool_, [writer] {
            const bool ok = !writer->file.isOpen() || writer->file.flush();
            writer->file.close();
            return ok;
        }));
        return;
    }
    pump();
}

void RangeDownloader::reportProgress(bool force) {
    const qint64 received = receivedBytes();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 lastWriteAt = writerState_->publishedLastWriteAtMs.load(std::memory_order_relaxed);
    const double diskSpeed = now - lastWriteAt <= 1500
        ? writerState_->publishedWriteBytesPerSecond.load(std::memory_order_relaxed) : 0.0;
    emit ioMetrics(networkReceivedBytes_, received, diskSpeed);
    if (!force && progressTimer_.elapsed() < 500) {
        if (!progressNotificationPending_) {
            progressNotificationPending_ = true;
            progressNotifyTimer_->start(qMax(1, 500 - int(progressTimer_.elapsed())));
        }
        return;
    }
    if (!force && received == lastReportedBytes_) return;
    if (force) {
        progressNotifyTimer_->stop();
        progressNotificationPending_ = false;
    }
    lastReportedBytes_ = received;
    progressTimer_.restart();
    emit progress(received, expectedSize_);
}

void RangeDownloader::pump() {
    if (canceled_ || finished_ || paused_ || retryBackoffActive_) return;
    while (active_.size() < activeThreadLimit_ && !pending_.isEmpty()) {
        startPart(pending_.dequeue());
        maximumObservedActiveRequestCount_ = qMax(maximumObservedActiveRequestCount_, active_.size());
    }
}

qint64 RangeDownloader::receivedBytes() const {
    qint64 total = 0;
    for (const Part &part : parts_) total += part.received;
    return total;
}

void RangeDownloader::setPaused(bool paused) {
    paused_ = paused;
    if (paused_) threadRampTimer_->stop();
    for (auto it = active_.cbegin(); it != active_.cend(); ++it) {
        it.key()->setReadBufferSize(paused ? 1 : DownloadResourcePolicy::replyBufferBytes);
        if (!paused && parts_[it.value()].validated) consume(it.key(), it.value());
    }
    if (paused) { persistState(); reportProgress(true); }
    else {
        if (activeThreadLimit_ < maximumActiveThreadLimit_) threadRampTimer_->start();
        pump();
    }
}

void RangeDownloader::cancel() {
    if (canceled_ || finished_) return;
    canceled_ = true;
    threadRampTimer_->stop();
    pending_.clear();
    for (auto *reply : active_.keys()) reply->abort();
    if (active_.isEmpty()) finishCanceled();
}

void RangeDownloader::shutdown() {
    shutdown(true);
}

void RangeDownloader::shutdown(bool waitForPendingWrite) {
    if (finished_) return;
    threadRampTimer_->stop();
    shutdownRequested_ = true;
    if (!waitForPendingWrite) {
        if (writeWatcher_ && writeWatcher_->isRunning()) {
            const auto replies = active_.keys();
            active_.clear();
            pending_.clear();
            for (auto *reply : replies) {
                disconnect(reply, nullptr, this, nullptr);
                reply->abort();
                if (reply != writingReply_) reply->deleteLater();
            }
            return;
        }
        persistState();
        const auto replies = active_.keys();
        active_.clear();
        pending_.clear();
        for (auto *reply : replies) {
            disconnect(reply, nullptr, this, nullptr);
            reply->abort();
            reply->deleteLater();
        }
        finalFlushPending_ = true;
        const auto writer = writerState_;
        writeWatcher_->setFuture(QtConcurrent::run(&diskWriterPool_, [writer] {
            const bool ok = !writer->file.isOpen() || writer->file.flush();
            writer->file.close();
            return ok;
        }));
        return;
    }
    if (writeWatcher_ && writeWatcher_->isRunning()) {
        writeWatcher_->waitForFinished();
    }
    diskWriterPool_.waitForDone();
    if (writingPart_ >= 0 && writeWatcher_->result()) parts_[writingPart_].received += writingBytes_.size();
    writingReply_ = nullptr;
    writingPart_ = -1;
    writingBytes_.clear();
    persistState(true);
    if (writerState_->file.isOpen()) { writerState_->file.flush(); writerState_->file.close(); }
    finished_ = true;
    pending_.clear();
    const auto replies = active_.keys();
    active_.clear();
    for (auto *reply : replies) {
        disconnect(reply, nullptr, this, nullptr);
        reply->abort();
    }
    if (file_.isOpen()) file_.close();
    emit shutdownComplete();
}

void RangeDownloader::finishCanceled() {
    if (finished_ || !active_.isEmpty()) return;
    threadRampTimer_->stop();
    if (file_.isOpen()) file_.close();
    if (writeWatcher_ && writeWatcher_->isRunning()) {
        return;
    }
    if (writerState_->file.isOpen()) {
        const auto writer = writerState_;
        writeWatcher_->setFuture(QtConcurrent::run(&diskWriterPool_, [writer] {
            const bool flushed = !writer->file.isOpen() || writer->file.flush();
            if (writer->file.isOpen()) writer->file.close();
            return flushed;
        }));
        return;
    }
    writingReply_ = nullptr;
    writingPart_ = -1;
    writingOffset_ = 0;
    writingBytes_.clear();
    finished_ = true;
    QFile::remove(temporaryPath_ + ".chunks.json");
    QFile::remove(temporaryPath_);
    emit finished(false, false, true, "下载已取消。");
}

void RangeDownloader::fail(const QString &message) {
    if (finished_) return;
    finished_ = true;
    threadRampTimer_->stop();
    pending_.clear();
    const auto replies = active_.keys();
    active_.clear();
    for (auto *reply : replies) { reply->abort(); reply->deleteLater(); }
    persistState(true);
    if (file_.isOpen()) file_.close();
    emit finished(false, false, false, message);
}

void RangeDownloader::unsupported(const QString &message) {
    if (finished_) return;
    finished_ = true;
    threadRampTimer_->stop();
    pending_.clear();
    const auto replies = active_.keys();
    active_.clear();
    for (auto *reply : replies) { reply->abort(); reply->deleteLater(); }
    if (file_.isOpen()) file_.close();
    QFile::remove(temporaryPath_ + ".chunks.json");
    QFile::remove(temporaryPath_);
    emit finished(false, true, false, message);
}

void RangeDownloader::persistState(bool flushData) {
    if (etag_.isEmpty() || parts_.isEmpty()) return;
    if (flushData && file_.isOpen()) file_.flush();
    QJsonArray progress;
    for (const Part &part : parts_) progress.append(double(part.received));
    QJsonObject object;
    object.insert("size", double(expectedSize_));
    object.insert("threads", threadCount_);
    object.insert("etag", etag_);
    object.insert("urlHash", urlFingerprint(url_));
    object.insert("progress", progress);
    QSaveFile stateFile(temporaryPath_ + ".chunks.json");
    if (!stateFile.open(QIODevice::WriteOnly)) return;
    stateFile.write(QJsonDocument(object).toJson(QJsonDocument::Compact));
    stateFile.commit();
}
