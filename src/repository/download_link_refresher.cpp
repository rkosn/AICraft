#include "download_link_refresher.h"

#include "civitai.h"
#include "hf_tree.h"
#include "modelscope_tree.h"
#include "../common/network_request.h"

#include <QUrlQuery>

QUrl DownloadLinkRefresher::refresh(const DownloadJob &job) {
    if (job.source == "Hugging Face" && !job.repository.isEmpty() &&
        !job.revision.isEmpty() && isSafeRelativePath(job.path)) {
        QUrl endpoint = job.url;
        endpoint.setPath(QString());
        endpoint.setQuery(QString());
        endpoint.setFragment(QString());
        const QString root = endpoint.toString(QUrl::RemovePath | QUrl::RemoveQuery |
                                               QUrl::RemoveFragment);
        if (!root.isEmpty()) {
            QUrl refreshed = huggingFaceResolveUrl(root, job.repository, job.revision, job.path);
            QUrlQuery query;
            query.addQueryItem("download", "true");
            refreshed.setQuery(query);
            return refreshed;
        }
    }
    if (job.source == "ModelScope" && !job.repository.isEmpty() &&
        !job.revision.isEmpty() && isSafeRelativePath(job.path))
        return modelScopeResolveUrl(job.repository, job.revision, job.path);
    if (job.source == "Civitai" && isCivitaiHost(job.url.host())) {
        const QStringList identity = job.repository.split('/');
        if (identity.size() == 2 && !identity[1].isEmpty())
            return QUrl(QString("https://%1/api/download/models/%2")
                            .arg(job.url.host(), QString::fromLatin1(QUrl::toPercentEncoding(identity[1]))));
    }
    return job.url;
}
