#include "model_link.h"
#include <QUrlQuery>
#include <QFileInfo>
ModelLink parseModelLink(const QString &input) {
    ModelLink out;
    const QString text = input.trimmed();
    if (text.isEmpty()) { out.error = "请输入仓库标识或链接。"; return out; }
    if (!text.contains(QStringLiteral("://"))) {
        const auto parts = text.split('/');
        if (parts.size() != 2 || parts[0].isEmpty() || parts[1].isEmpty()) { out.error = "仓库标识格式应为组织名/仓库名。"; return out; }
        out.source = "Hugging Face"; out.kind = "repository"; out.identifier = text;
        out.url = QUrl("https://huggingface.co/" + text);
        return out;
    }
    out.url = QUrl::fromUserInput(text);
    if (!out.url.isValid() || (out.url.scheme() != "https" && out.url.scheme() != "http")) { out.error = "链接格式无效，仅支持 HTTP 或 HTTPS。"; return out; }
    const QString host = out.url.host().toLower();
    if (host == "huggingface.co" || host.endsWith(".hf.co")) out.source = "Hugging Face";
    else if (host == "modelscope.cn" || host.endsWith(".modelscope.cn")) out.source = "ModelScope";
    else if (host == "civitai.com" || host.endsWith(".civitai.com") || host == "civitai.red" || host.endsWith(".civitai.red")) out.source = "Civitai";
    else out.source = "直接链接";
    if (out.source == "Hugging Face") {
        const QStringList parts = out.url.path().split('/', Qt::SkipEmptyParts);
        const bool kindPrefix = parts.size() >= 3 && (parts[0] == "models" || parts[0] == "datasets" || parts[0] == "spaces");
        const bool repositoryFilePage = parts.size() >= 4 && (parts[2] == "tree" || parts[2] == "blob" || parts[2] == "resolve");
        if (repositoryFilePage && parts[2] != "tree") {
            out.identifier = parts[0] + "/" + parts[1];
            out.kind = "file";
            out.revision = parts[3];
            out.relativePath = parts.mid(4).join('/');
            out.fileName = QFileInfo(out.relativePath).fileName();
            return out;
        }
        if (parts.size() == 2 || kindPrefix || repositoryFilePage) {
            const int start = kindPrefix ? 1 : 0;
            out.identifier = parts[start] + "/" + parts[start + 1];
            out.kind = "repository";
            if (repositoryFilePage && parts[2] == "tree") out.revision = parts[3];
            return out;
        }
    }
    if (out.source == "Civitai") {
        const auto parts = out.url.path().split('/', Qt::SkipEmptyParts);
        if (parts.size() >= 4 && parts[0] == "api" && parts[1] == "download" && parts[2] == "models") {
            out.kind = "direct";
            out.identifier = parts[3];
            out.fileName = parts.size() > 4 ? QFileInfo(out.url.path()).fileName() : QString();
            return out;
        }
        if (parts.size() >= 2 && parts[0] == "models") {
            const QString versionId = QUrlQuery(out.url).queryItemValue("modelVersionId");
            out.kind = !versionId.isEmpty() ? "civitai version" : "civitai model";
            out.identifier = parts[1];
            if (out.kind == "civitai version") out.identifier += "/" + versionId;
            return out;
        }
    }
    if (out.source == "ModelScope") {
        const QStringList parts = out.url.path(QUrl::FullyDecoded).split('/', Qt::SkipEmptyParts);
        const int start = !parts.isEmpty() && parts[0] == "models" ? 1 : 0;
        if (parts.size() >= start + 2) {
            out.identifier = parts[start] + "/" + parts[start + 1];
            if (parts.size() >= start + 5 && parts[start + 2] == "file" &&
                parts[start + 3] == "view") {
                out.revision = parts[start + 4];
                out.relativePath = parts.mid(start + 5).join('/');
                QString normalized = out.relativePath;
                normalized.replace('\\', '/');
                bool unsafe = normalized.isEmpty() || normalized.startsWith('/') ||
                              normalized.contains(QChar::Null) ||
                              (normalized.size() > 1 && normalized[1] == ':');
                for (const QString &component : normalized.split('/', Qt::KeepEmptyParts))
                    unsafe = unsafe || component == "..";
                if (unsafe) {
                    out.error = "ModelScope 文件路径无效。";
                    return out;
                }
                out.kind = "file";
                out.fileName = QFileInfo(out.relativePath).fileName();
                return out;
            }
            if (parts.size() >= start + 4 && parts[start + 2] == "tree")
                out.revision = parts[start + 3];
            out.kind = "repository";
            return out;
        }
    }
    out.kind = out.source == "直接链接" ? "direct" : "web page";
    out.fileName = out.url.fileName();
    out.identifier = out.url.path();
    return out;
}
ModelLink withRepositoryPlatform(ModelLink link, const QString &selection) {
    if (link.kind == "repository" && (selection == "Hugging Face" || selection == "ModelScope"))
        link.source = selection;
    return link;
}

QString repositoryFallbackRevision(const QString &currentRevision, bool revisionWasExplicit) {
    return revisionWasExplicit ? currentRevision : QStringLiteral("main");
}
