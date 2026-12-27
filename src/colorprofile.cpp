#include "colorprofile.h"

#include "parallel.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>

namespace {

/// From the ICC profile's common color space (XYZ, D50 white) to sRGB before its curve.
constexpr double ToSrgb[3][3] = {
    {3.1338561, -1.6168667, -0.4906146},
    {-0.9787684, 1.9161415, 0.0334540},
    {0.0719453, -0.2289914, 1.4052427},
};

constexpr int CurveSteps = 16384;

const std::array<uint8_t, CurveSteps> &srgbCurve()
{
    static const std::array<uint8_t, CurveSteps> curve = [] {
        std::array<uint8_t, CurveSteps> made{};
        for (int i = 0; i < CurveSteps; i++) {
            double light = i / (CurveSteps - 1.0);
            double value = light <= 0.0031308 ? 12.92 * light : 1.055 * std::pow(light, 1 / 2.4) - 0.055;
            made[i] = uint8_t(std::nearbyint(value * 255));
        }
        return made;
    }();
    return curve;
}

uint8_t encode(float light)
{
    return srgbCurve()[int(std::clamp(light, 0.0f, 1.0f) * (CurveSteps - 1) + 0.5f)];
}

/// Reads the ICC profile, and throws std::out_of_range where the profile is shorter than it says.
struct Reader {
    const QByteArray &icc;

    uint8_t byte(qsizetype at) const
    {
        if (at < 0 || at >= icc.size()) throw std::out_of_range("past the end of the profile");
        return uint8_t(icc[at]);
    }
    QByteArray name(qsizetype at) const
    {
        byte(at + 3);
        return icc.mid(at, 4);
    }
    uint32_t whole(qsizetype at) const
    {
        return uint32_t(byte(at)) << 24 | uint32_t(byte(at + 1)) << 16 | uint32_t(byte(at + 2)) << 8 | byte(at + 3);
    }
    int shortAt(qsizetype at) const { return int(byte(at)) << 8 | byte(at + 1); }
    double fixed(qsizetype at) const { return int32_t(whole(at)) / 65536.0; }

    qsizetype find(const QByteArray &tag) const
    {
        qsizetype count = whole(128);
        for (qsizetype i = 0; i < count; i++)
            if (name(132 + i * 12) == tag) return whole(136 + i * 12);
        return -1;
    }

    std::optional<std::array<float, 256>> curve(qsizetype at) const
    {
        std::array<float, 256> values{};
        QByteArray kind = name(at);
        if (kind == "curv") {
            qsizetype count = whole(at + 8);
            for (int i = 0; i < 256; i++) {
                double x = i / 255.0;
                if (count == 1) {
                    x = std::pow(x, shortAt(at + 12) / 256.0);
                } else if (count > 1) {
                    double place = x * double(count - 1);
                    qsizetype low = std::min(qsizetype(place), count - 2);
                    double a = shortAt(at + 12 + low * 2), b = shortAt(at + 14 + low * 2);
                    x = (a + (b - a) * (place - double(low))) / 65535;
                }
                values[i] = float(x);
            }
            return values;
        }
        if (kind == "para") {
            int type = shortAt(at + 8);
            if (type > 4) return std::nullopt;
            const int sizes[] = {1, 3, 4, 5, 7};
            double p[7] = {};
            for (int i = 0; i < sizes[type]; i++) p[i] = fixed(at + 12 + i * 4);
            double g = p[0], a1 = p[1], b1 = p[2], c1 = p[3], d = p[4], e = p[5], f = p[6];
            for (int i = 0; i < 256; i++) {
                double x = i / 255.0;
                double y;
                switch (type) {
                case 0: y = std::pow(x, g); break;
                case 1: y = x >= -b1 / a1 ? std::pow(a1 * x + b1, g) : 0; break;
                case 2: y = x >= -b1 / a1 ? std::pow(a1 * x + b1, g) + c1 : c1; break;
                case 3: y = x >= d ? std::pow(a1 * x + b1, g) : c1 * x; break;
                default: y = x >= d ? std::pow(a1 * x + b1, g) + e : c1 * x + f; break;
                }
                if (!std::isfinite(y)) return std::nullopt;
                values[i] = float(std::clamp(y, 0.0, 1.0));
            }
            return values;
        }
        return std::nullopt;
    }
};

} // namespace

std::shared_ptr<const ColorProfile> ColorProfile::read(const QByteArray &icc)
{
    try {
        Reader reader{icc};
        if (icc.size() < 132 || reader.name(16) != "RGB " || reader.name(20) != "XYZ ") return nullptr;

        auto profile = std::make_shared<ColorProfile>();
        const char *colors[] = {"r", "g", "b"};
        double primaries[3][3] = {};
        for (int c = 0; c < 3; c++) {
            qsizetype color = reader.find(QByteArray(colors[c]) + "XYZ"), curve = reader.find(QByteArray(colors[c]) + "TRC");
            if (color < 0 || curve < 0) return nullptr;
            for (int part = 0; part < 3; part++) primaries[part][c] = reader.fixed(color + 8 + part * 4);
            std::optional<std::array<float, 256>> values = reader.curve(curve);
            if (!values) return nullptr;
            profile->m_light[c] = *values;
        }

        bool same = true;
        for (int row = 0; row < 3; row++) {
            double sums[3] = {};
            double white = 0;
            for (int c = 0; c < 3; c++) {
                for (int k = 0; k < 3; k++) sums[c] += ToSrgb[row][k] * primaries[k][c];
                white += sums[c];
            }
            // Colors that add up to no light at all, or less, make no sense: the photo prints as it is.
            if (!(white > 1e-6)) return nullptr;
            // Dividing by the total keeps white exactly white.
            for (int c = 0; c < 3; c++) {
                profile->m_mix[row * 3 + c] = float(sums[c] / white);
                same &= std::abs(sums[c] / white - (row == c ? 1 : 0)) < 0.01;
            }
        }
        for (int c = 0; c < 3 && same; c++)
            for (int value = 0; value < 256 && same; value++)
                same = std::abs(int(encode(profile->m_light[c][value])) - value) <= 1;
        return same ? nullptr : profile;
    } catch (const std::out_of_range &) {
        return nullptr;
    }
}

void ColorProfile::apply(Dots &picture) const
{
    uint8_t *dots = picture.bytes.data();
    size_t line = size_t(picture.width) * 3;
    forEachRow(picture.height, [&](int y) {
        for (size_t i = size_t(y) * line, end = i + line; i < end; i += 3) {
            float red = m_light[0][dots[i]], green = m_light[1][dots[i + 1]], blue = m_light[2][dots[i + 2]];
            dots[i] = encode(m_mix[0] * red + m_mix[1] * green + m_mix[2] * blue);
            dots[i + 1] = encode(m_mix[3] * red + m_mix[4] * green + m_mix[5] * blue);
            dots[i + 2] = encode(m_mix[6] * red + m_mix[7] * green + m_mix[8] * blue);
        }
    });
}
