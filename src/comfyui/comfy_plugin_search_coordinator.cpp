#include "comfy_plugin_search_coordinator.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <QUrlQuery>

ComfyPluginSearchCoordinator::ComfyPluginSearchCoordinator(QNetworkAccessManager *network,
                                                           QObject *parent)
    : QObject(parent), network_(network) {}

void ComfyPluginSearchCoordinator::search(const QString &term) {
    const QString query = term.trimmed() + " ComfyUI";
    if (query.trimmed().isEmpty()) return;

    QUrl githubUrl("https://api.github.com/search/repositories");
    QUrlQuery githubQuery;
    githubQuery.addQueryItem("q", query);
    githubQuery.addQueryItem("per_page", "20");
    githubUrl.setQuery(githubQuery);
    QNetworkRequest github(githubUrl);
    github.setRawHeader("Accept", "application/vnd.github+json");
    github.setRawHeader("User-Agent", "AICraft");
    request(github, QStringLiteral("GitHub"), true);

    QUrl gitlabUrl("https://gitlab.com/api/v4/projects");
    QUrlQuery gitlabQuery;
    gitlabQuery.addQueryItem("simple", "true");
    gitlabQuery.addQueryItem("visibility", "public");
    gitlabQuery.addQueryItem("per_page", "20");
    gitlabQuery.addQueryItem("search", query);
    gitlabUrl.setQuery(gitlabQuery);
    request(QNetworkRequest(gitlabUrl), QStringLiteral("GitLab"), false);
}

void ComfyPluginSearchCoordinator::request(const QNetworkRequest &request,
                                           const QString &platform, bool github) {
    if (!network_) {
        emit platformFinished(platform, 0, QStringLiteral("网络服务不可用"));
        return;
    }
    auto *reply = network_->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, platform, github] {
        if (reply->error() != QNetworkReply::NoError) {
            emit platformFinished(platform, 0, reply->errorString());
            reply->deleteLater();
            return;
        }
        const QJsonDocument document = QJsonDocument::fromJson(reply->readAll());
        const QJsonArray values = github ? document.object().value("items").toArray()
                                         : document.array();
        int count = 0;
        for (const QJsonValue &value : values) {
            const QJsonObject object = value.toObject();
            ComfyPluginSearchResult result;
            result.platform = platform;
            result.name = github ? object.value("full_name").toString()
                                 : object.value("path_with_namespace").toString();
            result.url = github ? object.value("html_url").toString()
                                : object.value("web_url").toString();
            result.description = object.value("description").toString();
            if (github)
                result.description += QStringLiteral("  ★ %1")
                    .arg(object.value("stargazers_count").toInt());
            if (result.name.isEmpty() || result.url.isEmpty()) continue;
            ++count;
            emit repositoryFound(result);
        }
        emit platformFinished(platform, count, {});
        reply->deleteLater();
    });
}
