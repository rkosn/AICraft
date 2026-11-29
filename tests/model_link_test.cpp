#include <QtTest>
#include "../src/model_link.h"
#include "../src/hf_tree.h"
#include "../src/mainwindow.h"
#include "../src/modelscope_tree.h"
#include "../src/civitai.h"
#include "../src/network_error.h"
#include "../src/network_request.h"
#include "../src/download_resource_policy.h"
#include "../src/range_downloader.h"
#include "../src/app_settings.h"
#include "../src/app_log.h"
#include "../src/file_integrity.h"
#include "../src/file_io.h"
#include "../src/sparse_file.h"
#include "../src/comfy_dependency_installer.h"
#include "../src/comfy_plugin_utils.h"
#include "../src/download_task_page.h"
#include "../src/download_task_widgets.h"
#include "../src/download_task_history.h"
#include "../src/download_task_controller.h"
#include "../src/download_response.h"
#include "../src/download_file_writer.h"
#include "../src/repository_resolver.h"
#include "../src/download_transfer_session.h"
#include <QLabel>
#include <QApplication>
#include <QCheckBox>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QMessageBox>
#include <QPushButton>
#include <QMenu>
#include <QAction>
#include <QScrollArea>
#include <QStackedWidget>
#include <QComboBox>
#include <QTableWidget>
#include <QImage>
#include <QPainter>
#include <QHeaderView>
#include <QTabBar>
#include <QProgressBar>
#include <QPlainTextEdit>
#include <QStandardPaths>
#include <QStyledItemDelegate>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkCookie>
#include <QNetworkCookieJar>
#include <QNetworkProxyFactory>
#include <QSettings>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QStorageInfo>
#include <QLineEdit>
#include <QSpinBox>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QElapsedTimer>
#include <QThread>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrlQuery>
#include <QCryptographicHash>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
#include <cmath>
#include <cstring>
#include <memory>
#include <string>

struct FakeHttpResponse {
    int status = 200;
    QByteArray body;
    QList<QPair<QByteArray, QByteArray>> headers;
    QNetworkReply::NetworkError error = QNetworkReply::NoError;
    QString errorString;
};

class FakeHttpReply final : public QNetworkReply {
public:
    FakeHttpReply(const QNetworkRequest &request, QNetworkAccessManager::Operation operation,
                  FakeHttpResponse response, QObject *parent)
        : QNetworkReply(parent), body_(std::move(response.body)) {
        setRequest(request);
        setUrl(request.url());
        setOperation(operation);
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, response.status);
        for (const auto &header : response.headers) setRawHeader(header.first, header.second);
        if (response.error != QNetworkReply::NoError) setError(response.error, response.errorString);
        open(QIODevice::ReadOnly | QIODevice::Unbuffered);
        QTimer::singleShot(0, this, [this] {
            setFinished(true);
            emit metaDataChanged();
            if (!body_.isEmpty()) emit readyRead();
            emit finished();
        });
    }

    void abort() override {
        if (isFinished()) return;
        setError(QNetworkReply::OperationCanceledError, QStringLiteral("Canceled"));
        setFinished(true);
        emit finished();
    }
    qint64 bytesAvailable() const override {
        return body_.size() - offset_ + QNetworkReply::bytesAvailable();
    }

protected:
    qint64 readData(char *data, qint64 maximumSize) override {
        if (offset_ >= body_.size()) return -1;
        const qint64 count = qMin(maximumSize, qint64(body_.size()) - offset_);
        std::memcpy(data, body_.constData() + offset_, size_t(count));
        offset_ += count;
        return count;
    }

private:
    QByteArray body_;
    qint64 offset_ = 0;
};

class FakeNetworkAccessManager final : public QNetworkAccessManager {
public:
    QVector<FakeHttpResponse> responses;
    QVector<QNetworkRequest> requests;

protected:
    QNetworkReply *createRequest(Operation operation, const QNetworkRequest &request,
                                 QIODevice *outgoingData = nullptr) override {
        Q_UNUSED(outgoingData);
        requests.append(request);
        const FakeHttpResponse response = responses.isEmpty() ? FakeHttpResponse{} : responses.takeFirst();
        return new FakeHttpReply(request, operation, response, this);
    }
};

class ModelLinkTest : public QObject {
    Q_OBJECT
    QTemporaryDir settingsDirectory_;
private slots:
    void largeRangeTemporaryFilesUseSparseAllocation() {
#ifdef Q_OS_WIN
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QFile file(temporary.filePath("sparse.part"));
        QVERIFY(file.open(QIODevice::ReadWrite));
        QVERIFY(markFileSparse(file));
        constexpr qint64 logicalSize = qint64(4) * 1024 * 1024 * 1024;
        QVERIFY(file.seek(logicalSize - 1));
        QCOMPARE(file.write("x", 1), qint64(1));
        QVERIFY(file.flush());
        QCOMPARE(file.size(), logicalSize);
        file.close();
        DWORD high = 0;
        const std::wstring nativePath = temporary.filePath("sparse.part").toStdWString();
        const DWORD low = GetCompressedFileSizeW(nativePath.c_str(), &high);
        QVERIFY(low != INVALID_FILE_SIZE || GetLastError() == NO_ERROR);
        QVERIFY((quint64(high) << 32 | low) < 16 * 1024 * 1024);
#endif
    }
    void downloadWritebackBatchBoundsBufferedData() {
        QVERIFY(DownloadResourcePolicy::writebackBatchBytes <= 32 * 1024 * 1024);
        QVERIFY(DownloadResourcePolicy::writebackBatchBytes >= DownloadResourcePolicy::replyBufferBytes);
    }
    void largeDownloadRangesAreScheduledAsSmallerSegments() {
        const qint64 fileSize = qint64(94) * 1024 * 1024 * 1024;
        const qint64 segmentSize = DownloadResourcePolicy::rangeSegmentSize(fileSize, 2);
        const int segmentCount = DownloadResourcePolicy::rangeSegmentCount(fileSize, 2);
        QCOMPARE(segmentSize, DownloadResourcePolicy::rangeSegmentBytes);
        QCOMPARE(segmentCount, 94);
        QCOMPARE((fileSize + segmentSize - 1) / segmentSize, qint64(segmentCount));
        QCOMPARE(DownloadResourcePolicy::rangeSegmentSize(16, 2), qint64(8));
        QCOMPARE(DownloadResourcePolicy::rangeSegmentCount(16, 2), 2);
    }
    void diskSpaceCheckAccountsForResumeProgress() {
        QCOMPARE(DownloadResourcePolicy::remainingDownloadBytes(100, 40), qint64(60));
        QCOMPARE(DownloadResourcePolicy::remainingDownloadBytes(100, 120), qint64(0));
        QCOMPARE(DownloadResourcePolicy::remainingDownloadBytes(-1, 0), qint64(-1));
        QVERIFY(DownloadResourcePolicy::hasEnoughDiskSpace(60, 100, 40));
        QVERIFY(!DownloadResourcePolicy::hasEnoughDiskSpace(59, 100, 40));
        QVERIFY(DownloadResourcePolicy::hasEnoughDiskSpace(-1, 100, 40));
    }
    void downloadSpeedSmoothingReducesJitterAndClearsStalls() {
        QCOMPARE(DownloadResourcePolicy::smoothDownloadSpeed(0.0, 1000.0), 1000.0);
        QCOMPARE(DownloadResourcePolicy::smoothDownloadSpeed(1000.0, 2000.0), 1350.0);
        QCOMPARE(DownloadResourcePolicy::smoothDownloadSpeed(1350.0, 0.0), 0.0);
    }
    void initTestCase() {
        QVERIFY(settingsDirectory_.isValid());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsDirectory_.path());
    }
    void cleanup() {
        QSettings nativeSettings("AICraft", "Downloader");
        nativeSettings.remove("downloadTasks");
        nativeSettings.remove("darkTheme");
        nativeSettings.remove("chunkThreads");
        nativeSettings.remove("chunkThresholdMb");
        nativeSettings.remove("globalRequestLimit");
        nativeSettings.remove("downloadTable");
        nativeSettings.remove("fileConcurrency");
        nativeSettings.remove("downloadHostProfiles");
        nativeSettings.remove("downloadDirectory");
        nativeSettings.sync();
        QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
        settings.remove("downloadTasks");
        settings.remove("darkTheme");
        settings.remove("chunkThreads");
        settings.remove("chunkThresholdMb");
        settings.remove("globalRequestLimit");
        settings.remove("downloadTable");
        settings.remove("downloadHostProfiles");
        settings.sync();
    }
    void largeRangeTaskDoesNotPreallocateFileOnUiThread() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString partialPath = temporary.filePath("large.part");
        QNetworkAccessManager network;
        RangeDownloader downloader(&network,
            QUrl(QString("http://127.0.0.1:%1/large.bin").arg(server.serverPort())),
            partialPath, qint64(32) * 1024 * 1024 * 1024, 4, {});
        QElapsedTimer elapsed;
        elapsed.start();
        downloader.start();
        QVERIFY(elapsed.elapsed() < 1000);
        QVERIFY(QFileInfo::exists(partialPath));
        QCOMPARE(QFileInfo(partialPath).size(), qint64(0));
        downloader.shutdown();
    }
    void rangeDownloaderCanShutdownWithoutBlockingUi() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QNetworkAccessManager network;
        RangeDownloader downloader(&network,
            QUrl(QString("http://127.0.0.1:%1/slow.bin").arg(server.serverPort())),
            temporary.filePath("slow.part"), 1024 * 1024 * 1024, 2, {});
        QSignalSpy shutdown(&downloader, &RangeDownloader::shutdownComplete);
        downloader.start();
        QElapsedTimer elapsed;
        elapsed.start();
        downloader.shutdown(false);
        QVERIFY(elapsed.elapsed() < 100);
        QTRY_COMPARE_WITH_TIMEOUT(shutdown.count(), 1, 3000);
    }
    void repositoryName() { auto r=parseModelLink("fishaudio/drama-3"); QVERIFY(r.valid()); QCOMPARE(r.source, QString("Hugging Face")); QCOMPARE(r.kind, QString("repository")); }
    void recognizesPlatforms() { QCOMPARE(parseModelLink("https://modelscope.cn/models/a/b").source, QString("ModelScope")); QCOMPARE(parseModelLink("https://civitai.com/models/1").source, QString("Civitai")); }
    void identifiesCivitaiAuthenticationFailures() { QVERIFY(isCivitaiAuthenticationFailure(QNetworkReply::AuthenticationRequiredError, 401)); QVERIFY(isCivitaiAuthenticationFailure(QNetworkReply::ContentAccessDenied, 403)); QVERIFY(!isCivitaiAuthenticationFailure(QNetworkReply::HostNotFoundError, 0)); }
    void automaticRetryPolicyIsBoundedAndSkipsPermanentErrors() {
        QVERIFY(shouldRetryDownload(QNetworkReply::TemporaryNetworkFailureError, 0, 0));
        QVERIFY(shouldRetryDownload(QNetworkReply::UnknownNetworkError, 503, 2));
        QVERIFY(shouldRetryDownload(QNetworkReply::UnknownNetworkError, 429, 1));
        QVERIFY(shouldRetryDownload(QNetworkReply::RemoteHostClosedError, 206, 0));
        QVERIFY(shouldRetryDownload(QNetworkReply::RemoteHostClosedError, 0, 0));
        QVERIFY(!shouldRetryDownload(QNetworkReply::NoError, 206, 0));
        QVERIFY(!shouldRetryDownload(QNetworkReply::UnknownNetworkError, 401, 0));
        QVERIFY(!shouldRetryDownload(QNetworkReply::UnknownNetworkError, 404, 0));
        QVERIFY(!shouldRetryDownload(QNetworkReply::OperationCanceledError, 0, 0));
        QVERIFY(!shouldRetryDownload(QNetworkReply::UnknownNetworkError, 503, 3));
    }
    void modelScopeTreeRetriesTransientErrorsOnly() {
        QVERIFY(shouldRetryModelScopeTreeRequest(QNetworkReply::TemporaryNetworkFailureError, 0, 0));
        QVERIFY(shouldRetryModelScopeTreeRequest(QNetworkReply::UnknownNetworkError, 429, 2));
        QVERIFY(shouldRetryModelScopeTreeRequest(QNetworkReply::UnknownNetworkError, 503, 1));
        QVERIFY(!shouldRetryModelScopeTreeRequest(QNetworkReply::UnknownNetworkError, 401, 0));
        QVERIFY(!shouldRetryModelScopeTreeRequest(QNetworkReply::UnknownNetworkError, 404, 0));
        QVERIFY(!shouldRetryModelScopeTreeRequest(QNetworkReply::TemporaryNetworkFailureError, 0, 3));
    }
    void appLogAppendsTimestampedSingleLineEntries() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString path = temporary.filePath("logs/aicraft.log");
        QVERIFY(appendAppLogEntry(path, "download", "weights.bin\ncompleted"));
        QVERIFY(appendAppLogEntry(path, "retry", "temporary error"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray log = file.readAll();
        QVERIFY(log.contains("[download] weights.bin completed"));
        QVERIFY(log.contains("[retry] temporary error"));
        QCOMPARE(log.count('\n'), 2);
    }
    void recognizesGenericDirectFileUrl() { const auto link=parseModelLink("https://files.example.org/models/model.safetensors"); QCOMPARE(link.source,QString("直接链接")); QCOMPARE(link.kind,QString("direct")); QCOMPARE(link.fileName,QString("model.safetensors")); }
    void recognizesModelScopeRepositoryPage() { const auto r=parseModelLink("https://www.modelscope.cn/models/owner/repo"); QCOMPARE(r.kind,QString("repository")); QCOMPARE(r.identifier,QString("owner/repo")); }
    void recognizesModelScopeSummaryPage() { const auto r=parseModelLink("https://www.modelscope.cn/models/stepfun-ai/Step-5-Preview/summary"); QVERIFY(r.valid()); QCOMPARE(r.kind,QString("repository")); QCOMPARE(r.identifier,QString("stepfun-ai/Step-5-Preview")); }
    void recognizesModelScopeTreeRevision() { const auto r=parseModelLink("https://www.modelscope.cn/models/owner/model/tree/release-v2");QVERIFY(r.valid());QCOMPARE(r.kind,QString("repository"));QCOMPARE(r.identifier,QString("owner/model"));QCOMPARE(r.revision,QString("release-v2")); }
    void recognizesSingleModelScopeFileView() {
        const auto r=parseModelLink("https://www.modelscope.cn/models/Qwen/Qwen-Image-2.1-Turbo/file/view/master/text_encoder%2Fmodel.safetensors");
        QVERIFY(r.valid());
        QCOMPARE(r.source, QString("ModelScope"));
        QCOMPARE(r.kind, QString("file"));
        QCOMPARE(r.identifier, QString("Qwen/Qwen-Image-2.1-Turbo"));
        QCOMPARE(r.revision, QString("master"));
        QCOMPARE(r.relativePath, QString("text_encoder/model.safetensors"));
        QCOMPARE(r.fileName, QString("model.safetensors"));
    }
    void rejectsUnsafeModelScopeFileViewPath() {
        const auto r=parseModelLink("https://www.modelscope.cn/models/Qwen/model/file/view/master/%2E%2E/escape.safetensors");
        QVERIFY(!r.valid());
    }
    void recognizesHuggingFaceRepositoryPage() { const auto r = parseModelLink("https://huggingface.co/deepseek-ai/DeepSeek-V4.1-Flash-1017/tree/main"); QVERIFY(r.valid()); QCOMPARE(r.kind, QString("repository")); QCOMPARE(r.identifier, QString("deepseek-ai/DeepSeek-V4.1-Flash-1017")); QCOMPARE(r.revision,QString("main")); }
    void preservesHuggingFaceTreeRevision() { const auto r=parseModelLink("https://huggingface.co/owner/model/tree/release-v2/subfolder");QVERIFY(r.valid());QCOMPARE(r.kind,QString("repository"));QCOMPARE(r.revision,QString("release-v2")); }
    void recognizesHuggingFaceRepositoryRootPage() { const auto r=parseModelLink("https://huggingface.co/deepseek-ai/DeepSeek-V4.1-Flash-1017"); QVERIFY(r.valid()); QCOMPARE(r.kind,QString("repository")); QCOMPARE(r.identifier,QString("deepseek-ai/DeepSeek-V4.1-Flash-1017")); }
    void repositoryPlatformCanBeSelectedWithoutChangingFilePageSource() {
        const auto repository=withRepositoryPlatform(parseModelLink("deepseek-ai/DeepSeek-V4.1-Flash-1017"),"ModelScope");
        QCOMPARE(repository.source,QString("ModelScope"));
        QCOMPARE(repository.identifier,QString("deepseek-ai/DeepSeek-V4.1-Flash-1017"));
        const auto file=withRepositoryPlatform(parseModelLink("https://huggingface.co/a/b/blob/main/model.bin"),"ModelScope");
        QCOMPARE(file.source,QString("Hugging Face"));
    }
    void automaticModelScopeFallbackUsesHuggingFaceDefaultRevision() {
        QCOMPARE(repositoryFallbackRevision("master", false), QString("main"));
        QCOMPARE(repositoryFallbackRevision("release-v2", true), QString("release-v2"));
    }
    void recognizesSingleHuggingFaceBlobFile() { const auto r=parseModelLink("https://huggingface.co/deepseek-ai/DeepSeek-V4.1-Flash-1017/blob/main/model-00001-of-00048.safetensors"); QCOMPARE(r.kind,QString("file")); QCOMPARE(r.relativePath,QString("model-00001-of-00048.safetensors")); QCOMPARE(r.fileName,QString("model-00001-of-00048.safetensors")); }
    void recognizesCivitaiModelAndVersionPages() { const auto model=parseModelLink("https://civitai.com/models/12345/example"); QCOMPARE(model.kind,QString("civitai model")); QCOMPARE(model.identifier,QString("12345")); const auto version=parseModelLink("https://civitai.com/models/12345/example?modelVersionId=67890"); QCOMPARE(version.kind,QString("civitai version")); QCOMPARE(version.identifier,QString("12345/67890")); }
    void recognizesCivitaiRedModelVersionPage() { const auto link=parseModelLink("https://civitai.red/models/1224788/prefect-illustrious-xl?modelVersionId=2864868"); QCOMPARE(link.source,QString("Civitai")); QCOMPARE(link.kind,QString("civitai version")); QCOMPARE(link.identifier,QString("1224788/2864868")); QCOMPARE(link.url.host(),QString("civitai.red")); }
    void recognizesCivitaiApiDownloadUrl() { const auto link=parseModelLink("https://civitai.com/api/download/models/2864868?type=Model&format=SafeTensor"); QCOMPARE(link.source,QString("Civitai")); QCOMPARE(link.kind,QString("direct")); QCOMPARE(link.identifier,QString("2864868")); QVERIFY(link.fileName.isEmpty()); }
    void extractsSafeCivitaiDownloadFileName() {
        QCOMPARE(civitaiDownloadFileName("attachment; filename=\"model.safetensors\"", "fallback.bin"), QString("model.safetensors"));
        QCOMPARE(civitaiDownloadFileName("attachment; filename*=UTF-8''%E6%A8%A1%E5%9E%8B.bin", "fallback.bin"), QString::fromUtf8("模型.bin"));
        QCOMPARE(civitaiDownloadFileName("attachment; filename=\"..\\..\\evil.bin\"", "fallback.bin"), QString("evil.bin"));
        QCOMPARE(civitaiDownloadFileName("attachment", "fallback.bin"), QString("fallback.bin"));
    }
    void rejectsEmpty() { QVERIFY(!parseModelLink("  ").valid()); }
    void parsesTreeFilesAndFiltersDirectories() {
        QVector<RemoteFile> files;
        QVERIFY(parseHfTreePage(R"([{"type":"file","path":"sub/model.bin","size":2048},{"type":"directory","path":"sub"},{"type":"file","path":"README.md"}])", files));
        QCOMPARE(files.size(), 2);
        QCOMPARE(files[0].path, QString("sub/model.bin"));
        QCOMPARE(files[0].size, qint64(2048));
        QCOMPARE(files[1].size, qint64(-1));
    }
    void normalizesHuggingFaceFilePathSeparators() {
        QVector<RemoteFile> files;
        QVERIFY(parseHfTreePage(R"([{"type":"file","path":"safe\\nested\\model.bin"}])", files));
        QCOMPARE(files.size(), 1);
        QCOMPARE(files[0].path, QString("safe/nested/model.bin"));
    }
    void parsesHuggingFaceTreeFieldsWithAlternateCasing() {
        QVector<RemoteFile> files;
        QVERIFY(parseHfTreePage(R"([{"Type":"BLOB","Path":"weights/model.safetensors","Size":1234}])",files));
        QCOMPARE(files.size(),1);
        QCOMPARE(files[0].path,QString("weights/model.safetensors"));
        QCOMPARE(files[0].size,qint64(1234));
    }
    void parsesAndNormalizesHuggingFaceSha256() {
        const QByteArray digest = "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD";
        const QByteArray payload = "[{\"type\":\"file\",\"path\":\"model.bin\",\"lfs\":{\"oid\":\"sha256:" + digest + "\"}}]";
        QVector<RemoteFile> files;
        QVERIFY(parseHfTreePage(payload, files));
        QCOMPARE(files.size(), 1);
        QCOMPARE(files[0].sha256, QString::fromLatin1(digest.toLower()));
        QVERIFY(normalizeSha256("sha256:abc").isEmpty());
        QCOMPARE(sha256FromHuggingFaceEtag("\"" + digest + "\""), QString::fromLatin1(digest.toLower()));
        QVERIFY(sha256FromHuggingFaceEtag("0123456789012345678901234567890123456789").isEmpty());
    }
    void hashesFileContentsIncrementally() {
        QTemporaryFile file;
        QVERIFY(file.open());
        QCOMPARE(file.write("abc"), qint64(3));
        file.flush();
        QCOMPARE(sha256File(file.fileName()), QString("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
        QVERIFY(sha256File(file.fileName() + ".missing").isEmpty());
    }
    void detectsIncompleteAndFailedFileWrites() {
        QTemporaryFile file;
        QVERIFY(file.open());
        QVERIFY(writeAll(file, QByteArray("complete payload")));
        QCOMPARE(file.size(), qint64(16));
        file.close();
        QFile readOnlyFile(file.fileName());
        QVERIFY(readOnlyFile.open(QIODevice::ReadOnly));
        QVERIFY(!writeAll(readOnlyFile, QByteArray("cannot write")));
    }
    void replacesDestinationWithoutLosingExistingFileOnFailure() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString destination = directory.filePath("model.bin");
        const QString temporary = directory.filePath("model.bin.part");
        {
            QFile oldFile(destination);
            QVERIFY(oldFile.open(QIODevice::WriteOnly));
            QCOMPARE(oldFile.write("old"), qint64(3));
        }
        QVERIFY(!placeDownloadedFile(directory.filePath("missing.part"), destination, true));
        QFile preserved(destination);
        QVERIFY(preserved.open(QIODevice::ReadOnly));
        QCOMPARE(preserved.readAll(), QByteArray("old"));
        preserved.close();
        {
            QFile newFile(temporary);
            QVERIFY(newFile.open(QIODevice::WriteOnly));
            QCOMPARE(newFile.write("new"), qint64(3));
        }
        QVERIFY(placeDownloadedFile(temporary, destination, true));
        QVERIFY(!QFileInfo::exists(temporary));
        QVERIFY(preserved.open(QIODevice::ReadOnly));
        QCOMPARE(preserved.readAll(), QByteArray("new"));
    }
    void rejectsHtmlPayloadEvenWhenMimeTypeIsUnavailable() {
        QTemporaryFile file;
        QVERIFY(file.open());
        const QByteArray html = "  <!DOCTYPE html><html><body>login</body></html>";
        QCOMPARE(file.write(html), qint64(html.size()));
        file.flush();
        QVERIFY(startsWithHtmlDocument(file.fileName()));
        file.resize(0);
        QVERIFY(file.seek(0));
        QCOMPARE(file.write("\xEF\xBB\xBF<!doctype html><html>"), qint64(24));
        file.flush();
        QVERIFY(startsWithHtmlDocument(file.fileName()));
        file.resize(0);
        QVERIFY(file.seek(0));
        QCOMPARE(file.write(QByteArray::fromHex("3c000102")), qint64(4));
        file.flush();
        QVERIFY(!startsWithHtmlDocument(file.fileName()));
    }
    void parsesLargeHuggingFacePageWithoutInvalidatingEntries() {
        QByteArray payload("[");
        for (int i = 0; i < 4096; ++i) {
            if (i) payload += ',';
            payload += "{\"type\":\"file\",\"path\":\"part/" + QByteArray::number(i) + ".safetensors\",\"size\":128}";
        }
        payload += ']';
        QVector<RemoteFile> files;
        QVERIFY(parseHfTreePage(payload, files));
        QCOMPARE(files.size(), 4096);
        QCOMPARE(files.last().path, QString("part/4095.safetensors"));
        QCOMPARE(files.last().size, qint64(128));
    }
    void parsesNextPageLink() {
        QCOMPARE(nextHfTreePage("<https://huggingface.co/api/page?p=2>; rel=\"next\", <https://huggingface.co/api/page?p=1>; rel=\"prev\"").toString(), QString("https://huggingface.co/api/page?p=2"));
        QVERIFY(nextHfTreePage("<https://huggingface.co/api/page?p=1>; rel=\"prev\"").isEmpty());
    }
    void rejectsHuggingFaceErrorPayload() { QVector<RemoteFile> files; QVERIFY(!parseHfTreePage(R"({"error":"Repository not found"})",files)); QVERIFY(files.isEmpty()); }
    void parsesModelScopeTreePayload() { QVector<RemoteFile> files;QStringList directories;int entryCount=0; QVERIFY(parseModelScopeTree(R"({"Success":true,"Data":{"Files":[{"Type":"blob","Path":"weights/model.safetensors","Size":4096,"Sha256":"BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD"},{"Type":"tree","Path":"weights/"}]}})",files,&directories,&entryCount)); QCOMPARE(files.size(),1); QCOMPARE(files[0].path,QString("weights/model.safetensors")); QCOMPARE(files[0].size,qint64(4096)); QCOMPARE(files[0].sha256,QString("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad")); QCOMPARE(directories,QStringList({"weights"})); QCOMPARE(entryCount,2); }
    void splitsModelScopeTreeAtEntryLimit() {
        QVERIFY(!modelScopeTreeNeedsSplit(kModelScopeTreeEntryLimit - 1));
        QVERIFY(modelScopeTreeNeedsSplit(kModelScopeTreeEntryLimit));
        QVERIFY(modelScopeTreeNeedsSplit(kModelScopeTreeEntryLimit + 1));
        QVERIFY(!modelScopeTreePageIsIncomplete(kModelScopeTreeEntryLimit, true));
        QVERIFY(!modelScopeTreePageIsIncomplete(kModelScopeTreeEntryLimit - 1, false));
        QVERIFY(modelScopeTreePageIsIncomplete(kModelScopeTreeEntryLimit, false));
        QCOMPARE(kModelScopeTreeRequestLimit, 5000);
    }
    void describesManualDownloadsFromPartialModelScopeLists() {
        QCOMPARE(modelScopePartialQueueMessage(2, 0),
                 QString("ModelScope 清单不完整，已按手动选择加入 2 个文件。"));
        QCOMPARE(modelScopePartialQueueMessage(2, 1),
                 QString("ModelScope 清单不完整，已按手动选择加入 2 个文件。1 个重复目标已跳过。"));
        QCOMPARE(modelScopePartialQueueMessage(0, 0), QString("请先选择文件。"));
        QCOMPARE(modelScopePartialQueueMessage(0, 1), QString("重复目标已在队列中，没有重复启动任务。"));
    }
    void reportsModelScopeDirectoryWalkProgress() {
        QCOMPARE(modelScopeTreeProgressMessage(4, 321),
                 QString("正在加载 ModelScope 文件清单…已读取 4 个目录请求，发现 321 个文件。"));
        QCOMPARE(modelScopeTreeProgressMessage(-1, -2),
                 QString("正在加载 ModelScope 文件清单…已读取 0 个目录请求，发现 0 个文件。"));
    }
    void scopesModelScopeFileMetadataToParentDirectory() {
        const QUrl rootUrl = modelScopeTreeUrl("Qwen/Qwen-Image", "master", "", true);
        QUrlQuery rootQuery(rootUrl);
        QCOMPARE(rootQuery.queryItemValue("Revision"), QString("master"));
        QCOMPARE(rootQuery.queryItemValue("Recursive"), QString("true"));
        QVERIFY(!rootQuery.hasQueryItem("Root"));

        const QUrl directoryUrl = modelScopeTreeUrl("Qwen/Qwen-Image", "release-v2",
                                                     "text_encoder", false);
        QUrlQuery directoryQuery(directoryUrl);
        QCOMPARE(directoryQuery.queryItemValue("Revision"), QString("release-v2"));
        QCOMPARE(directoryQuery.queryItemValue("Recursive"), QString("false"));
        QCOMPARE(directoryQuery.queryItemValue("Root"), QString("text_encoder"));
        const QUrl nestedUrl = modelScopeTreeUrl("Qwen/Qwen-Image", "master",
                                                  "text_encoder/nested", false);
        QCOMPARE(QUrlQuery(nestedUrl).queryItemValue("Root"),
                 QString("text_encoder/nested"));
    }
    void explainsModelScopeListingHttpFailures() {
        const QUrl url("https://www.modelscope.cn/api/v1/models/a/b/repo/files");
        QVERIFY(modelScopeListingFailureMessage(url, 401, "Unauthorized").contains("需要授权"));
        QVERIFY(modelScopeListingFailureMessage(url, 401, "Unauthorized").contains("ModelScope Access Token"));
        QVERIFY(modelScopeListingFailureMessage(url, 403, "Forbidden").contains("无权访问"));
        QVERIFY(modelScopeListingFailureMessage(url, 403, "Forbidden").contains("仓库权限"));
        QVERIFY(isModelScopeAuthenticationFailure(401));
        QVERIFY(isModelScopeAuthenticationFailure(403));
        QVERIFY(!isModelScopeAuthenticationFailure(404));
        QVERIFY(modelScopeDownloadFailureMessage(401, "HTTP 401").contains("ModelScope Access Token"));
        QVERIFY(modelScopeDownloadFailureMessage(403, "HTTP 403").contains("仓库权限"));
        QCOMPARE(modelScopeDownloadFailureMessage(500, "HTTP 500"), QString("HTTP 500"));
        QVERIFY(modelScopeListingFailureMessage(url, 404, "Not Found").contains("不存在"));
        QVERIFY(modelScopeListingFailureMessage(url, 429, "Too Many Requests").contains("过于频繁"));
        QVERIFY(modelScopeListingFailureMessage(url, 0, "Connection timed out").contains("Connection timed out"));
    }
    void encodesModelScopeResolvePathSegments() {
        const QUrl url = modelScopeResolveUrl("Qwen/Qwen-Image-2.1-Turbo", "master", "text encoder/model #1?.safetensors");
        QCOMPARE(url.toString(QUrl::FullyEncoded), QString("https://www.modelscope.cn/models/Qwen/Qwen-Image-2.1-Turbo/resolve/master/text%20encoder/model%20%231%3F.safetensors"));
    }
    void parsesNestedModelScopeFileListWithoutStackInvalidation() {
        QByteArray payload("{\"Success\":true,\"Data\":{\"Files\":{\"FileList\":[");
        for (int i = 0; i < 4096; ++i) {
            if (i) payload += ',';
            payload += "{\"Type\":\"blob\",\"Path\":\"weights/part-" + QByteArray::number(i) + ".safetensors\",\"Size\":4096}";
        }
        payload += "]}}}";
        QVector<RemoteFile> files;
        QVERIFY(parseModelScopeTree(payload, files));
        QCOMPARE(files.size(), 4096);
        QCOMPARE(files.last().path, QString("weights/part-4095.safetensors"));
        QCOMPARE(files.last().size, qint64(4096));
    }
    void parsesEmptyModelScopeListing() { QVector<RemoteFile> files; QVERIFY(parseModelScopeTree(R"({"Success":true,"Data":{"Files":[]}})", files)); QVERIFY(files.isEmpty()); }
    void rejectsFailedModelScopeResponseWithEmptyFiles() {
        QVector<RemoteFile> files;
        QVERIFY(!parseModelScopeTree(R"({"Success":false,"Data":{"Files":[]}})", files));
        QVERIFY(!parseModelScopeTree(R"({"success":false,"data":{"files":[]}})", files));
        QVERIFY(parseModelScopeTree(R"({"Success":true,"Data":{"Files":[]}})", files));
    }
    void findsSizeForSpecificModelScopeFile() {
        const QByteArray payload=R"({"Data":{"Files":[{"Type":"blob","Path":"text_encoder/model.safetensors","Size":2147483648,"Sha256":"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"},{"Type":"blob","Path":"other.bin","Size":42}]}})";
        qint64 size=-1;
        QString sha256;
        QVERIFY(findModelScopeFileSize(payload,"text_encoder/model.safetensors",size,&sha256));
        QCOMPARE(size,qint64(2147483648));
        QCOMPARE(sha256,QString("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
        QVERIFY(!findModelScopeFileSize(payload,"missing.bin",size));
    }
    void retainsModelScopeHashWhenSizeIsUnknown() {
        const QByteArray payload = R"({"Data":{"Files":[{"Type":"blob","Path":"weights/model.safetensors","Sha256":"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"}]}})";
        RemoteFile metadata;
        QVERIFY(findModelScopeFileMetadata(payload, "weights/model.safetensors", metadata));
        QCOMPARE(metadata.size, qint64(-1));
        QCOMPARE(metadata.sha256, QString("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
        qint64 size = -1;
        QVERIFY(!findModelScopeFileSize(payload, "weights/model.safetensors", size));
    }
    void formatsFileSizesInMegabytesAndGigabytes() {
        QCOMPARE(formatFileSize(-1),QString("未知"));
        QCOMPARE(formatFileSize(500LL*1024*1024),QString("500.00 MB"));
        QCOMPARE(formatFileSize(1024LL*1024*1024),QString("1.00 GB"));
        QCOMPARE(formatFileSize(1536LL*1024*1024),QString("1.50 GB"));
    }
    void comparesWindowsDownloadPathsCaseInsensitively() {
        QVERIFY(sameWindowsPath("D:/Models/Repo/model.bin", "d:\\models\\repo\\MODEL.bin"));
        QVERIFY(!sameWindowsPath("D:/Models/Repo/model.bin", "D:/Models/Repo/other.bin"));
        QVERIFY(isActiveDownloadState("排队中"));
        QVERIFY(isActiveDownloadState("校验中"));
        QVERIFY(isActiveDownloadState("等待自动重试（1/3）"));
        QVERIFY(!isActiveDownloadState("失败：网络错误"));
    }
    void rowIndexedDownloadStateFollowsTasksAfterRemoval() {
        const QVector<int> oldToNew{0, -1, 1, 2};
        const QSet<int> disabledRows{1, 2};
        QCOMPARE(remapRowSet(disabledRows, oldToNew), QSet<int>({1}));
        const QHash<int, int> retryCounts{{0, 2}, {1, 3}, {3, 1}};
        const auto remappedCounts = remapRowCounts(retryCounts, oldToNew);
        QCOMPARE(remappedCounts.size(), 2);
        QCOMPARE(remappedCounts.value(0), 2);
        QCOMPARE(remappedCounts.value(2), 1);
        QVERIFY(!remappedCounts.contains(1));
    }
    void formatsTransferredAndExpectedBytes() {
        QCOMPARE(formatTransferProgress(1536,10LL*1024*1024),QString("1.50 KB / 10.00 MB"));
        QCOMPARE(formatTransferProgress(8,-1),QString("8 B / 未知"));
    }
    void formatsDownloadSpeedWithAutomaticUnits() {
        QCOMPARE(formatDownloadSpeed(512), QString("512 B/s"));
        QCOMPARE(formatDownloadSpeed(1024), QString("1.0 KB/s"));
        QCOMPARE(formatDownloadSpeed(1024.0 * 1024.0), QString("1.0 MB/s"));
        QCOMPARE(formatDownloadSpeed(1024.0 * 1024.0 * 1024.0), QString("1.0 GB/s"));
    }
    void extractsFileTypeFromRelativePath() {
        QCOMPARE(fileTypeForPath("text_encoder/model.safetensors"),QString("SAFETENSORS"));
        QCOMPARE(fileTypeForPath("model.GGUF"),QString("GGUF"));
        QCOMPARE(fileTypeForPath("README"),QString("—"));
    }
    void targetPathPreviewPreservesRepositoryFolders() {
        QCOMPARE(targetFilePath("D:/models","Qwen/example","text_encoder/model.safetensors"),QString("D:/models/example/text_encoder/model.safetensors"));
        QCOMPARE(targetFilePath("D:/models","deepseek-ai/DeepSeek-V4.1-Flash-1017","model-00001.safetensors"),
                 QString("D:/models/DeepSeek-V4.1-Flash-1017/model-00001.safetensors"));
        QCOMPARE(targetFilePath("D:/models","","model.safetensors"),QString("D:/models/model.safetensors"));
    }
    void deletingModelFilesPrunesOnlyEmptyDirectoriesInsideDownloadRoot() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString root = temporary.filePath("models");
        const QString modelDirectory = root + "/DeepSeek-V4.1-Flash-1017/text_encoder";
        QVERIFY(QDir().mkpath(modelDirectory));
        QFile model(modelDirectory + "/model.safetensors");
        QVERIFY(model.open(QIODevice::WriteOnly));
        model.close();
        QVERIFY(QFile::remove(model.fileName()));
        QVERIFY(removeEmptyParentDirectories(modelDirectory, root));
        QVERIFY(QFileInfo::exists(root));
        QVERIFY(!QFileInfo::exists(root + "/DeepSeek-V4.1-Flash-1017"));

        const QString keptDirectory = root + "/another-repo/keep";
        QVERIFY(QDir().mkpath(keptDirectory));
        QFile keepFile(keptDirectory + "/keep.txt");
        QVERIFY(keepFile.open(QIODevice::WriteOnly));
        keepFile.close();
        QVERIFY(removeEmptyParentDirectories(keptDirectory, root));
        QVERIFY(QFileInfo::exists(keepFile.fileName()));

        const QString outside = temporary.filePath("outside/empty");
        QVERIFY(QDir().mkpath(outside));
        QVERIFY(removeEmptyParentDirectories(outside, root));
        QVERIFY(QFileInfo::exists(outside));
    }
    void rejectsUnsafeRelativePathsWhenBuildingTargets() {
        QVERIFY(isSafeRelativePath("text_encoder/model.safetensors"));
        QVERIFY(!isSafeRelativePath("../outside.bin"));
        QVERIFY(!isSafeRelativePath("folder/../../outside.bin"));
        QVERIFY(!isSafeRelativePath("C:/outside.bin"));
        QVERIFY(!isSafeRelativePath("\\\\server\\share\\file.bin"));
        QVERIFY(!isSafeRelativePath("folder/model:bad?.bin"));
        QVERIFY(!isSafeRelativePath("folder/CON.txt"));
        QVERIFY(targetFilePath("D:/models", "repo", "../outside.bin").isEmpty());
        QVERIFY(targetFilePath("D:/models", "repo", "folder/model:bad?.bin").isEmpty());
        QVERIFY(targetFilePath("D:/models", "owner/../outside", "safe.bin").isEmpty());
    }
    void summarizesSelectedFilesWithoutPretendingUnknownSizesAreExact() {
        QVector<RemoteFile> files{{"known-a.bin",1024},{"unknown.bin",-1},{"known-b.bin",2048}};
        const auto summary=summarizeFileSelection(files,{0,1,2});
        QCOMPARE(summary.selectedCount,3);
        QCOMPARE(summary.unknownSizeCount,1);
        QCOMPARE(summary.knownBytes,qint64(3072));
        const auto empty=summarizeFileSelection(files,{});
        QCOMPARE(empty.selectedCount,0);
        QCOMPARE(empty.knownBytes,qint64(0));
    }
    void rejectsUnsafeModelScopePathsAndErrorPayloads() {
        QVector<RemoteFile> files;
        QVERIFY(parseModelScopeTree(R"([{"Type":"blob","Path":"../escape.bin","Size":1},{"Type":"blob","Path":"C:\\escape.bin","Size":2},{"Type":"blob","Path":"folder/model:bad?.bin","Size":3},{"Type":"blob","Path":"safe/model.bin","Size":4}])", files));
        QCOMPARE(files.size(), 1);
        QCOMPARE(files[0].path, QString("safe/model.bin"));
        QVERIFY(!parseModelScopeTree(R"({"Code":100,"Message":"model not found"})", files));
    }
    void rejectsUnsafeModelScopeDirectoryRoots() {
        QVector<RemoteFile> files;
        QStringList directories;
        const QByteArray payload = R"([{"Type":"tree","Path":"../outside/"},{"Type":"tree","Path":"/absolute/"},{"Type":"tree","Path":"C:\\outside\\"},{"Type":"tree","Path":"safe/nested/"}])";
        QVERIFY(parseModelScopeTree(payload, files, &directories));
        QCOMPARE(directories, QStringList({"safe/nested"}));
        QVERIFY(files.isEmpty());
    }
    void normalizesModelScopeFilePathSeparators() {
        QVector<RemoteFile> files;
        QVERIFY(parseModelScopeTree(R"([{"Type":"blob","Path":"safe\\nested\\model.bin","Size":12}])", files));
        QCOMPARE(files.size(), 1);
        QCOMPARE(files[0].path, QString("safe/nested/model.bin"));
    }
    void parsesCivitaiModelVersionsAndFiles() {
        QVector<RemoteFile> files;
        QStringList versions;
        const QByteArray payload = QStringLiteral(
            "{\"modelVersions\":[{\"id\":2,\"name\":\"v2\",\"files\":["
            "{\"name\":\"weights.safetensors\",\"sizeKB\":2048,\"hashes\":{\"SHA256\":\"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\"},"
            "\"downloadUrl\":\"https://civitai.com/api/download/models/2\"}]}]}").toUtf8();
        QVERIFY(parseCivitaiFiles(payload, files, &versions));
        QCOMPARE(versions, QStringList({"v2"}));
        QCOMPARE(files.size(), 1);
        QCOMPARE(files[0].path, QString("v2/weights.safetensors"));
        QCOMPARE(files[0].size, qint64(2097152));
        QCOMPARE(files[0].sha256, QString("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
        QCOMPARE(files[0].downloadUrl.host(), QString("civitai.com"));
    }
    void readsCivitaiModelNameFromModelAndVersionResponses() {
        QCOMPARE(civitaiModelDisplayName(R"({"name":"Example Model","modelVersions":[]})"), QString("Example Model"));
        QCOMPARE(civitaiModelDisplayName(R"({"name":"Version 2","model":{"name":"Example Model"}})"), QString("Example Model"));
        QVERIFY(civitaiModelDisplayName(R"({"error":"not found"})").isEmpty());
    }
    void civitaiParserDropsUnsafeFilePaths() {
        QVector<RemoteFile> files;
        const QByteArray payload = R"({"modelVersions":[{"name":"v1","files":[{"name":"../escape.safetensors","downloadUrl":"https://civitai.com/file"}]}]})";
        QVERIFY(parseCivitaiFiles(payload, files));
        QVERIFY(files.isEmpty());
    }
    void rejectsUnsafeTreePaths() {
        QVector<RemoteFile> files;
        QVERIFY(parseHfTreePage(R"([{"type":"file","path":"../escape.bin","size":1},{"type":"file","path":"C:\\escape.bin","size":2},{"type":"file","path":"folder/model:bad?.bin","size":3},{"type":"file","path":"folder/CON.txt","size":4},{"type":"file","path":"safe/model.bin","size":5}])", files));
        QCOMPARE(files.size(), 1);
        QCOMPARE(files[0].path, QString("safe/model.bin"));
    }
    void huggingFaceResolveUrlsEncodeEachPathSegment() {
        const QUrl url = huggingFaceResolveUrl("https://huggingface.co", "deepseek-ai/DeepSeek-V4.1-Flash-1017", "main", "weights/model shard #1.safetensors");
        QCOMPARE(url.toString(QUrl::FullyEncoded), QString("https://huggingface.co/deepseek-ai/DeepSeek-V4.1-Flash-1017/resolve/main/weights/model%20shard%20%231.safetensors"));
    }
    void requestsDisableHttp2AndFollowSafeRedirects() {
        QNetworkRequest request(QUrl("https://huggingface.co"));
        configureNetworkRequest(request);
        QVERIFY(!request.attribute(QNetworkRequest::Http2AllowedAttribute).toBool());
        QCOMPARE(request.attribute(QNetworkRequest::RedirectPolicyAttribute).toInt(), int(QNetworkRequest::NoLessSafeRedirectPolicy));
        QCOMPARE(request.transferTimeout(), 60000);
    }
    void authenticatedRedirectRulesRejectUnsafeTargets() {
        QVERIFY(isSafeHttpRedirect(QUrl("https://huggingface.co/model/file"),
                                   QUrl("https://cdn-lfs.huggingface.co/file")));
        QVERIFY(isSafeHttpRedirect(QUrl("http://example.org/model"), QUrl("https://example.org/file")));
        QVERIFY(!isSafeHttpRedirect(QUrl("https://example.org/model"), QUrl("http://example.org/file")));
        QVERIFY(!isSafeHttpRedirect(QUrl("https://example.org/model"), QUrl("file:///C:/secret")));
        QVERIFY(!isSafeHttpRedirect(QUrl("https://example.org/model"), QUrl("https://user:pass@example.org/file")));
    }
    void downloadRedirectsAreLimitedToFiveSafeHops() {
        QUrl url("https://huggingface.co/model/file");
        int redirectCount = 0;
        QCOMPARE(advanceSafeDownloadRedirect(url, redirectCount, 200, QUrl()),
                 DownloadRedirectDecision::NotRedirect);
        for (int hop = 1; hop <= 5; ++hop) {
            const QUrl target(QString("https://cdn%1.example.org/file").arg(hop));
            QCOMPARE(advanceSafeDownloadRedirect(url, redirectCount, 302, target),
                     DownloadRedirectDecision::Follow);
            QCOMPARE(url, target);
            QCOMPARE(redirectCount, hop);
        }
        QCOMPARE(advanceSafeDownloadRedirect(url, redirectCount, 302,
                                             QUrl("https://final.example.org/file")),
                 DownloadRedirectDecision::Reject);
        QCOMPARE(redirectCount, 5);
        QVERIFY(!isSafeHttpRedirect(QUrl("https://host.example/file"),
                                    QUrl("http://host.example/file")));
    }
    void authenticatedCredentialsAreBoundToProviderHosts() {
        QVERIFY(sameRequestHost(QUrl("https://hf-mirror.com/a"), "hf-mirror.com"));
        QVERIFY(!sameRequestHost(QUrl("https://cdn.hf-mirror.com/a"), "hf-mirror.com"));
        QVERIFY(isCivitaiHost("civitai.com"));
        QVERIFY(isCivitaiHost("api.civitai.red"));
        QVERIFY(!isCivitaiHost("civitai.com.attacker.example"));
        QVERIFY(!isCivitaiHost("example.com"));
        QCOMPARE(providerAuthorizationHeader("Hugging Face", QUrl("https://hf-mirror.com/a"),
                                             "hf-mirror.com", "hf-secret", "civitai-secret"),
                 QByteArray("Bearer hf-secret"));
        QVERIFY(providerAuthorizationHeader("Hugging Face", QUrl("https://cdn.hf-mirror.com/a"),
                                            "hf-mirror.com", "hf-secret", "civitai-secret").isEmpty());
        QCOMPARE(providerAuthorizationHeader("Civitai", QUrl("https://civitai.red/model"),
                                             "hf-mirror.com", "hf-secret", "civitai-secret"),
                 QByteArray("Bearer civitai-secret"));
        QCOMPARE(providerAuthorizationHeader("Hugging Face", QUrl("https://hf-mirror.com/a"),
                                             "hf-mirror.com", "  hf-secret\t", "civitai-secret"),
                 QByteArray("Bearer hf-secret"));
        QVERIFY(providerAuthorizationHeader("Hugging Face", QUrl("https://hf-mirror.com/a"),
                                            "hf-mirror.com", "hf-secret\r\nInjected: yes", "").isEmpty());
        QVERIFY(providerAuthorizationHeader("Civitai", QUrl("https://civitai.com/model"),
                                            "", "", "  \t ").isEmpty());
        QVERIFY(providerAuthorizationHeader("Civitai", QUrl("https://cdn.example.org/model"),
                                            "hf-mirror.com", "hf-secret", "civitai-secret").isEmpty());
    }
    void huggingFacePaginationMustRemainOnConfiguredHttpsOrigin() {
        const QUrl endpoint("https://hf-mirror.com");
        QVERIFY(isSameHttpsOrigin(QUrl("https://hf-mirror.com/api/models/x/tree/main?cursor=2"), endpoint));
        QVERIFY(isSameHttpsOrigin(QUrl("https://HF-MIRROR.COM:443/api/models/x"), endpoint));
        QVERIFY(!isSameHttpsOrigin(QUrl("https://huggingface.co/api/models/x"), endpoint));
        QVERIFY(!isSameHttpsOrigin(QUrl("https://hf-mirror.com.attacker.example/api"), endpoint));
        QVERIFY(!isSameHttpsOrigin(QUrl("http://hf-mirror.com/api"), endpoint));
        QVERIFY(!isSameHttpsOrigin(QUrl("https://user:pass@hf-mirror.com/api"), endpoint));
        QVERIFY(!isSameHttpsOrigin(QUrl("https://hf-mirror.com:8443/api"), endpoint));
    }
    void incompleteHuggingFaceListingStatusExplainsPartialSelection() {
        const QString partial = huggingFaceListingStatus(12, false, "HTTP 503");
        QVERIFY(partial.contains("不完整"));
        QVERIFY(partial.contains("12 个文件"));
        QVERIFY(partial.contains("HTTP 503"));
        QVERIFY(partial.contains("全选已禁用"));
        QCOMPARE(huggingFaceListingStatus(0, false, "HTTP 503"),
                 QString("Hugging Face 文件清单加载失败：HTTP 503"));
        QVERIFY(huggingFaceListingStatus(12, true).contains("完整清单"));
    }
    void downloadRequestsUseInactivityTimeout() {
        QNetworkRequest request(QUrl("https://example.org/model.bin"));
        configureDownloadRequest(request);
        QCOMPARE(request.transferTimeout(), 60000);
        QVERIFY(!request.attribute(QNetworkRequest::Http2AllowedAttribute).toBool());
    }
    void modelScopeTokensBecomeSafeSessionCookies() {
        const QNetworkCookie cookie = modelScopeSessionCookie(" ms-test-token ");
        QCOMPARE(cookie.name(), QByteArray("m_session_id"));
        QCOMPARE(cookie.value(), QByteArray("ms-test-token"));
        QCOMPARE(cookie.domain(), QString(".modelscope.cn"));
        QCOMPARE(cookie.path(), QString("/"));
        QVERIFY(cookie.isSecure());
        QVERIFY(modelScopeSessionCookie(QString()).name().isEmpty());
        QVERIFY(modelScopeSessionCookie("token\r\nX-Injected: value").name().isEmpty());
        QVERIFY(modelScopeSessionCookie("token; other=value").name().isEmpty());
    }
    void modelScopeCookieJarScopesTokensToModelScopeHttps() {
        ModelScopeCookieJar jar;
        jar.setModelScopeToken("ms-test-token");
        QCOMPARE(jar.cookiesForUrl(QUrl("https://www.modelscope.cn/api" )).size(), 1);
        QVERIFY(jar.cookiesForUrl(QUrl("https://cdn.example.com/model.bin")).isEmpty());
        QVERIFY(jar.cookiesForUrl(QUrl("http://www.modelscope.cn/api")).isEmpty());
    }
    void modelScopeCookieJarClearsSessionToken() {
        ModelScopeCookieJar jar;
        jar.setModelScopeToken("ms-test-token");
        QVERIFY(!jar.cookiesForUrl(QUrl("https://www.modelscope.cn/api")).isEmpty());
        jar.setModelScopeToken(QString());
        QVERIFY(jar.cookiesForUrl(QUrl("https://www.modelscope.cn/api")).isEmpty());
    }
    void modelScopeTokenRemainsSessionOnly() {
        QSettings settings("AICraft", "Downloader");
        settings.remove("modelScopeAccessToken");
        settings.sync();
        {
            MainWindow window;
            auto *token = window.findChild<QLineEdit*>("modelScopeToken");
            QVERIFY(token);
            QCOMPARE(token->echoMode(), QLineEdit::Password);
            token->setText("ms-test-token");
        }
        settings.sync();
        QVERIFY(!settings.contains("modelScopeAccessToken"));
    }
    void networkErrorsIdentifyTheFailingEndpoint() {
        QCOMPARE(networkFailureMessage("仓库清单加载失败", QUrl("https://hf-mirror.com/api/models/a/b"), 0, "Connection timed out"),
                 QString("仓库清单加载失败（hf-mirror.com，HTTP 0）：Connection timed out"));
    }
    void saveAsNameCannotEscapeDirectory() { QCOMPARE(safeLeafName("..\\outside.bin"), QString("outside.bin")); QVERIFY(safeLeafName("..").isEmpty()); QVERIFY(safeLeafName("C:\\outside.bin").isEmpty()); QCOMPARE(safeLeafName("model:bad?.bin"),QString("model_bad_.bin")); QCOMPARE(safeLeafName("trailing. "),QString("trailing")); QVERIFY(safeLeafName("CON.txt").isEmpty()); QVERIFY(safeLeafName("LPT1").isEmpty()); }
    void rangeDownloaderFetchesAndAssemblesVerifiedChunks() {
        const QByteArray payload("abcdefghijklmnop");
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server, payload] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket, payload] {
                    const QByteArray request = socket->readAll();
                    const QRegularExpression rangePattern("Range: bytes=(\\d+)-(\\d+)", QRegularExpression::CaseInsensitiveOption);
                    const auto match = rangePattern.match(QString::fromLatin1(request));
                    if (!match.hasMatch()) return;
                    const int start = match.captured(1).toInt();
                    const int end = match.captured(2).toInt();
                    const QByteArray body = payload.mid(start, end - start + 1);
                    const QByteArray headers = "HTTP/1.1 206 Partial Content\r\nContent-Length: " + QByteArray::number(body.size()) +
                        "\r\nContent-Range: bytes " + QByteArray::number(start) + "-" + QByteArray::number(end) + "/" +
                        QByteArray::number(payload.size()) + "\r\nETag: \"test-v1\"\r\nContent-Type: application/octet-stream\r\nConnection: close\r\n\r\n";
                    socket->write(headers + body);
                    socket->disconnectFromHost();
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QNetworkAccessManager network;
        const QString partialPath = temporary.filePath("model.part");
        RangeDownloader downloader(&network, QUrl(QString("http://127.0.0.1:%1/model.bin").arg(server.serverPort())),
                                   partialPath, payload.size(), 2, {});
        QSignalSpy finished(&downloader, &RangeDownloader::finished);
        QSignalSpy ioMetrics(&downloader, &RangeDownloader::ioMetrics);
        downloader.start();
        QVERIFY(finished.wait(5000));
        QCOMPARE(finished.count(), 1);
        const QList<QVariant> result = finished.takeFirst();
        QVERIFY(result[0].toBool());
        QVERIFY(!result[1].toBool());
        QVERIFY(!ioMetrics.isEmpty());
        QCOMPARE(ioMetrics.last()[0].toLongLong(), qint64(payload.size()));
        QCOMPARE(ioMetrics.last()[1].toLongLong(), qint64(payload.size()));
        bool measuredDiskWrite = false;
        for (const auto &metric : ioMetrics)
            measuredDiskWrite |= metric[2].toDouble() > 0.0;
        QVERIFY(measuredDiskWrite);
        QFile downloaded(temporary.filePath("model.part"));
        QVERIFY(downloaded.open(QIODevice::ReadOnly));
        QCOMPARE(downloaded.readAll(), payload);
    }
    void rangeDownloaderAddsOneThreadEveryThreeSeconds() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server] {
            while (auto *socket = server.nextPendingConnection())
                connect(socket, &QTcpSocket::readyRead, socket, [socket] { socket->readAll(); });
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QNetworkAccessManager network;
        RangeDownloader downloader(&network,
            QUrl(QString("http://127.0.0.1:%1/model.bin").arg(server.serverPort())),
            temporary.filePath("model.part"), 1024 * 1024, 4, {});
        downloader.start();
        QTRY_COMPARE_WITH_TIMEOUT(downloader.activeRequestCount(), 1, 1000);
        QTRY_COMPARE_WITH_TIMEOUT(downloader.activeRequestCount(), 2, 4000);
        downloader.shutdown();
    }
    void rangeDownloaderStartsAtSavedHostRequestLimit() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server] {
            while (auto *socket = server.nextPendingConnection())
                connect(socket, &QTcpSocket::readyRead, socket, [socket] { socket->readAll(); });
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QNetworkAccessManager network;
        RangeDownloader downloader(&network,
            QUrl(QString("http://127.0.0.1:%1/model.bin").arg(server.serverPort())),
            temporary.filePath("model.part"), 1024 * 1024, 4, {}, nullptr, 3, true);
        downloader.start();
        QTRY_COMPARE_WITH_TIMEOUT(downloader.activeRequestCount(), 3, 1000);
        QCOMPARE(downloader.maximumObservedActiveRequestCount(), 3);
        downloader.shutdown();
    }
    void rangeDownloaderThrottlesProgressNotificationsDuringTransfer() {
        const QByteArray payload(256 * 1024, 'x');
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server, payload] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket, payload] {
                    const QByteArray request = socket->readAll();
                    if (socket->property("responded").toBool() ||
                        !request.contains("Range: bytes=0-262143")) return;
                    socket->setProperty("responded", true);
                    socket->write("HTTP/1.1 206 Partial Content\r\nContent-Length: 262144\r\n"
                                  "Content-Range: bytes 0-262143/262144\r\nETag: \"throttle-v1\"\r\n"
                                  "Connection: keep-alive\r\n\r\n");
                    auto *timer = new QTimer(socket);
                    timer->setInterval(10);
                    auto offset = QSharedPointer<int>::create(0);
                    connect(timer, &QTimer::timeout, socket, [socket, timer, payload, offset] {
                        const int count = qMin(8192, payload.size() - *offset);
                        if (count <= 0) { timer->stop(); socket->disconnectFromHost(); return; }
                        socket->write(payload.mid(*offset, count));
                        *offset += count;
                        if (*offset == payload.size()) { timer->stop(); socket->disconnectFromHost(); }
                    });
                    timer->start();
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QNetworkAccessManager network;
        RangeDownloader downloader(&network, QUrl(QString("http://127.0.0.1:%1/model.bin").arg(server.serverPort())),
                                   temporary.filePath("model.part"), payload.size(), 1, {});
        QSignalSpy progress(&downloader, &RangeDownloader::progress);
        QSignalSpy finished(&downloader, &RangeDownloader::finished);
        downloader.start();
        QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(), 5000);
        QVERIFY(finished.takeFirst()[0].toBool());
        QVERIFY(progress.count() < 16);
        QCOMPARE(progress.last()[0].toLongLong(), qint64(payload.size()));
    }
    void rangeDownloaderEmitsCanceledAfterActiveChunksAbort() {
        const QByteArray payload("abcdefghijklmnop");
        int chunkRequests = 0;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server, payload, &chunkRequests] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket, payload, &chunkRequests] {
                    const QByteArray request = socket->readAll();
                    const QRegularExpression rangePattern("Range: bytes=(\\d+)-(\\d+)", QRegularExpression::CaseInsensitiveOption);
                    const auto match = rangePattern.match(QString::fromLatin1(request));
                    if (!match.hasMatch()) return;
                    const int start = match.captured(1).toInt();
                    const int end = match.captured(2).toInt();
                    if (start != 0 || end != 0) { ++chunkRequests; return; }
                    const QByteArray body = payload.left(1);
                    socket->write("HTTP/1.1 206 Partial Content\r\nContent-Length: 1\r\nContent-Range: bytes 0-0/16\r\nETag: \"cancel-v1\"\r\nConnection: close\r\n\r\n" + body);
                    socket->disconnectFromHost();
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QNetworkAccessManager network;
        const QString partialPath = temporary.filePath("model.part");
        RangeDownloader downloader(&network, QUrl(QString("http://127.0.0.1:%1/model.bin").arg(server.serverPort())),
                                   partialPath, payload.size(), 2, {});
        QSignalSpy finished(&downloader, &RangeDownloader::finished);
        downloader.start();
        QTRY_VERIFY_WITH_TIMEOUT(chunkRequests >= 2, 3000);
        downloader.cancel();
        if (finished.isEmpty()) QVERIFY(finished.wait(3000));
        QCOMPARE(finished.count(), 1);
        const QList<QVariant> result = finished.takeFirst();
        QVERIFY(!result[0].toBool());
        QVERIFY(!result[1].toBool());
        QVERIFY(result[2].toBool());
        QVERIFY(!QFileInfo::exists(partialPath));
        QVERIFY(!QFileInfo::exists(partialPath + ".chunks.json"));
    }
    void rangeDownloaderFallsBackWhenServerLaterIgnoresRange() {
        const QByteArray payload("abcdefghijklmnop");
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server, payload] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket, payload] {
                    const QByteArray request = socket->readAll();
                    const QRegularExpression rangePattern("Range: bytes=(\\d+)-(\\d+)", QRegularExpression::CaseInsensitiveOption);
                    const auto match = rangePattern.match(QString::fromLatin1(request));
                    if (!match.hasMatch()) return;
                    const int start = match.captured(1).toInt();
                    const int end = match.captured(2).toInt();
                    if (start != 0 || end != 0) {
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: 16\r\nETag: \"stable-v1\"\r\nConnection: close\r\n\r\n" + payload);
                    } else {
                        socket->write("HTTP/1.1 206 Partial Content\r\nContent-Length: 1\r\nContent-Range: bytes 0-0/16\r\nETag: \"stable-v1\"\r\nConnection: close\r\n\r\n" + payload.left(1));
                    }
                    socket->disconnectFromHost();
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QNetworkAccessManager network;
        RangeDownloader downloader(&network, QUrl(QString("http://127.0.0.1:%1/model.bin").arg(server.serverPort())),
                                   temporary.filePath("model.part"), payload.size(), 2, {});
        QSignalSpy finished(&downloader, &RangeDownloader::finished);
        downloader.start();
        QVERIFY(finished.wait(5000));
        QCOMPARE(finished.count(), 1);
        const QList<QVariant> result = finished.takeFirst();
        QVERIFY(!result[0].toBool());
        QVERIFY(result[1].toBool());
        QVERIFY(!result[2].toBool());
    }
    void rangeDownloaderFallsBackWithoutStrongRemoteIdentity() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                    const QByteArray request = socket->readAll();
                    const QRegularExpression rangePattern("Range: bytes=(\\d+)-(\\d+)", QRegularExpression::CaseInsensitiveOption);
                    const auto match = rangePattern.match(QString::fromLatin1(request));
                    if (!match.hasMatch()) return;
                    const qint64 start = match.captured(1).toLongLong();
                    const qint64 end = match.captured(2).toLongLong();
                    const qint64 length = end - start + 1;
                    socket->write("HTTP/1.1 206 Partial Content\r\nContent-Length: " + QByteArray::number(length) +
                                  "\r\nContent-Range: bytes " + QByteArray::number(start) + "-" + QByteArray::number(end) +
                                  "/16\r\nConnection: close\r\n\r\n" + QByteArray(length, 'x'));
                    socket->disconnectFromHost();
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QNetworkAccessManager network;
        RangeDownloader downloader(&network, QUrl(QString("http://127.0.0.1:%1/model.bin").arg(server.serverPort())),
                                   temporary.filePath("model.part"), 16, 2, {});
        QSignalSpy finished(&downloader, &RangeDownloader::finished);
        downloader.start();
        QVERIFY(finished.wait(3000));
        const QList<QVariant> result = finished.takeFirst();
        QVERIFY(!result[0].toBool());
        QVERIFY(result[1].toBool());
        QVERIFY(!result[2].toBool());
    }
    void rangeDownloaderFallsBackPromptlyWhenChunkResponseStalls() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server] {
            while (auto *socket = server.nextPendingConnection())
                connect(socket, &QTcpSocket::readyRead, socket, [socket] { socket->readAll(); });
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QNetworkAccessManager network;
        RangeDownloader downloader(&network, QUrl(QString("http://127.0.0.1:%1/model.bin").arg(server.serverPort())),
                                   temporary.filePath("model.part"), 16, 2, {});
        QSignalSpy finished(&downloader, &RangeDownloader::finished);
        QElapsedTimer timer;
        timer.start();
        downloader.start();
        QVERIFY(finished.wait(12000));
        const auto result = finished.takeFirst();
        QVERIFY(!result[0].toBool());
        QVERIFY(result[1].toBool());
        QVERIFY(timer.elapsed() < 11000);
        QVERIFY(result[3].toString().contains("10 秒"));
    }
    void rangeDownloaderRejectsJsonResponseBeforeCreatingChunks() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                    const QByteArray request = socket->readAll();
                    const QRegularExpression rangePattern("Range: bytes=(\\d+)-(\\d+)", QRegularExpression::CaseInsensitiveOption);
                    const auto match = rangePattern.match(QString::fromLatin1(request));
                    if (!match.hasMatch()) return;
                    const qint64 start = match.captured(1).toLongLong();
                    const qint64 end = match.captured(2).toLongLong();
                    const qint64 length = end - start + 1;
                    socket->write("HTTP/1.1 206 Partial Content\r\nContent-Length: " + QByteArray::number(length) +
                                  "\r\nContent-Range: bytes " + QByteArray::number(start) + "-" + QByteArray::number(end) +
                                  "/16\r\nETag: \"json-v1\"\r\nContent-Type: application/json\r\nConnection: close\r\n\r\n" + QByteArray(length, '{'));
                    socket->disconnectFromHost();
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString partialPath = temporary.filePath("model.part");
        QNetworkAccessManager network;
        RangeDownloader downloader(&network, QUrl(QString("http://127.0.0.1:%1/model.bin").arg(server.serverPort())),
                                   partialPath, 16, 2, {});
        QSignalSpy finished(&downloader, &RangeDownloader::finished);
        downloader.start();
        QVERIFY(finished.wait(3000));
        const QList<QVariant> result = finished.takeFirst();
        QVERIFY(!result[0].toBool());
        QVERIFY(result[1].toBool());
        QVERIFY(!QFileInfo::exists(partialPath));
    }
    void rangeDownloaderFollowsRedirectsForProbeAndChunks() {
        const QByteArray payload("abcdefghijklmnop");
        QStringList ranges;
        QTcpServer destination;
        QVERIFY(destination.listen(QHostAddress::LocalHost, 0));
        connect(&destination, &QTcpServer::newConnection, &destination, [&destination, payload, &ranges] {
            while (auto *socket = destination.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket, payload, &ranges] {
                    const QByteArray request = socket->readAll();
                    const QRegularExpression rangePattern("Range: bytes=(\\d+)-(\\d+)", QRegularExpression::CaseInsensitiveOption);
                    const auto match = rangePattern.match(QString::fromLatin1(request));
                    if (!match.hasMatch()) return;
                    const int start = match.captured(1).toInt();
                    const int end = match.captured(2).toInt();
                    ranges.append(QString("%1-%2").arg(start).arg(end));
                    const QByteArray body = payload.mid(start, end - start + 1);
                    const QByteArray headers = "HTTP/1.1 206 Partial Content\r\nContent-Length: " + QByteArray::number(body.size()) +
                        "\r\nContent-Range: bytes " + QByteArray::number(start) + "-" + QByteArray::number(end) + "/16\r\nETag: \"redirect-v1\"\r\nConnection: close\r\n\r\n";
                    socket->write(headers + body);
                    socket->disconnectFromHost();
                });
            }
        });
        QTcpServer origin;
        QVERIFY(origin.listen(QHostAddress::LocalHost, 0));
        connect(&origin, &QTcpServer::newConnection, &origin, [&origin, port = destination.serverPort()] {
            while (auto *socket = origin.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket, port] {
                    if (!socket->readAll().contains("\r\n\r\n")) return;
                    socket->write("HTTP/1.1 302 Found\r\nLocation: http://127.0.0.1:" + QByteArray::number(port) +
                                  "/model.bin\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                    socket->disconnectFromHost();
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QNetworkAccessManager network;
        const QString partialPath = temporary.filePath("nested/deep/model.part");
        RangeDownloader downloader(&network, QUrl(QString("http://127.0.0.1:%1/model.bin").arg(origin.serverPort())),
                                   partialPath, payload.size(), 2, {});
        QSignalSpy finished(&downloader, &RangeDownloader::finished);
        downloader.start();
        QVERIFY(finished.wait(5000));
        QVERIFY(finished.takeFirst()[0].toBool());
        std::sort(ranges.begin(), ranges.end());
        QCOMPARE(ranges, QStringList({"0-7", "8-15"}));
        QFile downloaded(partialPath);
        QVERIFY(downloaded.open(QIODevice::ReadOnly));
        QCOMPARE(downloaded.readAll(), payload);
    }
    void rangeDownloaderResumesOnlyMissingVerifiedChunk() {
        const QByteArray payload("abcdefghijklmnop");
        QStringList requestedRanges;
        bool resumedWithSavedEtag = false;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server, payload, &requestedRanges, &resumedWithSavedEtag] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket, payload, &requestedRanges, &resumedWithSavedEtag] {
                    const QByteArray request = socket->readAll();
                    resumedWithSavedEtag |= request.contains("If-Range: \"resume-v1\"");
                    const QRegularExpression rangePattern("Range: bytes=(\\d+)-(\\d+)", QRegularExpression::CaseInsensitiveOption);
                    const auto match = rangePattern.match(QString::fromLatin1(request));
                    if (!match.hasMatch()) return;
                    const int start = match.captured(1).toInt();
                    const int end = match.captured(2).toInt();
                    requestedRanges.append(QString("%1-%2").arg(start).arg(end));
                    const QByteArray body = payload.mid(start, end - start + 1);
                    const QByteArray headers = "HTTP/1.1 206 Partial Content\r\nContent-Length: " + QByteArray::number(body.size()) +
                        "\r\nContent-Range: bytes " + QByteArray::number(start) + "-" + QByteArray::number(end) + "/16\r\nETag: \"resume-v1\"\r\nConnection: close\r\n\r\n";
                    socket->write(headers + body);
                    socket->disconnectFromHost();
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString partialPath = temporary.filePath("model.part");
        QFile partial(partialPath);
        QVERIFY(partial.open(QIODevice::WriteOnly));
        QCOMPARE(partial.write(payload.left(8)), qint64(8));
        QCOMPARE(partial.write(QByteArray(8, '\0')), qint64(8));
        partial.close();
        QJsonArray progress;
        progress.append(8);
        progress.append(0);
        QJsonObject state;
        state.insert("size", 16);
        state.insert("threads", 2);
        state.insert("etag", "\"resume-v1\"");
        const QUrl resumeUrl(QString("http://127.0.0.1:%1/model.bin").arg(server.serverPort()));
        state.insert("urlHash", QString::fromLatin1(QCryptographicHash::hash(resumeUrl.toString(QUrl::FullyEncoded).toUtf8(), QCryptographicHash::Sha256).toHex()));
        state.insert("progress", progress);
        QFile stateFile(partialPath + ".chunks.json");
        QVERIFY(stateFile.open(QIODevice::WriteOnly));
        QCOMPARE(stateFile.write(QJsonDocument(state).toJson(QJsonDocument::Compact)), qint64(QJsonDocument(state).toJson(QJsonDocument::Compact).size()));
        stateFile.close();

        QNetworkAccessManager network;
        RangeDownloader downloader(&network, QUrl(QString("http://127.0.0.1:%1/model.bin").arg(server.serverPort())),
                                   partialPath, payload.size(), 2, {});
        QSignalSpy finished(&downloader, &RangeDownloader::finished);
        QSignalSpy progressSpy(&downloader, &RangeDownloader::progress);
        downloader.start();
        QVERIFY(finished.wait(5000));
        const QList<QVariant> result = finished.takeFirst();
        QVERIFY(result[0].toBool());
        QVERIFY(!progressSpy.isEmpty());
        QCOMPARE(progressSpy.first().at(0).toLongLong(), qint64(8));
        QCOMPARE(requestedRanges, QStringList({"8-15"}));
        QVERIFY(resumedWithSavedEtag);
        QVERIFY(!QFileInfo::exists(partialPath + ".chunks.json"));
        QVERIFY(partial.open(QIODevice::ReadOnly));
        QCOMPARE(partial.readAll(), payload);
    }
    void rangeDownloaderPersistsInFlightChunkOnWorkerDestruction() {
        const QByteArray payload("abcdefghijklmnop");
        QStringList requestedRanges;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server, payload, &requestedRanges] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket, payload, &requestedRanges] {
                    const QByteArray request = socket->readAll();
                    const QRegularExpression rangePattern("Range: bytes=(\\d+)-(\\d+)", QRegularExpression::CaseInsensitiveOption);
                    const auto match = rangePattern.match(QString::fromLatin1(request));
                    if (!match.hasMatch()) return;
                    const int start = match.captured(1).toInt();
                    const int end = match.captured(2).toInt();
                    requestedRanges.append(QString("%1-%2").arg(start).arg(end));
                    if (start == 8) {
                        socket->write("HTTP/1.1 206 Partial Content\r\nContent-Length: 8\r\nContent-Range: bytes 8-15/16\r\nETag: \"shutdown-v1\"\r\nConnection: keep-alive\r\n\r\n" + payload.mid(8, 4));
                        socket->flush();
                        return;
                    }
                    const int responseStart = requestedRanges.size() >= 4 && start == 12 ? 12 : start;
                    const int responseEnd = requestedRanges.size() >= 4 && start == 12 ? 15 : end;
                    const QByteArray body = payload.mid(responseStart, responseEnd - responseStart + 1);
                    const QByteArray headers = "HTTP/1.1 206 Partial Content\r\nContent-Length: " + QByteArray::number(body.size()) +
                        "\r\nContent-Range: bytes " + QByteArray::number(responseStart) + "-" + QByteArray::number(responseEnd) + "/16\r\nETag: \"shutdown-v1\"\r\nConnection: close\r\n\r\n";
                    socket->write(headers + body);
                    socket->disconnectFromHost();
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString partialPath = temporary.filePath("model.part");
        {
            QNetworkAccessManager network;
            auto *downloader = new RangeDownloader(&network, QUrl(QString("http://127.0.0.1:%1/model.bin").arg(server.serverPort())),
                                                   partialPath, payload.size(), 2, {});
            downloader->start();
            QTRY_VERIFY_WITH_TIMEOUT(downloader->receivedBytes() >= 12, 6000);
            delete downloader;
            QVERIFY(QFileInfo(partialPath).size() >= 12);
        }
        QFile savedState(partialPath + ".chunks.json");
        QVERIFY(savedState.open(QIODevice::ReadOnly));
        const QJsonObject state = QJsonDocument::fromJson(savedState.readAll()).object();
        QCOMPARE(state.value("etag").toString(), QString("\"shutdown-v1\""));
        QVERIFY(!state.contains("url"));
        QCOMPARE(state.value("urlHash").toString().size(), 64);
        QCOMPARE(state.value("progress").toArray()[0].toInt(), 8);
        QCOMPARE(state.value("progress").toArray()[1].toInt(), 4);

        {
            QNetworkAccessManager network;
            RangeDownloader downloader(&network, QUrl(QString("http://127.0.0.1:%1/model.bin").arg(server.serverPort())),
                                        partialPath, payload.size(), 2, {});
            QSignalSpy finished(&downloader, &RangeDownloader::finished);
            downloader.start();
            QVERIFY(finished.wait(3000));
            QVERIFY(finished.takeFirst()[0].toBool());
        }
        QCOMPARE(requestedRanges, QStringList({"0-7", "8-15", "12-15"}));
        QFile completed(partialPath);
        QVERIFY(completed.open(QIODevice::ReadOnly));
        QCOMPARE(completed.readAll(), payload);
    }
    void rangeDownloaderPausePreventsChunkSchedulingUntilResumed() {
        const QByteArray payload("abcdefghijklmnop");
        QStringList requestedRanges;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server, payload, &requestedRanges] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket, payload, &requestedRanges] {
                    const QByteArray request = socket->readAll();
                    const QRegularExpression rangePattern("Range: bytes=(\\d+)-(\\d+)", QRegularExpression::CaseInsensitiveOption);
                    const auto match = rangePattern.match(QString::fromLatin1(request));
                    if (!match.hasMatch()) return;
                    const int start = match.captured(1).toInt();
                    const int end = match.captured(2).toInt();
                    requestedRanges.append(QString("%1-%2").arg(start).arg(end));
                    const QByteArray body = payload.mid(start, end - start + 1);
                    const QByteArray headers = "HTTP/1.1 206 Partial Content\r\nContent-Length: " + QByteArray::number(body.size()) +
                        "\r\nContent-Range: bytes " + QByteArray::number(start) + "-" + QByteArray::number(end) + "/16\r\nETag: \"pause-v1\"\r\nConnection: close\r\n\r\n";
                    socket->write(headers + body);
                    socket->disconnectFromHost();
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QNetworkAccessManager network;
        RangeDownloader downloader(&network, QUrl(QString("http://127.0.0.1:%1/model.bin").arg(server.serverPort())),
                                   temporary.filePath("model.part"), payload.size(), 2, {});
        QSignalSpy finished(&downloader, &RangeDownloader::finished);
        downloader.setPaused(true);
        downloader.start();
        QTest::qWait(50);
        QCOMPARE(requestedRanges.size(), 0);
        QTest::qWait(50);
        QCOMPARE(requestedRanges.size(), 0);
        downloader.setPaused(false);
        QVERIFY(finished.wait(3000));
        QVERIFY(finished.takeFirst()[0].toBool());
        QCOMPARE(requestedRanges.size(), 2);
        QFile downloaded(temporary.filePath("model.part"));
        QVERIFY(downloaded.open(QIODevice::ReadOnly));
        QCOMPARE(downloaded.readAll(), payload);
    }
    void rangeDownloaderPausesAnActiveChunkWithoutWritingBufferedBytes() {
        const QByteArray payload("abcdefghijklmnop");
        bool serverSentRemainder = false;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server, payload, &serverSentRemainder] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket, payload, &serverSentRemainder] {
                    const QByteArray request = socket->readAll();
                    const QRegularExpression rangePattern("Range: bytes=(\\d+)-(\\d+)", QRegularExpression::CaseInsensitiveOption);
                    const auto match = rangePattern.match(QString::fromLatin1(request));
                    if (!match.hasMatch()) return;
                    const int start = match.captured(1).toInt();
                    const int end = match.captured(2).toInt();
                    const int length = end - start + 1;
                    const QByteArray body = payload.mid(start, length);
                    const QByteArray headers = "HTTP/1.1 206 Partial Content\r\nContent-Length: " + QByteArray::number(length) +
                        "\r\nContent-Range: bytes " + QByteArray::number(start) + "-" + QByteArray::number(end) + "/16\r\nETag: \"active-pause-v1\"\r\nConnection: close\r\n\r\n";
                    if (length == 1) {
                        socket->write(headers + body);
                        socket->disconnectFromHost();
                    } else {
                        socket->write(headers + body.left(4));
                        socket->flush();
                        QTimer::singleShot(250, socket, [socket, body, &serverSentRemainder] {
                            socket->write(body.mid(4));
                            socket->flush();
                            serverSentRemainder = true;
                            socket->disconnectFromHost();
                        });
                    }
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QNetworkAccessManager network;
        RangeDownloader downloader(&network, QUrl(QString("http://127.0.0.1:%1/model.bin").arg(server.serverPort())),
                                   temporary.filePath("model.part"), payload.size(), 1, {});
        QSignalSpy finished(&downloader, &RangeDownloader::finished);
        downloader.start();
        QTRY_COMPARE_WITH_TIMEOUT(downloader.receivedBytes(), qint64(4), 3000);
        downloader.setPaused(true);
        QTest::qWait(350);
        QVERIFY(serverSentRemainder);
        QCOMPARE(downloader.receivedBytes(), qint64(4));
        downloader.setPaused(false);
        QVERIFY(finished.wait(3000));
        QVERIFY(finished.takeFirst()[0].toBool());
        QFile downloaded(temporary.filePath("model.part"));
        QVERIFY(downloaded.open(QIODevice::ReadOnly));
        QCOMPARE(downloaded.readAll(), payload);
    }
    void cancelRemovesPartialFileAfterWriterFinishes() {
        constexpr qint64 payloadSize = 8 * 1024 * 1024;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server] {
            while (auto *socket = server.nextPendingConnection()) {
                auto request = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::readyRead, socket, [socket, request] {
                    *request += socket->readAll();
                    if (socket->property("responseStarted").toBool() || !request->contains("\r\n\r\n")) return;
                    const QRegularExpression pattern("Range: bytes=(\\d+)-(\\d+)", QRegularExpression::CaseInsensitiveOption);
                    const auto match = pattern.match(QString::fromLatin1(*request));
                    if (!match.hasMatch()) return;
                    socket->setProperty("responseStarted", true);
                    const qint64 start = match.captured(1).toLongLong();
                    const qint64 end = match.captured(2).toLongLong();
                    socket->write("HTTP/1.1 206 Partial Content\r\nContent-Length: " + QByteArray::number(end - start + 1) +
                                  "\r\nContent-Range: bytes " + QByteArray::number(start) + "-" + QByteArray::number(end) +
                                  "/8388608\r\nETag: \"cancel-cleanup-v1\"\r\nConnection: close\r\n\r\n");
                    auto *timer = new QTimer(socket);
                    connect(timer, &QTimer::timeout, socket, [socket, timer, end, start] {
                        if (socket->bytesToWrite() > 256 * 1024) return;
                        const qint64 sent = socket->property("sentBytes").toLongLong();
                        const qint64 remaining = end - start + 1 - sent;
                        if (remaining <= 0) { timer->stop(); socket->disconnectFromHost(); return; }
                        const qint64 amount = qMin<qint64>(64 * 1024, remaining);
                        socket->write(QByteArray(int(amount), 'c'));
                        socket->setProperty("sentBytes", sent + amount);
                    });
                    timer->start(1);
                });
            }
        });

        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString path = temporary.filePath("cancel.part");
        QNetworkAccessManager network;
        RangeDownloader downloader(&network, QUrl(QString("http://127.0.0.1:%1/model.bin").arg(server.serverPort())),
                                   path, payloadSize, 1, {});
        QSignalSpy finished(&downloader, &RangeDownloader::finished);
        downloader.start();
        QTRY_VERIFY_WITH_TIMEOUT(downloader.receivedBytes() >= 256 * 1024, 5000);
        downloader.cancel();
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 5000);
        const auto result = finished.takeFirst();
        QVERIFY(!result[0].toBool());
        QVERIFY(result[2].toBool());
        QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(path), 5000);
        QVERIFY(!QFileInfo::exists(path + ".chunks.json"));
    }
    void throttledRangeDownloadKeepsProgressLiveAcrossPause() {
        constexpr qint64 payloadSize = 1024 * 1024;
        const QByteArray payload(int(payloadSize), 's');
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server, payload] {
            while (auto *socket = server.nextPendingConnection()) {
                auto request = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::readyRead, socket, [socket, request, payload] {
                    *request += socket->readAll();
                    if (socket->property("responseStarted").toBool() || !request->contains("\r\n\r\n")) return;
                    const QRegularExpression pattern("Range: bytes=(\\d+)-(\\d+)", QRegularExpression::CaseInsensitiveOption);
                    const auto match = pattern.match(QString::fromLatin1(*request));
                    if (!match.hasMatch()) return;
                    socket->setProperty("responseStarted", true);
                    const qint64 start = match.captured(1).toLongLong();
                    const qint64 end = match.captured(2).toLongLong();
                    const QByteArray body = payload.mid(start, end - start + 1);
                    socket->write("HTTP/1.1 206 Partial Content\r\nContent-Length: " + QByteArray::number(body.size()) +
                                  "\r\nContent-Range: bytes " + QByteArray::number(start) + "-" + QByteArray::number(end) +
                                  "/1048576\r\nETag: \"throttled-v1\"\r\nConnection: close\r\n\r\n");
                    auto *timer = new QTimer(socket);
                    auto offset = std::make_shared<qint64>(0);
                    connect(timer, &QTimer::timeout, socket, [socket, timer, offset, body] {
                        const qint64 remaining = body.size() - *offset;
                        if (remaining <= 0) { timer->stop(); socket->disconnectFromHost(); return; }
                        const qint64 amount = qMin<qint64>(8192, remaining);
                        socket->write(body.constData() + *offset, amount);
                        socket->flush();
                        *offset += amount;
                    });
                    timer->start(20);
                });
            }
        });

        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QNetworkAccessManager network;
        RangeDownloader downloader(&network, QUrl(QString("http://127.0.0.1:%1/throttled.bin").arg(server.serverPort())),
                                   temporary.filePath("throttled.part"), payloadSize, 1, {});
        QSignalSpy finished(&downloader, &RangeDownloader::finished);
        QSignalSpy progress(&downloader, &RangeDownloader::progress);
        downloader.start();
        QTRY_VERIFY_WITH_TIMEOUT(downloader.receivedBytes() >= 128 * 1024, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(progress.size() >= 2, 3000);
        downloader.setPaused(true);
        const qint64 pausedBytes = downloader.receivedBytes();
        const int pausedProgressCount = progress.size();
        QTest::qWait(300);
        const qint64 settledBytes = downloader.receivedBytes();
        const int settledProgressCount = progress.size();
        QVERIFY(settledBytes <= pausedBytes + 8192);
        QTest::qWait(800);
        QCOMPARE(downloader.receivedBytes(), settledBytes);
        QVERIFY(progress.size() > qMax(pausedProgressCount, settledProgressCount));
        downloader.setPaused(false);
        QVERIFY(finished.wait(5000));
        QVERIFY(finished.takeFirst()[0].toBool());
        QVERIFY(progress.size() >= 3);
        QFile completed(temporary.filePath("throttled.part"));
        QVERIFY(completed.open(QIODevice::ReadOnly));
        QCOMPARE(completed.readAll(), payload);
    }
    void loopbackLargeRangeDownloadExercisesDiskWritebackBatches() {
        constexpr qint64 payloadSize = 96 * 1024 * 1024;
        constexpr qint64 segmentSize = payloadSize / 2;
        QStringList requestedRanges;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server, &requestedRanges] {
            while (auto *socket = server.nextPendingConnection()) {
                auto request = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::readyRead, socket, [socket, request, &requestedRanges] {
                    *request += socket->readAll();
                    if (socket->property("responseStarted").toBool() || !request->contains("\r\n\r\n")) return;
                    const QRegularExpression pattern("Range: bytes=(\\d+)-(\\d+)", QRegularExpression::CaseInsensitiveOption);
                    const auto match = pattern.match(QString::fromLatin1(*request));
                    if (!match.hasMatch()) return;
                    socket->setProperty("responseStarted", true);
                    const qint64 start = match.captured(1).toLongLong();
                    const qint64 end = match.captured(2).toLongLong();
                    requestedRanges.append(QString("%1-%2").arg(start).arg(end));
                    socket->write("HTTP/1.1 206 Partial Content\r\nContent-Length: " + QByteArray::number(end - start + 1) +
                                  "\r\nContent-Range: bytes " + QByteArray::number(start) + "-" + QByteArray::number(end) +
                                  "/100663296\r\nETag: \"disk-pressure-v1\"\r\nConnection: close\r\n\r\n");
                    auto *timer = new QTimer(socket);
                    auto offset = std::make_shared<qint64>(0);
                    connect(timer, &QTimer::timeout, socket, [socket, timer, offset, end, start] {
                        const qint64 remaining = end - start + 1 - *offset;
                        if (remaining <= 0) { timer->stop(); socket->disconnectFromHost(); return; }
                        if (socket->bytesToWrite() > 256 * 1024) return;
                        const qint64 amount = qMin<qint64>(32 * 1024, remaining);
                        socket->write(QByteArray(int(amount), 'd'));
                        *offset += amount;
                    });
                    timer->start(4);
                });
            }
        });

        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString path = temporary.filePath("disk-pressure.part");
        QNetworkAccessManager network;
        RangeDownloader downloader(&network, QUrl(QString("http://127.0.0.1:%1/large.bin").arg(server.serverPort())),
                                   path, payloadSize, 2, {});
        QSignalSpy finished(&downloader, &RangeDownloader::finished);
        QTimer uiHeartbeat;
        int heartbeatTicks = 0;
        connect(&uiHeartbeat, &QTimer::timeout, this, [&heartbeatTicks] { ++heartbeatTicks; });
        uiHeartbeat.start(10);
        downloader.start();
        QTRY_VERIFY_WITH_TIMEOUT(downloader.receivedBytes() > 0, 5000);
        const int ticksBeforeWait = heartbeatTicks;
        QTest::qWait(100);
        QVERIFY(heartbeatTicks >= ticksBeforeWait + 5);
        QVERIFY(finished.wait(30000));
        uiHeartbeat.stop();
        QVERIFY(finished.takeFirst()[0].toBool());
        QCOMPARE(requestedRanges.size(), 2);
        QCOMPARE(requestedRanges, QStringList({QString("0-%1").arg(segmentSize - 1),
                                               QString("%1-%2").arg(segmentSize).arg(payloadSize - 1)}));
        QFile downloaded(path);
        QVERIFY(downloaded.open(QIODevice::ReadOnly));
        QCOMPARE(downloaded.size(), payloadSize);
        QCryptographicHash actual(QCryptographicHash::Sha256);
        while (!downloaded.atEnd()) actual.addData(downloaded.read(1024 * 1024));
        QCryptographicHash expected(QCryptographicHash::Sha256);
        const QByteArray block(1024 * 1024, 'd');
        for (int i = 0; i < 96; ++i) expected.addData(block);
        QCOMPARE(actual.result(), expected.result());
    }
    void rangeDownloaderRetriesOnlyTheInterruptedChunk() {
        const QByteArray payload("abcdefghijklmnop");
        QHash<QString, int> attempts;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server, payload, &attempts] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket, payload, &attempts] {
                    const QByteArray request = socket->readAll();
                    const QRegularExpression rangePattern("Range: bytes=(\\d+)-(\\d+)", QRegularExpression::CaseInsensitiveOption);
                    const auto match = rangePattern.match(QString::fromLatin1(request));
                    if (!match.hasMatch()) return;
                    const int start = match.captured(1).toInt();
                    const int end = match.captured(2).toInt();
                    const QString key = QString("%1-%2").arg(start).arg(end);
                    ++attempts[key];
                    if (start == 0 && attempts[key] == 1) {
                        socket->write("HTTP/1.1 206 Partial Content\r\nContent-Length: 8\r\nContent-Range: bytes 0-7/16\r\nETag: \"retry-v1\"\r\nConnection: close\r\n\r\nabc");
                    } else {
                        const QByteArray body = payload.mid(start, end - start + 1);
                        const QByteArray headers = "HTTP/1.1 206 Partial Content\r\nContent-Length: " + QByteArray::number(body.size()) +
                            "\r\nContent-Range: bytes " + QByteArray::number(start) + "-" + QByteArray::number(end) + "/16\r\nETag: \"retry-v1\"\r\nConnection: close\r\n\r\n";
                        socket->write(headers + body);
                    }
                    socket->disconnectFromHost();
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QNetworkAccessManager network;
        RangeDownloader downloader(&network, QUrl(QString("http://127.0.0.1:%1/model.bin").arg(server.serverPort())),
                                   temporary.filePath("model.part"), payload.size(), 2, {});
        QSignalSpy finished(&downloader, &RangeDownloader::finished);
        downloader.start();
        QVERIFY(finished.wait(5000));
        const QList<QVariant> result = finished.takeFirst();
        QVERIFY(result[0].toBool());
        QCOMPARE(attempts.value("0-7"), 1);
        QCOMPARE(attempts.value("3-7"), 1);
        QCOMPARE(attempts.value("8-15"), 1);
        QFile downloaded(temporary.filePath("model.part"));
        QVERIFY(downloaded.open(QIODevice::ReadOnly));
        QCOMPARE(downloaded.readAll(), payload);
    }
    void rangeDownloaderRetriesThroughProxyAfterProxySwitch() {
        const QByteArray payload("proxy-switch-ok");
        QTcpServer firstProxy;
        QTcpServer secondProxy;
        QVERIFY(firstProxy.listen(QHostAddress::LocalHost, 0));
        QVERIFY(secondProxy.listen(QHostAddress::LocalHost, 0));
        QNetworkAccessManager network;
        network.setProxy(QNetworkProxy(QNetworkProxy::HttpProxy, QStringLiteral("127.0.0.1"),
                                       firstProxy.serverPort()));
        int firstProxyRequests = 0;
        int secondProxyRequests = 0;
        connect(&firstProxy, &QTcpServer::newConnection, &firstProxy,
                [&firstProxy, &network, &secondProxy, &firstProxyRequests] {
            while (auto *socket = firstProxy.nextPendingConnection()) {
                auto request = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::readyRead, socket,
                        [socket, request, &network, &secondProxy, &firstProxyRequests] {
                    *request += socket->readAll();
                    if (!request->contains("\r\n\r\n") || socket->property("answered").toBool()) return;
                    socket->setProperty("answered", true);
                    ++firstProxyRequests;
                    network.setProxy(QNetworkProxy(QNetworkProxy::HttpProxy, QStringLiteral("127.0.0.1"),
                                                   secondProxy.serverPort()));
                    socket->write("HTTP/1.1 206 Partial Content\r\nContent-Length: 15\r\n"
                                  "Content-Range: bytes 0-14/15\r\nETag: \"proxy-v1\"\r\n"
                                  "Connection: close\r\n\r\nproxy");
                    socket->disconnectFromHost();
                });
            }
        });
        connect(&secondProxy, &QTcpServer::newConnection, &secondProxy,
                [&secondProxy, payload, &secondProxyRequests] {
            while (auto *socket = secondProxy.nextPendingConnection()) {
                auto request = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::readyRead, socket,
                        [socket, request, payload, &secondProxyRequests] {
                    *request += socket->readAll();
                    if (!request->contains("\r\n\r\n") || socket->property("answered").toBool()) return;
                    socket->setProperty("answered", true);
                    ++secondProxyRequests;
                    const QRegularExpression rangePattern("Range: bytes=(\\d+)-(\\d+)",
                                                          QRegularExpression::CaseInsensitiveOption);
                    const auto match = rangePattern.match(QString::fromLatin1(*request));
                    if (!match.hasMatch()) return;
                    const int start = match.captured(1).toInt();
                    const int end = match.captured(2).toInt();
                    const QByteArray body = payload.mid(start, end - start + 1);
                    socket->write("HTTP/1.1 206 Partial Content\r\nContent-Length: " +
                                  QByteArray::number(body.size()) + "\r\nContent-Range: bytes " +
                                  QByteArray::number(start) + "-" + QByteArray::number(end) +
                                  "/15\r\nETag: \"proxy-v1\"\r\nConnection: close\r\n\r\n" + body);
                    socket->disconnectFromHost();
                });
            }
        });

        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        RangeDownloader downloader(&network, QUrl("http://origin.example/model.bin"),
                                   temporary.filePath("proxy-switch.part"), payload.size(), 1, {});
        QSignalSpy finished(&downloader, &RangeDownloader::finished);
        downloader.start();
        QVERIFY(finished.wait(5000));
        const auto result = finished.takeFirst();
        QVERIFY2(result[0].toBool(), qPrintable(result[3].toString()));
        QCOMPARE(firstProxyRequests, 1);
        QCOMPARE(secondProxyRequests, 1);
        QFile downloaded(temporary.filePath("proxy-switch.part"));
        QVERIFY(downloaded.open(QIODevice::ReadOnly));
        QCOMPARE(downloaded.readAll(), payload);
    }
    void rangeDownloaderBacksOffAfterRateLimitResponse() {
        const QByteArray payload("rate-limit-ok!!");
        int attempts = 0;
        qint64 firstRequestMs = -1;
        qint64 secondRequestMs = -1;
        QElapsedTimer elapsed;
        elapsed.start();
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server, payload, &attempts, &firstRequestMs, &secondRequestMs, &elapsed] {
            while (auto *socket = server.nextPendingConnection()) {
                auto request = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::readyRead, socket, [socket, request, payload, &attempts, &firstRequestMs, &secondRequestMs, &elapsed] {
                    *request += socket->readAll();
                    if (!request->contains("\r\n\r\n") || socket->property("answered").toBool()) return;
                    socket->setProperty("answered", true);
                    ++attempts;
                    if (attempts == 1) {
                        firstRequestMs = elapsed.elapsed();
                        socket->write("HTTP/1.1 429 Too Many Requests\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                    } else {
                        secondRequestMs = elapsed.elapsed();
                        socket->write("HTTP/1.1 206 Partial Content\r\nContent-Length: 15\r\nContent-Range: bytes 0-14/15\r\n"
                                      "ETag: \"rate-limit-v1\"\r\nConnection: close\r\n\r\n" + payload);
                    }
                    socket->disconnectFromHost();
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QNetworkAccessManager network;
        RangeDownloader downloader(&network, QUrl(QString("http://127.0.0.1:%1/rate-limit.bin").arg(server.serverPort())),
                                   temporary.filePath("rate-limit.part"), payload.size(), 1, {});
        QSignalSpy finished(&downloader, &RangeDownloader::finished);
        QSignalSpy throttled(&downloader, &RangeDownloader::throttled);
        downloader.start();
        QVERIFY(finished.wait(5000));
        QVERIFY(finished.takeFirst()[0].toBool());
        QCOMPARE(attempts, 2);
        QCOMPARE(throttled.size(), 1);
        QCOMPARE(throttled.first()[0].toInt(), 429);
        QCOMPARE(throttled.first()[1].toInt(), 1);
        QCOMPARE(throttled.first()[2].toString(), QString("127.0.0.1"));
        QVERIFY(secondRequestMs - firstRequestMs >= 900);
        QFile downloaded(temporary.filePath("rate-limit.part"));
        QVERIFY(downloaded.open(QIODevice::ReadOnly));
        QCOMPARE(downloaded.readAll(), payload);
    }
    void rangeDownloaderRejectsBodyLargerThanRequestedRange() {
        const QByteArray payload("abcdefghijklmnop");
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server, payload] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket, payload] {
                    const QByteArray request = socket->readAll();
                    const QRegularExpression rangePattern("Range: bytes=(\\d+)-(\\d+)", QRegularExpression::CaseInsensitiveOption);
                    const auto match = rangePattern.match(QString::fromLatin1(request));
                    if (!match.hasMatch()) return;
                    const int start = match.captured(1).toInt();
                    const int end = match.captured(2).toInt();
                    const QByteArray body = (start == 0 && end == 0) ? payload.left(1) :
                        (start == 0 ? QByteArray("abcdefghXX") : payload.mid(start, end - start + 1));
                    const QByteArray headers = "HTTP/1.1 206 Partial Content\r\nContent-Length: " + QByteArray::number(body.size()) +
                        "\r\nContent-Range: bytes " + QByteArray::number(start) + "-" + QByteArray::number(end) + "/16\r\nETag: \"oversize-v1\"\r\nConnection: close\r\n\r\n";
                    socket->write(headers + body);
                    socket->disconnectFromHost();
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QNetworkAccessManager network;
        RangeDownloader downloader(&network, QUrl(QString("http://127.0.0.1:%1/model.bin").arg(server.serverPort())),
                                   temporary.filePath("model.part"), payload.size(), 2, {});
        QSignalSpy finished(&downloader, &RangeDownloader::finished);
        downloader.start();
        QVERIFY(finished.wait(3000));
        const QList<QVariant> result = finished.takeFirst();
        QVERIFY(!result[0].toBool());
        QVERIFY(!result[1].toBool());
        QVERIFY(!result[2].toBool());
        QVERIFY(result[3].toString().contains("超过请求的字节区间"));
    }
    void rangeDownloaderRestartsChunksWhenRemoteEtagChanges() {
        const QByteArray payload("fresh-file-data!");
        QStringList requestedRanges;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server, payload, &requestedRanges] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket, payload, &requestedRanges] {
                    const QByteArray request = socket->readAll();
                    const QRegularExpression rangePattern("Range: bytes=(\\d+)-(\\d+)", QRegularExpression::CaseInsensitiveOption);
                    const auto match = rangePattern.match(QString::fromLatin1(request));
                    if (!match.hasMatch()) return;
                    const int start = match.captured(1).toInt();
                    const int end = match.captured(2).toInt();
                    requestedRanges.append(QString("%1-%2").arg(start).arg(end));
                    const QByteArray body = payload.mid(start, end - start + 1);
                    const QByteArray headers = "HTTP/1.1 206 Partial Content\r\nContent-Length: " + QByteArray::number(body.size()) +
                        "\r\nContent-Range: bytes " + QByteArray::number(start) + "-" + QByteArray::number(end) + "/16\r\nETag: \"fresh-v2\"\r\nConnection: close\r\n\r\n";
                    socket->write(headers + body);
                    socket->disconnectFromHost();
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString partialPath = temporary.filePath("model.part");
        QFile partial(partialPath);
        QVERIFY(partial.open(QIODevice::WriteOnly));
        QCOMPARE(partial.write("stale-old-data!!"), qint64(16));
        partial.close();
        QJsonArray progress;
        progress.append(8);
        progress.append(0);
        QJsonObject state;
        state.insert("size", 16);
        state.insert("threads", 2);
        state.insert("etag", "\"stale-v1\"");
        state.insert("progress", progress);
        QFile stateFile(partialPath + ".chunks.json");
        QVERIFY(stateFile.open(QIODevice::WriteOnly));
        const QByteArray stateBytes = QJsonDocument(state).toJson(QJsonDocument::Compact);
        QCOMPARE(stateFile.write(stateBytes), qint64(stateBytes.size()));
        stateFile.close();

        QNetworkAccessManager network;
        RangeDownloader downloader(&network, QUrl(QString("http://127.0.0.1:%1/model.bin").arg(server.serverPort())),
                                   partialPath, payload.size(), 2, {});
        QSignalSpy finished(&downloader, &RangeDownloader::finished);
        downloader.start();
        QVERIFY(finished.wait(5000));
        QVERIFY(finished.takeFirst()[0].toBool());
        QCOMPARE(requestedRanges, QStringList({"0-7", "8-15"}));
        QVERIFY(partial.open(QIODevice::ReadOnly));
        QCOMPARE(partial.readAll(), payload);
    }
    void rangeDownloaderDoesNotReuseChunksForDifferentUrlWithSameEtag() {
        const QByteArray payload("current-file-v2!");
        QStringList requestedRanges;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server, payload, &requestedRanges] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket, payload, &requestedRanges] {
                    const QByteArray request = socket->readAll();
                    const QRegularExpression rangePattern("Range: bytes=(\\d+)-(\\d+)", QRegularExpression::CaseInsensitiveOption);
                    const auto match = rangePattern.match(QString::fromLatin1(request));
                    if (!match.hasMatch()) return;
                    const int start = match.captured(1).toInt();
                    const int end = match.captured(2).toInt();
                    requestedRanges.append(QString("%1-%2").arg(start).arg(end));
                    const QByteArray body = payload.mid(start, end - start + 1);
                    const QByteArray headers = "HTTP/1.1 206 Partial Content\r\nContent-Length: " + QByteArray::number(body.size()) +
                        "\r\nContent-Range: bytes " + QByteArray::number(start) + "-" + QByteArray::number(end) + "/16\r\nETag: \"same-v1\"\r\nConnection: close\r\n\r\n";
                    socket->write(headers + body);
                    socket->disconnectFromHost();
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString partialPath = temporary.filePath("model.part");
        QFile partial(partialPath);
        QVERIFY(partial.open(QIODevice::WriteOnly));
        QCOMPARE(partial.write(QByteArray(16, 'o')), qint64(16));
        partial.close();
        QJsonArray progress;
        progress.append(8);
        progress.append(0);
        QJsonObject state;
        state.insert("size", 16);
        state.insert("threads", 2);
        state.insert("etag", "\"same-v1\"");
        const QUrl oldUrl(QString("http://127.0.0.1:%1/old.bin").arg(server.serverPort()));
        state.insert("urlHash", QString::fromLatin1(QCryptographicHash::hash(oldUrl.toString(QUrl::FullyEncoded).toUtf8(), QCryptographicHash::Sha256).toHex()));
        state.insert("progress", progress);
        QFile stateFile(partialPath + ".chunks.json");
        QVERIFY(stateFile.open(QIODevice::WriteOnly));
        const QByteArray stateBytes = QJsonDocument(state).toJson(QJsonDocument::Compact);
        QCOMPARE(stateFile.write(stateBytes), qint64(stateBytes.size()));
        stateFile.close();

        QNetworkAccessManager network;
        RangeDownloader downloader(&network, QUrl(QString("http://127.0.0.1:%1/model.bin").arg(server.serverPort())),
                                   partialPath, payload.size(), 2, {});
        QSignalSpy finished(&downloader, &RangeDownloader::finished);
        downloader.start();
        QVERIFY(finished.wait(5000));
        QVERIFY(finished.takeFirst()[0].toBool());
        QCOMPARE(requestedRanges, QStringList({"0-7", "8-15"}));
        QVERIFY(partial.open(QIODevice::ReadOnly));
        QCOMPARE(partial.readAll(), payload);
    }
    void mainWindowUsesParallelRangesForConfiguredLargeFiles() {
        const QByteArray payload(1024 * 1024, 'z');
        int rangeRequests = 0;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server, payload, &rangeRequests] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket, payload, &rangeRequests] {
                    const QByteArray request = socket->readAll();
                    if (request.startsWith("HEAD ")) {
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: 1048576\r\nContent-Type: application/octet-stream\r\nConnection: close\r\n\r\n");
                        socket->disconnectFromHost();
                        return;
                    }
                    const QRegularExpression rangePattern("Range: bytes=(\\d+)-(\\d+)", QRegularExpression::CaseInsensitiveOption);
                    const auto match = rangePattern.match(QString::fromLatin1(request));
                    if (!match.hasMatch()) return;
                    ++rangeRequests;
                    const qint64 start = match.captured(1).toLongLong();
                    const qint64 end = match.captured(2).toLongLong();
                    const QByteArray body = payload.mid(start, end - start + 1);
                    const QByteArray headers = "HTTP/1.1 206 Partial Content\r\nContent-Length: " + QByteArray::number(body.size()) +
                        "\r\nContent-Range: bytes " + QByteArray::number(start) + "-" + QByteArray::number(end) + "/1048576\r\nETag: \"large-v1\"\r\nContent-Type: application/octet-stream\r\nConnection: close\r\n\r\n";
                    socket->write(headers + body);
                    socket->disconnectFromHost();
                });
            }
        });

        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        MainWindow window;
        auto *directory = window.findChild<QLineEdit*>("downloadDirectory");
        auto *chunkThreads = window.findChild<QSpinBox*>("chunkThreads");
        QLineEdit *input = nullptr;
        for (auto *line : window.findChildren<QLineEdit*>())
            if (line->placeholderText().contains("粘贴")) input = line;
        auto *files = window.findChild<QTableWidget*>("fileTable");
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        QVERIFY(directory && chunkThreads && input && files && tasks);
        directory->setText(temporary.path());
        chunkThreads->setValue(2);
        input->setText(QString("http://127.0.0.1:%1/large.bin").arg(server.serverPort()));
        QVERIFY(QMetaObject::invokeMethod(&window, "resolve", Qt::DirectConnection));
        QTRY_COMPARE_WITH_TIMEOUT(files->rowCount(), 1, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(files->rowCount() > 0 && files->item(0, 2) &&
                                 files->item(0, 2)->text() == QString("1.00 MB"), 3000);
        qobject_cast<QCheckBox*>(files->cellWidget(0, 0))->setChecked(true);
        QVERIFY(QMetaObject::invokeMethod(&window, "download", Qt::DirectConnection));
        QTRY_COMPARE_WITH_TIMEOUT(tasks->rowCount(), 1, 3000);
        QTRY_COMPARE_WITH_TIMEOUT(tasks->item(0, 3)->text(), QString("完成"), 8000);
        QVERIFY(rangeRequests >= 2); // two parallel chunks, without a serial probe
        QFile downloaded(tasks->item(0, 4)->text());
        QVERIFY(downloaded.open(QIODevice::ReadOnly));
        QCOMPARE(downloaded.readAll(), payload);
    }
    void multipleChunkedFilesStayWithinGlobalRequestLimit() {
        const QByteArray payload(1024 * 1024, 'g');
        int activeRequests = 0;
        int maximumActiveRequests = 0;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server,
                [&server, payload, &activeRequests, &maximumActiveRequests] {
            while (auto *socket = server.nextPendingConnection()) {
                const auto requestBytes = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::readyRead, socket,
                        [socket, payload, requestBytes, &activeRequests, &maximumActiveRequests] {
                    *requestBytes += socket->readAll();
                    if (!requestBytes->contains("\r\n\r\n")) return;
                    ++activeRequests;
                    maximumActiveRequests = qMax(maximumActiveRequests, activeRequests);
                    connect(socket, &QTcpSocket::disconnected, socket, [&activeRequests] { --activeRequests; });
                    const QByteArray request = *requestBytes;
                    const bool head = request.startsWith("HEAD ");
                    const QRegularExpression rangePattern("Range: bytes=(\\d+)-(\\d+)", QRegularExpression::CaseInsensitiveOption);
                    const auto match = rangePattern.match(QString::fromLatin1(request));
                    const int start = match.hasMatch() ? match.captured(1).toInt() : 0;
                    const int end = match.hasMatch() ? match.captured(2).toInt() : payload.size() - 1;
                    const QByteArray body = head ? QByteArray() : payload.mid(start, end - start + 1);
                    const QByteArray response = head
                        ? QByteArray("HTTP/1.1 200 OK\r\nContent-Length: 1048576\r\nContent-Type: application/octet-stream\r\nConnection: close\r\n\r\n")
                        : QByteArray("HTTP/1.1 206 Partial Content\r\nContent-Length: ") + QByteArray::number(body.size()) +
                          "\r\nContent-Range: bytes " + QByteArray::number(start) + "-" + QByteArray::number(end) +
                          "/1048576\r\nETag: \"global-v1\"\r\nContent-Type: application/octet-stream\r\nConnection: close\r\n\r\n" + body;
                    QTimer::singleShot(40, socket, [socket, response] {
                        socket->write(response);
                        socket->disconnectFromHost();
                    });
                });
            }
        });

        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        MainWindow window;
        auto *directory = window.findChild<QLineEdit*>("downloadDirectory");
        auto *threads = window.findChild<QSpinBox*>("chunkThreads");
        auto *files = window.findChild<QTableWidget*>("fileTable");
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        QLineEdit *input = nullptr;
        for (auto *line : window.findChildren<QLineEdit*>())
            if (line->placeholderText().contains("粘贴")) input = line;
        QVERIFY(directory && threads && files && tasks && input);
        directory->setText(temporary.path());
        threads->setValue(4);
        for (int i = 0; i < 3; ++i) {
            input->setText(QString("http://127.0.0.1:%1/model%2.bin").arg(server.serverPort()).arg(i));
            QVERIFY(QMetaObject::invokeMethod(&window, "resolve", Qt::DirectConnection));
            QTRY_VERIFY_WITH_TIMEOUT(files->rowCount() > 0 && files->item(0, 2) &&
                                     files->item(0, 2)->text() == QString("1.00 MB"), 3000);
            qobject_cast<QCheckBox*>(files->cellWidget(0, 0))->setChecked(true);
            QVERIFY(QMetaObject::invokeMethod(&window, "download", Qt::DirectConnection));
            QTRY_COMPARE_WITH_TIMEOUT(tasks->rowCount(), i + 1, 3000);
        }
        QTRY_COMPARE_WITH_TIMEOUT(tasks->rowCount(), 3, 3000);
        for (int row = 0; row < tasks->rowCount(); ++row)
            QTRY_VERIFY_WITH_TIMEOUT(tasks->item(row, 3) && tasks->item(row, 3)->text() == QString("完成"), 10000);
        QVERIFY(maximumActiveRequests <= window.effectiveRequestLimit(QThread::idealThreadCount()));
    }
    void failedChunkedTaskDoesNotBlockNextQueuedDownload() {
        const QByteArray largePayload(1024 * 1024, 'x');
        bool secondFileServed = false;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server, largePayload, &secondFileServed] {
            while (auto *socket = server.nextPendingConnection()) {
                const auto requestBytes = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::readyRead, socket, [socket, requestBytes, largePayload, &secondFileServed] {
                    *requestBytes += socket->readAll();
                    if (!requestBytes->contains("\r\n\r\n")) return;
                    const QByteArray firstLine = requestBytes->left(requestBytes->indexOf("\r\n"));
                    const QList<QByteArray> fields = firstLine.split(' ');
                    if (fields.size() < 2) return;
                    const bool secondFile = fields[1].contains("second.bin");
                    const bool head = fields[0] == "HEAD";
                    const qint64 size = secondFile ? 4 : largePayload.size();
                    if (head) {
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(size) +
                                      "\r\nContent-Type: application/octet-stream\r\nConnection: close\r\n\r\n");
                    } else if (secondFile) {
                        secondFileServed = true;
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: 4\r\nContent-Type: application/octet-stream\r\nConnection: close\r\n\r\ngood");
                    } else {
                        const QRegularExpression rangePattern("Range: bytes=(\\d+)-(\\d+)", QRegularExpression::CaseInsensitiveOption);
                        const auto match = rangePattern.match(QString::fromLatin1(*requestBytes));
                        if (!match.hasMatch()) {
                            socket->write("HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                        } else if (match.captured(1) == "0" && match.captured(2) == "0") {
                            socket->write("HTTP/1.1 206 Partial Content\r\nContent-Length: 1\r\nContent-Range: bytes 0-0/1048576\r\nETag: \"first-v1\"\r\nConnection: close\r\n\r\nx");
                        } else {
                            socket->write("HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                        }
                    }
                    socket->disconnectFromHost();
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        MainWindow window;
        auto *directory = window.findChild<QLineEdit*>("downloadDirectory");
        auto *concurrency = window.findChild<QSpinBox*>("fileConcurrency");
        auto *threads = window.findChild<QSpinBox*>("chunkThreads");
        auto *files = window.findChild<QTableWidget*>("fileTable");
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        QLineEdit *input = nullptr;
        for (auto *line : window.findChildren<QLineEdit*>())
            if (line->placeholderText().contains("粘贴")) input = line;
        QVERIFY(directory && concurrency && threads && files && tasks && input);
        directory->setText(temporary.path());
        concurrency->setValue(1);
        threads->setValue(2);
        input->setText(QString("http://127.0.0.1:%1/first.bin").arg(server.serverPort()));
        QVERIFY(QMetaObject::invokeMethod(&window, "resolve", Qt::DirectConnection));
        QTRY_VERIFY_WITH_TIMEOUT(files->rowCount() > 0 && files->item(0, 2) &&
                                 files->item(0, 2)->text() == QString("1.00 MB"), 3000);
        qobject_cast<QCheckBox*>(files->cellWidget(0, 0))->setChecked(true);
        QVERIFY(QMetaObject::invokeMethod(&window, "download", Qt::DirectConnection));
        QTRY_COMPARE_WITH_TIMEOUT(tasks->rowCount(), 1, 3000);

        input->setText(QString("http://127.0.0.1:%1/second.bin").arg(server.serverPort()));
        QVERIFY(QMetaObject::invokeMethod(&window, "resolve", Qt::DirectConnection));
        QTRY_VERIFY_WITH_TIMEOUT(files->rowCount() > 0 && files->item(0, 2) &&
                                 files->item(0, 2)->text() == QString("0.00 MB"), 3000);
        qobject_cast<QCheckBox*>(files->cellWidget(0, 0))->setChecked(true);
        QVERIFY(QMetaObject::invokeMethod(&window, "download", Qt::DirectConnection));

        QTRY_COMPARE_WITH_TIMEOUT(tasks->rowCount(), 2, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(tasks->item(0, 3) && tasks->item(0, 3)->text().contains("失败"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(tasks->item(1, 3) && tasks->item(1, 3)->text() == QString("完成"), 5000);
        QVERIFY(secondFileServed);
        QFile completed(tasks->item(1, 4)->text());
        QVERIFY(completed.open(QIODevice::ReadOnly));
        QCOMPARE(completed.readAll(), QByteArray("good"));
    }
    void mainWindowClosesCleanly() { MainWindow window; window.close(); }
    void mainWindowUsesBundledAijiIcon() {
        MainWindow window;
        QVERIFY(!window.windowIcon().isNull());
        QVERIFY(!window.windowIcon().pixmap(32, 32).isNull());
    }
    void skippingExistingFileDoesNotCountAsQueued() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                    const QByteArray request = socket->readAll();
                    if (!request.contains("\r\n\r\n")) return;
                    socket->write("HTTP/1.1 200 OK\r\nContent-Length: 4\r\nConnection: close\r\n\r\n");
                    socket->disconnectFromHost();
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        MainWindow window;
        auto *directory = window.findChild<QLineEdit*>("downloadDirectory");
        auto *files = window.findChild<QTableWidget*>("fileTable");
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        QLineEdit *input = nullptr;
        for (auto *line : window.findChildren<QLineEdit*>())
            if (line->placeholderText().contains("粘贴")) input = line;
        QVERIFY(directory && files && tasks && input);
        directory->setText(temporary.path());
        input->setText(QString("http://127.0.0.1:%1/existing.bin").arg(server.serverPort()));
        QVERIFY(QMetaObject::invokeMethod(&window, "resolve", Qt::DirectConnection));
        QTRY_COMPARE_WITH_TIMEOUT(files->rowCount(), 1, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(!files->item(0, 2)->text().contains("未知"), 3000);
        const QString destination = QDir(directory->text()).filePath("existing.bin");
        QFile existing(destination);
        QVERIFY(existing.open(QIODevice::WriteOnly));
        QCOMPARE(existing.write("old"), qint64(3));
        existing.close();
        qobject_cast<QCheckBox*>(files->cellWidget(0, 0))->setChecked(true);
        bool skipClicked = false;
        QTimer dialogPoll;
        dialogPoll.setInterval(10);
        connect(&dialogPoll, &QTimer::timeout, &window, [&skipClicked] {
            auto *dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!dialog) return;
            for (auto *button : dialog->buttons()) {
                if (button->text() == "跳过") {
                    skipClicked = true;
                    button->click();
                    return;
                }
            }
        });
        dialogPoll.start();
        QVERIFY(QMetaObject::invokeMethod(&window, "download", Qt::DirectConnection));
        QTRY_VERIFY_WITH_TIMEOUT(skipClicked, 3000);
        dialogPoll.stop();
        QCOMPARE(tasks->rowCount(), 0);
        QCOMPARE(window.findChild<QLabel*>("status")->text(), QString("请先选择文件。"));
        QFile check(destination);
        QVERIFY(check.open(QIODevice::ReadOnly));
        QCOMPARE(check.readAll(), QByteArray("old"));
    }
    void cancelStopsOnlyActiveDownloadAndRemovesPartialFile() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                    const QByteArray request = socket->readAll();
                    if (request.startsWith("HEAD ")) {
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: 1048576\r\nContent-Type: application/octet-stream\r\nConnection: close\r\n\r\n");
                        socket->disconnectFromHost();
                    } else if (request.startsWith("GET ")) {
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: 1048576\r\nContent-Type: application/octet-stream\r\nConnection: keep-alive\r\n\r\n");
                        socket->write(QByteArray(1024, 'x'));
                        socket->flush();
                    }
                });
            }
        });

        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        MainWindow window;
        auto *directory = window.findChild<QLineEdit*>("downloadDirectory");
        QLineEdit *input = nullptr;
        for (auto *line : window.findChildren<QLineEdit*>())
            if (line->placeholderText().contains("粘贴")) input = line;
        auto *files = window.findChild<QTableWidget*>("fileTable");
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        QVERIFY(directory && input && files && tasks);
        directory->setText(temporary.path());
        input->setText(QString("http://127.0.0.1:%1/model.bin").arg(server.serverPort()));
        QVERIFY(QMetaObject::invokeMethod(&window, "resolve", Qt::DirectConnection));
        QTRY_COMPARE_WITH_TIMEOUT(files->rowCount(), 1, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(files->cellWidget(0, 0) != nullptr, 3000);
        qobject_cast<QCheckBox*>(files->cellWidget(0, 0))->setChecked(true);
        QVERIFY(QMetaObject::invokeMethod(&window, "download", Qt::DirectConnection));
        QTRY_COMPARE_WITH_TIMEOUT(tasks->rowCount(), 1, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(tasks->item(0, 3)->text() == "下载中", 3000);
        const QString destination = tasks->item(0, 4)->text();
        auto *cancel = window.findChild<QPushButton*>("cancelDownloads");
        QVERIFY(cancel);
        cancel->click();
        QTRY_COMPARE_WITH_TIMEOUT(tasks->item(0, 3)->text(), QString("已取消"), 3000);
        QVERIFY(!QFileInfo::exists(destination));
        QVERIFY(!QFileInfo::exists(destination + ".part"));
    }
    void cancelPreventsScheduledAutomaticRetry() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        int getRequests = 0;
        connect(&server, &QTcpServer::newConnection, &server, [&server, &getRequests] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket, &getRequests] {
                    const QByteArray request = socket->readAll();
                    if (request.startsWith("HEAD ")) {
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: 4\r\nConnection: close\r\n\r\n");
                        socket->disconnectFromHost();
                    } else if (request.startsWith("GET ")) {
                        ++getRequests;
                        socket->write("HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                        socket->disconnectFromHost();
                    }
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        MainWindow window;
        auto *directory = window.findChild<QLineEdit*>("downloadDirectory");
        QLineEdit *input = nullptr;
        for (auto *line : window.findChildren<QLineEdit*>())
            if (line->placeholderText().contains("粘贴")) input = line;
        auto *files = window.findChild<QTableWidget*>("fileTable");
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        QVERIFY(directory && input && files && tasks);
        directory->setText(temporary.path());
        input->setText(QString("http://127.0.0.1:%1/retry.bin").arg(server.serverPort()));
        QVERIFY(QMetaObject::invokeMethod(&window, "resolve", Qt::DirectConnection));
        QTRY_COMPARE_WITH_TIMEOUT(files->rowCount(), 1, 3000);
        qobject_cast<QCheckBox*>(files->cellWidget(0, 0))->setChecked(true);
        QVERIFY(QMetaObject::invokeMethod(&window, "download", Qt::DirectConnection));
        QTRY_VERIFY_WITH_TIMEOUT(tasks->item(0, 3)->text().startsWith("等待自动重试"), 3000);
        window.findChild<QPushButton*>("cancelDownloads")->click();
        QTRY_COMPARE_WITH_TIMEOUT(tasks->item(0, 3)->text(), QString("已取消"), 3000);
        QTest::qWait(800);
        QCOMPARE(getRequests, 1);
    }
    void pauseStopsWritesAndResumeCompletesFile() {
        constexpr qint64 payloadSize = 512 * 1024;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                    const QByteArray request = socket->readAll();
                    if (request.startsWith("HEAD ")) {
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: 524288\r\nConnection: close\r\n\r\n");
                        socket->disconnectFromHost();
                    } else if (request.startsWith("GET ")) {
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: 524288\r\nContent-Type: application/octet-stream\r\nConnection: close\r\n\r\n");
                        auto *timer = new QTimer(socket);
                        const auto offset = std::make_shared<qint64>(0);
                        connect(timer, &QTimer::timeout, socket, [socket, timer, offset] {
                            const qint64 remaining = 512 * 1024 - *offset;
                            if (remaining <= 0) { timer->stop(); socket->disconnectFromHost(); return; }
                            const qint64 chunk = qMin<qint64>(8192, remaining);
                            socket->write(QByteArray(int(chunk), 'x'));
                            socket->flush();
                            *offset += chunk;
                        });
                        timer->start(2);
                    }
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        MainWindow window;
        auto *directory = window.findChild<QLineEdit*>("downloadDirectory");
        QLineEdit *input = nullptr;
        for (auto *line : window.findChildren<QLineEdit*>())
            if (line->placeholderText().contains("粘贴")) input = line;
        auto *files = window.findChild<QTableWidget*>("fileTable");
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        auto *pause = window.findChild<QPushButton*>("pauseDownloads");
        QVERIFY(directory && input && files && tasks && pause);
        directory->setText(temporary.path());
        input->setText(QString("http://127.0.0.1:%1/pause.bin").arg(server.serverPort()));
        QVERIFY(QMetaObject::invokeMethod(&window, "resolve", Qt::DirectConnection));
        QTRY_COMPARE_WITH_TIMEOUT(files->rowCount(), 1, 3000);
        qobject_cast<QCheckBox*>(files->cellWidget(0, 0))->setChecked(true);
        QVERIFY(QMetaObject::invokeMethod(&window, "download", Qt::DirectConnection));
        QTRY_COMPARE_WITH_TIMEOUT(tasks->rowCount(), 1, 3000);
        const QString destination = tasks->item(0, 4)->text();
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(destination + ".part"), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(destination + ".part").size() > 0, 3000);
        pause->click();
        QTRY_COMPARE_WITH_TIMEOUT(tasks->item(0, 3)->text(), QString("已暂停"), 3000);
        QFile partial(destination + ".part");
        QVERIFY(partial.size() > 0);
        const qint64 pausedSize = partial.size();
        QTest::qWait(100);
        QCOMPARE(partial.size(), pausedSize);
        pause->click();
        QTRY_COMPARE_WITH_TIMEOUT(tasks->item(0, 3)->text(), QString("完成"), 5000);
        QFile completed(destination);
        QVERIFY(completed.open(QIODevice::ReadOnly));
        QCOMPARE(completed.size(), payloadSize);
    }
    void resumesPartialFileOnlyWithMatchingEtagAndRange() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        bool sawRangeRequest = false;
        connect(&server, &QTcpServer::newConnection, &server, [&server, &sawRangeRequest] {
            while (auto *socket = server.nextPendingConnection()) {
                const auto requestBytes = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::readyRead, socket, [socket, requestBytes, &sawRangeRequest] {
                    *requestBytes += socket->readAll();
                    if (!requestBytes->contains("\r\n\r\n")) return;
                    if (requestBytes->startsWith("HEAD ")) {
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: 4\r\nETag: \"model-v1\"\r\nConnection: close\r\n\r\n");
                    } else if (requestBytes->startsWith("GET ")) {
                        sawRangeRequest = requestBytes->contains("Range: bytes=2-\r\n") &&
                                          requestBytes->contains("If-Range: \"model-v1\"\r\n");
                        socket->write("HTTP/1.1 206 Partial Content\r\nContent-Length: 2\r\nContent-Range: bytes 2-3/4\r\nETag: \"model-v1\"\r\nContent-Type: application/octet-stream\r\nConnection: close\r\n\r\nta");
                    }
                    socket->disconnectFromHost();
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString destination = temporary.filePath("resume.bin");
        QFile partial(destination + ".part");
        QVERIFY(partial.open(QIODevice::WriteOnly));
        QCOMPARE(partial.write("da"), qint64(2));
        partial.close();
        QFile etag(destination + ".part.etag");
        QVERIFY(etag.open(QIODevice::WriteOnly));
        QCOMPARE(etag.write("\"model-v1\""), qint64(10));
        etag.close();

        MainWindow window;
        auto *directory = window.findChild<QLineEdit*>("downloadDirectory");
        QLineEdit *input = nullptr;
        for (auto *line : window.findChildren<QLineEdit*>())
            if (line->placeholderText().contains("粘贴")) input = line;
        auto *files = window.findChild<QTableWidget*>("fileTable");
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        QVERIFY(directory && input && files && tasks);
        directory->setText(temporary.path());
        input->setText(QString("http://127.0.0.1:%1/resume.bin").arg(server.serverPort()));
        QVERIFY(QMetaObject::invokeMethod(&window, "resolve", Qt::DirectConnection));
        QTRY_COMPARE_WITH_TIMEOUT(files->rowCount(), 1, 3000);
        qobject_cast<QCheckBox*>(files->cellWidget(0, 0))->setChecked(true);
        QVERIFY(QMetaObject::invokeMethod(&window, "download", Qt::DirectConnection));
        QTRY_COMPARE_WITH_TIMEOUT(tasks->item(0, 3)->text(), QString("完成"), 3000);
        QVERIFY(sawRangeRequest);
        QFile completed(destination);
        QVERIFY(completed.open(QIODevice::ReadOnly));
        QCOMPARE(completed.readAll(), QByteArray("data"));
    }
    void serverIgnoringRangeRestartsFromZeroWithoutAppending() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        bool sawRangeRequest = false;
        connect(&server, &QTcpServer::newConnection, &server, [&server, &sawRangeRequest] {
            while (auto *socket = server.nextPendingConnection()) {
                const auto requestBytes = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::readyRead, socket, [socket, requestBytes, &sawRangeRequest] {
                    *requestBytes += socket->readAll();
                    if (!requestBytes->contains("\r\n\r\n")) return;
                    if (requestBytes->startsWith("HEAD ")) {
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: 5\r\nETag: \"old\"\r\nConnection: close\r\n\r\n");
                    } else if (requestBytes->startsWith("GET ")) {
                        sawRangeRequest = requestBytes->contains("Range: bytes=3-\r\n");
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: 5\r\nETag: \"new\"\r\nContent-Type: application/octet-stream\r\nConnection: close\r\n\r\nfresh");
                    }
                    socket->disconnectFromHost();
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString destination = temporary.filePath("fallback.bin");
        QFile partial(destination + ".part");
        QVERIFY(partial.open(QIODevice::WriteOnly));
        QCOMPARE(partial.write("old"), qint64(3));
        partial.close();
        QFile etag(destination + ".part.etag");
        QVERIFY(etag.open(QIODevice::WriteOnly));
        QCOMPARE(etag.write("\"old\""), qint64(5));
        etag.close();
        MainWindow window;
        auto *directory = window.findChild<QLineEdit*>("downloadDirectory");
        QLineEdit *input = nullptr;
        for (auto *line : window.findChildren<QLineEdit*>())
            if (line->placeholderText().contains("粘贴")) input = line;
        auto *files = window.findChild<QTableWidget*>("fileTable");
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        QVERIFY(directory && input && files && tasks);
        directory->setText(temporary.path());
        input->setText(QString("http://127.0.0.1:%1/fallback.bin").arg(server.serverPort()));
        QVERIFY(QMetaObject::invokeMethod(&window, "resolve", Qt::DirectConnection));
        QTRY_COMPARE_WITH_TIMEOUT(files->rowCount(), 1, 3000);
        qobject_cast<QCheckBox*>(files->cellWidget(0, 0))->setChecked(true);
        QVERIFY(QMetaObject::invokeMethod(&window, "download", Qt::DirectConnection));
        QTRY_COMPARE_WITH_TIMEOUT(tasks->item(0, 3)->text(), QString("完成"), 3000);
        QVERIFY(sawRangeRequest);
        QFile completed(destination);
        QVERIFY(completed.open(QIODevice::ReadOnly));
        QCOMPARE(completed.readAll(), QByteArray("fresh"));
    }
    void mismatchedContentRangeIsRejectedAndTemporaryFileRemoved() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server] {
            while (auto *socket = server.nextPendingConnection()) {
                const auto requestBytes = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::readyRead, socket, [socket, requestBytes] {
                    *requestBytes += socket->readAll();
                    if (!requestBytes->contains("\r\n\r\n")) return;
                    if (requestBytes->startsWith("HEAD ")) {
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: 4\r\nETag: \"v1\"\r\nConnection: close\r\n\r\n");
                    } else if (requestBytes->startsWith("GET ")) {
                        socket->write("HTTP/1.1 206 Partial Content\r\nContent-Length: 2\r\nContent-Range: bytes 1-2/4\r\nETag: \"v1\"\r\nConnection: close\r\n\r\nxx");
                    }
                    socket->disconnectFromHost();
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString destination = temporary.filePath("invalid-range.bin");
        QFile partial(destination + ".part");
        QVERIFY(partial.open(QIODevice::WriteOnly));
        QCOMPARE(partial.write("da"), qint64(2));
        partial.close();
        QFile etag(destination + ".part.etag");
        QVERIFY(etag.open(QIODevice::WriteOnly));
        QCOMPARE(etag.write("\"v1\""), qint64(4));
        etag.close();
        MainWindow window;
        auto *directory = window.findChild<QLineEdit*>("downloadDirectory");
        QLineEdit *input = nullptr;
        for (auto *line : window.findChildren<QLineEdit*>())
            if (line->placeholderText().contains("粘贴")) input = line;
        auto *files = window.findChild<QTableWidget*>("fileTable");
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        QVERIFY(directory && input && files && tasks);
        directory->setText(temporary.path());
        input->setText(QString("http://127.0.0.1:%1/invalid-range.bin").arg(server.serverPort()));
        QVERIFY(QMetaObject::invokeMethod(&window, "resolve", Qt::DirectConnection));
        QTRY_COMPARE_WITH_TIMEOUT(files->rowCount(), 1, 3000);
        qobject_cast<QCheckBox*>(files->cellWidget(0, 0))->setChecked(true);
        QVERIFY(QMetaObject::invokeMethod(&window, "download", Qt::DirectConnection));
        QTRY_VERIFY_WITH_TIMEOUT(tasks->item(0, 3)->text().startsWith("失败：服务器返回的 Content-Range"), 3000);
        QVERIFY(!QFileInfo::exists(destination));
        QVERIFY(!QFileInfo::exists(destination + ".part"));
        QVERIFY(!QFileInfo::exists(destination + ".part.etag"));
    }
    void completedDownloadShowsFilenameInStatus() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                    const QByteArray request = socket->readAll();
                    if (request.startsWith("HEAD ")) {
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: 4\r\nContent-Type: application/octet-stream\r\nConnection: close\r\n\r\n");
                        socket->disconnectFromHost();
                    } else if (request.startsWith("GET ")) {
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: 4\r\nContent-Type: application/octet-stream\r\nConnection: close\r\n\r\ndata");
                        socket->disconnectFromHost();
                    }
                });
            }
        });

        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        MainWindow window;
        auto *directory = window.findChild<QLineEdit*>("downloadDirectory");
        QLineEdit *input = nullptr;
        for (auto *line : window.findChildren<QLineEdit*>())
            if (line->placeholderText().contains("粘贴")) input = line;
        auto *files = window.findChild<QTableWidget*>("fileTable");
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        auto *status = window.findChild<QLabel*>("status");
        QVERIFY(directory && input && files && tasks && status);
        directory->setText(temporary.path());
        input->setText(QString("http://127.0.0.1:%1/complete.bin").arg(server.serverPort()));
        QVERIFY(QMetaObject::invokeMethod(&window, "resolve", Qt::DirectConnection));
        QTRY_COMPARE_WITH_TIMEOUT(files->rowCount(), 1, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(status->text().contains("文件信息已解析"), 3000);
        qobject_cast<QCheckBox*>(files->cellWidget(0, 0))->setChecked(true);
        QVERIFY(QMetaObject::invokeMethod(&window, "download", Qt::DirectConnection));
        QTRY_COMPARE_WITH_TIMEOUT(tasks->rowCount(), 1, 3000);
        QTRY_COMPARE_WITH_TIMEOUT(tasks->item(0, 3)->text(), QString("完成"), 3000);
        QCOMPARE(status->text(), QString("下载完成：complete.bin"));
        QFile downloaded(tasks->item(0, 4)->text());
        QVERIFY(downloaded.open(QIODevice::ReadOnly));
        QCOMPARE(downloaded.readAll(), QByteArray("data"));
    }
    void duplicateActiveDestinationIsNotQueuedAgain() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                    const QByteArray request = socket->readAll();
                    if (request.startsWith("HEAD ")) {
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: 4\r\nConnection: close\r\n\r\n");
                        socket->disconnectFromHost();
                    }
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        MainWindow window;
        auto *directory = window.findChild<QLineEdit*>("downloadDirectory");
        auto *files = window.findChild<QTableWidget*>("fileTable");
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        QLineEdit *input = nullptr;
        for (auto *line : window.findChildren<QLineEdit*>())
            if (line->placeholderText().contains("粘贴")) input = line;
        QVERIFY(directory && files && tasks && input);
        directory->setText(temporary.path());
        input->setText(QString("http://127.0.0.1:%1/model.bin").arg(server.serverPort()));
        QVERIFY(QMetaObject::invokeMethod(&window, "resolve", Qt::DirectConnection));
        QTRY_COMPARE_WITH_TIMEOUT(files->rowCount(), 1, 3000);
        qobject_cast<QCheckBox*>(files->cellWidget(0, 0))->setChecked(true);
        QVERIFY(QMetaObject::invokeMethod(&window, "download", Qt::DirectConnection));
        QTRY_COMPARE_WITH_TIMEOUT(tasks->rowCount(), 1, 3000);
        QTRY_COMPARE_WITH_TIMEOUT(tasks->item(0, 3)->text(), QString("下载中"), 3000);

        input->setText(QString("http://127.0.0.1:%1/model.bin").arg(server.serverPort()));
        QVERIFY(QMetaObject::invokeMethod(&window, "resolve", Qt::DirectConnection));
        QTRY_COMPARE_WITH_TIMEOUT(files->rowCount(), 1, 3000);
        qobject_cast<QCheckBox*>(files->cellWidget(0, 0))->setChecked(true);
        QVERIFY(QMetaObject::invokeMethod(&window, "download", Qt::DirectConnection));
        QCOMPARE(tasks->rowCount(), 1);
        QVERIFY(window.findChild<QLabel*>("status")->text().contains("目标路径已有未完成任务"));
        window.findChild<QPushButton*>("cancelDownloads")->click();
    }
    void retrySkipsDuplicateFailedDestinations() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                    if (socket->readAll().startsWith("GET ")) return;
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString destination = temporary.filePath("shared.bin");
        QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
        settings.beginWriteArray("downloadTasks", 2);
        for (int row = 0; row < 2; ++row) {
            settings.setArrayIndex(row);
            settings.setValue("name", QString("copy-%1.bin").arg(row));
            settings.setValue("source", "direct");
            settings.setValue("jobSource", "direct");
            settings.setValue("progress", "—");
            settings.setValue("state", "失败：可重试");
            settings.setValue("destination", destination);
            settings.setValue("transferred", "0 B / 4 B");
            settings.setValue("path", QString("copy-%1.bin").arg(row));
            settings.setValue("url", QString("http://127.0.0.1:%1/copy-%2.bin").arg(server.serverPort()).arg(row));
            settings.setValue("size", 4);
        }
        settings.endArray();
        settings.sync();
        MainWindow window;
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        auto *retry = window.findChild<QPushButton*>("allStartDownloads");
        QVERIFY(tasks && retry);
        retry->click();
        QTRY_VERIFY_WITH_TIMEOUT(
            (tasks->item(0, 3)->text() == "下载中" && tasks->item(1, 3)->text().startsWith("失败")) ||
            (tasks->item(1, 3)->text() == "下载中" && tasks->item(0, 3)->text().startsWith("失败")), 3000);
        QVERIFY(window.findChild<QLabel*>("status")->text().contains("重复目标已跳过"));
        window.findChild<QPushButton*>("cancelDownloads")->click();
    }
    void cancelAllMarksHashVerificationForDiscard() {
        MainWindow window;
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        auto *cancel = window.findChild<QPushButton*>("cancelDownloads");
        QVERIFY(tasks && cancel);
        tasks->insertRow(0);
        for (int column = 0; column < tasks->columnCount(); ++column)
            tasks->setItem(0, column, new QTableWidgetItem);
        tasks->item(0, 0)->setText("model.bin");
        tasks->item(0, 2)->setText("校验中");
        tasks->item(0, 3)->setText("校验中");
        tasks->item(0, 4)->setText("D:/models/model.bin");
        cancel->click();
        QCOMPARE(tasks->item(0, 3)->text(), QString("取消中"));
        QVERIFY(isActiveDownloadState(tasks->item(0, 3)->text()));
    }
    void verifiesDownloadedHashBeforePlacingFile() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                    if (!socket->readAll().startsWith("GET ")) return;
                    socket->write("HTTP/1.1 200 OK\r\nContent-Length: 4\r\nContent-Type: application/octet-stream\r\nConnection: close\r\n\r\ndata");
                    socket->disconnectFromHost();
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString correctHash = QString::fromLatin1(QCryptographicHash::hash("data", QCryptographicHash::Sha256).toHex());
        QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
        settings.beginWriteArray("downloadTasks", 2);
        for (int row = 0; row < 2; ++row) {
            settings.setArrayIndex(row);
            const QString name = row == 0 ? "valid.bin" : "corrupt.bin";
            settings.setValue("name", name);
            settings.setValue("source", "direct");
            settings.setValue("jobSource", "direct");
            settings.setValue("progress", "—");
            settings.setValue("state", "失败：待验证重试");
            settings.setValue("destination", temporary.filePath(name));
            settings.setValue("transferred", "0 B / 4 B");
            settings.setValue("path", name);
            settings.setValue("url", QString("http://127.0.0.1:%1/%2").arg(server.serverPort()).arg(name));
            settings.setValue("size", 4);
            settings.setValue("overwrite", false);
            settings.setValue("sha256", row == 0 ? correctHash : QString(64, '0'));
        }
        settings.endArray();
        settings.sync();

        MainWindow window;
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        auto *retry = window.findChild<QPushButton*>("allStartDownloads");
        QVERIFY(tasks && retry);
        QCOMPARE(tasks->rowCount(), 2);
        retry->click();
        QTRY_COMPARE_WITH_TIMEOUT(tasks->item(0, 3)->text(), QString("完成"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(tasks->item(1, 3)->text().contains("SHA-256 校验不匹配"), 5000);
        QCOMPARE(tasks->item(1, 2)->text(), QString("4 B / 4 B"));
        QFile valid(temporary.filePath("valid.bin"));
        QVERIFY(valid.open(QIODevice::ReadOnly));
        QCOMPARE(valid.readAll(), QByteArray("data"));
        QVERIFY(!QFileInfo::exists(temporary.filePath("corrupt.bin")));
        QVERIFY(!QFileInfo::exists(temporary.filePath("corrupt.bin.part")));
    }
    void mainWindowHasSeparatedNavigationPages() { QTemporaryDir temporary; QVERIFY(temporary.isValid()); QFile mainPy(temporary.filePath("main.py")); QVERIFY(mainPy.open(QIODevice::WriteOnly)); mainPy.close(); MainWindow window; window.comfyRoot_->setText(temporary.path()); auto *pages=window.findChild<QStackedWidget*>(); QVERIFY(pages); QCOMPARE(pages->count(),4); const auto nav=window.findChildren<QPushButton*>("nav"); QCOMPARE(nav.size(),4); nav[1]->click(); QCOMPARE(pages->currentIndex(),1); nav[2]->click(); QCOMPARE(pages->currentIndex(),2); QCOMPARE(window.findChild<QLabel*>("heading")->text(),QString("ComfyUI 插件")); nav[3]->click(); QCOMPARE(pages->currentIndex(),3); QCOMPARE(window.findChild<QLabel*>("heading")->text(),QString("设置")); }
    void missingComfyUiPathShowsModalBeforeOpeningSettings() {
        MainWindow window;
        window.comfyRoot_->clear();
        auto *pages=window.findChild<QStackedWidget*>();
        auto *pluginNav=window.findChildren<QPushButton*>("nav").value(2);
        QVERIFY(pages&&pluginNav);
        QTimer::singleShot(0,&window,[]{
            auto *dialog=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if(dialog&&dialog->text().contains("ComfyUI 根目录"))dialog->button(QMessageBox::Ok)->click();
        });
        pluginNav->click();
        QCOMPARE(pages->currentIndex(),3);
        QVERIFY(window.status_->text().contains("请在设置页配置 ComfyUI 目录"));
    }
    void taskActionsAreAboveTheTableAndIncludeGlobalStartAndDelete() {
        MainWindow window;
        window.resize(1280, 760);
        window.show();
        window.findChildren<QPushButton*>("nav")[1]->click();
        QCoreApplication::processEvents();
        auto *table = window.findChild<QTableWidget*>("taskTable");
        auto *start = window.findChild<QPushButton*>("allStartDownloads");
        auto *pauseSelected = window.findChild<QPushButton*>("pauseSelectedTasks");
        auto *remove = window.findChild<QPushButton*>("deleteAllTasks");
        auto *selectedStart = window.findChild<QPushButton*>("resumeSelectedTasks");
        auto *removeSelected = window.findChild<QPushButton*>("removeSelectedTasks");
        auto *clearFinished = window.findChild<QPushButton*>("clearFinishedTasks");
        auto *pauseAll = window.findChild<QPushButton*>("pauseDownloads");
        auto *cancelAll = window.findChild<QPushButton*>("cancelDownloads");
        auto *selectedLabel = window.findChild<QLabel*>("taskActionGroupLabel");
        const auto groupLabels = window.findChildren<QLabel*>("taskActionGroupLabel");
        QVERIFY(table && start && remove && pauseSelected && selectedStart && removeSelected && clearFinished && pauseAll && cancelAll);
        QCOMPARE(groupLabels.size(), 2);
        QVERIFY(selectedLabel);
        QCOMPARE(start->text(), QString("全部开始下载"));
        QCOMPARE(selectedLabel->text(), QString("批量操作"));
        QCOMPARE(pauseSelected->text(), QString("暂停任务"));
        QCOMPARE(selectedStart->text(), QString("继续/重试"));
        QCOMPARE(removeSelected->text(), QString("删除任务"));
        QVERIFY(start->mapTo(table->parentWidget(), QPoint(0, start->height())).y() < table->geometry().top());
        QVERIFY(remove->mapTo(table->parentWidget(), QPoint(0, remove->height())).y() < table->geometry().top());
        QVERIFY(groupLabels[0]->geometry().top() < groupLabels[1]->geometry().top());
        QVERIFY(groupLabels[1]->mapTo(table->parentWidget(), QPoint(0, groupLabels[1]->height())).y() < table->geometry().top());
        QVERIFY(pauseAll->geometry().left() > clearFinished->geometry().right());
        QVERIFY(pauseAll->geometry().left() - clearFinished->geometry().right() < 40);
        QVERIFY(cancelAll->geometry().left() > pauseAll->geometry().right());
        QVERIFY(cancelAll->geometry().left() - pauseAll->geometry().right() < 40);
    }
    void downloadWithoutSelectionStaysOnParsePageAndExplainsWhy() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        MainWindow window;
        auto *pages = window.findChild<QStackedWidget*>();
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        auto *folder = window.findChild<QLineEdit*>("downloadDirectory");
        auto *download = window.findChild<QPushButton*>("downloadSelectedFiles");
        QVERIFY(pages && tasks && folder && download);
        const QString originalFolder = folder->text();
        folder->setText(temporary.path());
        download->click();
        QCOMPARE(pages->currentIndex(), 0);
        QCOMPARE(tasks->rowCount(), 0);
        QCOMPARE(window.findChild<QLabel*>("status")->text(), QString("请先选择文件。"));
        folder->setText(originalFolder);
    }
    void selectedFileDownloadButtonCreatesAndShowsTask() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                    const QByteArray request = socket->readAll();
                    const bool head = request.startsWith("HEAD ");
                    socket->write(head
                        ? "HTTP/1.1 200 OK\r\nContent-Length: 4\r\nConnection: close\r\n\r\n"
                        : "HTTP/1.1 200 OK\r\nContent-Length: 4\r\nConnection: close\r\n\r\ntest");
                    socket->disconnectFromHost();
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        MainWindow window;
        auto *pages = window.findChild<QStackedWidget*>();
        auto *files = window.findChild<QTableWidget*>("fileTable");
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        auto *folder = window.findChild<QLineEdit*>("downloadDirectory");
        auto *download = window.findChild<QPushButton*>("downloadSelectedFiles");
        QLineEdit *input = nullptr;
        for (auto *line : window.findChildren<QLineEdit*>())
            if (line->placeholderText().contains("粘贴")) input = line;
        QVERIFY(pages && files && tasks && folder && download && input);
        folder->setText(temporary.path());
        input->setText(QString("http://127.0.0.1:%1/test.bin").arg(server.serverPort()));
        QVERIFY(QMetaObject::invokeMethod(&window, "resolve", Qt::DirectConnection));
        QTRY_COMPARE_WITH_TIMEOUT(files->rowCount(), 1, 3000);
        qobject_cast<QCheckBox*>(files->cellWidget(0, 0))->setChecked(true);
        download->click();
        QTRY_COMPARE_WITH_TIMEOUT(tasks->rowCount(), 1, 3000);
        QCOMPARE(tasks->item(0, 3)->text(), QString("排队中"));
        QCOMPARE(pages->currentIndex(), 1);
    }
    void settingsAreGroupedAndTransferControlsShareRows() {
        MainWindow window;
        window.resize(1160, 760);
        window.show();
        auto *pages = window.findChild<QStackedWidget*>();
        auto *scroll = window.findChild<QScrollArea*>("settingsScroll");
        auto *filesAtOnce = window.findChild<QSpinBox*>("fileConcurrency");
        auto *chunkThreads = window.findChild<QSpinBox*>("chunkThreads");
        QVERIFY(pages && scroll && filesAtOnce && chunkThreads);
        QCOMPARE(pages->count(), 4);
        QCOMPARE(window.findChildren<QWidget*>("settingsSection").size(), 5);
        QCOMPARE(window.findChildren<QWidget*>("settingsPanel").size(), 5);
        QVERIFY(window.findChild<QLineEdit*>("downloadDirectory")->minimumHeight() >= 40);
        pages->setCurrentIndex(3);
        QTRY_VERIFY(scroll->viewport()->width() > 0);
        QTRY_VERIFY(filesAtOnce->parentWidget()->width() > 0);
        for (auto *section : window.findChildren<QWidget*>("settingsSection")) {
            auto *copy = section->findChild<QWidget*>("settingsSectionCopy");
            auto *panel = section->findChild<QWidget*>("settingsPanel");
            QVERIFY(copy && panel);
            QVERIFY(copy->width() * 2 <= panel->width());
        }
        QCOMPARE(filesAtOnce->parentWidget()->parentWidget(), chunkThreads->parentWidget()->parentWidget());
        QVERIFY(filesAtOnce->parentWidget()->x() < chunkThreads->parentWidget()->x());
        QCOMPARE(filesAtOnce->parentWidget()->y(), chunkThreads->parentWidget()->y());
        QCOMPARE(window.findChild<QLineEdit*>("hfToken")->echoMode(), QLineEdit::Password);
    }
    void settingsFieldsAndThemeActionRemainVisible() {
        QSettings settings("AICraft","Downloader");
        struct SettingRestore {
            QSettings &settings;
            bool existed;
            QVariant value;
            ~SettingRestore() {
                if (existed) settings.setValue("autoInstallComfyDependencies", value);
                else settings.remove("autoInstallComfyDependencies");
                settings.sync();
            }
        } restore{settings, settings.contains("autoInstallComfyDependencies"), settings.value("autoInstallComfyDependencies")};
        settings.setValue("autoInstallComfyDependencies", false);
        settings.sync();
        MainWindow window;
        window.resize(900, 600);
        window.show();
        auto *scroll = window.findChild<QScrollArea*>("settingsScroll");
        auto *theme = window.findChild<QPushButton*>("themeToggle");
        auto *folder = window.findChild<QLineEdit*>("downloadDirectory");
        auto *comfyRoot = window.findChild<QLineEdit*>("comfyRootDirectory");
        auto *comfyPython = window.findChild<QLineEdit*>("comfyPythonPath");
        auto *autoDependencies = window.findChild<QCheckBox*>("autoInstallComfyDependencies");
        QVERIFY(scroll && theme && folder && comfyRoot && comfyPython && autoDependencies);
        QVERIFY(!autoDependencies->isChecked());
        QVERIFY(autoDependencies->styleSheet().isEmpty());
        auto *gitProxy=window.findChild<QCheckBox*>("gitProxyEnabled");
        QVERIFY(gitProxy);
        QVERIFY(gitProxy->styleSheet().isEmpty());
        autoDependencies->setChecked(true);
        QVERIFY(autoDependencies->isChecked());
        autoDependencies->setChecked(false);
        QVERIFY(theme->minimumHeight() >= 40);
        QVERIFY(folder->minimumHeight() >= 40);
        QVERIFY(!theme->text().isEmpty());
    }
    void gitProxySettingAppliesOnlyToAppGitArguments() {
        MainWindow window;
        auto *enabled=window.findChild<QCheckBox*>("gitProxyEnabled");
        auto *url=window.findChild<QLineEdit*>("gitProxyUrl");
        QVERIFY(enabled&&url);
        enabled->setChecked(false);
        url->setText("http://127.0.0.1:7897");
        const QStringList direct{"clone","https://github.com/a/b.git"};
        QCOMPARE(window.gitArguments(direct),direct);
        enabled->setChecked(true);
        QVERIFY(url->isEnabled());
        const auto proxied=window.gitArguments(direct);
        QCOMPARE(proxied.mid(0,2),QStringList({"-c","http.proxy=http://127.0.0.1:7897"}));
        QCOMPARE(proxied.mid(2),direct);
        url->setText("socks5://127.0.0.1:7897");
        QCOMPARE(window.gitArguments(direct),direct);
        enabled->setChecked(false);
    }
    void comfyPluginUtilitiesParseRepositoriesAndGitCloneCommands() {
        ComfyPluginUtils::Repository repository;
        QVERIFY(ComfyPluginUtils::parseRepository(
            "https://github.com/Graphify-Labs/graphify.git", repository));
        QCOMPARE(repository.name, QString("graphify"));
        QCOMPARE(repository.cloneUrl, QString("https://github.com/Graphify-Labs/graphify.git"));
        QVERIFY(ComfyPluginUtils::parseRepository(
            "  git clone https://gitlab.com/group/nodes.git  ", repository));
        QCOMPARE(repository.name, QString("nodes"));
        QCOMPARE(repository.cloneUrl, QString("https://gitlab.com/group/nodes.git"));

        QVERIFY(!ComfyPluginUtils::parseRepository("http://github.com/group/nodes", repository));
        QVERIFY(!repository.error.isEmpty());
        QVERIFY(!ComfyPluginUtils::parseRepository("https://evil.example/group/nodes", repository));
        QVERIFY(!ComfyPluginUtils::parseRepository("https://user@github.com/group/nodes", repository));
        QVERIFY(!ComfyPluginUtils::parseRepository("https://github.com/group/nodes?tab=readme", repository));
    }
    void comfyPluginUtilitiesScopeProxyArgumentsAndFindRequirements() {
        const QStringList command{"clone", "https://github.com/group/plugin.git"};
        QCOMPARE(ComfyPluginUtils::gitArguments(command, false, "http://127.0.0.1:7897"), command);
        QCOMPARE(ComfyPluginUtils::gitArguments(command, true, "http://127.0.0.1:7897/"),
                 QStringList({"-c", "http.proxy=http://127.0.0.1:7897", "clone",
                              "https://github.com/group/plugin.git"}));
        QCOMPARE(ComfyPluginUtils::gitArguments(command, true, "socks5://127.0.0.1:7897"), command);

        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QVERIFY(QDir().mkpath(temporary.filePath("plugin/.git")));
        QFile requirements(temporary.filePath("plugin/requirements.txt"));
        QVERIFY(requirements.open(QIODevice::WriteOnly));
        requirements.close();
        QFile additional(temporary.filePath("plugin/requirements-extra.txt"));
        QVERIFY(additional.open(QIODevice::WriteOnly));
        additional.close();
        QFile unrelated(temporary.filePath("plugin/not-requirements.txt"));
        QVERIFY(unrelated.open(QIODevice::WriteOnly));
        unrelated.close();
        const QString pluginPath = temporary.filePath("plugin");
        QCOMPARE(ComfyPluginUtils::requirementFiles(pluginPath),
                 QStringList({"requirements-extra.txt", "requirements.txt"}));
        QVERIFY(ComfyPluginUtils::isGitRepository(pluginPath));
        QVERIFY(!ComfyPluginUtils::isGitRepository(temporary.filePath("missing")));
    }
    void darkThemeSettingsDescriptionsUseReadableContrast() {
        QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
        const bool hadSavedTheme = settings.contains("darkTheme");
        const QVariant savedTheme = settings.value("darkTheme");
        settings.setValue("darkTheme", true);
        {
            MainWindow window;
            auto *description = window.findChild<QLabel*>("settingsDescription");
            auto *title = window.findChild<QLabel*>("settingsSectionTitle");
            auto *settingsPage = window.findChild<QWidget*>("settingsPage");
            auto *settingsScroll = window.findChild<QScrollArea*>("settingsScroll");
            auto *panel = window.findChild<QWidget*>("settingsPanel");
            const auto panels = window.findChildren<QWidget*>("settingsPanel");
            auto *theme = window.findChild<QPushButton*>("themeToggle");
            QVERIFY(description && title && settingsPage && settingsScroll && panel && theme);
            QCOMPARE(panels.size(), 5);
            QVERIFY(description->styleSheet().contains("color:#f0f5f7"));
            QVERIFY(title->styleSheet().contains("color:#ffffff"));
            QVERIFY(settingsPage->styleSheet().contains("#17232c"));
            QVERIFY(settingsScroll->viewport()->styleSheet().contains("#17232c"));
            for (auto *sectionPanel : panels) QVERIFY(sectionPanel->styleSheet().contains("#1d2b34"));
            QCOMPARE(theme->text(), QString("切换浅色主题"));
            const QColor foreground("#f0f5f7");
            const QColor background("#17232c");
            auto luminance = [](const QColor &color) {
                auto channel = [](double value) {
                    value /= 255.0;
                    return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
                };
                return 0.2126 * channel(color.red()) + 0.7152 * channel(color.green()) + 0.0722 * channel(color.blue());
            };
            const double light = qMax(luminance(foreground), luminance(background));
            const double dark = qMin(luminance(foreground), luminance(background));
            QVERIFY((light + 0.05) / (dark + 0.05) >= 4.5);
            theme->click();
            QVERIFY(settingsPage->styleSheet().contains("#f1f4f5"));
            QVERIFY(settingsScroll->viewport()->styleSheet().contains("#f1f4f5"));
            for (auto *sectionPanel : panels) QVERIFY(sectionPanel->styleSheet().contains("#ffffff"));
            theme->click();
            QVERIFY(settingsPage->styleSheet().contains("#17232c"));
            for (auto *sectionPanel : panels) QVERIFY(sectionPanel->styleSheet().contains("#1d2b34"));
        }
        if (hadSavedTheme) settings.setValue("darkTheme", savedTheme);
        else settings.remove("darkTheme");
        settings.sync();
    }
    void modelScopeSelectAllControlTracksListingCompleteness() {
        MainWindow window;
        QPushButton *selectAll = nullptr;
        for (auto *button : window.findChildren<QPushButton*>())
            if (button->text() == "全选") selectAll = button;
        QVERIFY(selectAll);
        QVERIFY(QMetaObject::invokeMethod(&window, "setModelScopeSelectAllEnabled",
                                          Qt::DirectConnection, Q_ARG(bool, false)));
        QVERIFY(!selectAll->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(&window, "setModelScopeSelectAllEnabled",
                                          Qt::DirectConnection, Q_ARG(bool, true)));
        QVERIFY(selectAll->isEnabled());
    }
    void selectAllIncludesFilesHiddenBySearchFilter() {
        MainWindow window;
        auto *table = window.findChild<QTableWidget*>("fileTable");
        QVERIFY(table);
        table->setRowCount(2);
        auto *first = new QCheckBox(table);
        auto *filteredOut = new QCheckBox(table);
        table->setCellWidget(0, 0, first);
        table->setCellWidget(1, 0, filteredOut);
        table->setRowHidden(1, true);
        QPushButton *selectAll = nullptr;
        for (auto *button : window.findChildren<QPushButton*>())
            if (button->text() == "全选") selectAll = button;
        QVERIFY(selectAll);
        selectAll->click();
        QVERIFY(first->isChecked());
        QVERIFY(filteredOut->isChecked());
    }
    void mainWindowShowsSelectionSummary() { MainWindow window; auto *summary=window.findChild<QLabel*>("selectionSummary"); QVERIFY(summary); QCOMPARE(summary->text(),QString("已选 0 个文件")); }
    void fileTableUsesExplorerDetailsColumns() { MainWindow window; auto *table=window.findChild<QTableWidget*>("fileTable"); QVERIFY(table); QCOMPARE(table->columnCount(),4); QCOMPARE(table->horizontalHeaderItem(1)->text(),QString("名称")); QCOMPARE(table->horizontalHeaderItem(2)->text(),QString("大小")); QCOMPARE(table->horizontalHeaderItem(3)->text(),QString("类型")); QVERIFY(!table->horizontalHeaderItem(1)->text().contains(QString("目标路径"))); }
    void repositoryPlatformDefaultsToAutoDetect() {
        MainWindow window;
        auto *platform = window.findChild<QComboBox*>("repositoryPlatform");
        QVERIFY(platform);
        QCOMPARE(platform->currentData().toString(), QString("auto"));
    }
    void clickingFileSelectionCellThenDownloadQueuesIt() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        MainWindow window;
        window.folder_->setText(temporary.path());
        window.source_ = "ModelScope";
        window.repository_ = "owner/model";
        RemoteFile file;
        file.path = "weights/model.bin";
        file.size = 10;
        file.downloadUrl = QUrl("http://127.0.0.1:1/model.bin");
        window.remoteFiles_ = {file};
        window.currentRepositoryDirectory_ = "weights";
        window.showRepositoryFiles({});
        auto *table = window.findChild<QTableWidget*>("fileTable");
        auto *download = window.findChild<QPushButton*>("downloadSelectedFiles");
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        QVERIFY(table && download && tasks);
        QTest::mouseClick(table->viewport(), Qt::LeftButton, Qt::NoModifier,
                          table->visualRect(table->model()->index(1, 0)).center());
        QVERIFY(window.selectedRemoteFileIndexes_.contains(0));
        download->click();
        QCOMPARE(tasks->rowCount(), 1);
    }
    void repositoryFilesAreBrowsedInFolders() {
        MainWindow window;
        auto *table = window.findChild<QTableWidget*>("fileTable");
        QVERIFY(table);
        window.repository_ = "owner/model";
        window.revisionValue_ = "main";
        RemoteFile nested; nested.path = "weights/part/model.bin"; nested.size = 100;
        RemoteFile root; root.path = "README.md"; root.size = 20;
        window.remoteFiles_ = {nested, root};
        window.showRepositoryFiles({});
        QCOMPARE(table->rowCount(), 2);
        QCOMPARE(table->item(0, 1)->text(), QString("weights"));
        QCOMPARE(table->item(1, 1)->text(), QString("README.md"));
        QVERIFY(!table->item(0, 1)->icon().isNull());
        QVERIFY(!table->item(1, 1)->icon().isNull());
        QVERIFY(QMetaObject::invokeMethod(table, "cellClicked", Qt::DirectConnection,
                                          Q_ARG(int, 0), Q_ARG(int, 1)));
        QCOMPARE(window.currentRepositoryDirectory_, QString("weights"));
        QCOMPARE(table->rowCount(), 2);
        QCOMPARE(table->item(0, 1)->text(), QString(".."));
        QCOMPARE(table->item(1, 1)->text(), QString("part"));
        QVERIFY(QMetaObject::invokeMethod(table, "cellClicked", Qt::DirectConnection,
                                          Q_ARG(int, 1), Q_ARG(int, 1)));
        QCOMPARE(window.currentRepositoryDirectory_, QString("weights/part"));
        QCOMPARE(table->item(1, 1)->text(), QString("model.bin"));
        auto *check = qobject_cast<QCheckBox*>(table->cellWidget(1, 0));
        QVERIFY(check);
        check->setChecked(true);
        QCOMPARE(window.selectedRemoteFileIndexes_.size(), 1);
        window.currentRepositoryDirectory_.clear();
        window.showRepositoryFiles({});
        QVERIFY(QMetaObject::invokeMethod(table, "cellClicked", Qt::DirectConnection,
                                          Q_ARG(int, 0), Q_ARG(int, 1)));
        QVERIFY(QMetaObject::invokeMethod(table, "cellClicked", Qt::DirectConnection,
                                          Q_ARG(int, 1), Q_ARG(int, 1)));
        check = qobject_cast<QCheckBox*>(table->cellWidget(1, 0));
        QVERIFY(check);
        QVERIFY(check->isChecked());
        auto *clear = window.findChild<QPushButton*>("clearFileSelection");
        QVERIFY(clear);
        clear->click();
        QVERIFY(!check->isChecked());
        QVERIFY(window.selectedRemoteFileIndexes_.isEmpty());
    }
    void modelAnalysisToolbarIsAboveFilesAndDownloadAction() {
        MainWindow window;
        window.resize(1280, 760);
        window.show();
        QCoreApplication::processEvents();
        auto *table = window.findChild<QTableWidget*>("fileTable");
        auto *page = window.findChild<QWidget*>("modelAnalysisPage");
        auto *search = window.findChild<QLineEdit*>("fileSearch");
        auto *download = window.findChild<QPushButton*>("downloadSelectedFiles");
        QPushButton *selectAll = nullptr;
        QPushButton *clear = nullptr;
        for (auto *button : window.findChildren<QPushButton*>()) {
            if (button->text() == "全选") selectAll = button;
            if (button->text() == "清除选择") clear = button;
        }
        QVERIFY(table && page && search && download && selectAll && clear);
        QCOMPARE(download->text(), QString("下载所选文件"));
        QCOMPARE(search->parentWidget()->objectName(), QString("fileSelectionToolbar"));
        QCOMPARE(download->parentWidget(), search->parentWidget());
        QVERIFY(download->mapTo(page, QPoint(0, download->height())).y() < table->mapTo(page, QPoint(0, 0)).y());
        QVERIFY(selectAll->parentWidget() == search->parentWidget());
        QVERIFY(clear->parentWidget() == search->parentWidget());
    }
    void clickingModelFileRowTogglesWholeRowSelection() {
        MainWindow window;
        window.resize(1280, 760);
        window.show();
        window.remoteFiles_.append(RemoteFile{"weights/model.safetensors", 1024});
        window.showRepositoryFiles({});
        QCoreApplication::processEvents();
        auto *table = window.findChild<QTableWidget*>("fileTable");
        QVERIFY(table);
        QCOMPARE(table->item(0, 1)->text(), QString("weights"));
        QVERIFY(QMetaObject::invokeMethod(table, "cellClicked", Qt::DirectConnection,
                                          Q_ARG(int, 0), Q_ARG(int, 1)));
        auto *check = qobject_cast<QCheckBox*>(table->cellWidget(1, 0));
        QVERIFY(check);
        QTest::mouseClick(table->viewport(), Qt::LeftButton, Qt::NoModifier,
                          table->visualItemRect(table->item(1, 1)).center());
        QVERIFY(check->isChecked());
        QVERIFY(table->selectionModel()->isRowSelected(1, QModelIndex()));
        QTest::mouseClick(table->viewport(), Qt::LeftButton, Qt::NoModifier,
                          table->visualItemRect(table->item(1, 1)).center());
        QVERIFY(!check->isChecked());
        QVERIFY(!table->selectionModel()->isRowSelected(1, QModelIndex()));
    }
    void modelFileHoverCoversCheckboxAndAllColumns() {
        MainWindow window;
        window.resize(1100, 700);
        window.remoteFiles_.append(RemoteFile{"models/model.safetensors", 1024});
        window.showRepositoryFiles({});
        window.show();
        QCoreApplication::processEvents();
        auto *table = window.findChild<QTableWidget*>("fileTable");
        QVERIFY(table);
        QVERIFY(QMetaObject::invokeMethod(table, "cellClicked", Qt::DirectConnection,
                                          Q_ARG(int, 0), Q_ARG(int, 1)));
        auto *check = qobject_cast<QCheckBox*>(table->cellWidget(1, 0));
        QVERIFY(check);
        QVERIFY(check->testAttribute(Qt::WA_TransparentForMouseEvents));
        const QPoint hoverPosition=table->visualItemRect(table->item(1,1)).center();
        QMouseEvent hoverEvent(QEvent::MouseMove,QPointF(hoverPosition),QPointF(table->viewport()->mapToGlobal(hoverPosition)),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(table->viewport(),&hoverEvent);
        QCoreApplication::processEvents();
        QCOMPARE(table->property("hoveredRow").toInt(), 1);
        QImage image(table->viewport()->size(), QImage::Format_ARGB32);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        table->viewport()->render(&painter);
        painter.end();
        for (int column = 0; column < table->columnCount(); ++column) {
            const QRect cell = table->visualRect(table->model()->index(1, column));
            QVERIFY(image.pixelColor(cell.right() - 3, cell.center().y()).red() < 247);
        }
    }
    void modelFileTypeColumnCannotExceedAvailableTableWidth() {
        MainWindow window;
        window.resize(900, 600);
        window.show();
        QCoreApplication::processEvents();
        auto *table = window.findChild<QTableWidget*>("fileTable");
        QVERIFY(table);
        const int otherSections = table->horizontalHeader()->sectionSize(0) +
                                  table->horizontalHeader()->sectionSize(1) +
                                  table->horizontalHeader()->sectionSize(2);
        const int available = qMax(table->horizontalHeader()->minimumSectionSize(),
                                   table->viewport()->width() - otherSections);
        table->horizontalHeader()->resizeSection(3, available + 200);
        QVERIFY(table->horizontalHeader()->sectionSize(3) <= available);
        for (int column : {1, 2}) {
            const int others = table->horizontalHeader()->sectionSize(0) +
                               table->horizontalHeader()->sectionSize(column == 1 ? 2 : 1) +
                               table->horizontalHeader()->sectionSize(3);
            const int columnAvailable = qMax(table->horizontalHeader()->minimumSectionSize(),
                                             table->viewport()->width() - others);
            table->horizontalHeader()->resizeSection(column, columnAvailable + 200);
            QVERIFY(table->horizontalHeader()->sectionSize(column) <= columnAvailable);
        }
    }

    void folderNavigationUsesCachedListingsAndHeaderSelectsVisibleFiles() {
        MainWindow window;
        window.resize(1280, 760);
        window.remoteFiles_ = {RemoteFile{"weights/part/model.bin", 100},
                               RemoteFile{"README.md", 10}};
        window.showRepositoryFiles({});
        auto *table = window.findChild<QTableWidget*>("fileTable");
        auto *parent = window.findChild<QPushButton*>("parentRepositoryFolder");
        auto *header = window.findChild<QHeaderView*>("fileSelectAllHeader");
        QVERIFY(table && parent && header);
        QVERIFY(window.repositoryDirectoryCache_.contains(QString()));

        const QPoint folderPoint = table->visualItemRect(table->item(0, 1)).center();
        QTest::mouseClick(table->viewport(), Qt::LeftButton, Qt::NoModifier, folderPoint);
        QCOMPARE(window.currentRepositoryDirectory_, QString("weights"));
        QVERIFY(window.repositoryDirectoryCache_.contains(QString("weights")));
        parent->click();
        QCOMPARE(window.currentRepositoryDirectory_, QString());
        QCOMPARE(table->item(0, 1)->text(), QString("weights"));
        QVERIFY(window.repositoryDirectoryCache_.contains(QString()));

        const int checkboxX = header->sectionViewportPosition(0) + header->sectionSize(0) / 2;
        QTest::mouseClick(header->viewport(), Qt::LeftButton, Qt::NoModifier,
                          QPoint(checkboxX, header->height() / 2));
        auto *fileCheck = qobject_cast<QCheckBox*>(table->cellWidget(1, 0));
        QVERIFY(fileCheck);
        QVERIFY(fileCheck->isChecked());
        QVERIFY(!qobject_cast<QCheckBox*>(table->cellWidget(0, 0)));
    }

    void modelAnalysisShowsHelpfulEmptyAndNoMatchStates() {
        MainWindow window;
        auto *table = window.findChild<QTableWidget*>("fileTable");
        auto *emptyState = window.findChild<QLabel*>("fileEmptyState");
        auto *search = window.findChild<QLineEdit*>("fileSearch");
        QVERIFY(table && emptyState && search);
        QVERIFY(!emptyState->isHidden());
        QCOMPARE(emptyState->text(), QString("解析链接后，文件清单会显示在这里。"));

        table->setRowCount(1);
        table->setItem(0, 1, new QTableWidgetItem("weights/model.safetensors"));
        search->setText("weights");
        QVERIFY(emptyState->isHidden());
        search->setText("missing");
        QVERIFY(!emptyState->isHidden());
        QCOMPARE(emptyState->text(), QString("没有匹配的文件，试试其他名称或版本。"));
        QVERIFY(table->isRowHidden(0));
    }
    void taskTableHasResizableColumnsAndTime() {
        MainWindow window;
        auto *table = window.findChild<QTableWidget*>("taskTable");
        QVERIFY(table);
        auto *header = table->horizontalHeader();
        QCOMPARE(table->columnCount(), 9);
        QVERIFY(table->isColumnHidden(4));
        QVERIFY(header->sectionsMovable());
        QCOMPARE(header->sectionResizeMode(0), QHeaderView::Interactive);
        QCOMPARE(header->visualIndex(0), 0);
        QCOMPARE(header->visualIndex(6), 1);
        QCOMPARE(header->visualIndex(2), 3);
        QCOMPARE(header->visualIndex(5), 4);
        QCOMPARE(header->visualIndex(3), 5);
        QCOMPARE(header->visualIndex(1), 6);
        QCOMPARE(header->visualIndex(8), 2);
        QCOMPARE(header->visualIndex(7), 7);
        QCOMPARE(table->horizontalHeaderItem(0)->text(), QString("文件"));
        QCOMPARE(table->horizontalHeaderItem(7)->text(), QString("时间"));
        QCOMPARE(table->horizontalHeaderItem(8)->text(), QString("剩余时间"));
        QCOMPARE(table->horizontalHeaderItem(6)->text(), QString("下载速度"));
        QCOMPARE(table->columnWidth(0), 330);
    }
    void modelAndDownloadTablesDoNotEnterEditMode() {
        MainWindow window;
        auto *files = window.findChild<QTableWidget*>("fileTable");
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        QVERIFY(files && tasks);
        QCOMPARE(files->editTriggers(), QAbstractItemView::NoEditTriggers);
        QCOMPARE(tasks->editTriggers(), QAbstractItemView::NoEditTriggers);
    }
    void downloadTaskPageBuildsTheExpectedTaskControls() {
        DownloadTaskPage page;
        QCOMPARE(page.objectName(), QString("downloadTasksPage"));
        QVERIFY(page.table());
        QCOMPARE(page.table()->objectName(), QString("taskTable"));
        QCOMPARE(page.table()->columnCount(), 9);
        QCOMPARE(page.statusFilter()->count(), 7);
        QCOMPARE(page.selectionSummary()->text(), QString("已选 0 项"));
        QCOMPARE(page.pauseSelectedButton()->objectName(), QString("pauseSelectedTasks"));
        QCOMPARE(page.resumeSelectedButton()->objectName(), QString("resumeSelectedTasks"));
        QCOMPARE(page.removeSelectedButton()->objectName(), QString("removeSelectedTasks"));
        QCOMPARE(page.startAllButton()->objectName(), QString("allStartDownloads"));
        QCOMPARE(page.deleteAllButton()->objectName(), QString("deleteAllTasks"));
        QCOMPARE(page.clearFinishedButton()->objectName(), QString("clearFinishedTasks"));
        QCOMPARE(page.pauseAllButton()->objectName(), QString("pauseDownloads"));
        QCOMPARE(page.cancelAllButton()->objectName(), QString("cancelDownloads"));
    }
    void downloadTaskHistoryStoresSafeJobsAndRestoresInterruptedState() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath("history.ini"), QSettings::IniFormat);
        DownloadTaskHistoryRecord record;
        record.name = "model.safetensors";
        record.source = "Hugging Face";
        record.progress = "25%";
        record.state = "下载中";
        record.destination = "D:/models/model.safetensors";
        record.transferred = "1 GB / 4 GB";
        record.speed = "2 MB/s";
        record.addedAt = "2026-11-29 10:00:00";
        record.job = DownloadJob{"models/model.safetensors", record.destination,
                                 QUrl("https://huggingface.co/owner/model.safetensors"),
                                 4096, 3, true, "Hugging Face"};
        record.job->repository = "owner/model";
        record.job->revision = "main";
        record.job->sha256 = QString(64, 'a');
        saveDownloadTaskHistory(settings, {record});

        auto restored = loadDownloadTaskHistory(settings);
        QCOMPARE(restored.size(), 1);
        QCOMPARE(restored.first().state, QString("上次运行中断（未自动恢复）"));
        QCOMPARE(restored.first().progress, record.transferred);
        QVERIFY(restored.first().job.has_value());
        QCOMPARE(restored.first().job->row, -1);
        QCOMPARE(restored.first().job->repository, QString("owner/model"));
        QCOMPARE(restored.first().job->sha256, QString(64, 'a'));

        record.job->url = QUrl("https://user:secret@huggingface.co/owner/model.safetensors");
        saveDownloadTaskHistory(settings, {record});
        restored = loadDownloadTaskHistory(settings);
        QVERIFY(!restored.first().job.has_value());
        for (const QString &key : settings.allKeys())
            QVERIFY(!settings.value(key).toString().contains("secret"));
    }
    void repositoryResolverLoadsHuggingFacePagesThroughItsInterface() {
        FakeNetworkAccessManager network;
        FakeHttpResponse first;
        first.body = R"([{"type":"file","path":"config.json","size":12}])";
        first.headers.append(qMakePair(QByteArray("Link"), QByteArray("<https://huggingface.co/api/models/acme/model/tree/main?cursor=next>; rel=\"next\"")));
        FakeHttpResponse second;
        second.body = R"([{"type":"file","path":"weights/model.safetensors","size":64}])";
        network.responses = {first, second};
        RepositoryResolver resolver(&network);
        QSignalSpy completed(&resolver, &RepositoryResolver::completed);
        RepositoryResolutionRequest request;
        request.link = {"Hugging Face", "repository", "acme/model", {}, {}, {},
                        QUrl("https://huggingface.co/acme/model"), {}};
        request.huggingFaceEndpoint = "https://huggingface.co";
        resolver.resolve(request);
        QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 1, 3000);
        const auto result = qvariant_cast<RepositoryResolution>(completed.takeFirst().at(0));
        QVERIFY(result.complete);
        QCOMPARE(result.pageCount, 2);
        QCOMPARE(result.files.size(), 2);
        QCOMPARE(result.files[1].path, QString("weights/model.safetensors"));
        QCOMPARE(network.requests.size(), 2);
        QCOMPARE(network.requests[0].url().host(), QString("huggingface.co"));
        QCOMPARE(network.requests[1].url().query(), QString("cursor=next"));
    }

    void repositoryResolverLoadsCivitaiModelAndVersions() {
        FakeNetworkAccessManager network;
        FakeHttpResponse response;
        response.body = R"({"name":"Example","modelVersions":[{"id":2,"name":"v2","files":[{"name":"weights.safetensors","sizeKB":4,"downloadUrl":"https://civitai.com/api/download/models/2"}]}]})";
        network.responses.append(response);
        RepositoryResolver resolver(&network);
        QSignalSpy completed(&resolver, &RepositoryResolver::completed);
        RepositoryResolutionRequest request;
        request.link = {"Civitai", "civitai model", "42", {}, {}, {},
                        QUrl("https://civitai.red/models/42/example"), {}};
        request.civitaiKey = "test-key";
        resolver.resolve(request);
        QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 1, 3000);
        const auto result = qvariant_cast<RepositoryResolution>(completed.takeFirst().at(0));
        QVERIFY(result.complete);
        QCOMPARE(result.modelName, QString("Example"));
        QCOMPARE(result.versions, QStringList({"v2"}));
        QCOMPARE(result.files.size(), 1);
        QCOMPARE(result.files.first().downloadUrl.host(), QString("civitai.red"));
        QCOMPARE(network.requests.size(), 1);
        QCOMPARE(network.requests.first().url().path(), QString("/api/v1/models/42"));
        QCOMPARE(network.requests.first().rawHeader("Authorization"), QByteArray("Bearer test-key"));
    }

    void repositoryResolverFallsBackFromModelScopeNotFoundToHuggingFace() {
        FakeNetworkAccessManager network;
        FakeHttpResponse missing;
        missing.status = 404;
        missing.error = QNetworkReply::ContentNotFoundError;
        missing.errorString = "Not Found";
        FakeHttpResponse found;
        found.body = R"([{"type":"file","path":"config.json","size":12}])";
        network.responses = {missing, found};
        RepositoryResolver resolver(&network);
        QSignalSpy completed(&resolver, &RepositoryResolver::completed);
        RepositoryResolutionRequest request;
        request.link = {"ModelScope", "repository", "acme/model", {}, {}, {},
                        QUrl("https://www.modelscope.cn/models/acme/model"), {}};
        request.huggingFaceEndpoint = "https://huggingface.co";
        resolver.resolve(request);
        QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 1, 3000);
        const auto result = qvariant_cast<RepositoryResolution>(completed.takeFirst().at(0));
        QCOMPARE(result.source, QString("Hugging Face"));
        QVERIFY(result.complete);
        QCOMPARE(result.files.size(), 1);
        QCOMPARE(network.requests.size(), 2);
        QCOMPARE(network.requests[0].url().host(), QString("www.modelscope.cn"));
        QCOMPARE(network.requests[1].url().host(), QString("huggingface.co"));
    }

    void downloadTransferSessionWritesAndReportsCompletion() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        const QByteArray payload("session-payload");
        connect(&server, &QTcpServer::newConnection, &server, [&server, payload] {
            auto *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [socket, payload] {
                socket->readAll();
                socket->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(payload.size()) +
                              "\r\nContent-Type: application/octet-stream\r\nETag: \"session-v1\"\r\nConnection: close\r\n\r\n" + payload);
                socket->disconnectFromHost();
            });
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QNetworkAccessManager network;
        DownloadJob job{"session.bin", temporary.filePath("session.bin"),
                         QUrl(QString("http://127.0.0.1:%1/file").arg(server.serverPort())),
                         payload.size(), 2, false, "直接链接"};
        DownloadTransferSession session(&network, job, job.destination + ".part", job.destination + ".etag");
        QSignalSpy completed(&session, &DownloadTransferSession::completed);
        QVERIFY(session.start({}));
        QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 1, 3000);
        const auto result = qvariant_cast<DownloadTransferResult>(completed.takeFirst().at(0));
        QVERIFY(!result.canceled);
        QCOMPARE(result.httpStatus, 200);
        QCOMPARE(QFileInfo(job.destination + ".part").size(), qint64(payload.size()));
        QFile etag(job.destination + ".etag");
        QVERIFY(etag.open(QIODevice::ReadOnly));
        QCOMPARE(etag.readAll(), QByteArray("\"session-v1\""));
    }

    void downloadTransferSessionResumesFromSavedEtag() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        const QByteArray tail("tail-data");
        bool sawRange = false;
        bool sawIfRange = false;
        connect(&server, &QTcpServer::newConnection, &server, [&server, &tail, &sawRange, &sawIfRange] {
            auto *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [socket, &tail, &sawRange, &sawIfRange] {
                const QByteArray request = socket->readAll();
                sawRange = request.contains("Range: bytes=5-");
                sawIfRange = request.contains("If-Range: \"resume\"");
                socket->write("HTTP/1.1 206 Partial Content\r\nContent-Length: " + QByteArray::number(tail.size()) +
                              "\r\nContent-Range: bytes 5-13/14\r\nETag: \"resume\"\r\nConnection: close\r\n\r\n" + tail);
                socket->disconnectFromHost();
            });
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString partialPath = temporary.filePath("resume.bin.part");
        QFile partial(partialPath);
        QVERIFY(partial.open(QIODevice::WriteOnly));
        QCOMPARE(partial.write("hello"), qint64(5));
        partial.close();
        QFile etag(temporary.filePath("resume.bin.etag"));
        QVERIFY(etag.open(QIODevice::WriteOnly));
        etag.write("\"resume\"");
        etag.close();
        QNetworkAccessManager network;
        DownloadJob job{"resume.bin", temporary.filePath("resume.bin"),
                         QUrl(QString("http://127.0.0.1:%1/file").arg(server.serverPort())),
                         14, 0, false, "直接链接"};
        DownloadTransferSession session(&network, job, partialPath, etag.fileName());
        QSignalSpy completed(&session, &DownloadTransferSession::completed);
        QVERIFY(session.start({}));
        QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 1, 3000);
        QVERIFY(sawRange);
        QVERIFY(sawIfRange);
        QFile result(partialPath);
        QVERIFY(result.open(QIODevice::ReadOnly));
        QCOMPARE(result.readAll(), QByteArray("hello") + tail);
    }

    void downloadTransferSessionPausePreservesPartialFile() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, &server, [&server] {
            auto *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                socket->readAll();
                socket->write("HTTP/1.1 200 OK\r\nContent-Length: 100000\r\nETag: \"pause-v1\"\r\nConnection: keep-alive\r\n\r\npartial");
                socket->flush();
            });
        });
        QTemporaryDir temporary;
        QNetworkAccessManager network;
        DownloadJob job{"pause.bin", temporary.filePath("pause.bin"),
                         QUrl(QString("http://127.0.0.1:%1/file").arg(server.serverPort())),
                         100000, 0, false, "直接链接"};
        const QString partialPath = job.destination + ".part";
        DownloadTransferSession session(&network, job, partialPath, job.destination + ".etag");
        QSignalSpy completed(&session, &DownloadTransferSession::completed);
        QVERIFY(session.start({}));
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(job.destination + ".etag").exists(), 3000);
        session.pauseForResume();
        QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 1, 3000);
        const auto result = qvariant_cast<DownloadTransferResult>(completed.takeFirst().at(0));
        QVERIFY(result.paused);
        QVERIFY(result.canceled);
        QVERIFY(QFileInfo::exists(partialPath));
        QFile etag(job.destination + ".etag");
        QVERIFY(etag.open(QIODevice::ReadOnly));
        QCOMPARE(etag.readAll(), QByteArray("\"pause-v1\""));
    }

    void downloadTransferSessionRetriesAfterConnectionDrop() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        int requests = 0;
        bool sawRange = false;
        connect(&server, &QTcpServer::newConnection, &server, [&server, &requests, &sawRange] {
            auto *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [socket, &requests, &sawRange] {
                const QByteArray request = socket->readAll();
                if (++requests == 1) {
                    socket->write("HTTP/1.1 200 OK\r\nContent-Length: 10\r\nETag: \"drop-v1\"\r\nConnection: close\r\n\r\nfirst");
                    socket->disconnectFromHost();
                    return;
                }
                sawRange = request.contains("Range: bytes=5-") && request.contains("If-Range: \"drop-v1\"");
                socket->write("HTTP/1.1 206 Partial Content\r\nContent-Length: 5\r\nContent-Range: bytes 5-9/10\r\nETag: \"drop-v1\"\r\nConnection: close\r\n\r\n-rest");
                socket->disconnectFromHost();
            });
        });
        QTemporaryDir temporary;
        QNetworkAccessManager network;
        DownloadJob job{"drop.bin", temporary.filePath("drop.bin"),
                         QUrl(QString("http://127.0.0.1:%1/file").arg(server.serverPort())),
                         10, 0, false, "直接链接"};
        const QString partialPath = job.destination + ".part";
        const QString etagPath = job.destination + ".etag";
        DownloadTransferSession first(&network, job, partialPath, etagPath);
        QSignalSpy firstCompleted(&first, &DownloadTransferSession::completed);
        QVERIFY(first.start({}));
        QTRY_COMPARE_WITH_TIMEOUT(firstCompleted.size(), 1, 3000);
        const auto failed = qvariant_cast<DownloadTransferResult>(firstCompleted.takeFirst().at(0));
        QVERIFY(failed.networkError != QNetworkReply::NoError);
        QCOMPARE(QFileInfo(partialPath).size(), qint64(5));

        DownloadTransferSession retry(&network, job, partialPath, etagPath);
        QSignalSpy retryCompleted(&retry, &DownloadTransferSession::completed);
        QVERIFY(retry.start({}));
        QTRY_COMPARE_WITH_TIMEOUT(retryCompleted.size(), 1, 3000);
        const auto resumed = qvariant_cast<DownloadTransferResult>(retryCompleted.takeFirst().at(0));
        QCOMPARE(resumed.networkError, QNetworkReply::NoError);
        QVERIFY(sawRange);
        QFile result(partialPath);
        QVERIFY(result.open(QIODevice::ReadOnly));
        QCOMPARE(result.readAll(), QByteArray("first-rest"));
    }

    void downloadTransferSessionReportsRedirectForCaller() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, &server, [&server] {
            auto *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                socket->readAll();
                socket->write("HTTP/1.1 302 Found\r\nLocation: /next\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                socket->disconnectFromHost();
            });
        });
        QTemporaryDir temporary;
        QNetworkAccessManager network;
        DownloadJob job{"redirect.bin", temporary.filePath("redirect.bin"),
                         QUrl(QString("http://127.0.0.1:%1/file").arg(server.serverPort())),
                         -1, 0, false, "直接链接"};
        DownloadTransferSession session(&network, job, job.destination + ".part", job.destination + ".etag");
        QSignalSpy completed(&session, &DownloadTransferSession::completed);
        QVERIFY(session.start("Bearer session-token"));
        QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 1, 3000);
        const auto result = qvariant_cast<DownloadTransferResult>(completed.takeFirst().at(0));
        QCOMPARE(result.httpStatus, 302);
        QCOMPARE(session.reply()->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl().path(), QString("/next"));
    }

    void downloadTransferSessionCancelRemovesTemporaryState() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, &server, [&server] {
            auto *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                socket->readAll();
                socket->write("HTTP/1.1 200 OK\r\nContent-Length: 100000\r\nConnection: keep-alive\r\n\r\n");
            });
        });
        QTemporaryDir temporary;
        QNetworkAccessManager network;
        DownloadJob job{"cancel.bin", temporary.filePath("cancel.bin"),
                         QUrl(QString("http://127.0.0.1:%1/file").arg(server.serverPort())),
                         -1, 5, false, "直接链接"};
        DownloadTransferSession session(&network, job, job.destination + ".part", job.destination + ".etag");
        QSignalSpy completed(&session, &DownloadTransferSession::completed);
        QVERIFY(session.start({}));
        session.cancel(false);
        QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 1, 3000);
        const auto result = qvariant_cast<DownloadTransferResult>(completed.takeFirst().at(0));
        QVERIFY(result.canceled);
        QVERIFY(!QFileInfo::exists(job.destination + ".part"));
        QVERIFY(!QFileInfo::exists(job.destination + ".etag"));
    }

    void singleConnectionResponseClassification() {
        QCOMPARE(classifyDownloadResponse(0, false, 0, 100, QString()), DownloadResponseAction::Ignore);
        QCOMPARE(classifyDownloadResponse(302, false, 0, 100, QString()), DownloadResponseAction::Ignore);
        QCOMPARE(classifyDownloadResponse(404, false, 0, 100, QString()), DownloadResponseAction::Discard);
        QCOMPARE(classifyDownloadResponse(200, true, 32, 100, QString()), DownloadResponseAction::RestartFromBeginning);
        QCOMPARE(classifyDownloadResponse(200, false, 0, 100, QString()), DownloadResponseAction::Accept);
        QCOMPARE(classifyDownloadResponse(206, true, 32, 100, "bytes 32-99/100"), DownloadResponseAction::Accept);
        QCOMPARE(classifyDownloadResponse(206, true, 32, 100, "bytes 31-99/100"), DownloadResponseAction::InvalidRange);
        QCOMPARE(classifyDownloadResponse(206, true, 32, 100, "bytes 32-99/101"), DownloadResponseAction::InvalidRange);
        QCOMPARE(classifyDownloadResponse(206, true, 32, -1, "bytes 32-99/*"), DownloadResponseAction::Accept);
        QCOMPARE(classifyDownloadResponse(204, false, 0, 100, QString()), DownloadResponseAction::Discard);
    }

    void downloadFileWriterTracksOnlySuccessfulWrites() {
        QByteArray bytes;
        QBuffer output(&bytes);
        QVERIFY(output.open(QIODevice::WriteOnly));
        qint64 written = 7;
        QVERIFY(writeDownloadBytes(output, QByteArray("payload"), written));
        QCOMPARE(bytes, QByteArray("payload"));
        QCOMPARE(written, qint64(14));

        output.close();
        QVERIFY(!writeDownloadBytes(output, QByteArray("lost"), written));
        QCOMPARE(written, qint64(14));
    }

    void downloadTaskControllerOwnsQueueAndPauseOverrides() {
        DownloadTaskController controller;
        DownloadJob first{"first.bin", "D:/models/first.bin", QUrl("https://example.com/first"), 10, 3};
        DownloadJob second{"second.bin", "D:/models/second.bin", QUrl("https://example.com/second"), 20, 4};
        QCOMPARE(controller.retryCount(3), 0);
        QCOMPARE(controller.recordRetry(3), 1);
        QCOMPARE(controller.recordRetry(3), 2);
        QCOMPARE(controller.recordRetry(4), 1);
        QVERIFY(!controller.canStart(2));
        controller.enqueue(first);
        controller.enqueue(second);
        QCOMPARE(controller.pendingCount(), 2);
        QVERIFY(controller.canStart(2));
        DownloadJob scheduled;
        QVERIFY(controller.takeNextForStart(1, scheduled));
        QCOMPARE(scheduled.row, 3);
        QCOMPARE(controller.activeCount(), 1);
        QVERIFY(!controller.canStart(1));
        QVERIFY(controller.takeNextForStart(2, scheduled));
        QCOMPARE(scheduled.row, 4);
        QCOMPARE(controller.activeCount(), 2);
        controller.releaseActiveSlot(3);
        controller.releaseActiveSlot(3);
        QCOMPARE(controller.activeCount(), 1);
        controller.releaseActiveSlot(4);
        QCOMPARE(controller.activeCount(), 0);
        controller.prepend(first);
        QCOMPARE(controller.firstPending().row, 3);
        controller.removeQueuedRows(QSet<int>{4});
        QCOMPARE(controller.pendingCount(), 1);

        controller.setGloballyPaused(true);
        QVERIFY(!controller.canStart(2));
        QVERIFY(!controller.takeNextForStart(2, scheduled));
        QVERIFY(controller.isTaskPaused(3));
        QVERIFY(controller.isTaskPaused(4));
        controller.resumeTask(3, true);
        QVERIFY(!controller.isTaskPaused(3));
        controller.pauseTask(3);
        QVERIFY(controller.isTaskPaused(3));
        controller.setGloballyPaused(false);
        QVERIFY(controller.isTaskPaused(3));
        controller.resumeTask(3, false);
        QVERIFY(!controller.isTaskPaused(3));

        controller.setGloballyPaused(true);
        controller.resumeTask(3, true);
        controller.remapRows(QVector<int>{-1, -1, -1, 0, 1});
        QCOMPARE(controller.firstPending().row, 0);
        QVERIFY(!controller.isTaskPaused(0));
        QVERIFY(controller.isTaskPaused(1));
        QCOMPARE(controller.retryCount(0), 2);
        QCOMPARE(controller.retryCount(1), 1);
        QCOMPARE(controller.clearRetryCount(1), 1);
        QCOMPARE(controller.retryCount(1), 0);
    }
    void downloadTaskControllerSchedulesBoundedRetries() {
        DownloadTaskController controller;
        QCOMPARE(controller.retryDelay(0, QNetworkReply::TemporaryNetworkFailureError, 0), 500);
        QCOMPARE(controller.retryDelay(0, QNetworkReply::TemporaryNetworkFailureError, 0), 1000);
        QCOMPARE(controller.retryDelay(0, QNetworkReply::TemporaryNetworkFailureError, 0), 1500);
        QCOMPARE(controller.retryDelay(0, QNetworkReply::TemporaryNetworkFailureError, 0), 0);
        QCOMPARE(controller.retryCount(0), 3);
        QCOMPARE(controller.retryDelay(1, QNetworkReply::UnknownNetworkError, 401), 0);
        QCOMPARE(controller.retryCount(1), 0);
    }
    void mouseClicksDoNotLeaveFocusFramesOnButtonsOrTables() {
        MainWindow window;
        for (auto *button : window.findChildren<QPushButton*>())
            QCOMPARE(button->focusPolicy(), Qt::TabFocus);
        for (const auto *name : {"fileTable", "taskTable"}) {
            auto *table = window.findChild<QTableWidget*>(name);
            QVERIFY(table);
            QCOMPARE(table->focusPolicy(), Qt::TabFocus);
            QCOMPARE(table->horizontalHeader()->focusPolicy(), Qt::TabFocus);
            QCOMPARE(table->verticalHeader()->focusPolicy(), Qt::TabFocus);
        }
    }
    void taskColumnWidthsPersistAcrossWindows() {
        {
            MainWindow window;
            auto *table = window.findChild<QTableWidget*>("taskTable");
            QVERIFY(table);
            table->horizontalHeader()->resizeSection(0, 487);
            window.saveTaskTableColumnWidths();
        }
        MainWindow restored;
        auto *table = restored.findChild<QTableWidget*>("taskTable");
        QVERIFY(table);
        QCOMPARE(table->columnWidth(0), 487);
    }
    void taskColumnVisibilityAndOrderPersistAcrossWindows() {
        {
            MainWindow window;
            auto *table = window.findChild<QTableWidget*>("taskTable");
            QVERIFY(table);
            table->setColumnHidden(6, true);
            table->horizontalHeader()->moveSection(table->horizontalHeader()->visualIndex(7), 1);
            window.saveTaskTableColumnWidths();
        }
        MainWindow restored;
        auto *table = restored.findChild<QTableWidget*>("taskTable");
        QVERIFY(table);
        QVERIFY(table->isColumnHidden(6));
        QCOMPARE(table->horizontalHeader()->visualIndex(7), 1);
    }
    void taskStatusFilterHidesUnmatchedRowsAndSelectionActionsTrackSelection() {
        MainWindow window;
        auto *table = window.findChild<QTableWidget*>("taskTable");
        auto *filter = window.findChild<QComboBox*>("taskStatusFilter");
        auto *resume = window.findChild<QPushButton*>("resumeSelectedTasks");
        auto *remove = window.findChild<QPushButton*>("removeSelectedTasks");
        auto *selectionSummary = window.findChild<QLabel*>("taskSelectionSummary");
        QVERIFY(table && filter && resume && remove && selectionSummary);
        table->setRowCount(3);
        for (int row = 0; row < 3; ++row) {
            table->setItem(row, 0, new QTableWidgetItem(QString("file-%1.bin").arg(row)));
            table->setItem(row, 1, new QTableWidgetItem("direct"));
            table->setItem(row, 2, new QTableWidgetItem("—"));
            table->setItem(row, 3, new QTableWidgetItem(row == 0 ? "已暂停" : row == 1 ? "失败：网络错误" : "正在跟随安全重定向…"));
            table->setItem(row, 4, new QTableWidgetItem(QString("file-%1.bin").arg(row)));
            table->setItem(row, 5, new QTableWidgetItem("0 B / 未知"));
            table->setItem(row, 6, new QTableWidgetItem("—"));
            table->setItem(row, 7, new QTableWidgetItem("2026-10-25 10:00:00"));
        }
        filter->setCurrentText("失败");
        QVERIFY(table->isRowHidden(0));
        QVERIFY(!table->isRowHidden(1));
        QCOMPARE(table->item(1, 0)->toolTip(), QString("file-1.bin"));
        QCOMPARE(table->item(1, 3)->toolTip(), QString("失败：网络错误"));
        QCOMPARE(table->item(2, 3)->foreground().color(), QColor("#0e555e"));
        table->selectRow(1);
        QCOMPARE(selectionSummary->text(), QString("已选 1 项"));
        QVERIFY(resume->isEnabled());
        QVERIFY(remove->isEnabled());
    }
    void statusTextRemainsReadableAfterThemeSwitch() {
        MainWindow window;
        auto *table = window.findChild<QTableWidget*>("taskTable");
        auto *theme = window.findChild<QPushButton*>("themeToggle");
        QVERIFY(table && theme);
        table->setRowCount(1);
        table->setItem(0, 0, new QTableWidgetItem("pending.bin"));
        table->setItem(0, 1, new QTableWidgetItem("direct"));
        table->setItem(0, 2, new QTableWidgetItem("—"));
        table->setItem(0, 3, new QTableWidgetItem("失败：网络错误"));
        table->setItem(0, 4, new QTableWidgetItem("pending.bin"));
        table->setItem(0, 5, new QTableWidgetItem("0 B / 未知"));
        table->setItem(0, 6, new QTableWidgetItem("—"));
        table->setItem(0, 7, new QTableWidgetItem("2026-10-25 10:00:00"));
        table->setItem(0, 8, new QTableWidgetItem("—"));
        QCOMPARE(table->item(0, 3)->foreground().color(), QColor("#721f1f"));
        QVERIFY(window.styleSheet().contains("QTableWidget#taskTable::item:hover{background:#edf4f5;color:#20323d}"));
        theme->click();
        QCOMPARE(table->item(0, 3)->foreground().color(), QColor(Qt::white));
        QVERIFY(window.styleSheet().contains("QTableWidget#taskTable::item:hover{background:#2b414d;color:#e7eef0}"));
        theme->click();
        QCOMPARE(table->item(0, 3)->foreground().color(), QColor("#721f1f"));
    }
    void singleConnectionFallbackStatusUsesReadableColors() {
        MainWindow window;
        auto *table = window.findChild<QTableWidget*>("taskTable");
        QVERIFY(table);
        table->setRowCount(1);
        for (int column = 0; column < table->columnCount(); ++column)
            table->setItem(0, column, new QTableWidgetItem("—"));
        table->setItem(0, 3, new QTableWidgetItem("服务器不支持分块，改用单连接下载"));
        QCOMPARE(table->item(0, 3)->background().color(), QColor("#d4edf0"));
        QCOMPARE(table->item(0, 3)->foreground().color(), QColor("#0e555e"));
        QVERIFY(window.styleSheet().contains("QTableWidget#taskTable::item:hover{background:#edf4f5;color:#20323d}"));
    }
    void progressColumnUsesProgressDelegate() {
        MainWindow window;
        auto *table = window.findChild<QTableWidget*>("taskTable");
        QVERIFY(table);
        QVERIFY(qobject_cast<const QStyledItemDelegate*>(table->itemDelegateForColumn(2)));
    }
    void concurrentTaskProgressRefreshesAreBatched() {
        MainWindow window;
        auto *table = window.findChild<QTableWidget*>("taskTable");
        auto *refreshTimer = window.findChild<QTimer*>("taskUiRefreshTimer");
        QVERIFY(table);
        QVERIFY(refreshTimer);
        QCOMPARE(refreshTimer->interval(), 250);
        table->setRowCount(2);
        for (int row = 0; row < 2; ++row) {
            table->setItem(row, 0, new QTableWidgetItem(QString("file-%1.bin").arg(row)));
            table->setItem(row, 1, new QTableWidgetItem("direct"));
            table->setItem(row, 2, new QTableWidgetItem("旧进度"));
            table->setItem(row, 3, new QTableWidgetItem("下载中"));
            table->setItem(row, 4, new QTableWidgetItem("path"));
            table->setItem(row, 5, new QTableWidgetItem("旧传输量"));
            table->setItem(row, 6, new QTableWidgetItem("旧速度"));
            table->setItem(row, 7, new QTableWidgetItem("time"));
            table->setItem(row, 8, new QTableWidgetItem("旧剩余时间"));
            table->setItem(row, 9, new QTableWidgetItem("旧磁盘速度"));
        }
        window.queueTaskProgress(0, 512, 1024, 512.0, 256.0);
        window.queueTaskProgress(1, 256, 1024, 256.0);
        QCOMPARE(table->item(0, 5)->text(), QString("旧传输量"));
        QCOMPARE(table->item(1, 5)->text(), QString("旧传输量"));
        QTRY_COMPARE_WITH_TIMEOUT(table->item(0, 2)->text(), QString("50%"), 1000);
        QCOMPARE(table->item(0, 5)->text(), formatTransferProgress(512, 1024));
        QCOMPARE(table->item(1, 2)->text(), QString("25%"));
        QCOMPARE(table->item(1, 5)->text(), formatTransferProgress(256, 1024));
        QCOMPARE(table->item(0, 6)->text(), formatDownloadSpeed(512.0));
        QCOMPARE(table->item(0, 6)->text(), formatDownloadSpeed(512.0));
    }
    void downloadRequestAndRefreshBudgetsAdaptToSystemLoad() {
        MainWindow window;
        auto *files = window.findChild<QSpinBox*>("fileConcurrency");
        auto *chunks = window.findChild<QSpinBox*>("chunkThreads");
        auto *requests = window.findChild<QSpinBox*>("globalRequests");
        auto *threshold = window.findChild<QSpinBox*>("chunkThresholdMb");
        QVERIFY(files && chunks);
        QVERIFY(!requests);
        QVERIFY(!threshold);
        files->setValue(2);
        chunks->setValue(3);
        QCOMPARE(window.effectiveRequestLimit(8), 6);
        QCOMPARE(window.effectiveRequestLimit(4), 2);
        QCOMPARE(window.effectiveRequestLimit(2), 1);
        QCOMPARE(window.effectiveRequestLimit(0), 2);
        QCOMPARE(window.effectiveRangeThreadCount(8, qint64(2) * 1024 * 1024 * 1024), 3);
        QCOMPARE(window.effectiveRangeThreadCount(4, qint64(2) * 1024 * 1024 * 1024), 1);
        QCOMPARE(window.effectiveRangeThreadCount(2, qint64(2) * 1024 * 1024 * 1024), 1);
        QCOMPARE(window.taskProgressRefreshInterval(0, 6), 250);
        QCOMPARE(window.taskProgressRefreshInterval(3, 6), 625);
        QCOMPARE(window.taskProgressRefreshInterval(6, 6), 1000);
    }
    void hostConcurrencyProfilePersistsRateLimitsAndRecoversGradually() {
        MainWindow window;
        bool known = true;
        QCOMPARE(window.savedHostRangeThreadLimit("mirror.example", 6, &known), 6);
        QVERIFY(!known);
        window.saveHostRangeProfile("mirror.example", 3, 2.5 * 1024 * 1024, true);
        QCOMPARE(window.savedHostRangeThreadLimit("mirror.example", 6, &known), 3);
        QVERIFY(known);
        window.saveHostRangeProfile("mirror.example", 6, 4.0 * 1024 * 1024, false);
        QCOMPARE(window.savedHostRangeThreadLimit("mirror.example", 6, &known), 4);
        QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
        settings.beginGroup("downloadHostProfiles");
        const QStringList groups = settings.childGroups();
        QCOMPARE(groups.size(), 1);
        settings.beginGroup(groups.first());
        QCOMPARE(settings.value("lastNetworkBytesPerSecond").toDouble(), 4.0 * 1024 * 1024);
        QCOMPARE(settings.value("rateLimitCount").toInt(), 1);
    }
    void downloadResourcePolicyScalesWithHardwareAndFileSize() {
        using namespace DownloadResourcePolicy;
        QCOMPARE(replyBufferBytes, qint64(256 * 1024));
        QCOMPARE(rangeThresholdBytes(), qint64(1024) * 1024);
        QCOMPARE(rangeThreadCount(qint64(512) * 1024 * 1024, 8, 6, 1), 2);
        QCOMPARE(rangeThreadCount(qint64(4) * 1024 * 1024 * 1024, 8, 6, 2), 3);
        QCOMPARE(rangeThreadCount(qint64(32) * 1024 * 1024 * 1024, 8, 6, 2), 3);
        QCOMPARE(rangeThreadCount(qint64(94) * 1024 * 1024 * 1024, 8, 6, 1), 6);
    }
    void hostAndDiskPoliciesAdaptFromMeasurements() {
        using namespace DownloadResourcePolicy;
        QCOMPARE(hostRangeThreadLimit(6, 0), 6);
        QCOMPARE(hostRangeThreadLimit(6, 3), 3);
        QCOMPARE(hostRangeThreadLimit(2, 6), 2);
        QCOMPARE(nextHostRangeThreadLimit(4, 6, true), 3);
        QCOMPARE(nextHostRangeThreadLimit(4, 6, false), 5);
        QCOMPARE(nextHostRangeThreadLimit(6, 3, false), 6);
        QCOMPARE(writebackBatchBytesForSpeed(2.0 * 1024 * 1024), qint64(1 * 1024 * 1024));
        QCOMPARE(writebackBatchBytesForSpeed(20.0 * 1024 * 1024), qint64(4 * 1024 * 1024));
        QCOMPARE(writebackBatchBytesForSpeed(80.0 * 1024 * 1024), qint64(16 * 1024 * 1024));
        QCOMPARE(replyBufferBytesForDiskSpeed(2.0 * 1024 * 1024), qint64(64 * 1024));
        QCOMPARE(replyBufferBytesForDiskSpeed(20.0 * 1024 * 1024), qint64(128 * 1024));
        QCOMPARE(replyBufferBytesForDiskSpeed(80.0 * 1024 * 1024), replyBufferBytes);
    }
    void taskRowsSortByFilenameAndKeepJobRowsMapped() {
        MainWindow window;
        auto *table = window.findChild<QTableWidget*>("taskTable");
        QVERIFY(table);
        table->setRowCount(2);
        table->setItem(0, 0, new QTableWidgetItem("zeta.safetensors"));
        table->setItem(0, 1, new QTableWidgetItem("Hugging Face"));
        table->setItem(0, 2, new QTableWidgetItem("100%"));
        table->setItem(0, 3, new QTableWidgetItem("完成"));
        table->setItem(0, 4, new QTableWidgetItem("zeta.safetensors"));
        table->setItem(0, 5, new QTableWidgetItem("1 GB / 1 GB"));
        table->setItem(0, 6, new QTableWidgetItem("—"));
        table->setItem(0, 7, new QTableWidgetItem("2026-10-25 10:00:00"));
        table->setItem(1, 0, new QTableWidgetItem("alpha.safetensors"));
        table->setItem(1, 1, new QTableWidgetItem("Hugging Face"));
        table->setItem(1, 2, new QTableWidgetItem("100%"));
        table->setItem(1, 3, new QTableWidgetItem("完成"));
        table->setItem(1, 4, new QTableWidgetItem("alpha.safetensors"));
        table->setItem(1, 5, new QTableWidgetItem("1 GB / 1 GB"));
        table->setItem(1, 6, new QTableWidgetItem("—"));
        table->setItem(1, 7, new QTableWidgetItem("2026-10-25 10:01:00"));
        DownloadJob first;
        first.destination = "zeta.safetensors";
        first.row = 0;
        DownloadJob second;
        second.destination = "alpha.safetensors";
        second.row = 1;
        window.downloadJobs_.insert(0, first);
        window.downloadJobs_.insert(1, second);

        QVERIFY(window.sortTasksByColumn(0, Qt::AscendingOrder));
        QCOMPARE(table->item(0, 0)->text(), QString("alpha.safetensors"));
        QCOMPARE(table->item(1, 0)->text(), QString("zeta.safetensors"));
        QCOMPARE(window.downloadJobs_.value(0).destination, QString("alpha.safetensors"));
        QCOMPARE(window.downloadJobs_.value(0).row, 0);
        QCOMPARE(window.downloadJobs_.value(1).destination, QString("zeta.safetensors"));
        QCOMPARE(window.downloadJobs_.value(1).row, 1);
    }
    void taskHeaderClickTogglesAscendingAndDescending() {
        MainWindow window;
        auto *table = window.findChild<QTableWidget*>("taskTable");
        QVERIFY(table);
        table->setRowCount(2);
        for (int row = 0; row < 2; ++row) {
            table->setItem(row, 0, new QTableWidgetItem(row == 0 ? "zeta.bin" : "alpha.bin"));
            table->setItem(row, 1, new QTableWidgetItem("direct"));
            table->setItem(row, 2, new QTableWidgetItem("100%"));
            table->setItem(row, 3, new QTableWidgetItem("完成"));
            table->setItem(row, 4, new QTableWidgetItem("path"));
            table->setItem(row, 5, new QTableWidgetItem("1 MB / 1 MB"));
            table->setItem(row, 6, new QTableWidgetItem("—"));
            table->setItem(row, 7, new QTableWidgetItem("2026-10-25 10:00:00"));
        }
        auto *header = table->horizontalHeader();
        QVERIFY(QMetaObject::invokeMethod(header, "sectionClicked", Qt::DirectConnection, Q_ARG(int, 0)));
        QCOMPARE(table->item(0, 0)->text(), QString("alpha.bin"));
        QCOMPARE(header->sortIndicatorOrder(), Qt::AscendingOrder);
        QVERIFY(QMetaObject::invokeMethod(header, "sectionClicked", Qt::DirectConnection, Q_ARG(int, 0)));
        QCOMPARE(table->item(0, 0)->text(), QString("zeta.bin"));
        QCOMPARE(header->sortIndicatorOrder(), Qt::DescendingOrder);
    }
    void draggingAcrossTaskRowsSelectsMultipleFiles() {
        MainWindow window;
        window.resize(1000, 700);
        window.pages_->setCurrentIndex(1);
        auto *table = window.findChild<QTableWidget*>("taskTable");
        auto *selectionSummary = window.findChild<QLabel*>("taskSelectionSummary");
        QVERIFY(table && selectionSummary);
        table->setRowCount(3);
        for (int row = 0; row < 3; ++row) {
            table->setItem(row, 0, new QTableWidgetItem(QString("file-%1.bin").arg(row)));
            table->setItem(row, 1, new QTableWidgetItem("direct"));
            table->setItem(row, 2, new QTableWidgetItem("—"));
            table->setItem(row, 3, new QTableWidgetItem("完成"));
            table->setItem(row, 4, new QTableWidgetItem(QString("path-%1").arg(row)));
            table->setItem(row, 5, new QTableWidgetItem("1 MB / 1 MB"));
            table->setItem(row, 6, new QTableWidgetItem("—"));
            table->setItem(row, 7, new QTableWidgetItem("2026-10-25 10:00:00"));
        }
        window.show();
        QCoreApplication::processEvents();
        const QPoint first = table->visualRect(table->model()->index(0, 0)).center();
        QVERIFY(table->visualRect(table->model()->index(0, 0)).isValid());
        QSignalSpy selectionChanges(table->selectionModel(), &QItemSelectionModel::selectionChanged);
        const QPoint blank(table->viewport()->width() - 5, table->viewport()->height() - 5);
        QVERIFY(!table->indexAt(blank).isValid());
        int percent = 0;
        QTimer progressUpdates;
        connect(&progressUpdates, &QTimer::timeout, table, [&percent, &window] {
            const qint64 bytes = (percent++ % 100) * 1024;
            window.queueTaskProgress(0, bytes, 100 * 1024, 1024.0);
        });
        progressUpdates.start(5);
        QTest::mousePress(table->viewport(), Qt::LeftButton, Qt::NoModifier, blank);
        QTest::qWait(600);
        QTest::mouseMove(table->viewport(), first, 50);
        const int rowSelectionChangeCount = selectionChanges.count();
        QVERIFY(rowSelectionChangeCount > 0);
        for (int x = 1; x <= 5; ++x)
            QTest::mouseMove(table->viewport(), first + QPoint(x, 0), 0);
        QCOMPARE(selectionChanges.count(), rowSelectionChangeCount);
        QCOMPARE(selectionSummary->text(), QString("已选 0 项"));
        QTest::mouseRelease(table->viewport(), Qt::LeftButton, Qt::NoModifier, first);
        progressUpdates.stop();
        QCOMPARE(selectionSummary->text(), QString("已选 3 项"));
        QVERIFY(table->selectionModel()->isRowSelected(0, QModelIndex()));
        QVERIFY(table->selectionModel()->isRowSelected(1, QModelIndex()));
        QVERIFY(table->selectionModel()->isRowSelected(2, QModelIndex()));
    }
    void savedDownloadTasksAreRestoredAsInterruptedWithoutAutoResume() {
        QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
        settings.beginWriteArray("downloadTasks", 1);
        settings.setArrayIndex(0);
        settings.setValue("name", "weights.bin");
        settings.setValue("source", "Hugging Face");
        settings.setValue("progress", "12%");
        settings.setValue("state", "下载中");
        settings.setValue("destination", "D:/models/weights.bin");
        settings.setValue("transferred", "12 MB / 100 MB");
        settings.setValue("addedAt", "2026-10-25 10:15:00");
        settings.endArray();
        settings.sync();
        QCOMPARE(settings.beginReadArray("downloadTasks"), 1);
        settings.endArray();
        {
            MainWindow window;
            auto *table = window.findChild<QTableWidget*>("taskTable");
            QVERIFY(table);
            QCOMPARE(table->rowCount(), 1);
            QCOMPARE(table->item(0, 0)->text(), QString("weights.bin"));
            QCOMPARE(table->item(0, 3)->text(), QString("上次运行中断（未自动恢复）"));
            QCOMPARE(table->item(0, 4)->text(), QString("D:/models/weights.bin"));
            QCOMPARE(table->item(0, 5)->text(), QString("12 MB / 100 MB"));
            QCOMPARE(table->item(0, 7)->text(), QString("2026-10-25 10:15:00"));
        }
        settings.remove("downloadTasks");
        settings.sync();
    }
    void missingDestinationDirectoryIsCreatedBeforeDownload() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString destination = temporary.filePath("missing-parent/model.bin");
        QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
        settings.beginWriteArray("downloadTasks", 1);
        settings.setArrayIndex(0);
        settings.setValue("name", "model.bin");
        settings.setValue("source", "direct");
        settings.setValue("jobSource", "direct");
        settings.setValue("progress", "—");
        settings.setValue("state", "失败：待重试");
        settings.setValue("destination", destination);
        settings.setValue("transferred", "0 B / 4 B");
        settings.setValue("path", "model.bin");
        settings.setValue("url", "http://127.0.0.1:1/model.bin");
        settings.setValue("size", 4);
        settings.endArray();
        settings.sync();
        MainWindow window;
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        auto *retry = window.findChild<QPushButton*>("allStartDownloads");
        QVERIFY(tasks && retry);
        retry->click();
        QVERIFY(tasks->item(0, 3)->text() != QString("失败：无法创建临时文件"));
        QVERIFY(QDir(QFileInfo(destination).absolutePath()).exists());
        QVERIFY(!QFileInfo::exists(destination));
    }
    void clearFinishedTasksKeepsFailedRowsForReview() {
        QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
        settings.beginWriteArray("downloadTasks", 3);
        const QStringList states{"完成", "已取消", "失败：网络错误"};
        for (int i = 0; i < states.size(); ++i) {
            settings.setArrayIndex(i);
            settings.setValue("name", QString("file-%1.bin").arg(i));
            settings.setValue("source", "direct");
            settings.setValue("progress", "—");
            settings.setValue("state", states[i]);
            settings.setValue("destination", QString("D:/models/file-%1.bin").arg(i));
            settings.setValue("transferred", "—");
        }
        settings.endArray();
        settings.sync();
        MainWindow window;
        auto *table = window.findChild<QTableWidget*>("taskTable");
        auto *clear = window.findChild<QPushButton*>("clearFinishedTasks");
        QVERIFY(table && clear);
        QCOMPARE(table->rowCount(), 3);
        QTimer::singleShot(0, &window, [] {
            if (auto *dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
                dialog->button(QMessageBox::Yes)->click();
        });
        clear->click();
        QCOMPARE(table->rowCount(), 1);
        QCOMPARE(table->item(0, 3)->text(), QString("失败：网络错误"));
    }
    void selectedFinishedTaskRecordCanBeDeleted() {
        QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
        settings.beginWriteArray("downloadTasks", 1);
        settings.setArrayIndex(0);
        settings.setValue("name", "finished.bin");
        settings.setValue("source", "直接链接");
        settings.setValue("progress", "100%");
        settings.setValue("state", "完成");
        settings.setValue("destination", "D:/models/finished.bin");
        settings.setValue("transferred", "4 B / 4 B");
        settings.endArray();
        settings.sync();
        {
            MainWindow window;
            auto *tasks = window.findChild<QTableWidget*>("taskTable");
            auto *remove = window.findChild<QPushButton*>("removeSelectedTasks");
            QVERIFY(tasks && remove);
            tasks->selectRow(0);
            QTimer::singleShot(0, &window, [] {
                if (auto *dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
                    dialog->button(QMessageBox::Yes)->click();
            });
            remove->click();
            QCOMPARE(tasks->rowCount(), 0);
        }
        settings.remove("downloadTasks");
        settings.sync();
    }
    void deletingTaskCanAlsoRemoveItsLocalFile() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString destination = temporary.filePath("DeepSeek-V4.1-Flash-1017/text_encoder/model.safetensors");
        QVERIFY(QDir().mkpath(QFileInfo(destination).absolutePath()));
        QFile localFile(destination);
        QVERIFY(localFile.open(QIODevice::WriteOnly));
        QCOMPARE(localFile.write("model"), qint64(5));
        localFile.close();

        QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
        settings.beginWriteArray("downloadTasks", 1);
        settings.setArrayIndex(0);
        settings.setValue("name", "finished.bin");
        settings.setValue("source", "直接链接");
        settings.setValue("progress", "100%");
        settings.setValue("state", "完成");
        settings.setValue("destination", destination);
        settings.setValue("transferred", "5 B / 5 B");
        settings.setValue("path", "finished.bin");
        settings.setValue("url", "http://127.0.0.1:1/finished.bin");
        settings.setValue("size", 5);
        settings.endArray();
        settings.sync();
        {
            MainWindow window;
            window.folder_->setText(temporary.path());
            auto *tasks = window.findChild<QTableWidget*>("taskTable");
            auto *remove = window.findChild<QPushButton*>("removeSelectedTasks");
            QVERIFY(tasks && remove);
            tasks->selectRow(0);
            bool foundLocalDeleteOption = false;
            QTimer::singleShot(0, &window, [&foundLocalDeleteOption] {
                auto *dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                if (!dialog) return;
                auto *option = dialog->checkBox();
                foundLocalDeleteOption = option && option->text().contains("删除已下载的本地文件");
                if (option) option->setChecked(true);
                dialog->button(QMessageBox::Yes)->click();
            });
            remove->click();
            QVERIFY(foundLocalDeleteOption);
            QVERIFY(!QFileInfo::exists(destination));
            QVERIFY(!QFileInfo::exists(temporary.filePath("DeepSeek-V4.1-Flash-1017")));
            QCOMPARE(tasks->rowCount(), 0);
        }
        settings.remove("downloadTasks");
        settings.sync();
    }
    void activeDownloadTaskCanBeStoppedAndDeleted() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        int acceptedConnections = 0;
        connect(&server, &QTcpServer::newConnection, &server, [&server, &acceptedConnections] {
            while (server.hasPendingConnections()) {
                ++acceptedConnections;
                server.nextPendingConnection()->setParent(&server);
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        MainWindow window;
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        auto *remove = window.findChild<QPushButton*>("removeSelectedTasks");
        QVERIFY(tasks && remove);
        const int row = tasks->rowCount();
        const QString destination = temporary.filePath("active.bin");
        const QUrl url(QString("http://127.0.0.1:%1/active.bin").arg(server.serverPort()));
        tasks->insertRow(row);
        tasks->setItem(row, 0, new QTableWidgetItem("active.bin"));
        tasks->setItem(row, 1, new QTableWidgetItem("direct"));
        tasks->setItem(row, 2, new QTableWidgetItem("0%"));
        tasks->setItem(row, 3, new QTableWidgetItem("下载中"));
        tasks->setItem(row, 4, new QTableWidgetItem(destination));
        tasks->setItem(row, 5, new QTableWidgetItem("0 B / 16 B"));
        tasks->setItem(row, 6, new QTableWidgetItem("—"));
        tasks->setItem(row, 7, new QTableWidgetItem("time"));
        tasks->setItem(row, 8, new QTableWidgetItem("—"));
        DownloadJob job{"active.bin", destination, url, 16, row, false, "直接链接"};
        window.downloadJobs_.insert(row, job);
        auto *reply = window.network_->get(QNetworkRequest(url));
        auto *partial = new QFile(destination + ".part", &window);
        QVERIFY(partial->open(QIODevice::ReadWrite));
        QCOMPARE(partial->write("abcd"), qint64(4));
        partial->flush();
        window.activeFiles_.insert(reply, partial);
        window.taskController_.enqueue(job);
        DownloadJob scheduled;
        QVERIFY(window.taskController_.takeNextForStart(1, scheduled));
        QTRY_VERIFY_WITH_TIMEOUT(acceptedConnections > 0, 3000);
        tasks->selectRow(row);
        QVERIFY(remove->isEnabled());
        bool promptExplainsStop = false;
        QTimer::singleShot(0, &window, [&promptExplainsStop] {
            auto *dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!dialog) return;
            promptExplainsStop = dialog->text().contains("活动下载会立即停止");
            dialog->button(QMessageBox::Yes)->click();
        });
        remove->click();
        QVERIFY(promptExplainsStop);
        QCOMPARE(tasks->rowCount(), row);
        QVERIFY(window.activeFiles_.isEmpty());
        QCOMPARE(window.taskController_.activeCount(), 0);
        QVERIFY(!QFileInfo::exists(destination + ".part"));
    }
    void deleteAllTasksRemovesRecordsAndPartialFilesOnly() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString partial = temporary.filePath("unfinished.bin.part");
        const QString completed = temporary.filePath("finished.bin");
        QFile partialFile(partial);
        QVERIFY(partialFile.open(QIODevice::WriteOnly));
        partialFile.write("partial");
        partialFile.close();
        QFile completedFile(completed);
        QVERIFY(completedFile.open(QIODevice::WriteOnly));
        completedFile.write("done");
        completedFile.close();

        QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
        settings.beginWriteArray("downloadTasks", 2);
        for (int i = 0; i < 2; ++i) {
            settings.setArrayIndex(i);
            settings.setValue("name", i == 0 ? "unfinished.bin" : "finished.bin");
            settings.setValue("source", "直接链接");
            settings.setValue("progress", "—");
            settings.setValue("state", i == 0 ? "已取消" : "完成");
            settings.setValue("destination", i == 0 ? temporary.filePath("unfinished.bin") : completed);
            settings.setValue("transferred", "0 B / 未知");
            settings.setValue("path", i == 0 ? "unfinished.bin" : "finished.bin");
            settings.setValue("url", QString("http://127.0.0.1:1/file%1.bin").arg(i));
        }
        settings.endArray();
        settings.sync();
        {
            MainWindow window;
            auto *tasks = window.findChild<QTableWidget*>("taskTable");
            auto *deleteAll = window.findChild<QPushButton*>("deleteAllTasks");
            QVERIFY(tasks && deleteAll);
            QTimer::singleShot(0, &window, [] {
                if (auto *dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
                    dialog->button(QMessageBox::Yes)->click();
            });
            deleteAll->click();
            QCOMPARE(tasks->rowCount(), 0);
            QVERIFY(!QFileInfo::exists(partial));
            QVERIFY(QFileInfo::exists(completed));
        }
        settings.remove("downloadTasks");
        settings.sync();
    }
    void taskContextMenuShowsActionsForFailedTask() {
        QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
        settings.beginWriteArray("downloadTasks", 1);
        settings.setArrayIndex(0);
        settings.setValue("name", "failed.bin");
        settings.setValue("source", "直接链接");
        settings.setValue("progress", "—");
        settings.setValue("state", "失败：网络错误");
        settings.setValue("destination", "D:/models/failed.bin");
        settings.setValue("transferred", "0 B / 4 B");
        settings.setValue("path", "failed.bin");
        settings.setValue("url", "http://127.0.0.1:1/failed.bin");
        settings.setValue("size", 4);
        settings.endArray();
        settings.sync();
        MainWindow window;
        window.show();
        window.findChildren<QPushButton*>("nav")[1]->click();
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        QVERIFY(tasks);
        QCoreApplication::processEvents();
        bool sawOpen = false;
        bool sawRetry = false;
        bool sawRemove = false;
        QTimer::singleShot(0, &window, [&] {
            auto *menu = window.findChild<QMenu*>("taskContextMenu");
            if (!menu) return;
            for (auto *action : menu->actions()) {
                sawOpen |= action->objectName() == "openTaskLocationAction";
                sawRetry |= action->objectName() == "retryTaskAction";
                sawRemove |= action->objectName() == "removeTaskRecordAction";
            }
            menu->close();
        });
        QVERIFY(QMetaObject::invokeMethod(&window, "showTaskContextMenu", Qt::DirectConnection,
                                          Q_ARG(QPoint, QPoint(5, tasks->rowHeight(0) / 2))));
        QVERIFY(sawOpen);
        QVERIFY(sawRetry);
        QVERIFY(sawRemove);
        settings.remove("downloadTasks");
        settings.sync();
    }
    void multiSelectedTaskContextMenuOffersBulkActionsAndRetriesEverySelectedTask() {
        QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
        settings.beginWriteArray("downloadTasks", 2);
        for (int i = 0; i < 2; ++i) {
            settings.setArrayIndex(i);
            settings.setValue("name", i == 0 ? "failed.bin" : "canceled.bin");
            settings.setValue("source", "直接链接");
            settings.setValue("progress", "—");
            settings.setValue("state", i == 0 ? "失败：网络错误" : "已取消");
            settings.setValue("destination", QString("D:/models/%1.bin").arg(i));
            settings.setValue("transferred", "0 B / 4 B");
            settings.setValue("path", QString("%1.bin").arg(i));
            settings.setValue("url", "http://127.0.0.1:1/file.bin");
            settings.setValue("size", 4);
        }
        settings.endArray();
        settings.sync();
        {
            MainWindow window;
            window.taskController_.setGloballyPaused(true);
            window.show();
            window.findChildren<QPushButton*>("nav")[1]->click();
            auto *tasks = window.findChild<QTableWidget*>("taskTable");
            QVERIFY(tasks);
            tasks->selectionModel()->select(tasks->model()->index(0, 0),
                                            QItemSelectionModel::Select | QItemSelectionModel::Rows);
            tasks->selectionModel()->select(tasks->model()->index(1, 0),
                                            QItemSelectionModel::Select | QItemSelectionModel::Rows);
            QCOMPARE(tasks->selectionModel()->selectedRows().size(), 2);

            bool sawPause = false;
            bool sawResume = false;
            bool sawRemove = false;
            bool openDisabled = false;
            int individualRetryActions = 0;
            int individualRemoveActions = 0;
            QTimer::singleShot(0, &window, [&] {
                auto *menu = window.findChild<QMenu*>("taskContextMenu");
                if (!menu) return;
                for (auto *action : menu->actions()) {
                    sawPause |= action->objectName() == "pauseSelectedTasksAction";
                    sawResume |= action->objectName() == "resumeSelectedTasksAction";
                    sawRemove |= action->objectName() == "removeSelectedTasksAction";
                    if (action->objectName() == "openTaskLocationAction") openDisabled = !action->isEnabled();
                    individualRetryActions += action->objectName() == "retryTaskAction";
                    individualRemoveActions += action->objectName() == "removeTaskRecordAction";
                }
                menu->close();
            });
            QVERIFY(QMetaObject::invokeMethod(&window, "showTaskContextMenu", Qt::DirectConnection,
                                              Q_ARG(QPoint, QPoint(5, tasks->rowHeight(0) / 2))));
            QVERIFY(sawPause);
            QVERIFY(sawResume);
            QVERIFY(sawRemove);
            QVERIFY(openDisabled);
            QCOMPARE(individualRetryActions, 0);
            QCOMPARE(individualRemoveActions, 0);
            window.resumeSelectedTasks();
            QCOMPARE(tasks->item(0, 3)->text(), QString("排队中"));
            QCOMPARE(tasks->item(1, 3)->text(), QString("排队中"));
        }
        settings.remove("downloadTasks");
        settings.sync();
    }
    void singleDownloadCanBePausedAndContinued() {
        const QByteArray payload(1024 * 1024, 'p');
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server, payload] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket, payload] {
                    const QByteArray request = socket->readAll();
                    if (request.startsWith("HEAD ")) {
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: 1048576\r\nConnection: close\r\n\r\n");
                        socket->disconnectFromHost();
                        return;
                    }
                    QTimer::singleShot(50, socket, [socket, payload] {
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: 1048576\r\nContent-Type: application/octet-stream\r\nConnection: close\r\n\r\n" + payload);
                        socket->disconnectFromHost();
                    });
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        MainWindow window;
        auto *directory = window.findChild<QLineEdit*>("downloadDirectory");
        auto *files = window.findChild<QTableWidget*>("fileTable");
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        QLineEdit *input = nullptr;
        for (auto *line : window.findChildren<QLineEdit*>())
            if (line->placeholderText().contains("粘贴")) input = line;
        auto *download = window.findChild<QPushButton*>("downloadSelectedFiles");
        QVERIFY(directory && files && tasks && input && download);
        directory->setText(temporary.path());
        input->setText(QString("http://127.0.0.1:%1/paused.bin").arg(server.serverPort()));
        QVERIFY(QMetaObject::invokeMethod(&window, "resolve", Qt::DirectConnection));
        QTRY_COMPARE_WITH_TIMEOUT(files->rowCount(), 1, 3000);
        qobject_cast<QCheckBox*>(files->cellWidget(0, 0))->setChecked(true);
        download->click();
        QTRY_COMPARE_WITH_TIMEOUT(tasks->rowCount(), 1, 1000);
        QVERIFY(QMetaObject::invokeMethod(&window, "pauseTask", Qt::DirectConnection, Q_ARG(int, 0)));
        QCOMPARE(tasks->item(0, 3)->text(), QString("已暂停"));
        QTest::qWait(100);
        QCOMPARE(tasks->item(0, 3)->text(), QString("已暂停"));
        QVERIFY(QMetaObject::invokeMethod(&window, "continueTask", Qt::DirectConnection, Q_ARG(int, 0)));
        QTRY_COMPARE_WITH_TIMEOUT(tasks->item(0, 3)->text(), QString("完成"), 8000);
        QFile downloaded(tasks->item(0, 4)->text());
        QVERIFY(downloaded.open(QIODevice::ReadOnly));
        QCOMPARE(downloaded.readAll(), payload);
    }
    void pausingOneOfThreeTasksStartsTheNextQueuedTask() {
        QStringList requestedPaths;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server, &requestedPaths] {
            while (auto *socket = server.nextPendingConnection()) {
                auto request = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::readyRead, socket, [socket, request, &requestedPaths] {
                    *request += socket->readAll();
                    if (!request->contains("\r\n\r\n")) return;
                    requestedPaths.append(QString::fromLatin1(*request).section(' ', 1, 1));
                    const QByteArray body(1024 * 1024, 'd');
                    QTimer::singleShot(1200, socket, [socket, body] {
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(body.size()) +
                                      "\r\nContent-Type: application/octet-stream\r\nConnection: close\r\n\r\n" + body);
                        socket->disconnectFromHost();
                    });
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        MainWindow window;
        window.source_ = "直接链接";
        window.repository_.clear();
        window.revisionValue_.clear();
        window.folder_->setText(temporary.path());
        window.concurrency_->setValue(2);
        window.remoteFiles_.clear();
        for (int i = 0; i < 3; ++i) {
            RemoteFile file;
            file.path = QString("file%1.bin").arg(i);
            file.size = 1024 * 1024;
            file.downloadUrl = QUrl(QString("http://127.0.0.1:%1/file%2.bin").arg(server.serverPort()).arg(i));
            window.remoteFiles_.append(file);
        }
        window.showRepositoryFiles({});
        for (int row = 0; row < 3; ++row)
            qobject_cast<QCheckBox*>(window.files_->cellWidget(row, 0))->setChecked(true);
        window.download();
        QTRY_COMPARE_WITH_TIMEOUT(requestedPaths.size(), 2, 2000);
        QVERIFY(QMetaObject::invokeMethod(&window, "pauseTask", Qt::DirectConnection, Q_ARG(int, 0)));
        QTRY_VERIFY_WITH_TIMEOUT(requestedPaths.contains("/file2.bin"), 2000);
        QCOMPARE(window.tasks_->item(0, 3)->text(), QString("已暂停"));
        QCOMPARE(window.tasks_->item(2, 3)->text(), QString("下载中"));
        QVERIFY(QMetaObject::invokeMethod(&window, "continueTask", Qt::DirectConnection, Q_ARG(int, 0)));
        QCOMPARE(window.tasks_->item(0, 3)->text(), QString("排队中"));
        QCOMPARE(window.taskController_.firstPending().row, 0);
    }
    void deletingPausedTaskAsksAndCleansPartialDownload() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString destination = temporary.filePath("paused.bin");
        QFile partial(destination + ".part");
        QVERIFY(partial.open(QIODevice::WriteOnly));
        QCOMPARE(partial.write("partial"), qint64(7));
        partial.close();
        QFile etag(destination + ".part.etag");
        QVERIFY(etag.open(QIODevice::WriteOnly));
        etag.write("\"etag\"");
        etag.close();
        QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
        settings.beginWriteArray("downloadTasks", 1);
        settings.setArrayIndex(0);
        settings.setValue("name", "paused.bin");
        settings.setValue("source", "直接链接");
        settings.setValue("progress", "已暂停");
        settings.setValue("state", "已暂停");
        settings.setValue("destination", destination);
        settings.setValue("transferred", "7 B / 100 B");
        settings.setValue("path", "paused.bin");
        settings.setValue("url", "http://127.0.0.1:1/paused.bin");
        settings.setValue("size", 100);
        settings.endArray();
        settings.sync();
        {
            MainWindow window;
            auto *tasks = window.findChild<QTableWidget*>("taskTable");
            auto *remove = window.findChild<QPushButton*>("removeSelectedTasks");
            QVERIFY(tasks && remove);
            tasks->item(0, 3)->setText("已暂停");
            tasks->selectRow(0);
            QVERIFY(remove->isEnabled());
            QTimer::singleShot(0, &window, [] {
                if (auto *dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
                    dialog->button(QMessageBox::No)->click();
            });
            remove->click();
            QCOMPARE(tasks->rowCount(), 1);
            QVERIFY(QFileInfo::exists(destination + ".part"));
            tasks->selectRow(0);
            QTimer::singleShot(0, &window, [] {
                if (auto *dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
                    dialog->button(QMessageBox::Yes)->click();
            });
            remove->click();
            QCOMPARE(tasks->rowCount(), 0);
            QVERIFY(!QFileInfo::exists(destination + ".part"));
            QVERIFY(!QFileInfo::exists(destination + ".part.etag"));
        }
        settings.remove("downloadTasks");
        settings.sync();
    }
    void selectedInterruptedTaskCanBeContinued() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                    if (!socket->readAll().startsWith("GET ")) return;
                    socket->write("HTTP/1.1 200 OK\r\nContent-Length: 4\r\nConnection: close\r\n\r\ndata");
                    socket->disconnectFromHost();
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString destination = temporary.filePath("continue.bin");
        QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
        settings.beginWriteArray("downloadTasks", 1);
        settings.setArrayIndex(0);
        settings.setValue("name", "continue.bin");
        settings.setValue("source", "直接链接");
        settings.setValue("jobSource", "直接链接");
        settings.setValue("progress", "中断");
        settings.setValue("state", "下载中");
        settings.setValue("destination", destination);
        settings.setValue("transferred", "0 B / 4 B");
        settings.setValue("path", "continue.bin");
        settings.setValue("size", 4);
        settings.setValue("url", QString("http://127.0.0.1:%1/continue.bin").arg(server.serverPort()));
        settings.endArray();
        settings.sync();
        {
            MainWindow window;
            auto *tasks = window.findChild<QTableWidget*>("taskTable");
            auto *resume = window.findChild<QPushButton*>("resumeSelectedTasks");
            QVERIFY(tasks && resume);
            QCOMPARE(tasks->item(0, 3)->text(), QString("上次运行中断（未自动恢复）"));
            tasks->selectRow(0);
            resume->click();
            QTRY_COMPARE_WITH_TIMEOUT(tasks->item(0, 3)->text(), QString("完成"), 3000);
        }
        settings.remove("downloadTasks");
        settings.sync();
    }
    void canceledDownloadCanBeQueuedAgain() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
        settings.beginWriteArray("downloadTasks", 1);
        settings.setArrayIndex(0);
        settings.setValue("name", "canceled.bin");
        settings.setValue("source", "直接链接");
        settings.setValue("jobSource", "直接链接");
        settings.setValue("progress", "—");
        settings.setValue("state", "已取消");
        settings.setValue("destination", temporary.filePath("canceled.bin"));
        settings.setValue("transferred", "0 B / 4 B");
        settings.setValue("path", "canceled.bin");
        settings.setValue("size", 4);
        settings.setValue("url", "https://example.com/canceled.bin");
        settings.endArray();
        settings.sync();
        {
            MainWindow window;
            window.taskController_.setGloballyPaused(true);
            auto *tasks = window.findChild<QTableWidget*>("taskTable");
            auto *resume = window.findChild<QPushButton*>("resumeSelectedTasks");
            auto *filter = window.findChild<QComboBox*>("taskStatusFilter");
            QVERIFY(tasks && resume && filter);
            QCOMPARE(filter->findText("已取消") >= 0, true);
            tasks->selectRow(0);
            QVERIFY(resume->isEnabled());
            resume->click();
            QCOMPARE(tasks->item(0, 3)->text(), QString("排队中"));
            QCOMPARE(tasks->item(0, 6)->text(), QString("—"));
            QCOMPARE(tasks->item(0, 8)->text(), QString("—"));
            QCOMPARE(window.taskController_.pendingCount(), 1);
        }
        settings.remove("downloadTasks");
        settings.sync();
    }
    void startAllDownloadsStartsPausedAndCanceledTasks() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
        settings.beginWriteArray("downloadTasks", 2);
        for (int i = 0; i < 2; ++i) {
            settings.setArrayIndex(i);
            settings.setValue("name", i == 0 ? "paused.bin" : "canceled.bin");
            settings.setValue("source", "直接链接");
            settings.setValue("jobSource", "直接链接");
            settings.setValue("progress", "—");
            settings.setValue("state", i == 0 ? "已暂停" : "已取消");
            settings.setValue("destination", temporary.filePath(QString("%1.bin").arg(i)));
            settings.setValue("transferred", "0 B / 4 B");
            settings.setValue("path", QString("%1.bin").arg(i));
            settings.setValue("url", QString("http://127.0.0.1:%1/file.bin").arg(server.serverPort()));
            settings.setValue("size", 4);
        }
        settings.endArray();
        settings.sync();
        {
            MainWindow window;
            window.taskController_.setGloballyPaused(true);
            auto *tasks = window.findChild<QTableWidget*>("taskTable");
            auto *startAll = window.findChild<QPushButton*>("allStartDownloads");
            QVERIFY(tasks && startAll);
            startAll->click();
            QCOMPARE(tasks->item(0, 3)->text(), QString("下载中"));
            QCOMPARE(tasks->item(1, 3)->text(), QString("下载中"));
            QVERIFY(!window.taskController_.isGloballyPaused());
        }
        settings.remove("downloadTasks");
        settings.sync();
    }
    void retryRebuildsProviderDownloadLinksFromSavedTaskIdentity() {
        MainWindow window;
        DownloadJob huggingFace;
        huggingFace.source = "Hugging Face";
        huggingFace.repository = "org/model";
        huggingFace.revision = "main";
        huggingFace.path = "weights/model file.safetensors";
        huggingFace.url = QUrl("https://hf-mirror.com/old/signed/path?token=stale");
        const QUrl refreshedHuggingFace = window.refreshedTaskDownloadUrl(huggingFace);
        QCOMPARE(refreshedHuggingFace.host(), QString("hf-mirror.com"));
        QCOMPARE(refreshedHuggingFace.path(), QString("/org/model/resolve/main/weights/model file.safetensors"));
        QCOMPARE(QUrlQuery(refreshedHuggingFace).queryItemValue("download"), QString("true"));

        DownloadJob modelScope;
        modelScope.source = "ModelScope";
        modelScope.repository = "org/model";
        modelScope.revision = "master";
        modelScope.path = "weights/model.safetensors";
        modelScope.url = QUrl("https://old.example/expired");
        QCOMPARE(window.refreshedTaskDownloadUrl(modelScope),
                 modelScopeResolveUrl("org/model", "master", "weights/model.safetensors"));

        DownloadJob civitai;
        civitai.source = "Civitai";
        civitai.repository = "1224788/2864868";
        civitai.url = QUrl("https://civitai.com/api/download/models/1?token=stale");
        QCOMPARE(window.refreshedTaskDownloadUrl(civitai),
                 QUrl("https://civitai.com/api/download/models/2864868"));

        DownloadJob direct;
        direct.source = "直接链接";
        direct.url = QUrl("https://example.com/file.bin?key=preserve");
        QCOMPARE(window.refreshedTaskDownloadUrl(direct), direct.url);
    }
    void canceledRepositoryTaskRequeuesWithFreshDownloadUrlAfterPartialFileIsGone() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString destination = temporary.filePath("model.bin");
        QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
        settings.beginWriteArray("downloadTasks", 1);
        settings.setArrayIndex(0);
        settings.setValue("name", "model.bin");
        settings.setValue("source", "Hugging Face");
        settings.setValue("jobSource", "Hugging Face");
        settings.setValue("progress", "—");
        settings.setValue("state", "已取消");
        settings.setValue("destination", destination);
        settings.setValue("transferred", "—");
        settings.setValue("path", "model.bin");
        settings.setValue("repository", "org/model");
        settings.setValue("revision", "main");
        settings.setValue("size", 16);
        settings.setValue("url", "https://huggingface.co/old/signed/path?token=expired");
        settings.endArray();
        settings.sync();
        {
            MainWindow window;
            window.taskController_.setGloballyPaused(true);
            auto *tasks = window.findChild<QTableWidget*>("taskTable");
            auto *resume = window.findChild<QPushButton*>("resumeSelectedTasks");
            QVERIFY(tasks && resume);
            tasks->selectRow(0);
            resume->click();
            QCOMPARE(tasks->item(0, 3)->text(), QString("排队中"));
            QCOMPARE(window.taskController_.pendingCount(), 1);
            QCOMPARE(window.taskController_.firstPending().url,
                     QUrl("https://huggingface.co/org/model/resolve/main/model.bin?download=true"));
            QVERIFY(!QFileInfo::exists(destination + ".part"));
        }
        settings.remove("downloadTasks");
        settings.sync();
    }
    void interruptedTaskCanBeRetriedAfterRestart() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                    const QByteArray request = socket->readAll();
                    if (!request.startsWith("GET ")) return;
                    socket->write("HTTP/1.1 200 OK\r\nContent-Length: 4\r\nContent-Type: application/octet-stream\r\nConnection: close\r\n\r\ndata");
                    socket->disconnectFromHost();
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString destination = temporary.filePath("retry.bin");
        QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
        settings.beginWriteArray("downloadTasks", 1);
        settings.setArrayIndex(0);
        settings.setValue("name", "retry.bin");
        settings.setValue("source", "直接链接");
        settings.setValue("progress", "2%");
        settings.setValue("state", "下载中");
        settings.setValue("destination", destination);
        settings.setValue("transferred", "2 B / 4 B");
        settings.setValue("path", "retry.bin");
        settings.setValue("size", 4);
        settings.setValue("overwrite", false);
        settings.setValue("url", QString("http://127.0.0.1:%1/retry.bin").arg(server.serverPort()));
        settings.endArray();
        settings.sync();
        MainWindow window;
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        auto *retry = window.findChild<QPushButton*>("allStartDownloads");
        QVERIFY(tasks && retry);
        QCOMPARE(tasks->item(0, 3)->text(), QString("上次运行中断（未自动恢复）"));
        retry->click();
        QTRY_COMPARE_WITH_TIMEOUT(tasks->item(0, 3)->text(), QString("完成"), 3000);
        QFile completed(destination);
        QVERIFY(completed.open(QIODevice::ReadOnly));
        QCOMPARE(completed.readAll(), QByteArray("data"));
    }
    void retryAfterRestartResumesSavedPartialRange() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        bool sawRange = false;
        connect(&server, &QTcpServer::newConnection, &server, [&server, &sawRange] {
            while (auto *socket = server.nextPendingConnection()) {
                const auto requestBytes = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::readyRead, socket, [socket, requestBytes, &sawRange] {
                    *requestBytes += socket->readAll();
                    if (!requestBytes->contains("\r\n\r\n")) return;
                    sawRange = requestBytes->contains("Range: bytes=2-\r\n") &&
                               requestBytes->contains("If-Range: \"persisted-v1\"\r\n");
                    socket->write("HTTP/1.1 206 Partial Content\r\nContent-Length: 2\r\nContent-Range: bytes 2-3/4\r\nETag: \"persisted-v1\"\r\nContent-Type: application/octet-stream\r\nConnection: close\r\n\r\nta");
                    socket->disconnectFromHost();
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString destination = temporary.filePath("persisted-resume.bin");
        QFile partial(destination + ".part");
        QVERIFY(partial.open(QIODevice::WriteOnly));
        QCOMPARE(partial.write("da"), qint64(2));
        partial.close();
        QFile etag(destination + ".part.etag");
        QVERIFY(etag.open(QIODevice::WriteOnly));
        QCOMPARE(etag.write("\"persisted-v1\""), qint64(14));
        etag.close();
        QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
        settings.beginWriteArray("downloadTasks", 1);
        settings.setArrayIndex(0);
        settings.setValue("name", "persisted-resume.bin");
        settings.setValue("source", "直接链接");
        settings.setValue("progress", "2 B / 4 B");
        settings.setValue("state", "下载中");
        settings.setValue("destination", destination);
        settings.setValue("transferred", "2 B / 4 B");
        settings.setValue("path", "persisted-resume.bin");
        settings.setValue("size", 4);
        settings.setValue("url", QString("http://127.0.0.1:%1/persisted-resume.bin").arg(server.serverPort()));
        settings.endArray();
        settings.sync();
        MainWindow window;
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        QVERIFY(tasks);
        QCOMPARE(tasks->item(0, 3)->text(), QString("上次运行中断（未自动恢复）"));
        window.findChild<QPushButton*>("allStartDownloads")->click();
        QTRY_COMPARE_WITH_TIMEOUT(tasks->item(0, 3)->text(), QString("完成"), 3000);
        QVERIFY(sawRange);
        QFile completed(destination);
        QVERIFY(completed.open(QIODevice::ReadOnly));
        QCOMPARE(completed.readAll(), QByteArray("data"));
    }
    void downloadProgressIsPeriodicallySavedToTaskHistory() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server] {
            while (auto *socket = server.nextPendingConnection()) {
                const auto requestBytes = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::readyRead, socket, [socket, requestBytes] {
                    *requestBytes += socket->readAll();
                    if (!requestBytes->contains("\r\n\r\n")) return;
                    if (requestBytes->startsWith("HEAD ")) {
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: 2097152\r\nConnection: close\r\n\r\n");
                        socket->disconnectFromHost();
                    } else if (requestBytes->startsWith("GET ")) {
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: 2097152\r\nContent-Type: application/octet-stream\r\nConnection: close\r\n\r\n");
                        auto *timer = new QTimer(socket);
                        const auto offset = std::make_shared<qint64>(0);
                        connect(timer, &QTimer::timeout, socket, [socket, timer, offset] {
                            const qint64 remaining = 2 * 1024 * 1024 - *offset;
                            if (remaining <= 0) { timer->stop(); socket->disconnectFromHost(); return; }
                            const qint64 chunk = qMin<qint64>(8192, remaining);
                            socket->write(QByteArray(int(chunk), 'x'));
                            socket->flush();
                            *offset += chunk;
                        });
                        timer->start(20);
                    }
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        MainWindow window;
        auto *directory = window.findChild<QLineEdit*>("downloadDirectory");
        QLineEdit *input = nullptr;
        for (auto *line : window.findChildren<QLineEdit*>())
            if (line->placeholderText().contains("粘贴")) input = line;
        auto *files = window.findChild<QTableWidget*>("fileTable");
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        QVERIFY(directory && input && files && tasks);
        directory->setText(temporary.path());
        input->setText(QString("http://127.0.0.1:%1/slow.bin").arg(server.serverPort()));
        QVERIFY(QMetaObject::invokeMethod(&window, "resolve", Qt::DirectConnection));
        QTRY_COMPARE_WITH_TIMEOUT(files->rowCount(), 1, 3000);
        qobject_cast<QCheckBox*>(files->cellWidget(0, 0))->setChecked(true);
        QVERIFY(QMetaObject::invokeMethod(&window, "download", Qt::DirectConnection));
        QTRY_COMPARE_WITH_TIMEOUT(tasks->rowCount(), 1, 3000);
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            QSettings saved(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
            if (saved.beginReadArray("downloadTasks") < 1) return false;
            saved.setArrayIndex(0);
            const QString transferred = saved.value("transferred").toString();
            saved.endArray();
            return transferred != "0 B / 2.00 MB" && transferred.contains("/");
        }(), 8000);
        window.findChild<QPushButton*>("cancelDownloads")->click();
    }
    void closingWindowSavesInterruptedStateAndKeepsPartialFile() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        int getRequests = 0;
        connect(&server, &QTcpServer::newConnection, &server, [&server, &getRequests] {
            while (auto *socket = server.nextPendingConnection()) {
                const auto requestBytes = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::readyRead, socket, [socket, requestBytes, &getRequests] {
                    *requestBytes += socket->readAll();
                    if (!requestBytes->contains("\r\n\r\n")) return;
                    if (requestBytes->startsWith("HEAD ")) {
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: 1000\r\nConnection: close\r\n\r\n");
                        socket->disconnectFromHost();
                    } else if (requestBytes->startsWith("GET ")) {
                        ++getRequests;
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: 1000\r\nContent-Type: application/octet-stream\r\nConnection: keep-alive\r\n\r\n");
                        socket->flush();
                    }
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        auto *window = new MainWindow;
        auto *directory = window->findChild<QLineEdit*>("downloadDirectory");
        QLineEdit *input = nullptr;
        for (auto *line : window->findChildren<QLineEdit*>())
            if (line->placeholderText().contains("粘贴")) input = line;
        auto *files = window->findChild<QTableWidget*>("fileTable");
        auto *tasks = window->findChild<QTableWidget*>("taskTable");
        QVERIFY(directory && input && files && tasks);
        directory->setText(temporary.path());
        input->setText(QString("http://127.0.0.1:%1/interrupted.bin").arg(server.serverPort()));
        QVERIFY(QMetaObject::invokeMethod(window, "resolve", Qt::DirectConnection));
        QTRY_COMPARE_WITH_TIMEOUT(files->rowCount(), 1, 3000);
        qobject_cast<QCheckBox*>(files->cellWidget(0, 0))->setChecked(true);
        QVERIFY(QMetaObject::invokeMethod(window, "download", Qt::DirectConnection));
        QTRY_COMPARE_WITH_TIMEOUT(getRequests, 1, 3000);
        const QString destination = tasks->item(0, 4)->text();
        QVERIFY(QFileInfo::exists(destination + ".part"));
        delete window;
        QSettings saved(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
        QCOMPARE(saved.beginReadArray("downloadTasks"), 1);
        saved.setArrayIndex(0);
        QCOMPARE(saved.value("state").toString(), QString("上次运行中断（未自动恢复）"));
        QCOMPARE(saved.value("repository").toString(), QString("127.0.0.1:%1/interrupted.bin").arg(server.serverPort()));
        QCOMPARE(saved.value("revision").toString(), QString());
        saved.endArray();
        QVERIFY(QFileInfo::exists(destination + ".part"));
        MainWindow reopened;
        QCOMPARE(reopened.findChild<QTableWidget*>("taskTable")->item(0, 3)->text(), QString("上次运行中断（未自动恢复）"));
    }
    void closingWindowPreservesActiveChunkResumeState() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        int chunkRequests = 0;
        connect(&server, &QTcpServer::newConnection, &server, [&server, &chunkRequests] {
            while (auto *socket = server.nextPendingConnection()) {
                const auto requestBytes = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::readyRead, socket, [socket, requestBytes, &chunkRequests] {
                    *requestBytes += socket->readAll();
                    if (!requestBytes->contains("\r\n\r\n")) return;
                    if (requestBytes->startsWith("HEAD ")) {
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: 1048576\r\nConnection: close\r\n\r\n");
                        socket->disconnectFromHost();
                        return;
                    }
                    const QRegularExpression rangePattern("Range: bytes=(\\d+)-(\\d+)", QRegularExpression::CaseInsensitiveOption);
                    const auto match = rangePattern.match(QString::fromLatin1(*requestBytes));
                    if (!match.hasMatch()) return;
                    const qint64 start = match.captured(1).toLongLong();
                    const qint64 end = match.captured(2).toLongLong();
                    if (start == 0 && end == 0) {
                        socket->write("HTTP/1.1 206 Partial Content\r\nContent-Length: 1\r\nContent-Range: bytes 0-0/1048576\r\nETag: \"window-exit-v1\"\r\nConnection: close\r\n\r\nx");
                        socket->disconnectFromHost();
                    } else {
                        ++chunkRequests;
                        const QByteArray headers = "HTTP/1.1 206 Partial Content\r\nContent-Length: " + QByteArray::number(end - start + 1) +
                            "\r\nContent-Range: bytes " + QByteArray::number(start) + "-" + QByteArray::number(end) +
                            "/1048576\r\nETag: \"window-exit-v1\"\r\nConnection: keep-alive\r\n\r\n";
                        socket->write(headers + QByteArray(1024, 'x'));
                        socket->flush();
                    }
                });
            }
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        auto *window = new MainWindow;
        auto *directory = window->findChild<QLineEdit*>("downloadDirectory");
        auto *threads = window->findChild<QSpinBox*>("chunkThreads");
        QLineEdit *input = nullptr;
        for (auto *line : window->findChildren<QLineEdit*>())
            if (line->placeholderText().contains("粘贴")) input = line;
        auto *files = window->findChild<QTableWidget*>("fileTable");
        auto *tasks = window->findChild<QTableWidget*>("taskTable");
        QVERIFY(directory && threads && input && files && tasks);
        directory->setText(temporary.path());
        threads->setValue(2);
        input->setText(QString("http://127.0.0.1:%1/chunk-exit.bin").arg(server.serverPort()));
        QVERIFY(QMetaObject::invokeMethod(window, "resolve", Qt::DirectConnection));
        QTRY_VERIFY_WITH_TIMEOUT(files->rowCount() > 0 && files->item(0, 2) &&
                                 files->item(0, 2)->text() == QString("1.00 MB"), 3000);
        qobject_cast<QCheckBox*>(files->cellWidget(0, 0))->setChecked(true);
        QVERIFY(QMetaObject::invokeMethod(window, "download", Qt::DirectConnection));
        QTRY_VERIFY_WITH_TIMEOUT(chunkRequests >= 2, 3000);
        const QString destination = tasks->item(0, 4)->text();
        const QString chunkStatePath = destination + ".part.chunks.json";
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(destination + ".part").size() > 0, 3000);
        QVERIFY(!QFileInfo::exists(chunkStatePath));
        delete window;
        QVERIFY(QFileInfo::exists(destination + ".part"));
        QVERIFY(QFileInfo::exists(chunkStatePath));
        QFile chunkState(chunkStatePath);
        QVERIFY(chunkState.open(QIODevice::ReadOnly));
        const QJsonObject state = QJsonDocument::fromJson(chunkState.readAll()).object();
        QCOMPARE(state.value("etag").toString(), QString("\"window-exit-v1\""));
        QSettings saved(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
        QCOMPARE(saved.beginReadArray("downloadTasks"), 1);
        saved.setArrayIndex(0);
        QCOMPARE(saved.value("state").toString(), QString("上次运行中断（未自动恢复）"));
        saved.endArray();
        MainWindow reopened;
        QCOMPARE(reopened.findChild<QTableWidget*>("taskTable")->item(0, 3)->text(), QString("上次运行中断（未自动恢复）"));
    }
    void repositoryPlatformSelectorOffersAutoHuggingFaceAndModelScope() { MainWindow window;auto *platform=window.findChild<QComboBox*>("repositoryPlatform");QVERIFY(platform);QCOMPARE(platform->count(),3);QCOMPARE(platform->itemData(0).toString(),QString("auto"));QCOMPARE(platform->itemData(1).toString(),QString("Hugging Face"));QCOMPARE(platform->itemData(2).toString(),QString("ModelScope")); }
    void branchRevisionInputIsRemovedAndDefaultsByPlatform() { MainWindow window;QVERIFY(!window.findChild<QLineEdit*>("repositoryRevision"));window.input_->setText("https://huggingface.co/owner/model");QVERIFY(QMetaObject::invokeMethod(&window,"resolve",Qt::DirectConnection));QCOMPARE(window.revisionValue_,QString("main"));window.input_->setText("https://modelscope.cn/models/owner/model");QVERIFY(QMetaObject::invokeMethod(&window,"resolve",Qt::DirectConnection));QCOMPARE(window.revisionValue_,QString("master")); }
    void systemProxyIsUsedWithoutManualProxyControls() { MainWindow window; QVERIFY(!window.findChild<QLineEdit*>("proxyHost")); QVERIFY(!window.findChild<QSpinBox*>("proxyPort")); QVERIFY(!window.findChild<QComboBox*>("proxyType")); QVERIFY(window.findChild<QNetworkAccessManager*>("networkManager")); QVERIFY(QNetworkProxyFactory::usesSystemConfiguration()); }
    void settingsExposeLogPathAndOpenDirectoryAction() { MainWindow window; QVERIFY(window.findChild<QLabel*>("logFilePath")); QVERIFY(window.findChild<QPushButton*>("openLogDirectory")); }
    void editedDownloadDirectoryUpdatesSettingControl() { MainWindow window;auto *directory=window.findChild<QLineEdit*>("downloadDirectory");QVERIFY(directory);QSignalSpy changed(directory,&QLineEdit::textChanged);directory->setText("D:/models/custom");QCOMPARE(changed.count(),1);QCOMPARE(directory->text(),QString("D:/models/custom")); }
    void downloadDirectorySettingCanBePersistedAndReloaded() { QTemporaryDir temporary;QVERIFY(temporary.isValid());const QString settingsPath=temporary.filePath("settings.ini");{QSettings settings(settingsPath,QSettings::IniFormat);saveDownloadDirectory(settings," D:/models/custom ");settings.sync();QCOMPARE(settings.status(),QSettings::NoError);}QSettings reloaded(settingsPath,QSettings::IniFormat);QCOMPARE(reloaded.value("downloadDirectory").toString(),QString("D:/models/custom")); }
    void emptyDownloadDirectoryDefaultsToWindowsDownloadsFolder() { const QString downloads=QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);const QString expected=downloads.isEmpty()?QDir::home().filePath("Downloads"):QDir::cleanPath(downloads);QCOMPARE(defaultDownloadDirectory(),expected);QCOMPARE(effectiveDownloadDirectory(QString()),expected);QCOMPARE(effectiveDownloadDirectory("  D:/models/custom  "),QString("D:/models/custom"));QCOMPARE(effectiveDownloadDirectory(QDir(QDir::tempPath()).filePath("model_link_test-stale")),expected); }
    void staleTemporaryDownloadDirectoryIsCorrectedOnStartup() { const QString stale=QDir(QDir::tempPath()).filePath("model_link_test-stale");QSettings settings("AICraft","Downloader");settings.setValue("downloadDirectory",stale);MainWindow window;auto *directory=window.findChild<QLineEdit*>("downloadDirectory");QVERIFY(directory);QCOMPARE(directory->text(),defaultDownloadDirectory());QCOMPARE(settings.value("downloadDirectory").toString(),defaultDownloadDirectory()); }
    void diskSpacePreflightComparesKnownBytesAndAllowsUnknownTotals() {
        QVERIFY(hasEnoughAvailableSpace(100, 100));
        QVERIFY(hasEnoughAvailableSpace(100, 99));
        QVERIFY(!hasEnoughAvailableSpace(99, 100));
        QVERIFY(hasEnoughAvailableSpace(0, 0));
        QVERIFY(hasEnoughAvailableSpace(0, -1));
    }
    void mainWindowRejectsDownloadLargerThanAvailableDiskSpace() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        MainWindow window;
        window.folder_->setText(temporary.path());
        window.tasks_->insertRow(0);
        for (int column = 0; column < 10; ++column)
            window.tasks_->setItem(0, column, new QTableWidgetItem(column == 3 ? "排队中" : "—"));
        const QString destination = temporary.filePath("oversized.bin");
        QStorageInfo storage(temporary.path());
        storage.refresh();
        QVERIFY(storage.isValid());
        QVERIFY(storage.isReady());
        QVERIFY(storage.bytesAvailable() > 0);
        DownloadJob job{"oversized.bin", destination, QUrl("http://127.0.0.1:1/oversized.bin"),
                        storage.bytesAvailable() + 1, 0, false, "直接链接"};
        window.downloadJobs_.insert(0, job);
        window.taskController_.enqueue(job);

        QVERIFY(QMetaObject::invokeMethod(&window, "startQueuedDownloads", Qt::DirectConnection));

        QVERIFY(window.tasks_->item(0, 3)->text().startsWith("失败：磁盘空间不足"));
        QCOMPARE(window.taskController_.activeCount(), 0);
        QVERIFY(!window.taskController_.hasPending());
        QVERIFY(!QFileInfo::exists(destination + ".part"));
    }
    void resumingGlobalDownloadsStartsQueuedWork() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        MainWindow window;
        window.taskController_.setGloballyPaused(true);
        window.concurrency_->setValue(1);
        window.folder_->setText(temporary.path());
        window.tasks_->insertRow(0);
        for (int column = 0; column < 10; ++column)
            window.tasks_->setItem(0, column, new QTableWidgetItem(column == 3 ? "排队中" : "—"));
        DownloadJob job{"queued.bin", temporary.filePath("queued.bin"),
                        QUrl("http://127.0.0.1:1/queued.bin"),
                        4, 0, false, "直接链接"};
        window.downloadJobs_.insert(0, job);
        window.taskController_.enqueue(job);
        auto *toggle = window.findChild<QPushButton*>("pauseDownloads");
        QVERIFY(toggle);
        QVERIFY(toggle->isEnabled());
        toggle->setText("继续全部下载");
        toggle->click();
        QVERIFY(!window.taskController_.isGloballyPaused());
        QCOMPARE(toggle->text(), QString("暂停全部下载"));
        QCOMPARE(window.tasks_->item(0, 3)->text(), QString("下载中"));
        QCOMPARE(window.taskController_.activeCount(), 1);
    }
    void downloadControlsExplainSelectedAndGlobalActions() {
        MainWindow window;
        auto *selectedResume = window.findChild<QPushButton*>("resumeSelectedTasks");
        auto *selectedPause = window.findChild<QPushButton*>("pauseSelectedTasks");
        auto *selectedDelete = window.findChild<QPushButton*>("removeSelectedTasks");
        auto *globalPause = window.findChild<QPushButton*>("pauseDownloads");
        QVERIFY(selectedResume && selectedPause && selectedDelete && globalPause);
        QCOMPARE(selectedResume->text(), QString("继续/重试"));
        QCOMPARE(selectedPause->text(), QString("暂停任务"));
        QCOMPARE(selectedDelete->text(), QString("删除任务"));
        QVERIFY(selectedResume->toolTip().contains("已有进度继续"));
        QCOMPARE(globalPause->text(), QString("暂停全部下载"));
        QVERIFY(globalPause->toolTip().contains("所有正在下载"));
        for (const auto *name : {"pauseSelectedTasks", "resumeSelectedTasks", "removeSelectedTasks"})
            QVERIFY(window.styleSheet().contains(QString("QPushButton#%1:enabled:hover").arg(name)));
    }
    void taskHistoryPersistsUrlsWithoutCredentialsOnly() {
        QVERIFY(isSafeToPersistDownloadUrl(QUrl("https://huggingface.co/a/b/resolve/main/model.bin?download=true")));
        QVERIFY(!isSafeToPersistDownloadUrl(QUrl("https://example.org/model.bin?access_token=secret")));
        QVERIFY(!isSafeToPersistDownloadUrl(QUrl("https://user:password@example.org/model.bin")));
    }
    void taskSourceLabelIdentifiesSelectedHuggingFaceEndpoint() {
        QCOMPARE(taskSourceLabel("Hugging Face", "https://huggingface.co"), QString("Hugging Face · huggingface.co"));
        QCOMPARE(taskSourceLabel("Hugging Face", "https://hf-mirror.com"), QString("Hugging Face · hf-mirror.com"));
        QCOMPARE(taskSourceLabel("ModelScope", "https://hf-mirror.com"), QString("ModelScope"));
    }
    void mainWindowUsesAutomaticHttpRequestLimit() {
        MainWindow window;
        auto *limit = window.findChild<QSpinBox*>("globalRequests");
        QVERIFY(!limit);
        QCOMPARE(window.effectiveRequestLimit(8), 6);
        QCOMPARE(window.effectiveRequestLimit(16), 6);
        QCOMPARE(window.effectiveRequestLimit(4), 2);
    }
    void resolvingNewInputResetsStaleCivitaiVersionFilter() {
        MainWindow window;
        auto *versions = window.findChild<QComboBox*>("civitaiVersion");
        QVERIFY(versions);
        versions->addItem("old-version");
        versions->setCurrentIndex(1);
        versions->show();
        QVERIFY(!versions->isHidden());
        QLineEdit *input = nullptr;
        for (auto *line : window.findChildren<QLineEdit*>())
            if (line->placeholderText().contains("粘贴")) input = line;
        QVERIFY(input);
        input->setText("invalid input");
        QVERIFY(QMetaObject::invokeMethod(&window, "resolve", Qt::DirectConnection));
        QVERIFY(versions->isHidden());
        QCOMPARE(versions->currentIndex(), 0);
    }
    void hfSourceAndThemeCanBeChangedBothWays() { MainWindow window; auto *source=window.findChild<QComboBox*>("hfSource"); QVERIFY(source); QCOMPARE(source->count(),2); QCOMPARE(source->itemData(1).toString(),QString("https://hf-mirror.com")); auto *theme=window.findChild<QPushButton*>("themeToggle"); QVERIFY(theme); const QString initial=window.styleSheet(); theme->click(); const QString alternate=window.styleSheet(); QVERIFY(initial!=alternate); theme->click(); QCOMPARE(window.styleSheet(),initial); }
    void themePreferenceIsRestoredOnNextWindow() {
        QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
        settings.setValue("darkTheme", true);
        settings.sync();
        {
            MainWindow window;
            QVERIFY(window.styleSheet().contains("#17232c"));
            window.findChild<QPushButton*>("themeToggle")->click();
            QVERIFY(!window.styleSheet().contains("#17232c"));
        }
        MainWindow reopened;
        QVERIFY(!reopened.styleSheet().contains("#17232c"));
    }
    void mainWindowDoesNotOfferRevisionSelector() { MainWindow window; QVERIFY(!window.findChild<QLineEdit*>("repositoryRevision"));for (auto *label : window.findChildren<QLabel*>()) QVERIFY(label->text() != QString("版本")); }
    void comfyPluginPageOffersSearchManualRootAndInstalledList() {
        MainWindow window;
        QVERIFY(window.findChild<QLineEdit*>("comfyPluginSearch"));
        QVERIFY(window.findChild<QPushButton*>("searchComfyPlugins"));
        QVERIFY(!window.findChild<QPushButton*>("addComfyRepository"));
        QVERIFY(!window.findChild<QWidget*>("comfyPluginPage")->findChild<QLineEdit*>("comfyRootDirectory"));
        QVERIFY(window.findChild<QTableWidget*>("comfyPluginResults"));
        QVERIFY(window.findChild<QTableWidget*>("installedComfyPlugins"));
        auto *tabs = window.findChild<QTabBar*>("comfyPluginTabs");
        auto *views = window.findChild<QStackedWidget*>("comfyPluginViews");
        QVERIFY(tabs && views);
        auto *progress = window.findChild<QProgressBar*>("comfyPluginInstallProgress");
        auto *cancelDependencies=window.findChild<QPushButton*>("cancelComfyDependencyInstall");
        auto *dependencyOutput=window.findChild<QPlainTextEdit*>("comfyDependencyOutput");
        QVERIFY(progress);
        QVERIFY(cancelDependencies&&dependencyOutput);
        QVERIFY(cancelDependencies->isHidden());
        QVERIFY(dependencyOutput->isReadOnly());
        QCOMPARE(progress->minimum(), 0);
        QCOMPARE(progress->maximum(), 100);
        QVERIFY(!progress->isVisible());
        QCOMPARE(tabs->count(), 2);
        QCOMPARE(tabs->tabText(0), QString("插件"));
        QCOMPARE(tabs->tabText(1), QString("已安装插件"));
        QVERIFY(tabs->styleSheet().contains("QTabBar::tab:selected"));
        QVERIFY(tabs->styleSheet().contains("font-size:15px"));
        QCOMPARE(views->currentIndex(), 0);
        tabs->setCurrentIndex(1);
        QCOMPARE(views->currentIndex(), 1);
        tabs->setCurrentIndex(0);
        QCOMPARE(views->currentIndex(), 0);
        window.comfyRoot_->clear();
        QTimer::singleShot(0,&window,[] {
            auto *dialog=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if(dialog&&dialog->text().contains("ComfyUI 根目录"))
                dialog->button(QMessageBox::Ok)->click();
        });
        window.navButtons_[2]->click();
        QCOMPARE(window.pages_->currentIndex(), 3);
        QVERIFY(window.status_->text().contains("请在设置页配置 ComfyUI 目录"));
        QVERIFY(!window.findChild<QPushButton*>("addComfyRepository"));
        auto *installed = window.findChild<QTableWidget*>("installedComfyPlugins");
        QCOMPARE(installed->columnCount(), 3);
        QCOMPARE(installed->horizontalHeaderItem(0)->text(), QString("名称"));
        QCOMPARE(installed->horizontalHeaderItem(1)->text(), QString("修改时间"));
        QCOMPARE(installed->horizontalHeaderItem(2)->text(), QString("操作"));
        window.findChild<QPushButton*>("searchComfyPlugins")->click();
        QVERIFY(window.status_->text().contains("请输入插件名称或关键词"));
    }
    void comfyDependencyFailureMessagesIdentifyCommonCauses() {
        QVERIFY(ComfyDependencyInstaller::classifyFailure("ModuleNotFoundError: No module named pip").contains("未安装 pip"));
        QVERIFY(ComfyDependencyInstaller::classifyFailure("ERROR: No matching distribution found for sample").contains("Python 不兼容"));
        QVERIFY(ComfyDependencyInstaller::classifyFailure("HTTPSConnectionPool: ReadTimeout").contains("检查网络、代理"));
        QVERIFY(ComfyDependencyInstaller::classifyFailure("PermissionError: [WinError 5]").contains("权限不足"));
        QVERIFY(ComfyDependencyInstaller::classifyFailure("Failed building wheel for sample").contains("本地构建"));
    }
    void comfyDependencyInstallCanBeCanceled() {
        ComfyDependencyInstaller installer;
#ifdef Q_OS_WIN
        const QString program=QStandardPaths::findExecutable("ping.exe");
        const QStringList arguments{"-n","30","127.0.0.1"};
#else
        const QString program=QStandardPaths::findExecutable("sleep");
        const QStringList arguments{"30"};
#endif
        QVERIFY(!program.isEmpty());
        QSignalSpy output(&installer,&ComfyDependencyInstaller::outputAvailable);
        QSignalSpy finished(&installer,&ComfyDependencyInstaller::processFinished);
        QVERIFY(installer.start("test-plugin",program,arguments,QDir::tempPath()));
        QTRY_VERIFY_WITH_TIMEOUT(installer.isRunning("test-plugin"),3000);
#ifdef Q_OS_WIN
        QTRY_VERIFY_WITH_TIMEOUT(!output.isEmpty(),3000);
#endif
        installer.cancelAll();
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(),1,5000);
        const auto result=finished.takeFirst();
        QCOMPARE(result[0].toString(),QString("test-plugin"));
        QVERIFY(!result[1].toBool());
        QVERIFY(result[2].toBool());
        QVERIFY(!result[3].toBool());
        QCOMPARE(installer.activeCount(),0);
    }
    void installedComfyPluginsLoadWhenTabOpensAndUseReadableRows() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QVERIFY(QDir().mkpath(temporary.filePath("custom_nodes/example")));
        QVERIFY(QDir().mkpath(temporary.filePath("custom_nodes/alpha")));
        QVERIFY(QDir().mkpath(temporary.filePath("custom_nodes/beta")));
        QFile requirements(temporary.filePath("custom_nodes/example/requirements.txt"));
        QVERIFY(requirements.open(QIODevice::WriteOnly));
        requirements.write("sample-package\n");
        requirements.close();
        QFile alphaRequirements(temporary.filePath("custom_nodes/alpha/requirements-extra.txt"));
        QVERIFY(alphaRequirements.open(QIODevice::WriteOnly));
        alphaRequirements.close();
        QFile mainPy(temporary.filePath("main.py"));
        QVERIFY(mainPy.open(QIODevice::WriteOnly));
        mainPy.close();

        MainWindow window;
        window.comfyRoot_->setText(temporary.path());
        auto *tabs = window.findChild<QTabBar*>("comfyPluginTabs");
        auto *installed = window.findChild<QTableWidget*>("installedComfyPlugins");
        QVERIFY(tabs && installed);
        QCOMPARE(installed->rowCount(), 0);
        QVERIFY(installed->alternatingRowColors());
        tabs->setCurrentIndex(1);
        QCOMPARE(installed->rowCount(), 3);
        QCOMPARE(installed->item(0, 0)->text(), QString("alpha"));
        QCOMPARE(installed->columnWidth(2), 360);
        QCOMPARE(installed->horizontalHeader()->sectionResizeMode(0), QHeaderView::Stretch);
        QCOMPARE(installed->horizontalHeader()->sectionResizeMode(1), QHeaderView::Fixed);
        QCOMPARE(installed->horizontalHeader()->sectionResizeMode(2), QHeaderView::Fixed);
        QCOMPARE(installed->horizontalHeaderItem(0)->text(), QString("名称"));
        QCOMPARE(installed->horizontalHeaderItem(1)->text(), QString("修改时间"));
        QCOMPARE(installed->horizontalHeaderItem(2)->text(), QString("操作"));
        QVERIFY(installed->rowHeight(0) >= 56);
        auto *actions = installed->cellWidget(0, 2);
        QVERIFY(actions);
        const auto buttons = actions->findChildren<QPushButton*>();
        QCOMPARE(buttons.size(), 4);
        QCOMPARE(buttons[0]->text(), QString("打开目录"));
        QCOMPARE(buttons[1]->text(), QString("更新"));
        QCOMPARE(buttons[2]->text(), QString("依赖"));
        QCOMPARE(buttons[3]->text(), QString("卸载"));
        QCOMPARE(buttons[0]->width(), 90);
        QCOMPARE(buttons[1]->width(), 58);
        QCOMPARE(buttons[2]->width(), 58);
        QCOMPARE(buttons[3]->width(), 58);
        QVERIFY(!buttons[1]->isEnabled());
        QVERIFY(buttons[2]->isEnabled());
        auto *betaActions=installed->cellWidget(1,2);
        QVERIFY(betaActions);
        const auto betaButtons=betaActions->findChildren<QPushButton*>();
        QCOMPARE(betaButtons.size(),4);
        QCOMPARE(installed->item(1,0)->text(),QString("beta"));
        QVERIFY(!betaButtons[2]->isEnabled());
        QVERIFY(betaButtons[2]->styleSheet().contains("QPushButton:disabled"));
        window.comfyPython_->clear();
        bool manualPromptShown = false;
        QTimer::singleShot(0, &window, [&manualPromptShown] {
            auto *dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!dialog) return;
            manualPromptShown = dialog->text().contains("Python") && dialog->text().contains("路径");
            for (auto *button : dialog->buttons()) {
                if (button->text().contains("前往设置")) {
                    button->click();
                    return;
                }
            }
            dialog->button(QMessageBox::Ok)->click();
        });
        buttons[2]->click();
        QVERIFY(manualPromptShown);
        QVERIFY(window.status_->text().contains("需要先配置 ComfyUI Python 路径"));
        QCOMPARE(window.pages_->currentIndex(), 3);
        bool automaticPromptShown = false;
        window.openInstallDialogAfterDependencies_.insert("example");
        QTimer::singleShot(0, &window, [&automaticPromptShown] {
            auto *dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!dialog) return;
            automaticPromptShown = dialog->text().contains("Python") && dialog->text().contains("路径");
            for (auto *button : dialog->buttons()) {
                if (button->text().contains("前往设置")) {
                    button->click();
                    return;
                }
            }
            dialog->button(QMessageBox::Ok)->click();
        });
        window.installComfyPluginDependencies("example");
        QVERIFY(automaticPromptShown);
        QCOMPARE(window.pages_->currentIndex(), 3);
        QVERIFY(installed->horizontalHeader()->isSortIndicatorShown());
        QVERIFY(QMetaObject::invokeMethod(installed->horizontalHeader(), "sectionClicked", Qt::DirectConnection, Q_ARG(int, 0)));
        QCOMPARE(installed->horizontalHeader()->sortIndicatorOrder(), Qt::DescendingOrder);
        QCOMPARE(installed->item(0, 0)->text(), QString("example"));
        QVERIFY(QMetaObject::invokeMethod(installed->horizontalHeader(), "sectionClicked", Qt::DirectConnection, Q_ARG(int, 0)));
        QCOMPARE(installed->horizontalHeader()->sortIndicatorOrder(), Qt::AscendingOrder);
        QCOMPARE(installed->item(0, 0)->text(), QString("alpha"));
        installed->item(0, 1)->setText("2000-01-01 00:00:00");
        installed->item(1, 1)->setText("2030-01-01 00:00:00");
        QVERIFY(QMetaObject::invokeMethod(installed->horizontalHeader(), "sectionClicked", Qt::DirectConnection, Q_ARG(int, 1)));
        QCOMPARE(installed->horizontalHeader()->sortIndicatorSection(), 1);
        QCOMPARE(installed->horizontalHeader()->sortIndicatorOrder(), Qt::AscendingOrder);
        QCOMPARE(installed->item(0, 0)->text(), QString("alpha"));
        QVERIFY(QMetaObject::invokeMethod(installed->horizontalHeader(), "sectionClicked", Qt::DirectConnection, Q_ARG(int, 1)));
        QCOMPARE(installed->horizontalHeader()->sortIndicatorOrder(), Qt::DescendingOrder);
        QCOMPARE(installed->item(0, 0)->text(), QString("beta"));
#ifdef Q_OS_WIN
        const QString ping=QStandardPaths::findExecutable("ping.exe");
        QVERIFY(!ping.isEmpty());
        QVERIFY(window.dependencyInstaller_->start("example",ping,{"-n","30","127.0.0.1"},temporary.path()));
#else
        const QString sleep=QStandardPaths::findExecutable("sleep");
        QVERIFY(!sleep.isEmpty());
        QVERIFY(window.dependencyInstaller_->start("example",sleep,{"30"},temporary.path()));
#endif
        QTRY_VERIFY_WITH_TIMEOUT(window.dependencyInstaller_->isRunning("example"),3000);
        auto *globalProgress=window.findChild<QProgressBar*>("comfyPluginInstallProgress");
        QVERIFY(globalProgress);
        globalProgress->setRange(0,0);
        globalProgress->show();
        window.refreshComfyPlugins();
        auto *installingActions=installed->cellWidget(2,2);
        QVERIFY(installingActions);
        QPushButton *installingButton=nullptr;
        for(auto *button:installingActions->findChildren<QPushButton*>())if(button->text()=="依赖")installingButton=button;
        QVERIFY(installingButton);
        QCOMPARE(installingButton->text(),QString("依赖"));
        QVERIFY(!installingButton->isEnabled());
        QVERIFY(!installingButton->isHidden());
        QVERIFY(!globalProgress->isHidden());
        QCOMPARE(globalProgress->minimum(),0);
        QCOMPARE(globalProgress->maximum(),0);
        window.dependencyInstaller_->cancelAll();
        QTRY_VERIFY_WITH_TIMEOUT(!window.dependencyInstaller_->isRunning("example"),5000);
    }
    void comfyPluginInstallRejectsUnsupportedOrUnsafeRepositoryUrls() {
        MainWindow window;
        window.comfyRoot_->clear();
        window.installComfyPlugin("http://github.com/example/plugin");
        QVERIFY(window.status_->text().contains("只支持 HTTPS"));
        window.installComfyPlugin("https://evil.example/example/plugin");
        QVERIFY(window.status_->text().contains("只支持 HTTPS"));
        window.installComfyPlugin("https://github.com/example/../escape");
        QVERIFY(window.status_->text().contains("仓库地址格式不正确"));
        window.installComfyPlugin("https://github.com/Graphify-Labs/graphify.git");
        QVERIFY(window.status_->text().contains("请选择 ComfyUI 根目录"));
        window.installComfyPlugin("git clone https://github.com/Graphify-Labs/graphify.git");
        QVERIFY(window.status_->text().contains("请选择 ComfyUI 根目录"));
    }
    void comfyPluginAutoDependenciesRequirePythonBeforeCloning() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QFile mainPy(temporary.filePath("main.py"));
        QVERIFY(mainPy.open(QIODevice::WriteOnly));
        mainPy.close();
        QVERIFY(QDir().mkpath(temporary.filePath("custom_nodes")));
        QSettings settings("AICraft","Downloader");
        const bool hadValue=settings.contains("autoInstallComfyDependencies");
        const QVariant previousValue=settings.value("autoInstallComfyDependencies");
        settings.setValue("autoInstallComfyDependencies",true);
        settings.sync();
        MainWindow window;
        window.comfyRoot_->setText(temporary.path());
        window.comfyPython_->clear();
        auto *autoInstall=window.findChild<QCheckBox*>("autoInstallComfyDependencies");
        QVERIFY(autoInstall);
        autoInstall->setChecked(true);
        bool sawSingleConfirm=false;
        QTimer::singleShot(0,&window,[&sawSingleConfirm]{
            auto *dialog=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if(!dialog)return;
            sawSingleConfirm=dialog->buttons().size()==1&&dialog->text().contains("Python");
            if(dialog->button(QMessageBox::Ok))dialog->button(QMessageBox::Ok)->click();
        });
        window.installComfyPlugin("https://github.com/example/plugin.git");
        QVERIFY(sawSingleConfirm);
        QCOMPARE(window.pages_->currentIndex(),3);
        QVERIFY(!QFileInfo::exists(temporary.filePath("custom_nodes/plugin")));
        if(hadValue)settings.setValue("autoInstallComfyDependencies",previousValue);
        else settings.remove("autoInstallComfyDependencies");
        settings.sync();
    }
};
QTEST_MAIN(ModelLinkTest)
#include "model_link_test.moc"
