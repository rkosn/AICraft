#include "download_host_profile.h"

#include "download_resource_policy.h"

#include <QCryptographicHash>
#include <QSettings>
#include <QDateTime>

namespace {
QString profileGroup(const QString &host) {
    const QByteArray normalized = host.trimmed().toLower().toUtf8();
    const QByteArray digest = QCryptographicHash::hash(normalized, QCryptographicHash::Sha256).toHex();
    return QStringLiteral("downloadHostProfiles/%1").arg(QString::fromLatin1(digest));
}
}

DownloadHostProfile DownloadHostProfileStore::load(QSettings &settings, const QString &host,
                                                   int calculatedLimit) {
    DownloadHostProfile profile{calculatedLimit, false};
    if (host.trimmed().isEmpty()) return profile;

    settings.beginGroup(profileGroup(host));
    const bool matches = settings.value("host").toString().compare(host, Qt::CaseInsensitive) == 0;
    const int savedLimit = matches ? settings.value("rangeLimit", 0).toInt() : 0;
    settings.endGroup();
    profile.known = savedLimit > 0;
    profile.rangeLimit = DownloadResourcePolicy::hostRangeThreadLimit(calculatedLimit, savedLimit);
    return profile;
}

void DownloadHostProfileStore::record(QSettings &settings, const QString &host, int requestLimit,
                                     double networkBytesPerSecond, bool rateLimited) {
    if (host.trimmed().isEmpty()) return;

    settings.beginGroup(profileGroup(host));
    const bool matches = settings.value("host").toString().compare(host, Qt::CaseInsensitive) == 0;
    const int previousLimit = matches ? settings.value("rangeLimit", 0).toInt() : 0;
    int nextLimit = qMax(1, requestLimit);
    if (rateLimited) {
        settings.setValue("rateLimitCount", settings.value("rateLimitCount", 0).toInt() + 1);
    } else if (previousLimit > 0) {
        nextLimit = DownloadResourcePolicy::nextHostRangeThreadLimit(previousLimit, requestLimit, false);
    }
    settings.setValue("host", host.toLower());
    settings.setValue("rangeLimit", nextLimit);
    if (networkBytesPerSecond >= 0.0)
        settings.setValue("lastNetworkBytesPerSecond", networkBytesPerSecond);
    settings.setValue("lastUpdated", QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    settings.endGroup();
    settings.sync();
}
