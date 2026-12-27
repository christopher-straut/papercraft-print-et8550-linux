#pragma once

#include "dots.h"

/// Smooth resizing (the Lanczos method, three lobes): sharp, with no jagged edges or blocks.
namespace Resize {

/// Makes a new picture of width x height dots from an area of another picture.
Dots area(const Dots &from, double left, double top, double across, double down, int width, int height);

} // namespace Resize
