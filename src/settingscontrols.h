#pragma once

#include "profiles.h"

#include <QCheckBox>
#include <QComboBox>
#include <QSet>
#include <QWidget>

class QFormLayout;

/// Leaves the mouse wheel to the column a list is in: turning the wheel over a closed list would otherwise choose
/// another entry, unnoticed.
void leaveWheelToColumn(QComboBox *list);

/// The five settings a profile holds, as controls: paper type, paper size, borderless, paper source and
/// ink, each name beside its control. The main window shows the print settings with them, and the Edit
/// profiles window a profile's. Each list is as wide as its longest entry, so no entry is ever cut short.
class SettingsControls : public QWidget {
    Q_OBJECT
    friend class WindowCheck;

public:
    explicit SettingsControls(QWidget *parent = nullptr);

    /// Shows these settings. Thick paper turns borderless and the paper source off.
    void display(const Profile &settings);
    /// The settings the driver doesn't list, as option=code: each choice the driver doesn't list at all
    /// is turned off.
    void setUnlisted(const QSet<QString> &unlisted);
    /// Turns every control off, or back on.
    void setLocked(bool locked);

    /// Puts another row above the settings, its name lined up with theirs. An empty name leaves the
    /// control under the controls above.
    void insertRow(int row, const QString &name, QWidget *control);
    /// Puts a control under Borderless, lined up with the controls above.
    void addBelowBorderless(QWidget *control);
    /// Whether the settings are for sheets printed on both sides: those go in the rear paper feed, so the paper
    /// source shows that and is off. The source chosen is kept for sheets printed on one side.
    void setBothSides(bool bothSides);
    /// Shows or hides a row, with its name.
    void setRowVisible(QWidget *control, bool visible);

signals:
    /// The person changed a setting: the settings now chosen, with any the driver refuses together put right.
    void changed(const Profile &settings);

private:
    void addBelow(QWidget *above, QWidget *control);
    void change(const std::function<void(Profile &)> &how);
    void refresh();

    QFormLayout *m_form;
    QComboBox *m_paper;
    QComboBox *m_size;
    QCheckBox *m_borderless;
    QComboBox *m_source;
    QComboBox *m_ink;
    Profile m_shown;
    QSet<QString> m_unlisted;
    bool m_locked = false;
    bool m_bothSides = false;
};
