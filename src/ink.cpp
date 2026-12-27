#include "ink.h"

#include <algorithm>

Ink::Ink(const Dots &page) : m_width(page.width), m_height(page.height)
{
    m_rowStart.reserve(size_t(m_height) + 1);
    int left = m_width, top = m_height, right = -1, bottom = -1;
    for (int y = 0; y < m_height; y++) {
        m_rowStart.push_back(uint32_t(m_runs.size()));
        const uint8_t *row = page.bytes.data() + size_t(y) * m_width * 3;
        int x = 0;
        while (x < m_width) {
            while (x < m_width && !isInk(row + x * 3)) x++;
            if (x == m_width) break;
            int start = x;
            while (x < m_width && isInk(row + x * 3)) x++;
            m_runs.emplace_back(start, x);
            left = std::min(left, start);
            right = std::max(right, x - 1);
            top = std::min(top, y);
            bottom = y;
        }
    }
    m_rowStart.push_back(uint32_t(m_runs.size()));
    if (right >= 0) m_box = QRect(QPoint(left, top), QPoint(right, bottom));
}

bool Ink::anyUpright(int left, int top, int right, int bottom) const
{
    left = std::max(left, std::max(0, m_box.left()));
    top = std::max(top, std::max(0, m_box.top()));
    right = std::min(right, std::min(m_width, m_box.right() + 1));
    bottom = std::min(bottom, std::min(m_height, m_box.bottom() + 1));
    if (left >= right || top >= bottom) return false;
    for (int y = top; y < bottom; y++) {
        auto first = m_runs.begin() + m_rowStart[size_t(y)], last = m_runs.begin() + m_rowStart[size_t(y) + 1];
        // The first run that ends after left; there is artwork in the rectangle when that run starts before right.
        auto run = std::upper_bound(first, last, left, [](int x, const std::pair<int, int> &r) { return x < r.second; });
        if (run != last && run->first < right) return true;
    }
    return false;
}

bool Ink::anyIn(int left, int top, int right, int bottom, int orientation) const
{
    if (isEmpty() || left >= right || top >= bottom) return false;
    switch (orientation) {
    case 6:
        // Turned clockwise, the dot at (x, y) comes from column y and row height - 1 - x.
        return anyUpright(top, m_height - right, bottom, m_height - left);
    case 8:
        // Turned counterclockwise, the dot at (x, y) comes from column width - 1 - y and row x.
        return anyUpright(m_width - bottom, left, m_width - top, right);
    default:
        return anyUpright(left, top, right, bottom);
    }
}

bool Ink::anyOutside(const QRect &outer, const QRect &inner, int orientation) const
{
    int ol = outer.left(), ot = outer.top(), orr = outer.right() + 1, ob = outer.bottom() + 1;
    if (ol >= orr || ot >= ob) return false;
    // The part of inner inside outer; when the two don't meet, all of outer is outside inner.
    int il = std::max(inner.left(), ol), it = std::max(inner.top(), ot);
    int ir = std::min(inner.right() + 1, orr), ib = std::min(inner.bottom() + 1, ob);
    if (inner.isEmpty() || il >= ir || it >= ib) return anyIn(ol, ot, orr, ob, orientation);
    return anyIn(ol, ot, orr, it, orientation)       // above inner
        || anyIn(ol, ib, orr, ob, orientation)       // below inner
        || anyIn(ol, it, il, ib, orientation)        // left of inner
        || anyIn(ir, it, orr, ib, orientation);      // right of inner
}
