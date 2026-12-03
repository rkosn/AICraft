#include "model_link_test_support.h"
#include "../src/ui/app_navigation_sidebar.h"

void ModelLinkTest::downloadTaskPageEmitsActionRequests() {
    DownloadTaskPage page;
    QSignalSpy pauseSelected(&page, &DownloadTaskPage::pauseSelectedRequested);
    QSignalSpy resumeSelected(&page, &DownloadTaskPage::resumeSelectedRequested);
    QSignalSpy removeSelected(&page, &DownloadTaskPage::removeSelectedRequested);
    QSignalSpy startAll(&page, &DownloadTaskPage::startAllRequested);
    QSignalSpy deleteAll(&page, &DownloadTaskPage::deleteAllRequested);
    QSignalSpy clearFinished(&page, &DownloadTaskPage::clearFinishedRequested);
    QSignalSpy pauseAll(&page, &DownloadTaskPage::pauseAllRequested);
    QSignalSpy cancelAll(&page, &DownloadTaskPage::cancelAllRequested);
    page.pauseSelectedButton()->click();
    page.pauseSelectedButton()->setText("开始/重试");
    page.resumeSelectedButton()->click();
    page.removeSelectedButton()->click();
    page.startAllButton()->click();
    page.deleteAllButton()->click();
    page.clearFinishedButton()->click();
    page.pauseAllButton()->setText("暂停");
    page.pauseAllButton()->click();
    page.pauseAllButton()->setText("开始");
    page.pauseAllButton()->click();
    page.cancelAllButton()->click();
    for (const QSignalSpy *spy : {&pauseSelected, &resumeSelected, &removeSelected,
                                   &deleteAll, &clearFinished, &pauseAll, &cancelAll})
        QCOMPARE(spy->size(), 1);
    QCOMPARE(startAll.size(), 2);
}

void ModelLinkTest::appNavigationSidebarEmitsRequestsAndTracksTheCurrentPage() {
    AppNavigationSidebar sidebar;
    QSignalSpy requested(&sidebar, &AppNavigationSidebar::navigationRequested);
    const auto buttons = sidebar.findChildren<QPushButton *>();
    QCOMPARE(buttons.size(), 4);
    QCOMPARE(sidebar.pageTitle(0), QString("模型解析"));
    QCOMPARE(sidebar.pageDescription(3), QString("配置凭据、来源和默认保存目录。"));

    QPushButton *pluginsButton = nullptr;
    QPushButton *settingsButton = nullptr;
    for (auto *button : buttons) {
        if (button->text() == "ComfyUI 插件") pluginsButton = button;
        if (button->text() == "设置") settingsButton = button;
    }
    QVERIFY(pluginsButton);
    QVERIFY(settingsButton);
    sidebar.setDarkTheme(true);
    QVERIFY(pluginsButton->styleSheet().contains("color:#ffffff"));
    QVERIFY(pluginsButton->styleSheet().contains("background:#087e83"));
    sidebar.setDarkTheme(false);
    QVERIFY(pluginsButton->styleSheet().contains("color:#000000"));
    QVERIFY(pluginsButton->styleSheet().contains("background:#d5efec"));
    pluginsButton->click();
    QCOMPARE(requested.size(), 1);
    QCOMPARE(requested.takeFirst().at(0).toInt(), 2);

    sidebar.setCurrentPage(2);
    QVERIFY(pluginsButton->isChecked());
    QVERIFY(!settingsButton->isChecked());
    sidebar.setCurrentPage(3);
    QVERIFY(settingsButton->isChecked());
    QVERIFY(!pluginsButton->isChecked());
}

void ModelLinkTest::largeRangeTaskDoesNotPreallocateFileOnUiThread() {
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
void ModelLinkTest::rangeDownloaderCanShutdownWithoutBlockingUi() {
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
void ModelLinkTest::reportsModelScopeDirectoryWalkProgress() {
        QCOMPARE(modelScopeTreeProgressMessage(4, 321),
                 QString("正在加载 ModelScope 文件清单…已读取 4 个目录请求，发现 321 个文件。"));
        QCOMPARE(modelScopeTreeProgressMessage(-1, -2),
                 QString("正在加载 ModelScope 文件清单…已读取 0 个目录请求，发现 0 个文件。"));
    }
void ModelLinkTest::scopesModelScopeFileMetadataToParentDirectory() {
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
void ModelLinkTest::comparesWindowsDownloadPathsCaseInsensitively() {
        QVERIFY(sameWindowsPath("D:/Models/Repo/model.bin", "d:\\models\\repo\\MODEL.bin"));
        QVERIFY(!sameWindowsPath("D:/Models/Repo/model.bin", "D:/Models/Repo/other.bin"));
        QVERIFY(isActiveDownloadState("排队中"));
        QVERIFY(isActiveDownloadState("校验中"));
        QVERIFY(isActiveDownloadState("等待自动重试（1/3）"));
        QVERIFY(!isActiveDownloadState("失败：网络错误"));
    }
void ModelLinkTest::targetPathPreviewPreservesRepositoryFolders() {
        QCOMPARE(targetFilePath("D:/models","Qwen/example","text_encoder/model.safetensors"),QString("D:/models/example/text_encoder/model.safetensors"));
        QCOMPARE(targetFilePath("D:/models","deepseek-ai/DeepSeek-V4.1-Flash-1017","model-00001.safetensors"),
                 QString("D:/models/DeepSeek-V4.1-Flash-1017/model-00001.safetensors"));
        QCOMPARE(targetFilePath("D:/models","","model.safetensors"),QString("D:/models/model.safetensors"));
    }
void ModelLinkTest::rejectsUnsafeRelativePathsWhenBuildingTargets() {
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
void ModelLinkTest::rejectsUnsafeModelScopeDirectoryRoots() {
        QVector<RemoteFile> files;
        QStringList directories;
        const QByteArray payload = R"([{"Type":"tree","Path":"../outside/"},{"Type":"tree","Path":"/absolute/"},{"Type":"tree","Path":"C:\\outside\\"},{"Type":"tree","Path":"safe/nested/"}])";
        QVERIFY(parseModelScopeTree(payload, files, &directories));
        QCOMPARE(directories, QStringList({"safe/nested"}));
        QVERIFY(files.isEmpty());
    }
void ModelLinkTest::incompleteHuggingFaceListingStatusExplainsPartialSelection() {
        const QString partial = huggingFaceListingStatus(12, false, "HTTP 503");
        QVERIFY(partial.contains("不完整"));
        QVERIFY(partial.contains("12 个文件"));
        QVERIFY(partial.contains("HTTP 503"));
        QVERIFY(partial.contains("全选已禁用"));
        QCOMPARE(huggingFaceListingStatus(0, false, "HTTP 503"),
                 QString("Hugging Face 文件清单加载失败：HTTP 503"));
        QVERIFY(huggingFaceListingStatus(12, true).contains("完整清单"));
    }
void ModelLinkTest::saveAsNameCannotEscapeDirectory() { QCOMPARE(safeLeafName("..\\outside.bin"), QString("outside.bin")); QVERIFY(safeLeafName("..").isEmpty()); QVERIFY(safeLeafName("C:\\outside.bin").isEmpty()); QCOMPARE(safeLeafName("model:bad?.bin"),QString("model_bad_.bin")); QCOMPARE(safeLeafName("trailing. "),QString("trailing")); QVERIFY(safeLeafName("CON.txt").isEmpty()); QVERIFY(safeLeafName("LPT1").isEmpty()); }
void ModelLinkTest::mainWindowUsesParallelRangesForConfiguredLargeFiles() {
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
void ModelLinkTest::mainWindowClosesCleanly() { MainWindow window; window.close(); }
void ModelLinkTest::mainWindowUsesBundledAijiIcon() {
        MainWindow window;
        QVERIFY(!window.windowIcon().isNull());
        QVERIFY(!window.windowIcon().pixmap(32, 32).isNull());
    }
void ModelLinkTest::mainWindowHasSeparatedNavigationPages() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QFile mainPy(temporary.filePath("main.py"));
        QVERIFY(mainPy.open(QIODevice::WriteOnly));
        mainPy.close();
        MainWindow window;
        window.comfyRoot_->setText(temporary.path());
        auto *pages = window.findChild<QStackedWidget*>();
        QVERIFY(pages);
        QCOMPARE(pages->count(), 4);
        const auto nav = window.findChildren<QPushButton*>("nav");
        QCOMPARE(nav.size(), 4);
        nav[1]->click();
        QCOMPARE(pages->currentIndex(), 1);
        nav[2]->click();
        QCOMPARE(pages->currentIndex(), 2);
        QCOMPARE(window.findChild<QLabel*>("heading")->text(), QString("ComfyUI 插件"));
        nav[3]->click();
        QCOMPARE(pages->currentIndex(), 3);
        QCOMPARE(window.findChild<QLabel*>("heading")->text(), QString("设置"));
    }
void ModelLinkTest::taskActionsAreAboveTheTableAndIncludeGlobalStartAndDelete() {
        MainWindow window;
        window.resize(1600, 760);
        window.show();
        window.findChildren<QPushButton*>("nav")[1]->click();
        QCoreApplication::processEvents();
        auto *table = window.findChild<QTableWidget*>("taskTable");
        auto *start = window.findChild<QPushButton*>("allStartDownloads");
        auto *pauseSelected = window.findChild<QPushButton*>("pauseSelectedTasks");
        auto *remove = window.findChild<QPushButton*>("deleteAllTasks");
        auto *selectedStart = pauseSelected;
        auto *removeSelected = window.findChild<QPushButton*>("removeSelectedTasks");
        auto *clearFinished = window.findChild<QPushButton*>("clearFinishedTasks");
        auto *pauseAll = start;
        auto *cancelAll = window.findChild<QPushButton*>("cancelDownloads");
        auto *selectedLabel = window.findChild<QLabel*>("taskActionGroupLabel");
        auto *statusFilter = window.findChild<QComboBox*>("taskStatusFilter");
        auto *filterLabel = window.findChild<QLabel*>("taskFilterLabel");
        const auto groupLabels = window.findChildren<QLabel*>("taskActionGroupLabel");
        QVERIFY(table && start && remove && pauseSelected && selectedStart && removeSelected && clearFinished && pauseAll && cancelAll);
        QCOMPARE(groupLabels.size(), 2);
        QVERIFY(selectedLabel && statusFilter && filterLabel);
        QCOMPARE(start->text(), QString("开始"));
        QVERIFY(start->property("primaryAction").toBool());
        QVERIFY(remove->property("destructiveAction").toBool());
        QCOMPARE(selectedLabel->text(), QString("批量操作"));
        QVERIFY(pauseSelected == selectedStart);
        QCOMPARE(pauseSelected->text(), QString("开始/重试"));
        QVERIFY(pauseAll == start);
        QCOMPARE(removeSelected->text(), QString("删除任务"));
        QVERIFY(start->mapTo(table->parentWidget(), QPoint(0, start->height())).y() < table->geometry().top());
        QVERIFY(remove->mapTo(table->parentWidget(), QPoint(0, remove->height())).y() < table->geometry().top());
        QCOMPARE(groupLabels[0]->mapTo(table->parentWidget(), QPoint(0, 0)).y(),
                 groupLabels[1]->mapTo(table->parentWidget(), QPoint(0, 0)).y());
        QCOMPARE(filterLabel->mapTo(table->parentWidget(), QPoint(0, 0)).y(),
                 groupLabels[0]->mapTo(table->parentWidget(), QPoint(0, 0)).y());
        QVERIFY(groupLabels[1]->mapTo(table->parentWidget(), QPoint(0, groupLabels[1]->height())).y() < table->geometry().top());
        QVERIFY(remove->geometry().left() > start->geometry().right());
        QVERIFY(clearFinished->geometry().left() > remove->geometry().right());
        QVERIFY(cancelAll->geometry().left() > clearFinished->geometry().right());
        QVERIFY(statusFilter->mapTo(table->parentWidget(), QPoint(0, 0)).x() >
                cancelAll->mapTo(table->parentWidget(), QPoint(cancelAll->width(), 0)).x());
        window.resize(900, 760);
        QCoreApplication::processEvents();
        QVERIFY(groupLabels[1]->mapTo(table->parentWidget(), QPoint(0, 0)).y() >
                groupLabels[0]->mapTo(table->parentWidget(), QPoint(0, 0)).y());
    }
void ModelLinkTest::downloadWithoutSelectionStaysOnParsePageAndExplainsWhy() {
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
void ModelLinkTest::selectedFileDownloadButtonCreatesAndShowsTask() {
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
void ModelLinkTest::settingsAreGroupedAndTransferControlsShareRows() {
        MainWindow window;
        window.resize(1160, 760);
        window.show();
        auto *pages = window.findChild<QStackedWidget*>();
        auto *scroll = window.findChild<QScrollArea*>("settingsScroll");
        auto *filesAtOnce = window.findChild<QSpinBox*>("fileConcurrency");
        auto *chunkThreads = window.findChild<QSpinBox*>("chunkThreads");
        QVERIFY(pages && scroll && filesAtOnce && chunkThreads);
        QCOMPARE(pages->count(), 4);
        QCOMPARE(scroll->widget()->objectName(), QString("settingsPage"));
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
void ModelLinkTest::settingsFieldsAndThemeActionRemainVisible() {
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
        auto *downloadBrowse = window.findChild<QPushButton*>("chooseDownloadDirectory");
        auto *comfyRoot = window.findChild<QLineEdit*>("comfyRootDirectory");
        auto *comfyPython = window.findChild<QLineEdit*>("comfyPythonPath");
        auto *comfyBrowse = window.findChild<QPushButton*>("chooseComfyDirectory");
        auto *pythonBrowse = window.findChild<QPushButton*>("chooseComfyPython");
        auto *autoDependencies = window.findChild<QCheckBox*>("autoInstallComfyDependencies");
        QVERIFY(scroll && theme && folder && downloadBrowse && comfyRoot && comfyPython &&
                comfyBrowse && pythonBrowse && autoDependencies);
        QCOMPARE(downloadBrowse->width(), 108);
        QCOMPARE(comfyBrowse->width(), 108);
        QCOMPARE(pythonBrowse->width(), 108);
        QVERIFY(downloadBrowse->height() >= 40);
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
void ModelLinkTest::darkThemeSettingsDescriptionsUseReadableContrast() {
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
void ModelLinkTest::mainWindowShowsSelectionSummary() { MainWindow window; auto *summary=window.findChild<QLabel*>("selectionSummary"); QVERIFY(summary); QCOMPARE(summary->text(),QString("已选 0 个文件")); }
void ModelLinkTest::fileTableUsesExplorerDetailsColumns() { MainWindow window; auto *table=window.findChild<QTableWidget*>("fileTable"); QVERIFY(table); QCOMPARE(table->columnCount(),4); QCOMPARE(table->horizontalHeaderItem(1)->text(),QString("名称")); QCOMPARE(table->horizontalHeaderItem(2)->text(),QString("大小")); QCOMPARE(table->horizontalHeaderItem(3)->text(),QString("类型")); QVERIFY(!table->horizontalHeaderItem(1)->text().contains(QString("目标路径"))); }
void ModelLinkTest::clickingFileSelectionCellThenDownloadQueuesIt() {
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
void ModelLinkTest::repositoryFilesAreBrowsedInFolders() {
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
void ModelLinkTest::clickingModelFileRowTogglesWholeRowSelection() {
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
void ModelLinkTest::modelFileHoverCoversCheckboxAndAllColumns() {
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
void ModelLinkTest::modelFileTypeColumnCannotExceedAvailableTableWidth() {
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
void ModelLinkTest::folderNavigationUsesCachedListingsAndHeaderSelectsVisibleFiles() {
        MainWindow window;
        window.resize(1280, 760);
        window.remoteFiles_ = {RemoteFile{"weights/part/model.bin", 100},
                               RemoteFile{"README.md", 10}};
        window.showRepositoryFiles({});
        auto *table = window.findChild<QTableWidget*>("fileTable");
        auto *parent = window.findChild<QPushButton*>("parentRepositoryFolder");
        auto *header = window.findChild<QHeaderView*>("fileSelectAllHeader");
        QVERIFY(table && parent && header);
        QVERIFY(window.repositoryFilePage_->directoryCache().contains(QString()));

        const QPoint folderPoint = table->visualItemRect(table->item(0, 1)).center();
        QTest::mouseClick(table->viewport(), Qt::LeftButton, Qt::NoModifier, folderPoint);
        QCOMPARE(window.currentRepositoryDirectory_, QString("weights"));
        QVERIFY(window.repositoryFilePage_->directoryCache().contains(QString("weights")));
        parent->click();
        QCOMPARE(window.currentRepositoryDirectory_, QString());
        QCOMPARE(table->item(0, 1)->text(), QString("weights"));
        QVERIFY(window.repositoryFilePage_->directoryCache().contains(QString()));

        const int checkboxX = header->sectionViewportPosition(0) + header->sectionSize(0) / 2;
        QTest::mouseClick(header->viewport(), Qt::LeftButton, Qt::NoModifier,
                          QPoint(checkboxX, header->height() / 2));
        auto *fileCheck = qobject_cast<QCheckBox*>(table->cellWidget(1, 0));
        QVERIFY(fileCheck);
        QVERIFY(fileCheck->isChecked());
        QVERIFY(!qobject_cast<QCheckBox*>(table->cellWidget(0, 0)));
    }
void ModelLinkTest::repositoryFilePageOwnsBrowserSelectionAndInvalidatesStaleCache() {
        RepositoryFilePage page;
        RepositoryFileListing listing;
        listing.source = "Hugging Face";
        listing.repository = "owner/model";
        listing.revision = "main";
        listing.files = {RemoteFile{"folder/model.bin", 10}, RemoteFile{"README.md", 5}};
        page.setListing(listing);

        auto *table = page.table();
        QCOMPARE(table->rowCount(), 2);
        QVERIFY(page.directoryCache().contains(QString()));
        QVERIFY(QMetaObject::invokeMethod(table, "cellClicked", Qt::DirectConnection,
                                          Q_ARG(int, 0), Q_ARG(int, 1)));
        QCOMPARE(page.currentDirectory(), QString("folder"));
        QVERIFY(page.directoryCache().contains(QString("folder")));
        auto *check = qobject_cast<QCheckBox*>(table->cellWidget(1, 0));
        QVERIFY(check);
        check->setChecked(true);
        QVERIFY(page.selectedIndexes().contains(0));

        listing.currentDirectory.clear();
        listing.selectedIndexes.clear();
        listing.files = {RemoteFile{"other/new.bin", 20}, RemoteFile{"README.md", 5}};
        page.setListing(listing);
        QVERIFY(!page.directoryCache().contains(QString("folder")));
        QCOMPARE(table->item(0, 1)->text(), QString("other"));
    }
void ModelLinkTest::repositoryFilePageOwnsFileContextActions() {
        RepositoryFilePage page;
        RepositoryFileListing listing;
        listing.source = "Hugging Face";
        listing.repository = "owner/model";
        listing.revision = "main";
        listing.huggingFaceEndpoint = "https://hf-mirror.com";
        listing.files = {RemoteFile{"model.safetensors", 10}};
        page.setListing(listing);
        page.show();
        QCoreApplication::processEvents();

        QSignalSpy downloadSpy(&page, &RepositoryFilePage::downloadRequested);
        const QPoint filePosition = page.table()->visualItemRect(page.table()->item(0, 1)).center();
        QTimer::singleShot(0, &page, [&page] {
            auto *menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            QVERIFY(menu);
            QCOMPARE(menu->actions().size(), 2);
            menu->actions().at(0)->trigger();
            menu->close();
        });
        QVERIFY(QMetaObject::invokeMethod(page.table(), "customContextMenuRequested", Qt::DirectConnection,
                                          Q_ARG(QPoint, filePosition)));
        QCOMPARE(downloadSpy.count(), 1);
        QCOMPARE(page.selectedIndexes(), QSet<int>{0});

        QSignalSpy addressSpy(&page, &RepositoryFilePage::openFileAddressRequested);
        QTimer::singleShot(0, &page, [&page] {
            auto *menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            QVERIFY(menu);
            QCOMPARE(menu->actions().size(), 2);
            menu->actions().at(1)->trigger();
            menu->close();
        });
        QVERIFY(QMetaObject::invokeMethod(page.table(), "customContextMenuRequested", Qt::DirectConnection,
                                          Q_ARG(QPoint, filePosition)));
        QCOMPARE(addressSpy.count(), 1);
        QCOMPARE(qvariant_cast<QUrl>(addressSpy.takeFirst().at(0)),
                 QUrl("https://hf-mirror.com/owner/model/blob/main/model.safetensors"));
    }
void ModelLinkTest::taskTableHasResizableColumnsAndTime() {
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
void ModelLinkTest::modelAndDownloadTablesDoNotEnterEditMode() {
        MainWindow window;
        auto *files = window.findChild<QTableWidget*>("fileTable");
        auto *tasks = window.findChild<QTableWidget*>("taskTable");
        QVERIFY(files && tasks);
        QCOMPARE(files->editTriggers(), QAbstractItemView::NoEditTriggers);
        QCOMPARE(tasks->editTriggers(), QAbstractItemView::NoEditTriggers);
    }
void ModelLinkTest::downloadTaskPageBuildsTheExpectedTaskControls() {
        DownloadTaskPage page;
        QCOMPARE(page.objectName(), QString("downloadTasksPage"));
        QVERIFY(page.table());
        QCOMPARE(page.table()->objectName(), QString("taskTable"));
        QCOMPARE(page.table()->columnCount(), 9);
        QCOMPARE(page.statusFilter()->count(), 7);
        QCOMPARE(page.selectionSummary()->text(), QString("已选 0 项"));
        QCOMPARE(page.pauseSelectedButton()->objectName(), QString("pauseSelectedTasks"));
        QCOMPARE(page.resumeSelectedButton(), page.pauseSelectedButton());
        QCOMPARE(page.removeSelectedButton()->objectName(), QString("removeSelectedTasks"));
        QCOMPARE(page.startAllButton()->objectName(), QString("allStartDownloads"));
        QCOMPARE(page.deleteAllButton()->objectName(), QString("deleteAllTasks"));
        QCOMPARE(page.clearFinishedButton()->objectName(), QString("clearFinishedTasks"));
        QCOMPARE(page.pauseAllButton(), page.startAllButton());
        QCOMPARE(page.cancelAllButton()->objectName(), QString("cancelDownloads"));
    }
void ModelLinkTest::mouseClicksDoNotLeaveFocusFramesOnButtonsOrTables() {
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
void ModelLinkTest::taskColumnWidthsPersistAcrossWindows() {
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
void ModelLinkTest::taskColumnVisibilityAndOrderPersistAcrossWindows() {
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
void ModelLinkTest::taskStatusFilterHidesUnmatchedRowsAndSelectionActionsTrackSelection() {
        MainWindow window;
        auto *table = window.findChild<QTableWidget*>("taskTable");
        auto *filter = window.findChild<QComboBox*>("taskStatusFilter");
        auto *resume = window.findChild<QPushButton*>("pauseSelectedTasks");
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
void ModelLinkTest::statusTextRemainsReadableAfterThemeSwitch() {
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
void ModelLinkTest::progressColumnUsesProgressDelegate() {
        MainWindow window;
        auto *table = window.findChild<QTableWidget*>("taskTable");
        QVERIFY(table);
        QVERIFY(qobject_cast<const QStyledItemDelegate*>(table->itemDelegateForColumn(2)));
    }
void ModelLinkTest::taskRowsSortByFilenameAndKeepJobRowsMapped() {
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
void ModelLinkTest::taskHeaderClickTogglesAscendingAndDescending() {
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
void ModelLinkTest::missingDestinationDirectoryIsCreatedBeforeDownload() {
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
void ModelLinkTest::retryRebuildsProviderDownloadLinksFromSavedTaskIdentity() {
        DownloadJob huggingFace;
        huggingFace.source = "Hugging Face";
        huggingFace.repository = "org/model";
        huggingFace.revision = "main";
        huggingFace.path = "weights/model file.safetensors";
        huggingFace.url = QUrl("https://hf-mirror.com/old/signed/path?token=stale");
        const QUrl refreshedHuggingFace = DownloadLinkRefresher::refresh(huggingFace);
        QCOMPARE(refreshedHuggingFace.host(), QString("hf-mirror.com"));
        QCOMPARE(refreshedHuggingFace.path(), QString("/org/model/resolve/main/weights/model file.safetensors"));
        QCOMPARE(QUrlQuery(refreshedHuggingFace).queryItemValue("download"), QString("true"));

        DownloadJob modelScope;
        modelScope.source = "ModelScope";
        modelScope.repository = "org/model";
        modelScope.revision = "master";
        modelScope.path = "weights/model.safetensors";
        modelScope.url = QUrl("https://old.example/expired");
        QCOMPARE(DownloadLinkRefresher::refresh(modelScope),
                 modelScopeResolveUrl("org/model", "master", "weights/model.safetensors"));

        DownloadJob civitai;
        civitai.source = "Civitai";
        civitai.repository = "1224788/2864868";
        civitai.url = QUrl("https://civitai.com/api/download/models/1?token=stale");
        QCOMPARE(DownloadLinkRefresher::refresh(civitai),
                 QUrl("https://civitai.com/api/download/models/2864868"));

        DownloadJob direct;
        direct.source = "直接链接";
        direct.url = QUrl("https://example.com/file.bin?key=preserve");
        QCOMPARE(DownloadLinkRefresher::refresh(direct), direct.url);
    }
void ModelLinkTest::closingWindowSavesInterruptedStateAndKeepsPartialFile() {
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
void ModelLinkTest::closingWindowPreservesActiveChunkResumeState() {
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
void ModelLinkTest::settingsExposeLogPathAndOpenDirectoryAction() { MainWindow window; QVERIFY(window.findChild<QLabel*>("logFilePath")); QVERIFY(window.findChild<QPushButton*>("openLogDirectory")); }
void ModelLinkTest::editedDownloadDirectoryUpdatesSettingControl() { MainWindow window;auto *directory=window.findChild<QLineEdit*>("downloadDirectory");QVERIFY(directory);QSignalSpy changed(directory,&QLineEdit::textChanged);directory->setText("D:/models/custom");QCOMPARE(changed.count(),1);QCOMPARE(directory->text(),QString("D:/models/custom")); }
void ModelLinkTest::downloadDirectorySettingCanBePersistedAndReloaded() { QTemporaryDir temporary;QVERIFY(temporary.isValid());const QString settingsPath=temporary.filePath("settings.ini");{QSettings settings(settingsPath,QSettings::IniFormat);saveDownloadDirectory(settings," D:/models/custom ");settings.sync();QCOMPARE(settings.status(),QSettings::NoError);}QSettings reloaded(settingsPath,QSettings::IniFormat);QCOMPARE(reloaded.value("downloadDirectory").toString(),QString("D:/models/custom")); }
void ModelLinkTest::emptyDownloadDirectoryDefaultsToWindowsDownloadsFolder() { const QString downloads=QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);const QString expected=downloads.isEmpty()?QDir::home().filePath("Downloads"):QDir::cleanPath(downloads);QCOMPARE(defaultDownloadDirectory(),expected);QCOMPARE(effectiveDownloadDirectory(QString()),expected);QCOMPARE(effectiveDownloadDirectory("  D:/models/custom  "),QString("D:/models/custom"));QCOMPARE(effectiveDownloadDirectory(QDir(QDir::tempPath()).filePath("model_link_test-stale")),expected); }
void ModelLinkTest::staleTemporaryDownloadDirectoryIsCorrectedOnStartup() { const QString stale=QDir(QDir::tempPath()).filePath("model_link_test-stale");QSettings settings("AICraft","Downloader");settings.setValue("downloadDirectory",stale);MainWindow window;auto *directory=window.findChild<QLineEdit*>("downloadDirectory");QVERIFY(directory);QCOMPARE(directory->text(),defaultDownloadDirectory());QCOMPARE(settings.value("downloadDirectory").toString(),defaultDownloadDirectory()); }
void ModelLinkTest::mainWindowRejectsDownloadLargerThanAvailableDiskSpace() {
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
void ModelLinkTest::mainWindowUsesAutomaticHttpRequestLimit() {
        MainWindow window;
        auto *limit = window.findChild<QSpinBox*>("globalRequests");
        QVERIFY(!limit);
        QCOMPARE(window.effectiveRequestLimit(8), 6);
        QCOMPARE(window.effectiveRequestLimit(16), 6);
        QCOMPARE(window.effectiveRequestLimit(4), 2);
    }
void ModelLinkTest::hfSourceAndThemeCanBeChangedBothWays() { MainWindow window; auto *source=window.findChild<QComboBox*>("hfSource"); QVERIFY(source); QCOMPARE(source->count(),2); QCOMPARE(source->itemData(1).toString(),QString("https://hf-mirror.com")); auto *theme=window.findChild<QPushButton*>("themeToggle"); QVERIFY(theme); const QString initial=window.styleSheet(); theme->click(); const QString alternate=window.styleSheet(); QVERIFY(initial!=alternate); theme->click(); QCOMPARE(window.styleSheet(),initial); }
void ModelLinkTest::themePreferenceIsRestoredOnNextWindow() {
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
void ModelLinkTest::mainWindowDoesNotOfferRevisionSelector() { MainWindow window; QVERIFY(!window.findChild<QLineEdit*>("repositoryRevision"));for (auto *label : window.findChildren<QLabel*>()) QVERIFY(label->text() != QString("版本")); }
