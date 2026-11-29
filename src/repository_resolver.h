#pragma once

#include "model_link.h"
#include "hf_tree.h"

#include <QObject>
#include <QHash>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QQueue>
#include <QSet>

struct RepositoryResolutionRequest {
    ModelLink link;
    QString huggingFaceEndpoint;
    QString huggingFaceToken;
    QString modelScopeToken;
    QString civitaiKey;
};

struct RepositoryResolution {
    QString source;
    QString repository;
    QString revision;
    QString status;
    QString modelName;
    QVector<RemoteFile> files;
    QStringList versions;
    int pageCount = 0;
    bool complete = false;
};

class RepositoryResolver final : public QObject {
    Q_OBJECT
public:
    explicit RepositoryResolver(QNetworkAccessManager *network, QObject *parent = nullptr);
    void resolve(const RepositoryResolutionRequest &request);
    void cancel();

signals:
    void progress(const QString &message);
    void completed(const RepositoryResolution &result);

private:
    void fetchHuggingFacePage(const QUrl &url, int retryAttempt = 0);
    void fetchModelScopeTree(const QString &root, bool recursive, int retryCount = 0);
    void finishHuggingFace(bool complete, const QString &failure = {});
    void finishModelScope(const QString &failure = {});
    void fetchCivitaiModel();
    void fetchSingleFileMetadata();
    void finish();
    void prepareModelScopeCookie();

    QNetworkAccessManager *network_ = nullptr;
    RepositoryResolutionRequest request_;
    RepositoryResolution result_;
    QSet<QNetworkReply*> replies_;
    QSet<QString> visitedHuggingFacePages_;
    QHash<QString, RemoteFile> modelScopeFiles_;
    QQueue<QString> pendingModelScopeRoots_;
    QSet<QString> visitedModelScopeRoots_;
    int modelScopeRequests_ = 0;
    bool modelScopeIncomplete_ = false;
    quint64 generation_ = 0;
};

Q_DECLARE_METATYPE(RepositoryResolution)
