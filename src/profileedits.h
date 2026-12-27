#pragma once

#include "profiles.h"

#include <QString>
#include <vector>

/// What the person changes in the Edit profiles window, kept apart from the saved profiles until Save.
class ProfileEdits {
public:
    struct Entry {
        /// Where the profile is in the saved list, or -1 for a profile made in this window.
        int origin = -1;
        Profile profile;
    };

    explicit ProfileEdits(const SavedSettings &saved);

    const std::vector<Entry> &entries() const { return m_entries; }
    int count() const { return int(m_entries.size()); }

    /// Adds a profile with these settings, named "New profile", and says where the profile is.
    int addNew(const Profile &settings);
    /// Adds a copy of a profile, named after the profile with "(copy)", and says where the copy is.
    int duplicate(int index);
    /// Deletes a profile. The last profile left can't be deleted.
    void remove(int index);
    void rename(int index, const QString &name);
    /// Takes the five settings, after replacing any the driver doesn't know or refuses together.
    void setSettings(int index, const Profile &settings);

    bool isNew(int index) const;
    bool isChanged(int index) const;
    int newCount() const;
    int changedCount() const;
    int deletedCount() const { return int(m_deleted.size()); }
    bool hasChanges() const;

    /// What the list shows after the profile's name: "(new)", "(changed)", or nothing.
    QString marker(int index) const;
    /// What hasn't been saved yet, as a sentence; empty when nothing.
    QString summary() const;
    /// What stops the profiles from being saved: profiles with no name, or a name used more than once.
    /// Empty when nothing does. editing is the profile in the Name field: when that profile's name is
    /// used more than once, the message names that name, spelled as typed there.
    QString problem(int editing = -1) const;

    /// Writes the profiles into the settings. A built-in profile whose name or settings changed becomes
    /// the person's own, a deleted built-in profile is remembered, and the chosen profile stays chosen
    /// unless the profile was deleted. The print settings stay as they are.
    void applyTo(SavedSettings &saved) const;

private:
    bool nameTaken(const QString &name) const;

    std::vector<Profile> m_saved;
    int m_chosen;
    std::vector<Entry> m_entries;
    /// Where the deleted profiles were in the saved list.
    std::vector<int> m_deleted;
};
