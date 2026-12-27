#include "plaintiff.h"

#include <QFile>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

namespace {

/// The most bytes a picture may have: a page of 24 x 24 inches takes 224 MB.
constexpr uint64_t MostBytes = 1024ull * 1024 * 1024;

/// The parts of a TIFF file the app reads: numbers of 16 and 32 bits in the file's byte order.
struct Bytes {
    const uchar *data;
    uint64_t size;
    bool bigEndian;

    bool has(uint64_t at, uint64_t count) const { return at <= size && count <= size - at; }
    uint32_t number(uint64_t at, int bytes) const
    {
        uint32_t value = 0;
        for (int i = 0; i < bytes; i++) {
            int place = bigEndian ? bytes - 1 - i : i;
            value |= uint32_t(data[at + uint64_t(i)]) << (8 * place);
        }
        return value;
    }
};

/// One line of the file's list of what it holds.
struct Entry {
    uint16_t type = 0;
    uint32_t count = 0;
    uint64_t at = 0;  // where the entry's four bytes of value, or of the place of its values, are
};

/// An entry's values, when they are whole numbers of 16 or 32 bits and all inside the file.
std::optional<std::vector<uint32_t>> valuesOf(const Bytes &file, const Entry &entry)
{
    int each = entry.type == 3 ? 2 : entry.type == 4 ? 4 : 0;
    if (each == 0 || entry.count == 0) return std::nullopt;
    uint64_t length = uint64_t(entry.count) * uint64_t(each);
    // Values that fit in four bytes are in the entry itself; others are where the entry says.
    uint64_t at = length <= 4 ? entry.at : file.number(entry.at, 4);
    if (!file.has(at, length)) return std::nullopt;
    std::vector<uint32_t> values(entry.count);
    for (uint32_t i = 0; i < entry.count; i++) values[i] = file.number(at + uint64_t(i) * uint64_t(each), each);
    return values;
}

} // namespace

std::optional<Dots> PlainTiff::read(const QString &path)
{
    QFile opened(path);
    if (!opened.open(QIODevice::ReadOnly) || opened.size() < 8) return std::nullopt;
    const uchar *mapped = opened.map(0, opened.size());
    if (!mapped) return std::nullopt;
    Bytes file{mapped, uint64_t(opened.size()), mapped[0] == 'M'};
    if ((mapped[0] != 'I' && mapped[0] != 'M') || mapped[1] != mapped[0] || file.number(2, 2) != 42) return std::nullopt;

    uint64_t list = file.number(4, 4);
    if (!file.has(list, 2)) return std::nullopt;
    uint32_t entries = file.number(list, 2);
    if (!file.has(list + 2, uint64_t(entries) * 12)) return std::nullopt;

    // What the file says about its picture. A tag missing here and not checked below changes nothing in the dots.
    enum Tag : uint16_t {
        Width = 256, Height = 257, BitsPerSample = 258, Compression = 259, Photometric = 262, FillOrder = 266,
        StripOffsets = 273, Orientation = 274, SamplesPerPixel = 277, RowsPerStrip = 278, StripByteCounts = 279,
        PlanarConfiguration = 284, TileWidth = 322, ExtraSamples = 338,
    };
    auto find = [&](Tag tag) -> std::optional<std::vector<uint32_t>> {
        for (uint32_t i = 0; i < entries; i++) {
            uint64_t at = list + 2 + uint64_t(i) * 12;
            if (file.number(at, 2) != tag) continue;
            return valuesOf(file, {uint16_t(file.number(at + 2, 2)), file.number(at + 4, 4), at + 8});
        }
        return std::nullopt;
    };
    auto has = [&](Tag tag) {
        for (uint32_t i = 0; i < entries; i++)
            if (file.number(list + 2 + uint64_t(i) * 12, 2) == tag) return true;
        return false;
    };
    // One number, or the number a file that leaves the tag out stands for.
    auto one = [&](Tag tag, uint32_t standsFor) -> std::optional<uint32_t> {
        if (!has(tag)) return standsFor;
        auto values = find(tag);
        if (!values || values->size() != 1) return std::nullopt;
        return values->front();
    };

    auto width = one(Width, 0), height = one(Height, 0);
    if (!width || !height || *width == 0 || *height == 0) return std::nullopt;
    if (*width > uint32_t(std::numeric_limits<int>::max()) || *height > uint32_t(std::numeric_limits<int>::max())) return std::nullopt;
    uint64_t rowBytes = uint64_t(*width) * 3;
    if (rowBytes * *height > MostBytes) return std::nullopt;

    // Only red, green and blue of 8 bits each, one after another, upright and not packed.
    auto bits = find(BitsPerSample);
    if (!bits || *bits != std::vector<uint32_t>{8, 8, 8}) return std::nullopt;
    if (one(SamplesPerPixel, 1) != 3u || one(Compression, 1) != 1u || one(Photometric, 0) != 2u) return std::nullopt;
    if (one(PlanarConfiguration, 1) != 1u || one(Orientation, 1) != 1u || one(FillOrder, 1) != 1u) return std::nullopt;
    if (has(ExtraSamples) || has(TileWidth)) return std::nullopt;

    // The rows are stored in strips of so many rows each, the last strip with the rows left over.
    auto perStrip = one(RowsPerStrip, *height);
    auto offsets = find(StripOffsets), counts = find(StripByteCounts);
    if (!perStrip || *perStrip == 0 || !offsets || !counts) return std::nullopt;
    uint64_t rowsEach = std::min<uint64_t>(*perStrip, *height);
    uint64_t strips = (*height + rowsEach - 1) / rowsEach;
    if (offsets->size() != strips || counts->size() != strips) return std::nullopt;

    Dots dots(std::vector<uint8_t>(size_t(rowBytes * *height)), int(*width), int(*height));
    uint64_t row = 0;
    for (uint64_t strip = 0; strip < strips; strip++) {
        uint64_t rows = std::min<uint64_t>(rowsEach, *height - row);
        uint64_t length = rows * rowBytes;
        if ((*counts)[size_t(strip)] != length || !file.has((*offsets)[size_t(strip)], length)) return std::nullopt;
        std::memcpy(dots.bytes.data() + size_t(row * rowBytes), mapped + (*offsets)[size_t(strip)], size_t(length));
        row += rows;
    }
    return dots;
}
