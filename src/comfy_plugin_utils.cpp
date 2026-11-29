#include "comfy_plugin_utils.h"

#include "hf_tree.h"

#include <QDir>
#include <QFileInfo>
#include <QUrl>

namespace ComfyPluginUtils {

bool parseRepository(const QString &input, Repository &repository) {
    repository = {};
    QString normalized = input.trimmed();
    if (normalized.startsWith("git clone ", Qt::CaseInsensitive))
        normalized = normalized.mid(10).trimmed();

    const QUrl url(normalized);
    const QString host = url.host().toLower();
    const bool supportedHost = host == "github.com" || host == "gitlab.com";
    const QStringList parts = url.path().split('/', Qt::SkipEmptyParts);
    if ((!supportedHost || parts.size() < 2 || url.scheme() != "https" || !url.userInfo().isEmpty())) {
        repository.error = "只支持 HTTPS 的 GitHub/GitLab 仓库地址。 ";
        return false;
    }
    if (!url.query().isEmpty() || url.hasFragment() || parts.contains("..")) {
        repository.error = "仓库地址格式不正确。 ";
        return false;
    }

    QString name = parts.last();
    if (name.endsWith(".git")) name.chop(4);
    name = safeLeafName(name);
    if (name.isEmpty()) {
        repository.error = "仓库地址格式不正确。 ";
        return false;
    }

    repository.cloneUrl = url.toString(QUrl::RemoveQuery | QUrl::RemoveFragment);
    repository.name = name;
    repository.error.clear();
    return true;
}

QStringList gitArguments(const QStringList &arguments, bool proxyEnabled,
                         const QString &proxyUrl) {
    if (!proxyEnabled) return arguments;
    const QUrl proxy(proxyUrl.trimmed());
    if ((proxy.scheme() != "http" && proxy.scheme() != "https") || proxy.host().isEmpty())
        return arguments;

    QString normalizedProxyUrl = proxy.toString();
    if (normalizedProxyUrl.endsWith('/')) normalizedProxyUrl.chop(1);
    return QStringList{"-c", "http.proxy=" + normalizedProxyUrl} + arguments;
}

QStringList requirementFiles(const QString &pluginPath) {
    return QDir(pluginPath).entryList({"requirements.txt", "requirements*.txt"},
                                      QDir::Files, QDir::Name);
}

bool isGitRepository(const QString &pluginPath) {
    return QFileInfo(QDir(pluginPath).filePath(".git")).exists();
}

}
