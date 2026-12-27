#include "printers.h"

#include "commands.h"
#include "et8550.h"

#include <QHash>

namespace {

/// Reads what lpoptions -p prints: name=value pairs split by spaces, where a value with spaces is in
/// quotes and a backslash keeps the character after it as it is.
QHash<QString, QString> details(const QString &text)
{
    QHash<QString, QString> found;
    QString word;
    QChar quote;
    for (qsizetype i = 0; i <= text.size(); i++) {
        QChar c = i < text.size() ? text[i] : QChar(' ');
        if (c == '\\' && i + 1 < text.size()) {
            word += text[++i];
        } else if (!quote.isNull() && c == quote) {
            quote = QChar();
        } else if (quote.isNull() && (c == '\'' || c == '"')) {
            quote = c;
        } else if (quote.isNull() && c.isSpace()) {
            if (word.isEmpty()) continue;
            qsizetype equals = word.indexOf('=');
            if (equals > 0) found.insert(word.left(equals), word.mid(equals + 1));
            word.clear();
        } else {
            word += c;
        }
    }
    return found;
}

/// Reads what lpoptions -l prints: a line for each option, "MediaType/Print Quality: PLAIN_HIGH
/// *PLAIN_DRAFT …", with a star on the code chosen now.
QHash<QString, QSet<QString>> lists(const QString &text)
{
    QHash<QString, QSet<QString>> found;
    for (const QString &line : text.split('\n', Qt::SkipEmptyParts)) {
        qsizetype colon = line.lastIndexOf(':');
        if (colon < 0) continue;
        qsizetype slash = line.indexOf('/'), firstColon = line.indexOf(':');
        qsizetype end = slash >= 0 ? std::min(slash, firstColon) : firstColon;
        QSet<QString> codes;
        for (QString code : line.mid(colon + 1).split(' ', Qt::SkipEmptyParts)) {
            while (code.startsWith('*')) code.remove(0, 1);
            codes.insert(code);
        }
        found.insert(line.left(end), codes);
    }
    return found;
}

} // namespace

namespace Printers {

PrinterSearch find()
{
    QString names;
    try {
        // With the printer system stopped, the list of printers is empty and nothing says why.
        if (Commands::runInEnglish("lpstat", {"-r"}).trimmed() != "scheduler is running")
            return {{}, false, "The list of printers could not be read. The printer system, CUPS, isn't running. "
                               "Papercraft Print ET-8550 looks for the printer again each time you come back to this window."};
        names = Commands::run("lpstat", {"-e"});
    } catch (const PrintProblem &problem) {
        return {{}, false, QString("The list of printers could not be read. %1").arg(problem.message())};
    }

    struct Found {
        QString name, description, version;
        std::optional<QSet<QString>> unlisted;
    };
    QList<Found> found;
    bool withoutDriver = false;
    for (QString name : names.split('\n', Qt::SkipEmptyParts)) {
        name = name.trimmed();
        if (name.isEmpty()) continue;
        QHash<QString, QString> about;
        try {
            about = details(Commands::run("lpoptions", {"-p", name}));
        } catch (const PrintProblem &) {
            continue;  // a printer that can't be asked about isn't one to print with
        }
        QString makeAndModel = about.value("printer-make-and-model");
        if (!Et8550::isThisModel(makeAndModel)) continue;
        std::optional<QString> version = Et8550::driverVersion(makeAndModel);
        if (!version) {
            withoutDriver = true;
            continue;
        }
        // When lpoptions can't get the lists from CUPS, lpoptions says so and prints no lists.
        QHash<QString, QSet<QString>> driverLists;
        try {
            driverLists = lists(Commands::run("lpoptions", {"-p", name, "-l"}));
        } catch (const PrintProblem &) {
        }
        std::optional<QSet<QString>> unlisted;
        if (!driverLists.isEmpty()) unlisted = Et8550::notListed(driverLists);
        found.append({name, about.value("printer-info"), *version, unlisted});
    }

    // A printer is shown by its description, unless that is empty or another printer's too.
    PrinterSearch search{{}, withoutDriver, {}};
    for (const Found &printer : found) {
        qsizetype same = std::count_if(found.begin(), found.end(),
            [&](const Found &other) { return other.description == printer.description; });
        bool unique = !printer.description.isEmpty() && same == 1;
        search.printers.append({printer.name, unique ? printer.description : printer.name, printer.version, printer.unlisted});
    }
    return search;
}

} // namespace Printers
