// The rules for where a page's artwork lands on the paper, and the words about it.
//
// The artwork map (Ink) is checked against the dots themselves, and the exact check (Sheet::whole)
// against a check worked out dot by dot here, which is itself checked against drawing (Sheet::place).
// Then the turning rule, the paper sizes the cut-off warning names (against the same dot-by-dot check
// on pages drawn here), how far shrinking goes (by drawing every page at that percentage and at one
// more), and the words of every note, warning and error about pages and paper, every variant. The PDFs
// are made here, with artwork in known places; their outlines are a dot wide, so every edge counts.

#include "advice.h"
#include "alignment.h"
#include "colorprofile.h"
#include "commands.h"
#include "fit.h"
#include "fitpanel.h"
#include "ink.h"
#include "messages.h"
#include "pdffile.h"
#include "plaintiff.h"
#include "printer.h"
#include "profiles.h"
#include "sheet.h"

#include <QApplication>
#include <QImage>
#include <QLabel>
#include <QMenu>
#include <QSignalSpy>
#include <QToolButton>
#include <QPageLayout>
#include <QPainter>
#include <QPdfWriter>
#include <QProcess>
#include <QTemporaryDir>
#include <QRegularExpression>
#include <QTest>
#include <array>
#include <cmath>
#include <cstring>
#include <random>
#include <zlib.h>

namespace {

constexpr int Dpi = 360;
/// How far a page may differ from the sheet and still count as its size: 1/20 inch, as the app has it.
constexpr int CloseEnough = 18;

const QString Glossy = "PSGLOS_HIGH";
const QString Thick = "THICK1_HIGH";

/// A white picture with these rectangles inked.
Dots picture(int width, int height, const QList<QRect> &ink, uint8_t shade = 0)
{
    Dots dots = Dots::white(width, height);
    for (const QRect &box : ink)
        for (int y = std::max(0, box.top()); y <= std::min(height - 1, box.bottom()); y++)
            for (int x = std::max(0, box.left()); x <= std::min(width - 1, box.right()); x++)
                std::memset(dots.bytes.data() + (size_t(y) * width + x) * 3, shade, 3);
    return dots;
}

/// The outline of a rectangle, a dot wide.
QList<QRect> outline(const QRect &box)
{
    return {QRect(box.left(), box.top(), box.width(), 1), QRect(box.left(), box.bottom(), box.width(), 1),
        QRect(box.left(), box.top(), 1, box.height()), QRect(box.right(), box.top(), 1, box.height())};
}

bool inked(const Dots &dots, int x, int y)
{
    const uint8_t *dot = dots.bytes.data() + (size_t(y) * dots.width + x) * 3;
    return dot[0] < 250 || dot[1] < 250 || dot[2] < 250;
}

bool anyByHand(const Dots &dots, int left, int top, int right, int bottom)
{
    for (int y = std::max(0, top); y < std::min(dots.height, bottom); y++)
        for (int x = std::max(0, left); x < std::min(dots.width, right); x++)
            if (inked(dots, x, y)) return true;
    return false;
}

/// Every inked dot of a page.
struct Inked {
    int width = 0;
    int height = 0;
    std::vector<QPoint> dots;
};

Inked inkedDots(const Dots &page)
{
    Inked found{page.width, page.height, {}};
    for (int y = 0; y < page.height; y++)
        for (int x = 0; x < page.width; x++)
            if (inked(page, x, y)) found.dots.emplace_back(x, y);
    return found;
}

/// The page upright, turned clockwise and turned counterclockwise.
struct Ways {
    Inked upright, clockwise, counterclockwise;

    explicit Ways(const Dots &page)
        : upright(inkedDots(page)), clockwise(inkedDots(page.turn(6))), counterclockwise(inkedDots(page.turn(8))) {}
    const Inked &turned(int orientation) const
    {
        return orientation == 6 ? clockwise : orientation == 8 ? counterclockwise : upright;
    }
};

/// Whether all of a page's artwork lands on the paper, worked out dot by dot the way place() draws:
/// the page in the middle of the sheet, which reaches past the paper when borderless, the dots inside
/// the margin pasted, and the part on the paper kept. A page the size of the sheet, as placed, may lose
/// what lies past the paper's edge.
bool wholeByHand(const Inked &page, const SheetSize &size)
{
    int left = int(std::floor((size.width - page.width) / 2.0)), top = int(std::floor((size.height - page.height) / 2.0));
    const Edges &past = size.overrun, &margin = size.margin;
    int sheetWidth = past.left + size.width + past.right, sheetHeight = past.top + size.height + past.bottom;
    bool sameSize = std::abs(page.width - size.width) <= CloseEnough && std::abs(page.height - size.height) <= CloseEnough;
    for (QPoint dot : page.dots) {
        int x = past.left + left + dot.x(), y = past.top + top + dot.y();
        bool paper = x >= past.left && x < past.left + size.width && y >= past.top && y < past.top + size.height;
        bool pasted = x >= margin.left && x < sheetWidth - margin.right && y >= margin.top && y < sheetHeight - margin.bottom
            && x >= 0 && y >= 0 && x < sheetWidth && y < sheetHeight;
        bool wanted = !sameSize || paper;
        if (wanted && !(pasted && paper)) return false;
    }
    return true;
}

/// The turning rule, worked out by hand.
bool turnsByHand(const Ways &page, bool back, const Ways *other, const SheetSize &size)
{
    bool upright = wholeByHand(page.upright, size) && (!other || wholeByHand(other->upright, size));
    bool sideways = wholeByHand(page.turned(back ? 8 : 6), size) && (!other || wholeByHand(other->turned(back ? 6 : 8), size));
    if (upright != sideways) return sideways;
    return page.upright.width > page.upright.height && page.upright.width > size.width + 2;
}

/// Every sheet the app can print on with a paper type: each size, with borders and, unless the paper is
/// thick, borderless.
QList<SheetSize> sheetsFor(const QString &paperType)
{
    QList<SheetSize> sheets;
    for (const PaperSize &paper : Et8550::sizes()) {
        sheets << Et8550::sheetFor(paperType, paper.code, false);
        if (!Et8550::isThick(paperType)) sheets << Et8550::sheetFor(paperType, paper.code, true);
    }
    return sheets;
}

QString describe(const SheetSize &size) { return QString("%1 (%2, margin %3)").arg(size.name, size.code).arg(size.margin.bottom); }

/// A page of a PDF made for the checks: its size in inches, and rectangles of artwork in inches,
/// filled or as outlines a dot wide.
struct PdfPage {
    double width;
    double height;
    QList<QRectF> outlines;
    QList<QRectF> filled = {};
};

void writePdf(const QString &path, const QList<PdfPage> &pages)
{
    QPdfWriter writer(path);
    writer.setResolution(Dpi);
    auto layout = [](const PdfPage &page) {
        QPageSize size(QSizeF(std::min(page.width, page.height), std::max(page.width, page.height)), QPageSize::Inch,
            QString(), QPageSize::ExactMatch);
        return QPageLayout(size, page.width > page.height ? QPageLayout::Landscape : QPageLayout::Portrait, QMarginsF());
    };
    writer.setPageLayout(layout(pages[0]));
    QPainter painter(&writer);
    for (int i = 0; i < pages.size(); i++) {
        if (i > 0) {
            writer.setPageLayout(layout(pages[i]));
            writer.newPage();
        }
        auto dots = [](const QRectF &inches) {
            return QRect(int(std::lround(inches.x() * Dpi)), int(std::lround(inches.y() * Dpi)),
                int(std::lround(inches.width() * Dpi)), int(std::lround(inches.height() * Dpi)));
        };
        for (const QRectF &box : pages[i].outlines)
            for (const QRect &line : outline(dots(box))) painter.fillRect(line, Qt::black);
        for (const QRectF &box : pages[i].filled) painter.fillRect(dots(box), Qt::black);
    }
}

/// A page drawn the way the app draws it, at a percentage of its size.
Dots renderPage(const QString &path, int page, int percent = 100)
{
    QTemporaryDir folder;
    QString name = folder.filePath("page");
    QString resolution = percent == 100 ? QString::number(Dpi) : QString::number(Dpi * percent / 100.0, 'g', 12);
    QProcess::execute("pdftocairo", {"-png", "-cropbox", "-r", resolution, "-f", QString::number(page), "-l",
                                        QString::number(page), "-singlefile", path, name});
    QImage image = QImage(name + ".png", "PNG").convertToFormat(QImage::Format_RGB888);
    Dots dots(std::vector<uint8_t>(size_t(image.width()) * image.height() * 3), image.width(), image.height());
    for (int y = 0; y < image.height(); y++)
        std::memcpy(dots.bytes.data() + size_t(y) * image.width() * 3, image.constScanLine(y), size_t(image.width()) * 3);
    return dots;
}

std::shared_ptr<PdfFile> openPdf(const QString &path) { return std::dynamic_pointer_cast<PdfFile>(OpenFile::open(path)); }

/// Whether all the artwork of these pages prints on a sheet, worked out by hand from pages drawn here.
bool allWholeByHand(const QList<int> &pages, const QHash<int, std::shared_ptr<Ways>> &drawn, int pageCount,
    const SheetSize &sheet, const Sides &sides)
{
    (void)pageCount;
    for (int page : pages) {
        if (!drawn.contains(page)) return false;  // too long to draw
        int otherPage = sides.value(page, 0);
        bool back = otherPage != 0 && otherPage < page;
        const Ways *other = otherPage && drawn.contains(otherPage) ? drawn[otherPage].get() : nullptr;
        bool turn = turnsByHand(*drawn[page], back, other, sheet);
        if (!wholeByHand(drawn[page]->turned(turn ? (back ? 8 : 6) : 1), sheet)) return false;
    }
    return true;
}

/// What the fit check should find, worked out by hand: the causes, and the fixes, smallest first.
Fit::Report fitByHand(const QList<int> &pages, const QHash<int, std::shared_ptr<Ways>> &drawn,
    const QHash<int, QSizeF> &inches, const Profile &settings, const Sides &sides, const QSet<QString> &unlisted)
{
    Fit::Report report;
    int pageCount = int(inches.size());
    SheetSize sheet = settings.sheet();
    bool thick = Et8550::isThick(settings.paper);
    for (int page : pages) {
        QSizeF size = inches[page];
        if (std::max(size.width(), size.height()) > 24) {
            report.tooLong << page;
            continue;
        }
        if (allWholeByHand({page}, drawn, pageCount, sheet, sides)) continue;
        int shorter = int(std::lround(std::min(size.width(), size.height()) * Dpi));
        int longer = int(std::lround(std::max(size.width(), size.height()) * Dpi));
        bool onPaper = shorter <= sheet.width + CloseEnough && longer <= sheet.height + CloseEnough;
        if (!onPaper || settings.borderless) report.bigger << page;
        else if (thick && allWholeByHand({page}, drawn, pageCount, Et8550::sheetFor(Glossy, settings.size, false), sides))
            report.thickStrip << page;
        else report.edges << page;
    }
    if (report.isEmpty()) return report;
    auto prints = [&](const QString &code, bool borderless) {
        SheetSize candidate = Et8550::sheetFor(settings.paper, code, borderless);
        return !unlisted.contains("PageSize=" + candidate.code) && allWholeByHand(pages, drawn, pageCount, candidate, sides);
    };
    report.borderless = !thick && !settings.borderless && prints(settings.size, true);
    QList<std::pair<int, Fit::SizeFix>> found;
    bool keep = settings.borderless && !thick;
    (void)keep;
    for (const PaperSize &paper : Et8550::sizes()) {
        if (paper.code == settings.size) continue;
        if (prints(paper.code, keep)) found.append({paper.width * paper.height, {paper.code, paper.name, keep, false}});
        else if (!thick && prints(paper.code, !keep)) found.append({paper.width * paper.height, {paper.code, paper.name, !keep, true}});
    }
    std::stable_sort(found.begin(), found.end(), [](const auto &a, const auto &b) {
        return a.first != b.first ? a.first < b.first : (!a.second.changesBorderless && b.second.changesBorderless);
    });
    for (const auto &each : found) report.sizes << each.second;

    // Each page, with the other side of its sheet of paper, on the smallest paper that prints all of it;
    // the pages that print whole stay.
    QList<QList<int>> units;
    for (int page : pages) {
        int other = sides.value(page, 0);
        if (other != 0 && other < page && pages.contains(other)) continue;
        QList<int> unit{page};
        if (other > page && pages.contains(other)) unit << other;
        units << unit;
    }
    QList<PaperSize> byArea(Et8550::sizes().begin(), Et8550::sizes().end());
    std::stable_sort(byArea.begin(), byArea.end(), [](const PaperSize &a, const PaperSize &b) { return a.width * a.height < b.width * b.height; });
    QList<Fit::Group> groups;
    auto join = [&](const Fit::SizeFix &fix, bool stays, const QList<int> &unit) {
        for (Fit::Group &group : groups)
            if (group.size == fix && group.stays == stays) {
                group.pages << unit;
                return;
            }
        groups.append({unit, fix, stays});
    };
    bool everyUnit = true;
    for (const QList<int> &unit : units) {
        if (allWholeByHand(unit, drawn, pageCount, sheet, sides)) {
            join({settings.size, sheet.name, keep, false}, true, unit);
            continue;
        }
        bool found = false;
        for (const PaperSize &paper : byArea) {
            for (bool borderless : {keep, !keep}) {
                if (borderless && thick) continue;
                SheetSize candidate = Et8550::sheetFor(settings.paper, paper.code, borderless);
                if (unlisted.contains("PageSize=" + candidate.code) || !allWholeByHand(unit, drawn, pageCount, candidate, sides)) continue;
                join({paper.code, paper.name, borderless, borderless != keep}, false, unit);
                found = true;
                break;
            }
            if (found) break;
        }
        everyUnit &= found;
    }
    if (everyUnit && groups.size() > 1) {
        for (Fit::Group &group : groups) std::sort(group.pages.begin(), group.pages.end());
        report.groups = groups;
    }
    return report;
}

QString describe(const Fit::Report &report)
{
    auto list = [](const QList<int> &pages) {
        QStringList numbers;
        for (int page : pages) numbers << QString::number(page);
        return numbers.join(",");
    };
    QStringList sizes;
    for (const Fit::SizeFix &fix : report.sizes)
        sizes << fix.code + (fix.borderless ? "+B" : "") + (fix.changesBorderless ? "!" : "");
    QStringList groups;
    for (const Fit::Group &group : report.groups)
        groups << list(group.pages) + ":" + group.size.code + (group.size.borderless ? "+B" : "") + (group.stays ? "(stays)" : "");
    return QString("long %1 bigger %2 thick %3 edges %4 borderless %5 sizes %6 groups %7")
        .arg(list(report.tooLong), list(report.bigger), list(report.thickStrip), list(report.edges))
        .arg(report.borderless)
        .arg(sizes.join(" "), groups.join(" "));
}

bool same(const Fit::Report &a, const Fit::Report &b)
{
    return a.tooLong == b.tooLong && a.bigger == b.bigger && a.thickStrip == b.thickStrip && a.edges == b.edges
        && a.sizes == b.sizes && a.borderless == b.borderless && a.groups == b.groups;
}

Profile settingsFor(const QString &paperType, const QString &size, bool borderless)
{
    Profile settings;
    settings.paper = paperType;
    settings.size = size;
    settings.borderless = borderless;
    settings.repair();
    return settings;
}

SheetKey keyFor(int page, const SheetSize &size, const Sides &sides, int percent)
{
    SheetKey key{page, isBack(sides, page), size, Trim::middle()};
    key.otherSide = sides.value(page);
    key.percent = percent;
    return key;
}

} // namespace

class SheetChecks : public QObject {
    Q_OBJECT

    QTemporaryDir m_folder;

    QString pdf(const QString &name, const QList<PdfPage> &pages)
    {
        QString path = m_folder.filePath(name + ".pdf");
        writePdf(path, pages);
        return path;
    }

private slots:
    // ---- The artwork map

    void inkFindsEveryInkedDot()
    {
        // Every channel just inked (249) and just not (250), in scattered rectangles.
        std::mt19937 random(7);
        Dots dots = Dots::white(211, 157);
        for (int i = 0; i < 60; i++) {
            int x = int(random() % 211), y = int(random() % 157), w = 1 + int(random() % 20), h = 1 + int(random() % 9);
            int channel = int(random() % 3);
            uint8_t shade = random() % 2 ? 249 : 250;
            for (int yy = y; yy < std::min(157, y + h); yy++)
                for (int xx = x; xx < std::min(211, x + w); xx++) dots.bytes[(size_t(yy) * 211 + xx) * 3 + channel] = shade;
        }
        Ink ink(dots);
        QCOMPARE(ink.width(), 211);
        QCOMPARE(ink.height(), 157);
        for (int orientation : {1, 6, 8}) {
            Dots turned = orientation == 1 ? dots : dots.turn(orientation);
            for (int i = 0; i < 3000; i++) {
                int left = int(random() % 260) - 20, top = int(random() % 260) - 20;
                int right = left + int(random() % 80), bottom = top + int(random() % 80);
                QCOMPARE(ink.anyIn(left, top, right, bottom, orientation), anyByHand(turned, left, top, right, bottom));
            }
        }
        // The outline of the artwork.
        int left = 211, top = 157, right = -1, bottom = -1;
        for (int y = 0; y < 157; y++)
            for (int x = 0; x < 211; x++)
                if (inked(dots, x, y)) {
                    left = std::min(left, x), right = std::max(right, x), top = std::min(top, y), bottom = std::max(bottom, y);
                }
        QCOMPARE(ink.box(), QRect(QPoint(left, top), QPoint(right, bottom)));
    }

    void aBlankPageHasNoInk()
    {
        Ink ink(Dots::white(40, 30));
        QVERIFY(ink.isEmpty());
        QVERIFY(ink.box().isEmpty());
        for (int orientation : {1, 6, 8}) QVERIFY(!ink.anyIn(-10, -10, 100, 100, orientation));
        QVERIFY(!ink.anyOutside(QRect(0, 0, 40, 30), QRect(5, 5, 2, 2)));
    }

    void inkOutsideAnInnerRectangleMatchesTheDots()
    {
        std::mt19937 random(11);
        Dots dots = picture(120, 90, {QRect(0, 0, 1, 1), QRect(119, 89, 1, 1), QRect(60, 0, 1, 90), QRect(10, 40, 30, 3)});
        Ink ink(dots);
        for (int orientation : {1, 6, 8}) {
            Dots turned = orientation == 1 ? dots : dots.turn(orientation);
            for (int i = 0; i < 3000; i++) {
                QRect outer(int(random() % 160) - 20, int(random() % 160) - 20, int(random() % 150), int(random() % 150));
                QRect inner(int(random() % 160) - 20, int(random() % 160) - 20, int(random() % 150), int(random() % 150));
                bool byHand = false;
                for (int y = std::max(0, outer.top()); y <= std::min(turned.height - 1, outer.bottom()) && !byHand; y++)
                    for (int x = std::max(0, outer.left()); x <= std::min(turned.width - 1, outer.right()); x++)
                        if (inked(turned, x, y) && !inner.contains(x, y)) {
                            byHand = true;
                            break;
                        }
                QCOMPARE(ink.anyOutside(outer, inner, orientation), byHand);
            }
        }
    }

    // ---- The exact check against drawing

    void theCheckByHandAgreesWithDrawing()
    {
        // Pages at the edges of every rule: artwork to the edge, a page a few dots larger than Letter
        // (which may lose them), one too much larger, and a wide page that turns.
        QList<Dots> pages{
            picture(3060, 3960, outline(QRect(0, 0, 3060, 3960))),
            picture(3078, 3978, outline(QRect(0, 0, 3078, 3978))),
            picture(3092, 3992, outline(QRect(0, 0, 3092, 3992))),
            picture(3960, 3060, outline(QRect(72, 72, 3960 - 144, 3060 - 144))),
        };
        for (const Dots &page : pages) {
            Ways ways(page);
            for (const QString &paperType : {Glossy, Thick})
                for (const SheetSize &size : sheetsFor(paperType))
                    for (int orientation : {1, 6, 8}) {
                        DrawnPage drawn = Sheet::place(page, size, orientation == 8, orientation != 1);
                        bool byHand = wholeByHand(ways.turned(orientation), size);
                        QVERIFY2(drawn.cutOff == !byHand, qPrintable(QString("%1x%2 on %3, way %4")
                                                                         .arg(page.width).arg(page.height).arg(describe(size)).arg(orientation)));
                    }
        }
    }

    void wholeAgreesWithTheCheckByHand()
    {
        QList<Dots> pages{
            picture(3060, 3960, outline(QRect(0, 0, 3060, 3960)) + QList<QRect>{QRect(1530, 1980, 1, 1)}),
            picture(3060, 3960, outline(QRect(100, 100, 2860, 3760))),
            picture(3078, 3978, outline(QRect(0, 0, 3078, 3978))),
            picture(3092, 3992, outline(QRect(0, 0, 3092, 3992))),
            picture(3960, 3060, outline(QRect(72, 72, 3816, 2916))),
            picture(2160, 1440, outline(QRect(0, 0, 2160, 1440))),
            picture(5040, 3240, outline(QRect(1170, 0, 2700, 3240))),
            picture(4320, 4320, outline(QRect(30, 30, 4260, 4260))),
            picture(3060, 3960, outline(QRect(43, 43, 2974, 3591))),  // clear of the thick paper's 20 mm too
            Dots::white(3060, 3960),
        };
        int checked = 0;
        for (const Dots &page : pages) {
            Ways ways(page);
            Ink ink(page);
            for (const QString &paperType : {Glossy, Thick})
                for (const SheetSize &size : sheetsFor(paperType))
                    for (int orientation : {1, 6, 8}) {
                        QVERIFY2(Sheet::whole(ink, size, orientation) == wholeByHand(ways.turned(orientation), size),
                            qPrintable(QString("%1x%2 on %3, way %4").arg(page.width).arg(page.height).arg(describe(size)).arg(orientation)));
                        checked++;
                    }
        }
        QCOMPARE(checked, 10 * 33 * 3);
    }

    // ---- Turning

    void aPageTurnsWhenOnlyTurnedFits()
    {
        // 11 x 8.5 with artwork to the edges: as wide as 11x14 paper, so upright the margins cut it.
        Ink wide(picture(3960, 3060, outline(QRect(0, 0, 3960, 3060))));
        for (QString size : {"11X14", "USB"}) {
            SheetSize bordered = Et8550::sheetFor(Glossy, size, false);
            QVERIFY(!Sheet::usuallyTurns(3960, 3060, bordered));
            QVERIFY(!Sheet::whole(wide, bordered, 1));
            QVERIFY(Sheet::whole(wide, bordered, 6));
            QVERIFY(Sheet::turns(wide, false, nullptr, bordered));
            QVERIFY(Sheet::turns(wide, true, nullptr, bordered));
            // Borderless, both ways fit, and the usual rule keeps the page upright.
            SheetSize borderless = Et8550::sheetFor(Glossy, size, true);
            QVERIFY(Sheet::whole(wide, borderless, 1));
            QVERIFY(!Sheet::turns(wide, false, nullptr, borderless));
        }
    }

    void aPageStaysUprightWhenOnlyUprightFits()
    {
        // 14 x 9 with artwork only in a band 7.5 inches wide down the middle: the usual rule would turn
        // the page onto 8x10, where the 9 inches wouldn't fit across.
        Ink band(picture(5040, 3240, outline(QRect(1170, 0, 2700, 3240))));
        SheetSize size = Et8550::sheetFor(Glossy, "8x10", false);
        QVERIFY(Sheet::usuallyTurns(5040, 3240, size));
        QVERIFY(Sheet::whole(band, size, 1));
        QVERIFY(!Sheet::whole(band, size, 6));
        QVERIFY(!Sheet::turns(band, false, nullptr, size));
    }

    void theUsualRuleDecidesWhenBothOrNeitherFit()
    {
        Ink small(picture(2160, 1440, outline(QRect(0, 0, 2160, 1440))));
        SheetSize letter = Et8550::sheetFor(Glossy, "Letter", false);
        QVERIFY(Sheet::whole(small, letter, 1) && Sheet::whole(small, letter, 6));
        QVERIFY(!Sheet::turns(small, false, nullptr, letter));  // 6 inches isn't wider than 8.5
        Ink wide(picture(3960, 3060, outline(QRect(0, 0, 3960, 3060))));
        SheetSize photo = Et8550::sheetFor(Glossy, "4X6FULL", false);
        QVERIFY(!Sheet::whole(wide, photo, 1) && !Sheet::whole(wide, photo, 6));
        QVERIFY(Sheet::turns(wide, false, nullptr, photo));  // wider than the sheet
        Ink tall(picture(3060, 3960, outline(QRect(0, 0, 3060, 3960))));
        QVERIFY(!Sheet::turns(tall, false, nullptr, photo));
    }

    void theFrontAndBackOfASheetTurnTogether()
    {
        // The front needs turning on 11x14; the back fits either way. Both turn, so they stay lined up.
        Ink front(picture(3960, 3060, outline(QRect(0, 0, 3960, 3060))));
        Ink back(picture(3960, 3060, outline(QRect(300, 300, 3360, 2460))));
        SheetSize size = Et8550::sheetFor(Glossy, "11X14", false);
        QVERIFY(!Sheet::turns(back, true, nullptr, size));  // alone, the back would stay upright
        QVERIFY(Sheet::turns(front, false, &back, size));
        QVERIFY(Sheet::turns(back, true, &front, size));
    }

    void sidesThatFitDifferentWaysFollowTheUsualRule()
    {
        // The front fits 11x14 only turned; the back, 10.5 x 13.5 with artwork a tenth of an inch in,
        // only upright. Neither way fits both, so the usual rule keeps both upright.
        Ink front(picture(3960, 3060, outline(QRect(0, 0, 3960, 3060))));
        Ink back(picture(3780, 4860, outline(QRect(36, 36, 3708, 4788))));
        SheetSize eleven = Et8550::sheetFor(Glossy, "11X14", false);
        QVERIFY(!Sheet::whole(front, eleven, 1) && Sheet::whole(front, eleven, 6));
        QVERIFY(Sheet::whole(back, eleven, 1) && !Sheet::whole(back, eleven, 8));
        QVERIFY(!Sheet::usuallyTurns(3960, 3060, eleven) && !Sheet::usuallyTurns(3780, 4860, eleven));
        QVERIFY(!Sheet::turns(front, false, &back, eleven));
        QVERIFY(!Sheet::turns(back, true, &front, eleven));
        // Alone, the front would turn.
        QVERIFY(Sheet::turns(front, false, nullptr, eleven));
    }

    void thickPaperTurnsAwayFromTheBottomEdge()
    {
        // Artwork low on a Letter page can't print on thick Letter paper either way: turned, the page
        // hangs over the paper's ends.
        Ink low(picture(3060, 3960, outline(QRect(500, 1620, 1390, 2190))));
        SheetSize thick = Et8550::sheetFor(Thick, "Letter", false);
        QVERIFY(!Sheet::whole(low, thick, 1));
        QVERIFY(!Sheet::whole(low, thick, 6));
        QVERIFY(!Sheet::turns(low, false, nullptr, thick));
    }

    // ---- The paper sizes the warning names

    void theFitCheckAgreesWithWorkingItOutByHand()
    {
        QList<PdfPage> pages{
            {11, 8.5, {{0, 0, 11, 8.5}}},           // artwork to the edges
            {11, 8.5, {{0.5, 0.5, 10, 7.5}}},       // half an inch in
            {8.5, 11, {{0.25, 0.25, 8, 10.5}}},     // a quarter inch in
            {4, 6, {{0, 0, 4, 6}}},                 // a photo page to the edges
            {8.5, 11, {}},                          // blank
            {8.5, 11, {{0.3, 9.5, 7.9, 1.4}}},      // artwork low on the page
            {8, 30, {{1, 1, 6, 28}}},               // too long to draw at its true size
        };
        QString path = pdf("fit", pages);
        std::shared_ptr<PdfFile> file = openPdf(path);
        QCOMPARE(file->pageCount(), 7);
        QHash<int, std::shared_ptr<Ways>> drawn;
        QHash<int, QSizeF> inches;
        for (int page = 1; page <= 7; page++) {
            inches.insert(page, QSizeF(pages[page - 1].width, pages[page - 1].height));
            if (page != 7) drawn.insert(page, std::make_shared<Ways>(renderPage(path, page)));
        }
        QList<QList<int>> sets{{1}, {2}, {3}, {4}, {5}, {6}, {7}, {1, 2, 3}, {2, 3}, {1, 4}, {3, 6}, {6, 7}, {1, 2, 3, 4, 5, 6, 7}};
        QList<QSet<QString>> unlistedSets{{}, {"PageSize=TLetter", "PageSize=USB"}, {"PageSize=Letter", "PageSize=T2L"}};
        QList<Profile> settings{settingsFor(Glossy, "Letter", false), settingsFor(Glossy, "Letter", true),
            settingsFor(Glossy, "2L", true), settingsFor(Glossy, "4X6FULL", false), settingsFor(Glossy, "USB", false),
            settingsFor(Thick, "Letter", false), settingsFor(Thick, "A4", false)};
        // On one side, every page on both sides, and pages 2 and 3 and pages 5 and 6 on both sides.
        QList<Sides> layouts{{}, bothSidesOf(7), {{2, 3}, {3, 2}, {5, 6}, {6, 5}}};
        int checked = 0, problems = 0;
        for (const Profile &setting : settings)
            for (int layout = 0; layout < layouts.size(); layout++)
                for (const QSet<QString> &unlisted : unlistedSets)
                    for (const QList<int> &set : sets) {
                        const Sides &sides = layouts[layout];
                        Fit::Report expected = fitByHand(set, drawn, inches, setting, sides, unlisted);
                        Fit::Report found = Fit::check(*file, set, setting, sides, unlisted);
                        QVERIFY2(same(found, expected),
                            qPrintable(QString("%1 %2 borderless %3 layout %4 pages %5:\n found    %6\n expected %7")
                                           .arg(setting.paper, setting.size).arg(setting.borderless).arg(layout)
                                           .arg(QStringList([&] { QStringList n; for (int p : set) n << QString::number(p); return n; }()).join(","))
                                           .arg(describe(found), describe(expected))));
                        checked++;
                        problems += !found.isEmpty();
                    }
        QCOMPARE(checked, 7 * 3 * 3 * 13);
        QVERIFY(problems > checked / 2);  // most of these settings have something to fix
    }

    void everyFixPrintsAllTheArtwork()
    {
        // Applying any fix the check offers leaves nothing to fix.
        QString path = pdf("fixes", {{11, 8.5, {{0, 0, 11, 8.5}}}, {11, 8.5, {{0.5, 0.5, 10, 7.5}}}, {8.5, 11, {{0.3, 9.5, 7.9, 1.4}}}});
        std::shared_ptr<PdfFile> file = openPdf(path);
        int fixes = 0;
        for (const Profile &setting : {settingsFor(Glossy, "2L", true), settingsFor(Glossy, "Letter", false),
                 settingsFor(Thick, "Letter", false), settingsFor(Glossy, "4X6FULL", false)})
            for (const Sides &sides : {Sides(), bothSidesOf(3), Sides{{2, 3}, {3, 2}}}) {
                QList<int> set{1, 2, 3};
                Fit::Report report = Fit::check(*file, set, setting, sides, {});
                QVERIFY(!report.isEmpty());
                for (const Fit::SizeFix &fix : report.sizes) {
                    Profile fixed = setting;
                    fixed.size = fix.code;
                    fixed.borderless = fix.borderless;
                    fixed.repair();
                    QVERIFY2(Fit::check(*file, set, fixed, sides, {}).isEmpty(), qPrintable(fix.name));
                    fixes++;
                }
                if (report.borderless) {
                    Profile fixed = setting;
                    fixed.borderless = true;
                    QVERIFY(Fit::check(*file, set, fixed, sides, {}).isEmpty());
                    fixes++;
                }
            }
        QVERIFY(fixes > 20);
    }

    void theFitCheckFindsEachCause()
    {
        // The chest: pages bigger than 5x7 paper, borderless as the Satin 5x7 profile has it.
        std::shared_ptr<PdfFile> chest = openPdf(pdf("chest", {{11, 8.5, {{1.1, 1.1, 8.7, 6.3}}}, {11, 8.5, {{0.6, 0.4, 9.8, 7.7}}},
                                                                   {8.5, 11, {{0.3, 0.2, 7.9, 10.6}}}}));
        Fit::Report bigger = Fit::check(*chest, {1, 2, 3}, settingsFor(Glossy, "2L", true), Sides(), {});
        QCOMPARE(bigger.bigger, QList<int>({1, 2, 3}));
        QVERIFY(bigger.tooLong.isEmpty() && bigger.thickStrip.isEmpty() && bigger.edges.isEmpty());
        QVERIFY(!bigger.borderless);  // already on
        QCOMPARE(bigger.sizes.first(), (Fit::SizeFix{"Letter", "8.5x11 (Letter)", true, false}));
        for (int i = 1; i < bigger.sizes.size(); i++) {
            auto area = [](const QString &code) {
                for (const PaperSize &paper : Et8550::sizes())
                    if (paper.code == code) return paper.width * paper.height;
                return 0;
            };
            QVERIFY(area(bigger.sizes[i - 1].code) <= area(bigger.sizes[i].code));
        }

        // Artwork to the edges of a Letter page, on Letter paper with borders.
        std::shared_ptr<PdfFile> bleed = openPdf(pdf("bleed", {{8.5, 11, {}, {{0, 0, 8.5, 11}}}}));
        Fit::Report edges = Fit::check(*bleed, {1}, settingsFor(Glossy, "Letter", false), Sides(), {});
        QCOMPARE(edges.edges, QList<int>({1}));
        QVERIFY(edges.borderless);
        QCOMPARE(edges.sizes.first(), (Fit::SizeFix{"Legal", "8.5x14 (Legal)", true, true}));
        QVERIFY(edges.sizes.contains(Fit::SizeFix{"11X14", "11x14", false, false}));
        // Without the borderless Letter size listed, Borderless isn't offered.
        QVERIFY(!Fit::check(*bleed, {1}, settingsFor(Glossy, "Letter", false), Sides(), {"PageSize=TLetter"}).borderless);

        // Artwork low on the page, on thick Letter paper: the bottom strip.
        // The artwork ends 0.3 inch from the bottom: clear of the usual border, inside thick paper's 20 mm.
        std::shared_ptr<PdfFile> low = openPdf(pdf("low", {{8.5, 11, {{0.3, 9.5, 7.9, 1.2}}}}));
        Fit::Report strip = Fit::check(*low, {1}, settingsFor(Thick, "Letter", false), Sides(), {});
        QCOMPARE(strip.thickStrip, QList<int>({1}));
        QVERIFY(!strip.borderless);
        for (const Fit::SizeFix &fix : strip.sizes) QVERIFY(!fix.borderless && !fix.changesBorderless);
        QCOMPARE(strip.sizes.first().code, QString("Legal"));

        // A page too long to draw: shrinking is the only way.
        std::shared_ptr<PdfFile> longPage = openPdf(pdf("too-long", {{8, 30, {{1, 1, 6, 28}}}}));
        Fit::Report tooLong = Fit::check(*longPage, {1}, settingsFor(Glossy, "Letter", false), Sides(), {});
        QCOMPARE(tooLong.tooLong, QList<int>({1}));
        QVERIFY(tooLong.sizes.isEmpty() && !tooLong.borderless);

        // Two causes at once.
        std::shared_ptr<PdfFile> mixed = openPdf(pdf("mixed", {{11, 17, {{0.5, 0.5, 10, 16}}}, {8.5, 11, {}, {{0, 0, 8.5, 11}}}}));
        Fit::Report both = Fit::check(*mixed, {1, 2}, settingsFor(Glossy, "Letter", false), Sides(), {});
        QCOMPARE(both.bigger, QList<int>({1}));
        QCOMPARE(both.edges, QList<int>({2}));
        QVERIFY(!both.borderless);  // Borderless alone doesn't fit the 11 x 17 page

        // Nothing to fix.
        QVERIFY(Fit::check(*chest, {1, 2, 3}, settingsFor(Glossy, "Letter", false), Sides(), {}).isEmpty());
    }

    void aBorderlessSizeTheDriverDoesntListIsOfferedWithBordersOff()
    {
        // Borderless is on; 11x14 fits with borders, but the driver doesn't list 11x14 borderless.
        std::shared_ptr<PdfFile> file = openPdf(pdf("keep", {{11, 8.5, {{0.5, 0.5, 10, 7.5}}}}));
        Fit::Report report = Fit::check(*file, {1}, settingsFor(Glossy, "2L", true), Sides(), {"PageSize=T11X14"});
        QVERIFY(report.sizes.contains(Fit::SizeFix{"11X14", "11x14", false, true}));
        QVERIFY(report.sizes.contains(Fit::SizeFix{"Letter", "8.5x11 (Letter)", true, false}));
    }

    void aPageTooLongToDrawIsAnError()
    {
        std::shared_ptr<PdfFile> file = openPdf(pdf("long", {{8, 30, {{1, 1, 6, 28}}}, {8.5, 11, {{1, 1, 6.5, 9}}}}));
        QVERIFY(!file->canDraw(1, 100));
        QVERIFY(file->canDraw(1, 80));
        QVERIFY(!file->canDraw(1, 81));
        SheetSize letter = Et8550::sheetFor(Glossy, "Letter", false);
        QVERIFY(file->needsShrinking(letter, Sides()));
        try {
            file->draw(keyFor(1, letter, Sides(), 100));
            QFAIL("a page longer than 24 inches was drawn");
        } catch (const PrintProblem &problem) {
            QCOMPARE(problem.message(), Advice::tooLong(1, 8, 30));
        }
        int percent = file->shrinkPercent(letter, Sides());
        QVERIFY(percent <= 80);
        for (int page : {1, 2}) QVERIFY(!file->draw(keyFor(page, letter, Sides(), percent))->cutOff);
    }

    // ---- Shrinking

    void shrinkingIsOffWhenEveryPageFits()
    {
        std::shared_ptr<PdfFile> file = openPdf(pdf("fits", {{8.5, 11, {{0.5, 0.5, 7.5, 10}}}, {4, 6, {{0.2, 0.2, 3.6, 5.6}}}}));
        SheetSize letter = Et8550::sheetFor(Glossy, "Letter", false);
        QVERIFY(!file->needsShrinking(letter, Sides()));
        QCOMPARE(file->shrinkPercent(letter, Sides()), 100);
        QVERIFY(file->needsShrinking(Et8550::sheetFor(Glossy, "2L", false), Sides()));
    }

    void shrinkingFindsTheLargestPercentageForEveryPage_data()
    {
        QTest::addColumn<QString>("paperType");
        QTest::addColumn<QString>("size");
        QTest::addColumn<bool>("borderless");
        QTest::addColumn<bool>("bothSides");
        QTest::newRow("5x7") << Glossy << "2L" << false << false;
        QTest::newRow("5x7 borderless") << Glossy << "2L" << true << false;
        QTest::newRow("5x7 both sides") << Glossy << "2L" << false << true;
        QTest::newRow("4x6") << Glossy << "4X6FULL" << false << false;
        QTest::newRow("thick Letter") << Thick << "Letter" << false << false;
        QTest::newRow("8x10 both sides") << Glossy << "8x10" << false << true;
    }

    void shrinkingFindsTheLargestPercentageForEveryPage()
    {
        QFETCH(QString, paperType);
        QFETCH(QString, size);
        QFETCH(bool, borderless);
        QFETCH(bool, bothSides);
        Sides sides = bothSides ? bothSidesOf(3) : Sides();
        // Like the chest PDF: two wide pages with artwork set in by different amounts, and a tall page.
        std::shared_ptr<PdfFile> file = openPdf(pdf("shrink", {
                                                                  {11, 8.5, {{1.1, 1.1, 8.7, 6.3}}},
                                                                  {11, 8.5, {{0.6, 0.4, 9.8, 7.7}}},
                                                                  {8.5, 11, {{0.3, 0.2, 7.9, 10.6}}, {{4, 5, 0.5, 0.5}}},
                                                              }));
        SheetSize sheet = Et8550::sheetFor(paperType, size, borderless);
        QVERIFY(file->needsShrinking(sheet, sides));
        int percent = file->shrinkPercent(sheet, sides);
        QVERIFY(percent > 1 && percent < 100);
        bool cutAtOneMore = false;
        for (int page = 1; page <= 3; page++) {
            QVERIFY2(!file->draw(keyFor(page, sheet, sides, percent))->cutOff, qPrintable(QString("page %1 at %2%").arg(page).arg(percent)));
            cutAtOneMore |= file->draw(keyFor(page, sheet, sides, percent + 1))->cutOff;
            QVERIFY(file->printsWhole(page, percent, sheet, sides));
        }
        QVERIFY2(cutAtOneMore, qPrintable(QString("every page still fits at %1%").arg(percent + 1)));
        QCOMPARE(file->shrinkPercent(sheet, sides), percent);  // kept, not worked out again
    }

    void pagesLeftOutDontDecideTheShrinking()
    {
        std::shared_ptr<PdfFile> file = openPdf(pdf("left-out", {{8.5, 11, {{1, 1, 6.5, 9}}}, {11, 17, {{0.5, 0.5, 10, 16}}}}));
        PdfFile::Sheets letter(2, Et8550::sheetFor(Glossy, "Letter", false));
        QVERIFY(file->needsShrinking(letter, Sides()));
        QVERIFY(file->shrinkPercent(letter, Sides()) < 100);
        QVERIFY(!file->needsShrinking(letter, Sides(), {1}));
        QCOMPARE(file->shrinkPercent(letter, Sides(), {1}), 100);
        QCOMPARE(file->shrinkPercent(letter, Sides(), {1, 2}), file->shrinkPercent(letter, Sides()));
    }

    void aBlankPageDoesntChangeTheShrinking()
    {
        std::shared_ptr<PdfFile> with = openPdf(pdf("blank-with", {{11, 8.5, {{0.5, 0.5, 10, 7.5}}}, {8.5, 11, {}}}));
        std::shared_ptr<PdfFile> without = openPdf(pdf("blank-without", {{11, 8.5, {{0.5, 0.5, 10, 7.5}}}}));
        SheetSize sheet = Et8550::sheetFor(Glossy, "2L", false);
        QCOMPARE(with->shrinkPercent(sheet, Sides()), without->shrinkPercent(sheet, Sides()));
    }

    void aShrunkPageIsDrawnSmaller()
    {
        std::shared_ptr<PdfFile> file = openPdf(pdf("smaller", {{11, 8.5, {{0, 0, 11, 8.5}}}}));
        std::shared_ptr<const Ink> full = file->inkOf(1, 100), half = file->inkOf(1, 50);
        QCOMPARE(full->width(), 3960);
        QCOMPARE(full->height(), 3060);
        QCOMPARE(half->width(), 1980);
        QCOMPARE(half->height(), 1530);
    }

    void whereTheArtworkIsIsKeptOnceAPageIsDrawn()
    {
        std::shared_ptr<PdfFile> file = openPdf(pdf("kept", {{8.5, 11, {{1, 1, 6.5, 9}}}, {8.5, 11, {{2, 2, 4.5, 7}}}}));
        QVERIFY(!file->knowsInk(1, 100));
        std::shared_ptr<const Ink> first = file->inkOf(1, 100);
        QVERIFY(file->knowsInk(1, 100));
        QCOMPARE(file->inkOf(1, 100), first);  // the same, not drawn again
        QVERIFY(!file->knowsInk(1, 50));
        QVERIFY(!file->knowsInk(2, 100));
        // Drawing a page for the preview or the printer keeps where its artwork is, too.
        file->draw(keyFor(2, Et8550::sheetFor(Glossy, "Letter", false), Sides(), 100));
        QVERIFY(file->knowsInk(2, 100));
        QCOMPARE(file->inkOf(2, 100)->box(), QRect(720, 720, 1620, 2520));
    }

    // ---- The words

    void notesSayHowThePageSitsOnThePaper()
    {
        QCOMPARE(Advice::sizeNote(1, 11, 8.5, "5x7", true, 100, false),
            QString("Page 1 is 11 x 8.5 in, and will print turned on its side, at exact size in the middle of the 5x7 paper chosen in Print settings."));
        QCOMPARE(Advice::sizeNote(1, 4, 6, "8.5x11 (Letter)", false, 100, false),
            QString("Page 1 is 4 x 6 in, and will print at exact size in the middle of the 8.5x11 (Letter) paper chosen in Print settings."));
        QCOMPARE(Advice::sizeNote(1, 11, 8.5, "5x7", true, 58, false),
            QString("Every page of the PDF will print at 58% of its size. Page 1 is 11 x 8.5 in, and will print turned on its "
                    "side in the middle of the 5x7 paper chosen in Print settings."));
        QCOMPARE(Advice::sizeNote(3, 8.5, 11, "5x7", false, 58, false),
            QString("Every page of the PDF will print at 58% of its size. Page 3 is 8.5 x 11 in, and will print in the middle "
                    "of the 5x7 paper chosen in Print settings."));
        QCOMPARE(Advice::sizeNote(1, 11, 8.5, "5x7", true, 75, true),
            QString("Page 1 is 11 x 8.5 in, and will print at 75% of its size, turned on its side, in the middle of the 5x7 paper chosen in Print settings."));
        QCOMPARE(Advice::sizeNote(1, 8.27, 11.69, "5x7", false, 52, true),
            QString("Page 1 is 8.27 x 11.69 in, and will print at 52% of its size in the middle of the 5x7 paper chosen in Print settings."));
    }

    void thePdfsNotesFollowThePage()
    {
        std::shared_ptr<PdfFile> file = openPdf(pdf("notes", {{11, 8.5, {{1, 1, 9, 6.5}}}, {8.5, 11, {{1, 1, 6.5, 9}}}}));
        SheetSize letter = Et8550::sheetFor(Glossy, "Letter", false), photo = Et8550::sheetFor(Glossy, "2L", false);
        // The size of the paper, either way up: nothing to say.
        QCOMPARE(file->sizeNote(keyFor(1, letter, Sides(), 100), true), std::nullopt);
        QCOMPARE(file->sizeNote(keyFor(2, letter, Sides(), 100), false), std::nullopt);
        QCOMPARE(file->sizeNote(keyFor(1, photo, Sides(), 100), true),
            std::optional(Advice::sizeNote(1, 11, 8.5, "5x7", true, 100, false)));
        QCOMPARE(file->sizeNote(keyFor(2, letter, Sides(), 90), false),
            std::optional(Advice::sizeNote(2, 8.5, 11, "8.5x11 (Letter)", false, 90, false)));
        // What the note says about turning is what drawing did.
        QVERIFY(file->draw(keyFor(1, photo, Sides(), 100))->turned);
        QVERIFY(!file->draw(keyFor(2, photo, Sides(), 100))->turned);
    }

    void thePanelsWordsHaveEveryVariant()
    {
        std::shared_ptr<PdfFile> three = openPdf(pdf("words3", {{11, 8.5, {}}, {11, 8.5, {}}, {8.5, 11, {}}}));
        std::shared_ptr<PdfFile> same = openPdf(pdf("words-same", {{11, 8.5, {}}, {11, 8.5, {}}}));
        std::shared_ptr<PdfFile> sizes = openPdf(pdf("words-sizes", {{4, 6, {}}, {5, 7, {}}, {8.5, 11, {}}, {8.5, 11, {}}}));
        std::shared_ptr<PdfFile> one = openPdf(pdf("words1", {{8, 30, {}}}));
        Profile photo = settingsFor(Glossy, "2L", true);
        auto bigger = [](QList<int> pages) {
            Fit::Report report;
            report.bigger = pages;
            return report;
        };
        const QString cut = " Artwork that doesn't fit on the 5x7 paper will be cut off.";
        // Bigger: every page, some pages, one page, and the sizes grouped.
        Advice::FitWords words = Advice::fitWords(bigger({1, 2, 3}), *three, photo);
        QVERIFY(!words.error);
        QCOMPARE(words.headline, QString("The PDF's pages are bigger than the 5x7 paper chosen in Print settings"));
        QCOMPARE(words.line, "Pages 1 and 2 are 11 x 8.5 in, and page 3 is 8.5 x 11 in." + cut);
        QVERIFY(words.others.isEmpty());
        words = Advice::fitWords(bigger({1, 2}), *three, photo);
        QCOMPARE(words.headline, QString("Pages 1 and 2 are bigger than the 5x7 paper chosen in Print settings"));
        QCOMPARE(words.line, "Pages 1 and 2 are 11 x 8.5 in." + cut);
        words = Advice::fitWords(bigger({3}), *three, photo);
        QCOMPARE(words.headline, QString("Page 3 is bigger than the 5x7 paper chosen in Print settings"));
        QCOMPARE(words.line, "Page 3 is 8.5 x 11 in." + cut);
        words = Advice::fitWords(bigger({1, 2}), *same, photo);
        QCOMPARE(words.headline, QString("The PDF's pages are bigger than the 5x7 paper chosen in Print settings"));
        QCOMPARE(words.line, "Every page is 11 x 8.5 in." + cut);
        words = Advice::fitWords(bigger({1, 2, 3, 4}), *sizes, settingsFor(Glossy, "4X6FULL", true));
        QCOMPARE(words.line, QString("Page 1 is 4 x 6 in, page 2 is 5 x 7 in, and pages 3 and 4 are 8.5 x 11 in. Artwork that "
                                     "doesn't fit on the 4x6 paper will be cut off."));
        words = Advice::fitWords(bigger({1}), *one, photo);
        QCOMPARE(words.headline, QString("Page 1 is bigger than the 5x7 paper chosen in Print settings"));

        // Too long: an error.
        Fit::Report longReport;
        longReport.tooLong = {1};
        words = Advice::fitWords(longReport, *one, settingsFor(Glossy, "Letter", false));
        QVERIFY(words.error);
        QCOMPARE(words.headline, QString("Page 1 is too long to print at its true size"));
        QCOMPARE(words.line, QString("Page 1 is 8 x 30 in, and pages longer than 24 inches print only with Shrink pages to fit the "
                                     "paper turned on."));
        QCOMPARE(words.headline + ". " + words.line, Advice::tooLong(1, 8, 30));
        std::shared_ptr<PdfFile> longs = openPdf(pdf("longs", {{8, 30, {}}, {8, 30, {}}, {10, 40, {}}}));
        longReport.tooLong = {1, 2};
        words = Advice::fitWords(longReport, *longs, settingsFor(Glossy, "Letter", false));
        QCOMPARE(words.headline, QString("Pages 1 and 2 are too long to print at their true size"));
        QCOMPARE(words.line, QString("Pages 1 and 2 are 8 x 30 in, and pages longer than 24 inches print only with Shrink pages to "
                                     "fit the paper turned on."));
        longReport.tooLong = {1, 3};
        words = Advice::fitWords(longReport, *longs, settingsFor(Glossy, "Letter", false));
        QCOMPARE(words.line, QString("Page 1 is 8 x 30 in, and page 3 is 10 x 40 in. Pages longer than 24 inches print only with "
                                     "Shrink pages to fit the paper turned on."));

        // Thick paper's strip, and artwork to the edges.
        Fit::Report strip;
        strip.thickStrip = {2};
        words = Advice::fitWords(strip, *three, settingsFor(Thick, "Letter", false));
        QCOMPARE(words.headline, QString("Page 2 has artwork where thick paper can't print"));
        QCOMPARE(words.line, QString("With Thick paper, 0.6 to 0.8 mm chosen in Print settings, the bottom 20 mm (about 3/4 inch) of "
                                     "each sheet of paper stays white, so artwork there will be cut off."));
        strip.thickStrip = {2, 3};
        QCOMPARE(Advice::fitWords(strip, *three, settingsFor(Thick, "Letter", false)).headline,
            QString("Pages 2 and 3 have artwork where thick paper can't print"));
        Fit::Report edges;
        edges.edges = {1};
        words = Advice::fitWords(edges, *three, settingsFor(Glossy, "Letter", false));
        QCOMPARE(words.headline, QString("Page 1 has artwork to its edges, and Borderless is off in Print settings"));
        QCOMPARE(words.line, QString("With borders, the printer leaves the outer 1/8 inch of each sheet of paper white, so artwork "
                                     "there will be cut off."));
        edges.edges = {1, 2};
        QCOMPARE(Advice::fitWords(edges, *three, settingsFor(Glossy, "Letter", false)).headline,
            QString("Pages 1 and 2 have artwork to their edges, and Borderless is off in Print settings"));

        // Several causes: the most serious leads, the others follow as lines of their own.
        Fit::Report several;
        several.tooLong = {1};
        several.bigger = {2};
        several.edges = {3};
        words = Advice::fitWords(several, *longs, settingsFor(Glossy, "Letter", false));
        QVERIFY(words.error);
        QCOMPARE(words.headline, QString("Page 1 is too long to print at its true size"));
        QCOMPARE(words.others, QStringList({"Page 2 is bigger than the 8.5x11 (Letter) paper chosen in Print settings. Page 2 is 8 x 30 "
                                            "in. Artwork that doesn't fit on the 8.5x11 (Letter) paper will be cut off.",
                                       "Page 3 has artwork to its edges, and Borderless is off in Print settings. With borders, the "
                                       "printer leaves the outer 1/8 inch of each sheet of paper white, so artwork there will be cut off."}));
        QCOMPARE(Advice::fitWords(Fit::Report{}, *three, photo).headline, QString());

        // The fixes.
        QCOMPARE(Advice::fixesHeading(), QString("Ways to print all the artwork:"));
        Fit::SizeFix letter{"Letter", "8.5x11 (Letter)", false, false}, a4{"A4", "210x297 mm (A4)", true, true},
            off{"11X14", "11x14", false, true};
        QCOMPARE(Advice::sizeFixButton(letter), QString("Change the paper size to 8.5x11 (Letter)"));
        QCOMPARE(Advice::sizeFixButton(a4), QString("Change the paper size to 210x297 mm (A4) and turn on Borderless"));
        QCOMPARE(Advice::sizeFixButton(off), QString("Change the paper size to 11x14 and turn off Borderless"));
        QCOMPARE(Advice::sizeFixEntry(letter, true), QString("8.5x11 (Letter) (recommended)"));
        QCOMPARE(Advice::sizeFixEntry(letter, false), QString("8.5x11 (Letter)"));
        QCOMPARE(Advice::sizeFixEntry(a4, false), QString("210x297 mm (A4), with Borderless on"));
        QCOMPARE(Advice::sizeFixEntry(a4, true), QString("210x297 mm (A4), with Borderless on (recommended)"));
        QCOMPARE(Advice::sizeFixEntry(off, false), QString("11x14, with Borderless off"));
        QCOMPARE(Advice::borderlessButton(), QString("Turn on Borderless"));
        QCOMPARE(Advice::shrinkButton(61), QString("Turn on Shrink pages to fit the paper (61%)"));
    }

    void thePanelShowsTheCauseAndTheFixes()
    {
        QWidget window;
        auto *panel = new FitPanel(&window);
        window.resize(500, 600);
        panel->setGeometry(0, 0, 500, 400);
        std::shared_ptr<PdfFile> three = openPdf(pdf("panel", {{11, 8.5, {}}, {11, 8.5, {}}, {8.5, 11, {}}}));
        Profile photo = settingsFor(Glossy, "2L", true);
        Fit::Report report;
        report.bigger = {1, 2, 3};
        report.sizes = {{"Letter", "8.5x11 (Letter)", true, false}, {"A4", "210x297 mm (A4)", true, false},
            {"11X14", "11x14", false, true}};
        QSignalSpy sizes(panel, &FitPanel::sizeChosen), borderless(panel, &FitPanel::borderlessChosen),
            shrink(panel, &FitPanel::shrinkChosen);
        panel->setReport(report, Advice::fitWords(report, *three, photo), 61);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(panel->isVisible());
        QCOMPARE(panel->m_headline->text(), QString("The PDF's pages are bigger than the 5x7 paper chosen in Print settings"));
        QVERIFY(panel->m_heading->isVisible());
        QCOMPARE(panel->m_size->label(), QString("Change the paper size to 8.5x11 (Letter)"));
        QStringList entries;
        for (QAction *action : panel->m_sizes->actions()) entries << action->text();
        QCOMPARE(entries, QStringList({"8.5x11 (Letter) (recommended)", "210x297 mm (A4)", "11x14, with Borderless off"}));
        QVERIFY(!panel->m_borderless->isVisible());
        QVERIFY(panel->m_shrink->isVisible());
        QCOMPARE(panel->m_shrink->label(), QString("Turn on Shrink pages to fit the paper (61%)"));

        // The main part of the split button takes the recommended size; the menu takes any size.
        panel->m_size->click();
        QCOMPARE(sizes.size(), 1);
        QCOMPARE(sizes.at(0).at(0).value<Fit::SizeFix>(), report.sizes[0]);
        panel->m_sizes->actions()[2]->trigger();
        QCOMPARE(sizes.at(1).at(0).value<Fit::SizeFix>(), report.sizes[2]);
        panel->m_shrink->click();
        QCOMPARE(shrink.size(), 1);

        // The group fix, when there is one.
        QSignalSpy groups(panel, &FitPanel::groupsChosen);
        Fit::Report grouped = report;
        grouped.groups = {{{1, 2}, {"Letter", "8.5x11 (Letter)", true, false}, false}, {{3}, {"2L", "5x7", true, false}, true}};
        panel->setReport(grouped, Advice::fitWords(grouped, *three, photo), 61);
        QVERIFY(panel->m_groups->isVisible());
        QCOMPARE(panel->m_groups->label(), QString("Print pages 1 and 2 on 8.5x11 (Letter) and page 3 on 5x7"));
        panel->m_groups->click();
        QCOMPARE(groups.size(), 1);
        QCOMPARE(groups.at(0).at(0).value<QList<Fit::Group>>(), grouped.groups);
        // Only the fixes there are; Borderless when it fixes the print.
        Fit::Report edges;
        edges.edges = {1};
        edges.borderless = true;
        panel->setReport(edges, Advice::fitWords(edges, *three, settingsFor(Glossy, "Letter", false)), std::nullopt);
        QVERIFY(!panel->m_sizeRow->isVisible());
        QVERIFY(!panel->m_groups->isVisible());
        QVERIFY(panel->m_borderless->isVisible());
        QVERIFY(!panel->m_shrink->isVisible());
        panel->m_borderless->click();
        QCOMPARE(borderless.size(), 1);
        // No fix known yet: no heading over the fixes.
        Fit::Report bare;
        bare.bigger = {1};
        panel->setReport(bare, Advice::fitWords(bare, *three, photo), std::nullopt);
        QVERIFY(!panel->m_heading->isVisible() && !panel->m_divider->isVisible());
        // Nothing wrong: no panel.
        panel->setReport(Fit::Report{}, Advice::FitWords{}, 61);
        QVERIFY(!panel->isVisible());
    }

    void theGroupFixPutsEachPageOnTheSmallestPaperThatFits()
    {
        // An 11 x 17 page and a Letter page with artwork to its edges, on Letter paper with borders.
        std::shared_ptr<PdfFile> mixed = openPdf(pdf("groups", {{11, 17, {{0.5, 0.5, 10, 16}}}, {8.5, 11, {}, {{0, 0, 8.5, 11}}},
                                                              {8.5, 11, {{1, 1, 6.5, 9}}}}));
        Fit::Report report = Fit::check(*mixed, {1, 2, 3}, settingsFor(Glossy, "Letter", false), Sides(), {});
        QList<Fit::Group> expected{{{1}, {"USB", "11x17 (Tabloid)", false, false}, false},
            {{2}, {"Letter", "8.5x11 (Letter)", true, true}, false}, {{3}, {"Letter", "8.5x11 (Letter)", false, false}, true}};
        QCOMPARE(report.groups, expected);
        QCOMPARE(Advice::groupsButton(report.groups),
            QString("Print page 1 on 11x17 (Tabloid), page 2 on 8.5x11 (Letter) with Borderless on and page 3 on 8.5x11 (Letter)"));
        // Every page on one paper that fits them all, and none fits better alone: no group fix.
        std::shared_ptr<PdfFile> same = openPdf(pdf("groups-same", {{11, 8.5, {{0.5, 0.5, 10, 7.5}}}, {11, 8.5, {{0.5, 0.5, 10, 7.5}}}}));
        QVERIFY(Fit::check(*same, {1, 2}, settingsFor(Glossy, "2L", true), Sides(), {}).groups.isEmpty());
        // On both sides, a sheet's two pages go together.
        std::shared_ptr<PdfFile> sheets = openPdf(pdf("groups-sheets", {{11, 17, {{0.5, 0.5, 10, 16}}}, {8.5, 11, {{1, 1, 6.5, 9}}},
                                                                       {8.5, 11, {{1, 1, 6.5, 9}}}, {8.5, 11, {{1, 1, 6.5, 9}}}}));
        Fit::Report paired = Fit::check(*sheets, {1, 2, 3, 4}, settingsFor(Glossy, "Letter", false), bothSidesOf(4), {});
        QCOMPARE(paired.groups.size(), 2);
        QCOMPARE(paired.groups[0].pages, QList<int>({1, 2}));
        QCOMPARE(paired.groups[1].pages, QList<int>({3, 4}));
        QVERIFY(paired.groups[1].stays);
        QCOMPARE(Advice::groupsButton(paired.groups), QString("Print pages 1 and 2 on 11x17 (Tabloid) and pages 3 and 4 on 8.5x11 (Letter)"));
        Fit::Group off{{4}, {"11X14", "11x14", false, true}, false};
        QCOMPARE(Advice::groupsButton({off}), QString("Print page 4 on 11x14 with Borderless off"));
    }

    void shrinkingFitsEachPageToItsOwnPaper()
    {
        std::shared_ptr<PdfFile> file = openPdf(pdf("two-papers", {{11, 8.5, {{0.6, 0.4, 9.8, 7.7}}}, {11, 17, {{0.5, 0.5, 10, 16}}}}));
        SheetSize photo = Et8550::sheetFor(Glossy, "2L", false), tabloid = Et8550::sheetFor(Glossy, "USB", false);
        PdfFile::Sheets sheets{photo, tabloid};
        QVERIFY(file->needsShrinking(sheets, Sides()));
        int percent = file->shrinkPercent(sheets, Sides());
        QVERIFY(percent > 1 && percent < 100);
        QVERIFY(!file->draw(keyFor(1, photo, Sides(), percent))->cutOff);
        QVERIFY(!file->draw(keyFor(2, tabloid, Sides(), percent))->cutOff);
        QVERIFY(file->draw(keyFor(1, photo, Sides(), percent + 1))->cutOff || file->draw(keyFor(2, tabloid, Sides(), percent + 1))->cutOff);
        // The page on Tabloid fits at exact size; the page on 5x7 decides the percentage.
        QVERIFY(file->printsWhole(2, 100, tabloid, Sides()));
        QCOMPARE(file->shrinkPercent(PdfFile::Sheets{photo, photo}, Sides()) <= percent, true);
        // Both pages on paper that fits them: nothing to shrink.
        QVERIFY(!file->needsShrinking(PdfFile::Sheets{tabloid, tabloid}, Sides()));
    }

    void longButtonLabelsWrapInANarrowPanel()
    {
        WrappingButton button("Change the paper size to 210x297 mm (A4) and turn on Borderless");
        int oneLine = QPushButton("x").sizeHint().height();
        QVERIFY(button.sizeHint().width() > 300);
        QCOMPARE(button.heightForWidth(button.sizeHint().width()), std::max(oneLine, button.heightForWidth(button.sizeHint().width())));
        // Narrow, the label takes more lines and the button grows to hold them.
        QVERIFY(button.heightForWidth(160) > button.heightForWidth(600));
        QVERIFY(button.minimumSizeHint().width() < 160);
        button.show();
        QVERIFY(QTest::qWaitForWindowExposed(&button));
        button.resize(160, button.heightForWidth(160));
        QCoreApplication::processEvents();
        QLabel *label = button.findChild<QLabel *>();
        QVERIFY(label->height() >= label->heightForWidth(label->width()));
        QCOMPARE(button.accessibleName(), button.label());
    }

    void theOtherPageWordsHaveEveryCount()
    {
        QCOMPARE(Advice::tooLong(4, 9, 30.5), QString("Page 4 is too long to print at its true size. Page 4 is 9 x 30.5 in, and pages "
                                                      "longer than 24 inches print only with Shrink pages to fit the paper turned on."));
        QCOMPARE(Advice::number(8.5), QString("8.5"));
        QCOMPARE(Advice::number(11), QString("11"));
        QCOMPARE(Advice::number(8.2677), QString("8.27"));
        QCOMPARE(Advice::number(0.004), QString("0"));
    }

    void unlistedSettingsSayWhatToChange()
    {
        Profile settings;
        settings.paper = "PLATINA_HIGH";
        settings.size = "Letter";
        settings.borderless = true;
        settings.source = Et8550::RearFeed;
        settings.ink = "COLOR";
        using Advice::Unlisted;
        QCOMPARE(Advice::chosenUnlisted(settings, {}), QList<Unlisted>());
        QCOMPARE(Advice::chosenUnlisted(settings, {"MediaType=PLATINA_HIGH", "MediaType=PLAIN_HIGH"}),
            QList<Unlisted>({{"Epson Ultra Glossy, max", "Choose another paper type."}}));
        QCOMPARE(Advice::chosenUnlisted(settings, {"PageSize=TLetter"}),
            QList<Unlisted>({{"8.5x11 (Letter), borderless", "Choose another paper size, or turn off Borderless."}}));
        QCOMPARE(Advice::chosenUnlisted(settings, {"PageSize=TLetter", "PageSize=Letter"}),
            QList<Unlisted>({{"8.5x11 (Letter)", "Choose another paper size."}}));
        QCOMPARE(Advice::chosenUnlisted(settings, {"PageSize=Letter"}), QList<Unlisted>());  // with borders isn't chosen
        settings.borderless = false;
        QCOMPARE(Advice::chosenUnlisted(settings, {"PageSize=Letter"}),
            QList<Unlisted>({{"8.5x11 (Letter), with borders", "Choose another paper size, or turn on Borderless."}}));
        Profile thick = settings;
        thick.paper = Thick;
        thick.repair();
        QCOMPARE(Advice::chosenUnlisted(thick, {"PageSize=Letter"}),
            QList<Unlisted>({{"8.5x11 (Letter), with borders", "Choose another paper size."}}));
        QCOMPARE(Advice::chosenUnlisted(settings, {"InputSlot=RearPaperFeed"}),
            QList<Unlisted>({{"Rear paper feed", "Choose another paper source."}}));
        QCOMPARE(Advice::chosenUnlisted(settings, {"Ink=COLOR"}), QList<Unlisted>({{"Color", "Choose another ink."}}));
        QList<Unlisted> two = Advice::chosenUnlisted(settings, {"MediaType=PLATINA_HIGH", "PageSize=Letter", "Ink=MONO"});
        QCOMPARE(two.size(), 2);

        QCOMPARE(Advice::unlistedChosen({}), QString());
        QCOMPARE(Advice::unlistedChosen({{"Epson Ultra Glossy, max", "Choose another paper type."}}),
            QString("The print settings include a setting that Epson's driver for the chosen printer doesn't list: "
                    "Epson Ultra Glossy, max. Choose another paper type."));
        QCOMPARE(Advice::unlistedChosen({{"Epson Ultra Glossy, max", "Choose another paper type."},
                     {"8.5x11 (Letter), borderless", "Choose another paper size, or turn off Borderless."}}),
            QString("The print settings include settings that Epson's driver for the chosen printer doesn't list: "
                    "Epson Ultra Glossy, max; 8.5x11 (Letter), borderless. Choose another paper type. Choose another paper "
                    "size, or turn off Borderless."));

        // On the Print step, the pages whose print settings they are, when there's more than one set.
        QCOMPARE(Advice::unlistedBeforePrinting({}, {1}), QString());
        QCOMPARE(Advice::unlistedBeforePrinting({{"Epson Ultra Glossy, max", "Choose another paper type."}}, {1, 2, 3, 4}),
            QString("Printing is disabled, because the print settings for pages 1 to 4 include a setting that Epson's driver "
                    "for the chosen printer doesn't list: Epson Ultra Glossy, max. To print, go back to Print settings and choose "
                    "another paper type."));
        QCOMPARE(Advice::unlistedBeforePrinting({{"Color", "Choose another ink."}}, {}),
            QString("Printing is disabled, because the print settings include a setting that Epson's driver for the chosen "
                    "printer doesn't list: Color. To print, go back to Print settings and choose another ink."));
    }

    void pagesAreNamedAsSpans()
    {
        QCOMPARE(Advice::pageSpan({5}), QString("page 5"));
        QCOMPARE(Advice::pageSpan({1, 2}), QString("pages 1 and 2"));
        QCOMPARE(Advice::pageSpan({4, 3, 2, 1}), QString("pages 1 to 4"));
        QCOMPARE(Advice::pageSpan({1, 2, 3, 4, 6}), QString("pages 1 to 4 and 6"));
        QCOMPARE(Advice::pageSpan({1, 3, 5}), QString("pages 1, 3 and 5"));
        QCOMPARE(Advice::pageSpan({1, 2, 4, 5, 6, 9}), QString("pages 1, 2, 4 to 6 and 9"));
        QCOMPARE(Advice::pagesList({1, 2, 5}), QString("Pages 1, 2 and 5"));
        QCOMPARE(Advice::pagesList({3}), QString("Page 3"));
        // In the order the pages print, where the span is in page order.
        QCOMPARE(Advice::pagesList({3, 1, 2}), QString("Pages 3, 1 and 2"));
        QCOMPARE(Advice::pageSpan({3, 1, 2}), QString("pages 1 to 3"));
    }

    void aLongListOfPagesStaysShort()
    {
        QList<int> every, odd;
        for (int page = 1; page <= 250; page++) {
            every << page;
            if (page % 2) odd << page;
        }
        QCOMPARE(Advice::pagesList(every), QString("Pages 1 to 250"));
        QCOMPARE(Advice::pageSpan(odd), QString("pages 1, 3, 5, 7, 9, 11, 13 and 118 more"));
        QCOMPARE(Advice::pagesList(odd.mid(0, 8)), QString("Pages 1, 3, 5, 7, 9, 11, 13 and 15"));
        // A span counts every page in it.
        QCOMPARE(Advice::pageSpan({1, 2, 3, 5, 7, 9, 11, 13, 15, 17, 18, 19, 21}), QString("pages 1 to 3, 5, 7, 9, 11, 13, 15 and 4 more"));

        // Scanned pages, each a little different in size.
        QList<PdfPage> scans;
        for (int i = 0; i < 6; i++) scans.append({8.5, 11 + i * 0.25, {}});
        Fit::Report report;
        report.bigger = {1, 2, 3, 4, 5, 6};
        Advice::FitWords words = Advice::fitWords(report, *openPdf(pdf("scans", scans)), settingsFor(Glossy, "2L", true));
        QCOMPARE(words.line, QString("Page 1 is 8.5 x 11 in, page 2 is 8.5 x 11.25 in, page 3 is 8.5 x 11.5 in, and 3 more pages are other "
                                     "sizes. Artwork that doesn't fit on the 5x7 paper will be cut off."));
    }

    // ---- Files that need care

    /// A PDF of one page of this size, in points, turned to show as the PDF says.
    QString turnedPdf(const QString &name, int width, int height, int turned)
    {
        const QByteArray artwork = "0 g 72 72 144 36 re f";
        QList<QByteArray> objects{"<< /Type /Catalog /Pages 2 0 R >>", "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            QString("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 %1 %2] /Rotate %3 /Contents 4 0 R /Resources << >> >>")
                .arg(width).arg(height).arg(turned).toLatin1(),
            "<< /Length " + QByteArray::number(artwork.size()) + " >>\nstream\n" + artwork + "\nendstream"};
        QByteArray text = "%PDF-1.7\n", table = "0000000000 65535 f \n";
        for (int i = 0; i < objects.size(); i++) {
            table += QByteArray::number(text.size()).rightJustified(10, '0') + " 00000 n \n";
            text += QByteArray::number(i + 1) + " 0 obj\n" + objects[i] + "\nendobj\n";
        }
        qsizetype at = text.size();
        text += "xref\n0 5\n" + table + "trailer << /Size 5 /Root 1 0 R >>\nstartxref\n" + QByteArray::number(at) + "\n%%EOF\n";
        QFile file(m_folder.filePath(name + ".pdf"));
        if (!file.open(QIODevice::WriteOnly)) return {};
        file.write(text);
        return file.fileName();
    }

    void aPageTurnedInThePdfHasTheSizeItShows()
    {
        for (int turned : {0, 90, 180, 270}) {
            std::shared_ptr<PdfFile> file = openPdf(turnedPdf(QString("turned%1").arg(turned), 612, 792, turned));
            bool wide = turned % 180 == 90;
            QCOMPARE(file->pageSize(1), (wide ? std::pair(11.0, 8.5) : std::pair(8.5, 11.0)));
            std::shared_ptr<const Ink> ink = file->inkOf(1, 100);
            QCOMPARE(QSize(ink->width(), ink->height()), wide ? QSize(3960, 3060) : QSize(3060, 3960));
        }
    }

    void theLargestPageIsDrawn()
    {
        int side = PdfFile::LongestSide * 72;
        std::shared_ptr<PdfFile> file = openPdf(turnedPdf("largest", side, side, 0));
        QVERIFY(file->canDraw(1, 100));
        std::shared_ptr<const Ink> ink = file->inkOf(1, 100);
        QCOMPARE(QSize(ink->width(), ink->height()), QSize(8640, 8640));
        QVERIFY(!ink->isEmpty());
    }

    void drawingStopsForAFileNotOnShow()
    {
        std::shared_ptr<PdfFile> file = openPdf(turnedPdf("abandoned", 612, 792, 0));
        file->abandon();
        QVERIFY_THROWS_EXCEPTION(PrintProblem, file->inkOf(1, 100));
    }

    void aPhotoOfManyMegapixelsOpens()
    {
        QImage photo(9000, 8000, QImage::Format_RGB32);  // takes 275 MiB, and Qt stops at 256 unless told
        photo.fill(Qt::darkGreen);
        QString path = m_folder.filePath("many.jpg");
        QVERIFY(photo.save(path, "JPEG", 50));
        photo = {};
        QVERIFY(OpenFile::open(path) != nullptr);
    }

    void aPhotoTooLargeToOpenSaysSo()
    {
        // A small photo whose header says 20000 x 20000 pixels.
        QString path = m_folder.filePath("huge.png");
        QVERIFY(QImage(4, 4, QImage::Format_RGB32).save(path, "PNG"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadWrite));
        QByteArray text = file.readAll();
        for (int at : {16, 20}) text.replace(at, 4, QByteArray::fromHex("00004e20"));
        uint32_t check = uint32_t(crc32(0, reinterpret_cast<const Bytef *>(text.constData() + 12), 17));
        for (int i = 0; i < 4; i++) text[29 + i] = char(check >> (24 - 8 * i));
        file.seek(0);
        file.write(text);
        file.close();
        try {
            OpenFile::open(path);
            QFAIL("The photo opened.");
        } catch (const PrintProblem &problem) {
            QCOMPARE(problem.message(), QString("huge.png is too large to open. The photo is 20000 x 20000 pixels, about 400 megapixels, "
                                                "and the app opens photos up to 268 megapixels."));
        }
    }

    /// A photo's color profile with these primary colors, as X, Y and Z of red, green and blue, and one curve for all three.
    static QByteArray colorProfile(const std::array<double, 9> &primaries, const QByteArray &curve)
    {
        auto whole = [](uint32_t value) {
            QByteArray bytes(4, '\0');
            for (int i = 0; i < 4; i++) bytes[i] = char(value >> (24 - 8 * i));
            return bytes;
        };
        QByteArray head(128, '\0'), tags, data;
        head.replace(16, 4, "RGB ").replace(20, 4, "XYZ ");
        const uint32_t start = 128 + 4 + 6 * 12;
        const char *names[] = {"r", "g", "b"};
        for (int c = 0; c < 3; c++) {
            tags += QByteArray(names[c]) + "XYZ" + whole(start + uint32_t(data.size())) + whole(20);
            data += "XYZ " + whole(0);
            for (int part = 0; part < 3; part++) data += whole(uint32_t(int32_t(std::lround(primaries[size_t(c * 3 + part)] * 65536))));
            tags += QByteArray(names[c]) + "TRC" + whole(start + uint32_t(data.size())) + whole(uint32_t(curve.size()));
            data += curve;
        }
        return head + whole(6) + tags + data;
    }

    void aColorProfileThatMakesNoSenseIsLeftOut()
    {
        const std::array<double, 9> p3{0.5151, 0.2412, -0.0011, 0.2919, 0.6922, 0.0419, 0.1572, 0.0666, 0.7841};
        const QByteArray gamma = QByteArray("curv") + QByteArray::fromHex("00000000" "00000001" "0233");
        // A para curve of type 1, (a x + b) to the power g, with a power of 2.2, an a of -1 and a b of 0.5.
        const QByteArray impossible = QByteArray("para") + QByteArray::fromHex("00000000" "00010000" "00023333" "ffff0000" "00008000");
        std::shared_ptr<const ColorProfile> good = ColorProfile::read(colorProfile(p3, gamma));
        QVERIFY(good);
        Dots dots(std::vector<uint8_t>{255, 255, 255, 0, 0, 0, 200, 40, 90}, 3, 1);
        good->apply(dots);
        QCOMPARE(dots.bytes[0], uint8_t(255));
        QCOMPARE(dots.bytes[3], uint8_t(0));

        QVERIFY(!ColorProfile::read(colorProfile({}, gamma)));  // no light at all
        std::array<double, 9> less = p3;
        for (double &part : less) part = -part;
        QVERIFY(!ColorProfile::read(colorProfile(less, gamma)));
        QVERIFY(!ColorProfile::read(colorProfile(p3, impossible)));
        // A curve that says it's longer than the profile.
        QVERIFY(!ColorProfile::read(colorProfile(p3, QByteArray("curv") + QByteArray::fromHex("00000000" "7fffffff" "0000"))));
    }

    // ---- Lining up fronts and backs

    /// The sheet sent for a back, worked out dot by dot: each dot the driver takes shows the page moved by the
    /// offset, white where the printer doesn't reach.
    void backsAreSentMovedByTheOffset()
    {
        std::mt19937 random(11);
        int checked = 0;
        for (const QString &code : {QString("4X6FULL"), QString("Letter")})
            for (const QString &paperType : {Glossy, Thick})
                for (bool borderless : {false, true}) {
                    if (borderless && paperType == Thick) continue;
                    Profile settings = settingsFor(paperType, code, borderless);
                    SheetSize size = settings.sheet();
                    // Artwork to every edge, and scattered over the page.
                    QList<QRect> boxes = outline(QRect(0, 0, size.width, size.height));
                    for (int i = 0; i < 40; i++)
                        boxes << QRect(int(random() % size.width), int(random() % size.height), 3 + int(random() % 200), 3 + int(random() % 200));
                    Dots page = picture(size.width, size.height, boxes);
                    for (BackOffset offset : {BackOffset{0, 0}, BackOffset{3, -1}, BackOffset{-25, 25}, BackOffset{25, -25}}) {
                        size.backShift = offset.shift();
                        Shift moved = size.backShift;
                        Dots sent = Printer::forDriver(*Sheet::place(page, size, true, false).dots, settings, moved);
                        // Where the driver's first dot is on the paper.
                        int left = borderless ? -size.overrun.left : 42, top = borderless ? -size.overrun.top : 42;
                        QCOMPARE(sent.width, borderless ? size.width + size.overrun.left + size.overrun.right : size.width - 84);
                        QCOMPARE(sent.height, borderless ? size.height + size.overrun.top + size.overrun.bottom : size.height - 84);
                        int lowest = paperType == Thick ? size.height - 283 : size.height + 1000;
                        int wrong = 0;
                        for (int y = 0; y < sent.height; y++)
                            for (int x = 0; x < sent.width; x++) {
                                int px = x + left - moved.right, py = y + top - moved.down;
                                bool black = px >= 0 && py >= 0 && px < size.width && py < size.height && y + top < lowest && inked(page, px, py);
                                if (inked(sent, x, y) != black) wrong++;
                            }
                        QVERIFY2(wrong == 0, qPrintable(QString("%1, %2 and %3: %4 dots").arg(describe(size)).arg(offset.sideways)
                                                            .arg(offset.lengthwise).arg(wrong)));
                        checked++;
                    }
                }
        QCOMPARE(checked, 24);
    }

    void onlyBacksMove()
    {
        Dots page = picture(3060, 3960, outline(QRect(43, 43, 2974, 3874)) + QList<QRect>{QRect(500, 700, 90, 40)});
        for (bool borderless : {false, true}) {
            Profile settings = settingsFor(Glossy, "Letter", borderless);
            SheetSize still = settings.sheet(), moving = still;
            moving.backShift = BackOffset{12, -8}.shift();
            QCOMPARE(moving.side(false), still);
            QCOMPARE(still.side(true), still);
            QVERIFY(!(moving.side(true) == still));
            QVERIFY(Sheet::place(page, moving, false, false).dots->bytes == Sheet::place(page, still, false, false).dots->bytes);
            QVERIFY(Sheet::place(page, moving, true, false).dots->bytes != Sheet::place(page, still, true, false).dots->bytes);
        }
        // A page on one side of its sheet isn't a back, whatever the offset.
        auto file = std::dynamic_pointer_cast<PdfFile>(OpenFile::open(pdf("one-side", {{8.5, 11, {QRectF(1, 1, 2, 2)}}})));
        SheetSize letter = settingsFor(Glossy, "Letter", false).sheet(), moving = letter;
        moving.backShift = BackOffset{12, -8}.shift();
        QVERIFY(file->draw(keyFor(1, moving, Sides(), 100)) == file->draw(keyFor(1, letter, Sides(), 100)));
    }

    /// The checks for cut-off artwork go by the area the printer reaches on a back that is moved.
    void movedBacksAreCheckedWhereTheyLand()
    {
        QList<Dots> pages{
            picture(3060, 3960, outline(QRect(42, 42, 2976, 3876))),  // exactly what prints on a front
            picture(3060, 3960, outline(QRect(77, 77, 2906, 3565))),  // whole wherever the back is moved, on thick paper too
            picture(3060, 3960, outline(QRect(0, 0, 3060, 3960))),
            picture(3960, 3060, outline(QRect(60, 60, 3840, 2940))),
        };
        int cut = 0, whole = 0;
        for (const Dots &page : pages) {
            Ways ways(page);
            Ink ink(page);
            for (SheetSize size : {settingsFor(Glossy, "Letter", false).sheet(), settingsFor(Glossy, "Letter", true).sheet(),
                     settingsFor(Thick, "Letter", false).sheet()})
                for (BackOffset offset : {BackOffset{1, 0}, BackOffset{0, -1}, BackOffset{-25, 25}, BackOffset{25, -25}}) {
                    size.backShift = offset.shift();
                    for (int orientation : {1, 8}) {
                        bool answer = Sheet::whole(ink, size.side(true), orientation);
                        QCOMPARE(answer, wholeByHand(ways.turned(orientation), size.side(true)));
                        QCOMPARE(answer, !Sheet::place(page, size, true, orientation != 1).cutOff);
                        (answer ? whole : cut)++;
                    }
                    // Both sides of a sheet, pages of one shape, turn the same way, whichever side asks.
                    for (const Dots &other : pages) {
                        if (other.width != page.width) continue;
                        Ink front(other);
                        QCOMPARE(Sheet::turns(front, false, &ink, size), Sheet::turns(ink, true, &front, size));
                    }
                }
        }
        QVERIFY(cut > 0 && whole > 0);
    }

    /// Prints the test page with a printer that puts artwork in the wrong place, reads the gauges as a person
    /// would, enters the numbers, and prints again: the crosses then line up.
    void theGaugesReadTheOffsetToEnter()
    {
        struct Misfeed {
            Shift front, back;
            BackOffset read;
        };
        const QList<Misfeed> misfeeds{
            {{0, 0}, {0, 0}, {0, 0}},
            {{0, 0}, BackOffset{-7, 3}.shift(), {7, -3}},
            {{0, 0}, BackOffset{14, -12}.shift(), {-14, 12}},
            // The same error on both sides: sideways it counts twice, and lengthwise not at all.
            {{3, 5}, {3, 5}, {-4, 0}},
        };
        struct Paper {
            QString type, size;
            bool borderless;
        };
        for (const Paper &paper : {Paper{Glossy, "Letter", false}, Paper{Glossy, "Letter", true}, Paper{Thick, "Letter", false},
                 Paper{Glossy, "4X6FULL", false}, Paper{Thick, "4X6FULL", false}, Paper{Glossy, "2L", true}}) {
            Profile settings = settingsFor(paper.type, paper.size, paper.borderless);
            const SheetSize size = settings.sheet();
            const Alignment::Places places = Alignment::places(size);
            const Dots front = Alignment::front(size);

            // Whether a dot is black on the paper after printing, as seen from the front: a back is seen through the paper.
            struct Printed {
                Dots sent;
                int left, top, width;
                Shift error;
                bool back;
                bool black(int x, int y) const
                {
                    int column = (back ? width - 1 - x : x) - left - error.right, row = y - top - error.down;
                    return column >= 0 && row >= 0 && column < sent.width && row < sent.height
                        && sent.bytes[(size_t(row) * sent.width + column) * 3] < 128;
                }
            };
            auto print = [&](const Dots &page, bool back, const BackOffset &offset, const Shift &error) {
                SheetSize moved = size;
                moved.backShift = offset.shift();
                Dots sent = Printer::forDriver(*Sheet::place(page, moved, back, false).dots, settings, back ? moved.backShift : Shift{});
                return Printed{std::move(sent), paper.borderless ? -size.overrun.left : 42, paper.borderless ? -size.overrun.top : 42,
                    size.width, error, back};
            };
            // The middle of the black line nearest to a point, looking along a row or down a column.
            auto nearest = [](const Printed &side, QPoint at, bool across) {
                auto black = [&](int i) { return across ? side.black(at.x() + i, at.y()) : side.black(at.x(), at.y() + i); };
                for (int away = 0; away <= 36; away++)
                    for (int i : {-away, away})
                        if (black(i)) {
                            int first = i, last = i;
                            while (black(first - 1)) first--;
                            while (black(last + 1)) last++;
                            return (first + last) / 2;
                        }
                return 1000;
            };
            for (const Misfeed &misfeed : misfeeds) {
                Printed fronts = print(front, false, {}, misfeed.front);
                // The gauges read the same whatever offset the back is printed with.
                for (const BackOffset &before : {BackOffset{0, 0}, misfeed.read, BackOffset{-4, 6}}) {
                    Printed backs = print(Alignment::back(size, before), true, before, misfeed.back);
                    int middle = Alignment::halfMark() / 2;
                    auto read = [&](const QList<Alignment::Mark> &marks, bool sideways) {
                        QSet<int> straight;
                        for (const Alignment::Mark &mark : marks) {
                            QPoint away = sideways ? QPoint(0, middle) : QPoint(middle, 0);
                            if (nearest(fronts, mark.at - away, sideways) == nearest(backs, mark.at + away, sideways)) straight << mark.offset;
                        }
                        return straight;
                    };
                    QString what = describe(size) + QString(", printed with %1 and %2").arg(before.sideways).arg(before.lengthwise);
                    QVERIFY2(read(places.sideways, true) == QSet<int>{misfeed.read.sideways}, qPrintable(what));
                    QVERIFY2(read(places.lengthwise, false) == QSet<int>{misfeed.read.lengthwise}, qPrintable(what));
                    // The crosses line up with the numbers entered, and only then.
                    bool together = true;
                    for (QPoint cross : places.crosses) {
                        QPoint beside(cross.x() + 65, cross.y()), under(cross.x(), cross.y() + 65);
                        int down = nearest(fronts, beside, false) - nearest(backs, beside, false);
                        int right = nearest(fronts, under, true) - nearest(backs, under, true);
                        if (down || right) together = false;
                    }
                    QVERIFY2(together == (before == misfeed.read), qPrintable(what));
                }
            }
        }
    }

    void theNumbersReadAreWorkedOut()
    {
        using Alignment::Finding;
        struct Case {
            QList<std::optional<int>> read;
            Finding::Kind kind;
            std::optional<int> number;
            int before, after;
            QList<int> others;
            int tolerance = Alignment::UsualTolerance;
        };
        const std::optional<int> none;
        const QList<Case> cases{
            {{}, Finding::Nothing, none, 0, 0, {}},
            {{none, none, none}, Finding::Nothing, none, 0, 0, {}},
            // The real sheets of 2026-12-23: three, three more, and all six.
            {{5, 6, 7}, Finding::Agree, 6, 7, 1, {}},
            {{4, 5, 8}, Finding::Agree, 6, 8, 2, {}},
            {{3, 1, 1}, Finding::Agree, 2, 3, 1, {}},
            {{5, 6, 7, 4, 5, 8}, Finding::Agree, 6, 8, 2, {}},
            {{0, 0, 0}, Finding::LinedUp, 0, 0, 0, {}},
            {{1, 0, -1}, Finding::LinedUp, 0, 1, 1, {}},
            {{-7, -7, -5}, Finding::Agree, -6, 7, 1, {}},
            {{7, none, 5}, Finding::Agree, 6, 7, 1, {}},
            {{-6, -5}, Finding::Agree, -5, 6, 1, {}},
            {{6}, Finding::OneSheet, 6, 6, 0, {}},
            {{none, 0, none}, Finding::OneSheet, 0, 0, 0, {}},
            // Most sheets are close to one number.
            {{5, 16, 6}, Finding::MostSheets, 6, 16, 10, {2}},
            {{none, 5, 6, -6}, Finding::MostSheets, 5, 6, 11, {4}},
            {{6, 6, 7, 5, -20}, Finding::MostSheets, 6, 20, 26, {5}},
            {{5, 6, 6, 20, -8}, Finding::MostSheets, 6, 20, 14, {4, 5}},
            {{10, 15, 20}, Finding::Helps, 15, 20, 5, {}},
            {{1, 9}, Finding::Helps, 5, 9, 4, {}},
            {{-7, 4, 0}, Finding::Scattered, none, 7, 0, {}},
            {{-3, 6}, Finding::Scattered, none, 6, 0, {}},
            {{25, -25, 3, -9, 14}, Finding::Scattered, none, 25, 0, {}},
            // Within the tolerance as they are: a number is there only when it brings them closer.
            {{2, 2, 1}, Finding::Agree, 2, 2, 1, {}},
            {{-1, 2, 2}, Finding::LinedUp, 0, 2, 2, {}},
            {{-2, 2}, Finding::LinedUp, 0, 2, 2, {}},
            // Two and two: only halfway between them is close enough to all.
            {{10, 10, 13, 14}, Finding::Agree, 12, 14, 2, {}},
            // Another tolerance, another answer.
            {{5, 6, 7}, Finding::Agree, 6, 7, 1, {}, 1},
            {{5, 6, 8}, Finding::MostSheets, 6, 8, 2, {3}, 1},
            {{10, 15, 20}, Finding::Agree, 15, 20, 5, {}, 5},
            {{10, 15, 20}, Finding::Helps, 15, 20, 5, {}, 4},
            {{-7, 4, 0}, Finding::Agree, -1, 7, 6, {}, 7},
            {{-7, 4, 0}, Finding::Scattered, none, 7, 0, {}, 4},
        };
        for (const Case &each : cases) {
            Finding found = Alignment::study(each.read, each.tolerance);
            QStringList read;
            for (std::optional<int> reading : each.read) read << (reading ? QString::number(*reading) : "-");
            QString what = QString("[%1]: kind %2, number %3, before %4, after %5, others %6").arg(read.join(' ')).arg(found.kind)
                               .arg(found.number ? QString::number(*found.number) : "none").arg(found.before).arg(found.after).arg(found.others.size());
            QVERIFY2(found.kind == each.kind && found.number == each.number && found.before == each.before
                         && (found.kind == Finding::Scattered || found.after == each.after) && found.others == each.others, qPrintable(what));
            QCOMPARE(Alignment::explain(found, "A").isEmpty(), found.kind == Finding::Nothing);
        }
        auto says = [](const QList<std::optional<int>> &read, const char *gauge, int tolerance = Alignment::UsualTolerance) {
            return Alignment::explain(Alignment::study(read, tolerance), gauge);
        };
        QCOMPARE(says({4, 5, 8}, "A"), QString("Side to side: The app can fix this. On your sheets, the back is 0.4 to 0.8 mm too far to one side. The "
                                               "app will move it by 0.6 mm. It should then be no more than about 0.2 mm off, which counts as close enough."));
        QCOMPARE(says({-1, -3, -1}, "B"), QString("Up and down: The app can fix this. On your sheets, the back is 0.1 to 0.3 mm too low. The app will move "
                                                  "it by 0.2 mm. It should then be no more than about 0.1 mm off, the thickness of a sheet of paper."));
        QVERIFY(says({6, 6, 6}, "A").contains("the back is 0.6 mm too far to one side."));
        QVERIFY(says({0, 4, 4}, "B").contains("the back is up to 0.4 mm too high."));
        QVERIFY(says({-1, 3, 3}, "A").contains("the back is up to 0.3 mm off."));
        QCOMPARE(says({0, 0, 0}, "B"), QString("Up and down: Already lined up. The app doesn't need to move the back."));
        QCOMPARE(says({-4, 4}, "B", 5), QString("Up and down: Close enough already. The back is no more than 0.4 mm off, so the app won't move it."));
        QCOMPARE(says({2, 2, 1}, "B"), QString("Up and down: Close enough already. The back is no more than 0.2 mm off. The app will still move it by "
                                               "0.2 mm, to get it even closer."));
        QCOMPARE(says({5, 16, 6}, "A"), QString("Side to side: The app can fix this for most sheets. Most of your numbers are close to +0.6, but you typed "
                                                "+1.6 for sheet 2. Look at sheet 2 again, in case that was a mistake. If +1.6 is right, some of your prints "
                                                "may still be up to 1.0 mm off, and the rest should be close enough."));
        QVERIFY(says({5, 6, 6, 20, -8}, "A").contains("but you typed +2.0 for sheet 4 and -0.8 for sheet 5. Look at those sheets again, in case that was a "
                                                       "mistake. If the numbers are right, some"));
        QCOMPARE(says({10, 15, 20}, "B"), QString("Up and down: The app can make this better, but not perfect. On your sheets, the back is 1.0 to 2.0 mm too "
                                                  "high. The app will move it by 1.5 mm. It may then still be up to 0.5 mm off."));
        QCOMPARE(says({-7, 4, 0}, "A"), QString("Side to side: The app can't fix this. The back is in a very different place on each sheet, so there is no "
                                                "single amount the app can move it by."));
        QCOMPARE(says({-6}, "B"), QString("Up and down: The back is 0.6 mm too low on this sheet. The app will move it into place, but the next sheet "
                                          "could be different. To be sure, print 3 test sheets."));
        QCOMPARE(says({5, {}, {}}, "A"), QString("Side to side: Now type the numbers for the other sheets."));
        for (bool thick : {false, true})
            QVERIFY(Alignment::loadingTip(thick).endsWith("If they differ just as much, the cause is mechanical variation in the printer, which the app "
                                                          "can't correct."));
        // Words nobody should have to look up.
        for (const Case &each : cases)
            for (QString gauge : {"A", "B"}) {
                QString words = Alignment::explain(Alignment::study(each.read, each.tolerance), gauge) + Alignment::loadingTip(gauge == "A");
                QVERIFY2(!words.contains(QRegularExpression("offset|gauge|toleran|align|reading|deviat|lengthwise|%\\d")), qPrintable(words));
            }
        // The same numbers in another order say the same.
        for (QList<int> order : {QList<int>{5, 6, 16}, QList<int>{16, 5, 6}, QList<int>{6, 16, 5}}) {
            Finding found = Alignment::study({order[0], order[1], order[2]});
            QCOMPARE(found.number, std::optional<int>(6));
            QCOMPARE(order[found.others.value(0) - 1], 16);
            QCOMPARE(found.othersRead, QList<int>{16});
        }
    }

    void theTestPageFitsEverySheet()
    {
        for (const QString &paperType : {Glossy, Thick})
            for (SheetSize size : sheetsFor(paperType)) {
                Alignment::Places places = Alignment::places(size);
                QCOMPARE(places.sideways.size(), 55);
                QCOMPARE(places.lengthwise.size(), 55);
                QCOMPARE(places.crosses.size(), 4);
                for (BackOffset offset : {BackOffset{25, 25}, BackOffset{-25, -25}}) {
                    size.backShift = offset.shift();
                    QVERIFY2(!Sheet::place(Alignment::back(size, offset), size, true, false).cutOff, qPrintable(describe(size)));
                }
                QVERIFY2(!Sheet::place(Alignment::front(size), size, false, false).cutOff, qPrintable(describe(size)));
                // The gauges stay clear of each other and of the crosses.
                auto around = [](const QList<Alignment::Mark> &marks) {
                    QRect box;
                    for (const Alignment::Mark &mark : marks) box |= QRect(mark.at - QPoint(43, 43), mark.at + QPoint(43, 43));
                    return box;
                };
                QRect a = around(places.sideways), b = around(places.lengthwise);
                QVERIFY2(!a.intersects(b), qPrintable(describe(size)));
                for (QPoint cross : places.crosses) {
                    QRect box(cross - QPoint(71, 71), cross + QPoint(71, 71));
                    QVERIFY2(!box.intersects(a) && !box.intersects(b), qPrintable(describe(size)));
                }
            }
    }

    // ---- What the driver is given

    /// The driver reads a page the way the ink says, one byte a dot for Grayscale and three for Color, so
    /// the page has to be written that way: a color page printed in Grayscale came out three times too
    /// large, over itself, on three sheets (2026-12-23).
    void pagesAreWrittenTheWayTheInkIsRead()
    {
        // White, black, a gray, and the three colors, on a page wider than it is tall.
        Dots page = Dots::white(7, 2);
        const std::vector<std::array<uint8_t, 3>> dots{{0, 0, 0}, {128, 128, 128}, {255, 0, 0}, {0, 255, 0}, {0, 0, 255}};
        for (size_t i = 0; i < dots.size(); i++) std::memcpy(page.bytes.data() + (i + 1) * 3, dots[i].data(), 3);
        const QByteArray grays = QByteArray::fromHex("ff00804c961dffffffffffffffff");

        QTemporaryDir folder;
        for (const Choice &ink : Et8550::inks()) {
            for (const Choice &paper : Et8550::papers()) {
                for (const PaperSize &size : Et8550::sizes()) {
                    for (bool borderless : {false, true}) {
                        if (borderless && Et8550::isThick(paper.code)) continue;
                        Profile settings = settingsFor(paper.code, size.code, borderless);
                        settings.ink = ink.code;
                        QString path = folder.filePath("page");
                        Printer::writeBitmap(path, page, settings);
                        QFile file(path);
                        QVERIFY(file.open(QIODevice::ReadOnly));
                        QByteArray written = file.readAll();
                        auto number = [&](int at) {
                            uint32_t value;
                            std::memcpy(&value, written.constData() + 4 + at, 4);
                            return int(value);
                        };
                        bool gray = ink.code == "MONO";
                        QVERIFY(gray || ink.code == "COLOR");
                        int bytes = gray ? 1 : 3;
                        QCOMPARE(written.left(4), QByteArray("3SaR"));
                        QCOMPARE(number(372), page.width);
                        QCOMPARE(number(376), page.height);
                        QCOMPARE(number(384), 8);                   // bits a color
                        QCOMPARE(number(388), 8 * bytes);           // bits a dot
                        QCOMPARE(number(392), page.width * bytes);  // bytes a row
                        QCOMPARE(number(400), gray ? 0 : 1);        // the driver's own cupsColorSpace for the ink
                        QCOMPARE(number(420), bytes);               // colors
                        QCOMPARE(written.mid(1800), gray ? grays
                            : QByteArray(reinterpret_cast<const char *>(page.bytes.data()), qsizetype(page.bytes.size())));
                    }
                }
            }
        }
    }

    // ---- The message lines

    void paperInstructionsNameSheetsOfPaper()
    {
        Profile rear = settingsFor(Glossy, "2L", false);
        rear.source = Et8550::RearFeed;
        QCOMPARE(Et8550::loadBlank(rear, 1),
            QString("Load a blank sheet of 5x7 paper in the rear paper feed, with the printable side facing you and a short edge first."));
        QCOMPARE(Et8550::loadBlank(rear, 3),
            QString("Load at least 3 blank sheets of 5x7 paper in the rear paper feed, with the printable side facing you and a "
                    "short edge first."));
        Profile cassette = settingsFor(Glossy, "Letter", false);
        cassette.source = "Cassette2";
        QCOMPARE(Et8550::loadBlank(cassette, 1),
            QString("Load a blank sheet of 8.5x11 (Letter) paper in Cassette 2, with the printable side facing down and a short "
                    "edge first."));
        Profile thick = settingsFor(Thick, "Letter", false);
        QCOMPARE(Et8550::loadBlank(thick, 2),
            QString("Print first. When the printer asks for paper, put 2 blank sheets of 8.5x11 (Letter) paper, one at a time, in "
                    "the rear paper feed slot, printable side up."));
        QCOMPARE(Et8550::loadBlank(thick, 1),
            QString("Print first. When the printer asks for paper, put a blank sheet of 8.5x11 (Letter) paper in the rear paper "
                    "feed slot, printable side up."));

        QCOMPARE(Et8550::turnOver(rear, 1, 1),
            QString("After page 1 has finished printing, put the paper back in the rear paper feed, with the blank side facing "
                    "you. The edge that went in first goes in first again."));
        QCOMPARE(Et8550::turnOver(rear, 3, 2),
            QString("After the 2 copies of page 3 have finished printing, put the 2 sheets of paper back in the rear paper feed, "
                    "with the blank sides facing you. The edge that went in first goes in first again."));
        QCOMPARE(Et8550::turnOver(thick, 1, 1),
            QString("After page 1 has finished printing, put the paper back in the rear paper feed slot when the printer asks "
                    "for paper, with the blank side facing up. The edge that went in first goes in first again."));
        QCOMPARE(Et8550::turnOver(thick, 1, 3),
            QString("After the 3 copies of page 1 have finished printing, put the 3 sheets of paper back in the rear paper feed "
                    "slot, one at a time, when the printer asks for paper, with the blank sides facing up. The edge that went in "
                    "first goes in first again."));
    }

    /// The app asks pdftocairo for a page stored plainly, which takes a tenth of the time of a PNG. The printer
    /// gets these dots, so they are the PNG's dots exactly.
    void aPageStoredPlainlyHasThePngsDots()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        QString pdf = folder.filePath("page.pdf");
        writePdf(pdf, {{8.5, 11, {QRectF(0.333, 0.777, 5.137, 7.311)}, {QRectF(1.2345, 2.3456, 3.21, 4.32)}}});
        for (const char *resolution : {"360", "349.2", "72"}) {
            QStringList which{"-cropbox", "-r", resolution, "-f", "1", "-l", "1", "-singlefile", pdf};
            Commands::run("pdftocairo", QStringList{"-png"} + which + QStringList{folder.filePath("packed")});
            Commands::run("pdftocairo", QStringList{"-tiff", "-tiffcompression", "none"} + which + QStringList{folder.filePath("plain")});
            QImage png = QImage(folder.filePath("packed.png"), "PNG").convertToFormat(QImage::Format_RGB888);
            std::optional<Dots> plain = PlainTiff::read(folder.filePath("plain.tif"));
            QVERIFY(!png.isNull());
            QVERIFY(plain.has_value());
            QCOMPARE(plain->width, png.width());
            QCOMPARE(plain->height, png.height());
            int differing = 0;
            for (int y = 0; y < png.height(); y++)
                if (std::memcmp(plain->bytes.data() + size_t(y) * size_t(png.width()) * 3, png.constScanLine(y), size_t(png.width()) * 3) != 0) differing++;
            QVERIFY2(differing == 0, qPrintable(QString("%1 rows differ at %2 dots to the inch").arg(differing).arg(resolution)));
            // The page isn't blank, or the same dots would prove nothing.
            QVERIFY(!Ink(*plain).isEmpty());
        }
    }

    void messagesShowErrorsFirstAndKeepTheirOrder()
    {
        Messages lines;
        lines.setMessages({{Message::Note, "note 1"}, {Message::Plain, "plain"}, {Message::Error, "error 1"},
            {Message::Warning, "warning"}, {Message::Note, "note 2"}, {Message::Error, "error 2"}, {Message::Note, ""}});
        QList<Message> expected{{Message::Error, "error 1"}, {Message::Error, "error 2"}, {Message::Warning, "warning"},
            {Message::Note, "note 1"}, {Message::Note, "note 2"}, {Message::Plain, "plain"}};
        QCOMPARE(lines.messages(), expected);
        QCOMPARE(lines.text(), QString("[error] error 1\n[error] error 2\n[warning] warning\n[note] note 1\n[note] note 2\nplain"));
        // One label of text for each line, with the kind's name for screen readers, and an icon unless plain.
        QStringList spoken;
        int icons = 0;
        for (QLabel *label : lines.findChildren<QLabel *>()) {
            if (!label->pixmap().isNull()) icons++;
            else spoken << label->accessibleName();
        }
        QCOMPARE(icons, 5);
        QCOMPARE(spoken, QStringList({"Error: error 1", "Error: error 2", "Warning: warning", "Note: note 1", "Note: note 2", "plain"}));
        lines.clear();
        QVERIFY(lines.isEmpty());
        QCOMPARE(lines.text(), QString());
        lines.setMessage(Message::Warning, "only");
        QCOMPARE(lines.text(), QString("[warning] only"));
    }

    void messageColorsReadOnLightAndDark()
    {
        QPalette light, dark;
        light.setColor(QPalette::Window, QColor(239, 240, 241));
        light.setColor(QPalette::WindowText, QColor(35, 38, 41));
        dark.setColor(QPalette::Window, QColor(32, 35, 38));
        dark.setColor(QPalette::WindowText, QColor(252, 252, 252));
        auto contrast = [](QColor a, QColor b) {
            auto luminance = [](QColor c) {
                auto channel = [](double v) { v /= 255; return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
                return 0.2126 * channel(c.red()) + 0.7152 * channel(c.green()) + 0.0722 * channel(c.blue());
            };
            double x = luminance(a), y = luminance(b);
            return (std::max(x, y) + 0.05) / (std::min(x, y) + 0.05);
        };
        for (const QPalette &colors : {light, dark}) {
            QColor error = Messages::colorOf(Message::Error, colors), warning = Messages::colorOf(Message::Warning, colors);
            QVERIFY(error != warning);
            QCOMPARE(Messages::colorOf(Message::Note, colors), colors.color(QPalette::WindowText));
            QCOMPARE(Messages::colorOf(Message::Plain, colors), colors.color(QPalette::WindowText));
            // Readable text: at least 4.5 to 1 against the window.
            QVERIFY(contrast(error, colors.color(QPalette::Window)) >= 4.5);
            QVERIFY(contrast(warning, colors.color(QPalette::Window)) >= 4.5);
        }
        QWidget widget;
        QVERIFY(!Messages::iconOf(Message::Error, &widget).isNull());
        QVERIFY(!Messages::iconOf(Message::Warning, &widget).isNull());
        QVERIFY(!Messages::iconOf(Message::Note, &widget).isNull());
        QVERIFY(Messages::iconOf(Message::Plain, &widget).isNull());
        QCOMPARE(Messages::nameOf(Message::Plain), QString());
    }
};

QTEST_MAIN(SheetChecks)
#include "sheet_checks.moc"
