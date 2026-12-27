#pragma once

#include "dots.h"
#include "et8550.h"
#include "ink.h"

#include <memory>

/// What the page list shows for a page: a small picture, whether some artwork won't print, and whether
/// the page is turned on its side to print.
struct PageLook {
    Dots small;
    bool cutOff = false;
    bool turned = false;
};

/// One side of a sheet, ready to print. dots is everything that is sent, and onPaper the part that lands
/// on the paper: the same, unless printing runs past the edges. A photo's sheet may lie sideways.
/// cutOff says some artwork didn't fit, and turned that the page was turned on its side to print.
struct DrawnPage {
    std::shared_ptr<const Dots> dots;
    std::shared_ptr<const Dots> onPaper;
    bool cutOff = false;
    bool turned = false;
    PageLook look;

    DrawnPage(std::shared_ptr<const Dots> dots, std::shared_ptr<const Dots> onPaper, bool cutOff, bool turned = false);
};

/// Puts a drawn PDF page on a sheet at exact size.
namespace Sheet {

/// Whether a page is the size of the sheet, whichever way it lies.
bool fits(int width, int height, const SheetSize &size);

/// The usual rule: a page lying on its side and too wide for the sheet is turned.
bool usuallyTurns(int width, int height, const SheetSize &size);

/// Which way a page is turned to print: fronts turn clockwise (6) and backs counterclockwise (8), so
/// both have their top at the same edge of the paper, and turning the sheet over like a book page
/// shows the back the right way up.
inline int turning(bool back) { return back ? 8 : 6; }

/// Whether all of a page's artwork lands on the paper when the page, turned this way (1 upright, or as
/// turning() says), is put in the middle of the sheet the way place() puts it. size is one side of the
/// sheet, from SheetSize::side. Asks exactly what place() finds out by drawing, without drawing.
bool whole(const Ink &page, const SheetSize &size, int orientation);

/// Whether a page is turned on its side to print. When only one way, upright or turned, puts all the
/// artwork on the paper, the page goes that way. When printing on both sides, otherSide is the page on
/// the other side of the same sheet, and both pages have to fit the same way, so the front and the
/// back stay lined up. When both ways or neither way fit, the usual rule decides.
bool turns(const Ink &page, bool back, const Ink *otherSide, const SheetSize &size);

/// Centers the page on the sheet, never scaling, turned as turn says.
/// Dots outside the area the printer reaches are left white: the driver would drop them anyway. A back is
/// moved by the sheet's backShift: the sheet's edges move around the page, so onPaper shows the page in the
/// middle of the paper, where it lands.
DrawnPage place(Dots page, const SheetSize &size, bool back, bool turn);

/// The part of a sheet that lands on the paper.
std::shared_ptr<const Dots> onPaper(const std::shared_ptr<const Dots> &sheet, const Edges &past);

/// A sheet with its edges taken off.
Dots crop(const Dots &sheet, const Edges &edges);

/// Copies a picture onto a sheet, leaving out whatever falls within the margin or off the sheet.
void paste(const Dots &picture, Dots &sheet, int left, int top, const Edges &margin);

Dots shrink(const Dots &sheet);

} // namespace Sheet
