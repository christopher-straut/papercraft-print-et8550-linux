#include "sheet.h"

#include "parallel.h"

#include <cmath>
#include <cstring>

namespace {

/// How many dots across and down become one dot of the small picture.
constexpr int ShrinkBy = 12;

/// How far a page may differ from the sheet and still count as the same size, in dots: 1/20 inch. The
/// driver's sizes are a little off, 13x19 the most.
constexpr int CloseEnough = 18;

int half(int length) { return int(std::floor(length / 2.0)); }

/// Whether a page lying the way it is placed is the size of the sheet: then the few dots it may have
/// past the paper's edge are no reason to warn. A page lying across the sheet isn't the sheet's size.
bool sameSizeAsPlaced(int width, int height, const SheetSize &size)
{
    return std::abs(width - size.width) <= CloseEnough && std::abs(height - size.height) <= CloseEnough;
}

/// How many dots print.
int64_t countInk(const Dots &picture)
{
    const std::vector<uint8_t> &dots = picture.bytes;
    int64_t ink = 0;
    for (size_t i = 0; i < dots.size(); i += 3)
        if (isInk(dots.data() + i)) ink++;
    return ink;
}

} // namespace

DrawnPage::DrawnPage(std::shared_ptr<const Dots> dots, std::shared_ptr<const Dots> onPaper, bool cutOff, bool turned)
    : dots(std::move(dots)), onPaper(std::move(onPaper)), cutOff(cutOff), turned(turned),
      look{Sheet::shrink(*this->onPaper), cutOff, turned}
{
}

namespace Sheet {

bool fits(int width, int height, const SheetSize &size)
{
    return std::abs(std::min(width, height) - size.width) <= CloseEnough
        && std::abs(std::max(width, height) - size.height) <= CloseEnough;
}

bool usuallyTurns(int width, int height, const SheetSize &size) { return width > height && width > size.width + 2; }

bool whole(const Ink &page, const SheetSize &size, int orientation)
{
    bool sideways = orientation == 6 || orientation == 8;
    int width = sideways ? page.height() : page.width(), height = sideways ? page.width() : page.height();
    int left = half(size.width - width), top = half(size.height - height);
    const Edges &past = size.overrun, &margin = size.margin;
    int sheetWidth = past.left + size.width + past.right, sheetHeight = past.top + size.height + past.bottom;
    // Where the page's corner is on the sheet, which reaches past the paper when borderless.
    int x = past.left + left, y = past.top + top;
    // The dots that land on the paper: inside the margin, and on the paper itself.
    QRect printed(QPoint(std::max(margin.left, past.left), std::max(margin.top, past.top)),
        QPoint(std::min(sheetWidth - margin.right, past.left + size.width) - 1,
            std::min(sheetHeight - margin.bottom, past.top + size.height) - 1));
    // A page the size of the sheet may lose a few dots past the paper's edge, as place() allows.
    QRect wanted = sameSizeAsPlaced(width, height, size) ? QRect(past.left - x, past.top - y, size.width, size.height)
                                                         : QRect(0, 0, width, height);
    return !page.anyOutside(wanted, printed.translated(-x, -y), orientation);
}

bool turns(const Ink &page, bool back, const Ink *otherSide, const SheetSize &size)
{
    SheetSize side = size.side(back), otherSize = size.side(!back);
    bool upright = whole(page, side, 1) && (!otherSide || whole(*otherSide, otherSize, 1));
    bool sideways = whole(page, side, turning(back)) && (!otherSide || whole(*otherSide, otherSize, turning(!back)));
    if (upright != sideways) return sideways;
    return usuallyTurns(page.width(), page.height(), size);
}

DrawnPage place(Dots page, const SheetSize &sheetSize, bool back, bool turn)
{
    const SheetSize size = sheetSize.side(back);
    if (turn) page = page.turn(turning(back));
    int left = half(size.width - page.width), top = half(size.height - page.height);
    const Edges &past = size.overrun;
    auto sheet = std::make_shared<Dots>(Dots::white(past.left + size.width + past.right, past.top + size.height + past.bottom));
    paste(page, *sheet, past.left + left, past.top + top, size.margin);
    std::shared_ptr<const Dots> paper = onPaper(sheet, past);

    // A page the size of the sheet may be a few dots larger, and losing those is no reason to warn.
    int64_t wanted;
    if (sameSizeAsPlaced(page.width, page.height, size)) {
        Dots trimmed = Dots::white(size.width, size.height);
        paste(page, trimmed, left, top, {});
        wanted = countInk(trimmed);
    } else {
        wanted = countInk(page);
    }
    return DrawnPage(sheet, paper, wanted > countInk(*paper), turn);
}

std::shared_ptr<const Dots> onPaper(const std::shared_ptr<const Dots> &sheet, const Edges &past)
{
    return past == Edges{} ? sheet : std::make_shared<Dots>(crop(*sheet, past));
}

Dots crop(const Dots &sheet, const Edges &edges)
{
    Dots middle = Dots::white(sheet.width - edges.left - edges.right, sheet.height - edges.top - edges.bottom);
    paste(sheet, middle, -edges.left, -edges.top, {});
    return middle;
}

void paste(const Dots &picture, Dots &sheet, int left, int top, const Edges &margin)
{
    int fromX = std::max(margin.left, left), toX = std::min(sheet.width - margin.right, left + picture.width);
    int fromY = std::max(margin.top, top), toY = std::min(sheet.height - margin.bottom, top + picture.height);
    if (toX <= fromX) return;
    for (int y = fromY; y < toY; y++) {
        std::memcpy(sheet.bytes.data() + (size_t(y) * sheet.width + fromX) * 3,
            picture.bytes.data() + (size_t(y - top) * picture.width + fromX - left) * 3, size_t(toX - fromX) * 3);
    }
}

Dots shrink(const Dots &sheet)
{
    int width = sheet.width / ShrinkBy, height = sheet.height / ShrinkBy;
    std::vector<uint8_t> small(size_t(width) * height * 3);
    forEachRow(height, [&](int y) {
        for (int x = 0; x < width; x++)
            for (int color = 0; color < 3; color++) {
                int sum = 0;
                for (int dy = 0; dy < ShrinkBy; dy++) {
                    size_t from = (size_t(y * ShrinkBy + dy) * sheet.width + x * ShrinkBy) * 3 + color;
                    for (int dx = 0; dx < ShrinkBy; dx++) sum += sheet.bytes[from + dx * 3];
                }
                small[(size_t(y) * width + x) * 3 + color] = uint8_t(sum / (ShrinkBy * ShrinkBy));
            }
    });
    return Dots(std::move(small), width, height);
}

} // namespace Sheet
