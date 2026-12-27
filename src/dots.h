#pragma once

#include <cstdint>
#include <vector>

/// A picture: red, green and blue bytes, row by row from the top.
struct Dots {
    std::vector<uint8_t> bytes;
    int width = 0;
    int height = 0;

    Dots() = default;
    Dots(std::vector<uint8_t> bytes, int width, int height)
        : bytes(std::move(bytes)), width(width), height(height) {}

    /// A white picture.
    static Dots white(int width, int height);

    /// The picture turned or mirrored, by the numbers photos use to say which way up they are: 1 is
    /// upright, 6 turns a quarter clockwise, 8 a quarter counterclockwise, 3 is upside down, and
    /// 2, 4, 5 and 7 are mirrored.
    Dots turn(int orientation) const;
};
