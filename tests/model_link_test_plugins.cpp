#include "model_link_test_support.h"
#include <QLayout>

void ModelLinkTest::mainWindowEmptyPluginSearchShowsPrompt() {
    MainWindow window;
    window.pluginSearch_->clear();

    window.searchComfyPlugins();

    QCOMPARE(window.status_->text(), QString("请输入插件名称或关键词。 "));
}

void ModelLinkTest::pluginDependencyCoordinatorPreparesSafePythonPipCommand() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString customNodes = temporary.filePath("custom_nodes");
    const QString plugin = QDir(customNodes).filePath("sample-node");
    QVERIFY(QDir().mkpath(plugin));
    QFile requirements(QDir(plugin).filePath("requirements-extra.txt"));
    QVERIFY(requirements.open(QIODevice::WriteOnly));
    requirements.write("sample-package\n");
    requirements.close();
    const QString python = temporary.filePath("python.exe");
    QFile pythonFile(python);
    QVERIFY(pythonFile.open(QIODevice::WriteOnly));
    pythonFile.write("test stub");
    pythonFile.close();
    ComfyDependencyInstaller installer;

    const auto prepared = ComfyPluginDependencyCoordinator::prepare(
        "sample-node", customNodes, python, &installer);
    QCOMPARE(prepared.status, ComfyPluginDependencyInstall::Status::Ready);
    QCOMPARE(prepared.pythonPath, python);
    QCOMPARE(prepared.arguments.mid(0, 5),
             QStringList({"-m", "pip", "--disable-pip-version-check", "--no-input", "install"}));
    QCOMPARE(prepared.arguments.mid(5), QStringList({"-r", QDir(plugin).filePath("requirements-extra.txt")}));
    QCOMPARE(ComfyPluginDependencyCoordinator::prepare("../escape", customNodes, python, &installer).status,
             ComfyPluginDependencyInstall::Status::InvalidPlugin);
    QCOMPARE(ComfyPluginDependencyCoordinator::prepare("sample-node", customNodes, {}, &installer).status,
             ComfyPluginDependencyInstall::Status::MissingPython);
}

void ModelLinkTest::pluginDependencyCoordinatorBuildsCompletionOutcome() {
    const QString customNodes = "C:/Comfy/custom_nodes";
    const auto success = ComfyPluginDependencyCoordinator::complete(
        "node-a", customNodes, true, false, false, {}, true);
    QCOMPARE(success.pluginPath, QDir(customNodes).filePath("node-a"));
    QVERIFY(success.shouldOfferDirectory);
    QVERIFY(success.statusMessage.contains("完成"));

    const auto failure = ComfyPluginDependencyCoordinator::complete(
        "node-a", customNodes, false, false, false, "pip failed", true);
    QVERIFY(!failure.shouldOfferDirectory);
    QVERIFY(failure.statusMessage.contains("pip failed"));

    const auto canceled = ComfyPluginDependencyCoordinator::complete(
        "node-a", customNodes, false, true, false, {}, false);
    QVERIFY(canceled.statusMessage.contains("取消"));
}

void ModelLinkTest::pluginSearchResultRowsEmitInstallRequest() {
    ComfyPluginPage page;
    QSignalSpy install(&page, &ComfyPluginPage::installRepositoryRequested);
    page.appendSearchResult("owner/node", "plugin description", "https://github.com/owner/node");
    QCOMPARE(page.searchResults()->rowCount(), 1);
    auto *button = qobject_cast<QPushButton*>(page.searchResults()->cellWidget(0, 2));
    QVERIFY(button);
    button->click();
    QCOMPARE(install.size(), 1);
    QCOMPARE(install.at(0).at(0).toString(), QString("https://github.com/owner/node"));
    page.clearSearchResults();
    QCOMPARE(page.searchResults()->rowCount(), 0);
}

void ModelLinkTest::installedPluginRowsRenderAndEmitActionSignals() {
    ComfyPluginPage page;
    QSignalSpy open(&page, &ComfyPluginPage::openPluginDirectory);
    QSignalSpy update(&page, &ComfyPluginPage::updatePluginRequested);
    QSignalSpy dependencies(&page, &ComfyPluginPage::installDependenciesRequested);
    QSignalSpy uninstall(&page, &ComfyPluginPage::uninstallPluginRequested);
    page.setInstalledPlugins({{"node-a", "C:/Comfy/custom_nodes/node-a", "2026-11-30 10:00:00",
                               true, true, false, false},
                              {"node-b", "C:/Comfy/custom_nodes/node-b", "2026-11-29 10:00:00",
                               false, false, false, false}}, 0, Qt::AscendingOrder);
    auto *table = page.installedPlugins();
    QCOMPARE(table->rowCount(), 2);
    QVERIFY(table->cellWidget(1, 2));
    const auto buttons = table->cellWidget(0, 2)->findChildren<QPushButton*>();
    QCOMPARE(buttons.size(), 4);
    QVERIFY(buttons[0]->isEnabled());
    QVERIFY(buttons[1]->isEnabled());
    QVERIFY(buttons[2]->isEnabled());
    buttons[0]->click();
    buttons[1]->click();
    buttons[2]->click();
    buttons[3]->click();
    QCOMPARE(open.size(), 1);
    QCOMPARE(open.at(0).at(0).toString(), QString("C:/Comfy/custom_nodes/node-a"));
    QCOMPARE(update.size(), 1);
    QCOMPARE(dependencies.size(), 1);
    QCOMPARE(uninstall.size(), 1);
    const auto disabledButtons = table->cellWidget(1, 2)->findChildren<QPushButton*>();
    QVERIFY(!disabledButtons[1]->isEnabled());
    QVERIFY(!disabledButtons[2]->isEnabled());
}

void ModelLinkTest::comfyPluginSearchCoordinatorParsesGitHubAndGitLabResults() {
    FakeNetworkAccessManager network;
    network.responses = {
        {200, R"({"items":[{"full_name":"owner/node","html_url":"https://github.com/owner/node","description":"GitHub node","stargazers_count":12}]})"},
        {200, R"([{"path_with_namespace":"group/node","web_url":"https://gitlab.com/group/node","description":"GitLab node"}])"}
    };
    ComfyPluginSearchCoordinator coordinator(&network);
    QSignalSpy found(&coordinator, &ComfyPluginSearchCoordinator::repositoryFound);
    QSignalSpy finished(&coordinator, &ComfyPluginSearchCoordinator::platformFinished);

    coordinator.search("  sampler  ");

    QTRY_COMPARE_WITH_TIMEOUT(found.size(), 2, 3000);
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 2, 3000);
    const auto first = qvariant_cast<ComfyPluginSearchResult>(found.at(0).at(0));
    const auto second = qvariant_cast<ComfyPluginSearchResult>(found.at(1).at(0));
    QCOMPARE(first.platform, QString("GitHub"));
    QCOMPARE(first.name, QString("owner/node"));
    QVERIFY(first.description.contains("★ 12"));
    QCOMPARE(second.platform, QString("GitLab"));
    QCOMPARE(second.name, QString("group/node"));
    QCOMPARE(network.requests.size(), 2);
    QCOMPARE(QUrlQuery(network.requests.at(0).url()).queryItemValue("q"),
             QString("sampler ComfyUI"));
}

void ModelLinkTest::missingComfyUiPathShowsModalBeforeOpeningSettings() {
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
void ModelLinkTest::comfyPluginUtilitiesParseRepositoriesAndGitCloneCommands() {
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
void ModelLinkTest::comfyPluginUtilitiesScopeProxyArgumentsAndFindRequirements() {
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
        QFile cudaRequirements(temporary.filePath("plugin/requirements-cuda12.txt"));
        QVERIFY(cudaRequirements.open(QIODevice::WriteOnly));
        cudaRequirements.close();
        QFile unrelated(temporary.filePath("plugin/not-requirements.txt"));
        QVERIFY(unrelated.open(QIODevice::WriteOnly));
        unrelated.close();
        const QString pluginPath = temporary.filePath("plugin");
        QCOMPARE(ComfyPluginUtils::requirementFiles(pluginPath),
                 QStringList({"requirements-cuda12.txt", "requirements-extra.txt", "requirements.txt"}));
        QVERIFY(ComfyPluginUtils::isGitRepository(pluginPath));
        QVERIFY(!ComfyPluginUtils::isGitRepository(temporary.filePath("missing")));
    }
void ModelLinkTest::comfyPluginPageOffersSearchManualRootAndInstalledList() {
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
        auto *cancelDependencies=window.findChild<QPushButton*>("cancelComfyDependencyInstall");
        auto *dependencyOutput=window.findChild<QPlainTextEdit*>("comfyDependencyOutput");
        QVERIFY(!window.findChild<QWidget*>("comfyPluginInstallProgress"));
        QVERIFY(cancelDependencies&&dependencyOutput);
        QVERIFY(cancelDependencies->isHidden());
        QVERIFY(dependencyOutput->isReadOnly());
        QVERIFY(!dependencyOutput->isHidden());
        auto *pluginPage = window.findChild<ComfyPluginPage*>("comfyPluginPage");
        auto *dependencyPanel = dependencyOutput->parentWidget();
        auto *dependencyTitle = window.findChild<QLabel*>("comfyDependencyOutputTitle");
        QVERIFY(pluginPage && dependencyPanel && dependencyTitle);
        QVERIFY(pluginPage->layout()->indexOf(views) < pluginPage->layout()->indexOf(dependencyPanel));
        QCOMPARE(dependencyOutput->height(), 132);
        pluginPage->showRepositoryInstallResult("ComfyUI-Prompt-Assistant", "仓库安装状态：成功",
                                                "仓库已克隆到 ComfyUI/custom_nodes。");
        pluginPage->beginDependencyInstall("ComfyUI-Prompt-Assistant");
        pluginPage->appendDependencyOutput("ComfyUI-Prompt-Assistant",
            "Requirement already satisfied: httpx in E:/ComfyUI/.venv/Lib/site-packages (0.28.1)\n"
            "Requirement already satisfied: imageio in E:/ComfyUI/.venv/Lib/site-packages (2.38.1)\n"
            "Requirement already satisfied: anyio in E:/ComfyUI/.venv/Lib/site-packages (4.15.0)\n");
        pluginPage->finishDependencyInstall("ComfyUI-Prompt-Assistant", true, false, 0);
        QVERIFY(dependencyOutput->toPlainText().contains("仓库安装状态：成功"));
        QVERIFY(dependencyOutput->toPlainText().contains("依赖安装状态：成功"));
        QVERIFY(dependencyOutput->toPlainText().contains("依赖已就绪"));
        QVERIFY(dependencyOutput->toPlainText().contains("httpx（版本 0.28.1）"));
        QVERIFY(dependencyOutput->toPlainText().contains("imageio（版本 2.38.1）"));
        QVERIFY(!dependencyOutput->toPlainText().contains("Requirement already satisfied"));
        QVERIFY(!dependencyOutput->toPlainText().contains("site-packages"));
        QCOMPARE(dependencyTitle->text(), QString("安装结果 · ComfyUI-Prompt-Assistant"));
        pluginPage->showRepositoryInstallProgress("progress-plugin", 42, "Receiving objects");
        QVERIFY(dependencyOutput->toPlainText().contains("进度：42%"));
        QVERIFY(dependencyOutput->toPlainText().contains("Receiving objects"));
        pluginPage->beginPluginOperation("update-plugin", "更新");
        pluginPage->appendPluginOperationLog("update-plugin", "更新", "Already up to date.\n");
        pluginPage->finishPluginOperation("update-plugin", "更新", "成功", "Git 更新完成。");
        QVERIFY(dependencyOutput->toPlainText().contains("操作：更新"));
        QVERIFY(dependencyOutput->toPlainText().contains("Already up to date."));
        QVERIFY(dependencyOutput->toPlainText().contains("状态：成功"));
        pluginPage->beginPluginOperation("uninstall-plugin", "卸载");
        pluginPage->finishPluginOperation("uninstall-plugin", "卸载", "成功", "已删除插件目录。");
        QVERIFY(dependencyOutput->toPlainText().contains("操作：卸载"));
        QVERIFY(dependencyOutput->toPlainText().contains("已删除插件目录"));
        pluginPage->showRepositoryInstallResult("existing-plugin", "仓库状态：已存在",
                                                "未重复安装，现有仓库目录仍保留。");
        QVERIFY(dependencyOutput->toPlainText().contains("仓库状态：已存在"));
        QVERIFY(dependencyOutput->toPlainText().contains("未重复安装"));
        pluginPage->showRepositoryInstallResult("failed-plugin", "仓库安装状态：失败",
                                                "请确认仓库公开且网络可访问。");
        QVERIFY(dependencyOutput->toPlainText().contains("仓库安装状态：失败"));
        QVERIFY(dependencyOutput->toPlainText().contains("网络可访问"));
        pluginPage->showInstallNotice("no-deps-plugin", "依赖安装状态：无需安装",
                                      "仓库没有 requirements.txt 或 requirements*.txt。");
        QVERIFY(dependencyOutput->toPlainText().contains("依赖安装状态：无需安装"));
        pluginPage->beginDependencyInstall("broken-plugin");
        pluginPage->finishDependencyInstall("broken-plugin", false, false, 0,
                                            "无法连接 Python 包源。");
        QVERIFY(dependencyOutput->toPlainText().contains("依赖安装状态：失败"));
        QVERIFY(dependencyOutput->toPlainText().contains("无法连接 Python 包源"));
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
        window.navigationSidebar_->findChildren<QPushButton *>("nav").value(2)->click();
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
void ModelLinkTest::comfyDependencyFailureMessagesIdentifyCommonCauses() {
        QVERIFY(ComfyDependencyInstaller::classifyFailure("ModuleNotFoundError: No module named pip").contains("未安装 pip"));
        QVERIFY(ComfyDependencyInstaller::classifyFailure("ERROR: No matching distribution found for sample").contains("Python 不兼容"));
        QVERIFY(ComfyDependencyInstaller::classifyFailure("HTTPSConnectionPool: ReadTimeout").contains("检查网络、代理"));
        QVERIFY(ComfyDependencyInstaller::classifyFailure("PermissionError: [WinError 5]").contains("权限不足"));
        QVERIFY(ComfyDependencyInstaller::classifyFailure("Failed building wheel for sample").contains("本地构建"));
    }
void ModelLinkTest::comfyDependencyInstallCanBeCanceled() {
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
void ModelLinkTest::installedComfyPluginsLoadWhenTabOpensAndUseReadableRows() {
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
        auto *pluginPage=window.findChild<ComfyPluginPage*>("comfyPluginPage");
        auto *dependencyOutput=window.findChild<QPlainTextEdit*>("comfyDependencyOutput");
        QVERIFY(pluginPage&&dependencyOutput);
        pluginPage->beginDependencyInstall("example");
        QVERIFY(dependencyOutput->toPlainText().contains("依赖安装状态：进行中"));
        window.refreshComfyPlugins();
        auto *installingActions=installed->cellWidget(2,2);
        QVERIFY(installingActions);
        QPushButton *installingButton=nullptr;
        for(auto *button:installingActions->findChildren<QPushButton*>())if(button->text()=="依赖")installingButton=button;
        QVERIFY(installingButton);
        QCOMPARE(installingButton->text(),QString("依赖"));
        QVERIFY(!installingButton->isEnabled());
        QVERIFY(!installingButton->isHidden());
        QVERIFY(!dependencyOutput->toPlainText().isEmpty());
        window.dependencyInstaller_->cancelAll();
        QTRY_VERIFY_WITH_TIMEOUT(!window.dependencyInstaller_->isRunning("example"),5000);
    }
void ModelLinkTest::comfyPluginInstallRejectsUnsupportedOrUnsafeRepositoryUrls() {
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
void ModelLinkTest::comfyPluginAutoDependenciesRequirePythonBeforeCloning() {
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
