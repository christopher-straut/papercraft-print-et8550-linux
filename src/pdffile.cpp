#include "pdffile.h"

#include "commands.h"
#include "parallel.h"
#include "plaintiff.h"

#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>

namespace {

int inDots(double inches) { return int(std::nearbyint(inches * Et8550::Dpi)); }

/// How many pages are drawn at once while checking every page: each Letter page drawn takes 36 MB.
constexpr int PagesAtOnce = 4;

/// Whether pdftocairo's plain pictures have been readable so far. Once one isn't and the PNG of the same page is,
/// the app asks for PNGs from then on.
std::atomic<bool> plainPicturesWork{true};

} // namespace

std::shared_ptr<PdfFile> PdfFile::open(const QString &path, const QDateTime &written)
{
    QString name = QFileInfo(path).fileName();
    QString info;
    try {
        // pdfinfo stops at the last page when there are fewer.
        info = Commands::run("pdfinfo", {"-f", "1", "-l", "100000", path});
    } catch (const PrintProblem &problem) {
        throw PrintProblem(QString("%1 could not be opened. %2").arg(name, problem.message()));
    }

    // pdfinfo gives each page's size as the page is stored, and on the next line how far the page is turned to show.
    static const QRegularExpression aboutPage(R"(^Page\s+\d+ (?:size:\s+([\d.]+) x ([\d.]+) pts|rot:\s+(\d+)))",
        QRegularExpression::MultilineOption);
    std::vector<std::pair<double, double>> sizes;
    for (const QRegularExpressionMatch &line : aboutPage.globalMatch(info)) {
        if (line.hasCaptured(1)) sizes.emplace_back(line.captured(1).toDouble() / 72, line.captured(2).toDouble() / 72);
        else if (!sizes.empty() && line.captured(3).toInt() % 180 == 90) std::swap(sizes.back().first, sizes.back().second);
    }
    if (sizes.empty()) throw PrintProblem(QString("%1 has no pages to print.").arg(name));
    return std::shared_ptr<PdfFile>(new PdfFile(path, written, std::move(sizes)));
}

bool PdfFile::canDraw(int page, int percent) const
{
    auto [width, height] = pageSize(page);
    return std::max(width, height) * percent / 100.0 <= LongestSide;
}

Dots PdfFile::render(int page, int percent) const
{
    if (isAbandoned()) throw PrintProblem(QString("%1 isn't open any more.").arg(fileName()));
    if (!canDraw(page, percent)) {
        if (percent >= 100) throw PrintProblem(Advice::tooLong(page, pageSize(page).first, pageSize(page).second));
        throw PrintProblem(QString("Page %1 is longer than %2 inches, so page %1 can't be printed.").arg(page).arg(LongestSide));
    }
    QTemporaryDir folder(QDir::tempPath() + "/papercraft-print-XXXXXX");
    if (!folder.isValid()) throw PrintProblem(folder.errorString());
    QString name = folder.filePath("page");
    QString resolution = percent == 100 ? QString::number(Et8550::Dpi) : QString::number(Et8550::Dpi * percent / 100.0, 'g', 12);
    QStringList which{"-cropbox", "-r", resolution, "-f", QString::number(page), "-l", QString::number(page), "-singlefile", filePath(), name};
    // pdftocairo packs a PNG slowly: a Letter page that is one large picture takes 5.5 seconds as a PNG and half a
    // second stored plainly, with the same dots. The plain picture is as large as the page drawn, 36 MB for Letter.
    bool plain = plainPicturesWork;
    if (plain) {
        try {
            Commands::run("pdftocairo", QStringList{"-tiff", "-tiffcompression", "none"} + which);
            if (std::optional<Dots> dots = PlainTiff::read(name + ".tif")) return std::move(*dots);
        } catch (const PrintProblem &) {
            // A page that can't be drawn says why below.
        }
    }
    Commands::run("pdftocairo", QStringList{"-png"} + which);
    QImage image(name + ".png", "PNG");
    if (image.isNull()) throw PrintProblem(QString("Page %1 could not be drawn.").arg(page));
    if (plain) plainPicturesWork = false;
    image = image.convertToFormat(QImage::Format_RGB888);
    Dots dots(std::vector<uint8_t>(size_t(image.width()) * image.height() * 3), image.width(), image.height());
    for (int y = 0; y < image.height(); y++)
        std::memcpy(dots.bytes.data() + size_t(y) * image.width() * 3, image.constScanLine(y), size_t(image.width()) * 3);
    return dots;
}

Dots PdfFile::renderKeepingInk(int page, int percent) const
{
    Dots dots = render(page, percent);
    QPair<int, int> key(page, percent);
    std::promise<std::shared_ptr<const Ink>> promise;
    {
        QMutexLocker locker(&m_inkLock);
        if (m_inks.contains(key)) return dots;
        m_inks.insert(key, promise.get_future().share());
    }
    promise.set_value(std::make_shared<const Ink>(dots));
    return dots;
}

std::shared_ptr<const Ink> PdfFile::inkOf(int page, int percent) const
{
    QPair<int, int> key(page, percent);
    std::shared_future<std::shared_ptr<const Ink>> found;
    std::promise<std::shared_ptr<const Ink>> promise;
    bool mine = false;
    {
        QMutexLocker locker(&m_inkLock);
        auto known = m_inks.constFind(key);
        if (known != m_inks.constEnd()) {
            found = *known;
        } else {
            found = promise.get_future().share();
            m_inks.insert(key, found);
            mine = true;
        }
    }
    if (mine) {
        try {
            promise.set_value(std::make_shared<const Ink>(render(page, percent)));
        } catch (...) {
            // A page that couldn't be drawn is tried again the next time.
            promise.set_exception(std::current_exception());
            QMutexLocker locker(&m_inkLock);
            m_inks.remove(key);
        }
    }
    return found.get();
}

bool PdfFile::knowsInk(int page, int percent) const
{
    QMutexLocker locker(&m_inkLock);
    auto known = m_inks.constFind(QPair<int, int>(page, percent));
    return known != m_inks.constEnd()
        && known->wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

bool PdfFile::turnsOn(int page, int percent, const SheetSize &size, const Sides &sides) const
{
    return turns(page, percent, size, isBack(sides, page), sides.value(page));
}

bool PdfFile::turns(int page, int percent, const SheetSize &size, bool back, int otherSide) const
{
    std::shared_ptr<const Ink> ink = inkOf(page, percent);
    std::shared_ptr<const Ink> other;
    int side = otherSide;
    if (side && canDraw(side, percent)) {
        try {
            other = inkOf(side, percent);
        } catch (const PrintProblem &) {
            // The other side says why when it is on show; this page goes by its own artwork.
        }
    }
    return Sheet::turns(*ink, back, other.get(), size);
}

bool PdfFile::printsWhole(int page, int percent, const SheetSize &size, const Sides &sides) const
{
    if (!canDraw(page, percent)) return false;
    bool back = isBack(sides, page);
    bool turn = turnsOn(page, percent, size, sides);
    return Sheet::whole(*inkOf(page, percent), size.side(back), turn ? Sheet::turning(back) : 1);
}

QList<int> PdfFile::everyPage() const
{
    QList<int> pages;
    for (int page = 1; page <= pageCount(); page++) pages << page;
    return pages;
}

bool PdfFile::everyPageWhole(int percent, const Sheets &sheets, const Sides &sides, const QList<int> &printing) const
{
    // Draws the pages a few at a time first; the checks after only ask where the artwork is.
    std::vector<char> broken(size_t(printing.size()), 0);
    forEachIndex(int(printing.size()), PagesAtOnce, [&](int i) {
        try {
            if (canDraw(printing[i], percent)) inkOf(printing[i], percent);
        } catch (const PrintProblem &) {
            broken[size_t(i)] = 1;
        }
    });
    for (int i = 0; i < printing.size(); i++) {
        // A page that can't be drawn says why when it is on show; it doesn't decide the size of the others.
        if (broken[size_t(i)]) continue;
        if (!printsWhole(printing[i], percent, sheets[printing[i] - 1], sides)) return false;
    }
    return true;
}

bool PdfFile::needsShrinking(const Sheets &sheets, const Sides &sides, const QList<int> &printing) const
{
    return !everyPageWhole(100, sheets, sides, printing);
}

double PdfFile::estimatePercent(int page, const SheetSize &size) const
{
    auto [width, height] = pageSize(page);
    double drawable = LongestSide * 100.0 / std::max(width, height);
    int measured = canDraw(page, 100) ? 100 : std::max(1, int(std::floor(drawable)));
    std::shared_ptr<const Ink> ink = inkOf(page, measured);
    if (ink->isEmpty()) return std::min(100.0, drawable);

    // How far the artwork reaches from the middle of the page, and the printed area from the middle of the paper.
    QRect box = ink->box();
    double middleX = ink->width() / 2.0, middleY = ink->height() / 2.0;
    double left = middleX - box.left(), right = box.right() + 1 - middleX;
    double up = middleY - box.top(), down = box.bottom() + 1 - middleY;
    const Edges &margin = size.margin, &past = size.overrun;
    double printedLeft = std::max(margin.left - past.left, 0), printedTop = std::max(margin.top - past.top, 0);
    double printedRight = std::min(size.width + past.right - margin.right, size.width);
    double printedBottom = std::min(size.height + past.bottom - margin.bottom, size.height);
    double paperX = size.width / 2.0, paperY = size.height / 2.0;

    auto scale = [&](double l, double r, double u, double d) {
        double most = 1e9;
        if (l > 0) most = std::min(most, (paperX - printedLeft) / l);
        if (r > 0) most = std::min(most, (printedRight - paperX) / r);
        if (u > 0) most = std::min(most, (paperY - printedTop) / u);
        if (d > 0) most = std::min(most, (printedBottom - paperY) / d);
        return most;
    };
    // Upright, turned clockwise and turned counterclockwise, as Ink::anyIn turns.
    double best = std::max({scale(left, right, up, down), scale(down, up, left, right), scale(up, down, right, left)});
    return std::min(best * measured, drawable);
}

int PdfFile::shrinkPercent(const Sheets &sheets, const Sides &sides, const QList<int> &printing) const
{
    QList<int> others;
    for (int page = 1; page <= pageCount(); page++) others << sides.value(page);
    QList<int> sorted = printing;
    std::sort(sorted.begin(), sorted.end());
    QPair<QPair<Sheets, QList<int>>, QList<int>> key({sheets, others}, sorted);
    {
        QMutexLocker locker(&m_inkLock);
        auto known = m_percents.constFind(key);
        if (known != m_percents.constEnd()) return *known;
    }
    int percent = 100;
    if (needsShrinking(sheets, sides, sorted)) {
        double guess = 99;
        for (int page : sorted) {
            try {
                guess = std::min(guess, estimatePercent(page, sheets[page - 1].side(isBack(sides, page))));
            } catch (const PrintProblem &) {
                // A page that can't be drawn says why when it is on show.
            }
        }
        // The guess goes by the artwork's outline, and is usually right or a step off: drawing at a size
        // can add or drop a dot at an edge, and the front and back of a sheet turn together. Pages are
        // drawn to find the percentage at which every page fits and one more doesn't, starting next to
        // the guess and halving the distance after.
        int guessed = std::clamp(int(std::floor(guess)), 1, 99);
        int fits = 0, cut = 100;  // known so far: every page fits at fits (0: none known), some page is cut at cut
        if (everyPageWhole(guessed, sheets, sides, sorted)) {
            fits = guessed;
            if (guessed + 1 < cut && !everyPageWhole(guessed + 1, sheets, sides, sorted)) cut = guessed + 1;
        } else {
            cut = guessed;
            if (guessed > 1 && everyPageWhole(guessed - 1, sheets, sides, sorted)) fits = guessed - 1;
        }
        while (cut - fits > 1) {
            int middle = (fits + cut) / 2;
            if (everyPageWhole(middle, sheets, sides, sorted)) fits = middle;
            else cut = middle;
        }
        percent = std::max(fits, 1);
    }
    QMutexLocker locker(&m_inkLock);
    m_percents.insert(key, percent);
    return percent;
}

std::optional<QString> PdfFile::sizeNote(const SheetKey &key, bool turned) const
{
    auto [width, height] = pageSize(key.page);
    if (key.percent >= 100 && Sheet::fits(inDots(width), inDots(height), key.size)) return std::nullopt;
    return Advice::sizeNote(key.page, width, height, key.size.name, turned, key.percent, pageCount() == 1);
}

SheetKey PdfFile::simplify(SheetKey key) const
{
    key.trim = Trim::middle();
    // Only a sheet printed on both sides has a back to move; its front goes by the back when the pages turn.
    if (!key.back && !key.otherSide) key.size.backShift = {};
    return key;
}

DrawnPage PdfFile::drawNow(const SheetKey &key) const
{
    Dots dots = renderKeepingInk(key.page, key.percent);
    bool turn = turns(key.page, key.percent, key.size, key.back, key.otherSide);
    return Sheet::place(std::move(dots), key.size, key.back, turn);
}
