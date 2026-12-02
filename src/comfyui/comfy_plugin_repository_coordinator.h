#pragma once

#include <QObject>
#include <QSet>

class ComfyPluginRepositoryCoordinator final : public QObject {
    Q_OBJECT
public:
    explicit ComfyPluginRepositoryCoordinator(QObject *parent = nullptr);

    bool clone(const QString &cloneUrl, const QString &name, const QString &destination,
               bool proxyEnabled, const QString &proxyUrl);
    bool update(const QString &name, const QString &repositoryPath,
                bool proxyEnabled, const QString &proxyUrl);
    bool isUpdating(const QString &name) const;
    static bool removeDirectory(const QString &path);

signals:
    void cloneProgress(const QString &name, int percent, const QString &message);
    void cloneFinished(const QString &name, const QString &destination,
                       bool success, bool failedToStart, const QString &output);
    void updateProgress(const QString &name, const QString &output);
    void updateFinished(const QString &name, bool success, bool failedToStart,
                        const QString &output);

private:
    QSet<QString> updating_;
};
