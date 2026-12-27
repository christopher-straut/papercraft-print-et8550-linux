#pragma once

#include "dots.h"
#include "profiles.h"

#include <QString>
#include <atomic>

namespace Printer {

/// Sends one side of a sheet to a printer, given by its name in CUPS. lp has its own copy of the page
/// by the time lp ends. moved is how far the side is moved on the paper: the sheet's backShift for a back,
/// as Sheet::place drew it. sent goes up by one with each copy sent, so it says how many were when a later one
/// fails. Once stop is true, no further copy is sent: sent then says how many were. Waits, so call it away
/// from the window. Throws PrintProblem.
void print(Dots dots, const QString &title, int copies, const Profile &settings, const QString &printer,
    const Shift &moved = {}, int *sent = nullptr, const std::atomic<bool> *stop = nullptr);

/// The dots of a side that the driver takes: with borders, the driver leaves out the outer edge of the paper,
/// so a side that is moved gives up less of one edge and more of the other.
Dots forDriver(Dots dots, const Profile &settings, const Shift &moved = {});

/// Writes a page the way CUPS hands pages to the driver (CUPS raster, version 3), so every dot arrives
/// unchanged. CUPS itself can't make a borderless page, which is larger than the paper, or a size the
/// driver doesn't list. The page is written in color or in shades of gray, as the settings' ink says,
/// because the driver reads the page that way.
void writeBitmap(const QString &path, const Dots &dots, const Profile &settings);

} // namespace Printer
