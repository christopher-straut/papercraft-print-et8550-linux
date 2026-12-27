#pragma once

#include "colorprofile.h"
#include "openfile.h"

#include <QRect>

enum class PhotoKind { None, Jpeg, Png, Heic };

/// Where a photo goes, in dots from the corner of the paper: the area to cover, which reaches past the
/// paper when borderless, and the whole photo's size there.
struct PhotoPlace {
    Edges past;
    Edges margin;
    int paperWidth = 0;
    int paperHeight = 0;
    QRect area;
    float photoWidth = 0;
    float photoHeight = 0;

    /// How much of the photo doesn't fit, across and down.
    float spareX() const { return std::max(photoWidth - float(area.width()), 0.0f); }
    float spareY() const { return std::max(photoHeight - float(area.height()), 0.0f); }
};

/// An open photo. The sheet lies the same way as the photo, so a wide photo shows as a wide sheet; the
/// sheet is turned upright on the way to the printer. A square sheet always stays upright.
class PhotoFile : public OpenFile {
public:
    static PhotoKind kindOf(const QString &path);
    static std::shared_ptr<PhotoFile> open(const QString &path, const QDateTime &written, PhotoKind kind);

    int pageCount() const override { return 1; }

    /// Where the photo goes on a sheet.
    PhotoPlace placeOn(const SheetSize &size, bool whole) const;

    /// A smaller copy of the whole photo.
    const Dots &copy() const { return m_copy; }

protected:
    SheetKey simplify(SheetKey key) const override;
    DrawnPage drawNow(const SheetKey &key) const override;

private:
    PhotoFile(const QString &path, const QDateTime &written, Dots photo, std::shared_ptr<const ColorProfile> colors);

    Dots convert(Dots picture) const;

    Dots m_photo;
    std::shared_ptr<const ColorProfile> m_colors;
    Dots m_copy;
};
