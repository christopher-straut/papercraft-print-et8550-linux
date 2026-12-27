#include "mainwindow.h"
#include "onecopy.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QIcon>
#include <QStringList>
#include <cstring>

namespace {

void nameApp()
{
    QCoreApplication::setApplicationName("papercraft-print-et8550");
    QCoreApplication::setApplicationVersion(APP_VERSION);
}

/// Whether help or the version is asked for: words for a terminal, which need no desktop.
bool asksForWords(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        if (!std::strcmp(argv[i], "--")) return false;  // files only from here on
        for (const char *word : {"-h", "--help", "--help-all", "-v", "--version"})
            if (!std::strcmp(argv[i], word)) return true;
    }
    return false;
}

/// Reads what was typed after the app's name, and answers the files to open, by their whole paths: a copy of
/// the app that runs already may have started in another folder. Help and the version are printed, and an
/// option the app doesn't have is named; the app ends there.
QStringList filesFrom(const QCoreApplication &app)
{
    QCommandLineParser parser;
    parser.setApplicationDescription("Prints PDFs and photos on the Epson ET-8550 at their true size.");
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument("file", "A PDF or a photo (JPG, PNG or HEIC) to open. With several files, the app opens the first "
                                         "and puts the others on its waiting list.", "[file...]");
    parser.process(app);
    QStringList files;
    for (const QString &file : parser.positionalArguments()) files << QFileInfo(file).absoluteFilePath();
    return files;
}

} // namespace

int main(int argc, char **argv)
{
    if (asksForWords(argc, argv)) {
        QCoreApplication words(argc, argv);
        nameApp();
        filesFrom(words);
        return 0;
    }

    // What the desktop gives a start of the app to bring a window to the front with. Qt takes it out of the
    // environment when the app starts.
    QByteArray token = qgetenv("XDG_ACTIVATION_TOKEN");
    QApplication app(argc, argv);
    nameApp();
    QApplication::setApplicationDisplayName("Papercraft Print ET-8550");
    QGuiApplication::setDesktopFileName("papercraft-print-et8550");
    QApplication::setWindowIcon(QIcon::fromTheme("papercraft-print-et8550", QIcon(":/papercraft-print-et8550.svg")));
    QStringList files = filesFrom(app);

    // Only one copy of the app runs: one started while a window is open hands its files to that window.
    OneCopy copy;
    if (!copy.start(files, token)) return 0;

    MainWindow window(files);
    QObject::connect(&copy, &OneCopy::filesArrived, &window, [&window](const QStringList &arrived, const QByteArray &token) {
        window.takeFiles(arrived);
        // The window comes to the front. Some desktops only let a window ask for attention, unless the window has
        // the token of the click that started the other copy.
        if (!token.isEmpty()) qputenv("XDG_ACTIVATION_TOKEN", token);
        window.setWindowState(window.windowState() & ~Qt::WindowMinimized);
        window.raise();
        window.activateWindow();
    });
    window.show();
    return app.exec();
}
