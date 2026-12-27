#pragma once

#include "dots.h"
#include "et8550.h"

#include <QList>
#include <QPoint>
#include <QString>
#include <optional>

/// How far the backs of sheets printed on both sides are moved to line up with the fronts, in tenths of a
/// millimeter, as seen on the back: sideways is right, or left when negative; lengthwise is down, or up.
struct BackOffset {
    /// The most a back can be moved, either way: less than the border the driver leaves white, and less than
    /// borderless printing runs past the paper.
    static constexpr int Most = 25;

    int sideways = 0;
    int lengthwise = 0;

    bool isNone() const { return sideways == 0 && lengthwise == 0; }
    /// The same, with neither number past the most a back can be moved.
    BackOffset limited() const;
    Shift shift() const;
    bool operator==(const BackOffset &) const = default;
};

/// The test page that shows how far to move the backs.
///
/// Gauge A measures sideways and gauge B lengthwise. Each has a mark for every offset, a tenth of a
/// millimeter apart, half of it on the front and half on the back, with its number on the front. The back
/// half of a mark is where that offset would put it. Held up to a light, the mark whose halves make one
/// straight line has the number that lines the backs up with the fronts. The gauges are the same whatever
/// offset the back is printed with, so the number read is always the number to enter.
///
/// The crosses in the corners are moved with the back, as artwork is: they show how well the fronts and
/// the backs line up with the offset the back was printed with, all over the page.
namespace Alignment {

/// A mark of a gauge: its offset, in tenths of a millimeter, and the point on the front where its halves meet.
struct Mark {
    int offset = 0;
    QPoint at;
};

/// Where everything is on a sheet, in dots from the paper's top left corner, as seen on the front.
struct Places {
    /// Gauge A: the front half of a mark goes up from its point, and the back half down.
    QList<Mark> sideways;
    /// Gauge B: the front half of a mark goes left from its point, and the back half right.
    QList<Mark> lengthwise;
    QList<QPoint> crosses;
};
Places places(const SheetSize &size);

/// How long half a mark is, in dots.
int halfMark();

/// The front of the test page, the size of the sheet. sheet names this sheet of paper on it, as "Sheet 2".
Dots front(const SheetSize &size, const QString &sheet = {});
/// The back of the test page, the size of the sheet, to be put on the sheet with this offset.
Dots back(const SheetSize &size, const BackOffset &offset);

/// How far out of line a back may be and still be fine, in tenths of a millimeter: the person can change it.
constexpr int UsualTolerance = 2;
/// Nobody reads a gauge closer than a tenth.
constexpr int LeastTolerance = 1;
constexpr int MostTolerance = 10;

/// What the numbers read from one gauge, one for each sheet of paper, say together.
struct Finding {
    enum Kind {
        /// Nothing was read yet.
        Nothing,
        /// One sheet has a number to use, and can't show whether the next sheets are off by as much.
        OneSheet,
        /// The backs already line up.
        LinedUp,
        /// One number brings every sheet within the tolerance.
        Agree,
        /// One number brings most sheets within the tolerance, and the others stay outside it.
        MostSheets,
        /// No number brings every sheet within the tolerance, and moving the backs still helps a lot.
        Helps,
        /// The sheets differ so much that no number helps.
        Scattered,
    };
    Kind kind = Nothing;
    /// The number to use, in tenths of a millimeter; nothing when no number helps.
    std::optional<int> number;
    /// How far off a back is with the backs left where they are, among the sheets read: at least and at most.
    int least = 0;
    int before = 0;
    /// How far off a back is at most with the number, and among the sheets it brings within the tolerance.
    int after = 0;
    int afterMost = 0;
    /// The sheets the number leaves outside the tolerance when it suits most, counting from 1, and the numbers
    /// read from them.
    QList<int> others;
    QList<int> othersRead;
    /// How many sheets there are to read, with or without a number so far.
    int sheets = 0;
    /// The way every sheet read is off: 1 or -1 as their numbers are, or 0 when they differ.
    int way = 0;
    int tolerance = UsualTolerance;
};

/// Works out what the numbers read from a gauge say. Every number counts as real: the printer and the paper vary
/// from sheet to sheet, so the number to use is the one that suits the most sheets, halfway between those farthest
/// apart. readings has one for each sheet, nothing where none was entered.
/// tolerance is how far out of line a back may be, in tenths of a millimeter.
Finding study(const QList<std::optional<int>> &readings, int tolerance = UsualTolerance);

/// A finding in words anyone can follow: how it looks first, then what is on the paper, and what the app does
/// about it. gauge is "A" or "B".
QString explain(const Finding &finding, const QString &gauge);
/// How to load the paper more evenly, for when the sheets differ.
QString loadingTip(bool thick);

/// An offset as the test page shows it: "+0.6", "0.0" or "-0.7".
QString number(int offset);

} // namespace Alignment
