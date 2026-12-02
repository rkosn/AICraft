#include "comfy_plugin_repository_coordinator.h"

#include "comfy_plugin_utils.h"

#include <QDir>
#include <QProcess>
#include <QRegularExpression>
#include <QSharedPointer>

ComfyPluginRepositoryCoordinator::ComfyPluginRepositoryCoordinator(QObject *parent)
    : QObject(parent) {}

bool ComfyPluginRepositoryCoordinator::clone(const QString &cloneUrl, const QString &name,
                                              const QString &destination, bool proxyEnabled,
                                              const QString &proxyUrl) {
    auto *process = new QProcess(this);
    process->setProgram("git");
    process->setArguments(ComfyPluginUtils::gitArguments(
        {"clone", "--depth", "1", "--progress", "--", cloneUrl, destination},
        proxyEnabled, proxyUrl));
    process->setProcessChannelMode(QProcess::SeparateChannels);
    const auto output = QSharedPointer<QString>::create();
    connect(process, &QProcess::readyReadStandardError, this, [this, process, output, name] {
        const QString text = QString::fromLocal8Bit(process->readAllStandardError());
        *output += text;
        static const QRegularExpression percentPattern("(\\d{1,3})%");
        auto match = percentPattern.globalMatch(text);
        int percent = -1;
        while (match.hasNext()) percent = match.next().captured(1).toInt();
        const QString message = text.section(QRegularExpression("[\\r\\n]"), -1).trimmed();
        if (percent >= 0 || !message.isEmpty()) emit cloneProgress(name, percent, message.left(64));
    });
    connect(process, &QProcess::errorOccurred, this,
            [this, process, name, destination, output](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) return;
        QDir(destination).removeRecursively();
        emit cloneFinished(name, destination, false, true, *output);
        process->deleteLater();
    });
    connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [this, process, name, destination, output](int code, QProcess::ExitStatus exitStatus) {
        *output += QString::fromLocal8Bit(process->readAllStandardError());
        const bool success = exitStatus == QProcess::NormalExit && code == 0;
        if (!success) QDir(destination).removeRecursively();
        emit cloneFinished(name, destination, success, false, output->trimmed());
        process->deleteLater();
    });
    process->start();
    return true;
}

bool ComfyPluginRepositoryCoordinator::update(const QString &name, const QString &repositoryPath,
                                                bool proxyEnabled, const QString &proxyUrl) {
    if (updating_.contains(name)) return false;
    updating_.insert(name);
    auto *process = new QProcess(this);
    process->setProgram("git");
    process->setArguments(ComfyPluginUtils::gitArguments(
        {"-C", repositoryPath, "pull", "--ff-only"}, proxyEnabled, proxyUrl));
    const auto output = QSharedPointer<QString>::create();
    connect(process, &QProcess::readyReadStandardOutput, this, [this, process, name, output] {
        const QString text = QString::fromLocal8Bit(process->readAllStandardOutput());
        if (text.isEmpty()) return;
        *output += text;
        emit updateProgress(name, text);
    });
    connect(process, &QProcess::readyReadStandardError, this, [this, process, name, output] {
        const QString text = QString::fromLocal8Bit(process->readAllStandardError());
        if (text.isEmpty()) return;
        *output += text;
        emit updateProgress(name, text);
    });
    connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [this, process, name, output](int code, QProcess::ExitStatus exitStatus) {
        updating_.remove(name);
        *output += QString::fromLocal8Bit(
            process->readAllStandardOutput() + process->readAllStandardError());
        emit updateFinished(name, exitStatus == QProcess::NormalExit && code == 0,
                            false, output->trimmed());
        process->deleteLater();
    });
    connect(process, &QProcess::errorOccurred, this,
            [this, process, name](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) return;
        updating_.remove(name);
        emit updateFinished(name, false, true, {});
        process->deleteLater();
    });
    process->start();
    return true;
}

bool ComfyPluginRepositoryCoordinator::isUpdating(const QString &name) const {
    return updating_.contains(name);
}

bool ComfyPluginRepositoryCoordinator::removeDirectory(const QString &path) {
    return QDir(path).removeRecursively();
}
