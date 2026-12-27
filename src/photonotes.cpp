#include "photonotes.h"

#include <stdexcept>
#include <zlib.h>

namespace {

/// Bytes from a file, and throws std::out_of_range for any read past the end.
struct Bytes {
    const char *data;
    qsizetype size;

    uint8_t at(qsizetype i) const
    {
        if (i < 0 || i >= size) throw std::out_of_range("past the end");
        return uint8_t(data[i]);
    }
    Bytes from(qsizetype start) const
    {
        if (start < 0 || start > size) throw std::out_of_range("past the end");
        return {data + start, size - start};
    }
    Bytes slice(qsizetype start, qsizetype length) const
    {
        if (start < 0 || length < 0 || start + length > size) throw std::out_of_range("past the end");
        return {data + start, length};
    }
    bool startsWith(const char *text, qsizetype length) const
    {
        return size >= length && std::equal(text, text + length, data);
    }
    int shortAt(qsizetype i, bool little) const
    {
        return little ? at(i) | at(i + 1) << 8 : at(i) << 8 | at(i + 1);
    }
    uint32_t wholeAt(qsizetype i, bool little) const
    {
        return little ? uint32_t(at(i)) | uint32_t(at(i + 1)) << 8 | uint32_t(at(i + 2)) << 16 | uint32_t(at(i + 3)) << 24
                      : uint32_t(at(i)) << 24 | uint32_t(at(i + 1)) << 16 | uint32_t(at(i + 2)) << 8 | uint32_t(at(i + 3));
    }
};

int readOrientation(Bytes exif)
{
    bool little = exif.at(0) == 'I';
    qsizetype list = qsizetype(exif.wholeAt(4, little));
    int count = exif.shortAt(list, little);
    for (int i = 0; i < count; i++) {
        Bytes entry = exif.slice(list + 2 + i * 12, 12);
        if (entry.shortAt(0, little) == 0x0112) return entry.shortAt(8, little);
    }
    return 1;
}

/// The largest color profile the app unpacks. Profiles run from a few kilobytes to a few megabytes; a PNG made
/// to use up the computer's memory packs gigabytes of nothing into a small file.
constexpr qsizetype MostProfile = 16 * 1024 * 1024;

QByteArray inflate(Bytes packed)
{
    z_stream stream{};
    if (inflateInit(&stream) != Z_OK) throw std::invalid_argument("bad profile");
    stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(packed.data));
    stream.avail_in = uInt(packed.size);
    QByteArray unpacked;
    char buffer[65536];
    int result;
    do {
        stream.next_out = reinterpret_cast<Bytef *>(buffer);
        stream.avail_out = sizeof buffer;
        result = ::inflate(&stream, Z_NO_FLUSH);
        // Z_BUF_ERROR says the packed bytes ended before the profile did, which is no error here.
        bool bad = result != Z_OK && result != Z_STREAM_END && result != Z_BUF_ERROR;
        unpacked.append(buffer, qsizetype(sizeof buffer - stream.avail_out));
        if (bad || unpacked.size() > MostProfile) {
            inflateEnd(&stream);
            throw std::invalid_argument(bad ? "bad profile" : "profile too large");
        }
        // Z_OK means zlib got further and may have more: the buffer fills many times over for a large profile.
    } while (result == Z_OK);
    // A profile cut short keeps what was unpacked, as damaged data elsewhere would.
    inflateEnd(&stream);
    return unpacked;
}

PhotoNotes readJpeg(Bytes file)
{
    PhotoNotes notes;
    QByteArray profile;
    for (qsizetype at = 2; at + 4 <= file.size && file.at(at) == 0xFF;) {
        int mark = file.at(at + 1);
        if (mark == 0xFF) {
            at++;
            continue;
        }
        if (mark == 0xDA) break;  // the picture starts here
        int length = file.shortAt(at + 2, false);
        Bytes part = file.slice(at + 4, length - 2);
        if (mark == 0xE1 && part.startsWith("Exif\0\0", 6)) notes.orientation = readOrientation(part.from(6));
        // A long profile is split over several parts, numbered in order.
        if (mark == 0xE2 && part.startsWith("ICC_PROFILE\0", 12)) {
            Bytes chunk = part.from(14);
            profile.append(chunk.data, chunk.size);
        }
        at += 2 + length;
    }
    notes.colorProfile = profile;
    return notes;
}

PhotoNotes readPng(Bytes file)
{
    PhotoNotes notes;
    for (qsizetype at = 8; at + 12 <= file.size;) {
        qsizetype length = qsizetype(file.wholeAt(at, false));
        Bytes kind = file.slice(at + 4, 4);
        if (kind.startsWith("eXIf", 4)) notes.orientation = readOrientation(file.slice(at + 8, length));
        if (kind.startsWith("iCCP", 4)) {
            qsizetype nameEnd = at + 8;
            while (file.at(nameEnd) != 0) nameEnd++;
            qsizetype start = nameEnd + 2;
            notes.colorProfile = inflate(file.slice(start, at + 8 + length - start));
        }
        at += 12 + length;
    }
    return notes;
}

} // namespace

PhotoNotes PhotoNotes::read(const QByteArray &file)
{
    try {
        Bytes bytes{file.constData(), file.size()};
        return bytes.at(0) == 0xFF ? readJpeg(bytes) : readPng(bytes);
    } catch (const std::exception &) {
        return {};
    }
}
