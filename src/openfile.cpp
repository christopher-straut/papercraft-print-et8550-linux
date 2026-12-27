#include "openfile.h"

#include "commands.h"
#include "pdffile.h"
#include "photofile.h"

#include <QFileInfo>
#include <QImageReader>
#include <QSet>
#include <QTimeZone>

size_t qHash(const SheetKey &key, size_t seed)
{
    return qHashMulti(seed, key.page, key.back, key.size, key.trim.whole, key.trim.x, key.trim.y, key.otherSide, key.percent);
}

Sides bothSidesOf(int pageCount)
{
    Sides sides;
    for (int front = 1; front < pageCount; front += 2) {
        sides.insert(front, front + 1);
        sides.insert(front + 1, front);
    }
    return sides;
}

QString OpenFile::fileName() const { return QFileInfo(m_path).fileName(); }

bool OpenFile::hasChanged() const
{
    QFileInfo info(m_path);
    return !info.exists() || info.lastModified(QTimeZone::UTC) != m_written;
}

std::shared_ptr<OpenFile> OpenFile::open(const QString &given)
{
    QImageReader::setAllocationLimit(MostMemory);
    QFileInfo info(given);
    QString path = info.absoluteFilePath();
    if (!info.isFile()) throw PrintProblem(QString("The file %1 does not exist.").arg(path));
    QDateTime written = info.lastModified(QTimeZone::UTC);
    PhotoKind kind = PhotoFile::kindOf(path);
    if (kind == PhotoKind::None) return PdfFile::open(path, written);
    return PhotoFile::open(path, written, kind);
}

std::shared_ptr<const DrawnPage> OpenFile::draw(const SheetKey &given)
{
    SheetKey key = simplify(given);
    std::shared_future<std::shared_ptr<const DrawnPage>> drawing;
    std::promise<std::shared_ptr<const DrawnPage>> promise;
    bool mine = false;
    {
        QMutexLocker locker(&m_lock);
        auto found = m_drawn.constFind(key);
        if (found != m_drawn.constEnd()) {
            drawing = *found;
        } else {
            drawing = promise.get_future().share();
            m_drawn.insert(key, drawing);
            mine = true;
        }
    }
    if (mine) {
        try {
            promise.set_value(std::make_shared<const DrawnPage>(drawNow(key)));
        } catch (...) {
            // A page that couldn't be drawn is tried again the next time.
            promise.set_exception(std::current_exception());
            QMutexLocker locker(&m_lock);
            m_drawn.remove(key);
        }
    }
    std::shared_ptr<const DrawnPage> drawn = drawing.get();
    QMutexLocker locker(&m_lock);
    m_looks.insert(key, drawn->look);
    return drawn;
}

PageLook OpenFile::look(const SheetKey &given)
{
    SheetKey key = simplify(given);
    {
        QMutexLocker locker(&m_lock);
        auto found = m_looks.constFind(key);
        if (found != m_looks.constEnd()) return *found;
    }
    PageLook look = drawNow(key).look;
    QMutexLocker locker(&m_lock);
    m_looks.insert(key, look);
    return look;
}

void OpenFile::keepOnly(const QList<SheetKey> &keys)
{
    QSet<SheetKey> keep;
    for (const SheetKey &key : keys) keep.insert(simplify(key));
    QMutexLocker locker(&m_lock);
    for (auto it = m_drawn.begin(); it != m_drawn.end();) {
        if (keep.contains(it.key())) ++it;
        else it = m_drawn.erase(it);
    }
}

std::optional<QString> OpenFile::sizeNote(const SheetKey &, bool) const { return std::nullopt; }
