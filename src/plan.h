#pragma once

#include "openfile.h"
#include "profiles.h"

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <algorithm>
#include <optional>

/// The plan for printing an open file: the sheets of paper the pages print on, in printing order, the
/// print settings each page prints with, and how far printing has got. A sheet of paper carries one page
/// on one side, or a page on its front and the next page on its back; the two sides of a sheet of paper
/// always print with the same settings. Printing goes through the plan a run at a time: a run is the
/// steps that print one after another without stopping.
class PrintPlan {
public:
    enum class State { ToDo, Done, Skipped };

    /// A sheet of paper: a page on the front, and on a sheet printed on both sides the next page on the back.
    struct SheetOfPaper {
        int front = 1;
        /// The page on the back: always the page after the front. 0 on a sheet printed on one side.
        int back = 0;

        bool twoSided() const { return back != 0; }
        QList<int> pages() const { return back ? QList<int>{front, back} : QList<int>{front}; }
        bool operator==(const SheetOfPaper &) const = default;
    };

    /// One page to print.
    struct Step {
        int page = 1;
        /// The back of a sheet of paper printed on both sides.
        bool back = false;
        /// On a sheet of paper printed on both sides.
        bool twoSided = false;
        /// The sheet of paper, as an index into sheets().
        int sheet = 0;
        /// The print settings, as an index into the plan's papers.
        int paper = 0;
        State state = State::ToDo;

        bool operator==(const Step &) const = default;
    };

    /// Steps that print one after another without stopping: one side of a sheet of paper printed on both
    /// sides, or the pages on one side that follow one another with the same print settings.
    struct Run {
        /// The first step, as an index into steps().
        int first = 0;
        int count = 0;

        bool operator==(const Run &) const = default;
    };

    PrintPlan() = default;
    /// Every page of a file, in page order, each on one side of a sheet of paper of its own, with these
    /// print settings, one copy of each.
    PrintPlan(int pageCount, const Profile &paper);

    int pageCount() const { return m_pageCount; }
    int copies() const { return m_copies; }
    void setCopies(int copies);
    /// How many copies of a page still to print were sent before sending stopped with an error, so the next try
    /// sends only the rest. Forgotten with any change to the copies, the print settings or the page's state.
    int copiesSent(int page) const { return m_copiesSent.value(page); }
    void setCopiesSent(int page, int copies);
    int copiesLeft(int page) const { return m_copies - copiesSent(page); }
    /// Whether the pages print with Shrink pages to fit the paper on, so printing goes on at the same size.
    bool shrinks() const { return m_shrinks; }
    void setShrinks(bool shrinks);

    // ---- Layout

    /// The sheets of paper, in printing order.
    const QList<SheetOfPaper> &sheets() const { return m_sheets; }
    /// The pages that print, in the order they print.
    QList<int> pages() const;
    /// The pages left out, in page order.
    QList<int> leftOut() const;
    bool isPrinting(int page) const { return sheetOf(page) >= 0; }
    /// The sheet of paper a page prints on, as an index into sheets(); -1 for a page left out.
    int sheetOf(int page) const;
    /// The other side of each page printed on both sides.
    Sides sides() const;

    /// Whether the page after a sheet's front can go on its back: the sheet is printed on one side, and
    /// its front isn't the last page.
    bool canPutNextOnBack(int sheet) const;
    /// Puts the page after a sheet's front on its back, taking that page off the sheet of paper it was on
    /// (a page on the back of it gets a sheet of its own there) or back from the pages left out. The back
    /// prints with the front's print settings.
    void putNextOnBack(int sheet);
    /// Gives the back of a sheet of paper a sheet of its own, right after.
    void giveBackItsOwnSheet(int sheet);
    /// Whether a sheet of paper can move this many places, earlier (negative) or later.
    bool canMove(int sheet, int by) const;
    void move(int sheet, int by);
    /// Whether a sheet of paper can be left out: not the only one.
    bool canLeaveOut(int sheet) const { return sheet >= 0 && sheet < m_sheets.size() && m_sheets.size() > 1; }
    /// Leaves out both pages of a sheet of paper.
    void leaveOut(int sheet);
    /// Puts a page left out back, on a sheet of its own, before the first sheet of paper with a later front.
    void putBack(int page);
    /// Puts the pages that print on both sides, two pages that follow each other to a sheet of paper, going
    /// through them in printing order. A back prints with its front's print settings.
    void everyPageOnBothSides();
    /// Puts every page that prints on a sheet of paper of its own, in the same order.
    void everyPageOnOneSide();
    /// Whether some sheet of paper is printed on both sides.
    bool anyTwoSided() const;
    /// Whether everyPageOnBothSides would change nothing.
    bool isEveryPageOnBothSides() const;

    // ---- Steps and progress

    QList<Step> steps() const;
    QList<Run> runs() const;
    /// The run printing goes on with: the first with a step to do. Nothing when every step is done or
    /// skipped.
    std::optional<int> currentRun() const;
    /// The steps of a run still to do.
    QList<Step> toDo(const Run &run) const;
    State state(int page) const;
    void setState(int page, State state);
    /// Each sheet of paper whose front printed and whose back didn't starts again from its front, on a new sheet:
    /// after a change to how the pages print, the back wouldn't match the front. paper says whose sheets, as an
    /// index into the papers; -1 is every sheet.
    void reprintFronts(int paper = -1);
    /// Every step to do again, as before printing started.
    void startOver();
    /// Whether some page was sent to the printer.
    bool hasStarted() const;
    /// Whether there are steps, and none is left to do.
    bool isFinished() const;

    // ---- Print settings

    int paperCount() const { return int(m_papers.size()); }
    /// Some print settings, as chosen.
    const Profile &paper(int index) const { return m_papers[index]; }
    /// Some print settings, as their pages print: when any of the pages is on a sheet of paper printed on both
    /// sides, all of them print from the rear paper feed, whatever source was chosen. Printed sheets go back in
    /// there for their backs, and never in a cassette. Thick paper goes in its slot either way.
    Profile printsWith(int index) const;
    /// Whether some page that prints with these print settings is on a sheet of paper printed on both sides.
    bool hasTwoSided(int index) const;
    int paperOf(int page) const { return m_paperOf.value(page, 0); }
    /// The print settings that pages print with, as indexes into the papers, in the order their first
    /// page prints: one Print settings step for each. The papers are always in this order, followed by any
    /// that only pages left out print with.
    int groupCount() const;
    /// The pages that print with some print settings, in the order they print.
    QList<int> pagesOn(int paper) const;
    /// Changes some print settings. Settings that become the same as others stay apart until
    /// joinSamePapers.
    void setPaper(int index, const Profile &settings);
    /// Prints these pages, with the other sides of their sheets of paper, with print settings of their
    /// own. Answers the index of the new settings.
    int setPaperOf(const QList<int> &pages, const Profile &settings);
    /// Prints every page with the same print settings.
    void setOnePaper(const Profile &settings);
    /// Makes print settings that are the same one, but keep, which stays apart. Answers keep's index after.
    int joinSamePapers(int keep = -1);

    // ---- Saving

    QJsonObject toJson() const;
    /// A plan saved with toJson, checked; nothing when the plan doesn't fit a file of this many pages.
    static std::optional<PrintPlan> fromJson(const QJsonObject &json, int pageCount);

private:
    /// A back that printed on another sheet of paper prints again when its front is still to print.
    void reprintBacks();
    /// Forces each back to print with its front's settings, drops settings no page prints with, and puts
    /// the settings in the order their first page prints. Answers the new index of each old one (-1 for
    /// dropped).
    QList<int> orderPapers();
    /// Renumbers the papers: to says each old paper's new index; equal new indexes become one.
    void renumberPapers(const QList<int> &to, int count);

    int m_pageCount = 0;
    int m_copies = 1;
    bool m_shrinks = false;
    QList<SheetOfPaper> m_sheets;
    /// The state of each page; a page missing is to do.
    QHash<int, State> m_states;
    /// The copies sent of pages whose copies weren't all sent. Not saved.
    QHash<int, int> m_copiesSent;
    QList<Profile> m_papers{Profile{}};
    /// The print settings of each page; a page missing prints with the first.
    QHash<int, int> m_paperOf;
};

/// The plans for files whose printing started and didn't finish, kept between runs of the app, so printing
/// can go on where it stopped: one for each file.
namespace PlanFile {

/// Where the plans are kept: papercraft-print-et8550/plan.json in the settings folder.
QString path();
/// Keeps the plan for this file, as written at this time, beside the plans for other files that still
/// exist. Throws PrintProblem.
void save(const QString &file, const QDateTime &written, const PrintPlan &plan);
/// The plan kept for this file, when the file is the same as when the plan was kept, and printing had
/// started and not finished.
std::optional<PrintPlan> load(const QString &file, const QDateTime &written, int pageCount);
/// Forgets every plan kept.
void clear();
/// Forgets the plan kept for this file.
void forget(const QString &file);

} // namespace PlanFile
