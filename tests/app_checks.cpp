// The app as a program: what it prints for a terminal, and how a copy started while another runs hands over
// its files. Runs with ctest, which names the app in $APP and the folder of stand-in programs in $STANDINS.
// Every copy started here gets folders of its own in place of the person's: for the desktop's files while
// the person is logged in (XDG_RUNTIME_DIR), where the lock and the socket are, and for the settings.

#include "onecopy.h"

#include <QDir>
#include <QFileInfo>
#include <QLockFile>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

class AppChecks : public QObject {
    Q_OBJECT

    QTemporaryDir m_runtime, m_settings, m_started;
    QString m_app, m_folder;

    /// What a copy of the app is started with. Without a desktop, nothing says where a window could go.
    QProcessEnvironment environment(bool desktop) const
    {
        QProcessEnvironment all = QProcessEnvironment::systemEnvironment();
        for (const char *name : {"DISPLAY", "WAYLAND_DISPLAY", "QT_QPA_PLATFORM", "XDG_ACTIVATION_TOKEN", "DESKTOP_STARTUP_ID"}) all.remove(name);
        if (desktop) all.insert("QT_QPA_PLATFORM", "offscreen");
        // Qt says so at length when no language is set, as on a computer set up by a program.
        all.insert("LC_ALL", "C.UTF-8");
        all.insert("XDG_RUNTIME_DIR", m_runtime.path());
        all.insert("XDG_CONFIG_HOME", m_settings.path());
        // A copy that shows its window looks for printers: the stand-ins answer, and the printer system isn't asked.
        all.insert("PATH", qEnvironmentVariable("STANDINS") + ":" + all.value("PATH"));
        all.remove("PRINTERS");
        return all;
    }

    struct Ended {
        bool ended = false;
        int status = -1;
        QString printed, complained;
    };
    Ended run(const QStringList &arguments, bool desktop)
    {
        QProcess copy;
        copy.setProcessEnvironment(environment(desktop));
        copy.setWorkingDirectory(m_folder);
        copy.start(m_app, arguments, QIODevice::ReadOnly);
        Ended ended;
        ended.ended = copy.waitForFinished(60000) && copy.exitStatus() == QProcess::NormalExit;
        if (!ended.ended) copy.kill();
        copy.waitForFinished(5000);
        ended.status = copy.exitCode();
        ended.printed = QString::fromUtf8(copy.readAllStandardOutput());
        ended.complained = QString::fromUtf8(copy.readAllStandardError());
        return ended;
    }
    /// Whether a copy has ended, waiting for it to end if it still runs. QProcess::waitForFinished says no
    /// for a copy that ended before the call.
    static bool hasEnded(QProcess &copy) { return copy.state() == QProcess::NotRunning || copy.waitForFinished(60000); }

    /// Starts a copy that may go on running.
    std::unique_ptr<QProcess> start(const QStringList &arguments, const QByteArray &token = {})
    {
        auto copy = std::make_unique<QProcess>();
        QProcessEnvironment with = environment(true);
        if (!token.isEmpty()) with.insert("XDG_ACTIVATION_TOKEN", QString::fromLatin1(token));
        copy->setProcessEnvironment(with);
        copy->setWorkingDirectory(m_folder);
        copy->start(m_app, arguments, QIODevice::ReadOnly);
        return copy;
    }

private slots:
    void initTestCase()
    {
        m_app = qEnvironmentVariable("APP");
        QVERIFY2(QFileInfo(m_app).isExecutable(), "APP doesn't name the app; ctest sets it");
        QVERIFY2(QFileInfo(qEnvironmentVariable("STANDINS") + "/lpstat").isExecutable(), "STANDINS doesn't name the stand-in programs; ctest sets it");
        QVERIFY(m_runtime.isValid() && m_settings.isValid() && m_started.isValid());
        // The folder for the person logged in is theirs alone; Qt takes no other.
        QVERIFY(QFile::setPermissions(m_runtime.path(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        qputenv("XDG_RUNTIME_DIR", m_runtime.path().toUtf8());
        // The folder the copies start in, as a program finds its own folder: with no link on the way.
        m_folder = QDir(m_started.path()).canonicalPath();
    }

    /// Words for a terminal need no desktop.
    void theVersionIsPrintedWithoutADesktop()
    {
        for (const char *option : {"--version", "-v"}) {
            Ended ended = run({option}, false);
            QVERIFY2(ended.ended, option);
            QCOMPARE(ended.status, 0);
            QCOMPARE(ended.printed, QString("papercraft-print-et8550 %1\n").arg(APP_VERSION));
            QCOMPARE(ended.complained, QString());
        }
    }

    void helpIsPrintedWithoutADesktop()
    {
        for (const char *option : {"--help", "-h"}) {
            Ended ended = run({option, "a.pdf"}, false);
            QVERIFY2(ended.ended, option);
            QCOMPARE(ended.status, 0);
            QVERIFY2(ended.printed.startsWith("Usage: "), qPrintable(ended.printed));
            QVERIFY(ended.printed.contains("[file...]"));
            QVERIFY(ended.printed.contains("Prints PDFs and photos on the Epson ET-8550 at their true size."));
            QVERIFY(ended.printed.contains("--version"));
            QVERIFY(ended.printed.contains("waiting list"));
        }
    }

    void anOptionTheAppDoesNotHaveIsNamed()
    {
        Ended ended = run({"--landscape", "a.pdf"}, true);
        QVERIFY(ended.ended);
        QCOMPARE(ended.status, 1);
        QCOMPARE(ended.printed, QString());
        QVERIFY2(ended.complained.contains("Unknown option 'landscape'."), qPrintable(ended.complained));
    }

    /// A copy started while another runs hands over its files, by their whole paths, and ends.
    void aCopyStartedLaterHandsItsFilesOver()
    {
        OneCopy first;
        QVERIFY(first.start({}, {}));
        QSignalSpy arrived(&first, &OneCopy::filesArrived);

        // A name without a folder is in the folder the copy started in, and ".." is worked out. After "--",
        // everything is a file.
        std::unique_ptr<QProcess> second = start({"a.pdf", "/somewhere/else/b.jpg", "sub/../c.png", "--", "--version"}, "token-1");
        QVERIFY(arrived.wait(60000));
        QVERIFY(hasEnded(*second));
        QCOMPARE(second->exitStatus(), QProcess::NormalExit);
        QCOMPARE(second->exitCode(), 0);
        QCOMPARE(arrived.size(), 1);
        QCOMPARE(arrived[0][0].toStringList(),
            (QStringList{m_folder + "/a.pdf", "/somewhere/else/b.jpg", m_folder + "/c.png", m_folder + "/--version"}));
        QCOMPARE(arrived[0][1].toByteArray(), QByteArray("token-1"));

        // Started with no file, a copy still reaches the first, which brings its window to the front.
        arrived.clear();
        std::unique_ptr<QProcess> third = start({});
        QVERIFY(arrived.wait(60000));
        QVERIFY(hasEnded(*third));
        QCOMPARE(third->exitCode(), 0);
        QCOMPARE(arrived[0][0].toStringList(), QStringList());
        QCOMPARE(arrived[0][1].toByteArray(), QByteArray());
    }

    /// Several files opened at once from a file manager can start a copy each.
    void copiesStartedAtOnceAllHandOver()
    {
        OneCopy first;
        QVERIFY(first.start({}, {}));
        QSignalSpy arrived(&first, &OneCopy::filesArrived);
        std::vector<std::unique_ptr<QProcess>> copies;
        for (int i = 1; i <= 4; i++) copies.push_back(start({QString("%1.pdf").arg(i)}));
        QTRY_COMPARE_WITH_TIMEOUT(arrived.size(), 4, 60000);
        QStringList files;
        for (const QList<QVariant> &each : arrived) files += each[0].toStringList();
        files.sort();
        QCOMPARE(files, (QStringList{m_folder + "/1.pdf", m_folder + "/2.pdf", m_folder + "/3.pdf", m_folder + "/4.pdf"}));
        for (const std::unique_ptr<QProcess> &copy : copies) {
            QVERIFY(hasEnded(*copy));
            QCOMPARE(copy->exitCode(), 0);
        }
    }

    /// The first copy has ended: the next one is the first, whatever the copy before it left behind.
    void theNextCopyIsFirstOnceTheFirstHasEnded()
    {
        {
            OneCopy first;
            QVERIFY(first.start({}, {}));
        }
        OneCopy next;
        QVERIFY(next.start({"a.pdf"}, {}));
        QSignalSpy arrived(&next, &OneCopy::filesArrived);
        std::unique_ptr<QProcess> later = start({"b.pdf"});
        QVERIFY(arrived.wait(60000));
        QVERIFY(hasEnded(*later));
        QCOMPARE(arrived[0][0].toStringList(), QStringList{m_folder + "/b.pdf"});
    }

    /// A copy that holds the lock and doesn't answer counts as not running: after five seconds, the copy
    /// started later shows its own window, so the person's file opens all the same.
    void aCopyThatDoesNotAnswerCountsAsNotRunning()
    {
        QLockFile held(m_runtime.path() + "/papercraft-print-et8550.lock");
        held.setStaleLockTime(0);
        QVERIFY(held.tryLock(0));
        QElapsedTimer timer;
        timer.start();
        std::unique_ptr<QProcess> later = start({"a.pdf"});
        // A copy that hands over, or fails, ends. This one goes on with a window of its own.
        QVERIFY(!later->waitForFinished(9000));
        QCOMPARE(later->state(), QProcess::Running);
        QVERIFY(timer.elapsed() >= 9000);
        later->terminate();
        if (!later->waitForFinished(10000)) later->kill();
        later->waitForFinished(5000);
    }
};

QTEST_GUILESS_MAIN(AppChecks)
#include "app_checks.moc"
