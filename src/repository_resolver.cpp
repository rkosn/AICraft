#include "repository_resolver.h"

#include "civitai.h"
#include "hf_tree.h"
#include "modelscope_tree.h"
#include "network_error.h"
#include "network_request.h"

#include <QNetworkCookieJar>
#include <QNetworkRequest>
#include <QTimer>
#include <algorithm>

namespace {
constexpr int modelScopeTreeRequestLimit = 5000;
}

RepositoryResolver::RepositoryResolver(QNetworkAccessManager *network, QObject *parent)
    : QObject(parent), network_(network) {}

void RepositoryResolver::resolve(const RepositoryResolutionRequest &request) {
    cancel();
    request_ = request;
    result_ = {};
    result_.source = request.link.source;
    result_.repository = request.link.identifier;
    result_.revision = request.link.revision.isEmpty()
        ? (request.link.source == "ModelScope" ? QStringLiteral("master") : QStringLiteral("main"))
        : request.link.revision;
    visitedHuggingFacePages_.clear();
    modelScopeFiles_.clear();
    pendingModelScopeRoots_.clear();
    visitedModelScopeRoots_.clear();
    modelScopeRequests_ = 0;
    modelScopeIncomplete_ = false;

    if (!network_ || !request.link.valid()) {
        result_.status = "不支持的仓库解析请求。";
        finish();
        return;
    }
    if (request.link.kind == "direct" || request.link.kind == "file") {
        fetchSingleFileMetadata();
    } else if (request.link.source == "Civitai") {
        fetchCivitaiModel();
    } else if (request.link.source == "ModelScope") {
        prepareModelScopeCookie();
        emit progress("正在加载 ModelScope 文件清单…");
        fetchModelScopeTree({}, true);
    } else if (request.link.source == "Hugging Face") {
        const QUrl endpoint(request.huggingFaceEndpoint);
        if (!endpoint.isValid() || endpoint.scheme() != "https" || endpoint.host().isEmpty()) {
            result_.status = "HF 源必须是有效的 HTTPS 地址。";
            finish();
            return;
        }
        emit progress(QString("正在加载 Hugging Face 文件清单（%1）…").arg(result_.revision));
        const QUrl root(endpoint.toString(QUrl::RemovePath | QUrl::RemoveQuery | QUrl::RemoveFragment) +
                        "/api/models/" + request.link.identifier + "/tree/" +
                        QString::fromLatin1(QUrl::toPercentEncoding(result_.revision)) + "?recursive=true");
        fetchHuggingFacePage(root);
    } else {
        result_.status = "该链接不是可识别的仓库；目前支持 Hugging Face、ModelScope 和 Civitai。";
        finish();
    }
}

void RepositoryResolver::cancel() {
    ++generation_;
    const auto replies = replies_.values();
    replies_.clear();
    for (auto *reply : replies) {
        if (!reply) continue;
        disconnect(reply, nullptr, this, nullptr);
        reply->abort();
        reply->deleteLater();
    }
}

void RepositoryResolver::prepareModelScopeCookie() {
    auto *jar = dynamic_cast<ModelScopeCookieJar*>(network_->cookieJar());
    if (!jar) {
        jar = new ModelScopeCookieJar;
        network_->setCookieJar(jar);
    }
    jar->setModelScopeToken(request_.modelScopeToken);
}

void RepositoryResolver::fetchHuggingFacePage(const QUrl &url, int retryAttempt) {
    const QUrl trustedEndpoint(request_.huggingFaceEndpoint);
    if (!isSameHttpsOrigin(url, trustedEndpoint)) {
        finishHuggingFace(false, "分页链接指向了非当前 HTTPS 源地址，已拒绝请求");
        return;
    }
    const QString pageKey = url.toString(QUrl::FullyEncoded);
    if (retryAttempt == 0 && visitedHuggingFacePages_.contains(pageKey)) {
        finishHuggingFace(false, "分页链接重复，已停止解析以避免循环请求");
        return;
    }
    if (result_.pageCount >= 1000) {
        finishHuggingFace(false, "文件清单页数超过安全上限，已停止解析");
        return;
    }
    visitedHuggingFacePages_.insert(pageKey);
    const quint64 generation = generation_;
    QNetworkRequest request(url);
    configureNetworkRequest(request);
    const QByteArray authorization = providerAuthorizationHeader(
        "Hugging Face", url, trustedEndpoint.host(), request_.huggingFaceToken, QString());
    if (!authorization.isEmpty()) {
        request.setRawHeader("Authorization", authorization);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    }
    auto *reply = network_->get(request);
    replies_.insert(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation, url, retryAttempt] {
        replies_.remove(reply);
        if (generation != generation_) { reply->deleteLater(); return; }
        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError) {
            const auto error = reply->error();
            const QString failure = networkFailureMessage("仓库清单加载失败", reply->url(),
                                                           httpStatus, reply->errorString());
            reply->deleteLater();
            if (retryAttempt < 2 && shouldRetryDownload(error, httpStatus, retryAttempt, 2)) {
                emit progress(QString("Hugging Face 清单连接中断，正在重试（%1/2）…")
                                  .arg(retryAttempt + 1));
                QTimer::singleShot(350 * (retryAttempt + 1), this,
                    [this, generation, url, retryAttempt] {
                    if (generation == generation_) fetchHuggingFacePage(url, retryAttempt + 1);
                });
                return;
            }
            finishHuggingFace(false, failure);
            return;
        }
        const QByteArray body = reply->readAll();
        const QUrl nextLink = nextHfTreePage(reply->rawHeader("Link"));
        const QUrl next = nextLink.isEmpty() ? QUrl() : reply->url().resolved(nextLink);
        reply->deleteLater();
        if (!parseHfTreePage(body, result_.files)) {
            finishHuggingFace(false, "Hugging Face 文件清单响应格式无效");
            return;
        }
        ++result_.pageCount;
        if (!next.isEmpty()) {
            emit progress(QString("正在加载文件清单…已读取 %1 页、%2 个文件")
                              .arg(result_.pageCount).arg(result_.files.size()));
            fetchHuggingFacePage(next);
            return;
        }
        finishHuggingFace(true);
    });
}

void RepositoryResolver::finishHuggingFace(bool complete, const QString &failure) {
    result_.complete = complete;
    result_.status = huggingFaceListingStatus(result_.files.size(), complete, failure);
    if (complete && !result_.files.isEmpty())
        result_.status = QString("已加载 Hugging Face 完整清单：%1 个文件，共 %2 页。")
                             .arg(result_.files.size()).arg(result_.pageCount);
    finish();
}

void RepositoryResolver::fetchModelScopeTree(const QString &root, bool recursive, int retryCount) {
    if (modelScopeRequests_ >= modelScopeTreeRequestLimit) {
        modelScopeIncomplete_ = true;
        finishModelScope("已达到目录读取安全上限");
        return;
    }
    ++modelScopeRequests_;
    QNetworkRequest request(modelScopeTreeUrl(result_.repository, result_.revision, root, recursive));
    configureNetworkRequest(request);
    request.setRawHeader("Accept", "application/json");
    const quint64 generation = generation_;
    auto *reply = network_->get(request);
    replies_.insert(reply);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, generation, root, recursive, retryCount] {
        replies_.remove(reply);
        if (generation != generation_) { reply->deleteLater(); return; }
        if (reply->error() != QNetworkReply::NoError) {
            const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QString failure = modelScopeListingFailureMessage(reply->url(), httpStatus,
                                                                     reply->errorString());
            const auto error = reply->error();
            reply->deleteLater();
            if (httpStatus == 404 && root.isEmpty()) {
                result_.source = "Hugging Face";
                result_.revision = repositoryFallbackRevision(result_.revision,
                                                               !request_.link.revision.isEmpty());
                modelScopeFiles_.clear();
                result_.files.clear();
                result_.pageCount = 0;
                const QUrl endpoint(request_.huggingFaceEndpoint);
                emit progress("ModelScope 未找到该仓库，正在尝试 Hugging Face…");
                const QUrl rootUrl(endpoint.toString(QUrl::RemovePath | QUrl::RemoveQuery | QUrl::RemoveFragment) +
                    "/api/models/" + result_.repository + "/tree/" +
                    QString::fromLatin1(QUrl::toPercentEncoding(result_.revision)) + "?recursive=true");
                fetchHuggingFacePage(rootUrl);
                return;
            }
            if (shouldRetryModelScopeTreeRequest(error, httpStatus, retryCount)) {
                emit progress(QString("ModelScope 目录请求暂时失败，%1/3 次重试中…")
                                  .arg(retryCount + 1));
                QTimer::singleShot(500 * (retryCount + 1), this,
                    [this, generation, root, recursive, retryCount] {
                    if (generation == generation_)
                        fetchModelScopeTree(root, recursive, retryCount + 1);
                });
                return;
            }
            modelScopeIncomplete_ = true;
            finishModelScope(failure);
            return;
        }

        QVector<RemoteFile> pageFiles;
        QStringList directories;
        int entryCount = 0;
        const QByteArray payload = reply->readAll();
        reply->deleteLater();
        if (!parseModelScopeTree(payload, pageFiles, &directories, &entryCount)) {
            modelScopeIncomplete_ = true;
            finishModelScope("服务器返回的目录清单格式无法识别");
            return;
        }
        for (RemoteFile &file : pageFiles)
            if (!modelScopeFiles_.contains(file.path)) modelScopeFiles_.insert(file.path, std::move(file));
        emit progress(modelScopeTreeProgressMessage(modelScopeRequests_, modelScopeFiles_.size()));
        if (recursive && modelScopeTreeNeedsSplit(entryCount)) {
            fetchModelScopeTree(root, false);
            return;
        }
        if (modelScopeTreePageIsIncomplete(entryCount, recursive)) {
            modelScopeIncomplete_ = true;
            if (directories.isEmpty()) qWarning("ModelScope directory exceeded the entry limit without child directories");
        }
        for (const QString &directory : directories) {
            if (visitedModelScopeRoots_.contains(directory)) continue;
            visitedModelScopeRoots_.insert(directory);
            pendingModelScopeRoots_.enqueue(directory);
        }
        if (!pendingModelScopeRoots_.isEmpty()) {
            const QString nextRoot = pendingModelScopeRoots_.dequeue();
            fetchModelScopeTree(nextRoot, true);
            return;
        }
        finishModelScope();
    });
}

void RepositoryResolver::finishModelScope(const QString &failure) {
    result_.files.clear();
    result_.files.reserve(modelScopeFiles_.size());
    for (auto it = modelScopeFiles_.cbegin(); it != modelScopeFiles_.cend(); ++it)
        result_.files.append(it.value());
    std::sort(result_.files.begin(), result_.files.end(), [](const RemoteFile &left, const RemoteFile &right) {
        return left.path.compare(right.path, Qt::CaseInsensitive) < 0;
    });
    result_.pageCount = modelScopeRequests_;
    result_.complete = !modelScopeIncomplete_ && failure.isEmpty();
    if (result_.complete) {
        result_.status = result_.files.isEmpty()
            ? "ModelScope 仓库清单为空或没有可下载文件。"
            : QString("已加载完整 ModelScope 文件清单：%1 个文件（版本 %2）。")
                  .arg(result_.files.size()).arg(result_.revision);
    } else {
        result_.status = QString("ModelScope 清单不完整：目前读取到 %1 个文件。").arg(result_.files.size());
        if (!failure.isEmpty()) result_.status += failure + "；";
        result_.status += "可能是单目录超过接口上限或请求未完成；可手动选择已显示的文件，全选已禁用。";
    }
    finish();
}

void RepositoryResolver::fetchCivitaiModel() {
    const QStringList ids = request_.link.identifier.split('/');
    const bool version = request_.link.kind == "civitai version" && ids.size() == 2;
    const QString host = request_.link.url.host().toLower();
    const QUrl api(version ? "https://" + host + "/api/v1/model-versions/" + ids.value(1)
                           : "https://" + host + "/api/v1/models/" + ids.value(0));
    QNetworkRequest request(api);
    configureNetworkRequest(request);
    request.setHeader(QNetworkRequest::UserAgentHeader, "AICraft/0.1");
    request.setRawHeader("Accept", "application/json");
    const QByteArray authorization = providerAuthorizationHeader(
        "Civitai", api, QString(), QString(), request_.civitaiKey);
    if (!authorization.isEmpty()) {
        request.setRawHeader("Authorization", authorization);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    }
    emit progress("正在加载 Civitai 模型版本和文件…");
    const quint64 generation = generation_;
    auto *reply = network_->get(request);
    replies_.insert(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation, host] {
        replies_.remove(reply);
        if (generation != generation_) { reply->deleteLater(); return; }
        if (reply->error() != QNetworkReply::NoError) {
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            result_.status = isCivitaiAuthenticationFailure(reply->error(), status)
                ? "Civitai 要求认证：请在顶部填写有效 API Key，并确认账号有权访问此模型。"
                : "Civitai 解析失败：" + reply->errorString();
            reply->deleteLater();
            finish();
            return;
        }
        const QByteArray payload = reply->readAll();
        result_.modelName = civitaiModelDisplayName(payload);
        result_.complete = parseCivitaiFiles(payload, result_.files, &result_.versions);
        reply->deleteLater();
        if (!result_.complete) {
            result_.status = "Civitai 返回的版本或文件格式无法识别。";
            finish();
            return;
        }
        for (auto &file : result_.files)
            if (isCivitaiHost(file.downloadUrl.host())) file.downloadUrl.setHost(host);
        result_.status = result_.modelName.isEmpty()
            ? QString("已加载 %1 个 Civitai 版本文件，请勾选后确认下载。").arg(result_.files.size())
            : QString("已加载 Civitai 模型“%1”：共 %2 个版本文件，请勾选后确认下载。")
                  .arg(result_.modelName).arg(result_.files.size());
        finish();
    });
}

void RepositoryResolver::fetchSingleFileMetadata() {
    const bool direct = request_.link.kind == "direct";
    const QString source = request_.link.source;
    QString filePath = direct ? request_.link.fileName : request_.link.relativePath;
    if (direct && filePath.isEmpty()) {
        if (source != "Civitai") {
            result_.status = "无法从直链识别文件名，请使用包含文件名的下载 URL。";
            finish();
            return;
        }
        filePath = QString("civitai-model-%1").arg(request_.link.identifier);
    }

    RemoteFile file;
    file.path = filePath;
    if (direct) {
        result_.repository.clear();
        file.downloadUrl = request_.link.url;
    } else if (source == "ModelScope") {
        file.downloadUrl = modelScopeResolveUrl(result_.repository, result_.revision, filePath);
        prepareModelScopeCookie();
    } else {
        file.downloadUrl = huggingFaceResolveUrl(request_.huggingFaceEndpoint,
                                                result_.repository, result_.revision, filePath);
    }
    result_.files = {file};
    emit progress(direct ? "已识别单个直链文件；正在获取文件信息，勾选后确认下载。"
                         : (source == "ModelScope"
                             ? "已识别 ModelScope 单个文件，正在获取文件大小；勾选后确认下载。"
                             : "已识别单个文件，正在获取文件大小；勾选后确认下载。"));

    QUrl metadataUrl;
    QNetworkRequest request;
    if (!direct && source == "ModelScope") {
        const int separator = filePath.lastIndexOf('/');
        const QString directory = separator < 0 ? QString() : filePath.left(separator);
        metadataUrl = modelScopeTreeUrl(result_.repository, result_.revision, directory, false);
        request.setUrl(metadataUrl);
        configureNetworkRequest(request);
        request.setRawHeader("Accept", "application/json");
    } else {
        metadataUrl = direct ? request_.link.url : file.downloadUrl;
        request.setUrl(metadataUrl);
        configureNetworkRequest(request);
        if (source == "ModelScope") prepareModelScopeCookie();
        if (source == "Civitai") {
            request.setHeader(QNetworkRequest::UserAgentHeader, "AICraft/0.1");
            const QByteArray authorization = providerAuthorizationHeader(
                source, metadataUrl, QString(), QString(), request_.civitaiKey);
            if (!authorization.isEmpty()) {
                request.setRawHeader("Authorization", authorization);
                request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                                     QNetworkRequest::SameOriginRedirectPolicy);
            }
        } else if (source == "Hugging Face") {
            const QByteArray authorization = providerAuthorizationHeader(
                source, metadataUrl, QUrl(request_.huggingFaceEndpoint).host(),
                request_.huggingFaceToken, QString());
            if (!authorization.isEmpty()) {
                request.setRawHeader("Authorization", authorization);
                request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                                     QNetworkRequest::SameOriginRedirectPolicy);
            }
        }
    }

    const quint64 generation = generation_;
    auto *reply = source == "ModelScope" && !direct
        ? network_->get(request) : network_->head(request);
    replies_.insert(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation, direct, source, filePath] {
        replies_.remove(reply);
        if (generation != generation_) { reply->deleteLater(); return; }
        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (source == "Civitai" && direct && !result_.files.isEmpty())
            result_.files[0].path = civitaiDownloadFileName(reply->rawHeader("Content-Disposition"), filePath);
        if (source == "ModelScope" && !direct) {
            RemoteFile metadata;
            if (reply->error() == QNetworkReply::NoError &&
                findModelScopeFileMetadata(reply->readAll(), filePath, metadata)) {
                result_.files[0].size = metadata.size;
                result_.files[0].sha256 = metadata.sha256;
                result_.status = metadata.size >= 0
                    ? "ModelScope 单文件信息已获取，可勾选并确认下载。"
                    : (!metadata.sha256.isEmpty()
                        ? "文件大小未知，已获取 SHA-256 校验值；可勾选并确认下载。"
                        : "已识别 ModelScope 单文件；大小未知，仍可确认下载。");
            } else {
                result_.status = "已识别 ModelScope 单个文件；未能从仓库元数据获取大小，仍可确认下载。";
            }
        } else {
            bool sizeKnown = false;
            qint64 size = reply->header(QNetworkRequest::ContentLengthHeader).toLongLong(&sizeKnown);
            if (source == "Hugging Face") {
                size = reply->rawHeader("x-linked-size").toLongLong(&sizeKnown);
                if (!sizeKnown) size = reply->header(QNetworkRequest::ContentLengthHeader).toLongLong(&sizeKnown);
                result_.files[0].sha256 = sha256FromHuggingFaceEtag(reply->rawHeader("x-linked-etag"));
            }
            if (sizeKnown && size >= 0) {
                result_.files[0].size = size;
                result_.status = direct ? "直链文件信息已解析，可确认下载。"
                                        : "单文件信息已解析，可确认下载。";
            } else if (source == "Civitai" && isCivitaiAuthenticationFailure(reply->error(), httpStatus)) {
                result_.status = direct
                    ? "Civitai 要求认证：请填写有效 API Key，并确认账号有权访问此文件。"
                    : "Civitai 要求认证：请在顶部填写有效 API Key，并确认账号有权访问此模型。";
            } else if (source == "Hugging Face" && reply->error() != QNetworkReply::NoError) {
                result_.status = networkFailureMessage("Hugging Face 文件信息请求失败，文件大小未知",
                    reply->url(), httpStatus, reply->errorString()) + "；仍可尝试下载。";
            } else {
                result_.status = "已识别单个文件；服务器未提供文件大小（未知），仍可确认下载。";
            }
        }
        result_.complete = true;
        reply->deleteLater();
        finish();
    });
}

void RepositoryResolver::finish() { emit completed(result_); }
