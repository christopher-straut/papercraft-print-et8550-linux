#pragma once

#include "alignment.h"
#include "messages.h"
#include "profiles.h"

#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMap>
#include <QPushButton>
#include <QSet>
#include <QSpinBox>

/// The Line up fronts and backs window. The person prints the test page on both sides of a few sheets of
/// paper and enters the numbers read from each sheet; the app works out the number to use, and says how well
/// the sheets agree. Needs no file open. Sheets to print on both sides go in the rear paper feed, or for thick
/// paper in its slot, so those are the two sources that have numbers. Nothing is kept until Save.
class AlignmentDialog : public QDialog {
    Q_OBJECT
    friend class WindowCheck;

public:
    /// Which sheets print: a few to read, or one to check the numbers.
    enum class Sheets { Test, Check };

    /// offsets are the ones kept for each paper source, tolerance how far out of line a back may be, in tenths of a
    /// millimeter, and unlisted the settings the chosen printer's driver doesn't list, which aren't offered.
    AlignmentDialog(const QMap<QString, BackOffset> &offsets, int tolerance, const QSet<QString> &unlisted, QWidget *parent = nullptr);

    /// The print settings for the test page on the paper chosen here. The person's own print settings and profiles
    /// have no part in it: this window is about how the printer takes the paper.
    const Profile &settings() const { return m_settings; }
    /// The numbers to use for where this paper goes in.
    BackOffset offset() const { return m_offsets.value(m_settings.source); }
    /// The numbers for every paper source, those that move nothing left out.
    const QMap<QString, BackOffset> &offsets() const { return m_offsets; }
    int tolerance() const;

    /// One side of the sheets was sent to the printer.
    void sent(bool back);
    /// One side couldn't be sent.
    void failed(const QString &problem);

signals:
    /// The person prints one side of this many sheets of paper.
    void printChosen(bool back, AlignmentDialog::Sheets which, int count);

protected:
    /// Makes the window taller when what it says needs more room than it has.
    bool event(QEvent *event) override;

private:
    void choosePaper();
    void send(bool back, Sheets which);
    /// Makes the table as long as the number of sheets, keeping what was entered.
    void fitTable();
    void clearReadings();
    /// The numbers entered under A or B, one for each sheet; nothing for an empty box.
    QList<std::optional<int>> readings(const QList<QLineEdit *> &boxes) const;
    /// Works out the numbers to use from the numbers entered, and says how well the sheets agree. A number the
    /// person changed stays until the app works out another one.
    void study();
    /// Shows the numbers kept for where this paper goes in.
    void showOffset();
    void keepOffset();
    void refresh();

    Profile m_settings;
    QMap<QString, BackOffset> m_offsets;
    /// The numbers as the window opened: they stay when the numbers read don't lead to one.
    QMap<QString, BackOffset> m_before;
    QSet<QString> m_unlisted;
    bool m_sending = false;
    /// How many sheets have a front printed and no back yet, and which sheets they are.
    int m_waiting = 0;
    Sheets m_which = Sheets::Test;

    QComboBox *m_type;
    QComboBox *m_size;
    /// Why the test page can't print.
    Messages *m_problem;
    QSpinBox *m_sheets;
    QLabel *m_load;
    QPushButton *m_fronts;
    QLabel *m_turn;
    /// How to check the result, and what Save does for this paper.
    QLabel *m_check;
    QPushButton *m_backs;
    QGridLayout *m_table;
    QList<QLabel *> m_names;
    QList<QLineEdit *> m_readA;
    QList<QLineEdit *> m_readB;
    QDoubleSpinBox *m_tolerance;
    QDoubleSpinBox *m_useA;
    QDoubleSpinBox *m_useB;
    /// The numbers the app filled in last.
    std::optional<int> m_workedOutA;
    std::optional<int> m_workedOutB;
    Messages *m_findings;
    QPushButton *m_checkFront;
    QPushButton *m_checkBack;
    Messages *m_status;
    QPushButton *m_save;
};
