#include "resize.h"

#include "parallel.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace {

/// The dots that make up one new dot: the first of them, and how much each counts.
struct Mix {
    int first;
    std::vector<float> shares;
};

double lanczos(double x)
{
    if (std::abs(x) < 1e-8) return 1;
    if (std::abs(x) >= 3) return 0;
    double turn = std::numbers::pi * x;
    return 3 * std::sin(turn) * std::sin(turn / 3) / (turn * turn);
}

std::vector<Mix> mixes(double start, double length, int count, int limit)
{
    double step = length / count, widen = std::max(1.0, step), reach = 3 * widen;
    std::vector<Mix> result(count);
    for (int i = 0; i < count; i++) {
        double center = start + (i + 0.5) * step;
        int first = std::clamp(int(std::floor(center - reach)), 0, limit - 1);
        int last = std::clamp(int(std::ceil(center + reach)), first + 1, limit);
        std::vector<float> shares(last - first);
        double sum = 0;
        for (size_t k = 0; k < shares.size(); k++) {
            double share = lanczos((first + int(k) + 0.5 - center) / widen);
            shares[k] = float(share);
            sum += share;
        }
        for (size_t k = 0; k < shares.size(); k++) shares[k] = float(double(shares[k]) / sum);
        result[i] = {first, std::move(shares)};
    }
    return result;
}

uint8_t toByte(float value) { return uint8_t(std::clamp(value + 0.5f, 0.0f, 255.0f)); }

} // namespace

namespace Resize {

Dots area(const Dots &from, double left, double top, double across, double down, int width, int height)
{
    std::vector<Mix> columns = mixes(left, across, width, from.width);
    std::vector<Mix> rows = mixes(top, down, height, from.height);
    int first = columns.front().first, last = columns.back().first + int(columns.back().shares.size());
    size_t lineLength = size_t(last - first) * 3;
    std::vector<uint8_t> result(size_t(width) * height * 3);

    forEachRowWith<std::vector<float>>(height, [&] { return std::vector<float>(lineLength); },
        [&](int y, std::vector<float> &line) {
            std::fill(line.begin(), line.end(), 0.0f);
            const Mix &row = rows[y];
            for (size_t i = 0; i < row.shares.size(); i++) {
                float share = row.shares[i];
                const uint8_t *source = from.bytes.data() + ((size_t(row.first) + i) * from.width + first) * 3;
                for (size_t k = 0; k < lineLength; k++) line[k] += share * float(source[k]);
            }

            size_t to = size_t(y) * width * 3;
            for (const Mix &column : columns) {
                float red = 0, green = 0, blue = 0;
                size_t at = size_t(column.first - first) * 3;
                for (float share : column.shares) {
                    red += share * line[at];
                    green += share * line[at + 1];
                    blue += share * line[at + 2];
                    at += 3;
                }
                result[to++] = toByte(red);
                result[to++] = toByte(green);
                result[to++] = toByte(blue);
            }
        });
    return Dots(std::move(result), width, height);
}

} // namespace Resize
