#pragma once

#include "dots.h"

#include <QRect>
#include <cstdint>
#include <utility>
#include <vector>

/// Whether a dot prints: any dot that isn't white, leaving out the faintest shades, which don't print.
inline bool isInk(const uint8_t *dot) { return dot[0] < 250 || dot[1] < 250 || dot[2] < 250; }

/// Where a page has artwork, kept as runs of inked dots along each row, so asking about a rectangle is
/// quick and exact. A Letter page drawn at 360 dpi has 12 million dots; the runs are far fewer.
class Ink {
public:
    Ink() = default;
    explicit Ink(const Dots &page);

    int width() const { return m_width; }
    int height() const { return m_height; }
    bool isEmpty() const { return m_box.isEmpty(); }

    /// The smallest rectangle holding all the artwork, upright. Empty when the page is blank.
    QRect box() const { return m_box; }

    /// Whether any artwork lies in the rectangle from (left, top) up to but not including (right, bottom),
    /// on the page turned this way: 1 upright, 6 a quarter clockwise, 8 a quarter counterclockwise, as
    /// Dots::turn does. A rectangle may reach past the page; the part past the page has no artwork.
    bool anyIn(int left, int top, int right, int bottom, int orientation = 1) const;

    /// Whether any artwork lies in outer but outside inner, on the page turned this way.
    bool anyOutside(const QRect &outer, const QRect &inner, int orientation = 1) const;

private:
    /// Whether any artwork lies in the rectangle on the upright page, already cut to the page.
    bool anyUpright(int left, int top, int right, int bottom) const;

    int m_width = 0;
    int m_height = 0;
    QRect m_box;
    /// Where each row's runs start in m_runs: row y has the runs from m_rowStart[y] to m_rowStart[y + 1].
    std::vector<uint32_t> m_rowStart;
    /// Runs of inked dots, from the first inked dot up to but not including the first dot after.
    std::vector<std::pair<int, int>> m_runs;
};
