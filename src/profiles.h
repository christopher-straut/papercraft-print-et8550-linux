#pragma once

#include "alignment.h"
#include "et8550.h"

#include <QByteArray>
#include <QJsonObject>
#include <QMap>
#include <QString>
#include <QStringList>
#include <vector>

/// Print settings for one kind of paper, saved under a name.
struct Profile {
    QString name;
    /// The driver's paper type: the Epson paper closest to this one.
    QString paper = "PMMATT_HIGH";
    QString size = "Letter";
    bool borderless = false;
    QString source = Et8550::RearFeed;
    QString ink = "COLOR";

    /// For a profile the app comes with, the profile's ID in the app; empty for a profile the person made.
    QString builtIn;
    /// Whether the person saved settings to this built-in profile or renamed it. A later version of the
    /// app updates a built-in profile only while this is false.
    bool edited = false;

    SheetSize sheet() const { return Et8550::sheetFor(paper, size, borderless); }

    /// The settings as the driver is given them, each as option=code.
    QStringList driverOptions() const;

    /// A profile of the person's own with these settings.
    Profile copy(const QString &newName) const;

    /// Takes the five settings of another profile, keeping this profile's name and identity.
    void takeSettings(const Profile &from);

    bool sameSettings(const Profile &other) const;

    /// Replaces any setting the driver doesn't know, and any it refuses together with thick paper.
    void repair();
};

/// A profile as the settings file holds it, and back.
QJsonObject profileToJson(const Profile &profile);
Profile profileFromJson(const QJsonObject &json);

/// A profile the app comes with. id never changes from version to version, so a later version can tell
/// which of the person's profiles came from it.
struct BuiltInProfile {
    QString id;
    Profile profile;
};

/// The profiles this version of the app comes with.
const std::vector<BuiltInProfile> &builtInProfiles();

/// Everything remembered between runs, kept in ~/.config/papercraft-print-et8550/profiles.json.
struct SavedSettings {
    std::vector<Profile> profiles;
    /// The profile chosen last, or -1 when none was: the print settings are then the person's own.
    int selected = 0;
    /// The print settings: what prints. Choosing a profile copies the profile's settings here, and the
    /// person can change them freely after.
    Profile current;
    /// Whether the layout chosen last was every page on both sides: a new PDF starts laid out that way.
    /// This depends on the PDF, so no profile holds it.
    bool bothSides = false;
    /// The folder of the last file opened.
    QString folder;
    /// The printer last chosen, by its name in CUPS.
    QString printer;
    /// The last version of Epson's driver the app said it wasn't checked with, so the note shows once for
    /// each version.
    QString driverNoted;
    /// The IDs of the built-in profiles the person deleted, which never come back.
    QStringList removedBuiltIns;
    /// How far the backs of sheets printed on both sides are moved to line up with the fronts, for each paper
    /// source, by the driver's code. A source missing moves nothing.
    QMap<QString, BackOffset> backOffsets;
    /// How far out of line a back may be, in tenths of a millimeter, when the app says how well backs line up.
    int backTolerance = Alignment::UsualTolerance;
    /// Why the settings can't be saved, or empty when they can: the settings file couldn't be read or set aside,
    /// and saving would write over it.
    QString cantSave;

    /// The sheet these settings print on, with the backs moved as kept for their paper source.
    SheetSize sheetOf(const Profile &settings) const;

    /// The settings from the last run, brought up to date with the built-in profiles. A file that can't
    /// be read is set aside, and problem says so; one that can't be set aside either is never written over.
    static SavedSettings load(QString &problem, const std::vector<BuiltInProfile> &builtIns = builtInProfiles());

    /// The settings a file holds, brought up to date with the built-in profiles. Empty text is a first
    /// start. Throws PrintProblem when the text isn't settings.
    static SavedSettings read(const QByteArray &text, const std::vector<BuiltInProfile> &builtIns);

    /// Writes a new file, then swaps it in, so a crash can't leave half a file. Throws PrintProblem.
    void save() const;

    QByteArray toJson() const;

    static QString filePath();

    /// Brings the profiles up to date with the built-in profiles of this version:
    /// - a built-in profile the person hasn't saved settings to or renamed takes this version's name
    ///   and settings;
    /// - a built-in profile the person saved settings to or renamed stays as it is;
    /// - a built-in profile the person deleted stays deleted;
    /// - a built-in profile new in this version is added at the end;
    /// - a built-in profile this version no longer has stays, as the person's own.
    /// Two profiles never share a name: a new built-in profile whose name the person already uses for
    /// another profile isn't added, and an unchanged one whose new name is in use isn't updated.
    /// keepCurrent says whether the print settings came from the file: when they match the chosen
    /// profile as it was, they follow the profile's update.
    void takeBuiltIns(const std::vector<BuiltInProfile> &builtIns, bool keepCurrent);

private:
    /// Drops profiles without a name, and replaces every code the driver doesn't know.
    void repair();
    bool nameTaken(const QString &name, const Profile *apart) const;
};
