#pragma once

#include <QString>

class QSettings;

struct DownloadHostProfile {
    int rangeLimit = 0;
    bool known = false;
};

class DownloadHostProfileStore final {
public:
    static DownloadHostProfile load(QSettings &settings, const QString &host,
                                    int calculatedLimit);
    static void record(QSettings &settings, const QString &host, int requestLimit,
                       double networkBytesPerSecond, bool rateLimited);
};
