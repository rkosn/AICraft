#include "model_link_test_support.h"

void ModelLinkTest::huggingFaceRealEndpointDownloadSmoke() {
    if (qEnvironmentVariableIntValue("AICRAFT_RUN_LIVE_NETWORK_TESTS") != 1)
        QSKIP("Set AICRAFT_RUN_LIVE_NETWORK_TESTS=1 to opt into the public Hugging Face network smoke test.");

    QNetworkProxyFactory::setUseSystemConfiguration(true);
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    QNetworkAccessManager network;
    const QString partialPath = temporary.filePath("gpt2-config.json.part");
    DownloadJob job{"config.json", temporary.filePath("gpt2-config.json"),
                    QUrl("https://huggingface.co/gpt2/resolve/main/config.json?download=true"),
                    -1, 0, false, "Hugging Face"};
    DownloadTransferSession session(&network, job, partialPath, partialPath + ".etag");
    QSignalSpy completed(&session, &DownloadTransferSession::completed);
    QVERIFY(session.start({}));
    QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 1, 60000);

    const auto result = qvariant_cast<DownloadTransferResult>(completed.takeFirst().at(0));
    QCOMPARE(result.networkError, QNetworkReply::NoError);
    QVERIFY(result.httpStatus >= 200 && result.httpStatus < 300);
    QCOMPARE(result.replyUrl.scheme(), QString("https"));
    QVERIFY(!result.replyUrl.host().isEmpty());
    QFile downloaded(partialPath);
    QVERIFY(downloaded.open(QIODevice::ReadOnly));
    const QByteArray body = downloaded.readAll();
    QVERIFY(body.size() > 100);
    QJsonParseError error;
    const auto json = QJsonDocument::fromJson(body, &error);
    QCOMPARE(error.error, QJsonParseError::NoError);
    QCOMPARE(json.object().value("model_type").toString(), QString("gpt2"));
    QNetworkProxyFactory::setUseSystemConfiguration(false);
}

void ModelLinkTest::huggingFaceRealRangeDownloadSmoke() {
    if (qEnvironmentVariableIntValue("AICRAFT_RUN_LIVE_NETWORK_TESTS") != 1)
        QSKIP("Set AICRAFT_RUN_LIVE_NETWORK_TESTS=1 to opt into the public Hugging Face range download test.");

    QNetworkProxyFactory::setUseSystemConfiguration(true);
    const QUrl url("https://huggingface.co/gpt2/resolve/main/tokenizer.json?download=true");
    QNetworkAccessManager network;
    QNetworkRequest headRequest(url);
    headRequest.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                             QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply *head = network.head(headRequest);
    QSignalSpy headFinished(head, &QNetworkReply::finished);
    QTRY_COMPARE_WITH_TIMEOUT(headFinished.size(), 1, 60000);
    QCOMPARE(head->error(), QNetworkReply::NoError);
    const qint64 expectedSize = head->header(QNetworkRequest::ContentLengthHeader).toLongLong();
    QVERIFY(expectedSize > 1024 * 1024);
    head->deleteLater();

    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString partialPath = temporary.filePath("tokenizer.json.part");
    RangeDownloader downloader(&network, url, partialPath, expectedSize, 3, {}, nullptr, 3, true);
    QSignalSpy finished(&downloader, &RangeDownloader::finished);
    downloader.start();
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 60000);
    const auto result = finished.takeFirst();
    QVERIFY(result.at(0).toBool());
    QVERIFY(!result.at(1).toBool());
    QVERIFY(!result.at(2).toBool());
    QCOMPARE(QFileInfo(partialPath).size(), expectedSize);

    QFile downloaded(partialPath);
    QVERIFY(downloaded.open(QIODevice::ReadOnly));
    QJsonParseError error;
    const auto json = QJsonDocument::fromJson(downloaded.readAll(), &error);
    QCOMPARE(error.error, QJsonParseError::NoError);
    QVERIFY(json.object().contains("version"));
    QNetworkProxyFactory::setUseSystemConfiguration(false);
}

void ModelLinkTest::huggingFaceRealLargeModelDownloadCanPauseAndResume() {
    if (qEnvironmentVariableIntValue("AICRAFT_RUN_LIVE_NETWORK_TESTS") != 1)
        QSKIP("Set AICRAFT_RUN_LIVE_NETWORK_TESTS=1 to download and verify a public 500+ MiB model file.");

    QNetworkProxyFactory::setUseSystemConfiguration(true);
    const QUrl url("https://huggingface.co/gpt2/resolve/main/pytorch_model.bin?download=true");
    QNetworkAccessManager network;
    QNetworkRequest headRequest(url);
    headRequest.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                             QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply *head = network.head(headRequest);
    QSignalSpy headFinished(head, &QNetworkReply::finished);
    QTRY_COMPARE_WITH_TIMEOUT(headFinished.size(), 1, 60000);
    QCOMPARE(head->error(), QNetworkReply::NoError);
    const qint64 expectedSize = head->header(QNetworkRequest::ContentLengthHeader).toLongLong();
    QVERIFY(expectedSize > 500LL * 1024 * 1024);
    head->deleteLater();

    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QStorageInfo storage(temporary.path());
    QVERIFY(storage.isValid());
    QVERIFY(storage.bytesAvailable() > expectedSize + 256LL * 1024 * 1024);

    const QString partialPath = temporary.filePath("pytorch_model.bin.part");
    RangeDownloader downloader(&network, url, partialPath, expectedSize, 3, {}, nullptr, 3, true);
    QSignalSpy finished(&downloader, &RangeDownloader::finished);
    bool pauseTriggered = false;
    bool resumeTriggered = false;
    connect(&downloader, &RangeDownloader::progress, &downloader,
            [&downloader, &pauseTriggered, &resumeTriggered, expectedSize](qint64 received, qint64) {
        if (pauseTriggered || received < expectedSize / 100) return;
        pauseTriggered = true;
        downloader.setPaused(true);
        QTimer::singleShot(2000, &downloader, [&downloader, &resumeTriggered] {
            resumeTriggered = true;
            downloader.setPaused(false);
        });
    });
    downloader.start();
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 600000);
    const auto result = finished.takeFirst();
    QVERIFY(result.at(0).toBool());
    QVERIFY(!result.at(1).toBool());
    QVERIFY(!result.at(2).toBool());
    QVERIFY(pauseTriggered);
    QVERIFY(resumeTriggered);
    QCOMPARE(QFileInfo(partialPath).size(), expectedSize);
    QNetworkProxyFactory::setUseSystemConfiguration(false);
}

void ModelLinkTest::downloadTaskControllerCalculatesSelectedActionAvailability() {
    const auto none = DownloadTaskController::selectionActions({});
    QVERIFY(!none.canPause);
    QVERIFY(!none.canContinue);
    QVERIFY(!none.canRemove);

    const auto active = DownloadTaskController::selectionActions({"下载中", "失败：网络错误"});
    QVERIFY(active.canPause);
    QVERIFY(active.canContinue);
    QVERIFY(active.canRemove);
    QCOMPARE(DownloadTaskController::actionableSelection(
                 {"下载中", "已完成", "正在跟随安全重定向…"}, DownloadTaskAction::Pause),
             QVector<int>({0, 2}));
    QCOMPARE(DownloadTaskController::actionableSelection(
                 {"已暂停", "失败：网络错误", "下载中"}, DownloadTaskAction::Continue),
             QVector<int>({0, 1}));
    QCOMPARE(DownloadTaskController::actionableSelection(
                 {"校验中", "取消中", "已完成"}, DownloadTaskAction::Remove),
             QVector<int>({2}));

    const auto verifying = DownloadTaskController::selectionActions({"已暂停", "校验中"});
    QVERIFY(verifying.canContinue);
    QVERIFY(!verifying.canRemove);

    const auto retrying = DownloadTaskController::selectionActions({"等待自动重试（1/3）"});
    QVERIFY(retrying.canPause);
    QVERIFY(!retrying.canContinue);
    QVERIFY(retrying.canRemove);
}

void ModelLinkTest::downloadTaskControllerPlansSelectedTaskRemoval() {
    const auto allowed = DownloadTaskController::removalPlan(
        {2, 5}, {"下载中", "已完成"});
    QVERIFY(!allowed.blockedByActiveOperation);
    QCOMPARE(allowed.rows, QVector<int>({2, 5}));
    QCOMPARE(DownloadTaskController::removalConfirmationText(2),
             QString("删除选中的 2 条任务记录和未完成的临时下载文件？活动下载会立即停止。"));

    const auto blocked = DownloadTaskController::removalPlan(
        {2, 5}, {"已完成", "校验中"});
    QVERIFY(blocked.blockedByActiveOperation);
    QVERIFY(blocked.rows.isEmpty());
    QVERIFY(DownloadTaskController::removalPlan({1}, {}).blockedByActiveOperation);
}

void ModelLinkTest::downloadTaskControllerFindsRestartableTaskRows() {
    QCOMPARE(DownloadTaskController::restartableRows(
                 {"下载中", "已暂停", "已取消", "失败：连接中断", "上次运行中断", "已完成", "排队中"}),
             QVector<int>({1, 2, 3, 4}));
    QVERIFY(DownloadTaskController::restartableRows({}).isEmpty());
}

void ModelLinkTest::downloadTaskControllerSummarizesStartAllResults() {
    QCOMPARE(DownloadTaskController::startAllSummary(3, 2),
             QString("已开始 3 个任务；重复目标已跳过 2 项。"));
    QCOMPARE(DownloadTaskController::startAllSummary(1, 0), QString("已开始 1 个任务。"));
    QCOMPARE(DownloadTaskController::startAllSummary(0, 2),
             QString("重复目标已跳过 2 项；活动或已完成任务已跳过。"));
    QCOMPARE(DownloadTaskController::startAllSummary(0, 0),
             QString("没有可开始的任务；活动或已完成任务已跳过。"));
}

void ModelLinkTest::downloadTaskControllerRemapsJobsAfterTaskRemoval() {
    QHash<int, DownloadJob> jobs;
    jobs.insert(0, DownloadJob{"a.bin", "A:/a.bin", QUrl("https://example.com/a"), 10, 0});
    jobs.insert(1, DownloadJob{"b.bin", "A:/b.bin", QUrl("https://example.com/b"), 20, 1});
    jobs.insert(3, DownloadJob{"d.bin", "A:/d.bin", QUrl("https://example.com/d"), 40, 3});
    const auto remap = DownloadTaskController::remapRemainingJobs(jobs, 4, {1, 2});
    QCOMPARE(remap.oldToNew, QVector<int>({0, -1, -1, 1}));
    QCOMPARE(remap.jobsByNewRow.size(), 2);
    QCOMPARE(remap.jobsByNewRow.value(0).path, QString("a.bin"));
    QCOMPARE(remap.jobsByNewRow.value(1).row, 1);
    QCOMPARE(remap.jobsByNewRow.value(1).path, QString("d.bin"));
}

void ModelLinkTest::downloadTaskControllerPlansClearFinishedTasks() {
    const auto plan = DownloadTaskController::clearFinishedPlan(
        {"完成", "失败：网络错误", "已取消", "排队中"});
    QVERIFY(plan.blockedByActiveTasks);
    QVERIFY(plan.rows.isEmpty());
    const auto settled = DownloadTaskController::clearFinishedPlan(
        {"完成", "失败：网络错误", "已取消"});
    QVERIFY(!settled.blockedByActiveTasks);
    QCOMPARE(settled.rows, QVector<int>({2, 0}));
    QVERIFY(DownloadTaskController::clearFinishedPlan({"失败：网络错误"}).rows.isEmpty());
}

void ModelLinkTest::largeRangeTemporaryFilesUseSparseAllocation() {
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
void ModelLinkTest::downloadWritebackBatchBoundsBufferedData() {
        QVERIFY(DownloadResourcePolicy::writebackBatchBytes <= 32 * 1024 * 1024);
        QVERIFY(DownloadResourcePolicy::writebackBatchBytes >= DownloadResourcePolicy::replyBufferBytes);
    }
void ModelLinkTest::largeDownloadRangesAreScheduledAsSmallerSegments() {
        const qint64 fileSize = qint64(94) * 1024 * 1024 * 1024;
        const qint64 segmentSize = DownloadResourcePolicy::rangeSegmentSize(fileSize, 2);
        const int segmentCount = DownloadResourcePolicy::rangeSegmentCount(fileSize, 2);
        QCOMPARE(segmentSize, DownloadResourcePolicy::rangeSegmentBytes);
        QCOMPARE(segmentCount, 94);
        QCOMPARE((fileSize + segmentSize - 1) / segmentSize, qint64(segmentCount));
        QCOMPARE(DownloadResourcePolicy::rangeSegmentSize(16, 2), qint64(8));
        QCOMPARE(DownloadResourcePolicy::rangeSegmentCount(16, 2), 2);
    }
void ModelLinkTest::diskSpaceCheckAccountsForResumeProgress() {
        QCOMPARE(DownloadResourcePolicy::remainingDownloadBytes(100, 40), qint64(60));
        QCOMPARE(DownloadResourcePolicy::remainingDownloadBytes(100, 120), qint64(0));
        QCOMPARE(DownloadResourcePolicy::remainingDownloadBytes(-1, 0), qint64(-1));
        QVERIFY(DownloadResourcePolicy::hasEnoughDiskSpace(60, 100, 40));
        QVERIFY(!DownloadResourcePolicy::hasEnoughDiskSpace(59, 100, 40));
        QVERIFY(DownloadResourcePolicy::hasEnoughDiskSpace(-1, 100, 40));
    }
void ModelLinkTest::downloadSpeedSmoothingReducesJitterAndClearsStalls() {
        QCOMPARE(DownloadResourcePolicy::smoothDownloadSpeed(0.0, 1000.0), 1000.0);
        QCOMPARE(DownloadResourcePolicy::smoothDownloadSpeed(1000.0, 2000.0), 1350.0);
        QCOMPARE(DownloadResourcePolicy::smoothDownloadSpeed(1350.0, 0.0), 0.0);
    }
void ModelLinkTest::automaticRetryPolicyIsBoundedAndSkipsPermanentErrors() {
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
void ModelLinkTest::appLogAppendsTimestampedSingleLineEntries() {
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
void ModelLinkTest::hashesFileContentsIncrementally() {
        QTemporaryFile file;
        QVERIFY(file.open());
        QCOMPARE(file.write("abc"), qint64(3));
        file.flush();
        QCOMPARE(sha256File(file.fileName()), QString("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
        QVERIFY(sha256File(file.fileName() + ".missing").isEmpty());
    }
void ModelLinkTest::detectsIncompleteAndFailedFileWrites() {
        QTemporaryFile file;
        QVERIFY(file.open());
        QVERIFY(writeAll(file, QByteArray("complete payload")));
        QCOMPARE(file.size(), qint64(16));
        file.close();
        QFile readOnlyFile(file.fileName());
        QVERIFY(readOnlyFile.open(QIODevice::ReadOnly));
        QVERIFY(!writeAll(readOnlyFile, QByteArray("cannot write")));
    }
void ModelLinkTest::replacesDestinationWithoutLosingExistingFileOnFailure() {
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
void ModelLinkTest::rowIndexedDownloadStateFollowsTasksAfterRemoval() {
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
void ModelLinkTest::deletingModelFilesPrunesOnlyEmptyDirectoriesInsideDownloadRoot() {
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
void ModelLinkTest::summarizesSelectedFilesWithoutPretendingUnknownSizesAreExact() {
        QVector<RemoteFile> files{{"known-a.bin",1024},{"unknown.bin",-1},{"known-b.bin",2048}};
        const auto summary=summarizeFileSelection(files,{0,1,2});
        QCOMPARE(summary.selectedCount,3);
        QCOMPARE(summary.unknownSizeCount,1);
        QCOMPARE(summary.knownBytes,qint64(3072));
        const auto empty=summarizeFileSelection(files,{});
        QCOMPARE(empty.selectedCount,0);
        QCOMPARE(empty.knownBytes,qint64(0));
    }
void ModelLinkTest::requestsDisableHttp2AndFollowSafeRedirects() {
        QNetworkRequest request(QUrl("https://huggingface.co"));
        configureNetworkRequest(request);
        QVERIFY(!request.attribute(QNetworkRequest::Http2AllowedAttribute).toBool());
        QCOMPARE(request.attribute(QNetworkRequest::RedirectPolicyAttribute).toInt(), int(QNetworkRequest::NoLessSafeRedirectPolicy));
        QCOMPARE(request.transferTimeout(), 60000);
    }
void ModelLinkTest::downloadRedirectsAreLimitedToFiveSafeHops() {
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
void ModelLinkTest::authenticatedCredentialsAreBoundToProviderHosts() {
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
void ModelLinkTest::downloadRequestsUseInactivityTimeout() {
        QNetworkRequest request(QUrl("https://example.org/model.bin"));
        configureDownloadRequest(request);
        QCOMPARE(request.transferTimeout(), 60000);
        QVERIFY(!request.attribute(QNetworkRequest::Http2AllowedAttribute).toBool());
    }
void ModelLinkTest::networkErrorsIdentifyTheFailingEndpoint() {
        QCOMPARE(networkFailureMessage("仓库清单加载失败", QUrl("https://hf-mirror.com/api/models/a/b"), 0, "Connection timed out"),
                 QString("仓库清单加载失败（hf-mirror.com，HTTP 0）：Connection timed out"));
    }
void ModelLinkTest::rangeDownloaderFetchesAndAssemblesVerifiedChunks() {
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
        QSettings settings(temporary.filePath("profiles.ini"), QSettings::IniFormat);
        RangeTransferCoordinator coordinator(&network, &settings);
        QSignalSpy finished(&coordinator, &RangeTransferCoordinator::completed);
        QSignalSpy ioMetrics(&coordinator, &RangeTransferCoordinator::progress);
        DownloadJob job{"model.bin", temporary.filePath("model.bin"),
                        QUrl(QString("http://127.0.0.1:%1/model.bin").arg(server.serverPort())),
                        payload.size(), 0, false, "test"};
        QVERIFY(coordinator.start(job, 2, {}));
        QCOMPARE(coordinator.activeCount(), 1);
        QVERIFY(finished.wait(5000));
        QCOMPARE(finished.count(), 1);
        const QList<QVariant> result = finished.takeFirst();
        const auto transferResult = qvariant_cast<RangeTransferResult>(result.at(0));
        QVERIFY(transferResult.success);
        QVERIFY(!transferResult.unsupportedRange);
        QCOMPARE(coordinator.activeCount(), 0);
        QVERIFY(!ioMetrics.isEmpty());
        QCOMPARE(ioMetrics.last()[1].toLongLong(), qint64(payload.size()));
        bool measuredDiskWrite = false;
        for (const auto &metric : ioMetrics)
            measuredDiskWrite |= metric[3].toDouble() > 0.0;
        QVERIFY(measuredDiskWrite);
        QFile downloaded(job.destination + ".part");
        QVERIFY(downloaded.open(QIODevice::ReadOnly));
        QCOMPARE(downloaded.readAll(), payload);
    }
void ModelLinkTest::downloadVerificationCoordinatorRunsHashOffThreadAndReportsCancellation() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QByteArray payload(4 * 1024 * 1024, 'v');
        const QString verifiedPath = temporary.filePath("verified.part");
        const QString canceledPath = temporary.filePath("canceled.part");
        for (const QString &path : {verifiedPath, canceledPath}) {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(payload), qint64(payload.size()));
        }

        DownloadVerificationCoordinator coordinator;
        QSignalSpy completed(&coordinator, &DownloadVerificationCoordinator::completed);
        QVERIFY(coordinator.verify(0, verifiedPath, {verifiedPath + ".etag"}));
        QVERIFY(!coordinator.verify(0, verifiedPath, {}));
        QVERIFY(coordinator.verify(1, canceledPath, {}));
        QVERIFY(coordinator.cancel(1));
        QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 2, 5000);

        bool sawVerified = false;
        bool sawCanceled = false;
        for (const auto &arguments : completed) {
            const int row = arguments.at(0).toInt();
            if (row == 0) {
                QCOMPARE(arguments.at(1).toString(), verifiedPath);
                QCOMPARE(arguments.at(2).toStringList(), QStringList{verifiedPath + ".etag"});
                QCOMPARE(arguments.at(3).toString(), sha256File(verifiedPath));
                QVERIFY(!arguments.at(4).toBool());
                sawVerified = true;
            } else if (row == 1) {
                QVERIFY(arguments.at(4).toBool());
                sawCanceled = true;
            }
        }
        QVERIFY(sawVerified);
        QVERIFY(sawCanceled);
        QVERIFY(!coordinator.contains(0));
        QVERIFY(!coordinator.contains(1));
    }
void ModelLinkTest::rangeDownloaderAddsOneThreadEveryThreeSeconds() {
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
void ModelLinkTest::rangeDownloaderStartsAtSavedHostRequestLimit() {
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
void ModelLinkTest::rangeDownloaderThrottlesProgressNotificationsDuringTransfer() {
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
void ModelLinkTest::rangeDownloaderEmitsCanceledAfterActiveChunksAbort() {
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
void ModelLinkTest::rangeDownloaderFallsBackWhenServerLaterIgnoresRange() {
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
void ModelLinkTest::rangeDownloaderFallsBackWithoutStrongRemoteIdentity() {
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
void ModelLinkTest::rangeDownloaderFallsBackPromptlyWhenChunkResponseStalls() {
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
void ModelLinkTest::rangeDownloaderFollowsRedirectsForProbeAndChunks() {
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
void ModelLinkTest::rangeDownloaderResumesOnlyMissingVerifiedChunk() {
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
void ModelLinkTest::rangeDownloaderPersistsInFlightChunkOnWorkerDestruction() {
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
void ModelLinkTest::rangeDownloaderPausePreventsChunkSchedulingUntilResumed() {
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
void ModelLinkTest::rangeDownloaderPausesAnActiveChunkWithoutWritingBufferedBytes() {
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
void ModelLinkTest::cancelRemovesPartialFileAfterWriterFinishes() {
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
void ModelLinkTest::throttledRangeDownloadKeepsProgressLiveAcrossPause() {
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
void ModelLinkTest::loopbackLargeRangeDownloadExercisesDiskWritebackBatches() {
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
void ModelLinkTest::rangeDownloaderRetriesOnlyTheInterruptedChunk() {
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
void ModelLinkTest::rangeDownloaderRetriesThroughProxyAfterProxySwitch() {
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
void ModelLinkTest::rangeDownloaderBacksOffAfterRateLimitResponse() {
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
void ModelLinkTest::rangeDownloaderRestartsChunksWhenRemoteEtagChanges() {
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
void ModelLinkTest::rangeDownloaderDoesNotReuseChunksForDifferentUrlWithSameEtag() {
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
void ModelLinkTest::multipleChunkedFilesStayWithinGlobalRequestLimit() {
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
void ModelLinkTest::failedChunkedTaskDoesNotBlockNextQueuedDownload() {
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
void ModelLinkTest::skippingExistingFileDoesNotCountAsQueued() {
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
void ModelLinkTest::cancelStopsOnlyActiveDownloadAndRemovesPartialFile() {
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
void ModelLinkTest::cancelPreventsScheduledAutomaticRetry() {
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
void ModelLinkTest::pauseStopsWritesAndResumeCompletesFile() {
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
void ModelLinkTest::resumesPartialFileOnlyWithMatchingEtagAndRange() {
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
void ModelLinkTest::serverIgnoringRangeRestartsFromZeroWithoutAppending() {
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
void ModelLinkTest::completedDownloadShowsFilenameInStatus() {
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
void ModelLinkTest::duplicateActiveDestinationIsNotQueuedAgain() {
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
void ModelLinkTest::retrySkipsDuplicateFailedDestinations() {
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
void ModelLinkTest::cancelAllMarksHashVerificationForDiscard() {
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
void ModelLinkTest::verifiesDownloadedHashBeforePlacingFile() {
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
void ModelLinkTest::gitProxySettingAppliesOnlyToAppGitArguments() {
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
void ModelLinkTest::selectAllIncludesFilesHiddenBySearchFilter() {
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
void ModelLinkTest::modelAnalysisToolbarIsAboveFilesAndDownloadAction() {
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
        QVERIFY(download->property("primaryAction").toBool());
        QCOMPARE(search->parentWidget()->objectName(), QString("fileSelectionToolbar"));
        QCOMPARE(download->parentWidget(), search->parentWidget());
        QVERIFY(download->mapTo(page, QPoint(0, download->height())).y() < table->mapTo(page, QPoint(0, 0)).y());
        QVERIFY(selectAll->parentWidget() == search->parentWidget());
        QVERIFY(clear->parentWidget() == search->parentWidget());
    }
void ModelLinkTest::modelAnalysisShowsHelpfulEmptyAndNoMatchStates() {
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
void ModelLinkTest::downloadTaskHistoryStoresSafeJobsAndRestoresInterruptedState() {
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
void ModelLinkTest::downloadTransferSessionWritesAndReportsCompletion() {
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
        SingleTransferCoordinator coordinator(&network);
        QSignalSpy completed(&coordinator, &SingleTransferCoordinator::completed);
        QVERIFY(coordinator.start(job, job.destination + ".part", job.destination + ".etag", {}));
        QCOMPARE(coordinator.activeCount(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 1, 3000);
        QCOMPARE(coordinator.activeCount(), 0);
        const auto result = qvariant_cast<DownloadTransferResult>(completed.takeFirst().at(1));
        QVERIFY(!result.canceled);
        QCOMPARE(result.httpStatus, 200);
        QCOMPARE(QFileInfo(job.destination + ".part").size(), qint64(payload.size()));
        QFile etag(job.destination + ".etag");
        QVERIFY(etag.open(QIODevice::ReadOnly));
        QCOMPARE(etag.readAll(), QByteArray("\"session-v1\""));
    }
void ModelLinkTest::downloadCompletionProcessorRequeuesSafeRedirectAndRewindsPartial() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        DownloadJob job{"redirect.bin", temporary.filePath("redirect.bin"),
                        QUrl("https://download.example/file"), 10, 2};
        const QString partialPath = job.destination + ".part";
        QFile partial(partialPath);
        QVERIFY(partial.open(QIODevice::WriteOnly));
        QCOMPARE(partial.write("oldbody"), qint64(7));
        partial.close();
        DownloadTransferResult result;
        result.job = job;
        result.temporaryPath = partialPath;
        result.etagPath = job.destination + ".etag";
        result.httpStatus = 302;
        result.redirectPolicy = int(QNetworkRequest::ManualRedirectPolicy);
        result.replyUrl = job.url;
        result.redirectTarget = QUrl("https://cdn.example/file");
        result.responseOffset = 2;
        DownloadTaskController controller;

        const auto decision = DownloadCompletionProcessor::processSingle(result, controller);

        QCOMPARE(decision.action, DownloadCompletionAction::Requeue);
        QCOMPARE(decision.job.url, result.redirectTarget);
        QCOMPARE(decision.job.redirectCount, 1);
        QCOMPARE(QFileInfo(partialPath).size(), qint64(2));
    }
void ModelLinkTest::downloadCompletionProcessorRetriesTransientFailureAndPreservesResumeState() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        DownloadJob job{"retry.bin", temporary.filePath("retry.bin"),
                        QUrl("https://download.example/file"), 100, 4};
        const QString partialPath = job.destination + ".part";
        const QString etagPath = job.destination + ".etag";
        QFile partial(partialPath);
        QVERIFY(partial.open(QIODevice::WriteOnly));
        QCOMPARE(partial.write("partial"), qint64(7));
        partial.close();
        QFile etag(etagPath);
        QVERIFY(etag.open(QIODevice::WriteOnly));
        etag.write("\"resume\"");
        etag.close();
        DownloadTransferResult result;
        result.job = job;
        result.temporaryPath = partialPath;
        result.etagPath = etagPath;
        result.networkError = QNetworkReply::RemoteHostClosedError;
        result.replyUrl = job.url;
        result.errorString = "connection closed";
        DownloadTaskController controller;

        const auto decision = DownloadCompletionProcessor::processSingle(result, controller);

        QCOMPARE(decision.action, DownloadCompletionAction::Retry);
        QCOMPARE(decision.retryDelayMs, 500);
        QCOMPARE(controller.retryCount(job.row), 1);
        QCOMPARE(QFileInfo(partialPath).size(), qint64(7));
        QVERIFY(QFileInfo::exists(etagPath));
    }
void ModelLinkTest::downloadCompletionProcessorCleansPartialAfterWriteFailure() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        DownloadJob job{"disk-failure.bin", temporary.filePath("disk-failure.bin"),
                        QUrl("https://download.example/file"), 100, 1};
        const QString partialPath = job.destination + ".part";
        const QString etagPath = job.destination + ".etag";
        QFile partial(partialPath);
        QVERIFY(partial.open(QIODevice::WriteOnly));
        partial.write("incomplete");
        partial.close();
        QFile etag(etagPath);
        QVERIFY(etag.open(QIODevice::WriteOnly));
        etag.write("etag");
        etag.close();
        DownloadTransferResult result;
        result.job = job;
        result.temporaryPath = partialPath;
        result.etagPath = etagPath;
        result.writeFailed = true;
        DownloadTaskController controller;

        const auto decision = DownloadCompletionProcessor::processSingle(result, controller);

        QCOMPARE(decision.action, DownloadCompletionAction::Failed);
        QVERIFY(decision.status.contains("写入下载文件失败"));
        QVERIFY(!QFileInfo::exists(partialPath));
        QVERIFY(!QFileInfo::exists(etagPath));
    }
void ModelLinkTest::downloadCompletionProcessorCleansInvalidRangeFiles() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        DownloadJob job{"range.bin", temporary.filePath("range.bin"),
                        QUrl("https://download.example/file"), 100, 3};
        const QString partialPath = job.destination + ".part";
        QFile partial(partialPath);
        QVERIFY(partial.open(QIODevice::WriteOnly));
        partial.write("broken");
        partial.close();
        QFile metadata(partialPath + ".chunks.json");
        QVERIFY(metadata.open(QIODevice::WriteOnly));
        metadata.write("{}");
        metadata.close();
        RangeTransferResult result;
        result.job = job;
        result.temporaryPath = partialPath;
        result.success = true;
        result.error = QStringLiteral("unexpected");

        const auto decision = DownloadCompletionProcessor::processRange(result);

        QCOMPARE(decision.action, DownloadCompletionAction::Failed);
        QVERIFY(!QFileInfo::exists(partialPath));
        QVERIFY(!QFileInfo::exists(partialPath + ".chunks.json"));
    }
void ModelLinkTest::downloadStartPlannerChoosesSafeTransferMode() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString path = temporary.filePath("large.bin.part");
        DownloadJob large{"large.bin", temporary.filePath("large.bin"),
                          QUrl("https://download.example/large.bin"), 4 * 1024 * 1024, 0};

        auto plan = DownloadStartPlanner::plan(large, path, -1, 4, 6, 2, false);
        QCOMPARE(plan.mode, DownloadStartMode::Ranged);
        QCOMPARE(plan.rangeThreads, 2);

        QFile partial(path);
        QVERIFY(partial.open(QIODevice::WriteOnly));
        partial.write("partial");
        partial.close();
        plan = DownloadStartPlanner::plan(large, path, -1, 4, 6, 2, false);
        QCOMPARE(plan.mode, DownloadStartMode::SingleConnection);

        QFile::remove(path);
        plan = DownloadStartPlanner::plan(large, path, -1, 4, 6, 2, true);
        QCOMPARE(plan.mode, DownloadStartMode::SingleConnection);
    }
void ModelLinkTest::downloadStartPlannerCountsResumedBytesBeforeDiskCheck() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        DownloadJob job{"resumed.bin", temporary.filePath("resumed.bin"),
                        QUrl("https://download.example/resumed.bin"), 100, 0};
        const QString partialPath = job.destination + ".part";
        QFile partial(partialPath);
        QVERIFY(partial.open(QIODevice::WriteOnly));
        QCOMPARE(partial.write(QByteArray(60, 'x')), qint64(60));
        partial.close();
        QFile etag(partialPath + ".etag");
        QVERIFY(etag.open(QIODevice::WriteOnly));
        etag.write("\"stable\"");
        etag.close();

        auto plan = DownloadStartPlanner::plan(job, partialPath, 40, 4, 6, 2, false);
        QCOMPARE(plan.mode, DownloadStartMode::SingleConnection);
        QCOMPARE(plan.resumedBytes, qint64(60));
        QCOMPARE(plan.remainingBytes, qint64(-1));

        plan = DownloadStartPlanner::plan(job, partialPath, 39, 4, 6, 2, false);
        QCOMPARE(plan.mode, DownloadStartMode::InsufficientDiskSpace);
        QCOMPARE(plan.remainingBytes, qint64(40));

        QJsonObject state;
        state.insert("threads", 2);
        state.insert("size", 100);
        state.insert("progress", QJsonArray{20, 30});
        QFile chunkState(partialPath + ".chunks.json");
        QVERIFY(chunkState.open(QIODevice::WriteOnly));
        chunkState.write(QJsonDocument(state).toJson(QJsonDocument::Compact));
        chunkState.close();
        plan = DownloadStartPlanner::plan(job, partialPath, 50, 4, 6, 2, false);
        QCOMPARE(plan.mode, DownloadStartMode::SingleConnection);
        QCOMPARE(plan.resumedBytes, qint64(50));
        plan = DownloadStartPlanner::plan(job, partialPath, 49, 4, 6, 2, false);
        QCOMPARE(plan.mode, DownloadStartMode::InsufficientDiskSpace);
        QCOMPARE(plan.remainingBytes, qint64(50));
    }
void ModelLinkTest::downloadFileFinalizerPlacesVerifiedAndUnverifiedFiles() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString expectedHash = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
        for (const bool verifyHash : {false, true}) {
            const QString destination = temporary.filePath(verifyHash ? "verified.bin" : "plain.bin");
            const QString partial = destination + ".part";
            const QString metadataPath = partial + ".etag";
            QFile file(partial);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write("abc"), qint64(3));
            file.close();
            QFile metadata(metadataPath);
            QVERIFY(metadata.open(QIODevice::WriteOnly));
            metadata.write("tag");
            metadata.close();

            const auto result = DownloadCompletionProcessor::finalizeFile(
                partial, destination, false, verifyHash ? expectedHash : QString(),
                verifyHash ? expectedHash : QString(), {metadataPath});

            QCOMPARE(result.status, DownloadFileFinalizationStatus::Placed);
            QCOMPARE(result.temporaryBytes, qint64(3));
            QVERIFY(!QFileInfo::exists(partial));
            QVERIFY(!QFileInfo::exists(metadataPath));
            QFile placed(destination);
            QVERIFY(placed.open(QIODevice::ReadOnly));
            QCOMPARE(placed.readAll(), QByteArray("abc"));
        }
    }
void ModelLinkTest::downloadFileFinalizerCleansRejectedFilesAndMetadata() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString expectedHash = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
        const auto runFailure = [&temporary](const QString &name, const QByteArray &contents,
                                             bool overwrite, const QString &expectedHash,
                                             const QString &actualHash,
                                             DownloadFileFinalizationStatus expectedStatus) {
            const QString destination = temporary.filePath(name);
            const QString partial = destination + ".part";
            const QString metadataPath = partial + ".meta";
            QFile file(partial);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(contents), qint64(contents.size()));
            file.close();
            QFile metadata(metadataPath);
            QVERIFY(metadata.open(QIODevice::WriteOnly));
            metadata.write("meta");
            metadata.close();

            const auto result = DownloadCompletionProcessor::finalizeFile(
                partial, destination, overwrite, expectedHash, actualHash, {metadataPath});

            QCOMPARE(result.status, expectedStatus);
            QCOMPARE(result.temporaryBytes, qint64(contents.size()));
            QVERIFY(!QFileInfo::exists(partial));
            QVERIFY(!QFileInfo::exists(metadataPath));
        };
        runFailure("unreadable-hash.bin", "abc", false, expectedHash, {},
                   DownloadFileFinalizationStatus::HashUnavailable);
        runFailure("wrong-hash.bin", "abc", false, expectedHash, "deadbeef",
                   DownloadFileFinalizationStatus::HashMismatch);
        runFailure("web-page.bin", "<html>error</html>", false, {}, {},
                   DownloadFileFinalizationStatus::HtmlResponse);
        const QString conflictPath = temporary.filePath("conflict.bin");
        QFile existing(conflictPath);
        QVERIFY(existing.open(QIODevice::WriteOnly));
        existing.write("old");
        existing.close();
        runFailure("conflict.bin", "new", false, {}, {},
                   DownloadFileFinalizationStatus::PlacementFailed);
        QVERIFY(existing.open(QIODevice::ReadOnly));
        QCOMPARE(existing.readAll(), QByteArray("old"));
    }
void ModelLinkTest::downloadTransferSessionResumesFromSavedEtag() {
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
void ModelLinkTest::downloadTransferSessionPausePreservesPartialFile() {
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
void ModelLinkTest::downloadTransferSessionRetriesAfterConnectionDrop() {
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
void ModelLinkTest::downloadTransferSessionReportsRedirectForCaller() {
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
void ModelLinkTest::downloadTransferSessionCancelRemovesTemporaryState() {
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
void ModelLinkTest::singleConnectionResponseClassification() {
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
void ModelLinkTest::downloadFileWriterTracksOnlySuccessfulWrites() {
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
void ModelLinkTest::downloadTaskControllerOwnsQueueAndPauseOverrides() {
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
void ModelLinkTest::downloadTaskControllerSchedulesBoundedRetries() {
        DownloadTaskController controller;
        QCOMPARE(controller.retryDelay(0, QNetworkReply::TemporaryNetworkFailureError, 0), 500);
        QCOMPARE(controller.retryDelay(0, QNetworkReply::TemporaryNetworkFailureError, 0), 1000);
        QCOMPARE(controller.retryDelay(0, QNetworkReply::TemporaryNetworkFailureError, 0), 1500);
        QCOMPARE(controller.retryDelay(0, QNetworkReply::TemporaryNetworkFailureError, 0), 0);
        QCOMPARE(controller.retryCount(0), 3);
        QCOMPARE(controller.retryDelay(1, QNetworkReply::UnknownNetworkError, 401), 0);
        QCOMPARE(controller.retryCount(1), 0);
    }
void ModelLinkTest::singleConnectionFallbackStatusUsesReadableColors() {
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
void ModelLinkTest::concurrentTaskProgressRefreshesAreBatched() {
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
        window.queueTaskProgress(0, 256, 1024, 256.0);
        window.queueTaskProgress(0, 512, 1024, 512.0);
        QCOMPARE(window.progressPresenter_->pendingCount(), 2);
        QCOMPARE(table->item(0, 5)->text(), QString("旧传输量"));
        QCOMPARE(table->item(1, 5)->text(), QString("旧传输量"));
        QTRY_COMPARE_WITH_TIMEOUT(table->item(0, 2)->text(), QString("50%"), 1000);
        QCOMPARE(table->item(0, 5)->text(), formatTransferProgress(512, 1024));
        QCOMPARE(table->item(1, 2)->text(), QString("25%"));
        QCOMPARE(table->item(1, 5)->text(), formatTransferProgress(256, 1024));
        QCOMPARE(table->item(0, 6)->text(), formatDownloadSpeed(512.0));
        QCOMPARE(table->item(0, 6)->text(), formatDownloadSpeed(512.0));
    }
void ModelLinkTest::downloadRequestAndRefreshBudgetsAdaptToSystemLoad() {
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
        QCOMPARE(DownloadProgressPresenter::refreshInterval(0, 6), 250);
        QCOMPARE(DownloadProgressPresenter::refreshInterval(3, 6), 625);
        QCOMPARE(DownloadProgressPresenter::refreshInterval(6, 6), 1000);
    }
void ModelLinkTest::hostConcurrencyProfilePersistsRateLimitsAndRecoversGradually() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath("host-profiles.ini"), QSettings::IniFormat);

        auto profile = DownloadHostProfileStore::load(settings, "mirror.example", 6);
        QCOMPARE(profile.rangeLimit, 6);
        QVERIFY(!profile.known);

        DownloadHostProfileStore::record(settings, "mirror.example", 3, 2.5 * 1024 * 1024, true);
        profile = DownloadHostProfileStore::load(settings, "mirror.example", 6);
        QCOMPARE(profile.rangeLimit, 3);
        QVERIFY(profile.known);

        DownloadHostProfileStore::record(settings, "mirror.example", 6, 4.0 * 1024 * 1024, false);
        profile = DownloadHostProfileStore::load(settings, "mirror.example", 6);
        QCOMPARE(profile.rangeLimit, 4);
        settings.beginGroup("downloadHostProfiles");
        const QStringList groups = settings.childGroups();
        QCOMPARE(groups.size(), 1);
        settings.beginGroup(groups.first());
        QCOMPARE(settings.value("lastNetworkBytesPerSecond").toDouble(), 4.0 * 1024 * 1024);
        QCOMPARE(settings.value("rateLimitCount").toInt(), 1);
    }
void ModelLinkTest::downloadResourcePolicyScalesWithHardwareAndFileSize() {
        using namespace DownloadResourcePolicy;
        QCOMPARE(replyBufferBytes, qint64(256 * 1024));
        QCOMPARE(rangeThresholdBytes(), qint64(1024) * 1024);
        QCOMPARE(rangeThreadCount(qint64(512) * 1024 * 1024, 8, 6, 1), 2);
        QCOMPARE(rangeThreadCount(qint64(4) * 1024 * 1024 * 1024, 8, 6, 2), 3);
        QCOMPARE(rangeThreadCount(qint64(32) * 1024 * 1024 * 1024, 8, 6, 2), 3);
        QCOMPARE(rangeThreadCount(qint64(94) * 1024 * 1024 * 1024, 8, 6, 1), 6);
    }
void ModelLinkTest::hostAndDiskPoliciesAdaptFromMeasurements() {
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
void ModelLinkTest::draggingAcrossTaskRowsSelectsMultipleFiles() {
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
void ModelLinkTest::savedDownloadTasksAreRestoredAsInterruptedWithoutAutoResume() {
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
void ModelLinkTest::clearFinishedTasksKeepsFailedRowsForReview() {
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
void ModelLinkTest::selectedFinishedTaskRecordCanBeDeleted() {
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
void ModelLinkTest::deletingTaskCanAlsoRemoveItsLocalFile() {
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
void ModelLinkTest::activeDownloadTaskCanBeStoppedAndDeleted() {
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
        window.taskController_.enqueue(job);
        DownloadJob scheduled;
        QVERIFY(window.taskController_.takeNextForStart(1, scheduled));
        QVERIFY(window.singleTransferCoordinator_->start(
            job, destination + ".part", destination + ".part.etag", {}));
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
        QCOMPARE(window.singleTransferCoordinator_->activeCount(), 0);
        QCOMPARE(window.taskController_.activeCount(), 0);
        QVERIFY(!QFileInfo::exists(destination + ".part"));
    }
void ModelLinkTest::deleteAllTasksRemovesRecordsAndPartialFilesOnly() {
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
void ModelLinkTest::taskContextMenuShowsActionsForFailedTask() {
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
        QVERIFY(QMetaObject::invokeMethod(window.findChild<DownloadTaskPage *>(), "showContextMenu", Qt::DirectConnection,
                                          Q_ARG(QPoint, QPoint(5, tasks->rowHeight(0) / 2))));
        QVERIFY(sawOpen);
        QVERIFY(sawRetry);
        QVERIFY(sawRemove);
        settings.remove("downloadTasks");
        settings.sync();
    }
void ModelLinkTest::multiSelectedTaskContextMenuOffersBulkActionsAndRetriesEverySelectedTask() {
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
            QVERIFY(QMetaObject::invokeMethod(window.findChild<DownloadTaskPage *>(), "showContextMenu", Qt::DirectConnection,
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
void ModelLinkTest::singleDownloadCanBePausedAndContinued() {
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
void ModelLinkTest::pausingOneOfThreeTasksStartsTheNextQueuedTask() {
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
void ModelLinkTest::deletingPausedTaskAsksAndCleansPartialDownload() {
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
void ModelLinkTest::selectedInterruptedTaskCanBeContinued() {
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
void ModelLinkTest::canceledDownloadCanBeQueuedAgain() {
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
void ModelLinkTest::startAllDownloadsStartsPausedAndCanceledTasks() {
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
void ModelLinkTest::interruptedTaskCanBeRetriedAfterRestart() {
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
void ModelLinkTest::retryAfterRestartResumesSavedPartialRange() {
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
void ModelLinkTest::downloadProgressIsPeriodicallySavedToTaskHistory() {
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
void ModelLinkTest::branchRevisionInputIsRemovedAndDefaultsByPlatform() { MainWindow window;QVERIFY(!window.findChild<QLineEdit*>("repositoryRevision"));window.input_->setText("https://huggingface.co/owner/model");QVERIFY(QMetaObject::invokeMethod(&window,"resolve",Qt::DirectConnection));QCOMPARE(window.revisionValue_,QString("main"));window.input_->setText("https://modelscope.cn/models/owner/model");QVERIFY(QMetaObject::invokeMethod(&window,"resolve",Qt::DirectConnection));QCOMPARE(window.revisionValue_,QString("master")); }
void ModelLinkTest::systemProxyIsUsedWithoutManualProxyControls() { MainWindow window; QVERIFY(!window.findChild<QLineEdit*>("proxyHost")); QVERIFY(!window.findChild<QSpinBox*>("proxyPort")); QVERIFY(!window.findChild<QComboBox*>("proxyType")); QVERIFY(window.findChild<QNetworkAccessManager*>("networkManager")); QVERIFY(QNetworkProxyFactory::usesSystemConfiguration()); }
void ModelLinkTest::diskSpacePreflightComparesKnownBytesAndAllowsUnknownTotals() {
        QVERIFY(hasEnoughAvailableSpace(100, 100));
        QVERIFY(hasEnoughAvailableSpace(100, 99));
        QVERIFY(!hasEnoughAvailableSpace(99, 100));
        QVERIFY(hasEnoughAvailableSpace(0, 0));
        QVERIFY(hasEnoughAvailableSpace(0, -1));
    }
void ModelLinkTest::resumingGlobalDownloadsStartsQueuedWork() {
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
void ModelLinkTest::downloadControlsExplainSelectedAndGlobalActions() {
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
void ModelLinkTest::taskHistoryPersistsUrlsWithoutCredentialsOnly() {
        QVERIFY(isSafeToPersistDownloadUrl(QUrl("https://huggingface.co/a/b/resolve/main/model.bin?download=true")));
        QVERIFY(!isSafeToPersistDownloadUrl(QUrl("https://example.org/model.bin?access_token=secret")));
        QVERIFY(!isSafeToPersistDownloadUrl(QUrl("https://user:password@example.org/model.bin")));
    }
