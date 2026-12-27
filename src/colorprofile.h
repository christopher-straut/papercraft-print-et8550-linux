#pragma once

#include "dots.h"

#include <QByteArray>
#include <array>
#include <memory>

/// Changes a photo's colors from the range the photo was saved in, such as Apple's Display P3, to
/// sRGB, which the printer driver expects. Without this, a P3 photo prints slightly dull.
/// Reads the kind of ICC profile cameras and phones use: three curves and three primary colors.
class ColorProfile {
public:
    /// Nothing when there is no profile, when the photo is already sRGB, or when the profile is of another kind.
    static std::shared_ptr<const ColorProfile> read(const QByteArray &icc);

    void apply(Dots &picture) const;

private:
    /// For red, green and blue: the light each of the 256 values stands for, from 0 to 1.
    std::array<std::array<float, 256>, 3> m_light;
    std::array<float, 9> m_mix;
};
