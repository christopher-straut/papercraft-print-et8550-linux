// Draws a list of sheets and sends each one to lp, the way the app prints them. With a stand-in lp that
// keeps what it's given, the pages can be compared byte for byte with another version of the app.
//
//   render-cases cases.txt folder-with-the-files
//
// Each line of cases.txt: name|file|page|back|paper|size|borderless|whole|trimx|trimy, and |ink for another
// ink than Color. CASE is set to the name while that case is sent.

#include "commands.h"
#include "openfile.h"
#include "printer.h"
#include "profiles.h"

#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QTextStream>
#include <cstdio>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc != 3) {
        std::fprintf(stderr, "usage: render-cases cases.txt folder\n");
        return 2;
    }
    QFile list(argv[1]);
    if (!list.open(QIODevice::ReadOnly | QIODevice::Text)) return 2;
    QHash<QString, std::shared_ptr<OpenFile>> files;
    int failed = 0;
    QTextStream lines(&list);
    while (!lines.atEnd()) {
        QString line = lines.readLine().trimmed();
        if (line.isEmpty() || line.startsWith('#')) continue;
        QStringList part = line.split('|');
        QString name = part[0];
        try {
            QString path = QString(argv[2]) + "/" + part[1];
            if (!files.contains(path)) files.insert(path, OpenFile::open(path));
            Profile settings;
            settings.paper = part[4];
            settings.size = part[5];
            settings.borderless = part[6] == "1";
            if (part.size() > 10) settings.ink = part[10];
            settings.repair();
            SheetKey key{part[2].toInt(), part[3] == "1", settings.sheet(), Trim{part[7] == "1", part[8].toFloat(), part[9].toFloat()}};
            std::shared_ptr<const DrawnPage> drawn = files[path]->draw(key);
            qputenv("CASE", name.toUtf8());
            Printer::print(*drawn->dots, name, 1, settings, "x");
            std::printf("%s sent, cut off: %d\n", qPrintable(name), drawn->cutOff);
        } catch (const PrintProblem &problem) {
            std::printf("%s FAILED: %s\n", qPrintable(name), qPrintable(problem.message()));
            failed++;
        }
    }
    return failed == 0 ? 0 : 1;
}
