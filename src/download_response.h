#pragma once

#include <QRegularExpression>
#include <QString>

enum class DownloadResponseAction {
    Ignore,
    Discard,
    Accept,
    RestartFromBeginning,
    InvalidRange
};

inline DownloadResponseAction classifyDownloadResponse(int status, bool resuming,
                                                        qint64 offset, qint64 expectedSize,
                                                        const QString &contentRange) {
    if (status == 0 || (status >= 300 && status < 400))
        return DownloadResponseAction::Ignore;
    if (status >= 400)
        return DownloadResponseAction::Discard;
    if (resuming && status == 200)
        return DownloadResponseAction::RestartFromBeginning;
    if (status == 200)
        return DownloadResponseAction::Accept;
    if (status != 206)
        return DownloadResponseAction::Discard;

    static const QRegularExpression pattern(QStringLiteral("^bytes (\\d+)-(\\d+)/(\\d+|\\*)$"));
    const auto match = pattern.match(contentRange);
    if (!match.hasMatch() || match.captured(1).toLongLong() != offset ||
        match.captured(2).toLongLong() < offset ||
        (expectedSize >= 0 && match.captured(3) != QStringLiteral("*") &&
         match.captured(3).toLongLong() != expectedSize))
        return DownloadResponseAction::InvalidRange;
    return DownloadResponseAction::Accept;
}
