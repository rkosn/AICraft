#pragma once

#include <QNetworkReply>
#include <QUrl>

inline QString networkFailureMessage(const QString &operation, const QUrl &url,
                                     int httpStatus, const QString &reason) {
    return QString("%1（%2，HTTP %3）：%4")
        .arg(operation, url.host(), QString::number(httpStatus), reason);
}

inline QString modelScopeListingFailureMessage(const QUrl &url, int httpStatus,
                                                const QString &reason) {
    if (httpStatus == 401 || httpStatus == 403)
        return networkFailureMessage("ModelScope 仓库需要授权或当前账号无权访问",
                                     url, httpStatus, reason) +
               "；可在设置中填写 ModelScope Access Token 并检查仓库权限";
    if (httpStatus == 404)
        return networkFailureMessage("ModelScope 仓库或版本不存在",
                                     url, httpStatus, reason);
    if (httpStatus == 429)
        return networkFailureMessage("ModelScope 请求过于频繁，请稍后重试",
                                     url, httpStatus, reason);
    return networkFailureMessage("ModelScope 清单加载失败", url, httpStatus, reason);
}

inline bool isModelScopeAuthenticationFailure(int httpStatus) {
    return httpStatus == 401 || httpStatus == 403;
}

inline QString modelScopeDownloadFailureMessage(int httpStatus, const QString &reason) {
    if (isModelScopeAuthenticationFailure(httpStatus))
        return "ModelScope 拒绝访问，请检查设置中的 ModelScope Access Token 及仓库权限。";
    return reason;
}

inline bool isCivitaiAuthenticationFailure(QNetworkReply::NetworkError error, int httpStatus) {
    return httpStatus == 401 || httpStatus == 403 ||
           error == QNetworkReply::AuthenticationRequiredError ||
           error == QNetworkReply::ContentAccessDenied;
}

inline bool shouldRetryDownload(QNetworkReply::NetworkError error, int httpStatus,
                                int retryCount, int maximumRetries = 3) {
    if (retryCount >= maximumRetries || error == QNetworkReply::NoError ||
        error == QNetworkReply::OperationCanceledError)
        return false;
    return httpStatus == 0 || httpStatus == 408 || httpStatus == 429 ||
           (httpStatus >= 500 && httpStatus <= 599) ||
           (httpStatus >= 200 && httpStatus < 400);
}

inline bool shouldRetryModelScopeTreeRequest(QNetworkReply::NetworkError error,
                                             int httpStatus, int retryCount) {
    return shouldRetryDownload(error, httpStatus, retryCount, 3);
}
