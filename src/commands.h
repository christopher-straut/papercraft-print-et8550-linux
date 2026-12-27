#pragma once

#include <QString>
#include <QStringList>
#include <stdexcept>

/// Something went wrong that the message explains to the person printing.
class PrintProblem : public std::runtime_error {
public:
    explicit PrintProblem(const QString &message) : std::runtime_error(message.toStdString()), m_message(message) {}
    const QString &message() const { return m_message; }

private:
    QString m_message;
};

namespace Commands {

/// Runs a program to its end and returns what it printed. Waits, so call it away from the window. Waits for
/// timeLimit(program) seconds at most, then ends the program and throws PrintProblem.
QString run(const QString &program, const QStringList &arguments);

/// The same, waiting for seconds at most; 0 waits however long the program takes.
QString run(const QString &program, const QStringList &arguments, int seconds);

/// Runs a program in English, for an answer that is read rather than shown.
QString runInEnglish(const QString &program, const QStringList &arguments);

/// Runs a program to its end and returns everything it printed, complaints too, however it ended: for a
/// program's help, which says what the installed version can do. Throws PrintProblem when the program can't start.
QString printedBy(const QString &program, const QStringList &arguments);

/// How many seconds the app waits for a program. The CUPS programs answer at once while CUPS works: lpstat and
/// lpoptions get half a minute, and lp, which hands CUPS a whole page, gets five minutes. A program that draws
/// a page takes as long as the page needs: 0, no limit.
int timeLimit(const QString &program);

/// Whether a program is in one of the folders programs are started from.
bool isInstalled(const QString &program);

/// The Debian package each program the app runs comes in.
QString packageOf(const QString &program);

} // namespace Commands
