#include "download_task_history.h"

#include "app_settings.h"
#include "hf_tree.h"

QVector<DownloadTaskHistoryRecord> loadDownloadTaskHistory(QSettings &settings) {
    QVector<DownloadTaskHistoryRecord> records;
    const int count = settings.beginReadArray("downloadTasks");
    records.reserve(count);
    for (int index = 0; index < count; ++index) {
        settings.setArrayIndex(index);
        DownloadTaskHistoryRecord record;
        record.name = settings.value("name").toString();
        record.source = settings.value("source").toString();
        record.progress = settings.value("progress").toString();
        record.state = settings.value("state").toString();
        record.destination = settings.value("destination").toString();
        record.transferred = settings.value("transferred").toString();
        record.speed = settings.value("speed", "—").toString();
        record.addedAt = settings.value("addedAt", "—").toString();
        if (record.state == "下载中" || record.state == "校验中" || record.state == "取消中" ||
            record.state == "已暂停" || record.state == "排队中") {
            record.state = "上次运行中断（未自动恢复）";
            record.progress = record.transferred;
        }

        const QString jobSource = settings.value("jobSource", record.source).toString();
        const QUrl url(settings.value("url").toString());
        const QString path = settings.value("path").toString();
        if (url.isValid() && (url.scheme() == "http" || url.scheme() == "https") &&
            isSafeRelativePath(path) && !record.destination.isEmpty()) {
            DownloadJob job{path, record.destination, url,
                            settings.value("size", -1).toLongLong(), -1,
                            settings.value("overwrite", false).toBool(), jobSource};
            job.repository = settings.value("repository").toString();
            job.revision = settings.value("revision").toString();
            job.sha256 = normalizeSha256(settings.value("sha256").toString());
            record.job = std::move(job);
        }
        records.append(std::move(record));
    }
    settings.endArray();
    return records;
}

void saveDownloadTaskHistory(QSettings &settings,
                             const QVector<DownloadTaskHistoryRecord> &records) {
    settings.beginWriteArray("downloadTasks", records.size());
    for (int index = 0; index < records.size(); ++index) {
        settings.setArrayIndex(index);
        const DownloadTaskHistoryRecord &record = records[index];
        settings.setValue("name", record.name);
        settings.setValue("source", record.source);
        settings.setValue("progress", record.progress);
        settings.setValue("state", record.state);
        settings.setValue("destination", record.destination);
        settings.setValue("transferred", record.transferred);
        settings.setValue("speed", record.speed);
        settings.setValue("addedAt", record.addedAt);
        if (record.job) {
            const DownloadJob &job = *record.job;
            settings.setValue("jobSource", job.source);
            settings.setValue("path", job.path);
            settings.setValue("repository", job.repository);
            settings.setValue("revision", job.revision);
            settings.setValue("sha256", job.sha256);
            settings.setValue("size", job.size);
            settings.setValue("overwrite", job.overwrite);
            if (isSafeToPersistDownloadUrl(job.url))
                settings.setValue("url", job.url.toString(QUrl::FullyEncoded));
            else
                settings.remove("url");
        } else {
            settings.remove("jobSource");
            settings.remove("url");
            settings.remove("path");
            settings.remove("repository");
            settings.remove("revision");
            settings.remove("sha256");
            settings.remove("size");
            settings.remove("overwrite");
        }
    }
    settings.endArray();
    settings.sync();
}
