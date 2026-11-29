#include "model_link_test_support.h"

void ModelLinkTest::repositoryName() { auto r=parseModelLink("fishaudio/drama-3"); QVERIFY(r.valid()); QCOMPARE(r.source, QString("Hugging Face")); QCOMPARE(r.kind, QString("repository")); }
void ModelLinkTest::recognizesPlatforms() { QCOMPARE(parseModelLink("https://modelscope.cn/models/a/b").source, QString("ModelScope")); QCOMPARE(parseModelLink("https://civitai.com/models/1").source, QString("Civitai")); }
void ModelLinkTest::identifiesCivitaiAuthenticationFailures() { QVERIFY(isCivitaiAuthenticationFailure(QNetworkReply::AuthenticationRequiredError, 401)); QVERIFY(isCivitaiAuthenticationFailure(QNetworkReply::ContentAccessDenied, 403)); QVERIFY(!isCivitaiAuthenticationFailure(QNetworkReply::HostNotFoundError, 0)); }
void ModelLinkTest::modelScopeTreeRetriesTransientErrorsOnly() {
        QVERIFY(shouldRetryModelScopeTreeRequest(QNetworkReply::TemporaryNetworkFailureError, 0, 0));
        QVERIFY(shouldRetryModelScopeTreeRequest(QNetworkReply::UnknownNetworkError, 429, 2));
        QVERIFY(shouldRetryModelScopeTreeRequest(QNetworkReply::UnknownNetworkError, 503, 1));
        QVERIFY(!shouldRetryModelScopeTreeRequest(QNetworkReply::UnknownNetworkError, 401, 0));
        QVERIFY(!shouldRetryModelScopeTreeRequest(QNetworkReply::UnknownNetworkError, 404, 0));
        QVERIFY(!shouldRetryModelScopeTreeRequest(QNetworkReply::TemporaryNetworkFailureError, 0, 3));
    }
void ModelLinkTest::recognizesGenericDirectFileUrl() { const auto link=parseModelLink("https://files.example.org/models/model.safetensors"); QCOMPARE(link.source,QString("直接链接")); QCOMPARE(link.kind,QString("direct")); QCOMPARE(link.fileName,QString("model.safetensors")); }
void ModelLinkTest::recognizesModelScopeRepositoryPage() { const auto r=parseModelLink("https://www.modelscope.cn/models/owner/repo"); QCOMPARE(r.kind,QString("repository")); QCOMPARE(r.identifier,QString("owner/repo")); }
void ModelLinkTest::recognizesModelScopeSummaryPage() { const auto r=parseModelLink("https://www.modelscope.cn/models/stepfun-ai/Step-5-Preview/summary"); QVERIFY(r.valid()); QCOMPARE(r.kind,QString("repository")); QCOMPARE(r.identifier,QString("stepfun-ai/Step-5-Preview")); }
void ModelLinkTest::recognizesModelScopeTreeRevision() { const auto r=parseModelLink("https://www.modelscope.cn/models/owner/model/tree/release-v2");QVERIFY(r.valid());QCOMPARE(r.kind,QString("repository"));QCOMPARE(r.identifier,QString("owner/model"));QCOMPARE(r.revision,QString("release-v2")); }
void ModelLinkTest::recognizesSingleModelScopeFileView() {
        const auto r=parseModelLink("https://www.modelscope.cn/models/Qwen/Qwen-Image-2.1-Turbo/file/view/master/text_encoder%2Fmodel.safetensors");
        QVERIFY(r.valid());
        QCOMPARE(r.source, QString("ModelScope"));
        QCOMPARE(r.kind, QString("file"));
        QCOMPARE(r.identifier, QString("Qwen/Qwen-Image-2.1-Turbo"));
        QCOMPARE(r.revision, QString("master"));
        QCOMPARE(r.relativePath, QString("text_encoder/model.safetensors"));
        QCOMPARE(r.fileName, QString("model.safetensors"));
    }
void ModelLinkTest::rejectsUnsafeModelScopeFileViewPath() {
        const auto r=parseModelLink("https://www.modelscope.cn/models/Qwen/model/file/view/master/%2E%2E/escape.safetensors");
        QVERIFY(!r.valid());
    }
void ModelLinkTest::recognizesHuggingFaceRepositoryPage() { const auto r = parseModelLink("https://huggingface.co/deepseek-ai/DeepSeek-V4.1-Flash-1017/tree/main"); QVERIFY(r.valid()); QCOMPARE(r.kind, QString("repository")); QCOMPARE(r.identifier, QString("deepseek-ai/DeepSeek-V4.1-Flash-1017")); QCOMPARE(r.revision,QString("main")); }
void ModelLinkTest::preservesHuggingFaceTreeRevision() { const auto r=parseModelLink("https://huggingface.co/owner/model/tree/release-v2/subfolder");QVERIFY(r.valid());QCOMPARE(r.kind,QString("repository"));QCOMPARE(r.revision,QString("release-v2")); }
void ModelLinkTest::recognizesHuggingFaceRepositoryRootPage() { const auto r=parseModelLink("https://huggingface.co/deepseek-ai/DeepSeek-V4.1-Flash-1017"); QVERIFY(r.valid()); QCOMPARE(r.kind,QString("repository")); QCOMPARE(r.identifier,QString("deepseek-ai/DeepSeek-V4.1-Flash-1017")); }
void ModelLinkTest::repositoryPlatformCanBeSelectedWithoutChangingFilePageSource() {
        const auto repository=withRepositoryPlatform(parseModelLink("deepseek-ai/DeepSeek-V4.1-Flash-1017"),"ModelScope");
        QCOMPARE(repository.source,QString("ModelScope"));
        QCOMPARE(repository.identifier,QString("deepseek-ai/DeepSeek-V4.1-Flash-1017"));
        const auto file=withRepositoryPlatform(parseModelLink("https://huggingface.co/a/b/blob/main/model.bin"),"ModelScope");
        QCOMPARE(file.source,QString("Hugging Face"));
    }
void ModelLinkTest::automaticModelScopeFallbackUsesHuggingFaceDefaultRevision() {
        QCOMPARE(repositoryFallbackRevision("master", false), QString("main"));
        QCOMPARE(repositoryFallbackRevision("release-v2", true), QString("release-v2"));
    }
void ModelLinkTest::recognizesSingleHuggingFaceBlobFile() { const auto r=parseModelLink("https://huggingface.co/deepseek-ai/DeepSeek-V4.1-Flash-1017/blob/main/model-00001-of-00048.safetensors"); QCOMPARE(r.kind,QString("file")); QCOMPARE(r.relativePath,QString("model-00001-of-00048.safetensors")); QCOMPARE(r.fileName,QString("model-00001-of-00048.safetensors")); }
void ModelLinkTest::recognizesCivitaiModelAndVersionPages() { const auto model=parseModelLink("https://civitai.com/models/12345/example"); QCOMPARE(model.kind,QString("civitai model")); QCOMPARE(model.identifier,QString("12345")); const auto version=parseModelLink("https://civitai.com/models/12345/example?modelVersionId=67890"); QCOMPARE(version.kind,QString("civitai version")); QCOMPARE(version.identifier,QString("12345/67890")); }
void ModelLinkTest::recognizesCivitaiRedModelVersionPage() { const auto link=parseModelLink("https://civitai.red/models/1224788/prefect-illustrious-xl?modelVersionId=2864868"); QCOMPARE(link.source,QString("Civitai")); QCOMPARE(link.kind,QString("civitai version")); QCOMPARE(link.identifier,QString("1224788/2864868")); QCOMPARE(link.url.host(),QString("civitai.red")); }
void ModelLinkTest::recognizesCivitaiApiDownloadUrl() { const auto link=parseModelLink("https://civitai.com/api/download/models/2864868?type=Model&format=SafeTensor"); QCOMPARE(link.source,QString("Civitai")); QCOMPARE(link.kind,QString("direct")); QCOMPARE(link.identifier,QString("2864868")); QVERIFY(link.fileName.isEmpty()); }
void ModelLinkTest::extractsSafeCivitaiDownloadFileName() {
        QCOMPARE(civitaiDownloadFileName("attachment; filename=\"model.safetensors\"", "fallback.bin"), QString("model.safetensors"));
        QCOMPARE(civitaiDownloadFileName("attachment; filename*=UTF-8''%E6%A8%A1%E5%9E%8B.bin", "fallback.bin"), QString::fromUtf8("模型.bin"));
        QCOMPARE(civitaiDownloadFileName("attachment; filename=\"..\\..\\evil.bin\"", "fallback.bin"), QString("evil.bin"));
        QCOMPARE(civitaiDownloadFileName("attachment", "fallback.bin"), QString("fallback.bin"));
    }
void ModelLinkTest::rejectsEmpty() { QVERIFY(!parseModelLink("  ").valid()); }
void ModelLinkTest::parsesTreeFilesAndFiltersDirectories() {
        QVector<RemoteFile> files;
        QVERIFY(parseHfTreePage(R"([{"type":"file","path":"sub/model.bin","size":2048},{"type":"directory","path":"sub"},{"type":"file","path":"README.md"}])", files));
        QCOMPARE(files.size(), 2);
        QCOMPARE(files[0].path, QString("sub/model.bin"));
        QCOMPARE(files[0].size, qint64(2048));
        QCOMPARE(files[1].size, qint64(-1));
    }
void ModelLinkTest::normalizesHuggingFaceFilePathSeparators() {
        QVector<RemoteFile> files;
        QVERIFY(parseHfTreePage(R"([{"type":"file","path":"safe\\nested\\model.bin"}])", files));
        QCOMPARE(files.size(), 1);
        QCOMPARE(files[0].path, QString("safe/nested/model.bin"));
    }
void ModelLinkTest::parsesHuggingFaceTreeFieldsWithAlternateCasing() {
        QVector<RemoteFile> files;
        QVERIFY(parseHfTreePage(R"([{"Type":"BLOB","Path":"weights/model.safetensors","Size":1234}])",files));
        QCOMPARE(files.size(),1);
        QCOMPARE(files[0].path,QString("weights/model.safetensors"));
        QCOMPARE(files[0].size,qint64(1234));
    }
void ModelLinkTest::parsesAndNormalizesHuggingFaceSha256() {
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
void ModelLinkTest::rejectsHtmlPayloadEvenWhenMimeTypeIsUnavailable() {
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
void ModelLinkTest::parsesLargeHuggingFacePageWithoutInvalidatingEntries() {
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
void ModelLinkTest::parsesNextPageLink() {
        QCOMPARE(nextHfTreePage("<https://huggingface.co/api/page?p=2>; rel=\"next\", <https://huggingface.co/api/page?p=1>; rel=\"prev\"").toString(), QString("https://huggingface.co/api/page?p=2"));
        QVERIFY(nextHfTreePage("<https://huggingface.co/api/page?p=1>; rel=\"prev\"").isEmpty());
    }
void ModelLinkTest::rejectsHuggingFaceErrorPayload() { QVector<RemoteFile> files; QVERIFY(!parseHfTreePage(R"({"error":"Repository not found"})",files)); QVERIFY(files.isEmpty()); }
void ModelLinkTest::parsesModelScopeTreePayload() { QVector<RemoteFile> files;QStringList directories;int entryCount=0; QVERIFY(parseModelScopeTree(R"({"Success":true,"Data":{"Files":[{"Type":"blob","Path":"weights/model.safetensors","Size":4096,"Sha256":"BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD"},{"Type":"tree","Path":"weights/"}]}})",files,&directories,&entryCount)); QCOMPARE(files.size(),1); QCOMPARE(files[0].path,QString("weights/model.safetensors")); QCOMPARE(files[0].size,qint64(4096)); QCOMPARE(files[0].sha256,QString("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad")); QCOMPARE(directories,QStringList({"weights"})); QCOMPARE(entryCount,2); }
void ModelLinkTest::splitsModelScopeTreeAtEntryLimit() {
        QVERIFY(!modelScopeTreeNeedsSplit(kModelScopeTreeEntryLimit - 1));
        QVERIFY(modelScopeTreeNeedsSplit(kModelScopeTreeEntryLimit));
        QVERIFY(modelScopeTreeNeedsSplit(kModelScopeTreeEntryLimit + 1));
        QVERIFY(!modelScopeTreePageIsIncomplete(kModelScopeTreeEntryLimit, true));
        QVERIFY(!modelScopeTreePageIsIncomplete(kModelScopeTreeEntryLimit - 1, false));
        QVERIFY(modelScopeTreePageIsIncomplete(kModelScopeTreeEntryLimit, false));
        QCOMPARE(kModelScopeTreeRequestLimit, 5000);
    }
void ModelLinkTest::describesManualDownloadsFromPartialModelScopeLists() {
        QCOMPARE(modelScopePartialQueueMessage(2, 0),
                 QString("ModelScope 清单不完整，已按手动选择加入 2 个文件。"));
        QCOMPARE(modelScopePartialQueueMessage(2, 1),
                 QString("ModelScope 清单不完整，已按手动选择加入 2 个文件。1 个重复目标已跳过。"));
        QCOMPARE(modelScopePartialQueueMessage(0, 0), QString("请先选择文件。"));
        QCOMPARE(modelScopePartialQueueMessage(0, 1), QString("重复目标已在队列中，没有重复启动任务。"));
    }
void ModelLinkTest::explainsModelScopeListingHttpFailures() {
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
void ModelLinkTest::encodesModelScopeResolvePathSegments() {
        const QUrl url = modelScopeResolveUrl("Qwen/Qwen-Image-2.1-Turbo", "master", "text encoder/model #1?.safetensors");
        QCOMPARE(url.toString(QUrl::FullyEncoded), QString("https://www.modelscope.cn/models/Qwen/Qwen-Image-2.1-Turbo/resolve/master/text%20encoder/model%20%231%3F.safetensors"));
    }
void ModelLinkTest::parsesNestedModelScopeFileListWithoutStackInvalidation() {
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
void ModelLinkTest::parsesEmptyModelScopeListing() { QVector<RemoteFile> files; QVERIFY(parseModelScopeTree(R"({"Success":true,"Data":{"Files":[]}})", files)); QVERIFY(files.isEmpty()); }
void ModelLinkTest::rejectsFailedModelScopeResponseWithEmptyFiles() {
        QVector<RemoteFile> files;
        QVERIFY(!parseModelScopeTree(R"({"Success":false,"Data":{"Files":[]}})", files));
        QVERIFY(!parseModelScopeTree(R"({"success":false,"data":{"files":[]}})", files));
        QVERIFY(parseModelScopeTree(R"({"Success":true,"Data":{"Files":[]}})", files));
    }
void ModelLinkTest::findsSizeForSpecificModelScopeFile() {
        const QByteArray payload=R"({"Data":{"Files":[{"Type":"blob","Path":"text_encoder/model.safetensors","Size":2147483648,"Sha256":"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"},{"Type":"blob","Path":"other.bin","Size":42}]}})";
        qint64 size=-1;
        QString sha256;
        QVERIFY(findModelScopeFileSize(payload,"text_encoder/model.safetensors",size,&sha256));
        QCOMPARE(size,qint64(2147483648));
        QCOMPARE(sha256,QString("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
        QVERIFY(!findModelScopeFileSize(payload,"missing.bin",size));
    }
void ModelLinkTest::retainsModelScopeHashWhenSizeIsUnknown() {
        const QByteArray payload = R"({"Data":{"Files":[{"Type":"blob","Path":"weights/model.safetensors","Sha256":"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"}]}})";
        RemoteFile metadata;
        QVERIFY(findModelScopeFileMetadata(payload, "weights/model.safetensors", metadata));
        QCOMPARE(metadata.size, qint64(-1));
        QCOMPARE(metadata.sha256, QString("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
        qint64 size = -1;
        QVERIFY(!findModelScopeFileSize(payload, "weights/model.safetensors", size));
    }
void ModelLinkTest::formatsFileSizesInMegabytesAndGigabytes() {
        QCOMPARE(formatFileSize(-1),QString("未知"));
        QCOMPARE(formatFileSize(500LL*1024*1024),QString("500.00 MB"));
        QCOMPARE(formatFileSize(1024LL*1024*1024),QString("1.00 GB"));
        QCOMPARE(formatFileSize(1536LL*1024*1024),QString("1.50 GB"));
    }
void ModelLinkTest::formatsTransferredAndExpectedBytes() {
        QCOMPARE(formatTransferProgress(1536,10LL*1024*1024),QString("1.50 KB / 10.00 MB"));
        QCOMPARE(formatTransferProgress(8,-1),QString("8 B / 未知"));
    }
void ModelLinkTest::formatsDownloadSpeedWithAutomaticUnits() {
        QCOMPARE(formatDownloadSpeed(512), QString("512 B/s"));
        QCOMPARE(formatDownloadSpeed(1024), QString("1.0 KB/s"));
        QCOMPARE(formatDownloadSpeed(1024.0 * 1024.0), QString("1.0 MB/s"));
        QCOMPARE(formatDownloadSpeed(1024.0 * 1024.0 * 1024.0), QString("1.0 GB/s"));
    }
void ModelLinkTest::extractsFileTypeFromRelativePath() {
        QCOMPARE(fileTypeForPath("text_encoder/model.safetensors"),QString("SAFETENSORS"));
        QCOMPARE(fileTypeForPath("model.GGUF"),QString("GGUF"));
        QCOMPARE(fileTypeForPath("README"),QString("—"));
    }
void ModelLinkTest::rejectsUnsafeModelScopePathsAndErrorPayloads() {
        QVector<RemoteFile> files;
        QVERIFY(parseModelScopeTree(R"([{"Type":"blob","Path":"../escape.bin","Size":1},{"Type":"blob","Path":"C:\\escape.bin","Size":2},{"Type":"blob","Path":"folder/model:bad?.bin","Size":3},{"Type":"blob","Path":"safe/model.bin","Size":4}])", files));
        QCOMPARE(files.size(), 1);
        QCOMPARE(files[0].path, QString("safe/model.bin"));
        QVERIFY(!parseModelScopeTree(R"({"Code":100,"Message":"model not found"})", files));
    }
void ModelLinkTest::normalizesModelScopeFilePathSeparators() {
        QVector<RemoteFile> files;
        QVERIFY(parseModelScopeTree(R"([{"Type":"blob","Path":"safe\\nested\\model.bin","Size":12}])", files));
        QCOMPARE(files.size(), 1);
        QCOMPARE(files[0].path, QString("safe/nested/model.bin"));
    }
void ModelLinkTest::parsesCivitaiModelVersionsAndFiles() {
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
void ModelLinkTest::readsCivitaiModelNameFromModelAndVersionResponses() {
        QCOMPARE(civitaiModelDisplayName(R"({"name":"Example Model","modelVersions":[]})"), QString("Example Model"));
        QCOMPARE(civitaiModelDisplayName(R"({"name":"Version 2","model":{"name":"Example Model"}})"), QString("Example Model"));
        QVERIFY(civitaiModelDisplayName(R"({"error":"not found"})").isEmpty());
    }
void ModelLinkTest::civitaiParserDropsUnsafeFilePaths() {
        QVector<RemoteFile> files;
        const QByteArray payload = R"({"modelVersions":[{"name":"v1","files":[{"name":"../escape.safetensors","downloadUrl":"https://civitai.com/file"}]}]})";
        QVERIFY(parseCivitaiFiles(payload, files));
        QVERIFY(files.isEmpty());
    }
void ModelLinkTest::rejectsUnsafeTreePaths() {
        QVector<RemoteFile> files;
        QVERIFY(parseHfTreePage(R"([{"type":"file","path":"../escape.bin","size":1},{"type":"file","path":"C:\\escape.bin","size":2},{"type":"file","path":"folder/model:bad?.bin","size":3},{"type":"file","path":"folder/CON.txt","size":4},{"type":"file","path":"safe/model.bin","size":5}])", files));
        QCOMPARE(files.size(), 1);
        QCOMPARE(files[0].path, QString("safe/model.bin"));
    }
void ModelLinkTest::huggingFaceResolveUrlsEncodeEachPathSegment() {
        const QUrl url = huggingFaceResolveUrl("https://huggingface.co", "deepseek-ai/DeepSeek-V4.1-Flash-1017", "main", "weights/model shard #1.safetensors");
        QCOMPARE(url.toString(QUrl::FullyEncoded), QString("https://huggingface.co/deepseek-ai/DeepSeek-V4.1-Flash-1017/resolve/main/weights/model%20shard%20%231.safetensors"));
    }
void ModelLinkTest::authenticatedRedirectRulesRejectUnsafeTargets() {
        QVERIFY(isSafeHttpRedirect(QUrl("https://huggingface.co/model/file"),
                                   QUrl("https://cdn-lfs.huggingface.co/file")));
        QVERIFY(isSafeHttpRedirect(QUrl("http://example.org/model"), QUrl("https://example.org/file")));
        QVERIFY(!isSafeHttpRedirect(QUrl("https://example.org/model"), QUrl("http://example.org/file")));
        QVERIFY(!isSafeHttpRedirect(QUrl("https://example.org/model"), QUrl("file:///C:/secret")));
        QVERIFY(!isSafeHttpRedirect(QUrl("https://example.org/model"), QUrl("https://user:pass@example.org/file")));
    }
void ModelLinkTest::huggingFacePaginationMustRemainOnConfiguredHttpsOrigin() {
        const QUrl endpoint("https://hf-mirror.com");
        QVERIFY(isSameHttpsOrigin(QUrl("https://hf-mirror.com/api/models/x/tree/main?cursor=2"), endpoint));
        QVERIFY(isSameHttpsOrigin(QUrl("https://HF-MIRROR.COM:443/api/models/x"), endpoint));
        QVERIFY(!isSameHttpsOrigin(QUrl("https://huggingface.co/api/models/x"), endpoint));
        QVERIFY(!isSameHttpsOrigin(QUrl("https://hf-mirror.com.attacker.example/api"), endpoint));
        QVERIFY(!isSameHttpsOrigin(QUrl("http://hf-mirror.com/api"), endpoint));
        QVERIFY(!isSameHttpsOrigin(QUrl("https://user:pass@hf-mirror.com/api"), endpoint));
        QVERIFY(!isSameHttpsOrigin(QUrl("https://hf-mirror.com:8443/api"), endpoint));
    }
void ModelLinkTest::modelScopeTokensBecomeSafeSessionCookies() {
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
void ModelLinkTest::modelScopeCookieJarScopesTokensToModelScopeHttps() {
        ModelScopeCookieJar jar;
        jar.setModelScopeToken("ms-test-token");
        QCOMPARE(jar.cookiesForUrl(QUrl("https://www.modelscope.cn/api" )).size(), 1);
        QVERIFY(jar.cookiesForUrl(QUrl("https://cdn.example.com/model.bin")).isEmpty());
        QVERIFY(jar.cookiesForUrl(QUrl("http://www.modelscope.cn/api")).isEmpty());
    }
void ModelLinkTest::modelScopeCookieJarClearsSessionToken() {
        ModelScopeCookieJar jar;
        jar.setModelScopeToken("ms-test-token");
        QVERIFY(!jar.cookiesForUrl(QUrl("https://www.modelscope.cn/api")).isEmpty());
        jar.setModelScopeToken(QString());
        QVERIFY(jar.cookiesForUrl(QUrl("https://www.modelscope.cn/api")).isEmpty());
    }
void ModelLinkTest::modelScopeTokenRemainsSessionOnly() {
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
void ModelLinkTest::rangeDownloaderRejectsJsonResponseBeforeCreatingChunks() {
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
void ModelLinkTest::rangeDownloaderRejectsBodyLargerThanRequestedRange() {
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
void ModelLinkTest::mismatchedContentRangeIsRejectedAndTemporaryFileRemoved() {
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
void ModelLinkTest::modelScopeSelectAllControlTracksListingCompleteness() {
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
void ModelLinkTest::repositoryPlatformDefaultsToAutoDetect() {
        MainWindow window;
        auto *platform = window.findChild<QComboBox*>("repositoryPlatform");
        QVERIFY(platform);
        QCOMPARE(platform->currentData().toString(), QString("auto"));
    }
void ModelLinkTest::repositoryResolverLoadsHuggingFacePagesThroughItsInterface() {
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
void ModelLinkTest::repositoryResolverLoadsCivitaiModelAndVersions() {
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
void ModelLinkTest::repositoryResolverFallsBackFromModelScopeNotFoundToHuggingFace() {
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
void ModelLinkTest::canceledRepositoryTaskRequeuesWithFreshDownloadUrlAfterPartialFileIsGone() {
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
void ModelLinkTest::repositoryPlatformSelectorOffersAutoHuggingFaceAndModelScope() { MainWindow window;auto *platform=window.findChild<QComboBox*>("repositoryPlatform");QVERIFY(platform);QCOMPARE(platform->count(),3);QCOMPARE(platform->itemData(0).toString(),QString("auto"));QCOMPARE(platform->itemData(1).toString(),QString("Hugging Face"));QCOMPARE(platform->itemData(2).toString(),QString("ModelScope")); }
void ModelLinkTest::taskSourceLabelIdentifiesSelectedHuggingFaceEndpoint() {
        QCOMPARE(taskSourceLabel("Hugging Face", "https://huggingface.co"), QString("Hugging Face · huggingface.co"));
        QCOMPARE(taskSourceLabel("Hugging Face", "https://hf-mirror.com"), QString("Hugging Face · hf-mirror.com"));
        QCOMPARE(taskSourceLabel("ModelScope", "https://hf-mirror.com"), QString("ModelScope"));
    }
void ModelLinkTest::resolvingNewInputResetsStaleCivitaiVersionFilter() {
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
