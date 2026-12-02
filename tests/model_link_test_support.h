#include <QtTest>
#include "../src/repository/model_link.h"
#include "../src/repository/hf_tree.h"
#include "../src/ui/mainwindow.h"
#include "../src/repository/modelscope_tree.h"
#include "../src/repository/civitai.h"
#include "../src/common/network_error.h"
#include "../src/common/network_request.h"
#include "../src/download/download_resource_policy.h"
#include "../src/download/range_downloader.h"
#include "../src/common/app_settings.h"
#include "../src/common/app_log.h"
#include "../src/common/file_integrity.h"
#include "../src/common/file_io.h"
#include "../src/download/sparse_file.h"
#include "../src/comfyui/comfy_dependency_installer.h"
#include "../src/comfyui/comfy_plugin_utils.h"
#include "../src/comfyui/comfy_plugin_search_coordinator.h"
#include "../src/comfyui/comfy_plugin_page.h"
#include "../src/comfyui/comfy_plugin_dependency_coordinator.h"
#include "../src/ui/download_task_page.h"
#include "../src/ui/download_task_widgets.h"
#include "../src/download/download_task_history.h"
#include "../src/download/download_task_controller.h"
#include "../src/download/download_response.h"
#include "../src/download/download_file_writer.h"
#include "../src/repository/repository_resolver.h"
#include "../src/download/download_transfer_session.h"
#include "../src/download/download_completion_processor.h"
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
    void largeRangeTemporaryFilesUseSparseAllocation();
    void downloadWritebackBatchBoundsBufferedData();
    void largeDownloadRangesAreScheduledAsSmallerSegments();
    void diskSpaceCheckAccountsForResumeProgress();
    void downloadSpeedSmoothingReducesJitterAndClearsStalls();
    void initTestCase();
    void cleanup();
    void largeRangeTaskDoesNotPreallocateFileOnUiThread();
    void rangeDownloaderCanShutdownWithoutBlockingUi();
    void repositoryName();
    void recognizesPlatforms();
    void identifiesCivitaiAuthenticationFailures();
    void automaticRetryPolicyIsBoundedAndSkipsPermanentErrors();
    void modelScopeTreeRetriesTransientErrorsOnly();
    void appLogAppendsTimestampedSingleLineEntries();
    void recognizesGenericDirectFileUrl();
    void recognizesModelScopeRepositoryPage();
    void recognizesModelScopeSummaryPage();
    void recognizesModelScopeTreeRevision();
    void recognizesSingleModelScopeFileView();
    void rejectsUnsafeModelScopeFileViewPath();
    void recognizesHuggingFaceRepositoryPage();
    void preservesHuggingFaceTreeRevision();
    void recognizesHuggingFaceRepositoryRootPage();
    void repositoryPlatformCanBeSelectedWithoutChangingFilePageSource();
    void automaticModelScopeFallbackUsesHuggingFaceDefaultRevision();
    void recognizesSingleHuggingFaceBlobFile();
    void recognizesCivitaiModelAndVersionPages();
    void recognizesCivitaiRedModelVersionPage();
    void recognizesCivitaiApiDownloadUrl();
    void extractsSafeCivitaiDownloadFileName();
    void rejectsEmpty();
    void parsesTreeFilesAndFiltersDirectories();
    void normalizesHuggingFaceFilePathSeparators();
    void parsesHuggingFaceTreeFieldsWithAlternateCasing();
    void parsesAndNormalizesHuggingFaceSha256();
    void hashesFileContentsIncrementally();
    void detectsIncompleteAndFailedFileWrites();
    void replacesDestinationWithoutLosingExistingFileOnFailure();
    void rejectsHtmlPayloadEvenWhenMimeTypeIsUnavailable();
    void parsesLargeHuggingFacePageWithoutInvalidatingEntries();
    void parsesNextPageLink();
    void rejectsHuggingFaceErrorPayload();
    void parsesModelScopeTreePayload();
    void splitsModelScopeTreeAtEntryLimit();
    void describesManualDownloadsFromPartialModelScopeLists();
    void reportsModelScopeDirectoryWalkProgress();
    void scopesModelScopeFileMetadataToParentDirectory();
    void explainsModelScopeListingHttpFailures();
    void encodesModelScopeResolvePathSegments();
    void parsesNestedModelScopeFileListWithoutStackInvalidation();
    void parsesEmptyModelScopeListing();
    void rejectsFailedModelScopeResponseWithEmptyFiles();
    void findsSizeForSpecificModelScopeFile();
    void retainsModelScopeHashWhenSizeIsUnknown();
    void formatsFileSizesInMegabytesAndGigabytes();
    void comparesWindowsDownloadPathsCaseInsensitively();
    void rowIndexedDownloadStateFollowsTasksAfterRemoval();
    void formatsTransferredAndExpectedBytes();
    void formatsDownloadSpeedWithAutomaticUnits();
    void extractsFileTypeFromRelativePath();
    void targetPathPreviewPreservesRepositoryFolders();
    void deletingModelFilesPrunesOnlyEmptyDirectoriesInsideDownloadRoot();
    void rejectsUnsafeRelativePathsWhenBuildingTargets();
    void summarizesSelectedFilesWithoutPretendingUnknownSizesAreExact();
    void rejectsUnsafeModelScopePathsAndErrorPayloads();
    void rejectsUnsafeModelScopeDirectoryRoots();
    void normalizesModelScopeFilePathSeparators();
    void parsesCivitaiModelVersionsAndFiles();
    void readsCivitaiModelNameFromModelAndVersionResponses();
    void civitaiParserDropsUnsafeFilePaths();
    void rejectsUnsafeTreePaths();
    void huggingFaceResolveUrlsEncodeEachPathSegment();
    void requestsDisableHttp2AndFollowSafeRedirects();
    void authenticatedRedirectRulesRejectUnsafeTargets();
    void downloadRedirectsAreLimitedToFiveSafeHops();
    void authenticatedCredentialsAreBoundToProviderHosts();
    void huggingFacePaginationMustRemainOnConfiguredHttpsOrigin();
    void incompleteHuggingFaceListingStatusExplainsPartialSelection();
    void downloadRequestsUseInactivityTimeout();
    void modelScopeTokensBecomeSafeSessionCookies();
    void modelScopeCookieJarScopesTokensToModelScopeHttps();
    void modelScopeCookieJarClearsSessionToken();
    void modelScopeTokenRemainsSessionOnly();
    void networkErrorsIdentifyTheFailingEndpoint();
    void saveAsNameCannotEscapeDirectory();
    void rangeDownloaderFetchesAndAssemblesVerifiedChunks();
    void rangeDownloaderAddsOneThreadEveryThreeSeconds();
    void rangeDownloaderStartsAtSavedHostRequestLimit();
    void rangeDownloaderThrottlesProgressNotificationsDuringTransfer();
    void rangeDownloaderEmitsCanceledAfterActiveChunksAbort();
    void rangeDownloaderFallsBackWhenServerLaterIgnoresRange();
    void rangeDownloaderFallsBackWithoutStrongRemoteIdentity();
    void rangeDownloaderFallsBackPromptlyWhenChunkResponseStalls();
    void rangeDownloaderRejectsJsonResponseBeforeCreatingChunks();
    void rangeDownloaderFollowsRedirectsForProbeAndChunks();
    void rangeDownloaderResumesOnlyMissingVerifiedChunk();
    void rangeDownloaderPersistsInFlightChunkOnWorkerDestruction();
    void rangeDownloaderPausePreventsChunkSchedulingUntilResumed();
    void rangeDownloaderPausesAnActiveChunkWithoutWritingBufferedBytes();
    void cancelRemovesPartialFileAfterWriterFinishes();
    void throttledRangeDownloadKeepsProgressLiveAcrossPause();
    void loopbackLargeRangeDownloadExercisesDiskWritebackBatches();
    void rangeDownloaderRetriesOnlyTheInterruptedChunk();
    void rangeDownloaderRetriesThroughProxyAfterProxySwitch();
    void rangeDownloaderBacksOffAfterRateLimitResponse();
    void rangeDownloaderRejectsBodyLargerThanRequestedRange();
    void rangeDownloaderRestartsChunksWhenRemoteEtagChanges();
    void rangeDownloaderDoesNotReuseChunksForDifferentUrlWithSameEtag();
    void mainWindowUsesParallelRangesForConfiguredLargeFiles();
    void multipleChunkedFilesStayWithinGlobalRequestLimit();
    void failedChunkedTaskDoesNotBlockNextQueuedDownload();
    void mainWindowClosesCleanly();
    void mainWindowUsesBundledAijiIcon();
    void skippingExistingFileDoesNotCountAsQueued();
    void cancelStopsOnlyActiveDownloadAndRemovesPartialFile();
    void cancelPreventsScheduledAutomaticRetry();
    void pauseStopsWritesAndResumeCompletesFile();
    void resumesPartialFileOnlyWithMatchingEtagAndRange();
    void serverIgnoringRangeRestartsFromZeroWithoutAppending();
    void mismatchedContentRangeIsRejectedAndTemporaryFileRemoved();
    void completedDownloadShowsFilenameInStatus();
    void duplicateActiveDestinationIsNotQueuedAgain();
    void retrySkipsDuplicateFailedDestinations();
    void cancelAllMarksHashVerificationForDiscard();
    void verifiesDownloadedHashBeforePlacingFile();
    void mainWindowHasSeparatedNavigationPages();
    void missingComfyUiPathShowsModalBeforeOpeningSettings();
    void taskActionsAreAboveTheTableAndIncludeGlobalStartAndDelete();
    void downloadWithoutSelectionStaysOnParsePageAndExplainsWhy();
    void selectedFileDownloadButtonCreatesAndShowsTask();
    void settingsAreGroupedAndTransferControlsShareRows();
    void settingsFieldsAndThemeActionRemainVisible();
    void gitProxySettingAppliesOnlyToAppGitArguments();
    void comfyPluginUtilitiesParseRepositoriesAndGitCloneCommands();
    void comfyPluginUtilitiesScopeProxyArgumentsAndFindRequirements();
    void darkThemeSettingsDescriptionsUseReadableContrast();
    void modelScopeSelectAllControlTracksListingCompleteness();
    void selectAllIncludesFilesHiddenBySearchFilter();
    void mainWindowShowsSelectionSummary();
    void fileTableUsesExplorerDetailsColumns();
    void repositoryPlatformDefaultsToAutoDetect();
    void clickingFileSelectionCellThenDownloadQueuesIt();
    void repositoryFilesAreBrowsedInFolders();
    void modelAnalysisToolbarIsAboveFilesAndDownloadAction();
    void clickingModelFileRowTogglesWholeRowSelection();
    void modelFileHoverCoversCheckboxAndAllColumns();
    void modelFileTypeColumnCannotExceedAvailableTableWidth();
    void folderNavigationUsesCachedListingsAndHeaderSelectsVisibleFiles();
    void repositoryFilePageOwnsBrowserSelectionAndInvalidatesStaleCache();
    void modelAnalysisShowsHelpfulEmptyAndNoMatchStates();
    void taskTableHasResizableColumnsAndTime();
    void modelAndDownloadTablesDoNotEnterEditMode();
    void downloadTaskPageBuildsTheExpectedTaskControls();
    void downloadTaskHistoryStoresSafeJobsAndRestoresInterruptedState();
    void repositoryResolverLoadsHuggingFacePagesThroughItsInterface();
    void repositoryResolverLoadsCivitaiModelAndVersions();
    void repositoryResolverFallsBackFromModelScopeNotFoundToHuggingFace();
    void downloadTransferSessionWritesAndReportsCompletion();
    void downloadTransferSessionResumesFromSavedEtag();
    void downloadTransferSessionPausePreservesPartialFile();
    void downloadTransferSessionRetriesAfterConnectionDrop();
    void downloadTransferSessionReportsRedirectForCaller();
    void downloadTransferSessionCancelRemovesTemporaryState();
    void singleConnectionResponseClassification();
    void downloadFileWriterTracksOnlySuccessfulWrites();
    void downloadTaskControllerOwnsQueueAndPauseOverrides();
    void downloadTaskControllerSchedulesBoundedRetries();
    void mouseClicksDoNotLeaveFocusFramesOnButtonsOrTables();
    void taskColumnWidthsPersistAcrossWindows();
    void taskColumnVisibilityAndOrderPersistAcrossWindows();
    void taskStatusFilterHidesUnmatchedRowsAndSelectionActionsTrackSelection();
    void statusTextRemainsReadableAfterThemeSwitch();
    void singleConnectionFallbackStatusUsesReadableColors();
    void progressColumnUsesProgressDelegate();
    void concurrentTaskProgressRefreshesAreBatched();
    void downloadRequestAndRefreshBudgetsAdaptToSystemLoad();
    void hostConcurrencyProfilePersistsRateLimitsAndRecoversGradually();
    void downloadResourcePolicyScalesWithHardwareAndFileSize();
    void hostAndDiskPoliciesAdaptFromMeasurements();
    void taskRowsSortByFilenameAndKeepJobRowsMapped();
    void taskHeaderClickTogglesAscendingAndDescending();
    void draggingAcrossTaskRowsSelectsMultipleFiles();
    void savedDownloadTasksAreRestoredAsInterruptedWithoutAutoResume();
    void missingDestinationDirectoryIsCreatedBeforeDownload();
    void clearFinishedTasksKeepsFailedRowsForReview();
    void selectedFinishedTaskRecordCanBeDeleted();
    void deletingTaskCanAlsoRemoveItsLocalFile();
    void activeDownloadTaskCanBeStoppedAndDeleted();
    void deleteAllTasksRemovesRecordsAndPartialFilesOnly();
    void taskContextMenuShowsActionsForFailedTask();
    void multiSelectedTaskContextMenuOffersBulkActionsAndRetriesEverySelectedTask();
    void singleDownloadCanBePausedAndContinued();
    void pausingOneOfThreeTasksStartsTheNextQueuedTask();
    void deletingPausedTaskAsksAndCleansPartialDownload();
    void selectedInterruptedTaskCanBeContinued();
    void canceledDownloadCanBeQueuedAgain();
    void startAllDownloadsStartsPausedAndCanceledTasks();
    void retryRebuildsProviderDownloadLinksFromSavedTaskIdentity();
    void canceledRepositoryTaskRequeuesWithFreshDownloadUrlAfterPartialFileIsGone();
    void interruptedTaskCanBeRetriedAfterRestart();
    void retryAfterRestartResumesSavedPartialRange();
    void downloadProgressIsPeriodicallySavedToTaskHistory();
    void closingWindowSavesInterruptedStateAndKeepsPartialFile();
    void closingWindowPreservesActiveChunkResumeState();
    void repositoryPlatformSelectorOffersAutoHuggingFaceAndModelScope();
    void branchRevisionInputIsRemovedAndDefaultsByPlatform();
    void systemProxyIsUsedWithoutManualProxyControls();
    void settingsExposeLogPathAndOpenDirectoryAction();
    void editedDownloadDirectoryUpdatesSettingControl();
    void downloadDirectorySettingCanBePersistedAndReloaded();
    void emptyDownloadDirectoryDefaultsToWindowsDownloadsFolder();
    void staleTemporaryDownloadDirectoryIsCorrectedOnStartup();
    void diskSpacePreflightComparesKnownBytesAndAllowsUnknownTotals();
    void mainWindowRejectsDownloadLargerThanAvailableDiskSpace();
    void resumingGlobalDownloadsStartsQueuedWork();
    void downloadControlsExplainSelectedAndGlobalActions();
    void taskHistoryPersistsUrlsWithoutCredentialsOnly();
    void taskSourceLabelIdentifiesSelectedHuggingFaceEndpoint();
    void mainWindowUsesAutomaticHttpRequestLimit();
    void resolvingNewInputResetsStaleCivitaiVersionFilter();
    void hfSourceAndThemeCanBeChangedBothWays();
    void themePreferenceIsRestoredOnNextWindow();
    void mainWindowDoesNotOfferRevisionSelector();
    void comfyPluginPageOffersSearchManualRootAndInstalledList();
    void comfyDependencyFailureMessagesIdentifyCommonCauses();
    void comfyDependencyInstallCanBeCanceled();
    void installedComfyPluginsLoadWhenTabOpensAndUseReadableRows();
    void comfyPluginInstallRejectsUnsupportedOrUnsafeRepositoryUrls();
    void comfyPluginAutoDependenciesRequirePythonBeforeCloning();
    void comfyPluginSearchCoordinatorParsesGitHubAndGitLabResults();
    void installedPluginRowsRenderAndEmitActionSignals();
    void pluginSearchResultRowsEmitInstallRequest();
    void pluginDependencyCoordinatorPreparesSafePythonPipCommand();
    void pluginDependencyCoordinatorBuildsCompletionOutcome();
    void downloadTaskPageEmitsActionRequests();
    void downloadTaskControllerCalculatesSelectedActionAvailability();
    void downloadTaskControllerPlansSelectedTaskRemoval();
    void downloadTaskControllerFindsRestartableTaskRows();
    void downloadTaskControllerSummarizesStartAllResults();
    void downloadTaskControllerRemapsJobsAfterTaskRemoval();
    void downloadTaskControllerPlansClearFinishedTasks();
    void downloadCompletionProcessorRequeuesSafeRedirectAndRewindsPartial();
    void downloadCompletionProcessorRetriesTransientFailureAndPreservesResumeState();
    void downloadCompletionProcessorCleansPartialAfterWriteFailure();
    void downloadCompletionProcessorCleansInvalidRangeFiles();
};
