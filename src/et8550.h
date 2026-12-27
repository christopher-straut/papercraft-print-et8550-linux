#pragma once

#include <QHash>
#include <QSet>
#include <QString>
#include <optional>
#include <vector>

struct Profile;

/// One setting of the Epson driver: the driver's own code, and the name shown.
struct Choice {
    QString code;
    QString name;
};

/// A size of paper, upright, in dots.
struct PaperSize {
    QString code;
    QString name;
    int width;
    int height;
};

/// How far something moves on the paper, in dots, as seen on the side being printed: right and down, or left
/// and up when negative.
struct Shift {
    int right = 0;
    int down = 0;

    bool operator==(const Shift &) const = default;
};

/// A distance at each edge of the paper, in dots.
struct Edges {
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;

    /// The same for a sheet lying on its side, which is turned clockwise to print.
    Edges sideways() const { return {top, right, bottom, left}; }
    /// The same distances around something that moved this far.
    Edges around(const Shift &moved) const
    {
        return {left + moved.right, top + moved.down, right - moved.right, bottom - moved.down};
    }
    bool operator==(const Edges &) const = default;
};

/// A sheet of paper in dots, upright. Code is the driver's name for the size, margin how much of each
/// edge stays white, and overrun how far borderless printing runs past the paper. backShift is how far the
/// backs of sheets printed on both sides are moved to line up with the fronts.
struct SheetSize {
    QString name;
    QString code;
    int width = 0;
    int height = 0;
    Edges margin;
    Edges overrun;
    Shift backShift;

    bool borderless() const { return margin == Edges{}; }

    /// One side of the sheet, with the edges as they are for that side. A back is moved with everything on it,
    /// so its artwork keeps its place on the paper, and the area the printer reaches lies the other way: a back
    /// moved right has less margin at the left and more at the right.
    SheetSize side(bool back) const
    {
        SheetSize one = *this;
        one.backShift = {};
        if (!back) return one;
        if (borderless()) one.overrun = overrun.around(backShift);
        else one.margin = margin.around({-backShift.right, -backShift.down});
        return one;
    }
    bool operator==(const SheetSize &) const = default;
};

size_t qHash(const SheetSize &size, size_t seed = 0);

/// What is particular to the Epson ET-8550 and its Linux driver (escpr2).
namespace Et8550 {

/// Epson's Linux driver, as the driver names itself in a printer's make and model.
inline const QString Driver = "epson-inkjet-printer-escpr2";

/// The version of the driver the margins, the overruns and the unlisted sizes were measured with.
inline const QString CheckedVersion = "1.2.44";

/// The only resolution the driver takes, on every paper.
constexpr int Dpi = 360;

/// The edges of the sheet the driver can't print on unless borderless: 8.4 points.
constexpr Edges Margin{42, 42, 42, 42};

inline const QString RearFeed = "RearPaperFeed";
/// Epson's driver picks the tray. Only thick paper prints this way: the driver has no setting for the rear
/// paper feed slot, and the printer asks for the sheet there.
inline const QString Automatic = "Auto";

const std::vector<Choice> &papers();
const std::vector<PaperSize> &sizes();
/// The paper sources a person chooses from. Papercraft paper goes in by hand, so the printer never picks the tray.
const std::vector<Choice> &sources();
/// Where thick paper goes, the one source not chosen: the rear paper feed slot, sent to the driver as Automatic.
const Choice &thickSource();
const std::vector<Choice> &inks();

bool hasPaper(const QString &code);
bool hasSize(const QString &code);
bool hasSource(const QString &code);
bool hasInk(const QString &code);

/// Whether a paper source holds this size of paper. Cassette 1 holds 4x6 and 5x7, and cassette 2 paper up to
/// Letter and A4. Larger paper goes in the rear paper feed. From Loading Paper in Epson's User's Guide.
bool holds(const QString &source, const QString &size);

/// Whether this is board, which prints only from the slot behind the rear paper feed: never
/// borderless, and with the choice of tray left to the printer.
bool isThick(const QString &paper);

/// Whether pages print in shades of gray. The driver then reads a page as one byte a dot, where it reads
/// three for color, whatever the page itself says: given a color page, it reads each dot as three, and
/// prints the page three times too large, over itself, on three sheets.
bool isGrayscale(const QString &ink);

/// Whether a printer's make and model names this printer. CUPS takes the make and model from the
/// printer's driver, never from a name someone typed. Epson's driver gives
/// "Epson ET-8550 Series - epson-inkjet-printer-escpr2 1.2.44-1 (Seiko Epson Corporation)", and the
/// printer used without it gives "EPSON EPSON ET-8550 Series".
bool isThisModel(const QString &makeAndModel);

/// The version of Epson's driver a make and model names: nothing when the driver isn't Epson's, and ""
/// when the make and model doesn't give the version.
std::optional<QString> driverVersion(const QString &makeAndModel);

/// The settings the app sends, as option=code, that a printer's driver doesn't list. lists holds the
/// codes the driver lists for each option. A borderless size is checked by its own code, with the T.
QSet<QString> notListed(const QHash<QString, QSet<QString>> &lists);

SheetSize sheetFor(const QString &paperType, const QString &size, bool borderless);

/// How to load blank paper before printing.
QString loadBlank(const Profile &settings, int sheets);

/// How to put the paper back to print the backs, after the copies of the page on the front have printed: in the
/// rear paper feed, or for thick paper in its slot.
/// The same edge goes in first both times, so a back comes out the same way up as the front.
QString turnOver(const Profile &settings, int front, int copies);

QString nameOf(const std::vector<Choice> &choices, const QString &code);

} // namespace Et8550
