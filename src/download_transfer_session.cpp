#include "download_transfer_session.h"

#include "download_file_writer.h"
#include "download_resource_policy.h"
#include "download_response.h"
#include "network_request.h"

#include <QNetworkRequest>
#include <utility>

DownloadTransferSession::DownloadTransferSession(QNetworkAccessManager *network, DownloadJob job,
                                                 QString temporaryPath, QString etagPath,
                                                 QObject *parent)
    : QObject(parent), network_(network), job_(std::move(job)),
      temporaryPath_(std::move(temporaryPath)), etagPath_(std::move(etagPath)) {}

bool DownloadTransferSession::start(const QByteArray &authorizationHeader) {
    if (!network_ || reply_) return false;
    file_ = new QFile(temporaryPath_, this);
    if (!file_->open(QIODevice::ReadWrite)) return false;

    responseOffset_ = file_->size();
    startingOffset_ = responseOffset_;
    QString savedEtag;
    QFile etagFile(etagPath_);
    if (responseOffset_ > 0 && etagFile.open(QIODevice::ReadOnly))
        savedEtag = QString::fromUtf8(etagFile.readAll()).trimmed();
    resume_ = responseOffset_ > 0 && !savedEtag.isEmpty() &&
              (job_.size < 0 || responseOffset_ < job_.size);
    if (!resume_) {
        file_->resize(0);
        responseOffset_ = 0;
        QFile::remove(etagPath_);
    }
    file_->seek(responseOffset_);
    previousDiskBytes_ = responseOffset_;

    QNetworkRequest request(job_.url);
    configureDownloadRequest(request);
    if (resume_) {
        request.setRawHeader("Range", QByteArray("bytes=") + QByteArray::number(responseOffset_) + "-");
        request.setRawHeader("If-Range", savedEtag.toUtf8());
    }
    if (job_.source == "Civitai") {
        request.setHeader(QNetworkRequest::UserAgentHeader, "AICraft/0.1");
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        request.setRawHeader("Accept", "application/octet-stream");
    }
    if (!authorizationHeader.isEmpty()) {
        request.setRawHeader("Authorization", authorizationHeader);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    }

    timer_.start();
    reply_ = network_->get(request);
    reply_->setReadBufferSize(DownloadResourcePolicy::replyBufferBytes);
    reply_->setProperty("diskBytesWritten", responseOffset_);
    rangeValidated_ = !resume_;
    connect(reply_, &QNetworkReply::metaDataChanged, this, [this] {
        const int code = reply_->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto action = classifyDownloadResponse(code, resume_, responseOffset_, job_.size,
            QString::fromLatin1(reply_->rawHeader("Content-Range")));
        if (action == DownloadResponseAction::Ignore) return;
        if (action == DownloadResponseAction::Discard) {
            discardBody_ = true;
            rangeValidated_ = true;
            file_->resize(0);
            file_->seek(0);
            QFile::remove(etagPath_);
            return;
        }
        if (action == DownloadResponseAction::InvalidRange) {
            discardBody_ = true;
            invalidRange_ = true;
            reply_->abort();
            return;
        }
        if (action == DownloadResponseAction::RestartFromBeginning) {
            file_->resize(0);
            file_->seek(0);
            responseOffset_ = 0;
            previousDiskBytes_ = 0;
            reply_->setProperty("diskBytesWritten", 0);
            QFile::remove(etagPath_);
        } else if (code == 206) {
            file_->seek(responseOffset_);
        }
        rangeValidated_ = true;
        const QByteArray etag = reply_->rawHeader("ETag");
        if (!etag.isEmpty()) {
            QFile metadata(etagPath_);
            if (metadata.open(QIODevice::WriteOnly | QIODevice::Truncate)) metadata.write(etag);
        }
    });
    connect(reply_, &QNetworkReply::readyRead, this, &DownloadTransferSession::writeAvailable);
    connect(reply_, &QNetworkReply::downloadProgress, this,
            [this](qint64 received, qint64 total) {
        const qint64 elapsed = timer_.restart();
        const qint64 diskBytes = bytesWritten();
        if (elapsed > 0) {
            networkSpeed_ = DownloadResourcePolicy::smoothDownloadSpeed(networkSpeed_,
                double(qMax<qint64>(0, received - previousNetworkBytes_)) * 1000.0 / elapsed);
            diskSpeed_ = DownloadResourcePolicy::smoothDownloadSpeed(diskSpeed_,
                double(qMax<qint64>(0, diskBytes - previousDiskBytes_)) * 1000.0 / elapsed);
        }
        previousNetworkBytes_ = received;
        previousDiskBytes_ = diskBytes;
        emit progress(job_.row, diskBytes, total > 0 ? total + responseOffset_ : job_.size,
                      networkSpeed_, diskSpeed_);
    });
    connect(reply_, &QNetworkReply::finished, this, &DownloadTransferSession::finish);
    return true;
}

void DownloadTransferSession::setPaused(bool paused) {
    if (!reply_) return;
    flowPaused_ = paused;
    reply_->setReadBufferSize(paused ? 1 : DownloadResourcePolicy::replyBufferBytes);
    if (!paused) writeAvailable();
}

void DownloadTransferSession::cancel(bool preservePartial) {
    if (!reply_) return;
    canceled_ = true;
    preservePartial_ = preservePartial;
    if (!preservePartial_ && file_ && file_->isOpen()) file_->close();
    reply_->abort();
}

void DownloadTransferSession::pauseForResume() {
    if (!reply_) return;
    paused_ = true;
    canceled_ = true;
    preservePartial_ = true;
    if (file_ && file_->isOpen()) file_->close();
    reply_->abort();
}

qint64 DownloadTransferSession::bytesWritten() const {
    return reply_ ? reply_->property("diskBytesWritten").toLongLong() :
                    (file_ ? file_->size() : 0);
}

void DownloadTransferSession::writeAvailable() {
    if (!reply_ || !file_ || canceled_ || flowPaused_ || !rangeValidated_ || discardBody_) return;
    const QByteArray bytes = reply_->readAll();
    qint64 total = bytesWritten();
    if (!writeDownloadBytes(*file_, bytes, total)) {
        writeFailed_ = true;
        reply_->abort();
        return;
    }
    reply_->setProperty("diskBytesWritten", total);
}

void DownloadTransferSession::finish() {
    if (!reply_ || !file_ || finished_) return;
    finished_ = true;
    if (!canceled_ && rangeValidated_ && !discardBody_) writeAvailable();
    if (file_->isOpen()) {
        if (!file_->flush()) writeFailed_ = true;
        file_->close();
    }
    DownloadTransferResult result;
    result.job = job_;
    result.temporaryPath = temporaryPath_;
    result.etagPath = etagPath_;
    result.networkError = reply_->error();
    result.httpStatus = reply_->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    result.errorString = reply_->errorString();
    result.contentType = reply_->header(QNetworkRequest::ContentTypeHeader).toString().toLower();
    result.replyUrl = reply_->url();
    result.redirectTarget = reply_->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
    result.redirectPolicy = reply_->request().attribute(QNetworkRequest::RedirectPolicyAttribute).toInt();
    result.responseOffset = responseOffset_;
    result.canceled = canceled_ || reply_->error() == QNetworkReply::OperationCanceledError;
    result.paused = paused_;
    result.invalidRange = invalidRange_;
    result.writeFailed = writeFailed_;
    if (canceled_ && !preservePartial_) {
        QFile::remove(temporaryPath_);
        QFile::remove(etagPath_);
    }
    emit completed(result);
}
