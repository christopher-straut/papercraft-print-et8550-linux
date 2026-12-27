#include "profileedits.h"

#include <QStringList>

#include <algorithm>

ProfileEdits::ProfileEdits(const SavedSettings &saved) : m_saved(saved.profiles), m_chosen(saved.selected)
{
    for (int i = 0; i < int(m_saved.size()); i++) m_entries.push_back({i, m_saved[size_t(i)]});
}

namespace {

/// Two names are the same when they differ only in capital letters or in spaces at the ends.
bool sameName(const QString &one, const QString &other)
{
    return one.trimmed().compare(other.trimmed(), Qt::CaseInsensitive) == 0;
}

}  // namespace

bool ProfileEdits::nameTaken(const QString &name) const
{
    return std::any_of(m_entries.begin(), m_entries.end(), [&](const Entry &entry) { return sameName(entry.profile.name, name); });
}

int ProfileEdits::addNew(const Profile &settings)
{
    QString name = "New profile";
    for (int number = 2; nameTaken(name); number++) name = QString("New profile %1").arg(number);
    Entry entry{-1, settings.copy(name)};
    entry.profile.repair();
    m_entries.push_back(entry);
    return count() - 1;
}

int ProfileEdits::duplicate(int index)
{
    const Profile &original = m_entries[size_t(index)].profile;
    QString base = original.name.trimmed();
    QString name = QString("%1 (copy)").arg(base);
    for (int number = 2; nameTaken(name); number++) name = QString("%1 (copy %2)").arg(base).arg(number);
    m_entries.push_back({-1, original.copy(name)});
    return count() - 1;
}

void ProfileEdits::remove(int index)
{
    if (count() < 2 || index < 0 || index >= count()) return;
    int origin = m_entries[size_t(index)].origin;
    if (origin >= 0) m_deleted.push_back(origin);
    m_entries.erase(m_entries.begin() + index);
}

void ProfileEdits::rename(int index, const QString &name) { m_entries[size_t(index)].profile.name = name; }

void ProfileEdits::setSettings(int index, const Profile &settings)
{
    Profile &profile = m_entries[size_t(index)].profile;
    profile.takeSettings(settings);
    profile.repair();
}

bool ProfileEdits::isNew(int index) const { return m_entries[size_t(index)].origin < 0; }

bool ProfileEdits::isChanged(int index) const
{
    const Entry &entry = m_entries[size_t(index)];
    if (entry.origin < 0) return false;
    const Profile &before = m_saved[size_t(entry.origin)];
    return entry.profile.name.trimmed() != before.name || !entry.profile.sameSettings(before);
}

int ProfileEdits::newCount() const
{
    int number = 0;
    for (int i = 0; i < count(); i++) number += isNew(i);
    return number;
}

int ProfileEdits::changedCount() const
{
    int number = 0;
    for (int i = 0; i < count(); i++) number += isChanged(i);
    return number;
}

bool ProfileEdits::hasChanges() const { return newCount() + changedCount() + deletedCount() > 0; }

QString ProfileEdits::marker(int index) const
{
    if (isNew(index)) return "(new)";
    if (isChanged(index)) return "(changed)";
    return {};
}

QString ProfileEdits::summary() const
{
    QStringList parts;
    auto add = [&](int number, const char *kind) {
        if (number == 1) parts << QString("1 %1 profile").arg(kind);
        else if (number > 1) parts << QString("%1 %2 profiles").arg(number).arg(kind);
    };
    add(newCount(), "new");
    add(changedCount(), "changed");
    add(deletedCount(), "deleted");
    if (parts.isEmpty()) return {};
    QString list = parts.size() == 1 ? parts[0]
        : QStringList(parts.mid(0, parts.size() - 1)).join(", ") + " and " + parts.last();
    return QString("Not saved yet: %1.").arg(list);
}

QString ProfileEdits::problem(int editing) const
{
    int unnamed = int(std::count_if(m_entries.begin(), m_entries.end(),
        [](const Entry &entry) { return entry.profile.name.trimmed().isEmpty(); }));
    if (unnamed == 1) return "The profiles can't be saved: 1 profile has no name. Give every profile a name.";
    if (unnamed > 1)
        return QString("The profiles can't be saved: %1 profiles have no name. Give every profile a name.").arg(unnamed);

    // The profile in the Name field comes first, so the message spells the name as it was typed there.
    std::vector<int> order;
    if (editing >= 0 && editing < count()) order.push_back(editing);
    for (int i = 0; i < count(); i++) order.push_back(i);
    for (int i : order) {
        const QString &name = m_entries[size_t(i)].profile.name;
        int named = int(std::count_if(m_entries.begin(), m_entries.end(),
            [&](const Entry &entry) { return sameName(entry.profile.name, name); }));
        if (named > 1)
            return QString("The profiles can't be saved: %1 profiles are named “%2”. Give each profile a unique name.")
                .arg(named)
                .arg(name.trimmed());
    }
    return {};
}

void ProfileEdits::applyTo(SavedSettings &saved) const
{
    std::vector<Profile> profiles;
    int chosen = -1;
    for (int i = 0; i < count(); i++) {
        const Entry &entry = m_entries[size_t(i)];
        Profile profile = entry.profile;
        profile.name = profile.name.trimmed();
        if (entry.origin >= 0) {
            const Profile &before = m_saved[size_t(entry.origin)];
            if (!profile.builtIn.isEmpty() && (profile.name != before.name || !profile.sameSettings(before)))
                profile.edited = true;
            if (entry.origin == m_chosen) chosen = i;
        } else {
            profile.builtIn.clear();
            profile.edited = false;
        }
        profiles.push_back(profile);
    }
    for (int origin : m_deleted) {
        const QString &id = m_saved[size_t(origin)].builtIn;
        if (!id.isEmpty() && !saved.removedBuiltIns.contains(id)) saved.removedBuiltIns << id;
    }
    saved.profiles = profiles;
    saved.selected = chosen;
}
