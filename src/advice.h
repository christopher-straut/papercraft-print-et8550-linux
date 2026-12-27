#pragma once

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <optional>

struct Profile;
class PdfFile;
namespace Fit {
struct Report;
struct SizeFix;
struct Group;
}

/// The words the window shows about pages and paper: how a page sits on the paper, why artwork won't
/// print and how to print all of it, and which setting to change when the driver doesn't list a chosen one.
namespace Advice {

/// A length with at most two decimals, and no zeros at the end: 8.5, 11, 8.27.
QString number(double value);

/// What to say about a PDF page that isn't the size of the paper, or that prints smaller: width and
/// height in inches, paper the paper size's name, turned whether the page prints on its side, percent
/// how big the page prints, and onlyPage whether the PDF has just this page.
QString sizeNote(int page, double width, double height, const QString &paper, bool turned, int percent, bool onlyPage);

/// What the fit panel says: the headline, the line under it, and a line for each other cause.
struct FitWords {
    /// A page too long to print at its true size is an error; the other causes are warnings.
    bool error = false;
    QString headline;
    QString line;
    QStringList others;
};

/// The fit panel's words for a check of the pages that print, with these print settings.
FitWords fitWords(const Fit::Report &report, const PdfFile &file, const Profile &settings);

/// The heading over the fixes.
QString fixesHeading();
/// The button that changes the paper size.
QString sizeFixButton(const Fit::SizeFix &fix);
/// A paper size in the menu of paper sizes; the first is the recommended one.
QString sizeFixEntry(const Fit::SizeFix &fix, bool recommended);
QString borderlessButton();
/// The fix that prints the pages on different paper.
QString groupsButton(const QList<Fit::Group> &groups);
QString shrinkButton(int percent);

/// The error for a page too long to draw at its true size.
QString tooLong(int page, double width, double height);

/// A chosen setting that the driver doesn't list: the setting as the window names it, and what to do.
struct Unlisted {
    QString name;
    QString fix;

    bool operator==(const Unlisted &) const = default;
};

/// The chosen settings that a driver doesn't list, given the settings the driver doesn't list as
/// option=code.
QList<Unlisted> chosenUnlisted(const Profile &settings, const QSet<QString> &unlisted);

/// The error on the Print settings step while chosen settings aren't listed by the driver.
QString unlistedChosen(const QList<Unlisted> &settings);

/// The error on the Print step while the print settings for some pages aren't listed by the chosen
/// printer's driver. pages is empty when every page prints with the same print settings.
QString unlistedBeforePrinting(const QList<Unlisted> &settings, const QList<int> &pages);

/// "Page 1", "Pages 1 and 2", "Pages 1 to 4 and 6", in the order given. A long list ends with how many more pages
/// there are.
QString pagesList(const QList<int> &pages);

/// The pages in page order, with three or more that follow each other as a span: "page 5", "pages 1 to 4", "pages 1 to 4
/// and 6", "pages 1, 3 and 5".
QString pageSpan(const QList<int> &pages);

} // namespace Advice
