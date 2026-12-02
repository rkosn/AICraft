#pragma once

#include <QWidget>
#include <QVector>
#include <QHash>
#include <QString>

struct InstalledComfyPlugin {
    QString name;
    QString path;
    QString modified;
    bool hasRequirements = false;
    bool isGitRepository = false;
    bool updating = false;
    bool installingDependencies = false;
};

class QLineEdit;
class QPushButton;
class QPlainTextEdit;
class QLabel;
class QStackedWidget;
class QTabBar;
class QTableWidget;

class ComfyPluginPage final : public QWidget {
    Q_OBJECT
public:
    explicit ComfyPluginPage(QWidget *parent = nullptr);

    QLineEdit *searchInput() const { return searchInput_; }
    QPushButton *searchButton() const { return searchButton_; }
    QTableWidget *searchResults() const { return searchResults_; }
    QTableWidget *installedPlugins() const { return installedPlugins_; }
    QStackedWidget *views() const { return views_; }
    QTabBar *tabs() const { return tabs_; }
    QPushButton *cancelDependenciesButton() const { return cancelDependenciesButton_; }
    QPlainTextEdit *dependencyOutput() const { return dependencyOutput_; }
    void setInstalledPlugins(const QVector<InstalledComfyPlugin> &plugins,
                             int sortColumn, Qt::SortOrder sortOrder);
    void clearSearchResults();
    void appendSearchResult(const QString &name, const QString &description, const QString &url);
    void beginDependencyInstall(const QString &name);
    void showRepositoryInstallProgress(const QString &name, int percent,
                                       const QString &message);
    void showRepositoryInstallResult(const QString &name, const QString &status,
                                     const QString &details = {});
    void showInstallNotice(const QString &name, const QString &status,
                           const QString &details = {});
    void beginPluginOperation(const QString &name, const QString &operation);
    void appendPluginOperationLog(const QString &name, const QString &operation,
                                  const QString &text);
    void finishPluginOperation(const QString &name, const QString &operation,
                               const QString &status, const QString &details = {});
    void cancelDependencyInstall();
    void appendDependencyOutput(const QString &name, const QString &text);
    void finishDependencyInstall(const QString &name, bool success, bool canceled,
                                 int activeCount, const QString &failureSummary = {});

signals:
    void openPluginDirectory(const QString &path);
    void updatePluginRequested(const QString &name);
    void installDependenciesRequested(const QString &name);
    void uninstallPluginRequested(const QString &name);
    void installRepositoryRequested(const QString &url);

private:
    QLineEdit *searchInput_ = nullptr;
    QPushButton *searchButton_ = nullptr;
    QTableWidget *searchResults_ = nullptr;
    QTableWidget *installedPlugins_ = nullptr;
    QStackedWidget *views_ = nullptr;
    QTabBar *tabs_ = nullptr;
    QPushButton *cancelDependenciesButton_ = nullptr;
    QPlainTextEdit *dependencyOutput_ = nullptr;
    QLabel *dependencyOutputTitle_ = nullptr;
    QHash<QString, QString> dependencyOutputByPlugin_;
    QHash<QString, QString> repositoryResultByPlugin_;
    QHash<QString, QString> pluginOperationLogs_;
};
