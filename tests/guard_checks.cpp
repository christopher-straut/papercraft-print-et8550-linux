// What the app does when a file or a program it runs misbehaves: a PNG whose color profile was made to use
// up the computer's memory, an older heif-dec, a heif-dec that writes no photo, and a program that never
// answers.

#include "commands.h"
#include "ink.h"
#include "pdffile.h"
#include "photofile.h"
#include "photonotes.h"
#include "plaintiff.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QtEndian>
#include <functional>
#include <zlib.h>

namespace {

QByteArray chunk(const char *kind, const QByteArray &data)
{
    QByteArray sized(4, '\0'), sum(4, '\0');
    qToBigEndian(quint32(data.size()), sized.data());
    QByteArray body = QByteArray(kind, 4) + data;
    qToBigEndian(quint32(crc32(0, reinterpret_cast<const Bytef *>(body.constData()), uInt(body.size()))), sum.data());
    return sized + body + sum;
}

/// A small PNG that carries a color profile, packed as given.
QByteArray pngWith(const QByteArray &packedProfile)
{
    QByteArray header(13, '\0');
    qToBigEndian(quint32(4), header.data());
    qToBigEndian(quint32(4), header.data() + 4);
    header[8] = 8;  // bits a color
    header[9] = 2;  // RGB
    QByteArray rows;
    for (int y = 0; y < 4; y++) rows += QByteArray(1, '\0') + QByteArray(12, char(200));
    return QByteArray("\x89PNG\r\n\x1a\n", 8) + chunk("IHDR", header) + chunk("iCCP", QByteArray("x\0\0", 3) + packedProfile)
        + chunk("IDAT", qCompress(rows).mid(4)) + chunk("IEND", {});
}

/// Bytes that pack to about a thousandth of their size, yet differ all the way through.
QByteArray profileOf(qsizetype size)
{
    QByteArray profile(size, '\0');
    for (qsizetype i = 0; i < size; i += 4096) profile[i] = char(i / 4096);
    return profile;
}

/// qCompress puts the size in front of what zlib packs.
QByteArray packed(const QByteArray &profile) { return qCompress(profile, 9).mid(4); }

void write(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(bytes), qint64(bytes.size()));
}

/// A PDF of one Letter page with a blue rectangle, its edges between dots.
QByteArray onePagePdf()
{
    QByteArray drawing = "0.2 0.4 0.8 rg 100.5 200.25 300 250 re f\n";
    QList<QByteArray> objects{"<< /Type /Catalog /Pages 2 0 R >>", "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 4 0 R >>",
        "<< /Length " + QByteArray::number(drawing.size()) + " >>\nstream\n" + drawing + "endstream"};
    QByteArray pdf = "%PDF-1.4\n";
    QList<qsizetype> starts;
    for (int i = 0; i < objects.size(); i++) {
        starts << pdf.size();
        pdf += QByteArray::number(i + 1) + " 0 obj\n" + objects[i] + "\nendobj\n";
    }
    qsizetype list = pdf.size();
    pdf += "xref\n0 " + QByteArray::number(objects.size() + 1) + "\n0000000000 65535 f \n";
    for (qsizetype start : starts) pdf += QByteArray::number(start).rightJustified(10, '0') + " 00000 n \n";
    return pdf + "trailer\n<< /Size " + QByteArray::number(objects.size() + 1) + " /Root 1 0 R >>\nstartxref\n" + QByteArray::number(list) + "\n%%EOF\n";
}

void writeProgram(const QString &path, const QByteArray &script)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(script);
    file.close();
    QVERIFY(file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
}

/// One line of a TIFF file's list of what it holds: a tag, the kind of number (3 is 16 bits, 4 is 32), the numbers.
struct TiffEntry {
    quint16 tag;
    quint16 type;
    QList<quint32> values;
};

/// The byte each color of each dot has in the pictures made here.
char tiffByte(int x, int y, int color) { return char((x * 7 + y * 13 + color * 29 + 5) & 0xff); }

/// A TIFF of the plainest kind, as pdftocairo writes with -tiffcompression none: red, green and blue of 8 bits,
/// rows in strips. rowsPerStrip 0 leaves the tag out, which stands for one strip. change bends the list of what
/// the file holds out of shape.
QByteArray plainTiff(bool bigEndian, int width, int height, int rowsPerStrip, const std::function<void(QList<TiffEntry> &)> &change = {})
{
    auto number = [bigEndian](quint32 value, int bytes) {
        QByteArray out(bytes, '\0');
        for (int i = 0; i < bytes; i++) out[bigEndian ? bytes - 1 - i : i] = char((value >> (8 * i)) & 0xff);
        return out;
    };
    QByteArray file = QByteArray(bigEndian ? "MM" : "II") + number(42, 2) + number(0, 4);
    int rowsEach = rowsPerStrip > 0 ? std::min(rowsPerStrip, height) : height;
    QList<quint32> offsets, counts;
    for (int top = 0; top < height; top += rowsEach) {
        int rows = std::min(rowsEach, height - top);
        offsets << quint32(file.size());
        counts << quint32(rows * width * 3);
        for (int y = top; y < top + rows; y++)
            for (int x = 0; x < width; x++)
                for (int color = 0; color < 3; color++) file += tiffByte(x, y, color);
    }
    QList<TiffEntry> entries{{256, 3, {quint32(width)}}, {257, 3, {quint32(height)}}, {258, 3, {8, 8, 8}}, {259, 3, {1}}, {262, 3, {2}},
        {273, 4, offsets}, {274, 3, {1}}, {277, 3, {3}}, {279, 4, counts}, {284, 3, {1}}};
    if (rowsPerStrip > 0) entries.insert(8, {278, 3, {quint32(rowsPerStrip)}});
    if (change) change(entries);
    // Numbers that don't fit in an entry's four bytes go before the list, and the entry says where.
    QList<QByteArray> lines;
    for (const TiffEntry &entry : entries) {
        int each = entry.type == 3 ? 2 : 4;
        QByteArray values;
        for (quint32 value : entry.values) values += number(value, each);
        QByteArray line = number(entry.tag, 2) + number(entry.type, 2) + number(quint32(entry.values.size()), 4);
        if (values.size() <= 4) {
            line += values + QByteArray(4 - values.size(), '\0');
        } else {
            line += number(quint32(file.size()), 4);
            file += values;
        }
        lines << line;
    }
    file.replace(4, 4, number(quint32(file.size()), 4));
    file += number(quint32(lines.size()), 2);
    for (const QByteArray &line : lines) file += line;
    return file + number(0, 4);
}

void change(QList<TiffEntry> &entries, quint16 tag, const QList<quint32> &values)
{
    for (TiffEntry &entry : entries)
        if (entry.tag == tag) entry.values = values;
}

} // namespace

class GuardChecks : public QObject {
    Q_OBJECT

private slots:
    // ---- Color profiles

    void aProfileUnpacksWhole()
    {
        // Larger than the 64 KiB the app unpacks at a time.
        QByteArray profile = profileOf(1024 * 1024);
        QCOMPARE(PhotoNotes::read(pngWith(packed(profile))).colorProfile, profile);
    }

    void aProfileCutShortKeepsItsStart()
    {
        QByteArray profile = profileOf(1024 * 1024);
        QByteArray whole = packed(profile);
        QByteArray kept = PhotoNotes::read(pngWith(whole.left(whole.size() / 2))).colorProfile;
        QVERIFY(!kept.isEmpty());
        QVERIFY(kept.size() < profile.size());
        QCOMPARE(kept, profile.left(kept.size()));
    }

    void aProfileMadeToUseUpMemoryIsLeftOut()
    {
        // 256 MiB of nothing in a file of about 256 KiB: the app stops unpacking at 16 MiB.
        QByteArray png = pngWith(packed(QByteArray(256 * 1024 * 1024, '\0')));
        QVERIFY(png.size() < 1024 * 1024);
        QVERIFY(PhotoNotes::read(png).colorProfile.isEmpty());
        // The photo itself still opens.
        QVERIFY(!QImage::fromData(png, "PNG").isNull());
    }

    // ---- heif-dec

    void anOlderHeifDecOpensThePhoto_data()
    {
        QTest::addColumn<bool>("knowsThreads");
        QTest::newRow("before 1.22") << false;
        QTest::newRow("1.22 and later") << true;
    }

    /// heif-dec before 1.22 doesn't know --tile-threads: given the setting, it prints its help, says all went well,
    /// and writes no photo. The app asks for the setting only when the help lists it.
    void anOlderHeifDecOpensThePhoto()
    {
        QFETCH(bool, knowsThreads);
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        QImage photo(40, 30, QImage::Format_RGB32);
        photo.fill(Qt::darkGreen);
        QVERIFY(photo.save(folder.filePath("photo.png")));
        QByteArray script = "#!/bin/sh\n"
                            "known='@KNOWN@'\n"
                            "help() { echo 'Usage: heif-dec [options] <input-image> [output-image]' >&2; echo \"$known\" >&2; }\n"
                            "for each in \"$@\"; do\n"
                            "  case \"$each\" in\n"
                            "    --help) help; exit 0;;\n"
                            "    --tile-threads) echo \"$each\" >> '@FOLDER@/asked'; [ -n \"$known\" ] || { help; exit 0; };;\n"
                            "  esac\n"
                            "  last=\"$each\"\n"
                            "done\n"
                            "cp '@FOLDER@/photo.png' \"$last\"\n";
        script.replace("@KNOWN@", knowsThreads ? "      --tile-threads #   max number of tiles to decode in parallel" : "");
        script.replace("@FOLDER@", folder.path().toUtf8());
        writeProgram(folder.filePath("heif-dec"), script);
        QByteArray path = qgetenv("PATH");
        qputenv("PATH", folder.path().toUtf8() + ":" + path);
        std::shared_ptr<PhotoFile> opened;
        QString problem;
        try {
            opened = PhotoFile::open(folder.filePath("IMG_0001.HEIC"), QDateTime(), PhotoKind::Heic);
        } catch (const PrintProblem &failed) {
            problem = failed.message();
        }
        qputenv("PATH", path);
        QCOMPARE(problem, QString());
        QVERIFY(opened);
        QCOMPARE(opened->copy().width, 40);
        QCOMPARE(QFile::exists(folder.filePath("asked")), knowsThreads);
    }

    void aHeifDecThatWritesNoPhotoIsNamed()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        writeProgram(folder.filePath("heif-dec"), "#!/bin/sh\nexit 0\n");
        QByteArray path = qgetenv("PATH");
        qputenv("PATH", folder.path().toUtf8() + ":" + path);
        QString problem;
        try {
            PhotoFile::open(folder.filePath("IMG_0001.HEIC"), QDateTime(), PhotoKind::Heic);
        } catch (const PrintProblem &failed) {
            problem = failed.message();
        }
        qputenv("PATH", path);
        QCOMPARE(problem, QString("IMG_0001.HEIC could not be opened. heif-dec, the program that reads HEIC photos, gave the app no "
                                  "photo to open."));
    }

    // ---- Programs that never answer

    void theCupsProgramsGetATimeLimit()
    {
        QCOMPARE(Commands::timeLimit("lp"), 300);
        QCOMPARE(Commands::timeLimit("lpstat"), 30);
        QCOMPARE(Commands::timeLimit("lpoptions"), 30);
        // Drawing a page takes as long as the page needs.
        QCOMPARE(Commands::timeLimit("pdftocairo"), 0);
        QCOMPARE(Commands::timeLimit("heif-dec"), 0);
    }

    void aProgramThatNeverAnswersIsEnded()
    {
        QElapsedTimer timer;
        timer.start();
        QString problem;
        try {
            Commands::run("sleep", {"30"}, 1);
        } catch (const PrintProblem &failed) {
            problem = failed.message();
        }
        QCOMPARE(problem, QString("The program sleep gave no answer for 1 second, so the app stopped waiting."));
        QVERIFY(timer.elapsed() < 10000);
    }

    void aProgramThatAnswersInTimeIsRead()
    {
        QCOMPARE(Commands::run("sh", {"-c", "echo done"}, 30), QString("done\n"));
        // No limit.
        QCOMPARE(Commands::run("sh", {"-c", "echo done"}, 0), QString("done\n"));
    }

    /// lp, lpstat and lpoptions start what they say with their own name; other programs don't.
    void aComplaintNamesItsProgramOnce()
    {
        auto complaintOf = [](const QString &script) {
            try {
                Commands::run("sh", {"-c", script}, 30);
            } catch (const PrintProblem &failed) {
                return failed.message();
            }
            return QString("no complaint");
        };
        QCOMPARE(complaintOf("echo 'sh: Error - no such printer' >&2; exit 1"), QString("sh: Error - no such printer"));
        QCOMPARE(complaintOf("echo 'Error - no such printer' >&2; exit 1"), QString("sh: Error - no such printer"));
        QCOMPARE(complaintOf("exit 1"), QString("sh failed."));
    }

    void helpIsReadFromEitherStream()
    {
        QString printed = Commands::printedBy("sh", {"-c", "echo plain; echo complaint >&2; exit 3"});
        QVERIFY(printed.contains("plain"));
        QVERIFY(printed.contains("complaint"));
    }

    // ---- Pages drawn by pdftocairo

    void aPlainPictureIsRead_data()
    {
        QTest::addColumn<bool>("bigEndian");
        QTest::addColumn<int>("rowsPerStrip");
        for (bool big : {false, true}) {
            const char *order = big ? "high byte first" : "low byte first";
            QTest::addRow("a row to a strip, %s", order) << big << 1;
            QTest::addRow("two rows to a strip and one left over, %s", order) << big << 2;
            QTest::addRow("every row in one strip, %s", order) << big << 5;
            QTest::addRow("room for more rows than there are, %s", order) << big << 1000;
            QTest::addRow("rows to a strip left unsaid, %s", order) << big << 0;
        }
    }

    void aPlainPictureIsRead()
    {
        QFETCH(bool, bigEndian);
        QFETCH(int, rowsPerStrip);
        QTemporaryDir folder;
        QString path = folder.filePath("page.tif");
        write(path, plainTiff(bigEndian, 7, 5, rowsPerStrip));
        std::optional<Dots> dots = PlainTiff::read(path);
        QVERIFY(dots.has_value());
        QCOMPARE(dots->width, 7);
        QCOMPARE(dots->height, 5);
        QCOMPARE(dots->bytes.size(), size_t(7 * 5 * 3));
        for (int y = 0; y < 5; y++)
            for (int x = 0; x < 7; x++)
                for (int color = 0; color < 3; color++) QCOMPARE(char(dots->bytes[size_t((y * 7 + x) * 3 + color)]), tiffByte(x, y, color));
    }

    /// Any other kind of picture is left alone, so the page is asked for as a PNG.
    void aPictureOfAnotherKindIsLeftAlone_data()
    {
        QTest::addColumn<QByteArray>("file");
        auto bent = [](const std::function<void(QList<TiffEntry> &)> &how) { return plainTiff(false, 7, 5, 1, how); };
        QTest::newRow("packed") << bent([](QList<TiffEntry> &entries) { change(entries, 259, {5}); });
        QTest::newRow("16 bits a color") << bent([](QList<TiffEntry> &entries) { change(entries, 258, {16, 16, 16}); });
        QTest::newRow("see-through") << bent([](QList<TiffEntry> &entries) {
            change(entries, 258, {8, 8, 8, 8});
            change(entries, 277, {4});
            entries << TiffEntry{338, 3, {1}};
        });
        QTest::newRow("gray") << bent([](QList<TiffEntry> &entries) {
            change(entries, 258, {8});
            change(entries, 262, {1});
            change(entries, 277, {1});
        });
        QTest::newRow("each color in a plane of its own") << bent([](QList<TiffEntry> &entries) { change(entries, 284, {2}); });
        QTest::newRow("upside down") << bent([](QList<TiffEntry> &entries) { change(entries, 274, {3}); });
        QTest::newRow("in tiles") << bent([](QList<TiffEntry> &entries) { entries << TiffEntry{322, 3, {16}}; });
        QTest::newRow("no width") << bent([](QList<TiffEntry> &entries) { change(entries, 256, {0}); });
        QTest::newRow("wider than its rows") << bent([](QList<TiffEntry> &entries) { change(entries, 256, {8}); });
        QTest::newRow("more rows than strips") << bent([](QList<TiffEntry> &entries) { change(entries, 257, {6}); });
        QTest::newRow("a strip past the end of the file") << bent([](QList<TiffEntry> &entries) { change(entries, 273, {8, 29, 50, 71, 100000}); });
        QTest::newRow("a strip of the wrong length") << bent([](QList<TiffEntry> &entries) { change(entries, 279, {21, 21, 20, 21, 21}); });
        QTest::newRow("no strips") << bent([](QList<TiffEntry> &entries) {
            entries.removeIf([](const TiffEntry &entry) { return entry.tag == 273; });
        });
        QByteArray whole = plainTiff(false, 7, 5, 1);
        QTest::newRow("cut short") << whole.left(whole.size() - 30);
        QTest::newRow("its list past the end of the file") << QByteArray(whole).replace(4, 4, QByteArray("\xff\xff\xff\x7f", 4));
        QTest::newRow("a large TIFF") << QByteArray(whole).replace(2, 1, QByteArray(1, char(43)));
        QTest::newRow("a PNG") << pngWith(packed(QByteArray(100, 'p')));
        QTest::newRow("an empty file") << QByteArray();
    }

    void aPictureOfAnotherKindIsLeftAlone()
    {
        QFETCH(QByteArray, file);
        QTemporaryDir folder;
        QString path = folder.filePath("page.tif");
        write(path, file);
        QVERIFY(!PlainTiff::read(path).has_value());
    }

    void aPictureThatIsNotThereIsLeftAlone()
    {
        QTemporaryDir folder;
        QVERIFY(!PlainTiff::read(folder.filePath("none.tif")).has_value());
    }

    /// The app asks pdftocairo for a plain picture first, and for a PNG when no plain picture comes. Last of the
    /// checks: once a PNG was needed, the app asks for PNGs for as long as it runs.
    void aPageIsDrawnPlainlyAndAsAPngWhenItMustBe()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        write(folder.filePath("page.pdf"), onePagePdf());
        QString real = QStandardPaths::findExecutable("pdftocairo");
        if (real.isEmpty()) QSKIP("pdftocairo isn't installed.");
        // Writes down which kind of picture was asked for; refuses a plain picture while the file "refuse" is there.
        QByteArray script = "#!/bin/sh\n"
                            "echo \"$1\" >> '@FOLDER@/asked'\n"
                            "if [ \"$1\" = -tiff ] && [ -e '@FOLDER@/refuse' ]; then echo 'no TIFF here' >&2; exit 99; fi\n"
                            "exec '@REAL@' \"$@\"\n";
        script.replace("@FOLDER@", folder.path().toUtf8());
        script.replace("@REAL@", real.toUtf8());
        writeProgram(folder.filePath("pdftocairo"), script);
        auto asked = [&] {
            QFile file(folder.filePath("asked"));
            QByteArray all = file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
            file.close();
            QFile::remove(folder.filePath("asked"));
            return all;
        };
        QByteArray path = qgetenv("PATH");
        qputenv("PATH", folder.path().toUtf8() + ":" + path);
        QString problem;
        QList<QByteArray> kinds;
        QList<QRect> boxes;
        try {
            std::shared_ptr<PdfFile> pdf = PdfFile::open(folder.filePath("page.pdf"), QDateTime());
            boxes << pdf->inkOf(1, 100)->box();
            kinds << asked();
            write(folder.filePath("refuse"), "");
            boxes << pdf->inkOf(1, 50)->box();
            kinds << asked();
            QFile::remove(folder.filePath("refuse"));
            boxes << pdf->inkOf(1, 25)->box();
            kinds << asked();
        } catch (const PrintProblem &failed) {
            problem = failed.message();
        }
        qputenv("PATH", path);
        QCOMPARE(problem, QString());
        QCOMPARE(kinds, (QList<QByteArray>{"-tiff\n", "-tiff\n-png\n", "-png\n"}));
        // The rectangle, 100.5 points from the left and 341.75 from the top, at 360, 180 and 90 dots to the inch.
        QCOMPARE(boxes[0], QRect(QPoint(502, 1708), QPoint(2002, 2958)));
        QCOMPARE(boxes[1], QRect(QPoint(251, 854), QPoint(1001, 1479)));
        QCOMPARE(boxes[2], QRect(QPoint(125, 427), QPoint(500, 739)));
    }
};

QTEST_GUILESS_MAIN(GuardChecks)
#include "guard_checks.moc"
