#pragma once

#include "messages.h"
#include "profileedits.h"
#include "settingscontrols.h"

#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>

/// The Edit profiles window: the profiles in a list, and the chosen profile's name and settings beside
/// it. Nothing is kept until Save; Cancel, or closing the window, leaves the profiles as they were.
class ProfilesDialog : public QDialog {
    Q_OBJECT
    friend class WindowCheck;

public:
    /// printSettings is what New starts from; unlisted the settings the chosen printer's driver doesn't list.
    ProfilesDialog(const SavedSettings &saved, const Profile &printSettings, const QSet<QString> &unlisted,
        QWidget *parent = nullptr);

    const ProfileEdits &edits() const { return m_edits; }

    /// Asks before throwing away changes that weren't saved.
    void reject() override;

private:
    int row() const { return m_list->currentRow(); }
    void choose(int index);
    void refreshList();
    void refresh();

    ProfileEdits m_edits;
    Profile m_printSettings;
    QListWidget *m_list;
    QPushButton *m_new;
    QPushButton *m_duplicate;
    QPushButton *m_delete;
    QLineEdit *m_name;
    SettingsControls *m_settings;
    /// What isn't saved yet, or the error that stops saving.
    Messages *m_summary;
    QPushButton *m_save;
    QPushButton *m_cancel;
};
