#pragma once

#include "dots.h"

#include <QString>
#include <optional>

/// Reads a TIFF picture of the plainest kind: red, green and blue, 8 bits each, row by row from the top, stored
/// without compression. pdftocairo writes a page this way ten times as fast as it writes a PNG, which it packs.
namespace PlainTiff {

/// The picture in the file. Nothing for a file that can't be read or a TIFF of any other kind, so the caller
/// can go another way.
std::optional<Dots> read(const QString &path);

} // namespace PlainTiff
