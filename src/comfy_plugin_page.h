#pragma once

#include <QWidget>

class QLineEdit;
class QPushButton;
class QProgressBar;
class QPlainTextEdit;
class QStackedWidget;
class QTabBar;
class QTableWidget;

class ComfyPluginPage final : public QWidget {
public:
    explicit ComfyPluginPage(QWidget *parent = nullptr);

    QLineEdit *searchInput() const { return searchInput_; }
    QPushButton *searchButton() const { return searchButton_; }
    QTableWidget *searchResults() const { return searchResults_; }
    QTableWidget *installedPlugins() const { return installedPlugins_; }
    QStackedWidget *views() const { return views_; }
    QTabBar *tabs() const { return tabs_; }
    QProgressBar *installProgress() const { return installProgress_; }
    QPushButton *cancelDependenciesButton() const { return cancelDependenciesButton_; }
    QPlainTextEdit *dependencyOutput() const { return dependencyOutput_; }

private:
    QLineEdit *searchInput_ = nullptr;
    QPushButton *searchButton_ = nullptr;
    QTableWidget *searchResults_ = nullptr;
    QTableWidget *installedPlugins_ = nullptr;
    QStackedWidget *views_ = nullptr;
    QTabBar *tabs_ = nullptr;
    QProgressBar *installProgress_ = nullptr;
    QPushButton *cancelDependenciesButton_ = nullptr;
    QPlainTextEdit *dependencyOutput_ = nullptr;
};
