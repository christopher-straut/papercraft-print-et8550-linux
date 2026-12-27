#include "profiles.h"

#include "commands.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <cmath>
#include <filesystem>
#include <system_error>

QStringList Profile::driverOptions() const
{
    // The driver's other settings go along at the driver's own defaults: otherwise CUPS fills in whatever was saved
    // for the printer outside the app, such as printing on both sides or stronger colors.
    return {"PageSize=" + sheet().code, "MediaType=" + paper, "InputSlot=" + source, "Ink=" + ink, "Duplex=None",
        "Brightness=0", "Contrast=0", "Saturation=0"};
}

Profile Profile::copy(const QString &newName) const
{
    Profile profile;
    profile.name = newName;
    profile.takeSettings(*this);
    return profile;
}

void Profile::takeSettings(const Profile &from)
{
    paper = from.paper;
    size = from.size;
    borderless = from.borderless;
    source = from.source;
    ink = from.ink;
}

bool Profile::sameSettings(const Profile &other) const
{
    return paper == other.paper && size == other.size && borderless == other.borderless && source == other.source
        && ink == other.ink;
}

void Profile::repair()
{
    Profile usual;
    if (!Et8550::hasPaper(paper)) paper = usual.paper;
    if (!Et8550::hasSize(size)) size = usual.size;
    // Automatic is for thick paper alone; any other paper set to it goes in the usual tray.
    if (!Et8550::hasSource(source)) source = usual.source;
    if (!Et8550::hasInk(ink)) ink = usual.ink;
    if (Et8550::isThick(paper)) {
        borderless = false;
        source = Et8550::Automatic;
    }
    // Paper too large for a cassette goes in the rear paper feed.
    if (!Et8550::holds(source, size)) source = Et8550::RearFeed;
}

const std::vector<BuiltInProfile> &builtInProfiles()
{
    static const std::vector<BuiltInProfile> list = [] {
        auto make = [](QString id, QString name, QString paper, QString size = "Letter", bool borderless = false,
                        QString source = Et8550::RearFeed) {
            Profile profile;
            profile.name = name;
            profile.paper = paper;
            profile.size = size;
            profile.borderless = borderless;
            profile.source = source;
            return BuiltInProfile{id, profile};
        };
        // The IDs never change. A profile with new settings keeps its ID; a profile for another paper gets a new one.
        return std::vector<BuiltInProfile>{
            make("luster-72-letter", "Luster 72 lb, 8.5x11 (Letter)", "PSGLOS_HIGH"),
            make("matte-66-letter", "Matte 66 lb, 8.5x11 (Letter)", "PMMATT_HIGH"),
            make("thin-glossy-30-letter", "Thin Glossy 30 lb, 8.5x11 (Letter)", "LCPP_HIGH"),
            make("satin-72-8x10", "Satin 72 lb, 8x10", "PSGLOS_HIGH", "8x10", true),
            make("satin-72-5x7", "Satin 72 lb, 5x7", "PSGLOS_HIGH", "2L", true),
            make("satin-72-4x6", "Satin 72 lb, 4x6", "PSGLOS_HIGH", "4X6FULL", true),
            make("luster-66-4x6", "Luster 66 lb, 4x6", "PSGLOS_HIGH", "4X6FULL", true),
            make("plain-letter", "Plain, 8.5x11 (Letter)", "PLAIN_NORMAL", "Letter", false, "Cassette2"),
        };
    }();
    return list;
}

namespace {

QJsonObject toJson(const Profile &profile)
{
    return {
        {"Name", profile.name},
        {"Paper", profile.paper},
        {"Size", profile.size},
        {"Borderless", profile.borderless},
        {"Source", profile.source},
        {"Ink", profile.ink},
        {"BuiltIn", profile.builtIn},
        {"Edited", profile.edited},
    };
}

Profile fromJson(const QJsonObject &json)
{
    Profile profile;
    profile.name = json.value("Name").toString();
    profile.paper = json.value("Paper").toString(profile.paper);
    profile.size = json.value("Size").toString(profile.size);
    profile.borderless = json.value("Borderless").toBool(profile.borderless);
    profile.source = json.value("Source").toString(profile.source);
    profile.ink = json.value("Ink").toString(profile.ink);
    profile.builtIn = json.value("BuiltIn").toString();
    profile.edited = json.value("Edited").toBool();
    return profile;
}

} // namespace

QJsonObject profileToJson(const Profile &profile) { return toJson(profile); }

Profile profileFromJson(const QJsonObject &json) { return fromJson(json); }

QString SavedSettings::filePath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
        + "/papercraft-print-et8550/profiles.json";
}

SavedSettings SavedSettings::load(QString &problem, const std::vector<BuiltInProfile> &builtIns)
{
    problem.clear();
    QByteArray text;
    QFile file(filePath());
    // A file that can't be read is set aside, so saving the settings never writes over it.
    auto startAgain = [&] {
        QString aside = filePath() + ".damaged";
        SavedSettings fresh = read({}, builtIns);
        std::error_code failed;
        std::filesystem::rename(QFile::encodeName(filePath()).toStdString(), QFile::encodeName(aside).toStdString(), failed);
        problem = "The app couldn't read your saved profiles and settings, so it started with the built-in ones.";
        if (failed) fresh.cantSave = QString::fromLocal8Bit(failed.message().c_str());
        else problem += QString(" Your old file is still on this computer, at %1.").arg(aside);
        return fresh;
    };
    if (file.exists()) {
        if (file.open(QIODevice::ReadOnly)) text = file.readAll();
        if (!file.isOpen() || file.error() != QFileDevice::NoError) {
            file.close();
            return startAgain();
        }
        file.close();
    }
    try {
        return read(text, builtIns);
    } catch (const PrintProblem &) {
        return startAgain();
    }
}

SavedSettings SavedSettings::read(const QByteArray &text, const std::vector<BuiltInProfile> &builtIns)
{
    SavedSettings saved;
    bool hasCurrent = false;
    if (!text.trimmed().isEmpty()) {
        QJsonParseError error;
        QJsonDocument document = QJsonDocument::fromJson(text, &error);
        if (error.error != QJsonParseError::NoError || !document.isObject())
            throw PrintProblem("The saved profiles could not be read.");
        QJsonObject json = document.object();
        for (const QJsonValue &value : json.value("Profiles").toArray())
            saved.profiles.push_back(fromJson(value.toObject()));
        saved.selected = json.value("Selected").toInt();
        if (json.value("Current").isObject()) {
            saved.current = fromJson(json.value("Current").toObject());
            saved.current.builtIn.clear();
            saved.current.edited = false;
            hasCurrent = true;
        }
        saved.bothSides = json.value("BothSides").toBool();
        saved.folder = json.value("Folder").toString();
        saved.printer = json.value("Printer").toString();
        saved.driverNoted = json.value("DriverNoted").toString();
        for (const QJsonValue &value : json.value("RemovedBuiltIns").toArray())
            if (!value.toString().isEmpty()) saved.removedBuiltIns << value.toString();
        const QJsonObject offsets = json.value("BackOffsets").toObject();
        for (auto each = offsets.begin(); each != offsets.end(); ++each) {
            if (!Et8550::hasSource(each.key()) && each.key() != Et8550::Automatic) continue;
            QJsonObject mm = each.value().toObject();
            auto tenths = [&](const char *name) { return int(std::lround(std::clamp(mm.value(name).toDouble(), -100.0, 100.0) * 10)); };
            BackOffset offset = BackOffset{tenths("Sideways"), tenths("Lengthwise")}.limited();
            if (!offset.isNone()) saved.backOffsets.insert(each.key(), offset);
        }
        double tolerance = json.value("BackTolerance").toDouble(Alignment::UsualTolerance / 10.0);
        saved.backTolerance = std::clamp(int(std::lround(std::clamp(tolerance, 0.0, 100.0) * 10)), Alignment::LeastTolerance, Alignment::MostTolerance);
    }
    saved.repair();
    saved.takeBuiltIns(builtIns, hasCurrent);
    saved.current.repair();
    return saved;
}

QByteArray SavedSettings::toJson() const
{
    QJsonArray list;
    for (const Profile &profile : profiles) list.append(::toJson(profile));
    QJsonObject offsets;  // in millimeters
    for (auto each = backOffsets.begin(); each != backOffsets.end(); ++each)
        offsets.insert(each.key(), QJsonObject{{"Sideways", each->sideways / 10.0}, {"Lengthwise", each->lengthwise / 10.0}});
    QJsonObject json{
        {"Profiles", list},
        {"Selected", selected},
        {"Current", ::toJson(current)},
        {"BothSides", bothSides},
        {"Folder", folder},
        {"Printer", printer},
        {"DriverNoted", driverNoted},
        {"RemovedBuiltIns", QJsonArray::fromStringList(removedBuiltIns)},
        {"BackOffsets", offsets},
        {"BackTolerance", backTolerance / 10.0},
    };
    return QJsonDocument(json).toJson(QJsonDocument::Indented);
}

void SavedSettings::save() const
{
    if (!cantSave.isEmpty()) throw PrintProblem(QString("The settings could not be saved. %1").arg(cantSave));
    QDir().mkpath(QFileInfo(filePath()).absolutePath());
    QSaveFile file(filePath());
    if (!file.open(QIODevice::WriteOnly) || file.write(toJson()) < 0 || !file.commit())
        throw PrintProblem(QString("The settings could not be saved. %1").arg(file.errorString()));
}

SheetSize SavedSettings::sheetOf(const Profile &settings) const
{
    SheetSize sheet = settings.sheet();
    sheet.backShift = backOffsets.value(settings.source).shift();
    return sheet;
}

void SavedSettings::takeBuiltIns(const std::vector<BuiltInProfile> &builtIns, bool keepCurrent)
{
    // A choice that points outside the list means no profile is chosen.
    if (selected < -1 || selected >= int(profiles.size())) selected = -1;
    bool follow = !keepCurrent || (selected >= 0 && current.sameSettings(profiles[size_t(selected)]));

    for (const BuiltInProfile &builtIn : builtIns) {
        if (removedBuiltIns.contains(builtIn.id)) continue;
        auto mine = std::find_if(profiles.begin(), profiles.end(),
            [&](const Profile &profile) { return profile.builtIn == builtIn.id; });
        if (mine == profiles.end()) {
            if (nameTaken(builtIn.profile.name, nullptr)) continue;
            Profile added = builtIn.profile;
            added.builtIn = builtIn.id;
            added.edited = false;
            profiles.push_back(added);
            continue;
        }
        if (mine->edited || nameTaken(builtIn.profile.name, &*mine)) continue;
        mine->name = builtIn.profile.name;
        mine->takeSettings(builtIn.profile);
    }

    // There is always a profile to choose: with every profile gone, the built-in ones come back. The app
    // always comes with built-in profiles.
    Q_ASSERT(!builtIns.empty());
    if (profiles.empty()) {
        removedBuiltIns.clear();
        for (const BuiltInProfile &builtIn : builtIns) {
            Profile added = builtIn.profile;
            added.builtIn = builtIn.id;
            profiles.push_back(added);
        }
        selected = keepCurrent ? -1 : 0;
    }
    // On a first start the first profile is chosen.
    if (!keepCurrent && selected < 0) selected = 0;
    if (follow && selected >= 0) current = profiles[size_t(selected)].copy("");
}

void SavedSettings::repair()
{
    std::erase_if(profiles, [](const Profile &profile) { return profile.name.trimmed().isEmpty(); });
    for (Profile &profile : profiles) profile.repair();
    current.repair();
}

bool SavedSettings::nameTaken(const QString &name, const Profile *apart) const
{
    return std::any_of(profiles.begin(), profiles.end(), [&](const Profile &profile) {
        return &profile != apart && profile.name.compare(name, Qt::CaseInsensitive) == 0;
    });
}
