#pragma once

#include <QObject>
#include <QHash>
#include <QStringList>

class QProcess;

class ComfyDependencyInstaller final : public QObject {
    Q_OBJECT
public:
    explicit ComfyDependencyInstaller(QObject *parent = nullptr);

    bool start(const QString &name, const QString &program,
               const QStringList &arguments, const QString &workingDirectory);
    void cancelAll();
    bool isRunning(const QString &name) const;
    int activeCount() const;
    static QString classifyFailure(const QString &output);

signals:
    void outputAvailable(const QString &name, const QString &text);
    void processFinished(const QString &name, bool success, bool canceled,
                         bool failedToStart, const QString &failureSummary);

private:
    void readOutput(const QString &name, QProcess *process, bool standardError);
    void finish(const QString &name, QProcess *process, int exitCode,
                bool crashed, bool failedToStart = false);

    QHash<QString, QProcess*> processes_;
    QHash<QString, QString> outputByName_;
};
