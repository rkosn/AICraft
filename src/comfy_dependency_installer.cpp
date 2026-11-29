#include "comfy_dependency_installer.h"

#include <QProcess>
#include <QRegularExpression>
#include <QTimer>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

ComfyDependencyInstaller::ComfyDependencyInstaller(QObject *parent)
    : QObject(parent) {}

bool ComfyDependencyInstaller::start(const QString &name, const QString &program,
                                     const QStringList &arguments,
                                     const QString &workingDirectory) {
    if (name.isEmpty() || program.isEmpty() || processes_.contains(name)) return false;

    auto *process = new QProcess(this);
    process->setProgram(program);
    process->setArguments(arguments);
    process->setWorkingDirectory(workingDirectory);
    process->setProcessChannelMode(QProcess::SeparateChannels);
#ifdef Q_OS_WIN
    process->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) {
        args->flags |= CREATE_NO_WINDOW;
    });
#endif
    processes_.insert(name, process);
    outputByName_.insert(name, {});

    connect(process, &QProcess::readyReadStandardOutput, this,
            [this, name, process] { readOutput(name, process, false); });
    connect(process, &QProcess::readyReadStandardError, this,
            [this, name, process] { readOutput(name, process, true); });
    connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [this, name, process](int exitCode, QProcess::ExitStatus exitStatus) {
        readOutput(name, process, false);
        readOutput(name, process, true);
        finish(name, process, exitCode, exitStatus == QProcess::CrashExit);
    });
    connect(process, &QProcess::errorOccurred, this,
            [this, name, process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            finish(name, process, -1, true, true);
    });
    process->start();
    return true;
}

void ComfyDependencyInstaller::readOutput(const QString &name, QProcess *process,
                                          bool standardError) {
    const QByteArray bytes = standardError ? process->readAllStandardError()
                                           : process->readAllStandardOutput();
    if (bytes.isEmpty()) return;
    QString text = QString::fromLocal8Bit(bytes);
    text.remove(QRegularExpression("\\x1b\\[[0-?]*[ -/]*[@-~]"));
    QString &captured = outputByName_[name];
    captured += text;
    if (captured.size() > 16384) captured.remove(0, captured.size() - 16384);
    emit outputAvailable(name, text);
}

void ComfyDependencyInstaller::finish(const QString &name, QProcess *process,
                                      int exitCode, bool crashed,
                                      bool failedToStart) {
    if (process->property("completionHandled").toBool()) return;
    process->setProperty("completionHandled", true);
    const bool canceled = process->property("cancelRequested").toBool();
    const bool success = !failedToStart && !canceled && !crashed && exitCode == 0;
    const QString output = outputByName_.take(name).trimmed();
    if (processes_.value(name) == process) processes_.remove(name);
    process->deleteLater();
    emit processFinished(name, success, canceled, failedToStart,
                         success || canceled || failedToStart ? QString() : classifyFailure(output));
}

void ComfyDependencyInstaller::cancelAll() {
    for (QProcess *process : processes_) {
        if (!process || process->state() == QProcess::NotRunning) continue;
        process->setProperty("cancelRequested", true);
        process->terminate();
        QTimer::singleShot(1500, process, [process] {
            if (process->state() != QProcess::NotRunning) process->kill();
        });
    }
}

bool ComfyDependencyInstaller::isRunning(const QString &name) const {
    return processes_.contains(name);
}

int ComfyDependencyInstaller::activeCount() const {
    return processes_.size();
}

QString ComfyDependencyInstaller::classifyFailure(const QString &output) {
    const QString lower = output.toLower();
    if (lower.contains("no module named pip") || lower.contains("no module named 'pip'") || lower.contains("no module named \"pip\""))
        return "此 Python 环境未安装 pip，请先修复 pip 后重试。";
    if (lower.contains("no matching distribution found") || lower.contains("could not find a version that satisfies") || lower.contains("requires-python"))
        return "依赖版本与当前 Python 不兼容，或包源没有可用版本；请查看上方 pip 输出。";
    if (lower.contains("proxyerror") || lower.contains("name resolution") || lower.contains("temporary failure in name resolution") ||
        lower.contains("readtimeout") || lower.contains("connecttimeout") || lower.contains("connectionerror") ||
        lower.contains("sslerror") || lower.contains("connection reset") || lower.contains("network is unreachable"))
        return "无法连接 Python 包源，请检查网络、代理或包源地址。";
    if (lower.contains("winerror 5") || lower.contains("permissionerror") || lower.contains("access is denied") || lower.contains("permission denied"))
        return "当前权限不足，无法写入 ComfyUI Python 环境。";
    if (lower.contains("failed building wheel") || lower.contains("subprocess-exited-with-error") || lower.contains("microsoft visual c++"))
        return "依赖需要本地构建但构建失败，请查看上方 pip 输出中的缺失组件。";
    return "请查看上方 pip 输出和指定 Python 环境。";
}
