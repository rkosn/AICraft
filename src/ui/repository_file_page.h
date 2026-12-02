#pragma once

#include "hf_tree.h"

#include <QHash>
#include <QSet>
#include <QWidget>
#include <QUrl>

class QLabel;
class QLineEdit;
class QComboBox;
class QTableWidget;

struct RepositoryFileListing {
    QVector<RemoteFile> files;
    QSet<int> selectedIndexes;
    QString source;
    QString repository;
    QString revision;
    QString huggingFaceEndpoint;
    QString currentDirectory;
    bool complete = true;
    bool darkTheme = false;
};

class RepositoryFilePage final : public QWidget {
    Q_OBJECT
public:
    explicit RepositoryFilePage(QWidget *parent = nullptr);

    QTableWidget *table() const { return table_; }
    QLineEdit *searchField() const { return search_; }
    QComboBox *versionSelector() const { return version_; }
    QLabel *selectionSummary() const { return selectionSummary_; }
    QLabel *folderPathLabel() const { return folderPath_; }
    const QVector<RemoteFile> &files() const { return listing_.files; }
    const QSet<int> &selectedIndexes() const { return listing_.selectedIndexes; }
    const QString &currentDirectory() const { return listing_.currentDirectory; }
    const QHash<QString, QPair<QStringList, QVector<int>>> &directoryCache() const {
        return directoryCache_;
    }

    void setListing(const RepositoryFileListing &listing);
    void setVersions(const QStringList &versions);
    void setDarkTheme(bool darkTheme);
    void setSelectAllEnabled(bool enabled);
    void clearDirectoryCache();

signals:
    void selectionChanged(const QSet<int> &selectedIndexes);
    void directoryChanged(const QString &directory);
    void downloadRequested();
    void openFileAddressRequested(const QUrl &address);
    void statusMessage(const QString &message);
    void selectAllRejected();
    void columnsResized();

private:
    void render();
    void filterFiles(const QString &text);
    void updateSelectionSummary();
    void selectAllFiles();
    void setSelected(int fileIndex, bool selected);
    void showContextMenu(const QPoint &position);
    void navigateTo(const QString &directory);
    Qt::CheckState headerState() const;

    RepositoryFileListing listing_;
    QHash<QString, QPair<QStringList, QVector<int>>> directoryCache_;
    int directoryCacheFileCount_ = -1;
    QByteArray directoryCacheFingerprint_;
    QLineEdit *search_ = nullptr;
    QComboBox *version_ = nullptr;
    QLabel *folderPath_ = nullptr;
    QLabel *selectionSummary_ = nullptr;
    QLabel *emptyState_ = nullptr;
    QTableWidget *table_ = nullptr;
};
