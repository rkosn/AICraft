#pragma once

#include <QByteArray>
#include <QNetworkCookie>
#include <QString>
#include <QNetworkRequest>
#include <QNetworkCookieJar>
#include <algorithm>

inline bool isCivitaiHost(const QString &host) {
    const QString normalized = host.toLower();
    return normalized == "civitai.com" || normalized.endsWith(".civitai.com") ||
           normalized == "civitai.red" || normalized.endsWith(".civitai.red");
}

inline bool isSafeHttpRedirect(const QUrl &from, const QUrl &to) {
    const auto validHttpUrl = [](const QUrl &url) {
        const QString scheme = url.scheme().toLower();
        return url.isValid() && !url.host().isEmpty() && url.userInfo().isEmpty() &&
               (scheme == "http" || scheme == "https");
    };
    return validHttpUrl(from) && validHttpUrl(to) &&
           (from.scheme().compare("https", Qt::CaseInsensitive) != 0 ||
            to.scheme().compare("https", Qt::CaseInsensitive) == 0);
}

enum class DownloadRedirectDecision { NotRedirect, Follow, Reject };

inline DownloadRedirectDecision advanceSafeDownloadRedirect(QUrl &url, int &redirectCount,
                                                              int status, const QUrl &target) {
    if (status < 300 || status >= 400) return DownloadRedirectDecision::NotRedirect;
    if (redirectCount >= 5 || !isSafeHttpRedirect(url, target))
        return DownloadRedirectDecision::Reject;
    url = target;
    ++redirectCount;
    return DownloadRedirectDecision::Follow;
}

inline bool sameRequestHost(const QUrl &url, const QString &host) {
    return !host.isEmpty() && url.host().compare(host, Qt::CaseInsensitive) == 0;
}

inline bool isSameHttpsOrigin(const QUrl &url, const QUrl &trustedOrigin) {
    const auto validHttpsUrl = [](const QUrl &candidate) {
        return candidate.isValid() && candidate.scheme().compare("https", Qt::CaseInsensitive) == 0 &&
               !candidate.host().isEmpty() && candidate.userInfo().isEmpty();
    };
    return validHttpsUrl(url) && validHttpsUrl(trustedOrigin) &&
           url.host().compare(trustedOrigin.host(), Qt::CaseInsensitive) == 0 &&
           url.port(443) == trustedOrigin.port(443);
}

inline QByteArray providerAuthorizationHeader(const QString &source, const QUrl &url,
                                             const QString &huggingFaceHost,
                                             const QString &huggingFaceToken,
                                             const QString &civitaiKey) {
    const auto bearerValue = [](const QString &credential) {
        const QString normalized = credential.trimmed();
        return normalized.isEmpty() || normalized.contains('\r') || normalized.contains('\n')
            ? QByteArray() : QByteArray("Bearer ") + normalized.toUtf8();
    };
    if (source == "Hugging Face" && sameRequestHost(url, huggingFaceHost))
        return bearerValue(huggingFaceToken);
    if (source == "Civitai" && isCivitaiHost(url.host()))
        return bearerValue(civitaiKey);
    return {};
}

inline QNetworkCookie modelScopeSessionCookie(const QString &token) {
    const QString normalized = token.trimmed();
    if (normalized.isEmpty() || normalized.contains('\r') || normalized.contains('\n') ||
        normalized.contains(';')) return QNetworkCookie();
    QNetworkCookie cookie("m_session_id", normalized.toUtf8());
    cookie.setDomain(".modelscope.cn");
    cookie.setPath("/");
    cookie.setSecure(true);
    return cookie;
}

class ModelScopeCookieJar final : public QNetworkCookieJar {
public:
    void setModelScopeToken(const QString &token) {
        auto cookies = allCookies();
        const auto isModelScopeSession = [](const QNetworkCookie &cookie) {
            QString domain = cookie.domain().toLower();
            if (domain.startsWith('.')) domain.remove(0, 1);
            return cookie.name() == QByteArray("m_session_id") &&
                   (domain == "modelscope.cn" || domain.endsWith(".modelscope.cn"));
        };
        cookies.erase(std::remove_if(cookies.begin(), cookies.end(), isModelScopeSession),
                      cookies.end());
        const QNetworkCookie cookie = modelScopeSessionCookie(token);
        if (!cookie.name().isEmpty()) cookies.append(cookie);
        setAllCookies(cookies);
    }
};

inline void configureNetworkRequest(QNetworkRequest &request) {
    request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(60000);
}

inline void configureDownloadRequest(QNetworkRequest &request) {
    configureNetworkRequest(request);
}
