#pragma once

#include "sheet.h"

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QMutex>
#include <QString>
#include <atomic>
#include <future>
#include <memory>
#include <optional>

/// Which part of a photo prints. whole prints all of the photo, with white strips. Otherwise the photo
/// fills the sheet, and x and y say how much of the spare photo is trimmed off the left and the top:
/// 0 is none, 1 is all.
struct Trim {
    bool whole = false;
    float x = 0.5f;
    float y = 0.5f;

    static Trim middle() { return {}; }
    bool operator==(const Trim &) const = default;
};

/// The page on the other side of each page that prints on both sides of a sheet of paper, both ways
/// round: a front's back, and a back's front. A page missing prints on one side.
using Sides = QHash<int, int>;

/// Whether a page prints on the back of a sheet of paper: the back is the later page of the two.
inline bool isBack(const Sides &sides, int page)
{
    int other = sides.value(page);
    return other != 0 && other < page;
}

/// Every page of a file on both sides: pages 1 and 2 on one sheet of paper, 3 and 4 on the next, and so
/// on, the last page on one side when the count is odd.
Sides bothSidesOf(int pageCount);

/// Everything that decides how one side of a sheet looks. back is true for the back of a sheet printed
/// on both sides, and otherSide is the page on the other side of a sheet printed on both sides (0 on one
/// side); percent is how big a PDF page prints, 100 being exact size.
struct SheetKey {
    int page = 1;
    bool back = false;
    SheetSize size;
    Trim trim;
    int otherSide = 0;
    int percent = 100;

    bool operator==(const SheetKey &) const = default;
};

size_t qHash(const SheetKey &key, size_t seed = 0);

/// The open PDF or photo. Each side of a sheet is drawn once at the resolution the driver takes, and
/// the preview and the printer both get those same dots. Drawing waits, so call it away from the window.
class OpenFile {
public:
    virtual ~OpenFile() = default;

    const QString &filePath() const { return m_path; }
    QString fileName() const;

    /// Whether the file has been replaced or edited since the file was opened.
    bool hasChanged() const;
    /// When the file was last written, as of opening it.
    const QDateTime &written() const { return m_written; }

    virtual int pageCount() const = 0;

    /// The most memory a picture may take to open, in MiB: enough for a PDF page of 24 x 24 inches, which takes 285,
    /// and for a photo of 268 megapixels. Qt stops at 256 otherwise.
    static constexpr int MostMemory = 1024;

    /// Opens a PDF or a photo, going by what the file holds and not by the name. Throws PrintProblem.
    static std::shared_ptr<OpenFile> open(const QString &path);

    /// One side of a sheet as it will print.
    std::shared_ptr<const DrawnPage> draw(const SheetKey &key);

    /// The small picture, drawing the page only if the page hasn't been drawn this way before.
    PageLook look(const SheetKey &key);

    /// The file isn't on show any more, or the app is closing: drawing that goes on away from the window soon ends.
    void abandon() { m_abandoned = true; }

    /// Lets go of every other drawn page: a Letter page takes 36 MB. The small pictures stay.
    void keepOnly(const QList<SheetKey> &keys);

    /// What to say about how a page sits on the sheet: a page whose size differs from the sheet's, or
    /// that prints smaller. Nothing when the page is the size of the sheet. turned is how the page was
    /// drawn for the key.
    virtual std::optional<QString> sizeNote(const SheetKey &key, bool turned) const;

protected:
    OpenFile(QString path, QDateTime written) : m_path(std::move(path)), m_written(std::move(written)) {}

    /// Drops the parts of the key that make no difference, so the same picture isn't drawn twice.
    virtual SheetKey simplify(SheetKey key) const = 0;

    virtual DrawnPage drawNow(const SheetKey &key) const = 0;

    bool isAbandoned() const { return m_abandoned; }

private:
    std::atomic<bool> m_abandoned{false};
    QString m_path;
    QDateTime m_written;
    QMutex m_lock;
    QHash<SheetKey, std::shared_future<std::shared_ptr<const DrawnPage>>> m_drawn;
    QHash<SheetKey, PageLook> m_looks;
};
