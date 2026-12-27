#include "advice.h"

#include "et8550.h"
#include "fit.h"
#include "pdffile.h"
#include "profiles.h"

#include <QHash>
#include <QStringList>
#include <algorithm>

namespace Advice {

namespace {

/// A list read out: "A", "A and B", "A, B and C".
QString spoken(const QStringList &items)
{
    if (items.size() < 2) return items.value(0);
    return QStringList(items.mid(0, items.size() - 1)).join(", ") + " and " + items.last();
}

} // namespace

QString number(double value)
{
    QString text = QString::number(value, 'f', 2);
    while (text.contains('.') && (text.endsWith('0') || text.endsWith('.'))) text.chop(1);
    return text;
}

QString sizeNote(int page, double width, double height, const QString &paper, bool turned, int percent, bool onlyPage)
{
    QString size = QString("Page %1 is %2 x %3 in").arg(page).arg(number(width), number(height));
    if (percent >= 100) {
        return turned ? QString("%1, and will print turned on its side, at exact size in the middle of the %2 paper chosen in Print settings.").arg(size, paper)
                      : QString("%1, and will print at exact size in the middle of the %2 paper chosen in Print settings.").arg(size, paper);
    }
    if (onlyPage) {
        return turned
            ? QString("%1, and will print at %2% of its size, turned on its side, in the middle of the %3 paper chosen in Print settings.").arg(size).arg(percent).arg(paper)
            : QString("%1, and will print at %2% of its size in the middle of the %3 paper chosen in Print settings.").arg(size).arg(percent).arg(paper);
    }
    QString every = QString("Every page of the PDF will print at %1% of its size.").arg(percent);
    return turned ? QString("%1 %2, and will print turned on its side in the middle of the %3 paper chosen in Print settings.").arg(every, size, paper)
                  : QString("%1 %2, and will print in the middle of the %3 paper chosen in Print settings.").arg(every, size, paper);
}

namespace {

/// The most spans of pages and single pages named, so that the words stay short however long the PDF is.
constexpr int MostNamed = 8;
/// The most page sizes named.
constexpr int MostSizes = 4;

/// "1", "1 and 2", "1 to 4 and 6", "1, 3, 5, 7, 9, 11, 13 and 20 more", in the order given.
QString spans(const QList<int> &pages)
{
    QStringList parts;
    QList<int> before;  // how many pages come before each part
    for (int i = 0; i < pages.size();) {
        int end = i;
        while (end + 1 < pages.size() && pages[end + 1] == pages[end] + 1) end++;
        if (end - i >= 2) {
            parts << QString("%1 to %2").arg(pages[i]).arg(pages[end]);
            before << i;
        } else {
            for (int k = i; k <= end; k++) {
                parts << QString::number(pages[k]);
                before << k;
            }
        }
        i = end + 1;
    }
    if (parts.size() > MostNamed) {
        int more = int(pages.size()) - before[MostNamed - 1];
        parts = parts.mid(0, MostNamed - 1);
        parts << QString("%1 more").arg(more);
    }
    return spoken(parts);
}

/// "Page 1", "Pages 1 and 2", "Pages 1 to 4 and 6".
QString pagesNamed(const QList<int> &pages) { return QString(pages.size() == 1 ? "Page %1" : "Pages %1").arg(spans(pages)); }

/// The pages' sizes, grouped: "Page 1 is 8 x 30 in", "Every page is 11 x 8.5 in", "Pages 1 and 2 are 11 x
/// 8.5 in, and page 3 is 8.5 x 11 in".
QString sizesOf(const QList<int> &pages, const PdfFile &file)
{
    QStringList order;
    QHash<QString, QList<int>> bySize;
    for (int page : pages) {
        auto [width, height] = file.pageSize(page);
        QString size = QString("%1 x %2 in").arg(number(width), number(height));
        if (!bySize.contains(size)) order << size;
        bySize[size] << page;
    }
    if (order.size() == 1 && pages.size() > 1 && pages.size() == file.pageCount())
        return QString("Every page is %1").arg(order[0]);
    QStringList groups;
    int named = 0;
    for (const QString &size : order) {
        if (order.size() > MostSizes && groups.size() == MostSizes - 1) {
            groups << QString("%1 more pages are other sizes").arg(pages.size() - named);
            break;
        }
        const QList<int> &these = bySize[size];
        named += int(these.size());
        groups << QString("%1 %2 %3").arg(pagesNamed(these), these.size() == 1 ? "is" : "are", size);
    }
    for (int i = 1; i < groups.size(); i++) groups[i][0] = groups[i][0].toLower();
    if (groups.size() == 1) return groups[0];
    return QStringList(groups.mid(0, groups.size() - 1)).join(", ") + ", and " + groups.last();
}

} // namespace

FitWords fitWords(const Fit::Report &report, const PdfFile &file, const Profile &settings)
{
    QString paper = settings.sheet().name;
    struct Cause {
        QString headline;
        QString line;
    };
    QList<Cause> causes;
    if (!report.tooLong.isEmpty()) {
        const QList<int> &pages = report.tooLong;
        bool one = pages.size() == 1;
        QString sizes = sizesOf(pages, file);
        bool oneSize = !sizes.contains(", and ");
        causes.append({QString("%1 %2 too long to print at %3 true size").arg(pagesNamed(pages), one ? "is" : "are", one ? "its" : "their"),
            oneSize ? QString("%1, and pages longer than %2 inches print only with Shrink pages to fit the paper turned on.")
                          .arg(sizes).arg(PdfFile::LongestSide)
                    : QString("%1. Pages longer than %2 inches print only with Shrink pages to fit the paper turned on.")
                          .arg(sizes).arg(PdfFile::LongestSide)});
    }
    if (!report.bigger.isEmpty()) {
        const QList<int> &pages = report.bigger;
        QString who = pages.size() > 1 && pages.size() == file.pageCount() ? QString("The PDF's pages are")
            : pages.size() == 1                                            ? QString("%1 is").arg(pagesNamed(pages))
                                                                           : QString("%1 are").arg(pagesNamed(pages));
        causes.append({QString("%1 bigger than the %2 paper chosen in Print settings").arg(who, paper),
            QString("%1. Artwork that doesn't fit on the %2 paper will be cut off.").arg(sizesOf(pages, file), paper)});
    }
    if (!report.thickStrip.isEmpty()) {
        const QList<int> &pages = report.thickStrip;
        causes.append({QString("%1 %2 artwork where thick paper can't print").arg(pagesNamed(pages), pages.size() == 1 ? "has" : "have"),
            QString("With %1 chosen in Print settings, the bottom 20 mm (about 3/4 inch) of each sheet of paper stays white, so artwork "
                    "there will be cut off.").arg(Et8550::nameOf(Et8550::papers(), settings.paper))});
    }
    if (!report.edges.isEmpty()) {
        const QList<int> &pages = report.edges;
        bool one = pages.size() == 1;
        causes.append({QString("%1 %2 artwork to %3 edges, and Borderless is off in Print settings")
                           .arg(pagesNamed(pages), one ? "has" : "have", one ? "its" : "their"),
            "With borders, the printer leaves the outer 1/8 inch of each sheet of paper white, so artwork there will be cut off."});
    }
    FitWords words;
    if (causes.isEmpty()) return words;
    words.error = !report.tooLong.isEmpty();
    words.headline = causes[0].headline;
    words.line = causes[0].line;
    for (int i = 1; i < causes.size(); i++) words.others << QString("%1. %2").arg(causes[i].headline, causes[i].line);
    return words;
}

QString fixesHeading() { return "Ways to print all the artwork:"; }

QString sizeFixButton(const Fit::SizeFix &fix)
{
    if (!fix.changesBorderless) return QString("Change the paper size to %1").arg(fix.name);
    return fix.borderless ? QString("Change the paper size to %1 and turn on Borderless").arg(fix.name)
                          : QString("Change the paper size to %1 and turn off Borderless").arg(fix.name);
}

QString sizeFixEntry(const Fit::SizeFix &fix, bool recommended)
{
    QString entry = !fix.changesBorderless ? fix.name
        : fix.borderless                   ? QString("%1, with Borderless on").arg(fix.name)
                                           : QString("%1, with Borderless off").arg(fix.name);
    return recommended ? QString("%1 (recommended)").arg(entry) : entry;
}

QString borderlessButton() { return "Turn on Borderless"; }

QString groupsButton(const QList<Fit::Group> &groups)
{
    QStringList parts;
    for (const Fit::Group &group : groups) {
        QString paper = group.size.changesBorderless && group.size.borderless ? QString("%1 with Borderless on").arg(group.size.name)
            : group.size.changesBorderless                                     ? QString("%1 with Borderless off").arg(group.size.name)
                                                                               : group.size.name;
        QString pages = pagesNamed(group.pages);
        pages[0] = pages[0].toLower();
        parts << QString("%1 on %2").arg(pages, paper);
    }
    return QString("Print %1").arg(spoken(parts));
}

QString shrinkButton(int percent) { return QString("Turn on Shrink pages to fit the paper (%1%)").arg(percent); }

QString tooLong(int page, double width, double height)
{
    return QString("Page %1 is too long to print at its true size. Page %1 is %2 x %3 in, and pages longer than %4 "
                   "inches print only with Shrink pages to fit the paper turned on.")
        .arg(page)
        .arg(number(width), number(height))
        .arg(PdfFile::LongestSide);
}

QList<Unlisted> chosenUnlisted(const Profile &settings, const QSet<QString> &unlisted)
{
    using namespace Et8550;
    QList<Unlisted> chosen;
    if (unlisted.contains("MediaType=" + settings.paper))
        chosen.append({nameOf(papers(), settings.paper), "Choose another paper type."});

    SheetSize sheet = settings.sheet();
    if (unlisted.contains("PageSize=" + sheet.code)) {
        QString name = sheet.name;
        bool bordered = unlisted.contains("PageSize=" + settings.size);
        bool borderless = unlisted.contains("PageSize=T" + settings.size);
        if (bordered && borderless) chosen.append({name, "Choose another paper size."});
        else if (settings.borderless) chosen.append({name + ", borderless", "Choose another paper size, or turn off Borderless."});
        else if (isThick(settings.paper)) chosen.append({name + ", with borders", "Choose another paper size."});
        else chosen.append({name + ", with borders", "Choose another paper size, or turn on Borderless."});
    }
    if (unlisted.contains("InputSlot=" + settings.source))
        chosen.append({nameOf(sources(), settings.source), "Choose another paper source."});
    if (unlisted.contains("Ink=" + settings.ink)) chosen.append({nameOf(inks(), settings.ink), "Choose another ink."});
    return chosen;
}

QString unlistedChosen(const QList<Unlisted> &settings)
{
    if (settings.isEmpty()) return {};
    QStringList names, fixes;
    for (const Unlisted &setting : settings) {
        names << setting.name;
        fixes << setting.fix;
    }
    QString which = settings.size() == 1 ? QString("a setting that Epson's driver for the chosen printer doesn't list")
                                         : QString("settings that Epson's driver for the chosen printer doesn't list");
    return QString("The print settings include %1: %2. %3").arg(which, names.join("; "), fixes.join(' '));
}

QString unlistedBeforePrinting(const QList<Unlisted> &settings, const QList<int> &pages)
{
    if (settings.isEmpty()) return {};
    QStringList names, fixes;
    for (const Unlisted &setting : settings) {
        names << setting.name;
        fixes << setting.fix;
    }
    QString which = settings.size() == 1 ? QString("a setting that Epson's driver for the chosen printer doesn't list")
                                         : QString("settings that Epson's driver for the chosen printer doesn't list");
    QString whose = pages.isEmpty() ? QString("the print settings") : QString("the print settings for %1").arg(pageSpan(pages));
    QString fix = fixes.join(' ');
    fix[0] = fix[0].toLower();
    return QString("Printing is disabled, because %1 include %2: %3. To print, go back to Print settings and %4")
        .arg(whose, which, names.join("; "), fix);
}

QString pagesList(const QList<int> &pages) { return pagesNamed(pages); }

QString pageSpan(const QList<int> &pages)
{
    QList<int> sorted = pages;
    std::sort(sorted.begin(), sorted.end());
    return QString(sorted.size() == 1 ? "page %1" : "pages %1").arg(spans(sorted));
}

} // namespace Advice
