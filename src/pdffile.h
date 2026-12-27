#pragma once

#include "advice.h"
#include "openfile.h"

#include <QPair>
#include <QSet>
#include <future>
#include <utility>
#include <vector>

/// An open PDF. Its pages print at exact size in the middle of the sheet, or, with shrinking, every page
/// smaller by the same amount, so pieces on different pages stay in scale with each other.
class PdfFile : public OpenFile {
public:
    /// The longest side a page may have as drawn, in inches: drawing a larger page takes too much memory.
    static constexpr int LongestSide = 24;

    static std::shared_ptr<PdfFile> open(const QString &path, const QDateTime &written);

    int pageCount() const override { return int(m_sizes.size()); }

    /// A page's width and height, in inches.
    std::pair<double, double> pageSize(int page) const { return m_sizes[size_t(page) - 1]; }

    /// Whether a page drawn at this percentage of its size is small enough to draw.
    bool canDraw(int page, int percent) const;

    /// Where a page has artwork, drawn at this percentage of its size. Draws the page the first time.
    /// Throws PrintProblem when the page can't be drawn.
    std::shared_ptr<const Ink> inkOf(int page, int percent) const;

    /// Whether inkOf would answer without drawing the page.
    bool knowsInk(int page, int percent) const;

    /// Whether a page, drawn at this percentage, is turned on its side to print on this sheet, with the
    /// pages on both sides of a sheet of paper as sides says.
    bool turnsOn(int page, int percent, const SheetSize &size, const Sides &sides) const;

    /// Whether all of a page's artwork, at this percentage, lands on the paper. A page too large to draw
    /// doesn't.
    bool printsWhole(int page, int percent, const SheetSize &size, const Sides &sides) const;

    /// The sheet each page prints on, page 1 first.
    using Sheets = QList<SheetSize>;

    /// Every page, page 1 first.
    QList<int> everyPage() const;

    /// Whether some page's artwork would be cut off at exact size on the sheet it prints on, or a page is
    /// too large to print at exact size: then shrinking is available. Only the pages that print count.
    bool needsShrinking(const Sheets &sheets, const Sides &sides, const QList<int> &printing) const;
    bool needsShrinking(const Sheets &sheets, const Sides &sides) const { return needsShrinking(sheets, sides, everyPage()); }
    bool needsShrinking(const SheetSize &size, const Sides &sides) const { return needsShrinking(Sheets(pageCount(), size), sides); }

    /// The largest whole percentage at which every page that prints prints all of its artwork on the sheet
    /// it prints on; 100 when every page already does at exact size. Draws pages to make sure.
    int shrinkPercent(const Sheets &sheets, const Sides &sides, const QList<int> &printing) const;
    int shrinkPercent(const Sheets &sheets, const Sides &sides) const { return shrinkPercent(sheets, sides, everyPage()); }
    int shrinkPercent(const SheetSize &size, const Sides &sides) const { return shrinkPercent(Sheets(pageCount(), size), sides); }

    std::optional<QString> sizeNote(const SheetKey &key, bool turned) const override;

protected:
    /// Only the trim makes no difference to a PDF page.
    SheetKey simplify(SheetKey key) const override;

    /// CUPS shrinks a page to 360 dpi without smoothing, which leaves jagged text and speckled artwork.
    /// pdftocairo smooths both, and is cleaner than pdftoppm for the pictures on a page.
    DrawnPage drawNow(const SheetKey &key) const override;

private:
    PdfFile(const QString &path, const QDateTime &written, std::vector<std::pair<double, double>> sizes)
        : OpenFile(path, written), m_sizes(std::move(sizes)) {}

    /// Draws a page at this percentage of its size, at the driver's resolution. Throws PrintProblem.
    Dots render(int page, int percent) const;

    /// Draws a page, and keeps where its artwork is for inkOf.
    Dots renderKeepingInk(int page, int percent) const;

    /// Whether a page is turned on its side, as a back or not (a back turns the other way), with this
    /// page on the other side of the sheet of paper (0 for none).
    bool turns(int page, int percent, const SheetSize &size, bool back, int otherSide) const;

    /// The largest percentage, worked out from where the artwork is, at which a page might fit the
    /// sheet, one side of it: a first guess, which drawing then checks.
    double estimatePercent(int page, const SheetSize &size) const;

    /// Whether every page that prints prints all of its artwork at this percentage.
    bool everyPageWhole(int percent, const Sheets &sheets, const Sides &sides, const QList<int> &printing) const;

    /// Each page's width and height, in inches.
    std::vector<std::pair<double, double>> m_sizes;

    mutable QMutex m_inkLock;
    /// Where each page has artwork, by page and percentage.
    mutable QHash<QPair<int, int>, std::shared_future<std::shared_ptr<const Ink>>> m_inks;
    /// The percentages already worked out, by the sheet each page prints on, the page on its other side,
    /// and the pages that print.
    mutable QHash<QPair<QPair<Sheets, QList<int>>, QList<int>>, int> m_percents;
};
