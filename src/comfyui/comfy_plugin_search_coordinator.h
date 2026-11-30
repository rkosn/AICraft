#pragma once

#include <QObject>
#include <QString>

class QNetworkAccessManager;
class QNetworkRequest;

struct ComfyPluginSearchResult {
    QString platform;
    QString name;
    QString description;
    QString url;
};

class ComfyPluginSearchCoordinator final : public QObject {
    Q_OBJECT
public:
    explicit ComfyPluginSearchCoordinator(QNetworkAccessManager *network,
                                          QObject *parent = nullptr);
    void search(const QString &term);

signals:
    void repositoryFound(const ComfyPluginSearchResult &result);
    void platformFinished(const QString &platform, int resultCount, const QString &error);

private:
    void request(const QNetworkRequest &request, const QString &platform, bool github);
    QNetworkAccessManager *network_ = nullptr;
};

Q_DECLARE_METATYPE(ComfyPluginSearchResult)
