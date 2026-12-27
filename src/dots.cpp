#include "dots.h"

#include "parallel.h"

Dots Dots::white(int width, int height)
{
    return Dots(std::vector<uint8_t>(size_t(width) * height * 3, 255), width, height);
}

Dots Dots::turn(int orientation) const
{
    if (orientation < 2 || orientation > 8) return *this;
    bool sideways = orientation >= 5;
    int across = sideways ? height : width, down = sideways ? width : height;
    std::vector<uint8_t> turned(bytes.size());
    forEachRow(down, [&](int y) {
        size_t to = size_t(y) * across * 3;
        for (int x = 0; x < across; x++, to += 3) {
            int column, row;
            switch (orientation) {
            case 2: column = width - 1 - x; row = y; break;
            case 3: column = width - 1 - x; row = height - 1 - y; break;
            case 4: column = x; row = height - 1 - y; break;
            case 5: column = y; row = x; break;
            case 6: column = y; row = height - 1 - x; break;
            case 7: column = width - 1 - y; row = height - 1 - x; break;
            default: column = width - 1 - y; row = x; break;
            }
            size_t from = (size_t(row) * width + column) * 3;
            turned[to] = bytes[from];
            turned[to + 1] = bytes[from + 1];
            turned[to + 2] = bytes[from + 2];
        }
    });
    return Dots(std::move(turned), across, down);
}
