#include "et8550.h"

#include "profiles.h"

#include <QRegularExpression>

size_t qHash(const SheetSize &size, size_t seed)
{
    return qHashMulti(seed, size.code, size.width, size.height, size.margin.left, size.margin.top,
        size.margin.right, size.margin.bottom, size.overrun.left, size.overrun.top, size.overrun.right,
        size.overrun.bottom, size.backShift.right, size.backShift.down);
}

namespace Et8550 {

namespace {

/// The slot thick paper goes through can't print on the last 20 mm of a sheet. The driver doesn't
/// allow for that.
constexpr Edges ThickMargin{42, 42, 42, 283};

constexpr int LetterWidth = 3060;

const QString ThickPaper = "THICK";
const QString Grayscale = "MONO";

/// The sizes the driver prints but doesn't list for this printer.
const QStringList Unlisted{"11X14", "USB", "12X12"};

/// How far the driver has the printer run past the paper when borderless. Given a picture the size of
/// the paper, the driver stretches the picture that far by repeating every twentieth dot, which
/// roughens edges. Given one this much larger, the driver leaves it alone.
Edges pastTheEdges(const PaperSize &paper)
{
    int side = paper.width > LetterWidth ? 48 : 36;
    return {side, 42, side, 70};
}

template <typename List>
bool has(const List &choices, const QString &code)
{
    return std::any_of(choices.begin(), choices.end(), [&](const auto &choice) { return choice.code == code; });
}

} // namespace

const std::vector<Choice> &papers()
{
    static const std::vector<Choice> list{
        {"PLAIN_HIGH", "Plain paper, best"},
        {"PLAIN_NORMAL", "Plain paper, high"},
        {"PLAIN_DRAFT", "Plain paper, standard"},
        {"PMMATT_HIGH", "Epson Matte, high"},
        {"PMMATT_NORMAL", "Epson Matte, standard"},
        {"SFINE_HIGH", "Epson Photo Quality Ink Jet, high"},
        {"SFINE_NORMAL", "Epson Photo Quality Ink Jet, standard"},
        {"PLATINA_HIGH", "Epson Ultra Glossy, max"},
        {"PLATINA_NORMAL", "Epson Ultra Glossy, high"},
        {"PLATINA_DRAFT", "Epson Ultra Glossy, standard"},
        {"PMPHOTO_HIGH", "Epson Premium Glossy, high"},
        {"PMPHOTO_NORMAL", "Epson Premium Glossy, standard"},
        {"PSGLOS_HIGH", "Epson Premium Semigloss, high"},
        {"PSGLOS_NORMAL", "Epson Premium Semigloss, standard"},
        {"LCPP_HIGH", "Photo Paper Glossy, high"},
        {"LCPP_NORMAL", "Photo Paper Glossy, standard"},
        {ThickPaper + "1_HIGH", "Thick paper, 0.6 to 0.8 mm"},
        {ThickPaper + "2_HIGH", "Thick paper, 0.8 to 1.3 mm"},
    };
    return list;
}

/// The driver's code has a T in front when the size is borderless. The driver prints 11x14, 11x17 and
/// 12x12 but doesn't list them for this printer. It takes a code it doesn't know to mean A4.
const std::vector<PaperSize> &sizes()
{
    static const std::vector<PaperSize> list{
        {"4X6FULL", "4x6", 1440, 2160},
        {"2L", "5x7", 1800, 2522},  // the driver makes 5x7 paper a hair longer than 7 inches
        {"8x10", "8x10", 2880, 3600},
        {"Letter", "8.5x11 (Letter)", LetterWidth, 3960},
        {"Legal", "8.5x14 (Legal)", LetterWidth, 5040},
        {"11X14", "11x14", 3960, 5040},
        {"USB", "11x17 (Tabloid)", 3960, 6120},
        {"12X12", "12x12", 4320, 4320},
        {"A3+", "13x19 (Super B)", 4663, 6846},  // and 13x19 paper a hair narrower than 13 inches
        {"A4", "210x297 mm (A4)", 2976, 4209},
        {"A3", "297x420 mm (A3)", 4209, 5953},
    };
    return list;
}

const std::vector<Choice> &sources()
{
    static const std::vector<Choice> list{
        {RearFeed, "Rear paper feed"},
        {"Cassette1", "Cassette 1"},
        {"Cassette2", "Cassette 2"},
    };
    return list;
}

const Choice &thickSource()
{
    static const Choice slot{Automatic, "Rear paper feed slot"};
    return slot;
}

const std::vector<Choice> &inks()
{
    static const std::vector<Choice> list{
        {"COLOR", "Color"},
        {Grayscale, "Grayscale"},
    };
    return list;
}

bool hasPaper(const QString &code) { return has(papers(), code); }
bool hasSize(const QString &code) { return has(sizes(), code); }
bool hasSource(const QString &code) { return has(sources(), code); }
bool hasInk(const QString &code) { return has(inks(), code); }

bool holds(const QString &source, const QString &size)
{
    static const QStringList small{"4X6FULL", "2L"}, upToLetter{"4X6FULL", "2L", "8x10", "Letter", "A4"};
    if (source == "Cassette1") return small.contains(size);
    if (source == "Cassette2") return upToLetter.contains(size);
    return true;
}

bool isThick(const QString &paper) { return paper.startsWith(ThickPaper); }

bool isGrayscale(const QString &ink) { return ink == Grayscale; }

bool isThisModel(const QString &makeAndModel)
{
    static const QRegularExpression model(R"(\bET-8550\b)", QRegularExpression::CaseInsensitiveOption);
    return model.match(makeAndModel).hasMatch();
}

std::optional<QString> driverVersion(const QString &makeAndModel)
{
    static const QRegularExpression driver(
        QString(R"(\b%1\b(?:\s+(\d[\w.]*))?)").arg(QRegularExpression::escape(Driver)),
        QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatch match = driver.match(makeAndModel);
    if (!match.hasMatch()) return std::nullopt;
    return match.captured(1);
}

QSet<QString> notListed(const QHash<QString, QSet<QString>> &lists)
{
    QSet<QString> missing;
    auto check = [&](const QString &option, const QStringList &codes) {
        QSet<QString> listed = lists.value(option);
        for (const QString &code : codes)
            if (!listed.contains(code)) missing.insert(option + "=" + code);
    };
    QStringList codes;
    for (const Choice &paper : papers()) codes << paper.code;
    check("MediaType", codes);
    codes.clear();
    for (const PaperSize &size : sizes())
        if (!Unlisted.contains(size.code)) codes << size.code << "T" + size.code;
    check("PageSize", codes);
    codes.clear();
    for (const Choice &source : sources()) codes << source.code;
    check("InputSlot", codes);
    codes.clear();
    for (const Choice &ink : inks()) codes << ink.code;
    check("Ink", codes);
    return missing;
}

SheetSize sheetFor(const QString &paperType, const QString &size, bool borderless)
{
    const PaperSize &paper = *std::find_if(sizes().begin(), sizes().end(),
        [&](const PaperSize &choice) { return choice.code == size; });
    if (borderless) return {paper.name, "T" + size, paper.width, paper.height, {}, pastTheEdges(paper), {}};
    return {paper.name, size, paper.width, paper.height, isThick(paperType) ? ThickMargin : Margin, {}, {}};
}

QString loadBlank(const Profile &settings, int sheets)
{
    const QString &source = settings.source;
    QString size = settings.sheet().name;
    if (isThick(settings.paper)) {
        QString each = sheets == 1 ? QString("a blank sheet of %1 paper").arg(size)
                                   : QString("%1 blank sheets of %2 paper, one at a time,").arg(sheets).arg(size);
        return QString("Print first. When the printer asks for paper, put %1 in the rear paper feed slot, "
                       "printable side up.").arg(each);
    }
    QString paper = sheets == 1 ? QString("a blank sheet of %1 paper").arg(size)
                                : QString("at least %1 blank sheets of %2 paper").arg(sheets).arg(size);
    // The rear paper feed takes paper printable side up, the cassettes printable side down; short edge first in both.
    if (source == RearFeed)
        return QString("Load %1 in the rear paper feed, with the printable side facing you and a short edge first.").arg(paper);
    return QString("Load %1 in %2, with the printable side facing down and a short edge first.").arg(paper, nameOf(sources(), source));
}

QString turnOver(const Profile &settings, int front, int copies)
{
    bool one = copies == 1;
    QString printed = one ? QString("After page %1 has finished printing").arg(front)
                          : QString("After the %1 copies of page %2 have finished printing").arg(copies).arg(front);
    QString paper = one ? QString("the paper") : QString("the %1 sheets of paper").arg(copies);
    QString side = one ? "blank side" : "blank sides";
    QString place;
    if (isThick(settings.paper))
        place = QString("in the rear paper feed slot%1 when the printer asks for paper, with the %2 facing up")
                    .arg(one ? "" : ", one at a time,", side);
    else
        place = QString("in the rear paper feed, with the %1 facing you").arg(side);
    return QString("%1, put %2 back %3. The edge that went in first goes in first again.").arg(printed, paper, place);
}

QString nameOf(const std::vector<Choice> &choices, const QString &code)
{
    for (const Choice &choice : choices)
        if (choice.code == code) return choice.name;
    return code;
}

} // namespace Et8550
