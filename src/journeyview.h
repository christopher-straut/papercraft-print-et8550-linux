#pragma once

#include "plan.h"

#include <QFrame>
#include <QList>
#include <QString>
#include <QWidget>
#include <optional>
#include <utility>

class QHBoxLayout;
class QLabel;
class QScrollArea;
class QToolButton;

/// One step of printing in the journey: its number (a tick once done), what to do with the paper, the
/// pages it prints, and a menu to skip a page or print it again.
class RunCard : public QFrame {
    Q_OBJECT
    friend class WindowCheck;

public:
    RunCard(int number, const QString &heading, const QString &label, bool current, bool done, QWidget *parent = nullptr);
    QToolButton *menuButton() const { return m_menuButton; }
    QString text() const;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    bool m_current;
    QLabel *m_heading;
    QLabel *m_label;
    QToolButton *m_menuButton;
};

/// The steps printing takes, left to right, the step printing goes on with marked. Every change goes out
/// as a request; the window changes the plan and shows it again.
class JourneyView : public QWidget {
    Q_OBJECT
    friend class WindowCheck;

public:
    /// An entry in a step's menu: the pages it changes, and what to.
    struct Choice {
        QString label;
        QList<int> pages;
        PrintPlan::State state = PrintPlan::State::ToDo;

        bool operator==(const Choice &) const = default;
    };

    /// What the journey shows for a run.
    struct Run {
        QString heading;
        QString label;
        bool current = false;
        /// Every page printed or skipped.
        bool done = false;
        QList<Choice> choices;

        bool operator==(const Run &) const = default;
    };

    explicit JourneyView(QWidget *parent = nullptr);
    /// Shows the runs. locked turns every menu off; withMenus false leaves the menus out. The cards are built anew
    /// only when the runs differ from the ones on show, so a menu that is open stays open when the window shows the
    /// same runs again.
    void show(const QList<Run> &runs, bool locked, bool withMenus = true);
    const QList<RunCard *> &cards() const { return m_cards; }
    /// Each card's words, one card to a line: for the checks.
    QString text() const;

signals:
    void stateChosen(const QList<int> &pages, PrintPlan::State state);

private:
    void build(const QList<Run> &runs, bool withMenus);

    QScrollArea *m_scroll;
    QList<RunCard *> m_cards;
    /// What the cards on show were built from: nothing before the first show.
    std::optional<std::pair<QList<Run>, bool>> m_built;
};
