#pragma once
#include <QString>
#include <QUrl>
struct ModelLink {
    QString source;
    QString kind;
    QString identifier;
    QString fileName;
    QString revision;
    QString relativePath;
    QUrl url;
    QString error;
    bool valid() const { return error.isEmpty() && !url.isEmpty(); }
};
ModelLink parseModelLink(const QString &input);
ModelLink withRepositoryPlatform(ModelLink link, const QString &selection);
QString repositoryFallbackRevision(const QString &currentRevision, bool revisionWasExplicit);
