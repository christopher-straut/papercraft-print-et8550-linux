#pragma once

#include "pdffile.h"

#include <QList>
#include <QSet>
#include <QString>

struct Profile;

/// What stops pages from printing all of their artwork on the paper chosen in Print settings, and the
/// changes to Print settings that print all of it.
namespace Fit {

/// A paper size that prints all the artwork, and the Borderless setting it needs.
struct SizeFix {
    QString code;
    QString name;
    /// Borderless as the fix sets it.
    bool borderless = false;
    /// Whether the fix turns Borderless on or off, besides changing the size.
    bool changesBorderless = false;

    bool operator==(const SizeFix &) const = default;
};

/// Pages that print on one paper size when the pages print on different paper.
struct Group {
    QList<int> pages;
    SizeFix size;
    /// Whether these pages stay on the paper they print on now.
    bool stays = false;

    bool operator==(const Group &) const = default;
};

/// The pages whose artwork won't all print, by cause, and the fixes. Every fix prints all the artwork of
/// every page checked.
struct Report {
    /// Pages too long to print at their true size.
    QList<int> tooLong;
    /// Pages bigger than the paper, either way up.
    QList<int> bigger;
    /// Pages with artwork only in the bottom strip that thick paper can't print on.
    QList<int> thickStrip;
    /// Pages the size of the paper, or smaller, with artwork in the border Borderless would print.
    QList<int> edges;
    /// The other paper sizes that print all the artwork, smallest first.
    QList<SizeFix> sizes;
    /// Whether turning Borderless on prints all the artwork.
    bool borderless = false;
    /// The pages on different paper: the pages that print whole stay, and each page (with the page on the
    /// other side of its sheet of paper) that doesn't goes on the smallest paper that prints all of it. Empty when one paper size
    /// for every page does as well.
    QList<Group> groups;

    bool isEmpty() const { return tooLong.isEmpty() && bigger.isEmpty() && thickStrip.isEmpty() && edges.isEmpty(); }
};

/// Checks these pages with these print settings, with the pages on both sides of a sheet of paper as
/// sides says; unlisted the settings the printer's driver doesn't list, as option=code; backShift how far
/// the backs are moved. Draws pages it hasn't drawn yet.
Report check(const PdfFile &file, const QList<int> &pages, const Profile &settings, const Sides &sides,
    const QSet<QString> &unlisted, const Shift &backShift = {});

} // namespace Fit
