#include "fit.h"

#include "profiles.h"

#include <algorithm>
#include <cmath>

namespace Fit {

namespace {

/// How far a page may be larger than the paper and still count as the paper's size, in dots: 1/20 inch,
/// as for the cut-off warning.
constexpr int CloseEnough = 18;

int inDots(double inches) { return int(std::nearbyint(inches * Et8550::Dpi)); }

/// Whether a page fits on the paper one way up or the other.
bool fitsOnPaper(const PdfFile &file, int page, const SheetSize &sheet)
{
    auto [width, height] = file.pageSize(page);
    int shorter = std::min(inDots(width), inDots(height)), longer = std::max(inDots(width), inDots(height));
    return shorter <= sheet.width + CloseEnough && longer <= sheet.height + CloseEnough;
}

bool allWhole(const PdfFile &file, const QList<int> &pages, const SheetSize &sheet, const Sides &sides)
{
    return std::all_of(pages.begin(), pages.end(), [&](int page) { return file.printsWhole(page, 100, sheet, sides); });
}

} // namespace

Report check(const PdfFile &file, const QList<int> &pages, const Profile &settings, const Sides &sides,
    const QSet<QString> &unlisted, const Shift &backShift)
{
    Report report;
    auto sheetFor = [&](const QString &paperType, const QString &size, bool borderless) {
        SheetSize sheet = Et8550::sheetFor(paperType, size, borderless);
        sheet.backShift = backShift;
        return sheet;
    };
    SheetSize sheet = sheetFor(settings.paper, settings.size, settings.borderless);
    bool thick = Et8550::isThick(settings.paper);
    for (int page : pages) {
        if (!file.canDraw(page, 100)) {
            report.tooLong << page;
        } else if (!file.printsWhole(page, 100, sheet, sides)) {
            if (!fitsOnPaper(file, page, sheet) || settings.borderless) {
                report.bigger << page;
            } else if (thick && file.printsWhole(page, 100, sheetFor("", settings.size, false), sides)) {
                // With the usual margins all of the artwork would print: the bottom strip is the trouble.
                report.thickStrip << page;
            } else {
                report.edges << page;
            }
        }
    }
    if (report.isEmpty()) return report;

    auto prints = [&](const QString &size, bool borderless) {
        SheetSize candidate = sheetFor(settings.paper, size, borderless);
        return !unlisted.contains("PageSize=" + candidate.code) && allWhole(file, pages, candidate, sides);
    };
    report.borderless = !thick && !settings.borderless && prints(settings.size, true);

    struct Ranked {
        SizeFix fix;
        int area;
    };
    QList<Ranked> ranked;
    for (const PaperSize &paper : Et8550::sizes()) {
        if (paper.code == settings.size) continue;  // Turn on Borderless covers the paper chosen
        bool keep = settings.borderless && !thick;
        std::optional<bool> borderless;
        if (prints(paper.code, keep)) borderless = keep;
        else if (!thick && prints(paper.code, !keep)) borderless = !keep;
        if (!borderless) continue;
        ranked.append({{paper.code, paper.name, *borderless, *borderless != keep}, paper.width * paper.height});
    }
    // Smallest first; of two the same size, the one that leaves Borderless as it is.
    std::stable_sort(ranked.begin(), ranked.end(), [](const Ranked &a, const Ranked &b) {
        if (a.area != b.area) return a.area < b.area;
        return !a.fix.changesBorderless && b.fix.changesBorderless;
    });
    for (const Ranked &each : ranked) report.sizes << each.fix;

    // Each page, with the other side of its sheet of paper, on the smallest paper that prints all of it.
    QList<QList<int>> units;
    for (int page : pages) {
        int other = sides.value(page);
        if (other && other < page && pages.contains(other)) continue;  // with its front
        QList<int> unit{page};
        if (other > page && pages.contains(other)) unit << other;
        units << unit;
    }
    auto byArea = [](const PaperSize &a, const PaperSize &b) { return a.width * a.height < b.width * b.height; };
    QList<PaperSize> smallestFirst(Et8550::sizes().begin(), Et8550::sizes().end());
    std::stable_sort(smallestFirst.begin(), smallestFirst.end(), byArea);
    QList<Group> groups;
    auto join = [&](const SizeFix &fix, bool stays, const QList<int> &unit) {
        for (Group &group : groups)
            if (group.size == fix && group.stays == stays) {
                group.pages << unit;
                return;
            }
        groups.append({unit, fix, stays});
    };
    bool everyUnit = true;
    for (const QList<int> &unit : units) {
        if (allWhole(file, unit, sheet, sides)) {
            join({settings.size, sheet.name, settings.borderless && !thick, false}, true, unit);
            continue;
        }
        bool keep = settings.borderless && !thick, found = false;
        for (const PaperSize &paper : smallestFirst) {
            for (bool borderless : {keep, !keep}) {
                if (borderless && thick) continue;
                SheetSize candidate = sheetFor(settings.paper, paper.code, borderless);
                if (unlisted.contains("PageSize=" + candidate.code) || !allWhole(file, unit, candidate, sides)) continue;
                join({paper.code, paper.name, borderless, borderless != keep}, false, unit);
                found = true;
                break;
            }
            if (found) break;
        }
        everyUnit &= found;
    }
    // Worth offering only when the pages end up on more than one paper.
    if (everyUnit && groups.size() > 1) {
        for (Group &group : groups) std::sort(group.pages.begin(), group.pages.end());
        report.groups = groups;
    }
    return report;
}

} // namespace Fit
