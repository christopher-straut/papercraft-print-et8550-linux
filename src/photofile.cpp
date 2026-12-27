#include "photofile.h"

#include "commands.h"
#include "photonotes.h"
#include "resize.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QTemporaryDir>
#include <cmath>
#include <thread>

namespace {

/// The longest side of the smaller copy that is shown while the photo is dragged.
constexpr int CopySide = 1600;

/// Has the computer's own HEIC reader (from libheif) turn the photo into a PNG.
QByteArray readHeic(const QString &path)
{
    QString name = QFileInfo(path).fileName();
    try {
        QTemporaryDir folder(QDir::tempPath() + "/papercraft-print-XXXXXX");
        if (!folder.isValid()) throw PrintProblem(folder.errorString());
        QStringList arguments{"--quiet", "--png-compression-level", "0"};
        // heif-dec reads several parts of a large photo at once from version 1.22 on, and lists the setting in its
        // help. An older heif-dec given the setting prints its help, says all went well, and writes no photo.
        if (Commands::printedBy("heif-dec", {"--help"}).contains("--tile-threads"))
            arguments << "--tile-threads" << QString::number(std::max(1u, std::thread::hardware_concurrency()));
        arguments << "-C" << "bilinear" << path << folder.filePath("photo.png");
        Commands::run("heif-dec", arguments);
        // A file that holds several photos becomes photo-1.png, photo-2.png and so on.
        QStringList photos = QDir(folder.path()).entryList({"*.png"}, QDir::Files, QDir::Name | QDir::IgnoreCase);
        std::sort(photos.begin(), photos.end());
        if (photos.isEmpty())
            throw PrintProblem("heif-dec, the program that reads HEIC photos, gave the app no photo to open.");
        QFile file(folder.filePath(photos.first()));
        if (!file.open(QIODevice::ReadOnly)) throw PrintProblem(file.errorString());
        return file.readAll();
    } catch (const PrintProblem &problem) {
        throw PrintProblem(QString("%1 could not be opened. %2").arg(name, problem.message()));
    }
}

/// See-through parts become white, like the paper.
Dots toDots(const QImage &image)
{
    QImage straight = image.convertToFormat(QImage::Format_RGBA8888);
    int width = straight.width(), height = straight.height();
    Dots dots(std::vector<uint8_t>(size_t(width) * height * 3), width, height);
    size_t to = 0;
    for (int y = 0; y < height; y++) {
        const uchar *from = straight.constScanLine(y);
        for (int x = 0; x < width; x++, from += 4) {
            int alpha = from[3];
            for (int color = 0; color < 3; color++)
                dots.bytes[to++] = uint8_t((from[color] * alpha + 255 * (255 - alpha) + 127) / 255);
        }
    }
    return dots;
}

} // namespace

PhotoFile::PhotoFile(const QString &path, const QDateTime &written, Dots photo, std::shared_ptr<const ColorProfile> colors)
    : OpenFile(path, written), m_photo(std::move(photo)), m_colors(std::move(colors))
{
    double shrink = std::min(1.0, double(CopySide) / std::max(m_photo.width, m_photo.height));
    m_copy = convert(Resize::area(m_photo, 0, 0, m_photo.width, m_photo.height,
        std::max(1, int(m_photo.width * shrink)), std::max(1, int(m_photo.height * shrink))));
}

PhotoKind PhotoFile::kindOf(const QString &path)
{
    QFile file(path);
    QByteArray start(12, '\0');
    if (file.open(QIODevice::ReadOnly)) {
        QByteArray read = file.read(12);
        std::copy(read.begin(), read.end(), start.begin());
    }
    if (uchar(start[0]) == 0xFF && uchar(start[1]) == 0xD8) return PhotoKind::Jpeg;
    if (uchar(start[0]) == 0x89 && start.mid(1, 3) == "PNG") return PhotoKind::Png;
    return start.mid(4, 4) == "ftyp" ? PhotoKind::Heic : PhotoKind::None;
}

std::shared_ptr<PhotoFile> PhotoFile::open(const QString &path, const QDateTime &written, PhotoKind kind)
{
    QByteArray file;
    if (kind == PhotoKind::Heic) {
        file = readHeic(path);
    } else {
        QFile photo(path);
        if (photo.open(QIODevice::ReadOnly)) file = photo.readAll();
    }
    // Named, so the reader is Qt's own and never another one that happens to be installed.
    QBuffer buffer(&file);
    QImageReader reader(&buffer, kind == PhotoKind::Jpeg ? "JPEG" : "PNG");
    QSize size = reader.size();
    if (size.isValid() && double(size.width()) * size.height() * 4 > double(MostMemory) * 1024 * 1024)
        throw PrintProblem(QString("%1 is too large to open. The photo is %2 x %3 pixels, about %4 megapixels, and the app opens "
                                   "photos up to %5 megapixels.")
                               .arg(QFileInfo(path).fileName()).arg(size.width()).arg(size.height())
                               .arg(qRound(double(size.width()) * size.height() / 1e6)).arg(MostMemory * 1024 / 4 * 1024 / 1000000));
    QImage image = reader.read();
    if (image.isNull())
        throw PrintProblem(QString("%1 could not be opened. The photo may be damaged.").arg(QFileInfo(path).fileName()));

    PhotoNotes notes = PhotoNotes::read(file);
    // The HEIC reader has already turned the photo upright.
    int orientation = kind == PhotoKind::Heic ? 1 : notes.orientation;
    return std::shared_ptr<PhotoFile>(
        new PhotoFile(path, written, toDots(image).turn(orientation), ColorProfile::read(notes.colorProfile)));
}

PhotoPlace PhotoFile::placeOn(const SheetSize &size, bool whole) const
{
    bool wide = m_photo.width > m_photo.height && size.width != size.height;
    int width = wide ? size.height : size.width, height = wide ? size.width : size.height;
    Edges past = wide ? size.overrun.sideways() : size.overrun, margin = wide ? size.margin.sideways() : size.margin;
    // The whole photo has to stay on the paper; a photo that fills the paper runs past the edges.
    QRect area = whole || !size.borderless()
        ? QRect(margin.left, margin.top, width - margin.left - margin.right, height - margin.top - margin.bottom)
        : QRect(-past.left, -past.top, past.left + width + past.right, past.top + height + past.bottom);
    double across = double(area.width()) / m_photo.width, down = double(area.height()) / m_photo.height;
    double scale = whole ? std::min(across, down) : std::max(across, down);
    return {past, margin, width, height, area, float(m_photo.width * scale), float(m_photo.height * scale)};
}

SheetKey PhotoFile::simplify(SheetKey key) const
{
    key.back = false;
    key.otherSide = 0;
    key.percent = 100;
    key.size.backShift = {};
    if (key.trim.whole) key.trim = Trim{true, 0.5f, 0.5f};
    return key;
}

DrawnPage PhotoFile::drawNow(const SheetKey &key) const
{
    PhotoPlace place = placeOn(key.size, key.trim.whole);
    QRect area = place.area;
    const Edges &past = place.past;
    auto sheet = std::make_shared<Dots>(
        Dots::white(past.left + place.paperWidth + past.right, past.top + place.paperHeight + past.bottom));
    Dots picture;
    if (key.trim.whole) {
        int width = std::clamp(int(std::nearbyint(double(place.photoWidth))), 1, area.width());
        int height = std::clamp(int(std::nearbyint(double(place.photoHeight))), 1, area.height());
        picture = Resize::area(m_photo, 0, 0, m_photo.width, m_photo.height, width, height);
    } else {
        double scale = std::max(double(area.width()) / m_photo.width, double(area.height()) / m_photo.height);
        double across = std::min(double(m_photo.width), area.width() / scale);
        double down = std::min(double(m_photo.height), area.height() / scale);
        picture = Resize::area(m_photo, key.trim.x * (m_photo.width - across), key.trim.y * (m_photo.height - down),
            across, down, area.width(), area.height());
    }
    picture = convert(std::move(picture));
    Sheet::paste(picture, *sheet, past.left + area.x() + (area.width() - picture.width) / 2,
        past.top + area.y() + (area.height() - picture.height) / 2, place.margin);
    return DrawnPage(sheet, Sheet::onPaper(sheet, past), false);
}

Dots PhotoFile::convert(Dots picture) const
{
    if (m_colors) m_colors->apply(picture);
    return picture;
}
