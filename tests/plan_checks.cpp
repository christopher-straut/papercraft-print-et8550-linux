// The rules for the printing plan: the sheets of paper the pages print on and in which order, the steps
// and the runs that print without stopping, progress, the print settings each page prints with, and the
// plan kept between runs of the app. The two sides of a sheet of paper stay together.

#include "commands.h"
#include "plan.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTest>

namespace {

using State = PrintPlan::State;
using SheetOfPaper = PrintPlan::SheetOfPaper;

Profile paper(const QString &size, bool borderless = false, const QString &type = "PSGLOS_HIGH")
{
    Profile settings;
    settings.paper = type;
    settings.size = size;
    settings.borderless = borderless;
    settings.repair();
    return settings;
}

/// Every page of each run, run by run, as "1 2 | 3".
QString runsOf(const PrintPlan &plan)
{
    QList<PrintPlan::Step> steps = plan.steps();
    QStringList runs;
    for (const PrintPlan::Run &run : plan.runs()) {
        QStringList pages;
        for (int i = run.first; i < run.first + run.count; i++) pages << QString::number(steps[i].page);
        runs << pages.join(' ');
    }
    return runs.join(" | ");
}

/// The sheets of paper, as "1+2 3 5+6".
QString layoutOf(const PrintPlan &plan)
{
    QStringList sheets;
    for (const SheetOfPaper &sheet : plan.sheets())
        sheets << (sheet.twoSided() ? QString("%1+%2").arg(sheet.front).arg(sheet.back) : QString::number(sheet.front));
    return sheets.join(' ');
}

bool samePlan(const PrintPlan &a, const PrintPlan &b)
{
    if (a.pageCount() != b.pageCount() || a.copies() != b.copies() || a.shrinks() != b.shrinks() || a.sheets() != b.sheets()) return false;
    if (a.steps() != b.steps() || a.paperCount() != b.paperCount()) return false;
    for (int i = 0; i < a.paperCount(); i++)
        if (!a.paper(i).sameSettings(b.paper(i))) return false;
    return a.leftOut() == b.leftOut();
}

} // namespace

class PlanChecks : public QObject {
    Q_OBJECT

    QTemporaryDir m_config;

    /// A file that exists, for a plan to be kept for.
    QString file(const QString &name)
    {
        QString path = m_config.path() + "/" + name;
        QFile made(path);
        made.open(QIODevice::WriteOnly);
        return path;
    }

private slots:
    void initTestCase() { qputenv("XDG_CONFIG_HOME", m_config.path().toUtf8()); }

    // ---- The sheets of paper, and their order

    void aNewPlanPrintsEveryPageOnOneSideInOrder()
    {
        PrintPlan plan(5, paper("Letter"));
        QCOMPARE(layoutOf(plan), QString("1 2 3 4 5"));
        QCOMPARE(plan.pages(), QList<int>({1, 2, 3, 4, 5}));
        QVERIFY(plan.leftOut().isEmpty());
        QVERIFY(plan.sides().isEmpty());
        QVERIFY(!plan.anyTwoSided());
        QCOMPARE(plan.steps().size(), 5);
        for (int i = 0; i < 5; i++)
            QCOMPARE(plan.steps()[i], (PrintPlan::Step{i + 1, false, false, i, 0, State::ToDo}));
        // Every page on the same print settings prints in one run, as one press of Print did.
        QCOMPARE(runsOf(plan), QString("1 2 3 4 5"));
        QCOMPARE(plan.currentRun(), std::optional<int>(0));
        QCOMPARE(plan.copies(), 1);
        QCOMPARE(plan.groupCount(), 1);
        QVERIFY(!plan.hasStarted() && !plan.isFinished());
        QCOMPARE(plan.sheetOf(3), 2);
        QCOMPARE(plan.sheetOf(6), -1);
    }

    void everyPageOnBothSidesPairsPagesThatFollowEachOther()
    {
        PrintPlan plan(5, paper("Letter"));
        QVERIFY(!plan.isEveryPageOnBothSides());
        plan.everyPageOnBothSides();
        QCOMPARE(layoutOf(plan), QString("1+2 3+4 5"));
        QVERIFY(plan.isEveryPageOnBothSides());
        QCOMPARE(plan.sides(), bothSidesOf(5));
        QList<PrintPlan::Step> expected{{1, false, true, 0, 0, State::ToDo}, {2, true, true, 0, 0, State::ToDo},
            {3, false, true, 1, 0, State::ToDo}, {4, true, true, 1, 0, State::ToDo}, {5, false, false, 2, 0, State::ToDo}};
        QCOMPARE(plan.steps(), expected);
        // Each side of a sheet printed on both sides is a run of its own.
        QCOMPARE(runsOf(plan), QString("1 | 2 | 3 | 4 | 5"));
        plan.everyPageOnOneSide();
        QCOMPARE(layoutOf(plan), QString("1 2 3 4 5"));
        // Pages pair in printing order, and only with the page after them.
        plan.move(2, -2);
        plan.move(3, -2);
        QCOMPARE(layoutOf(plan), QString("3 4 1 2 5"));
        plan.everyPageOnBothSides();
        QCOMPARE(layoutOf(plan), QString("3+4 1+2 5"));
        plan.everyPageOnOneSide();
        plan.move(1, -1);
        plan.leaveOut(3);
        QCOMPARE(layoutOf(plan), QString("4 3 1 5"));
        plan.everyPageOnBothSides();
        QCOMPARE(layoutOf(plan), QString("4 3 1 5"));
        QVERIFY(plan.isEveryPageOnBothSides());
        QCOMPARE(plan.leftOut(), QList<int>({2}));
        // A page by itself is on both sides as much as it can be.
        PrintPlan one(1, paper("Letter"));
        QVERIFY(one.isEveryPageOnBothSides());
    }

    void theNextPageGoesOnTheBack()
    {
        PrintPlan plan(6, paper("Letter"));
        QVERIFY(plan.canPutNextOnBack(0));
        QVERIFY(!plan.canPutNextOnBack(5));  // the last page has no page after it
        QVERIFY(!plan.canPutNextOnBack(6));
        QVERIFY(!plan.canPutNextOnBack(-1));
        // From a sheet of its own.
        plan.putNextOnBack(0);
        QCOMPARE(layoutOf(plan), QString("1+2 3 4 5 6"));
        QVERIFY(!plan.canPutNextOnBack(0));
        // From the front of a sheet printed on both sides: the back there gets a sheet of its own, in place.
        plan.putNextOnBack(2);
        plan.putNextOnBack(4);
        QCOMPARE(layoutOf(plan), QString("1+2 3 4+5 6"));
        plan.putNextOnBack(1);
        QCOMPARE(layoutOf(plan), QString("1+2 3+4 5 6"));
        // From a sheet earlier in the order.
        plan.everyPageOnOneSide();
        plan.move(5, -5);
        QCOMPARE(layoutOf(plan), QString("6 1 2 3 4 5"));
        plan.move(5, -5);
        QCOMPARE(layoutOf(plan), QString("5 6 1 2 3 4"));
        plan.putNextOnBack(5);
        QCOMPARE(layoutOf(plan), QString("6 1 2 3 4+5"));
        // From the pages left out, to do again.
        plan.setState(2, State::Done);
        plan.leaveOut(2);
        plan.putNextOnBack(1);
        QCOMPARE(layoutOf(plan), QString("6 1+2 3 4+5"));
        QCOMPARE(plan.state(2), State::ToDo);
        // A back prints with its front's settings.
        plan.everyPageOnOneSide();
        plan.setPaperOf({3}, paper("USB"));
        plan.putNextOnBack(plan.sheetOf(2));
        QCOMPARE(plan.paperOf(3), plan.paperOf(2));
        QCOMPARE(plan.paperCount(), 1);
    }

    void aBackGetsASheetOfItsOwn()
    {
        PrintPlan plan(4, paper("Letter"));
        plan.everyPageOnBothSides();
        plan.giveBackItsOwnSheet(0);
        QCOMPARE(layoutOf(plan), QString("1 2 3+4"));
        plan.giveBackItsOwnSheet(0);  // printed on one side: nothing changes
        plan.giveBackItsOwnSheet(9);
        QCOMPARE(layoutOf(plan), QString("1 2 3+4"));
    }

    void sheetsMoveEarlierAndLater()
    {
        PrintPlan plan(5, paper("Letter"));
        plan.everyPageOnBothSides();
        QVERIFY(!plan.canMove(0, -1));
        QVERIFY(!plan.canMove(2, 1));
        QVERIFY(plan.canMove(2, -2));
        QVERIFY(!plan.canMove(2, -3));
        QVERIFY(!plan.canMove(1, 0));
        QVERIFY(!plan.canMove(-1, 1));
        plan.move(2, -2);
        QCOMPARE(layoutOf(plan), QString("5 1+2 3+4"));
        QCOMPARE(plan.steps().first(), (PrintPlan::Step{5, false, false, 0, 0, State::ToDo}));
        plan.move(0, 5);  // can't: nothing changes
        QCOMPARE(layoutOf(plan), QString("5 1+2 3+4"));
    }

    void sheetsAreLeftOutAndPutBack()
    {
        PrintPlan plan(5, paper("Letter"));
        plan.everyPageOnBothSides();
        plan.leaveOut(1);
        QCOMPARE(layoutOf(plan), QString("1+2 5"));
        QCOMPARE(plan.leftOut(), QList<int>({3, 4}));
        QVERIFY(!plan.isPrinting(4));
        // A page put back gets a sheet of its own, before the first sheet with a later front.
        plan.setState(4, State::Done);
        plan.putBack(4);
        QCOMPARE(layoutOf(plan), QString("1+2 4 5"));
        QCOMPARE(plan.state(4), State::ToDo);
        plan.putBack(4);  // already printing
        plan.putBack(0);
        plan.putBack(6);
        QCOMPARE(layoutOf(plan), QString("1+2 4 5"));
        plan.move(2, -2);
        plan.putBack(3);
        QCOMPARE(layoutOf(plan), QString("3 5 1+2 4"));
        // The last sheet of paper stays.
        plan.leaveOut(0);
        plan.leaveOut(0);
        plan.leaveOut(0);
        QCOMPARE(layoutOf(plan), QString("4"));
        QVERIFY(!plan.canLeaveOut(0));
        plan.leaveOut(0);
        QCOMPARE(layoutOf(plan), QString("4"));
        QVERIFY(!plan.canLeaveOut(1));
    }

    void sheetsOnOneSideAndBothSidesMix()
    {
        PrintPlan plan(6, paper("Letter"));
        plan.putNextOnBack(0);
        plan.putNextOnBack(3);
        QCOMPARE(layoutOf(plan), QString("1+2 3 4 5+6"));
        QCOMPARE(runsOf(plan), QString("1 | 2 | 3 4 | 5 | 6"));
        Sides expected{{1, 2}, {2, 1}, {5, 6}, {6, 5}};
        QCOMPARE(plan.sides(), expected);
        QVERIFY(isBack(plan.sides(), 6) && !isBack(plan.sides(), 5) && !isBack(plan.sides(), 3));
    }

    // ---- Progress

    void printingGoesOnWithTheFirstRunWithAStepToDo()
    {
        PrintPlan plan(4, paper("Letter"));
        plan.setState(1, State::Done);
        plan.setState(2, State::Done);
        QVERIFY(plan.hasStarted());
        QCOMPARE(plan.currentRun(), std::optional<int>(0));
        QList<PrintPlan::Step> left = plan.toDo(plan.runs()[0]);
        QCOMPARE(left.size(), 2);
        QCOMPARE(left[0].page, 3);
        QCOMPARE(left[1].page, 4);
        plan.setState(3, State::Skipped);
        plan.setState(4, State::Done);
        QCOMPARE(plan.currentRun(), std::nullopt);
        QVERIFY(plan.isFinished());
        // Printing a page again puts it back to do.
        plan.setState(2, State::ToDo);
        QCOMPARE(plan.currentRun(), std::optional<int>(0));
        QCOMPARE(plan.toDo(plan.runs()[0]).size(), 1);
        QVERIFY(!plan.isFinished());
        plan.startOver();
        QVERIFY(!plan.hasStarted());
        QCOMPARE(plan.toDo(plan.runs()[0]).size(), 4);
        plan.setState(9, State::Done);  // no such page
        QVERIFY(!plan.hasStarted());
    }

    void onBothSidesTheNextSideIsTheRun()
    {
        PrintPlan plan(4, paper("Letter"));
        plan.everyPageOnBothSides();
        plan.setState(1, State::Done);
        QCOMPARE(plan.currentRun(), std::optional<int>(1));
        QCOMPARE(plan.toDo(plan.runs()[1]).first(), (PrintPlan::Step{2, true, true, 0, 0, State::ToDo}));
        plan.setState(2, State::Skipped);
        QCOMPARE(plan.currentRun(), std::optional<int>(2));
    }

    void aPageLeftOutDoesntCountTowardProgress()
    {
        PrintPlan plan(3, paper("Letter"));
        plan.setState(3, State::Done);
        plan.leaveOut(2);
        QVERIFY(!plan.hasStarted());
        plan.setState(1, State::Done);
        plan.setState(2, State::Done);
        QVERIFY(plan.isFinished());
    }

    // ---- Print settings

    void pagesCanPrintWithSettingsOfTheirOwn()
    {
        PrintPlan plan(5, paper("Letter"));
        Profile tabloid = paper("USB");
        QCOMPARE(plan.setPaperOf({3}, tabloid), 1);
        QCOMPARE(plan.paperCount(), 2);
        QCOMPARE(plan.groupCount(), 2);
        QCOMPARE(plan.paperOf(3), 1);
        QVERIFY(plan.paper(1).sameSettings(tabloid));
        QCOMPARE(runsOf(plan), QString("1 2 | 3 | 4 5"));
        QCOMPARE(plan.pagesOn(1), QList<int>({3}));
        QCOMPARE(plan.pagesOn(0), QList<int>({1, 2, 4, 5}));
        // Pages with the same settings next to each other print in one run.
        QCOMPARE(plan.setPaperOf({5}, tabloid), 2);
        plan.move(4, -1);
        QCOMPARE(runsOf(plan), QString("1 2 | 3 | 5 | 4"));
        // Settings that are the same stay apart until they're joined, and then become one.
        QCOMPARE(plan.paperCount(), 3);
        QCOMPARE(plan.joinSamePapers(), -1);
        QCOMPARE(plan.paperCount(), 2);
        QCOMPARE(runsOf(plan), QString("1 2 | 3 5 | 4"));
        plan.setPaper(1, paper("Letter"));
        QCOMPARE(plan.paperCount(), 2);
        QCOMPARE(runsOf(plan), QString("1 2 | 3 5 | 4"));
        plan.joinSamePapers();
        QCOMPARE(plan.paperCount(), 1);
        QCOMPARE(runsOf(plan), QString("1 2 3 5 4"));
        // Settings no page prints with go.
        plan.setPaperOf({2}, tabloid);
        plan.setPaperOf({2}, paper("Letter"));
        QCOMPARE(plan.paperCount(), 2);
        plan.joinSamePapers();
        QCOMPARE(plan.paperCount(), 1);
        plan.setPaperOf({4}, tabloid);
        plan.setOnePaper(paper("A4"));
        QCOMPARE(plan.paperCount(), 1);
        QCOMPARE(plan.paper(0).size, QString("A4"));
        QCOMPARE(plan.paperOf(4), 0);
        plan.setPaper(5, tabloid);  // no such settings
        QCOMPARE(plan.paperCount(), 1);
    }

    void settingsBeingChangedStayApart()
    {
        PrintPlan plan(4, paper("Letter"));
        int other = plan.setPaperOf({3, 4}, paper("Letter"));
        QCOMPARE(other, 1);
        QCOMPARE(plan.joinSamePapers(other), 1);
        QCOMPARE(plan.groupCount(), 2);
        // Once they're no longer being changed, they join the first again.
        QCOMPARE(plan.joinSamePapers(), -1);
        QCOMPARE(plan.paperCount(), 1);
        // Other settings join the first, but not the ones kept apart.
        int two = plan.setPaperOf({2}, paper("Letter"));
        QCOMPARE(two, 1);
        QCOMPARE(plan.setPaperOf({4}, paper("Letter")), 2);
        QCOMPARE(plan.paperCount(), 3);
        QCOMPARE(plan.joinSamePapers(two), 1);
        QCOMPARE(plan.paperCount(), 2);
        QCOMPARE(plan.pagesOn(0), QList<int>({1, 3, 4}));
        QCOMPARE(plan.pagesOn(1), QList<int>({2}));
    }

    void settingsAreInTheOrderTheirFirstPagePrints()
    {
        PrintPlan plan(4, paper("Letter"));
        // Pages taken from the start of the first settings come first.
        QCOMPARE(plan.setPaperOf({1, 2}, paper("USB")), 0);
        QCOMPARE(plan.paper(0).size, QString("USB"));
        QCOMPARE(plan.pagesOn(1), QList<int>({3, 4}));
        plan.move(2, -2);
        QCOMPARE(plan.paper(0).size, QString("Letter"));
        QCOMPARE(plan.pagesOn(0), QList<int>({3, 4}));
        // Settings only pages left out print with come last, and aren't a group.
        plan.leaveOut(plan.sheetOf(1));
        plan.leaveOut(plan.sheetOf(2));
        QCOMPARE(plan.groupCount(), 1);
        QCOMPARE(plan.paperCount(), 2);
        QCOMPARE(plan.paper(1).size, QString("USB"));
        plan.putBack(1);
        QCOMPARE(plan.paper(0).size, QString("USB"));
        QCOMPARE(plan.groupCount(), 2);
    }

    void bothSidesOfASheetShareTheirSettings()
    {
        PrintPlan plan(4, paper("Letter"));
        plan.everyPageOnBothSides();
        plan.setPaperOf({4}, paper("USB"));
        QCOMPARE(plan.paperOf(3), 1);
        QCOMPARE(plan.paperOf(4), 1);
        QCOMPARE(plan.paperOf(1), 0);
        QCOMPARE(runsOf(plan), QString("1 | 2 | 3 | 4"));
        // Pairing pages on different settings: the back takes its front's.
        plan.everyPageOnOneSide();
        plan.setPaperOf({2}, paper("A4"));
        plan.everyPageOnBothSides();
        QCOMPARE(plan.paperOf(2), plan.paperOf(1));
        plan.joinSamePapers();
        QCOMPARE(plan.paperCount(), 2);
    }

    // ---- Saving

    void aPlanReadsBackAsItWasWritten()
    {
        PrintPlan plan(7, paper("Letter"));
        plan.setCopies(3);
        plan.setShrinks(true);
        plan.move(5, -4);
        plan.leaveOut(plan.sheetOf(4));
        plan.setPaperOf({5}, paper("USB", true));
        plan.putNextOnBack(plan.sheetOf(2));
        plan.setState(1, State::Done);
        plan.setState(6, State::Skipped);
        std::optional<PrintPlan> back = PrintPlan::fromJson(plan.toJson(), 7);
        QVERIFY(back);
        QVERIFY(samePlan(*back, plan));
        QCOMPARE(back->paper(1).borderless, true);

        PrintPlan sides(5, paper("2L", true));
        sides.everyPageOnBothSides();
        sides.setPaperOf({3}, paper("Letter"));
        sides.move(2, -1);
        sides.setState(2, State::Done);
        back = PrintPlan::fromJson(sides.toJson(), 5);
        QVERIFY(back);
        QVERIFY(samePlan(*back, sides));
    }

    void aPlanThatDoesntFitIsntRead()
    {
        PrintPlan plan(4, paper("Letter"));
        plan.everyPageOnBothSides();
        QJsonObject good = plan.toJson();
        QVERIFY(PrintPlan::fromJson(good, 4));
        QVERIFY(!PrintPlan::fromJson(good, 5));  // a file with another number of pages
        QVERIFY(!PrintPlan::fromJson(QJsonObject(), 4));
        auto broken = [&](const QString &key, const QJsonValue &value) {
            QJsonObject json = good;
            json.insert(key, value);
            return !PrintPlan::fromJson(json, 4);
        };
        QVERIFY(broken("Sheets", QJsonArray({QJsonArray({1}), QJsonArray({1})})));
        QVERIFY(broken("Sheets", QJsonArray({QJsonArray({1, 2}), QJsonArray({2})})));
        QVERIFY(broken("Sheets", QJsonArray({QJsonArray({1, 3})})));  // a back that isn't the next page
        QVERIFY(broken("Sheets", QJsonArray({QJsonArray({4, 5})})));  // no page 5
        QVERIFY(broken("Sheets", QJsonArray({QJsonArray({0})})));
        QVERIFY(broken("Sheets", QJsonArray({QJsonArray()})));
        QVERIFY(broken("Sheets", QJsonArray({QJsonArray({1, 2, 3})})));
        QVERIFY(broken("Sheets", QJsonArray()));
        QVERIFY(broken("States", QJsonObject({{"2", "Printed"}})));
        QVERIFY(broken("States", QJsonObject({{"9", "Done"}})));
        QVERIFY(broken("Papers", QJsonArray()));
        QVERIFY(broken("PaperOf", QJsonObject({{"1", 4}})));
        QVERIFY(broken("PaperOf", QJsonObject({{"7", 0}})));
        // The two sides of a sheet of paper with different settings.
        QJsonObject twoPapers = good;
        twoPapers.insert("Papers", QJsonArray({profileToJson(paper("Letter")), profileToJson(paper("USB"))}));
        twoPapers.insert("PaperOf", QJsonObject({{"2", 1}}));
        QVERIFY(!PrintPlan::fromJson(twoPapers, 4));
        twoPapers.insert("PaperOf", QJsonObject({{"1", 1}, {"2", 1}}));
        std::optional<PrintPlan> read = PrintPlan::fromJson(twoPapers, 4);
        QVERIFY(read);
        QCOMPARE(read->paper(0).size, QString("USB"));  // in the order the pages print
        // Settings the driver doesn't know are put right, and copies stay within 1 to 99.
        QJsonObject odd = good;
        Profile unknown = paper("Letter");
        unknown.size = "Huge";
        odd.insert("Papers", QJsonArray({profileToJson(unknown)}));
        odd.insert("Copies", 500);
        std::optional<PrintPlan> fixed = PrintPlan::fromJson(odd, 4);
        QVERIFY(fixed);
        QCOMPARE(fixed->paper(0).size, Profile().size);
        QCOMPARE(fixed->copies(), 99);
    }

    void anUnfinishedPlanIsKeptForTheSameFile()
    {
        QDateTime written = QDateTime::currentDateTimeUtc();
        QString a = file("a.pdf"), b = file("b.pdf");
        PrintPlan plan(3, paper("Letter"));
        // Not started: nothing to go on with, and a page skipped isn't a page printed.
        PlanFile::save(a, written, plan);
        QVERIFY(!PlanFile::load(a, written, 3));
        plan.setState(2, State::Skipped);
        QVERIFY(!plan.hasStarted());
        PlanFile::save(a, written, plan);
        QVERIFY(!PlanFile::load(a, written, 3));
        plan.setState(1, State::Done);
        plan.setShrinks(true);
        PlanFile::save(a, written, plan);
        std::optional<PrintPlan> back = PlanFile::load(a, written, 3);
        QVERIFY(back);
        QVERIFY(samePlan(*back, plan));
        QVERIFY(back->shrinks());
        QVERIFY(!PlanFile::load(b, written, 3));            // another file
        QVERIFY(!PlanFile::load(a, written.addSecs(5), 3));  // the file changed
        QVERIFY(!PlanFile::load(a, written, 4));            // another number of pages
        // Each file keeps its own plan.
        PrintPlan other(2, paper("USB"));
        other.setState(1, State::Done);
        PlanFile::save(b, written, other);
        QVERIFY(PlanFile::load(a, written, 3));
        QVERIFY(PlanFile::load(b, written, 2));
        PlanFile::forget(b);
        QVERIFY(PlanFile::load(a, written, 3));
        QVERIFY(!PlanFile::load(b, written, 2));
        // A file that's gone loses its plan the next time a plan is kept.
        PlanFile::save(b, written, other);
        QFile::remove(a);
        PlanFile::save(b, written, other);
        QJsonObject kept = QJsonDocument::fromJson([] {
            QFile saved(PlanFile::path());
            return saved.open(QIODevice::ReadOnly) ? saved.readAll() : QByteArray();
        }()).object().value("Plans").toObject();
        QCOMPARE(kept.keys(), QStringList{b});
        a = file("a.pdf");
        // Finished: nothing to go on with.
        plan.setState(2, State::Done);
        plan.setState(3, State::Skipped);
        PlanFile::save(a, written, plan);
        QVERIFY(!PlanFile::load(a, written, 3));
        // Forgetting the last plan leaves nothing kept.
        plan.setState(3, State::ToDo);
        PlanFile::save(a, written, plan);
        PlanFile::forget(a);
        PlanFile::forget(b);
        QVERIFY(!QFile::exists(PlanFile::path()));
        PlanFile::forget(a);  // nothing kept: nothing happens
        PlanFile::save(a, written, plan);
        PlanFile::clear();
        QVERIFY(!QFile::exists(PlanFile::path()));
        QVERIFY(!PlanFile::load(a, written, 3));
        // A damaged file is no plan.
        QFile damaged(PlanFile::path());
        QVERIFY(damaged.open(QIODevice::WriteOnly));
        damaged.write("{not json");
        damaged.close();
        QVERIFY(!PlanFile::load(a, written, 3));
    }

    void aPlanThatCantBeSavedSaysSo()
    {
        QTemporaryDir locked;
        qputenv("XDG_CONFIG_HOME", (locked.path() + "/file-not-folder").toUtf8());
        QFile blocker(locked.path() + "/file-not-folder");
        QVERIFY(blocker.open(QIODevice::WriteOnly));
        blocker.close();
        try {
            PlanFile::save("/tmp/a.pdf", QDateTime::currentDateTimeUtc(), PrintPlan(1, paper("Letter")));
            QFAIL("the plan was saved");
        } catch (const PrintProblem &problem) {
            QVERIFY(problem.message().startsWith("The printing plan could not be saved."));
        }
        qputenv("XDG_CONFIG_HOME", m_config.path().toUtf8());
    }

    // ---- The plan prints what the print buttons printed

    void oneSidePrintsThePagesInOrder()
    {
        // Before: the checked pages, in page order, each with every copy, in one press.
        for (QList<int> checked : QList<QList<int>>{{1, 2, 3}, {2}, {1, 3}}) {
            PrintPlan plan(3, paper("Letter"));
            plan.setCopies(2);
            for (int page = 3; page >= 1; page--)
                if (!checked.contains(page)) plan.leaveOut(plan.sheetOf(page));
            QList<int> printed;
            std::optional<int> run = plan.currentRun();
            QCOMPARE(run, std::optional<int>(0));
            for (const PrintPlan::Step &step : plan.toDo(plan.runs()[*run])) printed << step.page;
            QCOMPARE(plan.runs().size(), 1);
            QCOMPARE(printed, checked);
            QCOMPARE(plan.copies(), 2);
        }
    }

    void bothSidesPrintsSheetBySheet()
    {
        // Before: front of sheet 1, back of sheet 1, front of sheet 2, … each press printed the next side.
        PrintPlan plan(5, paper("Letter"));
        plan.everyPageOnBothSides();
        QList<std::pair<int, bool>> printed;
        while (std::optional<int> run = plan.currentRun()) {
            QList<PrintPlan::Step> next = plan.toDo(plan.runs()[*run]);
            QCOMPARE(next.size(), 1);
            printed.append({next[0].page, next[0].back});
            plan.setState(next[0].page, State::Done);
        }
        QCOMPARE(printed, (QList<std::pair<int, bool>>{{1, false}, {2, true}, {3, false}, {4, true}, {5, false}}));
        QVERIFY(plan.isFinished());
    }

    // ---- The front and the back of a sheet match

    void aBackPrintedElsewherePrintsAgainWithItsFront()
    {
        // Pages 1 and 2 printed on sheets of their own, and page 1 is to print again.
        PrintPlan plan(4, paper("Letter"));
        plan.setState(1, State::Done);
        plan.setState(2, State::Done);
        plan.setState(1, State::ToDo);
        PrintPlan one = plan;
        plan.everyPageOnBothSides();
        QCOMPARE(plan.state(1), State::ToDo);
        QCOMPARE(plan.state(2), State::ToDo);
        one.putNextOnBack(0);
        QCOMPARE(layoutOf(one), QString("1+2 3 4"));
        QCOMPARE(one.state(2), State::ToDo);
        // A printed front keeps its state: its back goes on the sheet that printed.
        PrintPlan front(2, paper("Letter"));
        front.setState(1, State::Done);
        front.putNextOnBack(0);
        QCOMPARE(front.state(1), State::Done);
        QCOMPARE(front.state(2), State::ToDo);
    }

    void aFrontWaitingForItsBackPrintsAgainAfterAChange()
    {
        PrintPlan plan(7, paper("Letter"));
        plan.everyPageOnBothSides();
        int own = plan.setPaperOf({5}, paper("A4"));
        for (int page : {1, 2, 3, 5}) plan.setState(page, State::Done);
        PrintPlan all = plan;
        // Only the sheets with these settings: pages 5 and 6.
        plan.reprintFronts(own);
        QCOMPARE(plan.state(5), State::ToDo);
        QCOMPARE(plan.state(3), State::Done);
        // Every sheet. Pages 1 and 2 are both printed, and page 7 has no back.
        all.setState(7, State::Done);
        all.reprintFronts();
        QCOMPARE(all.state(1), State::Done);
        QCOMPARE(all.state(2), State::Done);
        QCOMPARE(all.state(3), State::ToDo);
        QCOMPARE(all.state(5), State::ToDo);
        QCOMPARE(all.state(7), State::Done);
    }

    void copiesSentBeforeAnErrorArentSentAgain()
    {
        PrintPlan plan(3, paper("Letter"));
        plan.setCopies(5);
        QCOMPARE(plan.copiesLeft(1), 5);
        plan.setCopiesSent(1, 3);
        QCOMPARE(plan.copiesLeft(1), 2);
        QCOMPARE(plan.copiesLeft(2), 5);
        plan.setCopies(5);  // no change
        QCOMPARE(plan.copiesLeft(1), 2);
        plan.setPaper(0, paper("Letter"));  // no change
        QCOMPARE(plan.copiesLeft(1), 2);
        PrintPlan copies = plan, settings = plan, shrunk = plan, done = plan, over = plan;
        copies.setCopies(4);
        QCOMPARE(copies.copiesLeft(1), 4);
        settings.setPaper(0, paper("A4"));
        QCOMPARE(settings.copiesLeft(1), 5);
        shrunk.setShrinks(true);
        QCOMPARE(shrunk.copiesLeft(1), 5);
        done.setState(1, State::Done);
        QCOMPARE(done.copiesSent(1), 0);
        over.startOver();
        QCOMPARE(over.copiesLeft(1), 5);
    }

    // ---- Where the paper goes in

    void sheetsOnBothSidesPrintFromTheRearPaperFeed()
    {
        Profile settings;
        settings.paper = "PLAIN_NORMAL";
        settings.source = "Cassette2";
        PrintPlan plan(5, settings);
        QVERIFY(!plan.hasTwoSided(0));
        QCOMPARE(plan.printsWith(0).source, QString("Cassette2"));

        // The last page is on one side, and prints on the same paper as the others.
        plan.everyPageOnBothSides();
        QVERIFY(plan.hasTwoSided(0));
        QCOMPARE(plan.printsWith(0).source, Et8550::RearFeed);
        QCOMPARE(plan.paper(0).source, QString("Cassette2"));

        // Pages with settings of their own go by their own sheets.
        int own = plan.setPaperOf({5}, settings);
        QCOMPARE(plan.printsWith(own).source, QString("Cassette2"));
        QCOMPARE(plan.printsWith(plan.paperOf(1)).source, Et8550::RearFeed);

        // Back on one side, the source chosen is back too. A plan kept between runs goes by the same rule.
        std::optional<PrintPlan> again = PrintPlan::fromJson(plan.toJson(), 5);
        QVERIFY(again);
        QCOMPARE(again->printsWith(again->paperOf(1)).source, Et8550::RearFeed);
        plan.everyPageOnOneSide();
        QCOMPARE(plan.printsWith(plan.paperOf(1)).source, QString("Cassette2"));

        settings.paper = "THICK1_HIGH";
        settings.repair();
        PrintPlan thick(2, settings);
        thick.everyPageOnBothSides();
        QCOMPARE(thick.printsWith(0).source, Et8550::Automatic);
    }
};

QTEST_GUILESS_MAIN(PlanChecks)
#include "plan_checks.moc"
