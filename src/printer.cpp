#include "printer.h"

#include "commands.h"
#include "sheet.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cmath>
#include <cstring>

namespace Printer {

namespace {

/// One byte a dot, how light the dot is. A dot that is already gray keeps its value, so white stays white
/// and black stays black.
std::vector<uint8_t> shades(const Dots &dots)
{
    std::vector<uint8_t> gray(dots.bytes.size() / 3);
    for (size_t i = 0; i < gray.size(); i++) {
        const uint8_t *dot = dots.bytes.data() + i * 3;
        gray[i] = uint8_t((dot[0] * 299 + dot[1] * 587 + dot[2] * 114 + 500) / 1000);
    }
    return gray;
}

} // namespace

Dots forDriver(Dots dots, const Profile &settings, const Shift &moved)
{
    if (dots.width > dots.height) dots = dots.turn(6);  // a wide photo's sheet, turned upright
    if (settings.sheet().borderless()) return dots;     // the sheet's edges already moved around the page
    return Sheet::crop(dots, Et8550::Margin.around({-moved.right, -moved.down}));
}

void print(Dots dots, const QString &title, int copies, const Profile &settings, const QString &printer, const Shift &moved, int *sent,
    const std::atomic<bool> *stop)
{
    dots = forDriver(std::move(dots), settings, moved);
    QTemporaryDir folder(QDir::tempPath() + "/papercraft-print-XXXXXX");
    if (!folder.isValid()) throw PrintProblem(folder.errorString());
    QString path = folder.filePath("page");
    writeBitmap(path, dots, settings);

    // CUPS doesn't make copies of a bitmap, so it is sent once for each.
    QStringList arguments{"-d", printer, "-t", title};
    for (const QString &option : settings.driverOptions()) arguments << "-o" << option;
    arguments << "--" << path;
    for (int copy = 0; copy < copies; copy++) {
        if (stop && stop->load()) return;
        Commands::run("lp", arguments);
        if (sent) ++*sent;
    }
}

void writeBitmap(const QString &path, const Dots &dots, const Profile &settings)
{
    SheetSize size = settings.sheet();
    bool gray = Et8550::isGrayscale(settings.ink);
    int colors = gray ? 1 : 3;
    std::vector<uint8_t> grays = gray ? shades(dots) : std::vector<uint8_t>();
    const std::vector<uint8_t> &bytes = gray ? grays : dots.bytes;
    QByteArray header(1796, '\0');
    auto points = [](int dots) { return float(dots) * 72.0f / Et8550::Dpi; };
    auto rounded = [](float points) { return int(std::nearbyintf(points)); };
    auto whole = [&](int at, std::initializer_list<int> values) {
        for (int value : values) {
            uint32_t bits = uint32_t(value);
            for (int i = 0; i < 4; i++) header[at + i] = char(bits >> (8 * i) & 0xFF);
            at += 4;
        }
    };
    auto fraction = [&](int at, std::initializer_list<float> values) {
        for (float value : values) {
            uint32_t bits;
            std::memcpy(&bits, &value, 4);
            for (int i = 0; i < 4; i++) header[at + i] = char(bits >> (8 * i) & 0xFF);
            at += 4;
        }
    };

    float width = points(size.width), height = points(size.height);
    float edge = size.borderless() ? 0 : points(Et8550::Margin.left);
    // The numbers are where the format keeps each field.
    whole(276, {Et8550::Dpi, Et8550::Dpi});
    whole(284, {rounded(edge), rounded(edge), rounded(width - edge), rounded(height - edge)});  // what can be printed
    whole(312, {rounded(edge), rounded(edge)});      // the lower left corner of that
    whole(340, {1});                                 // copies
    whole(352, {rounded(width), rounded(height)});   // the paper, in points
    whole(372, {dots.width, dots.height});
    whole(384, {8, 8 * colors, dots.width * colors});  // bits a color, bits a dot, bytes a row
    whole(396, {0, gray ? 0 : 1, 1});                // colors together, gray or RGB, the driver's own setting
    whole(420, {colors});                            // colors
    fraction(424, {1, width, height, edge, edge, width - edge, height - edge});
    QByteArray code = size.code.toLatin1();
    std::memcpy(header.data() + 1732, code.constData(), size_t(code.size()));

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write("3SaR", 4) != 4 || file.write(header) != header.size()
        || file.write(reinterpret_cast<const char *>(bytes.data()), qint64(bytes.size())) != qint64(bytes.size()))
        throw PrintProblem(file.errorString());
}

} // namespace Printer
