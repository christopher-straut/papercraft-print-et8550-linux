#include "commands.h"

#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>

namespace Commands {

namespace {

void useEnglish(QProcess &process)
{
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert("LC_ALL", "C");
    process.setProcessEnvironment(environment);
}

void start(QProcess &process, const QString &program, const QStringList &arguments)
{
    process.start(program, arguments, QIODevice::ReadOnly);
    if (!process.waitForStarted(-1))
        throw PrintProblem(QString("The program %1 could not be started. Install the package %2.")
                               .arg(program, packageOf(program)));
}

QString run(const QString &program, const QStringList &arguments, bool english, int seconds)
{
    QProcess process;
    if (english) useEnglish(process);
    start(process, program, arguments);
    // Both are read while the program runs: a full pipe would make the program wait for ever.
    if (!process.waitForFinished(seconds > 0 ? seconds * 1000 : -1) && process.state() != QProcess::NotRunning) {
        process.kill();
        process.waitForFinished(5000);
        auto counted = [](int count, const QString &unit) { return QString("%1 %2%3").arg(count).arg(unit, count == 1 ? "" : "s"); };
        QString time = seconds % 60 == 0 ? counted(seconds / 60, "minute") : counted(seconds, "second");
        throw PrintProblem(QString("The program %1 gave no answer for %2, so the app stopped waiting.%3")
                               .arg(program, time, packageOf(program) == "cups-client" ? " The printer system, CUPS, may be stuck." : ""));
    }
    QString output = QString::fromUtf8(process.readAllStandardOutput());
    QString complaint = QString::fromUtf8(process.readAllStandardError()).trimmed();
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        if (complaint.isEmpty()) throw PrintProblem(QString("%1 failed.").arg(program));
        // lp, lpstat and lpoptions start what they say with their own name: once is enough.
        throw PrintProblem(complaint.startsWith(program + ":") ? complaint : QString("%1: %2").arg(program, complaint));
    }
    return output;
}

} // namespace

QString run(const QString &program, const QStringList &arguments) { return run(program, arguments, false, timeLimit(program)); }

QString run(const QString &program, const QStringList &arguments, int seconds) { return run(program, arguments, false, seconds); }

QString runInEnglish(const QString &program, const QStringList &arguments)
{
    return run(program, arguments, true, timeLimit(program));
}

QString printedBy(const QString &program, const QStringList &arguments)
{
    QProcess process;
    useEnglish(process);
    process.setProcessChannelMode(QProcess::MergedChannels);
    start(process, program, arguments);
    // Help is a screenful that a program prints at once.
    if (!process.waitForFinished(30000) && process.state() != QProcess::NotRunning) {
        process.kill();
        process.waitForFinished(5000);
    }
    return QString::fromUtf8(process.readAllStandardOutput());
}

int timeLimit(const QString &program)
{
    if (program == "lp") return 300;
    return packageOf(program) == "cups-client" ? 30 : 0;
}

bool isInstalled(const QString &program)
{
    const QStringList folders = qEnvironmentVariable("PATH").split(':', Qt::SkipEmptyParts);
    return std::any_of(folders.begin(), folders.end(),
        [&](const QString &folder) { return QFileInfo::exists(folder + "/" + program); });
}

QString packageOf(const QString &program)
{
    if (program == "lp" || program == "lpstat" || program == "lpoptions") return "cups-client";
    if (program == "heif-dec") return "libheif-examples";
    return "poppler-utils";
}

} // namespace Commands
