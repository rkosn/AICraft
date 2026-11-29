#pragma once
#include <QMainWindow>
#include <QString>
#include <QVector>
#include <QUrl>
#include <QQueue>
#include <QHash>
#include <QSet>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QTableWidget>
#include <QTimer>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include "download_job.h"
#include "download_task_controller.h"
#include "download_transfer_session.h"
class QLineEdit; class QLabel; class QTableWidget; class QNetworkAccessManager; class QCheckBox; class QNetworkReply;
class QLineEdit; class QLabel; class QTableWidget; class QNetworkAccessManager; class QCheckBox; class QNetworkReply;
class QSpinBox; class QStackedWidget; class QPushButton; class QComboBox;
class QTimer;
class QTabBar;
class QProgressBar;
class QPlainTextEdit;
class ComfyDependencyInstaller;
#include "hf_tree.h"
#include "range_transfer_session.h"
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow();
    ~MainWindow() override {
        shuttingDown_ = true;
        if (historySaveTimer_) historySaveTimer_->stop();
        if (columnWidthSaveTimer_) columnWidthSaveTimer_->stop();
        if (taskUiRefreshTimer_) taskUiRefreshTimer_->stop();

        // Prevent queued network/downloader callbacks from touching the UI while it is being destroyed.
        if (network_) disconnect(network_, nullptr, this, nullptr);
        for (auto *session : singleTransferSessions_)
            if (session) disconnect(session, nullptr, this, nullptr);
        for (auto *worker : rangeDownloads_.values())
            if (worker) disconnect(worker, nullptr, this, nullptr);

        saveTaskTableColumnWidths();
        if (tasks_) for (int row = 0; row < tasks_->rowCount(); ++row) {
            auto *stateItem = tasks_->item(row, 3);
            if (!stateItem) continue;
            const QString state = stateItem->text();
            if (state == "下载中" || state == "校验中" || state == "取消中" || state == "已暂停" || state == "排队中" ||
                state.startsWith("等待自动重试")) {
                const auto job = downloadJobs_.value(row);
                if (!job.destination.isEmpty()) {
                    const qint64 partialBytes = rangeDownloads_.contains(row)
                        ? rangeDownloads_.value(row)->receivedBytes()
                        : QFileInfo(job.destination + ".part").size();
                    if (auto *item = tasks_->item(row, 2)) item->setText("中断");
                    if (auto *item = tasks_->item(row, 5)) item->setText(formatTransferProgress(partialBytes, job.size));
                }
                stateItem->setText("上次运行中断（未自动恢复）");
            }
        }
        persistTaskHistory();
        const auto workers = rangeDownloads_.values();
        for (auto *worker : workers) {
            if (!worker) continue;
            worker->shutdown();
        }
        if (network_) {
            for (auto *reply : network_->findChildren<QNetworkReply*>()) {
                disconnect(reply, nullptr, this, nullptr);
                reply->abort();
            }
        }
    }
private slots:
    void resolve();
    void download();
    void resumeSelectedTasks();
    void pauseSelectedTasks();
    void removeSelectedTasks();
    void startAllDownloads();
    void deleteAllTasks();
    void pauseTask(int row);
    void continueTask(int row);
    void openTaskLocation(int row);
    void showTaskContextMenu(const QPoint &position);
    void showTaskHeaderContextMenu(const QPoint &position);
    void showModelFileContextMenu(const QPoint &position);
    void filterFiles(const QString &text);
    void startQueuedDownloads();
    void setModelScopeSelectAllEnabled(bool enabled);
    void applyModelScopeToken();
    void searchComfyPlugins();
    void refreshComfyPlugins();
    void installComfyPlugin(const QString &repositoryUrl);
    void uninstallComfyPlugin(const QString &name);
    void updateComfyPlugin(const QString &name);
    void installComfyPluginDependencies(const QString &name);
    void cancelComfyPluginDependencies();
    void showInstalledPluginDialog(const QString &name, const QString &path);
    void promptForComfyPythonPath();
    QStringList gitArguments(const QStringList &arguments) const;
private:
    friend class ModelLinkTest;
    struct TaskProgressUpdate {
        qint64 received = 0;
        qint64 total = -1;
        double networkBytesPerSecond = 0.0;
        double diskBytesPerSecond = 0.0;
    };
    void showRepositoryFiles(const QByteArray &data);
    void fetchTreePage(const QUrl &url, int retryAttempt = 0);
    void finishHuggingFaceTree(bool complete, const QString &failure = {});
    void fetchModelScopeTree(const QString &root, bool recursive, int retryCount = 0);
    void finishModelScopeTree(const QString &failure = {});
    void applyTheme();
    void showComfyDependencyOutput(const QString &name, const QString &text);
    void finishComfyDependencyUi(const QString &name, bool success, bool canceled,
                                 bool failedToStart, const QString &failureSummary);
    void saveTaskTableColumnWidths() const;
    bool sortTasksByColumn(int column, Qt::SortOrder order);
    QUrl refreshedTaskDownloadUrl(const DownloadJob &job) const;
    void updateTaskFilter();
    void queueTaskProgress(int row, qint64 received, qint64 total,
                           double networkBytesPerSecond, double diskBytesPerSecond = 0.0);
    void flushTaskProgress();
    int effectiveRequestLimit(int logicalThreadCount) const;
    int effectiveRangeThreadCount(int logicalThreadCount, qint64 fileSize) const;
    int savedHostRangeThreadLimit(const QString &host, int calculatedLimit, bool *known = nullptr) const;
    void saveHostRangeProfile(const QString &host, int requestLimit, double networkBytesPerSecond,
                              bool rateLimited);
    int activeNetworkRequestCount() const;
    int taskProgressRefreshInterval(int activeRequests, int requestBudget) const;
    void updateTaskSelectionActions();
    void updateSelectionSummary();
    void restoreTaskHistory();
    void persistTaskHistory() const;
    void startRangeDownload(const DownloadJob &job);
    void handleSingleTransferCompleted(DownloadTransferSession *session,
                                       const DownloadTransferResult &result);
    void verifyAndPlaceFile(const DownloadJob &job, const QString &temp,
                            const QStringList &metadataFiles);
    bool writeReplyData(QNetworkReply *reply);
    QLineEdit *input_, *folder_, *search_, *token_, *modelScopeToken_, *civitaiKey_;
    QLineEdit *comfyRoot_ = nullptr, *comfyPython_ = nullptr, *pluginSearch_ = nullptr;
    QLineEdit *gitProxyUrl_ = nullptr;
    QCheckBox *gitProxyEnabled_ = nullptr;
    QComboBox *endpoint_, *repositoryPlatform_, *civitaiVersion_, *taskFilter_;
    QLabel *status_, *selectionSummary_, *taskSelectionSummary_;
    QLabel *repositoryFolderPath_ = nullptr;
    QTableWidget *tasks_, *files_;
    QTableWidget *pluginResults_ = nullptr, *installedPlugins_ = nullptr;
    QStackedWidget *comfyPluginViews_ = nullptr;
    QTabBar *comfyPluginTabs_ = nullptr;
    QProgressBar *pluginInstallProgress_ = nullptr;
    QPushButton *cancelPluginDependenciesButton_ = nullptr;
    QPlainTextEdit *pluginDependencyOutput_ = nullptr;
    ComfyDependencyInstaller *dependencyInstaller_ = nullptr;
    QNetworkAccessManager *network_;
    QStackedWidget *pages_;
    QVector<QPushButton*> navButtons_;
    QSpinBox *concurrency_;
    QSpinBox *chunkThreads_;
    QTimer *historySaveTimer_ = nullptr;
    QTimer *columnWidthSaveTimer_ = nullptr;
    QTimer *taskUiRefreshTimer_ = nullptr;
    QHash<int, TaskProgressUpdate> pendingTaskProgress_;
    QSet<QString> updatingComfyPlugins_;
    QSet<QString> openInstallDialogAfterDependencies_;
    int comfyPluginSortColumn_ = 0;
    Qt::SortOrder comfyPluginSortOrder_ = Qt::AscendingOrder;
    DownloadTaskController taskController_;
    QHash<int, DownloadJob> downloadJobs_;
    QHash<int, RangeTransferSession*> rangeDownloads_;
    QSet<int> rangeDisabledRows_;
    QSet<int> selectedRemoteFileIndexes_;
    QSet<int> canceledVerificationRows_;
    QHash<QNetworkReply*, QFile*> activeFiles_;
    QHash<int, DownloadTransferSession*> singleTransferSessions_;
    bool shuttingDown_ = false;
    QSet<QNetworkReply*> canceledDownloadReplies_;
    QSet<QNetworkReply*> invalidRangeReplies_;
    QSet<QNetworkReply*> writeFailedReplies_;
    bool darkTheme_ = false;
    int lastSortedTaskColumn_ = -1;
    Qt::SortOrder lastTaskSortOrder_ = Qt::DescendingOrder;
    QVector<RemoteFile> remoteFiles_;
    QHash<QString, RemoteFile> modelScopeFiles_;
    QQueue<QString> pendingModelScopeRoots_;
    QSet<QString> visitedModelScopeRoots_;
    int modelScopeTreeRequests_ = 0;
    bool modelScopeListingIncomplete_ = false;
    bool modelScopeListingComplete_ = false;
    bool huggingFaceListingComplete_ = false;
    bool explicitRepositoryRevision_ = false;
    int loadedPages_ = 0;
    quint64 resolveGeneration_ = 0;
    QSet<QString> visitedHfPages_;
    QString repository_, source_, revisionValue_ = "main";
    QString currentRepositoryDirectory_;
    QHash<QString, QPair<QStringList, QVector<int>>> repositoryDirectoryCache_;
    int repositoryDirectoryCacheFileCount_ = -1;
};

