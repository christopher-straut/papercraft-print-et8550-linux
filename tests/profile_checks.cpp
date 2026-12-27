// The rules for profiles. The built-in profiles: a later version updates a built-in profile until the
// person saves settings to it, renames it or deletes it, adds the built-in profiles it brings, and never
// touches the person's own. The Edit profiles window: what New, Duplicate, Delete, renaming and changing
// settings do, how the window marks what isn't saved yet, and what Save writes. Each check of the
// built-in profiles makes up an earlier and a later version of the app's built-in profiles.

#include "commands.h"
#include "profileedits.h"
#include "profiles.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QTemporaryDir>
#include <QTest>

namespace {

BuiltInProfile builtIn(const QString &id, const QString &name, const QString &paper = "PMMATT_HIGH",
    const QString &size = "Letter", bool borderless = false)
{
    Profile profile;
    profile.name = name;
    profile.paper = paper;
    profile.size = size;
    profile.borderless = borderless;
    return {id, profile};
}

/// The built-in profiles of an earlier version.
std::vector<BuiltInProfile> earlier()
{
    return {builtIn("a", "A paper", "PMMATT_HIGH"), builtIn("b", "B paper, 4x6", "PSGLOS_HIGH", "4X6FULL", true)};
}

/// The app's next start: what was saved, read back with that version's built-in profiles.
SavedSettings restart(const SavedSettings &saved, const std::vector<BuiltInProfile> &builtIns)
{
    return SavedSettings::read(saved.toJson(), builtIns);
}

QStringList names(const SavedSettings &saved)
{
    QStringList list;
    for (const Profile &profile : saved.profiles) list << profile.name;
    return list;
}

const Profile *find(const SavedSettings &saved, const QString &name)
{
    for (const Profile &profile : saved.profiles)
        if (profile.name == name) return &profile;
    return nullptr;
}

/// The message for profiles with no name.
QString noName(int count)
{
    if (count == 1) return "The profiles can't be saved: 1 profile has no name. Give every profile a name.";
    return QString("The profiles can't be saved: %1 profiles have no name. Give every profile a name.").arg(count);
}

/// The message for a name used more than once.
QString named(int count, const QString &name)
{
    return QString("The profiles can't be saved: %1 profiles are named “%2”. Give each profile a unique name.")
        .arg(count)
        .arg(name);
}

Profile settings(const QString &paper, const QString &size = "Letter", bool borderless = false)
{
    Profile profile;
    profile.paper = paper;
    profile.size = size;
    profile.borderless = borderless;
    return profile;
}

// What the person does in the Edit profiles window, each saved on its own.

void changeSettingsOf(SavedSettings &saved, int index, const std::function<void(Profile &)> &change)
{
    ProfileEdits edits(saved);
    Profile next = edits.entries()[size_t(index)].profile;
    change(next);
    edits.setSettings(index, next);
    edits.applyTo(saved);
}

void renameProfile(SavedSettings &saved, int index, const QString &name)
{
    ProfileEdits edits(saved);
    edits.rename(index, name);
    edits.applyTo(saved);
}

void deleteProfile(SavedSettings &saved, int index)
{
    ProfileEdits edits(saved);
    edits.remove(index);
    edits.applyTo(saved);
}

void addOwn(SavedSettings &saved, const QString &name, const Profile &from)
{
    ProfileEdits edits(saved);
    int at = edits.addNew(from);
    edits.rename(at, name);
    edits.applyTo(saved);
}

} // namespace

class ProfileChecks : public QObject {
    Q_OBJECT

private slots:
    // ---- The first start, and starting again

    void firstStartGetsEveryBuiltInProfile()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        QCOMPARE(names(saved), (QStringList{"A paper", "B paper, 4x6"}));
        QCOMPARE(saved.profiles[0].builtIn, QString("a"));
        QCOMPARE(saved.profiles[1].builtIn, QString("b"));
        QVERIFY(!saved.profiles[0].edited && !saved.profiles[1].edited);
        QCOMPARE(saved.profiles[1].size, QString("4X6FULL"));
        QVERIFY(saved.profiles[1].borderless);
        QCOMPARE(saved.selected, 0);
        QVERIFY(saved.current.sameSettings(saved.profiles[0]));
        QVERIFY(saved.current.builtIn.isEmpty());
        QVERIFY(saved.removedBuiltIns.isEmpty());
    }

    void startingAgainChangesNothing()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        addOwn(saved, "Mine", settings("LCPP_HIGH"));
        changeSettingsOf(saved, 0, [](Profile &p) { p.paper = "SFINE_HIGH"; });
        renameProfile(saved, 1, "B renamed");
        deleteProfile(saved, 1);
        saved.selected = 0;
        saved.current.ink = "MONO";
        QByteArray before = saved.toJson();
        SavedSettings once = restart(saved, earlier());
        QCOMPARE(once.toJson(), before);
        QCOMPARE(restart(once, earlier()).toJson(), before);
    }

    // ---- Built-in profiles in a later version

    void untouchedBuiltInProfileTakesNewSettings()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        auto later = earlier();
        later[0].profile.paper = "PLATINA_HIGH";
        later[1].profile.borderless = false;
        later[1].profile.size = "2L";
        SavedSettings after = restart(saved, later);
        QCOMPARE(after.profiles[0].paper, QString("PLATINA_HIGH"));
        QCOMPARE(after.profiles[1].size, QString("2L"));
        QVERIFY(!after.profiles[1].borderless);
        QVERIFY(!after.profiles[0].edited);
        QCOMPARE(after.profiles[0].builtIn, QString("a"));
    }

    void untouchedBuiltInProfileTakesNewName()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        auto later = earlier();
        later[0].profile.name = "A paper, 8.5x11 (Letter)";
        SavedSettings after = restart(saved, later);
        QCOMPARE(names(after), (QStringList{"A paper, 8.5x11 (Letter)", "B paper, 4x6"}));
        QVERIFY(!after.profiles[0].edited);
    }

    void builtInProfileWithSavedSettingsStaysAsItIs()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        changeSettingsOf(saved, 0, [](Profile &p) { p.paper = "SFINE_HIGH"; });
        QVERIFY(saved.profiles[0].edited);
        QCOMPARE(saved.profiles[0].paper, QString("SFINE_HIGH"));
        QCOMPARE(saved.profiles[0].builtIn, QString("a"));
        auto later = earlier();
        later[0].profile.paper = "PLATINA_HIGH";
        later[0].profile.name = "A paper, new name";
        SavedSettings after = restart(saved, later);
        QCOMPARE(after.profiles[0].paper, QString("SFINE_HIGH"));
        QCOMPARE(after.profiles[0].name, QString("A paper"));
        QVERIFY(after.profiles[0].edited);
    }

    void renamedBuiltInProfileStaysAsItIs()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        renameProfile(saved, 1, "My 4x6");
        QVERIFY(saved.profiles[1].edited);
        auto later = earlier();
        later[1].profile.size = "2L";
        later[1].profile.name = "B paper, 5x7";
        SavedSettings after = restart(saved, later);
        QCOMPARE(after.profiles[1].name, QString("My 4x6"));
        QCOMPARE(after.profiles[1].size, QString("4X6FULL"));
        QCOMPARE(after.profiles[1].builtIn, QString("b"));
    }

    void deletedBuiltInProfileStaysDeleted()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        deleteProfile(saved, 0);
        QCOMPARE(saved.removedBuiltIns, QStringList{"a"});
        QCOMPARE(names(saved), QStringList{"B paper, 4x6"});
        SavedSettings same = restart(saved, earlier());
        QCOMPARE(names(same), QStringList{"B paper, 4x6"});
        auto later = earlier();
        later[0].profile.paper = "PLATINA_HIGH";
        later[0].profile.name = "A paper, improved";
        SavedSettings after = restart(restart(same, later), later);
        QCOMPARE(names(after), QStringList{"B paper, 4x6"});
        QCOMPARE(after.removedBuiltIns, QStringList{"a"});
    }

    void deletingTheSameBuiltInTwiceIsRememberedOnce()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        saved.removedBuiltIns << "a";
        saved.profiles.push_back(saved.profiles[0]);  // a second profile from "a", as an edited file might hold
        saved.profiles.back().name = "A copy";
        deleteProfile(saved, 0);
        QCOMPARE(saved.removedBuiltIns, QStringList{"a"});
    }

    void newBuiltInProfileIsAddedAtTheEnd()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        addOwn(saved, "Mine", settings("LCPP_HIGH"));
        saved.selected = 1;
        saved.current = saved.profiles[1].copy("");
        auto later = earlier();
        later.push_back(builtIn("c", "C paper, 8x10", "PSGLOS_HIGH", "8x10", true));
        SavedSettings after = restart(saved, later);
        QCOMPARE(names(after), (QStringList{"A paper", "B paper, 4x6", "Mine", "C paper, 8x10"}));
        QCOMPARE(after.profiles[3].builtIn, QString("c"));
        QVERIFY(!after.profiles[3].edited);
        QCOMPARE(after.selected, 1);
        QVERIFY(after.current.sameSettings(after.profiles[1]));
    }

    void newBuiltInProfileWhoseNameIsInUseIsNotAdded()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        addOwn(saved, "c PAPER, 8X10", settings("LCPP_HIGH"));
        auto later = earlier();
        later.push_back(builtIn("c", "C paper, 8x10", "PSGLOS_HIGH", "8x10", true));
        SavedSettings after = restart(restart(saved, later), later);
        QCOMPARE(names(after), (QStringList{"A paper", "B paper, 4x6", "c PAPER, 8X10"}));
        QVERIFY(after.profiles[2].builtIn.isEmpty());
        QCOMPARE(after.profiles[2].paper, QString("LCPP_HIGH"));
        // Once the name is free, the next start adds the built-in profile.
        renameProfile(after, 2, "My own 8x10");
        SavedSettings freed = restart(after, later);
        QCOMPARE(names(freed), (QStringList{"A paper", "B paper, 4x6", "My own 8x10", "C paper, 8x10"}));
    }

    void untouchedBuiltInProfileWhoseNewNameIsInUseStaysAsItIs()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        addOwn(saved, "A paper, improved", settings("LCPP_HIGH"));
        auto later = earlier();
        later[0].profile.name = "A paper, improved";
        later[0].profile.paper = "PLATINA_HIGH";
        SavedSettings after = restart(saved, later);
        QCOMPARE(after.profiles[0].name, QString("A paper"));
        QCOMPARE(after.profiles[0].paper, QString("PMMATT_HIGH"));
        QVERIFY(!after.profiles[0].edited);
        QCOMPARE(after.profiles[2].paper, QString("LCPP_HIGH"));
    }

    void builtInProfileALaterVersionDroppedStays()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        renameProfile(saved, 0, "Mine now");
        std::vector<BuiltInProfile> later{builtIn("c", "C paper")};
        SavedSettings after = restart(restart(saved, later), later);
        QCOMPARE(names(after), (QStringList{"Mine now", "B paper, 4x6", "C paper"}));
        QCOMPARE(after.profiles[1].builtIn, QString("b"));
        QCOMPARE(after.profiles[1].size, QString("4X6FULL"));
    }

    void ownProfilesAreNeverTouched()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        Profile mine = settings("SFINE_NORMAL", "A3", true);
        mine.ink = "MONO";
        addOwn(saved, "Mine", mine);
        auto later = earlier();
        for (BuiltInProfile &each : later) each.profile.paper = "PLATINA_DRAFT";
        later.push_back(builtIn("c", "C paper"));
        SavedSettings after = restart(saved, later);
        const Profile *kept = find(after, "Mine");
        QVERIFY(kept);
        QCOMPARE(kept->paper, QString("SFINE_NORMAL"));
        QCOMPARE(kept->size, QString("A3"));
        QVERIFY(kept->borderless);
        QCOMPARE(kept->ink, QString("MONO"));
        QVERIFY(kept->builtIn.isEmpty() && !kept->edited);
    }

    void withEveryProfileGoneTheBuiltInProfilesComeBack()
    {
        QJsonObject json{{"Profiles", QJsonArray()}, {"RemovedBuiltIns", QJsonArray{"a", "b"}}, {"Selected", 5}};
        SavedSettings saved = SavedSettings::read(QJsonDocument(json).toJson(), earlier());
        QCOMPARE(names(saved), (QStringList{"A paper", "B paper, 4x6"}));
        QVERIFY(saved.removedBuiltIns.isEmpty());
        QCOMPARE(saved.selected, 0);
        // Print settings in the file stay as they were, with no profile chosen.
        QJsonObject withSettings = json;
        withSettings.insert("Current", QJsonObject{{"Paper", "SFINE_HIGH"}});
        SavedSettings kept = SavedSettings::read(QJsonDocument(withSettings).toJson(), earlier());
        QCOMPARE(kept.selected, -1);
        QCOMPARE(kept.current.paper, QString("SFINE_HIGH"));
    }

    // ---- The print settings

    void printSettingsFollowAnUpdatedProfileWhenTheyMatchedTheProfile()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        auto later = earlier();
        later[0].profile.paper = "PLATINA_HIGH";
        SavedSettings after = restart(saved, later);
        QCOMPARE(after.current.paper, QString("PLATINA_HIGH"));
        QVERIFY(after.current.sameSettings(after.profiles[0]));
    }

    void printSettingsOfTheirOwnStay()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        saved.current.ink = "MONO";
        auto later = earlier();
        later[0].profile.paper = "PLATINA_HIGH";
        SavedSettings after = restart(saved, later);
        QCOMPARE(after.current.ink, QString("MONO"));
        QCOMPARE(after.current.paper, QString("PMMATT_HIGH"));
        QCOMPARE(after.profiles[0].paper, QString("PLATINA_HIGH"));
    }

    void printSettingsFromAnotherProfileStay()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        saved.selected = 1;
        saved.current = saved.profiles[1].copy("");
        auto later = earlier();
        later[0].profile.paper = "PLATINA_HIGH";
        SavedSettings after = restart(saved, later);
        QCOMPARE(after.selected, 1);
        QVERIFY(after.current.sameSettings(after.profiles[1]));
    }

    void printSettingsWithNoProfileChosenStay()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        saved.selected = -1;
        saved.current = saved.profiles[0].copy("");
        auto later = earlier();
        later[0].profile.paper = "PLATINA_HIGH";
        SavedSettings after = restart(saved, later);
        QCOMPARE(after.selected, -1);
        QCOMPARE(after.current.paper, QString("PMMATT_HIGH"));
    }

    void aChoiceOutsideTheListMeansNoProfileIsChosen()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        saved.selected = 7;
        QCOMPARE(restart(saved, earlier()).selected, -1);
        saved.selected = -3;
        QCOMPARE(restart(saved, earlier()).selected, -1);
    }

    // ---- The Edit profiles window

    void editsStartAsTheSavedProfiles()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        ProfileEdits edits(saved);
        QCOMPARE(edits.count(), 2);
        QVERIFY(!edits.hasChanges());
        QVERIFY(edits.summary().isEmpty());
        QVERIFY(edits.problem().isEmpty());
        QVERIFY(edits.marker(0).isEmpty());
        QVERIFY(!edits.isNew(0) && !edits.isChanged(0));
    }

    void newProfileStartsFromThePrintSettings()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        ProfileEdits edits(saved);
        Profile print = settings("THICK1_HIGH", "USB", true);  // thick paper can't be borderless
        print.source = "Cassette1";
        int at = edits.addNew(print);
        QCOMPARE(at, 2);
        const Profile &made = edits.entries()[2].profile;
        QCOMPARE(made.name, QString("New profile"));
        QCOMPARE(made.paper, QString("THICK1_HIGH"));
        QCOMPARE(made.size, QString("USB"));
        QVERIFY(!made.borderless);
        QCOMPARE(made.source, Et8550::Automatic);
        QVERIFY(made.builtIn.isEmpty());
        QVERIFY(edits.isNew(2) && !edits.isChanged(2));
        QCOMPARE(edits.marker(2), QString("(new)"));
        QCOMPARE(edits.addNew(print), 3);
        QCOMPARE(edits.entries()[3].profile.name, QString("New profile 2"));
        QCOMPARE(edits.newCount(), 2);
    }

    void duplicateCopiesTheProfileUnderAFreeName()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        ProfileEdits edits(saved);
        int first = edits.duplicate(1);
        const Profile &copy = edits.entries()[size_t(first)].profile;
        QCOMPARE(copy.name, QString("B paper, 4x6 (copy)"));
        QVERIFY(copy.sameSettings(edits.entries()[1].profile));
        QVERIFY(copy.builtIn.isEmpty() && !copy.edited);
        QCOMPARE(edits.entries()[size_t(edits.duplicate(1))].profile.name, QString("B paper, 4x6 (copy 2)"));
        QCOMPARE(edits.entries()[size_t(edits.duplicate(first))].profile.name, QString("B paper, 4x6 (copy) (copy)"));
        // A copy takes the settings as they are in the window, saved or not.
        edits.setSettings(0, settings("SFINE_HIGH"));
        QCOMPARE(edits.entries()[size_t(edits.duplicate(0))].profile.paper, QString("SFINE_HIGH"));
        QVERIFY(edits.problem().isEmpty());
    }

    void renamingMarksTheProfileChangedUntilTheNameIsBack()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        ProfileEdits edits(saved);
        edits.rename(0, "A, renamed");
        QVERIFY(edits.isChanged(0));
        QCOMPARE(edits.marker(0), QString("(changed)"));
        edits.rename(0, "A paper");
        QVERIFY(!edits.isChanged(0));
        QVERIFY(edits.marker(0).isEmpty());
        edits.rename(0, " A paper ");  // spaces at the ends don't count
        QVERIFY(!edits.isChanged(0));
        QVERIFY(!edits.hasChanges());
    }

    void changingSettingsMarksTheProfileChangedUntilTheSettingsAreBack()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        ProfileEdits edits(saved);
        Profile next = edits.entries()[0].profile;
        next.ink = "MONO";
        edits.setSettings(0, next);
        QVERIFY(edits.isChanged(0));
        QCOMPARE(edits.changedCount(), 1);
        next.ink = "COLOR";
        edits.setSettings(0, next);
        QVERIFY(!edits.isChanged(0));
        QVERIFY(!edits.hasChanges());
    }

    void onlyThickPaperLetsThePrinterPickTheTray()
    {
        // Papercraft paper goes in by hand: Automatic isn't in the list, and other paper set to it goes in the usual tray.
        for (const Choice &source : Et8550::sources()) QVERIFY(source.code != Et8550::Automatic);
        Profile plain = settings("PLAIN_NORMAL", "Letter", false);
        plain.source = Et8550::Automatic;
        plain.repair();
        QCOMPARE(plain.source, Profile().source);
        Profile board = settings("THICK1_HIGH", "Letter", false);
        board.repair();
        QCOMPARE(board.source, Et8550::Automatic);
        QCOMPARE(Et8550::thickSource().code, Et8550::Automatic);
        QCOMPARE(Et8550::thickSource().name, QString("Rear paper feed slot"));
        for (const BuiltInProfile &builtIn : builtInProfiles())
            if (!Et8550::isThick(builtIn.profile.paper)) QVERIFY2(Et8550::hasSource(builtIn.profile.source), qPrintable(builtIn.id));
    }

    void settingsAreRepairedInTheWindowToo()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        ProfileEdits edits(saved);
        edits.setSettings(1, settings("THICK2_HIGH", "4X6FULL", true));
        QVERIFY(!edits.entries()[1].profile.borderless);
        QCOMPARE(edits.entries()[1].profile.source, Et8550::Automatic);
    }

    void deletingCountsAndLeavesOneProfileAtLeast()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        ProfileEdits edits(saved);
        int made = edits.addNew(settings("LCPP_HIGH"));
        edits.remove(made);  // a profile made in the window and deleted again was never saved
        QCOMPARE(edits.deletedCount(), 0);
        QVERIFY(!edits.hasChanges());
        edits.remove(0);
        QCOMPARE(edits.deletedCount(), 1);
        QCOMPARE(edits.count(), 1);
        edits.remove(0);  // the last profile left can't be deleted
        QCOMPARE(edits.count(), 1);
        edits.remove(5);  // nothing there
        QCOMPARE(edits.count(), 1);
    }

    void summarySaysWhatIsNotSavedYet()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        ProfileEdits edits(saved);
        edits.addNew(settings("LCPP_HIGH"));
        QCOMPARE(edits.summary(), QString("Not saved yet: 1 new profile."));
        edits.addNew(settings("LCPP_HIGH"));
        QCOMPARE(edits.summary(), QString("Not saved yet: 2 new profiles."));
        edits.rename(0, "A, renamed");
        QCOMPARE(edits.summary(), QString("Not saved yet: 2 new profiles and 1 changed profile."));
        edits.rename(1, "B, renamed");
        QCOMPARE(edits.summary(), QString("Not saved yet: 2 new profiles and 2 changed profiles."));
        edits.remove(1);
        QCOMPARE(edits.summary(), QString("Not saved yet: 2 new profiles, 1 changed profile and 1 deleted profile."));
        edits.remove(0);
        QCOMPARE(edits.summary(), QString("Not saved yet: 2 new profiles and 2 deleted profiles."));

        ProfileEdits only(saved);
        only.remove(0);
        QCOMPARE(only.summary(), QString("Not saved yet: 1 deleted profile."));
        ProfileEdits changed(saved);
        changed.rename(1, "B, renamed");
        QCOMPARE(changed.summary(), QString("Not saved yet: 1 changed profile."));
    }

    void namesThatAreThereAndDifferentCanBeSaved()
    {
        ProfileEdits edits(SavedSettings::read({}, earlier()));
        for (int editing : {-1, 0, 1, 2}) QVERIFY(edits.problem(editing).isEmpty());
        edits.rename(0, "B paper, 4x6 2");
        QVERIFY(edits.problem().isEmpty());
    }

    void oneProfileWithoutANameIsCounted()
    {
        ProfileEdits edits(SavedSettings::read({}, earlier()));
        edits.rename(0, "   ");
        for (int editing : {-1, 0, 1})
            QCOMPARE(edits.problem(editing), noName(1));
        edits.rename(0, "A paper");
        QVERIFY(edits.problem().isEmpty());
    }

    void severalProfilesWithoutNamesAreCounted()
    {
        ProfileEdits edits(SavedSettings::read({}, earlier()));
        int third = edits.addNew(settings("PMMATT_HIGH"));
        int fourth = edits.addNew(settings("PMMATT_HIGH"));
        edits.rename(0, "");
        edits.rename(1, " ");
        QCOMPARE(edits.problem(), noName(2));
        edits.rename(third, "");
        QCOMPARE(edits.problem(), noName(3));
        edits.rename(fourth, "\t");
        for (int editing : {-1, 0, third})
            QCOMPARE(edits.problem(editing), noName(4));
        edits.rename(fourth, "D");
        QCOMPARE(edits.problem(), noName(3));
        edits.rename(third, "C");
        QCOMPARE(edits.problem(), noName(2));
        edits.rename(1, "B");
        QCOMPARE(edits.problem(), noName(1));
        edits.rename(0, "A");
        QVERIFY(edits.problem().isEmpty());
    }

    void missingNamesComeBeforeARepeatedName()
    {
        ProfileEdits edits(SavedSettings::read({}, earlier()));
        int third = edits.addNew(settings("PMMATT_HIGH"));
        edits.rename(0, "B PAPER, 4X6");
        edits.rename(third, "");
        QCOMPARE(edits.problem(0), noName(1));
        edits.rename(1, "");
        QCOMPARE(edits.problem(0), noName(2));
        edits.rename(1, "B paper, 4x6");
        edits.rename(third, "C");
        QCOMPARE(edits.problem(0), named(2, "B PAPER, 4X6"));
    }

    void aRepeatedNameIsCounted()
    {
        ProfileEdits edits(SavedSettings::read({}, earlier()));
        int third = edits.addNew(settings("PMMATT_HIGH"));
        int fourth = edits.addNew(settings("PMMATT_HIGH"));
        edits.rename(0, "B paper, 4x6");
        QCOMPARE(edits.problem(), named(2, "B paper, 4x6"));
        edits.rename(third, "b paper, 4x6");
        QCOMPARE(edits.problem(), named(3, "B paper, 4x6"));
        edits.rename(fourth, "  B Paper, 4X6  ");
        QCOMPARE(edits.problem(), named(4, "B paper, 4x6"));
        edits.rename(fourth, "D");
        QCOMPARE(edits.problem(), named(3, "B paper, 4x6"));
        edits.rename(third, "C");
        QCOMPARE(edits.problem(), named(2, "B paper, 4x6"));
        edits.rename(0, "A");
        QVERIFY(edits.problem().isEmpty());
    }

    void aRepeatedNameIsSpelledAsInTheNameField()
    {
        ProfileEdits edits(SavedSettings::read({}, earlier()));
        int third = edits.addNew(settings("PMMATT_HIGH"));
        edits.rename(0, "  b PAPER, 4X6 ");
        edits.rename(third, "B PAPER, 4x6");
        QCOMPARE(edits.problem(), named(3, "b PAPER, 4X6"));
        QCOMPARE(edits.problem(0), named(3, "b PAPER, 4X6"));
        QCOMPARE(edits.problem(1), named(3, "B paper, 4x6"));
        QCOMPARE(edits.problem(third), named(3, "B PAPER, 4x6"));
    }

    void editingAProfileWhoseNameIsFreeSpellsTheRepeatedNameAsTheListFirstHasIt()
    {
        ProfileEdits edits(SavedSettings::read({}, earlier()));
        int third = edits.addNew(settings("PMMATT_HIGH"));
        edits.rename(1, "a PAPER");
        for (int editing : {third, -1, edits.count(), -5})
            QCOMPARE(edits.problem(editing), named(2, "A paper"));
    }

    void twoRepeatedNamesShowTheOneInTheNameFieldFirst()
    {
        ProfileEdits edits(SavedSettings::read({}, earlier()));
        int third = edits.addNew(settings("PMMATT_HIGH"));
        int fourth = edits.addNew(settings("PMMATT_HIGH"));
        int fifth = edits.addNew(settings("PMMATT_HIGH"));
        edits.rename(0, "X");
        edits.rename(third, "x");
        edits.rename(1, "Y");
        edits.rename(fourth, "y");
        edits.rename(fifth, "Y ");
        QCOMPARE(edits.problem(), named(2, "X"));
        QCOMPARE(edits.problem(third), named(2, "x"));
        QCOMPARE(edits.problem(1), named(3, "Y"));
        QCOMPARE(edits.problem(fourth), named(3, "y"));
        edits.rename(fourth, "Z");
        edits.rename(fifth, "W");
        QCOMPARE(edits.problem(fourth), named(2, "X"));
        QCOMPARE(edits.problem(1), named(2, "X"));
        edits.rename(third, "V");
        QVERIFY(edits.problem(third).isEmpty());
    }

    void savingWritesTheProfilesAndWhatChanged()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        addOwn(saved, "Mine", settings("LCPP_HIGH"));
        saved.selected = 2;
        saved.current = saved.profiles[2].copy("");
        saved.current.ink = "MONO";
        Profile print = saved.current;

        ProfileEdits edits(saved);
        edits.rename(1, "  B, renamed  ");
        Profile mine = edits.entries()[2].profile;
        mine.size = "A4";
        edits.setSettings(2, mine);
        int copy = edits.duplicate(1);
        edits.remove(0);
        edits.applyTo(saved);

        QCOMPARE(names(saved), (QStringList{"B, renamed", "Mine", "B, renamed (copy)"}));
        QCOMPARE(copy, 3);
        QVERIFY(saved.profiles[0].edited);  // a renamed built-in profile is the person's own now
        QCOMPARE(saved.profiles[0].builtIn, QString("b"));
        QVERIFY(saved.profiles[1].builtIn.isEmpty() && !saved.profiles[1].edited);
        QCOMPARE(saved.profiles[1].size, QString("A4"));
        QVERIFY(saved.profiles[2].builtIn.isEmpty() && !saved.profiles[2].edited);
        QCOMPARE(saved.removedBuiltIns, QStringList{"a"});
        QCOMPARE(saved.selected, 1);  // the chosen profile stays chosen where the profile is now
        QVERIFY(saved.current.sameSettings(print));  // the print settings stay as they were
        QCOMPARE(saved.current.ink, QString("MONO"));
    }

    void savingLeavesAnUntouchedBuiltInProfileUpdatable()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        ProfileEdits edits(saved);
        edits.rename(0, "A, renamed");
        edits.rename(0, "A paper");
        edits.addNew(settings("LCPP_HIGH"));
        edits.applyTo(saved);
        QVERIFY(!saved.profiles[0].edited);
        auto later = earlier();
        later[0].profile.paper = "PLATINA_HIGH";
        QCOMPARE(restart(saved, later).profiles[0].paper, QString("PLATINA_HIGH"));
    }

    void deletingTheChosenProfileLeavesNoProfileChosen()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        saved.selected = 1;
        saved.current = saved.profiles[1].copy("");
        Profile print = saved.current;
        deleteProfile(saved, 1);
        QCOMPARE(saved.selected, -1);
        QVERIFY(saved.current.sameSettings(print));
        QCOMPARE(restart(saved, earlier()).selected, -1);
    }

    void deletingTheirOwnProfileIsNotRemembered()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        addOwn(saved, "Mine", settings("LCPP_HIGH"));
        deleteProfile(saved, 2);
        QVERIFY(saved.removedBuiltIns.isEmpty());
    }

    void anEditedBuiltInProfileStaysEdited()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        renameProfile(saved, 1, "B, renamed");
        QVERIFY(saved.profiles[1].edited);
        renameProfile(saved, 1, "B paper, 4x6");  // the original name again: still the person's own
        QVERIFY(saved.profiles[1].edited);
    }

    // ---- The settings file

    void everythingSavedIsReadBack()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        addOwn(saved, "Mine", settings("LCPP_HIGH"));
        renameProfile(saved, 0, "A renamed");
        deleteProfile(saved, 1);
        saved.selected = 1;
        saved.current = saved.profiles[1].copy("");
        saved.current.ink = "MONO";
        saved.bothSides = true;
        saved.folder = "/home/someone/Papercraft";
        saved.printer = "ET-8550_EpsonDriver";
        saved.driverNoted = "1.2.50";
        SavedSettings back = SavedSettings::read(saved.toJson(), earlier());
        QCOMPARE(names(back), (QStringList{"A renamed", "Mine"}));
        QCOMPARE(back.profiles[0].builtIn, QString("a"));
        QVERIFY(back.profiles[0].edited);
        QVERIFY(back.profiles[1].builtIn.isEmpty());
        QCOMPARE(back.removedBuiltIns, QStringList{"b"});
        QCOMPARE(back.selected, 1);
        QCOMPARE(back.current.ink, QString("MONO"));
        QVERIFY(back.bothSides);
        QCOMPARE(back.folder, QString("/home/someone/Papercraft"));
        QCOMPARE(back.printer, QString("ET-8550_EpsonDriver"));
        QCOMPARE(back.driverNoted, QString("1.2.50"));
    }

    void unknownSettingsAreRepaired()
    {
        Profile odd = settings("NOT_A_PAPER", "NOT_A_SIZE");
        odd.name = "Odd";
        odd.source = "NOT_A_TRAY";
        odd.ink = "NOT_AN_INK";
        Profile board = settings("THICK2_HIGH", "Letter", true);
        board.name = "Board";
        board.source = "Cassette1";
        SavedSettings saved = SavedSettings::read({}, earlier());
        saved.profiles.push_back(odd);
        saved.profiles.push_back(board);
        SavedSettings after = restart(saved, earlier());
        Profile usual;
        const Profile *fixed = find(after, "Odd");
        QCOMPARE(fixed->paper, usual.paper);
        QCOMPARE(fixed->size, usual.size);
        QCOMPARE(fixed->source, usual.source);
        QCOMPARE(fixed->ink, usual.ink);
        const Profile *thick = find(after, "Board");
        QVERIFY(!thick->borderless);
        QCOMPARE(thick->source, Et8550::Automatic);
    }

    void profilesWithoutNamesAreDropped()
    {
        QJsonObject blank{{"Name", "  "}, {"Paper", "PMMATT_HIGH"}};
        QJsonObject json{{"Profiles", QJsonArray{blank}}};
        SavedSettings saved = SavedSettings::read(QJsonDocument(json).toJson(), earlier());
        QCOMPARE(names(saved), (QStringList{"A paper", "B paper, 4x6"}));
    }

    void textThatIsNotSettingsIsRefused()
    {
        QVERIFY_THROWS_EXCEPTION(PrintProblem, SavedSettings::read("{ not settings", earlier()));
        QVERIFY_THROWS_EXCEPTION(PrintProblem, SavedSettings::read("[1, 2]", earlier()));
    }

    void savingAndLoadingUseTheSettingsFile()
    {
        QTemporaryDir folder;
        qputenv("XDG_CONFIG_HOME", folder.path().toUtf8());
        QString problem;
        SavedSettings first = SavedSettings::load(problem, earlier());
        QVERIFY(problem.isEmpty());
        QCOMPARE(names(first), (QStringList{"A paper", "B paper, 4x6"}));
        QVERIFY(SavedSettings::filePath().startsWith(folder.path()));
        renameProfile(first, 0, "Kept");
        first.save();
        SavedSettings second = SavedSettings::load(problem, earlier());
        QCOMPARE(second.toJson(), first.toJson());

        // A damaged file is set aside, and the app starts as if for the first time.
        QFile file(SavedSettings::filePath());
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("{ damaged");
        file.close();
        SavedSettings fresh = SavedSettings::load(problem, earlier());
        QVERIFY(problem.contains("profiles.json.damaged"));
        QVERIFY(QFile::exists(SavedSettings::filePath() + ".damaged"));
        QCOMPARE(names(fresh), (QStringList{"A paper", "B paper, 4x6"}));
    }

    void aSettingsFileThatCantBeOpenedIsSetAside()
    {
        QTemporaryDir folder;
        qputenv("XDG_CONFIG_HOME", folder.path().toUtf8());
        SavedSettings saved = SavedSettings::read({}, earlier());
        renameProfile(saved, 0, "Kept");
        saved.save();
        QByteArray text = saved.toJson();
        QFile::setPermissions(SavedSettings::filePath(), QFile::Permissions());
        if (QFile file(SavedSettings::filePath()); file.open(QIODevice::ReadOnly)) QSKIP("This user can open every file.");
        QString problem;
        SavedSettings fresh = SavedSettings::load(problem, earlier());
        QString aside = SavedSettings::filePath() + ".damaged";
        QCOMPARE(problem, QString("The app couldn't read your saved profiles and settings, so it started with the built-in ones. "
                                  "Your old file is still on this computer, at %1.").arg(aside));
        QCOMPARE(names(fresh), (QStringList{"A paper", "B paper, 4x6"}));
        // Saving leaves the profiles that weren't read as they were.
        fresh.save();
        QFile::setPermissions(aside, QFile::ReadOwner | QFile::WriteOwner);
        QFile kept(aside);
        QVERIFY(kept.open(QIODevice::ReadOnly));
        QCOMPARE(kept.readAll(), text);
    }

    void aSettingsFileThatCantBeSetAsideIsNeverWrittenOver()
    {
        QTemporaryDir folder;
        qputenv("XDG_CONFIG_HOME", folder.path().toUtf8());
        // A folder with something in it stands where the file would go.
        QVERIFY(QDir().mkpath(SavedSettings::filePath() + ".damaged/taken"));
        QFile file(SavedSettings::filePath());
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("{ damaged");
        file.close();
        QString problem;
        SavedSettings fresh = SavedSettings::load(problem, earlier());
        QCOMPARE(problem, QString("The app couldn't read your saved profiles and settings, so it started with the built-in ones."));
        QCOMPARE(names(fresh), (QStringList{"A paper", "B paper, 4x6"}));
        QVERIFY_THROWS_EXCEPTION(PrintProblem, fresh.save());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("{ damaged"));
    }

    void settingsThatCantBeSavedSaySo()
    {
        QTemporaryDir folder;
        QDir(folder.path()).mkdir("locked");
        QString locked = folder.filePath("locked");
        QFile::setPermissions(locked, QFile::ReadOwner | QFile::ExeOwner);
        if (QFile probe(locked + "/probe"); probe.open(QIODevice::WriteOnly)) QSKIP("This user can write to every folder.");
        qputenv("XDG_CONFIG_HOME", locked.toUtf8());
        SavedSettings saved = SavedSettings::read({}, earlier());
        QVERIFY_THROWS_EXCEPTION(PrintProblem, saved.save());
        try {
            saved.save();
        } catch (const PrintProblem &problem) {
            QVERIFY(problem.message().startsWith("The settings could not be saved."));
        }
        QFile::setPermissions(locked, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    }

    void settingsGoToTheDriverUnderTheDriversCodes()
    {
        Profile profile = settings("PSGLOS_HIGH", "4X6FULL");
        profile.source = "Cassette1";
        QCOMPARE(profile.driverOptions(),
            (QStringList{"PageSize=4X6FULL", "MediaType=PSGLOS_HIGH", "InputSlot=Cassette1", "Ink=COLOR", "Duplex=None", "Brightness=0",
                "Contrast=0", "Saturation=0"}));
        profile.borderless = true;
        profile.ink = "MONO";
        QCOMPARE(profile.driverOptions(),
            (QStringList{"PageSize=T4X6FULL", "MediaType=PSGLOS_HIGH", "InputSlot=Cassette1", "Ink=MONO", "Duplex=None", "Brightness=0",
                "Contrast=0", "Saturation=0"}));
    }

    /// The sizes in Loading Paper in Epson's User's Guide: 4x6 and 5x7 in cassette 1, up to Letter and A4 in cassette 2.
    void paperTooLargeForACassetteGoesInTheRearPaperFeed()
    {
        const QStringList small{"4X6FULL", "2L"}, upToLetter{"4X6FULL", "2L", "8x10", "Letter", "A4"};
        for (const PaperSize &size : Et8550::sizes())
            for (const Choice &source : Et8550::sources()) {
                bool holds = source.code == Et8550::RearFeed || (source.code == "Cassette1" ? small : upToLetter).contains(size.code);
                QCOMPARE(Et8550::holds(source.code, size.code), holds);
                Profile profile = settings("PLAIN_NORMAL", size.code);
                profile.source = source.code;
                profile.repair();
                QCOMPARE(profile.source, holds ? source.code : Et8550::RearFeed);
            }
    }

    void theAppsBuiltInProfilesAreSound()
    {
        const std::vector<BuiltInProfile> &list = builtInProfiles();
        QVERIFY(!list.empty());
        QSet<QString> ids, lowerNames;
        for (const BuiltInProfile &each : list) {
            QVERIFY2(!each.id.isEmpty(), qPrintable(each.profile.name));
            QVERIFY2(!ids.contains(each.id), qPrintable(each.id));
            QVERIFY2(!lowerNames.contains(each.profile.name.toLower()), qPrintable(each.profile.name));
            ids.insert(each.id);
            lowerNames.insert(each.profile.name.toLower());
            Profile repaired = each.profile;
            repaired.repair();
            QVERIFY2(repaired.sameSettings(each.profile), qPrintable(each.profile.name));
            // Every profile names its paper size, as the size list shows it.
            QVERIFY2(each.profile.name.endsWith(each.profile.sheet().name), qPrintable(each.profile.name));
        }
    }

    // ---- The offsets that line up fronts and backs

    void backOffsetsAreKeptForEachSource()
    {
        SavedSettings saved = SavedSettings::read({}, earlier());
        QVERIFY(saved.backOffsets.isEmpty());
        QCOMPARE(saved.backTolerance, 2);
        saved.backTolerance = 5;
        saved.backOffsets = {{"RearPaperFeed", {-7, 3}}, {"Cassette2", {0, 25}}, {"Auto", {1, -1}}};
        SavedSettings back = SavedSettings::read(saved.toJson(), earlier());
        QVERIFY(back.backOffsets == saved.backOffsets);
        QCOMPARE(back.backTolerance, 5);
        QCOMPARE(back.toJson(), saved.toJson());

        // Every setting that prints from a source goes by that source's offset, and the others don't.
        Profile settings;
        settings.source = "RearPaperFeed";
        QCOMPARE(saved.sheetOf(settings).backShift, (BackOffset{-7, 3}.shift()));
        settings.source = "Cassette1";
        QCOMPARE(saved.sheetOf(settings), settings.sheet());
        settings.paper = "THICK1_HIGH";
        settings.repair();
        QCOMPARE(saved.sheetOf(settings).backShift, (BackOffset{1, -1}.shift()));
    }

    void backOffsetsFromAFileAreChecked()
    {
        QJsonObject json = QJsonDocument::fromJson(SavedSettings::read({}, earlier()).toJson()).object();
        json["BackOffsets"] = QJsonObject{
            {"RearPaperFeed", QJsonObject{{"Sideways", 99.0}, {"Lengthwise", -0.3}}},
            {"Cassette1", QJsonObject{{"Sideways", "wide"}}},
            {"NoSuchTray", QJsonObject{{"Sideways", 0.5}}},
            {"Cassette2", 4},
        };
        SavedSettings saved = SavedSettings::read(QJsonDocument(json).toJson(), earlier());
        QMap<QString, BackOffset> expected{{"RearPaperFeed", {25, -3}}};
        QVERIFY(saved.backOffsets == expected);
        for (auto [mm, tenths] : std::initializer_list<std::pair<QJsonValue, int>>{{0.3, 3}, {0, 1}, {-4, 1}, {1e300, 10}, {"close", 2}}) {
            json["BackTolerance"] = mm;
            QCOMPARE(SavedSettings::read(QJsonDocument(json).toJson(), earlier()).backTolerance, tenths);
        }
        json.remove("BackTolerance");
        QCOMPARE(SavedSettings::read(QJsonDocument(json).toJson(), earlier()).backTolerance, 2);
        // A file from before the offsets moves nothing.
        json.remove("BackOffsets");
        QVERIFY(SavedSettings::read(QJsonDocument(json).toJson(), earlier()).backOffsets.isEmpty());
    }
};

QTEST_GUILESS_MAIN(ProfileChecks)
#include "profile_checks.moc"
