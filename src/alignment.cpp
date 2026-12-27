#include "alignment.h"

#include <QFont>
#include <QImage>
#include <QPainter>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>

namespace {

constexpr double DotsInMm = Et8550::Dpi / 25.4;

int mm(double length) { return int(std::nearbyint(length * DotsInMm)); }

/// An offset in dots. The gauges and the backs use the same dots, so the number read moves a back exactly
/// as far as its mark showed.
int tenths(int offset) { return mm(offset / 10.0); }

/// Each line is three dots wide, about 0.2 mm, so a line has a middle dot.
constexpr int Beside = 1;
/// How far apart the marks of a gauge are, in mm: as far as the two halves of a mark can be off together, so
/// the back half of a mark never lines up with the front half of the next.
constexpr double Pitch = 5;
constexpr double Half = 3;
/// A gauge has a row (a column in gauge B) for each whole millimeter, with a mark for each tenth.
constexpr int WholeMost = 2;
constexpr int TenthMost = 5;
static_assert(WholeMost * 10 + TenthMost == BackOffset::Most);
constexpr double NumberHeight = 2.4;
constexpr double NumberWidth = 5.5;
constexpr double HeadingHeight = 4;
constexpr double CrossArm = 5;

/// Where the parts of the page are: the gauges in the middle, one above the other, and the crosses in the
/// corners. A small sheet has no room for the instructions and the lines to measure.
struct Plan {
    /// The area to draw in: printed on both sides whatever the offset.
    QRect area;
    bool roomy = false;
    /// From one row of gauge A to the next, and from one column of gauge B to the next, in mm: with room to
    /// spare, a gap keeps the back halves away from the next numbers.
    double rowHeight = 0;
    double columnWidth = 0;
    int middle = 0;
    int headingA = 0;
    int headingB = 0;
};

Plan planFor(const SheetSize &size)
{
    auto inset = [](int margin) { return std::max(margin, Et8550::Margin.left) + tenths(BackOffset::Most) + mm(1.4); };
    Plan plan;
    plan.area = QRect(QPoint(inset(size.margin.left), inset(size.margin.top)),
        QPoint(size.width - 1 - inset(size.margin.right), size.height - 1 - inset(size.margin.bottom)));
    plan.roomy = plan.area.width() >= mm(150) && plan.area.height() >= mm(205);
    double gap = plan.roomy ? 4 : 0.5;
    plan.rowHeight = NumberHeight + 2 * Half + gap;
    plan.columnWidth = NumberWidth + 2 * Half + gap;
    plan.middle = size.width / 2;
    plan.headingA = plan.area.top() + mm(plan.roomy ? 42 : 9);
    plan.headingB = plan.headingA + mm(HeadingHeight + (2 * WholeMost + 1) * plan.rowHeight + (plan.roomy ? 8 : 2));
    return plan;
}

/// Draws on a white sheet, in whole dots; only text is smoothed.
class Canvas {
public:
    explicit Canvas(const SheetSize &size) : m_image(size.width, size.height, QImage::Format_RGB32)
    {
        m_image.fill(Qt::white);
        m_painter.begin(&m_image);
        m_painter.setPen(Qt::black);
    }

    /// A line three dots wide around the middle of its ends, up or down or across.
    void line(QPoint from, QPoint to, int beside = Beside)
    {
        QRect box = QRect(from, to).normalized();
        if (from.x() == to.x()) box.adjust(-beside, 0, beside, 0);
        else box.adjust(0, -beside, 0, beside);
        m_painter.fillRect(box, Qt::black);
    }

    void text(const QRect &box, int flags, const QString &words, double height, bool bold = false)
    {
        QFont font("sans-serif");
        font.setStyleHint(QFont::SansSerif);
        font.setBold(bold);
        // As tall as asked, and smaller when the words don't fit the box.
        for (int pixels = mm(height); pixels > 8; pixels--) {
            font.setPixelSize(pixels);
            QRect needed = QFontMetrics(font).boundingRect(QRect(0, 0, box.width(), 100000), flags, words);
            if (needed.width() <= box.width() && needed.height() <= std::max(box.height(), mm(height) * 3 / 2)) break;
        }
        m_painter.setFont(font);
        m_painter.drawText(box, flags | Qt::TextDontClip, words);
    }

    Dots dots()
    {
        m_painter.end();
        QImage rgb = m_image.convertToFormat(QImage::Format_RGB888);
        Dots dots = Dots::white(rgb.width(), rgb.height());
        for (int y = 0; y < rgb.height(); y++)
            std::memcpy(dots.bytes.data() + size_t(y) * rgb.width() * 3, rgb.constScanLine(y), size_t(rgb.width()) * 3);
        return dots;
    }

private:
    QImage m_image;
    QPainter m_painter;
};

} // namespace

BackOffset BackOffset::limited() const
{
    return {std::clamp(sideways, -Most, Most), std::clamp(lengthwise, -Most, Most)};
}

Shift BackOffset::shift() const { return {tenths(sideways), tenths(lengthwise)}; }

namespace Alignment {

QString number(int offset) { return QString(offset > 0 ? "+" : "") + QString::number(offset / 10.0, 'f', 1); }

namespace {

int farthestFrom(const QList<int> &numbers, int from)
{
    int most = 0;
    for (int each : numbers) most = std::max(most, std::abs(each - from));
    return most;
}

/// Halfway between the least and the most of these numbers: as close as one number gets to all of them. When
/// halfway is between two tenths, the one nearer the average of all the numbers read, or else nearer 0.
int halfwayOf(const QList<int> &numbers, const QList<int> &all)
{
    auto [least, most] = std::minmax_element(numbers.begin(), numbers.end());
    int both = *least + *most, half = both / 2;
    if (both % 2 == 0) return half;
    int farther = half + (both > 0 ? 1 : -1), count = int(all.size());
    int sum = std::accumulate(all.begin(), all.end(), 0);
    return std::abs(sum - count * farther) < std::abs(sum - count * half) ? farther : half;
}

} // namespace

Finding study(const QList<std::optional<int>> &readings, int tolerance)
{
    QList<int> read, sheets;
    for (int i = 0; i < readings.size(); i++)
        if (readings[i]) {
            read << *readings[i];
            sheets << i + 1;
        }
    Finding finding;
    finding.tolerance = tolerance;
    finding.sheets = int(readings.size());
    if (read.isEmpty()) return finding;
    int halfway = halfwayOf(read, read);
    finding.number = halfway;
    finding.before = farthestFrom(read, 0);
    finding.least = std::abs(*std::ranges::min_element(read, {}, [](int each) { return std::abs(each); }));
    finding.after = finding.afterMost = farthestFrom(read, halfway);
    if (std::ranges::all_of(read, [](int each) { return each >= 0; })) finding.way = 1;
    else if (std::ranges::all_of(read, [](int each) { return each <= 0; })) finding.way = -1;
    if (read.size() == 1) {
        finding.kind = Finding::OneSheet;
        return finding;
    }
    // Fine as they are: too close to tell from lined up, or within the tolerance with nothing to gain.
    if (finding.before <= 1 || (finding.before <= tolerance && finding.after >= finding.before)) {
        finding.kind = Finding::LinedUp;
        finding.number = 0;
        finding.after = finding.afterMost = finding.before;
        return finding;
    }
    if (finding.after <= tolerance) {
        finding.kind = Finding::Agree;
        return finding;
    }
    // The most sheets one number suits; of two groups as large, the closer together.
    QList<int> inOrder = read, most;
    std::sort(inOrder.begin(), inOrder.end());
    auto spread = [](const QList<int> &group) { return group.last() - group.first(); };
    for (int from = 0; from < inOrder.size(); from++)
        for (int count = 1; from + count <= inOrder.size(); count++) {
            QList<int> group = inOrder.mid(from, count);
            if (farthestFrom(group, halfwayOf(group, read)) > tolerance) break;
            if (count > most.size() || (count == most.size() && spread(group) < spread(most))) most = group;
        }
    // Two sheets of three say little unless they're close together. And the number has to suit more sheets than
    // leaving the backs alone does.
    auto fineAlready = std::ranges::count_if(read, [&](int each) { return std::abs(each) <= tolerance; });
    if (most.size() * 2 > read.size() && (most.size() > 2 || spread(most) <= tolerance) && most.size() > fineAlready) {
        finding.kind = Finding::MostSheets;
        finding.number = halfwayOf(most, read);
        finding.after = farthestFrom(read, *finding.number);
        finding.afterMost = farthestFrom(most, *finding.number);
        for (int i = 0; i < read.size(); i++)
            if (std::abs(read[i] - *finding.number) > tolerance) {
                finding.others << sheets[i];
                finding.othersRead << read[i];
            }
        return finding;
    }
    if (finding.after * 2 <= finding.before) {
        finding.kind = Finding::Helps;
        return finding;
    }
    finding.kind = Finding::Scattered;
    finding.number.reset();
    return finding;
}

QString explain(const Finding &finding, const QString &gauge)
{
    auto digits = [](int tenths) { return QString::number(std::abs(tenths) / 10.0, 'f', 1); };
    auto mm = [&](int tenths) { return digits(tenths) + " mm"; };
    bool across = gauge == "A";
    QString name = across ? "Side to side: " : "Up and down: ";
    // A back that has to move down is too high.
    QString where = finding.way == 0 ? "off" : across ? "too far to one side" : finding.way > 0 ? "too high" : "too low";
    QString now = QString("On your sheets, the back is %1 %2.")
                      .arg(finding.least == finding.before ? mm(finding.before)
                              : finding.least == 0 || finding.way == 0 ? "up to " + mm(finding.before)
                                                                      : digits(finding.least) + " to " + mm(finding.before), where);
    QString moves = finding.number ? QString("The app will move it by %1.").arg(mm(*finding.number)) : QString();
    // Nobody reads a gauge closer than a tenth.
    int after = std::max(finding.after, 1);
    switch (finding.kind) {
    case Finding::Nothing:
        return {};
    case Finding::OneSheet:
        if (finding.sheets > 1) return name + "Now type the numbers for the other sheets.";
        if (finding.number == 0) return name + "The back is lined up on this sheet, but the next sheet could be different. To be sure, print 3 test sheets.";
        return name + QString("The back is %1 %2 on this sheet. The app will move it into place, but the next sheet could be different. "
                              "To be sure, print 3 test sheets.").arg(mm(*finding.number), where);
    case Finding::LinedUp:
        if (finding.before <= 1) return name + "Already lined up. The app doesn't need to move the back.";
        return name + QString("Close enough already. The back is no more than %1 off, so the app won't move it.").arg(mm(finding.before));
    case Finding::Agree:
        if (finding.before <= finding.tolerance)
            return name + QString("Close enough already. The back is no more than %1 off. The app will still move it by %2, to get it even closer.")
                              .arg(mm(finding.before), mm(*finding.number));
        return name + QString("The app can fix this. %1 %2 It should then be no more than about %3 off, %4.")
                          .arg(now, moves, mm(after), after == 1 ? "the thickness of a sheet of paper" : "which counts as close enough");
    case Finding::MostSheets: {
        QStringList typed;
        for (int i = 0; i < finding.others.size(); i++)
            typed << QString("%1 for sheet %2").arg(number(finding.othersRead[i])).arg(finding.others[i]);
        bool one = typed.size() == 1;
        return name + QString("The app can fix this for most sheets. Most of your numbers are close to %1, but you typed %2. Look at %3 again, in "
                              "case that was a mistake. If %4 right, some of your prints may still be up to %5 off, and the rest should be "
                              "close enough.")
                          .arg(number(*finding.number), typed.join(" and "), one ? QString("sheet %1").arg(finding.others[0]) : "those sheets",
                              one ? number(finding.othersRead[0]) + " is" : "the numbers are", mm(finding.after));
    }
    case Finding::Helps:
        return name + QString("The app can make this better, but not perfect. %1 %2 It may then still be up to %3 off.").arg(now, moves, mm(after));
    case Finding::Scattered:
        return name + "The app can't fix this. The back is in a very different place on each sheet, so there is no single amount the app "
                      "can move it by.";
    }
    return {};
}

QString loadingTip(bool thick)
{
    return QString("This can happen when the paper is loaded a little differently each time. %1, and slide the paper guides in until they "
                   "touch the paper. Then print new test sheets. If they differ just as much, the cause is mechanical variation in the "
                   "printer, which the app can't correct.")
        .arg(thick ? "Flatten any curled sheets, put each one in straight" : "Tap the stack on a table until the edges are even, flatten any curled sheets");
}

int halfMark() { return mm(Half); }

Places places(const SheetSize &size)
{
    Plan plan = planFor(size);
    Places places;
    for (int whole = -WholeMost; whole <= WholeMost; whole++)
        for (int tenth = -TenthMost; tenth <= TenthMost; tenth++) {
            int offset = whole * 10 + tenth;
            places.sideways.append({offset, QPoint(plan.middle + tenth * mm(Pitch),
                plan.headingA + mm(HeadingHeight + (whole + WholeMost) * plan.rowHeight + NumberHeight + Half))});
            places.lengthwise.append({offset, QPoint(plan.middle + mm((whole - 0.5) * plan.columnWidth + NumberWidth + Half),
                plan.headingB + mm(HeadingHeight) + mm(Pitch) / 2 + (tenth + TenthMost) * mm(Pitch))});
        }
    int in = mm(CrossArm + 1);
    for (int y : {plan.area.top() + in, plan.area.bottom() - in})
        for (int x : {plan.area.left() + in, plan.area.right() - in}) places.crosses << QPoint(x, y);
    return places;
}

Dots front(const SheetSize &size, const QString &sheet)
{
    Plan plan = planFor(size);
    Places marks = places(size);
    Canvas canvas(size);
    int half = mm(Half), arm = mm(CrossArm);

    for (const Mark &mark : marks.sideways) {
        canvas.line(mark.at - QPoint(0, half), mark.at - QPoint(0, 1));
        canvas.text(QRect(mark.at.x() - mm(Pitch) / 2, mark.at.y() - half - mm(NumberHeight), mm(Pitch), mm(NumberHeight)),
            Qt::AlignHCenter | Qt::AlignVCenter, number(mark.offset), 2.1, mark.offset == 0);
    }
    for (const Mark &mark : marks.lengthwise) {
        canvas.line(mark.at - QPoint(half, 0), mark.at - QPoint(1, 0));
        canvas.text(QRect(mark.at.x() - half - mm(NumberWidth), mark.at.y() - mm(Pitch) / 2, mm(NumberWidth - 0.6), mm(Pitch)),
            Qt::AlignRight | Qt::AlignVCenter, number(mark.offset), 2.1, mark.offset == 0);
    }
    // The crosses have a tick every half millimeter, longer at the whole ones.
    for (QPoint cross : marks.crosses) {
        canvas.line(cross - QPoint(arm, 0), cross + QPoint(arm, 0));
        canvas.line(cross - QPoint(0, arm), cross + QPoint(0, arm));
        for (int i = -9; i <= 9; i++) {
            if (i == 0) continue;
            int along = mm(i / 2.0), tick = mm(i % 2 ? 0.5 : 1);
            canvas.line(cross + QPoint(along, -tick), cross + QPoint(along, tick), 0);
            canvas.line(cross + QPoint(-tick, along), cross + QPoint(tick, along), 0);
        }
    }

    int beside = 2 * mm(CrossArm + 1) + mm(1);
    QRect top(plan.area.left() + beside, plan.area.top(), plan.area.width() - 2 * beside, mm(4));
    canvas.text(top, Qt::AlignHCenter | Qt::AlignTop,
        (sheet.isEmpty() ? QString("Front") : sheet + ", front") + ". Put this edge in first, both times.", 3.4, true);
    auto heading = [&](int y, const QString &words) {
        canvas.text(QRect(plan.middle - mm(30), y, mm(60), mm(HeadingHeight)), Qt::AlignHCenter | Qt::AlignTop, words, 3.2, true);
    };
    heading(plan.headingA, "Set A: side to side");
    heading(plan.headingB, "Set B: up and down");
    if (plan.roomy) {
        int wide = std::min(plan.area.width(), mm(180));
        canvas.text(QRect(plan.middle - wide / 2, plan.area.top() + mm(15), wide, mm(24)), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
            "Hold this sheet up to a window or a lamp, with this side facing you, so that the lines on the back show through. Most of the "
            "lines are broken in the middle. In each set, find the one line that is straight from end to end, and type its number in the app.",
            3.6);
        // Two lines of a known length, to check the size with a ruler.
        const QString words = "This line should be 150 mm long";
        int length = mm(150), side = plan.area.left() + mm(4), start = plan.headingA, low = plan.area.bottom() - mm(16);
        canvas.line({plan.middle - length / 2, low}, {plan.middle - length / 2 + length, low});
        canvas.line({side, start}, {side, start + length});
        for (int end : {0, length}) {
            canvas.line({plan.middle - length / 2 + end, low - mm(2)}, {plan.middle - length / 2 + end, low + mm(2)});
            canvas.line({side - mm(2), start + end}, {side + mm(2), start + end});
        }
        canvas.text(QRect(plan.middle - length / 2, low - mm(6), length, mm(4)), Qt::AlignHCenter | Qt::AlignTop, words, 3);
        canvas.text(QRect(side + mm(3), start + length / 2 - mm(8), mm(24), mm(16)), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextWordWrap, words, 3);
    }
    return canvas.dots();
}

Dots back(const SheetSize &size, const BackOffset &offset)
{
    Plan plan = planFor(size);
    Places marks = places(size);
    Canvas canvas(size);
    int half = mm(Half), arm = mm(CrossArm);
    // The sheet is turned over like a page of a book: what is at the left on the front is at the right here.
    auto here = [&](QPoint onFront) { return QPoint(size.width - 1 - onFront.x(), onFront.y()); };
    // The whole back is moved by its offset when it prints; the marks take that off, so each is where its own
    // offset would put it.
    Shift moved = offset.shift();
    for (const Mark &mark : marks.sideways) {
        QPoint at = here(mark.at) + QPoint(tenths(mark.offset) - moved.right, -moved.down);
        canvas.line(at, at + QPoint(0, half - 1));
    }
    for (const Mark &mark : marks.lengthwise) {
        QPoint at = here(mark.at) + QPoint(-moved.right, tenths(mark.offset) - moved.down);
        canvas.line(at - QPoint(half - 1, 0), at);
    }
    for (QPoint cross : marks.crosses) {
        QPoint at = here(cross);
        canvas.line(at - QPoint(arm, 0), at + QPoint(arm, 0));
        canvas.line(at - QPoint(0, arm), at + QPoint(0, arm));
    }
    // Under the words on the front, so the two don't print over each other.
    int beside = 2 * mm(CrossArm + 1) + mm(1);
    QRect top(plan.area.left() + beside, plan.area.top() + mm(4.5), plan.area.width() - 2 * beside, mm(4));
    QString words = "Back";
    if (plan.roomy && !offset.isNone()) words += QString(", moved by %1 (set A) and %2 (set B)").arg(number(offset.sideways), number(offset.lengthwise));
    canvas.text(top, Qt::AlignHCenter | Qt::AlignTop, words, 3.4, true);
    return canvas.dots();
}

} // namespace Alignment
