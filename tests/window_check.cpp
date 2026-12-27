// Drives the app's window the way a person would, and writes down what the window shows at each step,
// with a picture of the window. tests/window/run.sh runs one step with everything the step needs, and
// ctest runs every step that way: without a screen (QT_QPA_PLATFORM=offscreen), with a settings folder
// (XDG_CONFIG_HOME) of its own, and with the stand-ins of tests/window/programs first on PATH. The stand-in
// lp keeps each page in the folder $OUT, and the stand-ins for lpstat and lpoptions answer from the file
// $PRINTERS, which this program writes. The check refuses to run when the lp it would use isn't the
// stand-in, so nothing is ever printed.
//
//   window-check folder-with-the-files folder-for-the-pictures step...

#include "alignmentdialog.h"
#include "fitpanel.h"
#include "mainwindow.h"
#include "profilesdialog.h"

#include <QApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFontInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPointer>
#include <QProcess>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <QToolButton>
#include <QWheelEvent>
#include <cstdio>

using Step = MainWindow::Step;

/// A button's label without the & a desktop adds to mark its keyboard shortcut: KDE shows Cancel as &Cancel.
static QString labelOf(const QAbstractButton *button) { return QString(button->text()).remove('&'); }

/// Printers for the stand-ins of lpstat and lpoptions, as WindowCheck::writePrinters takes them.
static const char *const WithDriver = "ET-8550|Epson ET-8550|Epson ET-8550 Series - epson-inkjet-printer-escpr2 1.2.44-1 (Seiko Epson Corporation)|";
static const char *const WithoutDriver = "EPSON_ET_8550_Series|EPSON ET-8550 Series|EPSON ET-8550 Series|";
static const char *const OtherPrinter = "Office|Office laser printer|HP LaserJet 4 - CUPS+Gutenprint v5.3.4|";

class WindowCheck {
public:
    WindowCheck(MainWindow &window, QString files, QString pictures)
        : w(window), m_files(std::move(files)), m_pictures(std::move(pictures)) {}

    void wait(int ms = 300)
    {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < ms) QApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    /// Waits until the window is idle: nothing opening, printing or drawing, and everything handed back from
    /// the work away from the window shown. Work away from the window hands its result back before it ends,
    /// so once nothing runs and the window has handled what came in, for a moment, nothing more is coming.
    /// The moment is several looks as well as a time: drawing the window can take longer than the time alone.
    void settle()
    {
        QElapsedTimer timer, quiet;
        timer.start();
        quiet.start();
        int looks = 0;
        while (timer.elapsed() < 300000) {
            QApplication::processEvents(QEventLoop::AllEvents, 20);
            bool idle = !w.m_busy && QThreadPool::globalInstance()->activeThreadCount() == 0;
            if (!idle) looks = 0;
            else if (++looks == 1) quiet.restart();
            else if (looks >= 5 && quiet.elapsed() >= 50) return;
            QThread::msleep(2);
        }
        std::printf("   !! the window was still busy after five minutes\n");
        std::fflush(stdout);
    }
    /// Resizes the window, and waits until the desktop has given it that size.
    void resizeTo(QSize size)
    {
        w.resize(size);
        QElapsedTimer timer;
        timer.start();
        while (w.size() != size && timer.elapsed() < 2000) {
            QApplication::processEvents(QEventLoop::AllEvents, 20);
            QThread::msleep(2);
        }
        settle();
    }
    void picture(const QString &name) { w.grab().save(m_pictures + "/" + name + ".png"); }
    void open(const QString &file)
    {
        w.openAt(m_files + "/" + file);
        settle();
    }
    /// Opens a file and goes to its first Print settings, with a profile chosen there.
    void openOnSettings(const QString &file, const QString &profile)
    {
        open(file);
        w.goTo(Step::Settings);
        settle();
        pick(w.m_profile, profile);
    }
    void go(Step step)
    {
        w.goTo(step);
        settle();
    }
    void click(QAbstractButton *button)
    {
        if (!button->isVisibleTo(&w)) std::printf("   !! '%s' isn't shown\n", qPrintable(button->text()));
        else if (!button->isEnabled()) std::printf("   !! '%s' is off\n", qPrintable(button->text()));
        button->click();
        settle();
    }
    void next() { click(w.m_forward); }
    void back() { click(w.m_back); }
    void pick(QComboBox *box, const QString &startsWith)
    {
        for (int i = 0; i < box->count(); i++)
            if (box->itemText(i).startsWith(startsWith)) {
                box->setCurrentIndex(i);
                emit box->activated(i);
                settle();
                return;
            }
        std::printf("  !! no %s\n", qPrintable(startsWith));
    }

    static const char *shown(QWidget *control) { return control->isVisibleTo(control->window()) ? "" : " (hidden)"; }
    static const char *off(QWidget *control) { return control->isEnabled() ? "" : " (off)"; }

    /// A menu's entries, an entry that's off marked, separators left out.
    static QString menuText(QMenu *menu)
    {
        QStringList entries;
        for (QAction *action : menu->actions())
            if (!action->isSeparator() && action->isVisible()) entries << action->text() + (action->isEnabled() ? "" : " (off)");
        return entries.join(" / ");
    }

    /// The sheets of paper as "1+2 3 4+5", then the pages left out.
    QString layoutText()
    {
        QStringList sheets;
        for (const PrintPlan::SheetOfPaper &sheet : w.m_plan.sheets())
            sheets << (sheet.twoSided() ? QString("%1+%2").arg(sheet.front).arg(sheet.back) : QString::number(sheet.front));
        QStringList out;
        for (int page : w.m_plan.leftOut()) out << QString::number(page);
        return sheets.join(' ') + (out.isEmpty() ? QString() : " | left out: " + out.join(' '));
    }

    /// The runs, each page done with a tick and skipped with a dash, the run printing goes on with in brackets.
    QString planText()
    {
        QStringList runs;
        QList<PrintPlan::Run> all = w.m_plan.runs();
        QList<PrintPlan::Step> steps = w.m_plan.steps();
        std::optional<int> current = w.m_plan.currentRun();
        for (int i = 0; i < all.size(); i++) {
            QStringList pages;
            for (int k = all[i].first; k < all[i].first + all[i].count; k++) {
                const PrintPlan::Step &step = steps[k];
                pages << QString::number(step.page) + (step.state == PrintPlan::State::Done ? "✓" : step.state == PrintPlan::State::Skipped ? "-" : "");
            }
            QString run = QString("%1: %2").arg(w.describeRun(i).first, pages.join(' '));
            runs << (current == i ? "[" + run + "]" : run);
        }
        return runs.join(" | ");
    }

    void state(const char *what)
    {
        std::printf("## %s\n", what);
        std::printf("   trail '%s' | file '%s' | note%s '%s'\n", qPrintable(w.m_trail->text()), qPrintable(w.m_fileName->text()),
            shown(w.m_setupNote), qPrintable(w.m_setupNote->text()));
        if (!w.m_waiting.isEmpty()) {
            QStringList rows;
            for (QPushButton *row : w.m_waitingOpen) rows << labelOf(row);
            std::printf("   waiting%s%s '%s' | list%s%s [%s]\n", shown(w.m_waitingNote), off(w.m_waitingNote), qPrintable(w.m_waitingNote->text()),
                shown(w.m_waitingBox), off(w.m_waitingBox), qPrintable(rows.join(" / ")));
        }
        switch (w.m_step) {
        case Step::File:
            std::printf("   File: open%s\n", off(w.m_open));
            break;
        case Step::Layout: {
            LayoutView *layout = w.m_layout;
            std::printf("   Layout: '%s' | %s | both%s one%s\n", qPrintable(layout->summary()), qPrintable(layoutText()),
                off(layout->m_both), off(layout->m_one));
            for (SheetCard *card : layout->cards())
                std::printf("     card '%s'%s: %s\n", qPrintable(card->label()->text()), card->picture()->showsBack() ? " (turned over)" : "",
                    qPrintable(menuText(card->menuButton()->menu())));
            for (SheetCard *card : layout->leftOutCards())
                std::printf("     left out '%s': %s\n", qPrintable(card->label()->text()), qPrintable(menuText(card->menuButton()->menu())));
            break;
        }
        case Step::Settings: {
            std::printf("   Settings: '%s' | position '%s'%s previous%s next%s\n", qPrintable(w.m_settingsHeading->text()),
                qPrintable(w.m_position->text()), shown(w.m_steps), off(w.m_previous), off(w.m_next));
            std::printf("   profile '%s' paper '%s'%s size '%s' borderless %d%s source '%s'%s ink '%s'\n",
                qPrintable(w.m_profile->currentText()), qPrintable(w.m_settings->m_paper->currentText()), off(w.m_settings->m_paper),
                qPrintable(w.m_settings->m_size->currentText()), w.m_settings->m_borderless->isChecked(), off(w.m_settings->m_borderless),
                qPrintable(w.m_settings->m_source->currentText()), off(w.m_settings->m_source), qPrintable(w.m_settings->m_ink->currentText()));
            std::printf("   whole %d%s shrink %d%s%s tip '%s'\n", w.m_whole->isChecked(), shown(w.m_whole), w.m_shrink->isChecked(),
                off(w.m_shrink), shown(w.m_shrink), qPrintable(w.m_shrink->toolTip()));
            std::printf("   captions '%s' / '%s'%s notice '%s'\n", qPrintable(w.m_first->m_caption->text()),
                qPrintable(w.m_second->m_caption->text()), shown(w.m_second), qPrintable(w.m_notice->text()));
            std::printf("   problem%s '%s' | other settings%s%s\n", shown(w.m_settingsProblem), qPrintable(w.m_settingsProblem->text()),
                shown(w.m_otherSettings), off(w.m_otherSettings));
            FitPanel *fit = w.m_fit;
            if (fit->isVisibleTo(&w)) {
                QStringList others, entries;
                for (QLabel *label : fit->m_others->findChildren<QLabel *>())
                    if (label->text() != "•") others << label->text();
                for (QAction *action : fit->m_sizes->actions()) entries << action->text();
                std::printf("   panel (%s): '%s'\n     line '%s'\n", fit->m_error ? "error" : "warning", qPrintable(fit->m_headline->text()),
                    qPrintable(fit->m_line->text()));
                for (const QString &other : others) std::printf("     • '%s'\n", qPrintable(other));
                std::printf("     heading%s '%s' | size%s '%s' menu [%s] | groups%s '%s' | borderless%s | shrink%s '%s'\n", shown(fit->m_heading),
                    qPrintable(fit->m_heading->text()), shown(fit->m_sizeRow), qPrintable(fit->m_size->label()),
                    qPrintable(entries.join(" / ")), shown(fit->m_groups), qPrintable(fit->m_groups->label()), shown(fit->m_borderless),
                    shown(fit->m_shrink), qPrintable(fit->m_shrink->label()));
            } else {
                std::printf("   panel (hidden)\n");
            }
            break;
        }
        case Step::Print: {
            std::printf("   Print: printer '%s'%s%s copies %d%s | '%s' | progress%s '%s' | pages at %d%%\n", qPrintable(w.m_printer->currentText()),
                shown(w.m_printer), off(w.m_printer), w.m_copies->value(), off(w.m_copies), qPrintable(w.m_printSummary->text()),
                shown(w.m_progress), qPrintable(w.m_progress->text()), w.percent());
            std::printf("   plan: %s\n", qPrintable(planText()));
            for (RunCard *card : w.m_journey->cards())
                std::printf("     step %s: %s%s%s\n", qPrintable("'" + card->text() + "'"), qPrintable(menuText(card->menuButton()->menu())), shown(card->menuButton()),
                    off(card->menuButton()));
            std::printf("   box '%s': '%s'\n", qPrintable(w.m_loadBox->title()), qPrintable(w.m_instruction->text()));
            std::printf("   problem%s '%s'\n", shown(w.m_printProblem), qPrintable(w.m_printProblem->text()));
            std::printf("   print '%s'%s | preview%s '%s' | stop%s%s\n", qPrintable(w.m_print->text()), off(w.m_print),
                shown(w.m_printPreview), qPrintable(w.m_printPreview->m_caption->text()), shown(w.m_stop), off(w.m_stop));
            break;
        }
        }
        std::printf("   back%s%s quit%s%s next '%s'%s%s%s status '%s'\n", shown(w.m_back), off(w.m_back), shown(w.m_quit), off(w.m_quit),
            qPrintable(labelOf(w.m_forward)), shown(w.m_forward), off(w.m_forward), w.m_forward->isDefault() ? " (main)" : "",
            qPrintable(w.m_status->text()));
        std::fflush(stdout);
    }

    /// Chooses from a sheet of paper's menu on Layout, as a person would.
    void chooseSheet(int index, const QString &startsWith)
    {
        const QList<SheetCard *> &cards = w.m_layout->cards();
        if (index < 0 || index >= cards.size()) {
            std::printf("   !! no sheet of paper %d\n", index);
            return;
        }
        chooseIn(cards[index]->menuButton()->menu(), startsWith);
    }
    void chooseLeftOut(int page, const QString &startsWith)
    {
        for (SheetCard *card : w.m_layout->leftOutCards())
            if (card->sheet().front == page) {
                chooseIn(card->menuButton()->menu(), startsWith);
                return;
            }
        std::printf("   !! page %d isn't left out\n", page);
    }
    /// Chooses from a step's menu in the journey on Print.
    void chooseRun(int index, const QString &startsWith)
    {
        const QList<RunCard *> &cards = w.m_journey->cards();
        if (index < 0 || index >= cards.size()) {
            std::printf("   !! no step %d\n", index);
            return;
        }
        chooseIn(cards[index]->menuButton()->menu(), startsWith);
    }
    void chooseIn(QMenu *menu, const QString &startsWith)
    {
        for (QAction *action : menu->actions())
            if (action->text().startsWith(startsWith)) {
                if (!action->isEnabled()) std::printf("   !! '%s' is off\n", qPrintable(action->text()));
                action->trigger();
                settle();
                return;
            }
        std::printf("   !! no '%s' in [%s]\n", qPrintable(startsWith), qPrintable(menuText(menu)));
    }

    /// The paper size a case was sent with.
    QString sizeSent(const char *name)
    {
        QFile args(qEnvironmentVariable("OUT") + "/" + name + ".args");
        if (!args.open(QIODevice::ReadOnly)) return QString("(nothing sent)");
        QString text = QString::fromUtf8(args.readAll());
        QRegularExpressionMatch found = QRegularExpression("PageSize=(\\S+)").match(text);
        return found.hasMatch() ? found.captured(1) : QString("(no size)");
    }

    /// The window that came up over the main window, if any.
    static QWidget *modalWindow()
    {
        if (QWidget *window = QApplication::activeModalWidget()) return window;
        for (QWidget *top : QApplication::topLevelWidgets())
            if (top->isVisible() && top->isModal()) return top;
        return nullptr;
    }

    /// Works in the window that comes up next, once it's up: a desktop can take a while to show it.
    void inNextWindow(const std::function<void(QWidget *)> &work)
    {
        auto tries = std::make_shared<int>(0);
        auto attempt = std::make_shared<std::function<void()>>();
        *attempt = [work, tries, attempt] {
            QWidget *window = modalWindow();
            if (!window || !window->isVisible()) {
                if (++*tries < 100) {
                    QTimer::singleShot(100, *attempt);
                } else {
                    std::printf("   !! no window came up\n");
                    std::fflush(stdout);
                }
                return;
            }
            QTimer::singleShot(200, [work, window] {
                QPointer<QWidget> open(window);
                work(window);
                // A window the work didn't close is a check gone wrong: say so, and close it, so the run goes on.
                QTimer::singleShot(3000, [open] {
                    if (!open || !open->isVisible()) return;
                    std::printf("   !! the window '%s' is still open\n", qPrintable(open->windowTitle()));
                    std::fflush(stdout);
                    open->close();
                });
            });
        };
        QTimer::singleShot(200, *attempt);
    }

    /// Whether everything in the fit panel is in sight, whole and apart from the controls around it.
    int checkPanelLayout(const char *what)
    {
        int problems = 0;
        auto fail = [&](const QString &why) {
            std::printf("   !! %s: %s\n", what, qPrintable(why));
            problems++;
        };
        auto inWindow = [&](QWidget *widget) { return QRect(widget->mapTo(&w, QPoint(0, 0)), widget->size()); };
        FitPanel *fit = w.m_fit;
        if (!fit->isVisibleTo(&w)) {
            fail("the panel isn't shown");
            return problems;
        }
        QRect panel = inWindow(fit);
        if (!w.rect().contains(panel)) fail(QString("the panel reaches past the window: %1,%2 %3x%4").arg(panel.x()).arg(panel.y()).arg(panel.width()).arg(panel.height()));
        for (QWidget *child : fit->findChildren<QWidget *>()) {
            if (!child->isVisibleTo(fit) || qobject_cast<QMenu *>(child)) continue;
            QRect place = inWindow(child);
            if (!panel.contains(place)) fail(QString("%1 '%2' reaches past the panel").arg(child->metaObject()->className(), child->accessibleName()));
            if (auto *label = qobject_cast<QLabel *>(child); label && label->wordWrap() && label->height() < label->heightForWidth(label->width()))
                fail(QString("the text '%1' is cut off: %2 high, needs %3").arg(label->text().left(40)).arg(label->height()).arg(label->heightForWidth(label->width())));
            if (auto *button = qobject_cast<WrappingButton *>(child); button && button->height() < button->heightForWidth(button->width()))
                fail(QString("the button '%1' is cut off").arg(button->label()));
        }
        for (QWidget *other : std::initializer_list<QWidget *>{w.m_otherSettings, w.m_forward, w.m_back})
            if (other->isVisibleTo(&w) && inWindow(other).intersects(panel)) fail(QString("the panel overlaps '%1'").arg(qobject_cast<QPushButton *>(other)->text()));
        if (w.m_otherSettings->isVisibleTo(&w) && !w.rect().contains(inWindow(w.m_otherSettings))) fail("the other settings button reaches past the window");
        // As tall as its contents need, no shorter and no taller: more room belongs to the settings above.
        int contents = fit->layout()->totalHeightForWidth(fit->width());
        if (fit->height() < contents) fail(QString("the panel is %1 high, and its contents need %2").arg(fit->height()).arg(contents));
        if (fit->height() > fit->minimumHeight() + 1)
            fail(QString("the panel is %1 high, taller than the %2 its contents need").arg(fit->height()).arg(fit->minimumHeight()));
        std::printf("   ~ %s: window %dx%d (smallest %dx%d), panel %dx%d at %d,%d (smallest height %d), %d problem(s)\n", what,
            w.width(), w.height(), w.minimumSizeHint().width(), w.minimumSizeHint().height(), panel.width(), panel.height(), panel.x(),
            panel.y(), fit->minimumHeight(), problems);
        return problems;
    }

    /// Whether every list in the settings is wide enough for its longest entry, every name shows whole,
    /// and the settings fit across the column.
    int checkSettingsWidths(const char *what)
    {
        int problems = 0;
        auto fail = [&](const QString &why) {
            std::printf("   !! %s: %s\n", what, qPrintable(why));
            problems++;
        };
        QScrollArea *scroll = settingsScroll();
        QRect viewport(scroll->viewport()->mapTo(&w, QPoint(0, 0)), scroll->viewport()->size());
        for (QComboBox *list : scroll->widget()->findChildren<QComboBox *>()) {
            if (!list->isVisibleTo(&w)) continue;
            QRect place(list->mapTo(&w, QPoint(0, 0)), list->size());
            if (place.right() > viewport.right()) fail(QString("the list '%1' reaches past the column").arg(list->currentText()));
            // A list sized to its contents asks for its longest entry; the profile list for the longest built-in name.
            int needed = list == w.m_profile ? list->minimumWidth() : list->sizeHint().width();
            if (list->width() < needed)
                fail(QString("the list '%1' is %2 wide, and its longest entry needs %3").arg(list->currentText()).arg(list->width()).arg(needed));
        }
        for (QLabel *label : scroll->widget()->findChildren<QLabel *>())
            if (label->isVisibleTo(&w) && !label->wordWrap() && label->width() < label->sizeHint().width())
                fail(QString("the name '%1' is cut short").arg(label->text()));
        if (scroll->widget()->width() > scroll->viewport()->width()) fail("the settings are wider than the column");
        if (w.m_otherSettings->isVisibleTo(&w) && w.m_otherSettings->width() < w.m_otherSettings->sizeHint().width())
            fail("the other settings button is cut short");
        std::printf("   ~ %s: column %d wide, %d problem(s)\n", what, viewport.width(), problems);
        return problems;
    }

    /// Whether everything on the step on show is in the window, nothing cut short or on top of something else.
    int checkStepLayout(const char *what)
    {
        int problems = 0;
        auto fail = [&](const QString &why) {
            std::printf("   !! %s: %s\n", what, qPrintable(why));
            problems++;
        };
        auto inWindow = [&](QWidget *widget) { return QRect(widget->mapTo(&w, QPoint(0, 0)), widget->size()); };
        QList<QWidget *> placed;
        for (QWidget *each : std::initializer_list<QWidget *>{w.m_trail, w.m_back, w.m_forward, w.m_stop, w.m_print, w.m_loadBox,
                 w.m_printSummary, w.m_journey, w.m_settingsHeading, w.m_otherSettings, w.m_open, w.m_layout->m_both, w.m_layout->m_one})
            if (each->isVisibleTo(&w)) placed << each;
        for (QWidget *each : placed) {
            if (!w.rect().contains(inWindow(each))) fail(QString("%1 reaches past the window").arg(each->metaObject()->className()));
            if (auto *button = qobject_cast<QPushButton *>(each); button && button->width() < button->sizeHint().width())
                fail(QString("the button '%1' is cut short").arg(button->text()));
        }
        for (int i = 0; i < placed.size(); i++)
            for (int k = i + 1; k < placed.size(); k++) {
                bool inside = placed[i]->isAncestorOf(placed[k]) || placed[k]->isAncestorOf(placed[i]);
                if (!inside && inWindow(placed[i]).intersects(inWindow(placed[k])))
                    fail(QString("%1 overlaps %2").arg(placed[i]->metaObject()->className(), placed[k]->metaObject()->className()));
            }
        for (QLabel *label : w.findChildren<QLabel *>())
            if (label->isVisibleTo(&w) && label->wordWrap() && label->height() < label->heightForWidth(label->width()) - 1)
                fail(QString("the text '%1' is cut off").arg(label->text().left(50)));
        std::printf("   ~ %s: window %dx%d, %d problem(s)\n", what, w.width(), w.height(), problems);
        return problems;
    }

    QScrollArea *settingsScroll()
    {
        QScrollArea *scroll = nullptr;
        for (QWidget *up = w.m_settings; up && !scroll; up = up->parentWidget()) scroll = qobject_cast<QScrollArea *>(up);
        return scroll;
    }

    /// Drags across the photo's preview, as a person would.
    void dragPhoto(int by) { dragPhoto(w.m_first, QPointF(by, 0)); }
    void dragPhoto(PagePreview *preview, QPointF by)
    {
        QRect view = preview->viewRect();
        QPointF middle = view.center();
        QMouseEvent press(QEvent::MouseButtonPress, middle, preview->mapToGlobal(middle), Qt::LeftButton, Qt::LeftButton, {});
        QApplication::sendEvent(preview, &press);
        for (int i = 1; i <= 10; i++) {
            QPointF at = middle + by * i / 10.0;
            QMouseEvent move(QEvent::MouseMove, at, preview->mapToGlobal(at), Qt::NoButton, Qt::LeftButton, {});
            QApplication::sendEvent(preview, &move);
        }
        QPointF end = middle + by;
        QMouseEvent release(QEvent::MouseButtonRelease, end, preview->mapToGlobal(end), Qt::LeftButton, Qt::NoButton, {});
        QApplication::sendEvent(preview, &release);
        settle();
    }

    // A line that starts with "~" gives numbers that depend on the computer: sizes in pixels, which change
    // with the versions of Qt and of the font, and how far a step got in a given time. tests/window/run.sh
    // leaves the numbers of such a line out of what it compares. A line with "!!" names a problem, and a
    // line with "ok" something found right.

    /// Says so when something isn't as it should be.
    void expect(bool right, const QString &what)
    {
        std::printf("   %s %s\n", right ? "ok" : "!!", qPrintable(what));
        std::fflush(stdout);
    }
    /// How many times the stand-in lp was asked to print.
    static int sentSoFar()
    {
        return int(QDir(qEnvironmentVariable("OUT")).entryList({"*.args"}, QDir::Files).size());
    }
    /// Turns the mouse wheel over a list one notch down.
    void turnWheelOver(QWidget *list)
    {
        QPointF at = list->rect().center();
        QWheelEvent wheel(at, list->mapToGlobal(at), QPoint(), QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(list, &wheel);
        settle();
    }

    /// Writes the printers the stand-ins for lpstat and lpoptions answer with from here on. Each line is
    /// "name|description|make and model|lists", where lists is empty for a driver that lists every setting,
    /// "unreadable" for lists that can't be read, or the codes the driver leaves out, with commas between.
    static void writePrinters(const QStringList &lines)
    {
        QFile file(qEnvironmentVariable("PRINTERS"));
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            std::printf("   !! the list of printers could not be written to '%s'\n", qPrintable(file.fileName()));
            return;
        }
        for (const QString &line : lines) file.write(line.toUtf8() + "\n");
    }
    /// Sets up these printers, then looks for printers as the window does when the person comes back to it.
    void printers(const QStringList &lines)
    {
        writePrinters(lines);
        lookAgain();
    }
    /// Stops the printer system: the stand-in for lpstat says so when the list of printers is gone.
    void stopPrinterSystem()
    {
        QFile::remove(qEnvironmentVariable("PRINTERS"));
        lookAgain();
    }
    void lookAgain()
    {
        w.lookForPrinters();
        settle();
    }
    /// Waits until something is so, for a minute at most, and says whether it came to be so.
    bool until(const std::function<bool()> &so, int ms = 60000)
    {
        QElapsedTimer timer;
        timer.start();
        while (!so() && timer.elapsed() < ms) {
            QApplication::processEvents(QEventLoop::AllEvents, 20);
            QThread::msleep(2);
        }
        return so();
    }
    /// A copy of one of the files under another name, in the folder $MADE: a file a step may change or delete.
    QString made(const QString &name, const QString &from)
    {
        QString path = qEnvironmentVariable("MADE") + "/" + name;
        QFile::remove(path);
        if (!QFile::copy(m_files + "/" + from, path)) std::printf("   !! %s could not be made from %s\n", qPrintable(name), qPrintable(from));
        return path;
    }
    /// The files that wait, by name, in the list's order.
    QString waits() const
    {
        QStringList names;
        for (const QString &path : std::as_const(w.m_waiting)) names << QFileInfo(path).fileName();
        return names.join(" | ");
    }
    /// The entry of a waiting file in the menu of the button at the top.
    QAction *waitingEntry(const QString &name)
    {
        for (QAction *action : w.m_waitingMenu->actions())
            if (action->toolTip().endsWith("/" + name)) return action;
        return nullptr;
    }
    /// Picks a waiting file from the menu of the button at the top.
    void pickWaiting(const QString &name)
    {
        QAction *entry = waitingEntry(name);
        if (!entry) {
            std::printf("   !! %s isn't in the menu of the button at the top\n", qPrintable(name));
            return;
        }
        if (!w.m_waitingNote->isEnabled()) std::printf("   !! the button at the top is off\n");
        entry->trigger();
        settle();
    }
    /// How many sheets on Layout say that their picture is being drawn, and how many show their picture.
    int sheetsSayingDrawing() const
    {
        int count = 0;
        for (SheetCard *card : w.m_layout->cards())
            if (card->picture()->m_waiting && card->picture()->m_front.isNull()) count++;
        return count;
    }
    int sheetsDrawn() const
    {
        int count = 0;
        for (SheetCard *card : w.m_layout->cards())
            if (!card->picture()->m_front.isNull()) count++;
        return count;
    }

    /// What the note at the top of the window says, every line of it.
    QString note() const { return w.m_setupNote->isVisibleTo(&w) ? w.m_setupNote->text() : QString(); }

    /// What a step starts with, before the window is there: the printers set up, and the programs installed.
    static void prepare(const QString &step);

    void run(const QStringList &steps);

private:
    MainWindow &w;
    QString m_files, m_pictures;
};

void WindowCheck::run(const QStringList &steps)
{
    settle();
    for (const QString &step : steps) {
        std::printf("\n=== %s\n", qPrintable(step));
        if (step == "empty") {
            state("nothing open");
            picture("empty");
        } else if (step == "both") {
            // Every page on both sides prints what Print on both sides printed: byte for byte the same.
            open("sample.pdf");
            state("sample.pdf opened: Layout");
            click(w.m_layout->m_both);
            state("every page on both sides");
            picture("both-layout");
            next();
            pick(w.m_profile, "Matte 66 lb");
            state("Print settings");
            next();
            state("Print, before printing");
            picture("both-print");
            qputenv("CASE", "window-front");
            click(w.m_print);
            state("front printed");
            picture("both-turn");
            qputenv("CASE", "window-back");
            click(w.m_print);
            state("back printed");
            // The layout chosen last is how the next file starts: back to one side for the steps after.
            go(Step::Layout);
            click(w.m_layout->m_one);
        } else if (step == "photo") {
            open("p3.jpg");
            state("a photo opens on Print settings: nothing to lay out");
            pick(w.m_profile, "Satin 72 lb, 4x6");
            state("Satin 4x6");
            picture("photo");
            dragPhoto(-300);
            std::printf("   trim after dragging left: %.3f %.3f\n", w.m_trim.x, w.m_trim.y);
            picture("photo-dragged");
            next();
            state("Print");
            qputenv("CASE", "window-photo");
            click(w.m_print);
            state("photo printed: done");
            back();
            click(w.m_whole);
            state("whole photo");
            back();
            state("Back from Print settings: File");
        } else if (step == "pdf") {
            open("kit.pdf");
            state("kit.pdf opened: Layout, every page on one side");
            picture("layout-one-side");
            chooseSheet(0, "Put page 2 on the back");
            state("page 2 on the back of page 1");
            chooseSheet(1, "Put page 4 on the back");
            state("page 4 on the back of page 3, from a sheet of its own");
            chooseSheet(1, "Print page 4 on its own sheet of paper");
            chooseSheet(2, "Put page 5 on the back");
            state("page 4 on a sheet of its own, page 5 on its back");
            chooseSheet(1, "Put page 4 on the back");
            state("page 4 on the back of page 3 again, from the front of a sheet: page 5 gets a sheet of its own");
            chooseSheet(1, "Print page 4 on its own sheet of paper");
            chooseSheet(2, "Move page 4 later");
            chooseSheet(0, "Leave out pages 1 and 2");
            state("page 4 later, pages 1 and 2 left out");
            picture("layout-left-out");
            chooseLeftOut(2, "Put page 2 back");
            state("page 2 back: on a sheet of its own, before page 3");
            click(w.m_layout->m_both);
            state("every page on both sides: pages that follow each other pair up in printing order");
            {
                SheetPicture *sheet = w.m_layout->cards().value(0)->picture();
                QPoint middle = sheet->rect().center();
                QMouseEvent press(QEvent::MouseButtonPress, middle, sheet->mapToGlobal(middle), Qt::LeftButton, Qt::LeftButton, {});
                QMouseEvent release(QEvent::MouseButtonRelease, middle, sheet->mapToGlobal(middle), Qt::LeftButton, Qt::NoButton, {});
                QApplication::sendEvent(sheet, &press);
                QApplication::sendEvent(sheet, &release);
                settle();
            }
            state("the first sheet of paper turned over");
            picture("layout-both-sides");
            click(w.m_layout->m_one);
            chooseLeftOut(1, "Put page 1 back");
            state("every page on one side again, page 1 back");
            next();
            state("Print settings for every page");
            click(w.m_next);
            click(w.m_next);
            state("Next page twice: page 3");
            {
                // A click on a page shows the page as it was: the preview shows how the page sits on the paper, whole.
                QImage before = w.m_first->grab().toImage();
                QPoint middle = w.m_first->viewRect().center();
                QMouseEvent press(QEvent::MouseButtonPress, middle, w.m_first->mapToGlobal(middle), Qt::LeftButton, Qt::LeftButton, {});
                QMouseEvent release(QEvent::MouseButtonRelease, middle, w.m_first->mapToGlobal(middle), Qt::LeftButton, Qt::NoButton, {});
                QApplication::sendEvent(w.m_first, &press);
                QApplication::sendEvent(w.m_first, &release);
                settle();
                bool same = before == w.m_first->grab().toImage();
                std::printf("   %sa click on the page leaves the preview as it was: %d, hover text '%s'\n", same ? "" : "!! ", same,
                    qPrintable(w.m_first->toolTip()));
                // The page on show is the page shrunk straight to the screen's own pixels, also on a scaled screen.
                QRect view = w.m_first->viewRect();
                QImage shown = w.m_first->grab(view).toImage().convertToFormat(QImage::Format_RGB888);
                QImage expected = w.m_first->m_picture.scaled(shown.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                                      .convertToFormat(QImage::Format_RGB888);
                // Most of a page is plain paper, so jagged text shows in how many pixels are clearly off, not in the average.
                int off = 0;
                for (int y = 0; y < shown.height(); y++)
                    for (int x = 0; x < shown.width(); x++)
                        for (int color = 0; color < 3; color++)
                            if (std::abs(int(shown.constScanLine(y)[x * 3 + color]) - int(expected.constScanLine(y)[x * 3 + color])) > 24) {
                                off++;
                                break;
                            }
                std::printf("   ~ the preview at %.2f times: %dx%d pixels\n", w.m_first->devicePixelRatioF(), shown.width(), shown.height());
                expect(off == 0, QString("the preview is the page shrunk to the preview's pixels: %1 of them clearly off").arg(off));
            }
            next();
            state("Print");
            w.m_copies->setValue(2);
            settle();
            state("2 copies");
            picture("print-one-side");
            w.m_copies->setValue(1);
            settle();
            // The trail goes to any step once a file is open.
            for (QPushButton *button : w.m_trail->m_steps)
                if (button->text().endsWith("Layout")) click(button);
            state("Layout from the trail");
            for (QPushButton *button : w.m_trail->m_steps)
                if (button->text().endsWith("Print")) click(button);
            state("Print from the trail");
            // A PDF of one page has nothing to lay out.
            open("bleed-letter.pdf");
            state("a PDF of one page opens on Print settings");
        } else if (step == "thick") {
            openOnSettings("low.pdf", "Matte 66 lb");
            pick(w.m_settings->m_paper, "Thick paper, 0.6");
            state("thick paper");
            picture("thick");
            next();
            state("Print: thick paper goes in one sheet at a time");
            back();
            pick(w.m_profile, "Matte 66 lb");
            state("Matte chosen again");
        } else if (step == "profiles") {
            openOnSettings("kit.pdf", "Luster 72 lb");
            state("Luster chosen");
            pick(w.m_settings->m_size, "8.5x14");
            state("Legal chosen: the list shows Custom settings");
            std::printf("   list entries: %s\n", qPrintable([&] {
                QStringList entries;
                for (int i = 0; i < w.m_profile->count(); i++) entries << w.m_profile->itemText(i);
                return entries.join(" | ");
            }()));
            pick(w.m_profile, "Custom settings");
            state("Custom settings chosen: nothing changes");
            pick(w.m_settings->m_size, "8.5x11");
            state("Letter again: the settings match Luster again");
            pick(w.m_settings->m_ink, "Grayscale");
            pick(w.m_profile, "Luster 72 lb");
            state("Luster chosen again: the profile's settings come back");
        } else if (step == "small") {
            w.resize(200, 200);
            settle();
            std::printf("   ~ asked for 200x200, window is %dx%d (smallest %dx%d)\n", w.width(), w.height(),
                w.minimumSizeHint().width(), w.minimumSizeHint().height());
            open("kit.pdf");
            picture("small");
            resizeTo(QSize(1360, 900));
        } else if (step == "notes") {
            state("setup note");
            picture("notes");
        } else if (step == "profile-actions") {
            openOnSettings("kit.pdf", "Luster 72 lb");
                auto file = [] {
                    QFile saved(SavedSettings::filePath());
                    if (!saved.open(QIODevice::ReadOnly)) return QJsonObject();
                    return QJsonDocument::fromJson(saved.readAll()).object();
                };
                auto show = [&](const char *what) {
                    QJsonObject json = file();
                    std::printf("   %s:\n", what);
                    for (const QJsonValue &value : json.value("Profiles").toArray()) {
                        QJsonObject profile = value.toObject();
                        std::printf("     '%s' built-in '%s' edited %d paper %s size %s\n",
                            qPrintable(profile.value("Name").toString()), qPrintable(profile.value("BuiltIn").toString()),
                            profile.value("Edited").toBool(), qPrintable(profile.value("Paper").toString()),
                            qPrintable(profile.value("Size").toString()));
                    }
                    QStringList removed;
                    for (const QJsonValue &id : json.value("RemovedBuiltIns").toArray()) removed << id.toString();
                    std::printf("     deleted built-ins: [%s], chosen %d, main list '%s'\n", qPrintable(removed.join(", ")),
                        json.value("Selected").toInt(), qPrintable(w.m_profile->currentText()));
                };
                // Works in the Edit profiles window once the window is open, the way a person would.
                auto inWindow = [&](const std::function<void(ProfilesDialog *)> &work) {
                    QTimer::singleShot(400, [&, work] {
                        auto *dialog = qobject_cast<ProfilesDialog *>(QApplication::activeModalWidget());
                        if (!dialog) {
                            std::printf("   !! no Edit profiles window\n");
                            return;
                        }
                        work(dialog);
                    });
                    w.m_editProfiles->click();
                    settle();
                };
                auto list = [](ProfilesDialog *d) {
                    QStringList rows;
                    for (int i = 0; i < d->m_list->count(); i++) {
                        QString marker = d->m_list->item(i)->data(Qt::UserRole).toString();
                        rows << d->m_list->item(i)->text() + (marker.isEmpty() ? "" : " [" + marker + "]");
                    }
                    return rows.join(" | ");
                };
                auto window = [&](ProfilesDialog *d, const char *what) {
                    std::printf("   window, %s:\n     list: %s\n     chosen '%s', name '%s', paper '%s'\n     line '%s'%s, Save%s, Delete%s\n",
                        what, qPrintable(list(d)), qPrintable(d->m_list->currentItem() ? d->m_list->currentItem()->text() : ""),
                        qPrintable(d->m_name->text()), qPrintable(d->m_settings->m_paper->currentText()),
                        qPrintable(d->m_summary->text()), d->m_summary->isVisible() ? "" : " (hidden)",
                        d->m_save->isEnabled() ? " on" : " off", d->m_delete->isEnabled() ? " on" : " off");
                };
                auto rowOf = [](ProfilesDialog *d, const QString &start) {
                    for (int i = 0; i < d->m_list->count(); i++)
                        if (d->m_list->item(i)->text().startsWith(start)) return i;
                    return -1;
                };
                auto type = [&](ProfilesDialog *d, const QString &name) {
                    d->m_name->setText(name);
                    emit d->m_name->textEdited(name);
                    wait(100);
                };
                auto chooseIn = [&](QComboBox *box, const QString &start) {
                    for (int i = 0; i < box->count(); i++)
                        if (box->itemText(i).startsWith(start)) {
                            box->setCurrentIndex(i);
                            emit box->activated(i);
                            wait(100);
                            return;
                        }
                };
                // Presses a button in the question that comes up next.
                auto answer = [](const QString &button) {
                    QTimer::singleShot(400, [button] {
                        QWidget *question = QApplication::activeModalWidget();
                        for (QPushButton *press : question ? question->findChildren<QPushButton *>() : QList<QPushButton *>())
                            if (labelOf(press) == button) {
                                press->click();
                                return;
                            }
                        std::printf("   !! no %s button\n", qPrintable(button));
                    });
                };

                pick(w.m_profile, "Matte 66 lb");
                inWindow([&](ProfilesDialog *d) {
                    window(d, "as opened");
                    for (QComboBox *list : d->m_settings->findChildren<QComboBox *>())
                        if (list->width() < list->sizeHint().width())
                            std::printf("   !! the Edit profiles window's list '%s' is %d wide, its longest entry needs %d\n",
                                qPrintable(list->currentText()), list->width(), list->sizeHint().width());
                    d->grab().save(m_pictures + "/profiles-window.png");
                    d->m_list->setCurrentRow(rowOf(d, "Matte 66 lb"));
                    chooseIn(d->m_settings->m_paper, "Epson Premium Glossy, high");
                    window(d, "Matte's paper type changed");
                    type(d, "My matte");
                    window(d, "Matte renamed");
                    d->m_new->click();
                    wait(100);
                    std::printf("     the name is ready to type over: %d\n", d->m_name->selectedText() == d->m_name->text());
                    type(d, "Own one");
                    d->m_list->setCurrentRow(rowOf(d, "Satin 72 lb, 4x6"));
                    d->m_duplicate->click();
                    wait(100);
                    window(d, "after New and Duplicate");
                    d->m_list->setCurrentRow(rowOf(d, "Plain"));
                    d->m_delete->click();
                    wait(100);
                    window(d, "Plain deleted");
                    int own = rowOf(d, "Own one");
                    int copy = rowOf(d, "Satin 72 lb, 4x6 (copy)");
                    d->m_list->setCurrentRow(own);
                    type(d, "MY MATTE");
                    window(d, "a name used twice");
                    d->grab().save(m_pictures + "/profiles-window-error.png");
                    d->m_list->setCurrentRow(copy);
                    type(d, "my matte");
                    window(d, "a name used three times");
                    d->m_list->setCurrentRow(rowOf(d, "My matte"));
                    window(d, "the first profile with that name chosen");
                    d->m_list->setCurrentRow(own);
                    type(d, "");
                    window(d, "no name");
                    d->m_list->setCurrentRow(copy);
                    type(d, "");
                    window(d, "two without a name");
                    type(d, "Satin 72 lb, 4x6 (copy)");
                    d->m_list->setCurrentRow(own);
                    type(d, "Own one");
                    d->grab().save(m_pictures + "/profiles-window-changed.png");
                    answer("Keep editing");
                    d->m_cancel->click();
                    wait(1000);
                    window(d, "after Cancel, then Keep editing");
                    d->m_save->click();
                });
                show("after Save");
                inWindow([&](ProfilesDialog *d) {
                    window(d, "opened again");
                    d->m_cancel->click();  // nothing changed: no question
                });
                std::printf("   Cancel with nothing changed closed the window: %d\n", QApplication::activeModalWidget() == nullptr);
                inWindow([&](ProfilesDialog *d) {
                    d->m_list->setCurrentRow(0);
                    type(d, "Thrown away");
                    answer("Discard changes");
                    d->m_cancel->click();
                    wait(1000);
                });
                show("after a rename, Cancel, then Discard changes");
                pick(w.m_settings->m_ink, "Grayscale");
                inWindow([&](ProfilesDialog *d) {
                    d->m_new->click();
                    wait(100);
                    type(d, "From print settings");
                    window(d, "New from print settings in grayscale");
                    std::printf("     ink of the new profile: %s\n", qPrintable(d->m_settings->m_ink->currentText()));
                    d->m_save->click();
                });
                show("after saving a profile made from the print settings");
        } else if (step == "advice") {
            // A PDF like the one in the user's report: two wide pages and a tall one, on 5x7 paper.
            openOnSettings("chest.pdf", "Satin 72 lb, 5x7");
            state("chest.pdf on 5x7, every page");
            picture("advice");
            go(Step::Layout);
            chooseSheet(1, "Leave out page 2");
            next();
            state("page 2 left out: the advice covers pages 1 and 3");
            next();
            inNextWindow([](QWidget *question) {
                QLabel *words = question->findChild<QLabel *>("qt_msgbox_label");
                std::printf("   question: '%s'\n", qPrintable(words ? words->text() : QString()));
                for (QPushButton *button : question->findChildren<QPushButton *>())
                    if (labelOf(button) == "Cancel") button->click();
            });
            click(w.m_print);
            state("Start printing, then Cancel at the question about artwork cut off: nothing printed, nothing locked");
            back();
            go(Step::Layout);
            chooseLeftOut(2, "Put page 2 back");
            next();
            click(w.m_shrink);
            state("shrinking on");
            picture("shrunk");
            click(w.m_next);
            click(w.m_next);
            state("shrinking on, page 3");
            next();
            chooseRun(0, "Skip page 1");
            chooseRun(0, "Skip page 2");
            state("pages 1 and 2 skipped");
            qputenv("CASE", "window-shrunk-3");
            click(w.m_print);
            state("page 3 printed shrunk");
            back();
            pick(w.m_settings->m_size, "8.5x11");
            state("Letter: every page fits, shrinking off and greyed out");
            picture("letter-fits");
            pick(w.m_settings->m_size, "5x7");
            state("5x7 again: shrinking available again, off");
            go(Step::Layout);
            click(w.m_layout->m_both);
            next();
            state("both sides on 5x7");
            picture("both-sides-advice");
            next();
            state("Print: done before, with pages 1 and 2 skipped");
            qputenv("CASE", "window-chest-front");
            click(w.m_print);
            state("Print again: everything to print again, the front printed: turn the paper over");
            click(w.m_stop);
            state("Stop: the printer and copies can change");
            w.m_copies->setValue(2);
            settle();
            state("2 copies: the sheet of paper starts again from its front, 2 sheets to load");
            qputenv("CASE", "window-chest-front-2");
            click(w.m_print);
            state("2 fronts printed: turn the paper over, both sheets");
            click(w.m_stop);
            w.m_copies->setValue(1);
            settle();
            go(Step::Layout);
            click(w.m_layout->m_one);
            open("p3.jpg");
            state("a photo: no shrinking");
        } else if (step == "panel") {
            // The chest on 5x7 paper: pages bigger than the paper.
            openOnSettings("chest.pdf", "Satin 72 lb, 5x7");
            state("chest.pdf on 5x7");
            picture("panel-bigger");
            w.m_fit->m_size->click();
            settle();
            state("the recommended size: only the paper size changes, and the panel goes");
            pick(w.m_profile, "Satin 72 lb, 5x7");
            w.m_fit->m_sizes->actions().value(1)->trigger();
            settle();
            state("the second size in the menu");
            pick(w.m_profile, "Satin 72 lb, 5x7");
            w.m_fit->m_shrink->click();
            settle();
            state("shrinking from the panel: the checkbox is on, and the panel goes");
            click(w.m_shrink);
            state("shrinking off again: the panel is back");
            go(Step::Layout);
            click(w.m_layout->m_both);
            next();
            state("both sides");
            go(Step::Layout);
            click(w.m_layout->m_one);
            // Artwork to the edges of a Letter page, on Letter paper with borders.
            openOnSettings("bleed-letter.pdf", "Luster 72 lb");
            state("a Letter page with artwork to its edges");
            picture("panel-edges");
            w.m_fit->m_borderless->click();
            settle();
            state("Borderless from the panel");
            // Thick paper and artwork low on the page.
            openOnSettings("low.pdf", "Luster 72 lb");
            pick(w.m_settings->m_paper, "Thick paper, 0.6");
            state("thick paper, artwork low on the page");
            picture("panel-thick");
            w.m_fit->m_size->click();
            settle();
            state("the recommended size for thick paper");
            // A page too long to draw.
            openOnSettings("long.pdf", "Luster 72 lb");
            state("a page 30 inches long");
            picture("panel-long");
            w.m_fit->m_shrink->click();
            settle();
            state("shrinking from the panel");
        } else if (step == "panel-sizes") {
            // The longest label: a Letter page with artwork to its edges on Letter paper with borders.
            openOnSettings("bleed-letter.pdf", "Luster 72 lb");
            int problems = 0;
            QSize smallest = w.minimumSizeHint();
            for (QSize size : {smallest, QSize(1360, 900), QSize(1900, 1200)}) {
                resizeTo(size);
                QString name = QString("panel-%1x%2").arg(w.width()).arg(w.height());
                problems += checkPanelLayout(qPrintable(name));
                problems += checkSettingsWidths(qPrintable(name));
                picture(name);
            }
            // Two causes: a line for the second cause under the first.
            openOnSettings("mixed.pdf", "Luster 72 lb");
            for (QSize size : {smallest, QSize(1360, 900), QSize(1900, 1200)}) {
                resizeTo(size);
                QString name = QString("two-causes-%1x%2").arg(w.width()).arg(w.height());
                problems += checkPanelLayout(qPrintable(name));
                picture(name);
            }
            // A narrow window with the longest headline: the chest, all three causes' worth of words.
            openOnSettings("chest.pdf", "Satin 72 lb, 5x7");
            resizeTo(smallest);
            problems += checkPanelLayout("chest, smallest window");
            picture("panel-chest-smallest");
            resizeTo(QSize(1360, 900));
            std::printf("   layout problems: %d\n", problems);
        } else if (step == "journey") {
            // One side: skip, print, print again, Stop, keep the plan, done, print again.
            openOnSettings("kit.pdf", "Luster 72 lb");
            next();
            state("kit.pdf: every page in one step");
            chooseRun(0, "Skip page 3");
            state("page 3 skipped");
            qputenv("CASE", "plan-run-1");
            click(w.m_print);
            state("the step printed: pages 1, 2, 4 and 5 done, page 3 skipped: done");
            picture("journey-done");
            chooseRun(0, "Print page 2 again");
            chooseRun(0, "Don't skip page 3");
            state("page 2 to print again, page 3 not skipped: printing goes on");
            qputenv("CASE", "plan-again");
            click(w.m_print);
            state("pages 2 and 3 printed: done");
            qputenv("CASE", "plan-print-again");
            click(w.m_print);
            state("Print again: every page printed again, done");
            picture("print-done");
            next();
            state("Print another file: the File step");
            next();
            next();
            next();
            state("on through to Print again: done");
            // Two-sided and one-sided sheets of paper mixed, and different settings.
            go(Step::Layout);
            chooseSheet(0, "Put page 2 on the back");
            state("a change after everything printed: a new job");
            chooseSheet(2, "Put page 5 on the back");
            next();
            state("pages 1 and 2 and pages 4 and 5 on both sides");
            next();
            state("Print: front, back, page 3, front, back");
            picture("journey-mixed");
            qputenv("CASE", "plan-mixed-1");
            click(w.m_print);
            state("Start printing: page 1 printed, turn the paper over; copies and printer locked, Back off");
            picture("journey-turn");
            // Closing the file and opening it again goes on where printing stopped.
            open("sample.pdf");
            state("another file: a plan of its own");
            open("kit.pdf");
            state("kit.pdf again: printing goes on where it stopped");
            picture("journey-resumed");
            qputenv("CASE", "plan-mixed-2");
            click(w.m_print);
            qputenv("CASE", "plan-mixed-3");
            click(w.m_print);
            state("the back and page 3 printed");
            click(w.m_stop);
            state("Stop: the printer and copies can change, Back is on, printing goes on with page 4");
            qputenv("CASE", "plan-mixed-4");
            click(w.m_print);
            chooseRun(4, "Skip page 5");
            state("page 4 printed, then its back skipped: done, the printer and copies free again without Stop");
            chooseRun(0, "Print pages 1 and 2 again");
            state("pages 1 and 2 to print again: a new sheet of paper for both sides");
            chooseRun(4, "Don't skip page 5");
            state("page 5 not skipped: only page 5 to print, its front printed");
            chooseRun(0, "Skip pages 1 and 2");
            state("the sheet of pages 1 and 2 skipped from its front: both sides");
            chooseRun(1, "Don't skip pages 1 and 2");
            state("from the back's step, the whole sheet not skipped");
            go(Step::Layout);
            click(w.m_layout->m_one);
            // Shrinking goes on as it started when printing goes on.
            PlanFile::clear();
            openOnSettings("chest.pdf", "Satin 72 lb, 5x7");
            go(Step::Layout);
            click(w.m_layout->m_both);
            next();
            click(w.m_shrink);
            next();
            qputenv("CASE", "plan-shrunk-front");
            click(w.m_print);
            state("chest on both sides, shrunk: the front printed");
            open("kit.pdf");
            open("chest.pdf");
            state("chest again: printing goes on, still shrunk");
            go(Step::Layout);
            click(w.m_layout->m_one);
            PlanFile::clear();
            open("chest.pdf");
            go(Step::Settings);
            state("chest opened again by hand: shrinking off, as for each file opened");
        } else if (step == "papers") {
            // An 11 x 17 page and a Letter page with artwork to its edges, on Letter paper with borders.
            openOnSettings("mixed.pdf", "Luster 72 lb");
            state("mixed.pdf on Letter: the panel offers different paper for each page");
            w.m_fit->m_groups->click();
            settle();
            state("each page with its own print settings: two Print settings steps");
            picture("papers-settings-1");
            next();
            state("the second Print settings");
            picture("papers-settings-2");
            pick(w.m_settings->m_ink, "Grayscale");
            back();
            state("back to the first: its own ink kept");
            next();
            next();
            state("Print: two steps, the second changes the paper");
            picture("papers-print");
            qputenv("CASE", "papers-run-1");
            click(w.m_print);
            qputenv("CASE", "papers-run-2");
            click(w.m_print);
            state("both steps printed");
            std::printf("   sent: page 1 on %s, page 2 on %s\n", qPrintable(sizeSent("papers-run-1")), qPrintable(sizeSent("papers-run-2")));
            // Settings changed to the same as others stay apart while on show, and become one on leaving.
            back();
            pick(w.m_settings->m_ink, "Color");
            pick(w.m_settings->m_size, "11x17");
            state("the second settings changed to the first's size, kept apart while on show");
            w.m_settings->m_borderless->click();
            settle();
            state("and Borderless off: the same settings as the first, still apart");
            back();
            state("Back: one set of settings for both pages");
        } else if (step == "other-settings") {
            openOnSettings("kit.pdf", "Luster 72 lb");
            inNextWindow([this](QWidget *window) {
                auto *list = window->findChild<QListWidget *>();
                std::printf("   window '%s': '%s'\n", qPrintable(window->windowTitle()),
                    qPrintable(window->findChild<QLabel *>()->text()));
                QStringList rows;
                for (int i = 0; i < list->count(); i++) rows << list->item(i)->text();
                std::printf("     rows: %s\n", qPrintable(rows.join(" | ")));
                QPushButton *use = nullptr;
                for (QPushButton *button : window->findChildren<QPushButton *>())
                    if (labelOf(button) == "Use other print settings") use = button;
                std::printf("     Use other print settings with nothing chosen%s\n", off(use));
                for (int i = 0; i < list->count(); i++) list->item(i)->setCheckState(Qt::Checked);
                std::printf("     with every page chosen%s\n", off(use));
                list->item(0)->setCheckState(Qt::Unchecked);
                list->item(1)->setCheckState(Qt::Unchecked);
                list->item(2)->setCheckState(Qt::Unchecked);
                std::printf("     with pages 4 and 5 chosen%s\n", off(use));
                window->grab().save(m_pictures + "/other-settings-window.png");
                use->click();
            });
            click(w.m_otherSettings);
            state("pages 4 and 5 with other print settings: their own step");
            pick(w.m_settings->m_size, "8.5x14");
            state("pages 4 and 5 on Legal");
            next();
            state("Print: a change of paper");
            back();
            pick(w.m_settings->m_size, "8.5x11");
            back();
            state("pages 4 and 5 back on Letter, then Back: one set of settings again");
            // Cancel changes nothing.
            inNextWindow([](QWidget *window) {
                for (QPushButton *button : window->findChildren<QPushButton *>())
                    if (labelOf(button) == "Cancel") button->click();
            });
            click(w.m_otherSettings);
            state("Cancel: nothing changed");
            // Three sets of settings; the first changed to the second's: Next moves on to the third.
            auto split = [&](QList<int> rows) {
                inNextWindow([rows](QWidget *window) {
                    auto *list = window->findChild<QListWidget *>();
                    for (int row : rows) list->item(row)->setCheckState(Qt::Checked);
                    for (QPushButton *button : window->findChildren<QPushButton *>())
                        if (labelOf(button) == "Use other print settings") button->click();
                });
                click(w.m_otherSettings);
            };
            split({2, 3, 4});
            pick(w.m_settings->m_size, "8.5x14");
            split({1, 2});
            pick(w.m_settings->m_size, "210x297");
            state("pages 3 to 5 split again: pages 4 and 5 on A4");
            expect(w.m_notice->text().contains("Page 4 is 8.5 x 11 in"), "the note is about page 4");
            go(Step::Settings);
            state("three sets of settings: pages 1 and 2 on Letter");
            expect(w.m_notice->isEmpty(), "page 1, on its own size of paper, has no note");
            pick(w.m_settings->m_size, "8.5x14");
            next();
            state("pages 1 and 2 changed to Legal, the same as page 3, then Next: the A4 pages");
            expect(w.m_notice->text().contains("Page 4 is 8.5 x 11 in"), "the note is about page 4 again");
            go(Step::Settings);
            pick(w.m_settings->m_size, "8.5x11");
            next();
            next();
            state("back to Letter, and through to Print");
        } else if (step == "two-causes") {
            openOnSettings("mixed.pdf", "Luster 72 lb");
            state("an 11 x 17 page and a Letter page to its edges, on Letter");
        } else if (step == "opening-size") {
            QRect room = QGuiApplication::primaryScreen()->availableGeometry();
            std::printf("   ~ the window opened %dx%d on a screen with %dx%d to spare\n", w.width(), w.height(), room.width(), room.height());
            openOnSettings("kit.pdf", "Luster 72 lb");
            checkSettingsWidths("as opened");
            // The longest entries, chosen, in every list.
            pick(w.m_settings->m_paper, "Epson Photo Quality Ink Jet, standard");
            pick(w.m_profile, "Thin Glossy 30 lb");
            pick(w.m_settings->m_paper, "Thick paper, 0.8");
            checkSettingsWidths("the longest entries chosen");
            picture("longest-entries");
            pick(w.m_profile, "Luster 72 lb");
        } else if (step == "tour") {
            // Every step at the size the window opens at, and at its smallest: nothing cut short, nothing on top of another.
            QSize opened = w.size();
            int problems = 0;
            for (QSize size : {opened, w.minimumSizeHint()}) {
                resizeTo(size);
                QString at = QString("%1x%2").arg(w.width()).arg(w.height());
                auto look = [&](const QString &name) {
                    settle();
                    problems += checkStepLayout(qPrintable(name + " " + at));
                    picture("tour-" + name + "-" + at);
                };
                go(Step::File);
                look("file");
                PlanFile::clear();  // the pass before left printing unfinished
                open("chest.pdf");
                click(w.m_layout->m_both);
                look("layout");
                next();
                pick(w.m_profile, "Satin 72 lb, 5x7");
                look("settings");
                problems += checkPanelLayout(qPrintable("settings " + at));
                problems += checkSettingsWidths(qPrintable("settings " + at));
                pick(w.m_settings->m_size, "8.5x11");
                next();
                look("print");
                qputenv("CASE", "tour-front");
                click(w.m_print);
                look("print-turn");
                click(w.m_stop);
                go(Step::Layout);
                click(w.m_layout->m_one);
            }
            resizeTo(opened);
            std::printf("   layout problems: %d\n", problems);
        } else if (step == "screen") {
            // The usable room on a screen: the size given, less the title bar and a taskbar.
            QSize usable = QGuiApplication::primaryScreen()->size() - QSize(0, 74);
            QScrollArea *scroll = settingsScroll();
            auto measure = [&](const char *what) {
                resizeTo(usable);
                std::printf("   ~ %s on %dx%d: the settings scroll by %d, panel %s, %d high (needs %d), %d other cause(s), shrink%s\n", what,
                    w.width(), w.height(), scroll->verticalScrollBar()->maximum(), w.m_fit->isVisibleTo(&w) ? "shown" : "hidden",
                    w.m_fit->height(), w.m_fit->layout()->totalHeightForWidth(w.m_fit->width()),
                    int(w.m_fit->m_otherLines->count()), w.m_fit->m_shrink->isVisibleTo(w.m_fit) ? " shown" : " hidden");
                checkSettingsWidths(what);
                picture(QString("screen-%1").arg(QString(what).section(',', 0, 0).replace(' ', '-')));
            };
            openOnSettings("chest.pdf", "Satin 72 lb, 5x7");
            measure("chest on 5x7, one cause");
            openOnSettings("mixed.pdf", "Luster 72 lb");
            measure("two causes");
            openOnSettings("long.pdf", "Luster 72 lb");
            measure("the error");
            openOnSettings("chest.pdf", "Luster 72 lb");
            measure("no panel");
        } else if (step == "panel-room") {
            // How tall the window has to be, 1360 wide, for nothing in Print settings to need scrolling.
            QScrollArea *scroll = settingsScroll();
            // The smallest height, in steps of 10, at which nothing scrolls: taller never scrolls more, so each
            // try halves what's left to try.
            auto room = [&](const char *what) {
                auto fits = [&](int height) {
                    resizeTo(QSize(1360, height));
                    return w.height() == height && scroll->verticalScrollBar()->maximum() == 0;
                };
                if (!fits(1500)) {
                    std::printf("   %s: more than 1500 high\n", what);
                    return;
                }
                int low = 49, high = 150;  // in tens: 490 is too short to try, 1500 fits
                while (high - low > 1) {
                    int middle = (low + high) / 2;
                    if (fits(middle * 10)) high = middle;
                    else low = middle;
                }
                fits(high * 10);
                std::printf("   ~ %s: the window needs %d high (panel %s, %d high)\n", what, high * 10,
                    w.m_fit->isVisibleTo(&w) ? "shown" : "hidden", w.m_fit->isVisibleTo(&w) ? w.m_fit->height() : 0);
            };
            openOnSettings("chest.pdf", "Satin 72 lb, 5x7");
            room("chest on 5x7, one cause");
            pick(w.m_settings->m_size, "8.5x11");
            room("chest on Letter, no panel");
            openOnSettings("mixed.pdf", "Luster 72 lb");
            room("an 11 x 17 page and a Letter page to its edges, on Letter: two causes");
            openOnSettings("long.pdf", "Luster 72 lb");
            room("a page 30 inches long: the error");
            resizeTo(QSize(1360, 900));
        } else if (step == "long") {
            openOnSettings("long.pdf", "Luster 72 lb");
            state("a page 30 inches long");
            picture("long");
            click(w.m_shrink);
            state("shrinking on");
            picture("long-shrunk");
        } else if (step == "drag-on-print") {
            // Dragging the photo on Print changes the part that prints, as on Print settings.
            open("wide.png");
            pick(w.m_settings->m_size, "8.5x11");
            next();
            Trim before = w.m_trim;
            dragPhoto(w.m_printPreview, QPointF(0, 80));
            dragPhoto(w.m_printPreview, QPointF(80, 0));
            expect(!(w.m_trim == before), "the drag on Print chose another part of the photo");
            expect(w.m_printPreview->m_key && w.m_printPreview->m_key->trim == w.m_trim, "the preview shows the part that prints");
        } else if (step == "wheel") {
            // The mouse wheel over a list scrolls the column, and chooses nothing.
            openOnSettings("kit.pdf", "Luster 72 lb");
            Profile before = w.m_saved.current;
            for (QComboBox *list : {w.m_profile, w.m_settings->m_paper, w.m_settings->m_size, w.m_settings->m_source, w.m_settings->m_ink})
                turnWheelOver(list);
            expect(w.m_saved.current.sameSettings(before) && w.m_plan.paper(0).sameSettings(before), "the settings stay as they were");
            QSize opened = w.size();
            resizeTo(QSize(w.minimumSizeHint().width(), w.minimumSizeHint().height()));
            QScrollBar *bar = settingsScroll()->verticalScrollBar();
            bar->setValue(0);
            turnWheelOver(w.m_settings->m_paper);
            expect(bar->maximum() == 0 || bar->value() > 0, QString("the column scrolls: %1 of %2").arg(bar->value()).arg(bar->maximum()));
            resizeTo(opened);
        } else if (step == "leave-out-last") {
            // Leaving out the last page still to print finishes the job, and the printed pages stay printed.
            openOnSettings("kit.pdf", "Luster 72 lb");
            w.m_plan.setPaperOf({5}, w.m_plan.paper(0));
            Profile other = w.m_plan.paper(0);
            other.ink = "MONO";
            w.m_plan.setPaper(w.m_plan.paperOf(5), other);
            go(Step::Print);
            qputenv("CASE", "leave-out");
            click(w.m_print);
            click(w.m_stop);
            go(Step::Layout);
            chooseSheet(4, "Leave out page 5");
            expect(w.m_plan.isFinished() && w.m_plan.state(1) == PrintPlan::State::Done, "pages 1 to 4 are still printed: " + planText());
        } else if (step == "between-sides") {
            // A change between a front and its back prints the front again, on a new sheet of paper.
            auto frontPrinted = [&] {
                PlanFile::clear();
                open("sample.pdf");
                if (w.m_layout->m_both->isEnabled()) click(w.m_layout->m_both);
                next();
                pick(w.m_profile, "Matte 66 lb");
                next();
                qputenv("CASE", "between");
                click(w.m_print);
                click(w.m_stop);
                expect(w.m_plan.state(1) == PrintPlan::State::Done, "the front is printed");
                go(Step::Settings);
            };
            frontPrinted();
            pick(w.m_profile, "Matte 66 lb");
            expect(w.m_plan.state(1) == PrintPlan::State::Done, "the same profile again changes nothing");
            pick(w.m_settings->m_size, "210x297");
            expect(w.m_plan.state(1) == PrintPlan::State::ToDo, "another paper size: the front prints again");
            next();
            state("the front to print again");
            frontPrinted();
            pick(w.m_settings->m_ink, "Grayscale");
            expect(w.m_plan.state(1) == PrintPlan::State::ToDo, "another ink: the front prints again");
            // Shrinking, turned on between the sides.
            PlanFile::clear();
            openOnSettings("chest.pdf", "Satin 72 lb, 5x7");
            go(Step::Layout);
            if (w.m_layout->m_both->isEnabled()) click(w.m_layout->m_both);
            go(Step::Print);
            click(w.m_print);
            click(w.m_stop);
            expect(w.m_plan.state(1) == PrintPlan::State::Done, "the front is printed at its true size");
            go(Step::Settings);
            click(w.m_shrink);
            expect(w.percent() < 100 && w.m_plan.state(1) == PrintPlan::State::ToDo, "shrinking turned on: the front prints again");
            // Kept plans go on as they are: nothing changed.
            go(Step::Print);
            click(w.m_print);
            open("kit.pdf");
            open("chest.pdf");
            expect(w.percent() < 100 && w.m_plan.state(1) == PrintPlan::State::Done, "opened again: the front is still printed");
            go(Step::Layout);
            click(w.m_layout->m_one);
            PlanFile::clear();
        } else if (step == "printer-gone") {
            // The backs never go to another printer than the fronts.
            FoundPrinter first{"First", "First printer", "1.2.44", QSet<QString>()}, second{"Second", "Second printer", "1.2.44", QSet<QString>()};
            w.m_search = PrinterSearch{{first, second}, false, {}};
            w.m_saved.printer = "Second";
            open("sample.pdf");
            click(w.m_layout->m_both);
            go(Step::Print);
            w.m_search = PrinterSearch{{first, second}, false, {}};
            w.refresh();
            qputenv("CASE", "gone");
            click(w.m_print);
            w.m_search = PrinterSearch{{first}, false, {}};
            w.refresh();
            state("the printer is gone between the sides");
            expect(!w.chosenPrinter() && !w.m_print->isEnabled(), "nothing prints on the other printer");
            picture("printer-gone");
            w.m_search = PrinterSearch{{first, second}, false, {}};
            w.refresh();
            expect(w.m_print->isEnabled() && w.chosenPrinter()->name == "Second", "the printer is back: printing goes on");
            w.m_search = PrinterSearch{{first}, false, {}};
            w.refresh();
            click(w.m_stop);
            expect(w.m_print->isEnabled() && w.chosenPrinter()->name == "First", "after Stop, the other printer can be used");
            go(Step::Layout);
            click(w.m_layout->m_one);
            PlanFile::clear();
        } else if (step == "copies-fail") {
            // The stand-in lp refuses a copy: the next try sends only the copies left.
            open("kit.pdf");
            go(Step::Print);
            w.m_copies->setValue(3);
            settle();
            int before = sentSoFar();
            qputenv("CASE", "copies");
            qputenv("FAIL_AT", QByteArray::number(before + 5));  // page 2, the second copy
            click(w.m_print);
            state("2 of the 15 copies after page 1 not sent");
            expect(sentSoFar() - before == 4 && w.m_plan.state(1) == PrintPlan::State::Done && w.m_plan.copiesLeft(2) == 2, "page 1 is printed, and 2 copies of page 2 are left");
            qunsetenv("FAIL_AT");
            click(w.m_print);
            expect(sentSoFar() - before == 15 && w.m_plan.isFinished(), QString("%1 copies sent in all").arg(sentSoFar() - before));
        } else if (step == "long-list") {
            // However many pages, the window fits on a screen.
            open("many-pages.pdf");
            if (w.m_layout->m_one->isEnabled()) click(w.m_layout->m_one);
            go(Step::Print);
            state("250 pages in one step");
            std::printf("   ~ the smallest height on Print is %d\n", w.minimumSizeHint().height());
            expect(w.minimumSizeHint().height() <= 760, "with 250 pages, the window on Print fits on a screen 768 high");
        } else if (step == "close-while-sending") {
            // The last step: closing stops the sending. The page on its way to the printer is sent and marked printed,
            // no page after it is sent, then the app ends.
            PlanFile::clear();
            open("kit.pdf");
            go(Step::Layout);
            if (w.m_layout->m_one->isEnabled()) click(w.m_layout->m_one);
            w.m_plan.setPaperOf({5}, w.m_plan.paper(0));
            Profile other = w.m_plan.paper(0);
            other.ink = "MONO";
            w.m_plan.setPaper(w.m_plan.paperOf(5), other);
            go(Step::Print);
            int before = sentSoFar();
            qputenv("CASE", "closing");
            w.m_print->click();
            QElapsedTimer timer;
            timer.start();
            while (!w.m_sending && timer.elapsed() < 30000) wait(5);
            bool ended = false;
            QObject::connect(qApp, &QCoreApplication::aboutToQuit, &w, [&ended] { ended = true; });
            QTimer::singleShot(0, &w, [this] { w.close(); });
            QTimer::singleShot(60000, qApp, [] { QCoreApplication::exit(3); });
            int result = QApplication::exec();
            int sent = sentSoFar() - before;
            expect(ended && result == 0, "the app ends by itself");
            std::printf("   ~ %d of the 4 pages were sent\n", sent);
            expect(sent < 4, "no page after the page on its way was sent");
            // A plan is kept once a page is sent.
            std::optional<PrintPlan> kept = PlanFile::load(w.m_file->filePath(), w.m_file->written(), 5);
            bool matches = sent == 0 ? !kept : kept.has_value();
            for (int page = 1; matches && kept && page <= 5; page++)
                matches = kept->state(page) == (page <= sent ? PrintPlan::State::Done : PrintPlan::State::ToDo);
            expect(matches, "the plan kept says the pages sent are printed, and no page after them");
            return;
        } else if (step == "look") {
            // What coming back to the window does.
            lookAgain();
            state("looked for printers again");
        } else if (step == "no-printer") {
            // A first start with no ET-8550 set up: the window says what to install, a PDF still opens, and nothing
            // prints. The app finds a printer set up meanwhile when the person comes back to the window.
            state("no ET-8550 is set up");
            expect(note().contains("No ET-8550 set up with Epson's driver was found"), "the note says that no ET-8550 was found");
            picture("no-printer");
            open("kit.pdf");
            go(Step::Print);
            state("a PDF on Print");
            expect(!w.chosenPrinter() && !w.m_print->isEnabled(), "nothing can be printed");
            picture("no-printer-print");
            printers({WithDriver, OtherPrinter});
            state("the ET-8550 was set up meanwhile");
            expect(note().isEmpty() && w.m_print->isEnabled() && w.chosenPrinter() && w.chosenPrinter()->name == "ET-8550",
                "the note is gone, and the PDF can be printed on the ET-8550");
            expect(w.m_printer->count() == 1, "the printer of another make isn't on the list");
        } else if (step == "printer-without-driver") {
            // The desktop set the ET-8550 up by itself, without Epson's driver.
            state("an ET-8550 without Epson's driver");
            expect(note().contains("An ET-8550 was found, but that ET-8550 isn't set up with Epson's driver"), "the note says what the ET-8550 lacks");
            picture("printer-without-driver");
            open("kit.pdf");
            go(Step::Print);
            expect(!w.chosenPrinter() && !w.m_print->isEnabled(), "nothing can be printed");
            printers({WithoutDriver, WithDriver});
            state("the ET-8550 was added again with Epson's driver");
            expect(note().isEmpty() && w.m_print->isEnabled() && w.m_printer->count() == 1 && w.chosenPrinter()->name == "ET-8550",
                "only the ET-8550 with Epson's driver is on the list, and the PDF can be printed");
        } else if (step == "printer-system-stopped") {
            // The printer system isn't running when the app starts, is started, and stops again.
            state("the printer system is stopped");
            expect(note().contains("The printer system, CUPS, isn't running"), "the note says that the printer system isn't running");
            picture("printer-system-stopped");
            printers({WithoutDriver, WithDriver, OtherPrinter});
            state("the printer system was started");
            expect(note().isEmpty() && w.chosenPrinter() && w.chosenPrinter()->name == "ET-8550", "the note is gone, and the ET-8550 is found");
            open("kit.pdf");
            go(Step::Print);
            expect(w.m_print->isEnabled(), "the PDF can be printed");
            stopPrinterSystem();
            state("the printer system stopped again");
            expect(note().contains("The printer system, CUPS, isn't running") && !w.m_print->isEnabled(), "the note is back, and nothing can be printed");
        } else if (step == "programs-missing") {
            // None of the programs the app runs is installed, but lp.
            state("only lp is installed");
            expect(note().contains("The program lpstat could not be started. Install the package cups-client."), "the note names the package lpstat is in");
            expect(note().contains("PDFs can't be opened until the package poppler-utils is installed."), "the note names the package for PDFs");
            expect(note().contains("HEIC photos can't be opened until the package libheif-examples is installed."), "the note names the package for HEIC photos");
            picture("programs-missing");
            open("kit.pdf");
            state("a PDF was chosen");
            expect(!w.m_file && w.m_status->text().contains("Install the package poppler-utils."), "the PDF isn't opened, and the message names the package");
            open("p3.jpg");
            expect(w.m_file && w.m_file->fileName() == "p3.jpg", "a JPEG photo opens all the same");
        } else if (step == "printer-added") {
            // With no printer picked by the person, the printer found first stays the printer, also when a printer
            // set up later comes before it on the list.
            open("kit.pdf");
            go(Step::Print);
            state("one ET-8550");
            // The same printers found again leave the window as it is, so a menu that is open stays open.
            QToolButton *more = w.m_journey->cards().first()->menuButton();
            more->menu()->popup(more->mapToGlobal(QPoint(0, more->height())));
            wait(100);
            lookAgain();
            expect(more->menu()->isVisible(), "with the same printers found again, a menu that is open stays open");
            more->menu()->close();
            printers({QString(WithDriver).replace("ET-8550|Epson ET-8550|", "Attic|Attic ET-8550|"), WithDriver});
            state("a second ET-8550 was set up");
            expect(w.m_printer->count() == 2 && w.chosenPrinter()->name == "ET-8550", "both are on the list, and the first printer found is still chosen");
            pick(w.m_printer, "Attic");
            expect(w.chosenPrinter()->name == "Attic" && w.m_saved.printer == "Attic", "the person picks the other printer");
            printers({WithDriver});
            state("the printer picked is gone");
            expect(w.chosenPrinter() && w.chosenPrinter()->name == "ET-8550" && w.m_print->isEnabled(), "the printer left is used");
            printers({QString(WithDriver).replace("ET-8550|Epson ET-8550|", "Attic|Attic ET-8550|"), WithDriver});
            expect(w.chosenPrinter()->name == "Attic", "the printer picked is back, and chosen again");
        } else if (step == "driver-version") {
            // Epson's driver is a version the app wasn't checked with: the window says so once.
            state("a newer driver");
            expect(note().contains("The chosen printer's Epson driver is version 1.2.50.") && note().contains("was checked with version 1.2.44"),
                "the note names both versions");
            picture("driver-version");
            open("kit.pdf");
            go(Step::Print);
            expect(w.m_print->isEnabled(), "the PDF can be printed");
        } else if (step == "driver-lists") {
            // What Epson's driver lists can't be read, and then lists less than the app prints with.
            state("the driver's lists can't be read");
            expect(note().contains("can't read which settings Epson's driver lists"), "the note says that the settings aren't checked");
            printers({QString(WithDriver) + "THICK1_HIGH,THICK2_HIGH,TLegal,Cassette2"});
            state("the driver lists fewer settings");
            expect(note().contains("can't print with these settings") && note().contains("8.5x14 (Legal), borderless"), "the note names the settings left out");
            picture("driver-lists");
            openOnSettings("kit.pdf", "Luster 72 lb");
            pick(w.m_settings->m_size, "8.5x14 (Legal)");
            w.m_settings->m_borderless->setChecked(true);
            settle();
            state("a setting the driver leaves out is chosen");
            go(Step::Print);
            state("on Print with that setting");
            expect(!w.m_print->isEnabled(), "nothing can be printed with a setting the driver leaves out");
            picture("driver-lists-print");
        } else if (step == "waiting-list") {
            // Several files at once: the first opens, and the others wait their turn and print one after another.
            PlanFile::clear();
            go(Step::File);
            w.take({m_files + "/bleed-letter.pdf", m_files + "/kit.pdf", m_files + "/p3.jpg"}, true);
            settle();
            state("three files at once");
            expect(w.m_file && w.m_file->fileName() == "bleed-letter.pdf" && w.m_waiting.size() == 2, "the first file is open, and the others wait");
            // From the file manager, or from a copy of the app started while this window is open.
            w.takeFiles({m_files + "/sample.pdf", m_files + "/kit.pdf", m_files + "/bleed-letter.pdf"});
            settle();
            state("three more arrive: a new file, a file that waits already, and the file on show");
            expect(w.m_file->fileName() == "bleed-letter.pdf" && w.m_waiting.size() == 3, "the file on show stays, and only the new file joins the list");
            go(Step::Print);
            qputenv("CASE", "waiting-first");
            click(w.m_print);
            state("printed, with files waiting");
            expect(labelOf(w.m_forward) == "Print the next file", "the button goes on to the next file");
            next();
            state("the next file");
            expect(w.m_file->fileName() == "kit.pdf" && w.m_waiting.size() == 2, "the first file on the list is open, and off the list");
            go(Step::File);
            state("File, with the list");
            picture("waiting-list");
            click(w.m_waitingRemove.last());
            expect(w.m_waiting.size() == 1 && w.m_waitingOpen.size() == 1, "a file is taken off the list");
            auto waits = [&] {
                QStringList names;
                for (const QString &path : std::as_const(w.m_waiting)) names << QFileInfo(path).fileName();
                return names.join(' ');
            };
            w.takeFiles({m_files + "/sample.pdf"});
            settle();
            state("a file arrives while File is on show");
            expect(w.m_file->fileName() == "sample.pdf" && waits() == "p3.jpg kit.pdf", "the file opens right away, and the file left waits after the others");
            // A file left for another on the list waits again, and comes back as it was left.
            QString whole = w.m_layout->summary();
            chooseSheet(0, "Leave out page 1");
            QString left = w.m_layout->summary();
            go(Step::File);
            click(w.m_waitingOpen.first());
            state("a file opened from the list");
            expect(w.m_file->fileName() == "p3.jpg" && waits() == "kit.pdf sample.pdf", "the file left waits again");
            // On every step but File, the button at the top lists the files.
            QList<QAction *> picks = w.m_waitingMenu->actions();
            expect(w.m_waitingNote->isVisibleTo(&w) && w.m_waitingNote->isEnabled() && picks.size() == 2, "the button at the top lists the files that wait");
            if (picks.size() == 2) picks.last()->trigger();
            settle();
            state("a file opened from the button at the top");
            expect(w.m_file->fileName() == "sample.pdf" && waits() == "kit.pdf p3.jpg", "the file picked is open, and the file left waits");
            expect(left != whole && w.m_layout->summary() == left, "the file is as it was left, with its page left out");
            go(Step::File);
            while (!w.m_waitingRemove.isEmpty()) click(w.m_waitingRemove.first());
            expect(w.m_waiting.isEmpty() && !w.m_waitingBox->isVisibleTo(&w), "with every file taken off, the list is empty and gone");
        } else if (step == "waiting-list-return") {
            // What a file left for another comes back with, and what the list does with a file that is gone or was
            // written again.
            PlanFile::clear();
            QString a = made("a.pdf", "sample.pdf"), b = made("b.pdf", "bleed-letter.pdf"), photo = made("photo.jpg", "p3.jpg");
            w.take({a, b, photo}, true);
            settle();
            // Partly printed: the fronts are sent, and printing is stopped before the backs.
            if (w.m_layout->m_both->isEnabled()) click(w.m_layout->m_both);
            go(Step::Print);
            qputenv("CASE", "return-fronts");
            click(w.m_print);
            expect(w.m_waitingNote->isVisibleTo(&w) && !w.m_waitingNote->isEnabled(), "between the fronts and the backs, the button at the top is off");
            click(w.m_stop);
            state("a.pdf, stopped after its fronts");
            pickWaiting("photo.jpg");
            state("the photo picked from the button at the top");
            expect(w.m_file->fileName() == "photo.jpg" && waits() == "b.pdf | a.pdf", "the file left waits at the end of the list");
            expect(w.m_status->text().contains("a.pdf is now on the waiting list."), "the message says that the file left waits");
            w.setTrim({false, 0.2f, 0.8f});
            go(Step::Print);
            w.m_copies->setValue(4);
            settle();
            pickWaiting("a.pdf");
            state("back to a.pdf");
            expect(w.m_step == Step::Print && !w.m_printing && w.m_plan.state(1) == PrintPlan::State::Done && w.m_plan.state(2) == PrintPlan::State::ToDo,
                "the file comes back on Print, stopped, with its fronts printed and its backs to print");
            expect(w.m_status->text().contains("Printing a.pdf goes on where it stopped."), "the message says that printing goes on where it stopped");
            expect(w.m_waitingNote->isEnabled() && waits() == "b.pdf | photo.jpg", "the button at the top is on, and the photo waits");
            pickWaiting("photo.jpg");
            expect(w.m_trim == Trim{false, 0.2f, 0.8f} && w.m_copies->value() == 4, "the photo comes back with the part chosen and its 4 copies");

            // A file on the list that is gone: the file on show stays, and the file that is gone is off the list,
            // so it doesn't hold up the files after it.
            QString gone = made("gone.pdf", "bleed-letter.pdf");
            w.takeFiles({gone});
            settle();
            QFile::remove(gone);
            expect(waits() == "b.pdf | a.pdf | gone.pdf", "the new file waits at the end of the list");
            pickWaiting("gone.pdf");
            state("a file picked that is no longer there");
            expect(w.m_file->fileName() == "photo.jpg" && w.m_status->text().contains("gone.pdf does not exist."), "the photo stays on show, and the message names the file");
            expect(waits() == "b.pdf | a.pdf", "the file that is gone is off the list, and the other files wait as before");

            // A file written again while it waited starts afresh.
            QFile::remove(a);
            QFile::copy(m_files + "/kit.pdf", a);
            QFile again(a);
            if (again.open(QIODevice::ReadWrite)) again.setFileTime(QDateTime::currentDateTime().addSecs(5), QFileDevice::FileModificationTime);
            again.close();
            pickWaiting("a.pdf");
            state("a.pdf picked after it was written again");
            expect(w.m_file->fileName() == "a.pdf" && w.m_file->pageCount() == 5 && w.m_step == Step::Layout && !w.m_plan.hasStarted(),
                "the file starts afresh on Layout, with nothing printed");

            // While files wait, a file opened with Open a file keeps the file left as well.
            go(Step::Print);
            w.m_copies->setValue(3);
            settle();
            w.openAt(b);
            settle();
            expect(w.m_file->fileName() == "b.pdf" && waits() == "photo.jpg | a.pdf", "the file opened is off the list, and the file left waits");
            // Taken off the list, a file is forgotten.
            go(Step::File);
            for (int i = 0; i < w.m_waiting.size(); i++)
                if (w.m_waiting[i] == a) {
                    click(w.m_waitingRemove[i]);
                    break;
                }
            w.openAt(a);
            settle();
            expect(w.m_file->fileName() == "a.pdf" && w.m_copies->value() == 1, "a file taken off the list and opened again starts with 1 copy");
            expect(waits() == "photo.jpg | b.pdf", "the file left for it waits");
            // Printed in full, a file doesn't wait again.
            pickWaiting("b.pdf");
            go(Step::Print);
            qputenv("CASE", "return-whole");
            click(w.m_print);
            expect(w.m_plan.isFinished(), "b.pdf is printed in full");
            pickWaiting("a.pdf");
            expect(w.m_file->fileName() == "a.pdf" && waits() == "photo.jpg", "a file printed in full is left off the list");

            // Names on the list: an & shows as it is, and a long name is shortened in its middle.
            QString longName = QString("a-very-long-name-for-a-file-").repeated(6) + ".pdf";
            w.takeFiles({made("Mom & Dad tags.pdf", "bleed-letter.pdf"), made(longName, "bleed-letter.pdf")});
            settle();
            QAction *mom = waitingEntry("Mom & Dad tags.pdf"), *longEntry = waitingEntry(longName);
            expect(mom && mom->text() == "Mom && Dad tags.pdf", "the menu shows the & of a name");
            expect(longEntry && longEntry->text().contains("…") && longEntry->text().size() < longName.size() && longEntry->toolTip().endsWith(longName),
                "a long name is shortened, and the entry's hover text has the whole name");
            expect(w.m_status->text().contains("2 files were added to the waiting list. To open one of them now, click Waiting list at the top."),
                "the message names the button at the top");
            w.m_waitingMenu->grab().save(m_pictures + "/waiting-list-menu.png");
            picture("waiting-list-return");
        } else if (step == "drawing-words") {
            // A page that takes long to draw: after a moment, the empty frames say that the page is being drawn.
            // pdftocairo's stand-in answers three seconds late, and then fails.
            qputenv("PDFTOCAIRO_LATE", "3");
            w.openAt(m_files + "/low.pdf");
            expect(until([&] { return w.m_file && !w.m_busy; }) && w.m_step == Step::Layout, "the PDF opens on Layout before its pages are drawn");
            int sheets = int(w.m_layout->cards().size());
            bool said = until([&] { return sheetsSayingDrawing() > 0 || sheetsDrawn() > 0; });
            expect(said && sheetsSayingDrawing() == sheets && sheetsDrawn() == 0, "on Layout, every sheet says Drawing… while its picture is drawn");
            picture("drawing-words-layout");
            settle();
            expect(sheetsSayingDrawing() == 0 && sheetsDrawn() == sheets && !w.m_layout->m_drawing, "the words are gone when the pictures are there");
            w.goTo(Step::Settings);
            said = until([&] { return w.m_first->m_waitingShown || !w.m_first->m_picture.isNull(); });
            expect(said && w.m_first->m_waitingShown && w.m_first->m_waiting == "Drawing page 1…" && w.m_first->m_picture.isNull(),
                "on Print settings, the preview says Drawing page 1… while the page is drawn");
            picture("drawing-words-settings");
            // The window brings itself up to date while the page is drawn: the words stay.
            w.refresh();
            wait(100);
            expect(w.m_first->m_waitingShown && w.m_first->m_picture.isNull(), "the words stay while the window brings itself up to date");
            settle();
            expect(!w.m_first->m_waitingShown && !w.m_first->m_picture.isNull(), "the words are gone when the page is there");
            state("drawn, late");

            // Pages that can't be drawn: the words go away, and the page on show says what went wrong.
            qputenv("PDFTOCAIRO_LATE", "1");
            qputenv("PDFTOCAIRO_FAILS", "1");
            w.openAt(m_files + "/kit.pdf");
            until([&] { return w.m_file && w.m_file->fileName() == "kit.pdf" && !w.m_busy; });
            said = until([&] { return sheetsSayingDrawing() > 0; });
            expect(said, "on Layout, the sheets say Drawing… while pdftocairo runs");
            settle();
            expect(sheetsSayingDrawing() == 0 && sheetsDrawn() == 0 && !w.m_layout->m_drawing, "the words are gone when no page could be drawn");
            w.goTo(Step::Settings);
            said = until([&] { return w.m_first->m_waitingShown; });
            expect(said, "on Print settings, the preview says Drawing page 1… while pdftocairo runs");
            settle();
            state("a PDF that pdftocairo can't draw");
            expect(!w.m_first->m_waitingShown && w.m_first->m_picture.isNull(), "the words are gone when the page can't be drawn");
            expect(w.m_status->text().contains("[error]") && w.m_status->text().contains("the test stand-in draws no page"), "the message says what pdftocairo said");
            qunsetenv("PDFTOCAIRO_FAILS");
            qunsetenv("PDFTOCAIRO_LATE");
        } else if (step == "bottom-message") {
            // The message along the bottom of the window is level with the buttons beside it.
            openOnSettings("kit.pdf", "Luster 72 lb");
            resizeTo({1100, 800});
            auto place = [&](QWidget *widget) { return QRect(widget->mapTo(&w, QPoint(0, 0)), widget->size()); };
            auto level = [&](const char *what) {
                settle();
                QRect back = place(w.m_back), forward = place(w.m_forward);
                bool right = back.center().y() == forward.center().y();
                for (QLabel *part : w.m_status->findChildren<QLabel *>()) {
                    if (!part->isVisibleTo(&w)) continue;
                    QRect at = place(part);
                    std::printf("   ~ %s: %s from %d to %d, Back from %d to %d\n", what, part->pixmap().isNull() ? "words" : "icon", at.top(),
                        at.bottom() + 1, back.top(), back.bottom() + 1);
                    // Twice the middle, so that half a pixel counts. A part taller than its contents draws them at its
                    // top, so its own middle says nothing about where the contents are.
                    if (std::abs((at.top() + at.bottom()) - (back.top() + back.bottom())) > 2) right = false;
                    if (at.height() > part->sizeHint().height() + 1) right = false;
                }
                expect(right, QString("%1: the message's middle is level with the middle of Back and Next").arg(what));
            };
            w.say("Page 1 was sent to the printer.");
            level("one line");
            w.tell(Message::Note, "kit.pdf is now on the waiting list.");
            level("one line with an icon");
            picture("bottom-message");
            // A message that needs more height than the buttons fills the row, and the buttons stay at the bottom.
            resizeTo(w.minimumSizeHint());
            w.complain("The program lp gave no answer for 5 minutes, so the app stopped waiting. The printer system, CUPS, may be stuck. "
                       "This message is long on purpose, so that it takes three lines or more in a narrow window and needs more height than a button.");
            settle();
            QRect message = place(w.m_status), back = place(w.m_back), forward = place(w.m_forward);
            std::printf("   ~ a long message: from %d to %d, Back from %d to %d\n", message.top(), message.bottom() + 1, back.top(), back.bottom() + 1);
            expect(message.height() > back.height() && std::abs(message.bottom() - back.bottom()) <= 1 && back.bottom() == forward.bottom(),
                "a tall message fills the row, with Back and Next at the bottom of the row");
            checkStepLayout("a long message");
            picture("bottom-message-long");
            w.say("");
        } else if (step == "quit") {
            // Quit, once every page is printed, closes the window: the app ends with its last window.
            openOnSettings("bleed-letter.pdf", "Luster 72 lb");
            next();
            qputenv("CASE", "quit-print");
            click(w.m_print);
            state("printed: Quit beside Print another file");
            click(w.m_quit);
            std::printf("   %sthe window closed: %d\n", w.isVisible() ? "!! " : "", !w.isVisible());
        } else if (step == "line-up") {
            // The test page printed on both sides, the numbers entered and saved, and a back printed with them.
            go(Step::File);
            auto say = [this](AlignmentDialog *d, const char *what) {
                settle();
                for (QLabel *each : d->findChildren<QLabel *>())
                    if (each->text().contains(QRegularExpression("offset|gauge|toleran|align|reading|lengthwise|%\\d")))
                        std::printf("   !! a word to look up: '%s'\n", qPrintable(each->text()));
                // Nothing is squeezed, however much the app has to say.
                for (QWidget *each : d->findChildren<QWidget *>()) {
                    bool box = qobject_cast<QLineEdit *>(each) || qobject_cast<QDoubleSpinBox *>(each) || qobject_cast<QPushButton *>(each);
                    auto *label = qobject_cast<QLabel *>(each);
                    int needed = box ? each->sizeHint().height() : label && label->wordWrap() ? label->heightForWidth(label->width()) : 0;
                    if (each->isVisible() && !qobject_cast<QAbstractSpinBox *>(each->parentWidget()) && each->height() < needed)
                        std::printf("   !! squeezed: %s '%s' is %d high and needs %d\n", each->metaObject()->className(),
                            label ? qPrintable(label->text().left(40)) : "", each->height(), needed);
                }
                std::printf("## %s\n   paper '%s', '%s'%s | sheets %d%s | '%s'%s '%s'%s | check front%s back%s\n", what, qPrintable(d->m_type->currentText()),
                    qPrintable(d->m_size->currentText()), off(d->m_type), d->m_sheets->value(), off(d->m_sheets), qPrintable(d->m_fronts->text()), off(d->m_fronts),
                    qPrintable(d->m_backs->text()), off(d->m_backs), off(d->m_checkFront), off(d->m_checkBack));
                QStringList rows;
                for (int i = 0; i < d->m_readA.size(); i++)
                    if (d->m_readA[i]->isVisibleTo(d)) rows << QString("%1: '%2' '%3'").arg(d->m_names[i]->text(), d->m_readA[i]->text(), d->m_readB[i]->text());
                std::printf("   %s | tolerance %s | use A %s, B %s\n   %s\n   status '%s'\n", qPrintable(rows.join(", ")), qPrintable(d->m_tolerance->text()), qPrintable(d->m_useA->text()),
                    qPrintable(d->m_useB->text()), qPrintable(d->m_findings->text().replace('\n', "\n   ")), qPrintable(d->m_status->text()));
            };
            auto kept = [&](const char *what) {
                std::printf("   %s:", what);
                for (auto each = w.m_saved.backOffsets.begin(); each != w.m_saved.backOffsets.end(); ++each)
                    std::printf(" %s %d and %d;", qPrintable(each.key()), each->sideways, each->lengthwise);
                std::printf(" tolerance %d\n", w.m_saved.backTolerance);
            };
            auto enter = [this](AlignmentDialog *d, const QStringList &a, const QStringList &b) {
                for (int i = 0; i < a.size(); i++) {
                    d->m_readA[i]->setText(a[i]);
                    d->m_readB[i]->setText(b[i]);
                }
                settle();
            };
            auto inDialog = [&](const std::function<void(AlignmentDialog *)> &work) {
                inNextWindow([work](QWidget *window) {
                    if (auto *d = qobject_cast<AlignmentDialog *>(window)) work(d);
                    else std::printf("   !! another window came up\n");
                });
                if (!w.m_lineUp->isEnabled()) std::printf("   !! Line up fronts and backs is off\n");
                w.m_lineUp->trigger();
                settle();
            };
            // The menu is the one way in, on every step.
            auto menu = [&](const char *where) {
                QStringList items;
                for (QAction *each : w.m_menu->menu()->actions())
                    if (!each->isSeparator()) items << each->text() + (each->isEnabled() ? "" : " (off: " + each->toolTip() + ")");
                std::printf("   %s, menu%s%s: %s\n", where, shown(w.m_menu), off(w.m_menu), qPrintable(items.join(" | ")));
                for (QPushButton *each : w.findChildren<QPushButton *>())
                    if (each->text().startsWith("Line up")) std::printf("   !! a button for lining up, too\n");
            };
            menu(w.m_file ? "a file open" : "no file open");
            inNextWindow([this](QWidget *window) {
                auto *about = qobject_cast<QMessageBox *>(window);
                if (!about) std::printf("   !! About didn't come up\n");
                else if (!about->informativeText().startsWith("Version " APP_VERSION "\n")) std::printf("   !! About has no version\n");
                if (about) std::printf("   about: %s | %s\n", qPrintable(about->text()), qPrintable(about->informativeText().replace('\n', " / ")));
                window->grab().save(m_pictures + "/about.png");
                window->close();
            });
            w.m_about->trigger();
            settle();
            picture("line-up-file");
            inDialog([&](AlignmentDialog *d) {
                if (d->m_sheets->value() != 3) std::printf("   !! starts with %d sheets\n", d->m_sheets->value());
                // The papers and sizes are the printer's: nothing here comes from the person's profiles or print settings.
                QStringList types;
                for (int i = 0; i < d->m_type->count(); i++) types << d->m_type->itemText(i);
                std::printf("   papers: %s; %d sizes\n", qPrintable(types.join(", ")), d->m_size->count());
                for (const QString &type : types)
                    if (type.startsWith("Custom") || types.count(type) > 1) std::printf("   !! '%s' in the list of papers\n", qPrintable(type));
                for (const Profile &profile : w.m_saved.profiles)
                    if (types.contains(profile.name)) std::printf("   !! the profile '%s' in the list of papers\n", qPrintable(profile.name));
                say(d, "opened");
                d->grab().save(m_pictures + "/line-up.png");
                qputenv("CASE", "line-up-fronts");
                d->m_fronts->click();
                settle();
                say(d, "fronts sent");
                qputenv("CASE", "line-up-backs");
                d->m_backs->click();
                settle();
                say(d, "backs sent");
                enter(d, {"+0.5", "0.6", ".7"}, {"0", "0.0", "0,0"});
                say(d, "the sheets agree");
                d->grab().save(m_pictures + "/line-up-agree.png");
                enter(d, {"0.5", "1.6", "0.6"}, {"0", "0", "0"});
                say(d, "one odd sheet");
                d->grab().save(m_pictures + "/line-up-most.png");
                enter(d, {".4", ".5", ".8"}, {".3", ".1", ".1"});
                say(d, "the real sheets of 2026-12-23");
                d->grab().save(m_pictures + "/line-up-real.png");
                enter(d, {"-0.7", "0.4", "0"}, {"1.0", "1.5", "2.0"});
                say(d, "all over the place, and differing");
                d->grab().save(m_pictures + "/line-up-scattered.png");
                d->m_sheets->setValue(5);
                enter(d, {"-0.7", "0.4", "0", "1.2", "-1.4"}, {"1.0", "-1.5", "2.0", "0.1", "-0.6"});
                say(d, "five sheets, both all over the place");
                std::printf("   ~ the window with 5 sheets: %d x %d\n", d->width(), d->height());
                // With the title bar and a panel, this fits a screen 900 high.
                if (d->height() > 820) std::printf("   !! too tall: %d\n", d->height());
                for (auto [asked, given] : {std::pair(0, 1), {-3, 1}, {6, 5}, {99, 5}}) {
                    d->m_sheets->setValue(asked);
                    if (d->m_sheets->value() != given) std::printf("   !! %d sheets asked for, and %d given\n", asked, d->m_sheets->value());
                }
                d->grab().save(m_pictures + "/line-up-five.png");
                d->m_sheets->setValue(3);
                enter(d, {"-0.7", "0.4", "0"}, {"1.0", "1.5", "2.0"});
                d->m_tolerance->setValue(0.5);
                say(d, "a tolerance of 0.5 mm");
                d->m_useB->setValue(1.4);
                d->m_tolerance->setValue(0.6);
                say(d, "the person's own number stays when the tolerance changes");
                enter(d, {"-0.7", "", ""}, {"0.3", "", ""});
                say(d, "one sheet of 3 read");
                d->m_sheets->setValue(1);
                say(d, "one sheet read");
                d->grab().save(m_pictures + "/line-up-one.png");
                std::printf("   backs: %s\n   check: %s\n", qPrintable(d->m_turn->text()), qPrintable(d->m_check->text()));
                d->m_sheets->setValue(3);
                qputenv("CASE", "line-up-check-front");
                d->m_checkFront->click();
                settle();
                say(d, "check front sent");
                qputenv("CASE", "line-up-check-back");
                d->m_checkBack->click();
                settle();
                say(d, "check back sent");
                d->m_save->click();
            });
            kept("saved");
            openOnSettings("kit.pdf", "Luster 72 lb");
            go(Step::Layout);
            menu("Layout");
            // A print of this file half done in an earlier step goes on where it stopped: a person stops it first.
            if (w.m_printing) {
                go(Step::Print);
                click(w.m_stop);
                menu("after Stop");
                go(Step::Layout);
            }
            if (w.m_layout->m_both->isEnabled()) click(w.m_layout->m_both);
            go(Step::Settings);
            menu("Print settings");
            picture("line-up-settings");
            w.m_menu->menu()->popup(w.m_menu->mapToGlobal(w.m_menu->rect().bottomLeft()));
            settle();
            w.m_menu->menu()->grab().save(m_pictures + "/menu.png");
            w.m_menu->menu()->close();
            inDialog([&](AlignmentDialog *d) {
                say(d, "opened again");
                pick(d->m_type, "Thick paper, 0.6");
                pick(d->m_size, "4x6");
                qputenv("CASE", "line-up-thick-front");
                d->m_fronts->click();
                settle();
                say(d, "thick paper, with numbers of its own");
                std::printf("   fronts: %s\n   backs: %s\n   check: %s\n", qPrintable(d->m_load->text()), qPrintable(d->m_turn->text()), qPrintable(d->m_check->text()));
                if (d->m_settings.source != Et8550::Automatic || d->m_useA->value() != 0) std::printf("   !! thick paper goes by the rear paper feed\n");
                enter(d, {"2.0", "2.0", "2.0"}, {"", "", ""});
                d->m_tolerance->setValue(1.0);
                d->reject();
            });
            kept("after Cancel");
            go(Step::Print);
            menu("Print");
            qputenv("CASE", "line-up-page-1");
            click(w.m_print);
            menu("between a front and its back");
            if (w.m_lineUp->isEnabled()) std::printf("   !! lining up is on between a front and its back\n");
            qputenv("CASE", "line-up-page-2");
            click(w.m_print);
            state("both sides printed");
        } else if (step == "rear-feed") {
            // Sheets printed on both sides go in the rear paper feed, and a cassette chosen comes back with one side.
            auto source = [&](const char *what) {
                std::printf("   %s: source '%s'%s '%s', profile '%s'\n", what, qPrintable(w.m_settings->m_source->currentText()),
                    off(w.m_settings->m_source), qPrintable(w.m_settings->m_source->toolTip()), qPrintable(w.m_profile->currentText()));
            };
            open("kit.pdf");
            go(Step::Layout);
            if (w.m_layout->m_one->isEnabled()) click(w.m_layout->m_one);
            go(Step::Settings);
            pick(w.m_profile, "Plain");
            source("one side");
            go(Step::Layout);
            click(w.m_layout->m_both);
            go(Step::Settings);
            source("both sides");
            pick(w.m_settings->m_ink, "Grayscale");
            pick(w.m_settings->m_ink, "Color");
            source("after another setting changed");
            go(Step::Print);
            state("Print, both sides");
            qputenv("CASE", "rear-feed-front");
            click(w.m_print);
            qputenv("CASE", "rear-feed-back");
            click(w.m_print);
            click(w.m_stop);
            go(Step::Layout);
            click(w.m_layout->m_one);
            go(Step::Settings);
            source("one side again");
        } else if (step == "legal-borderless") {
            openOnSettings("kit.pdf", "Luster 72 lb");
            pick(w.m_settings->m_size, "8.5x14");
            w.m_settings->m_borderless->click();
            settle();
            state("Legal borderless");
            picture("legal-borderless");
            next();
            state("Print: Start printing is off");
            picture("legal-borderless-print");
            back();
            w.m_settings->m_borderless->click();
            settle();
            state("Legal with borders");
            auto *model = qobject_cast<QStandardItemModel *>(w.m_settings->m_paper->model());
            for (int i = 0; i < w.m_settings->m_paper->count(); i++)
                if (!model->item(i)->isEnabled())
                    std::printf("   turned off: '%s', hover text '%s'\n", qPrintable(w.m_settings->m_paper->itemText(i)),
                        qPrintable(w.m_settings->m_paper->itemData(i, Qt::ToolTipRole).toString()));
        } else {
            std::printf("   !! no step called %s\n", qPrintable(step));
        }
    }
}

void WindowCheck::prepare(const QString &walk)
{
    if (walk == "no-printer") {
        writePrinters({OtherPrinter});
    } else if (walk == "printer-without-driver") {
        writePrinters({WithoutDriver, OtherPrinter});
    } else if (walk == "printer-system-stopped") {
        QFile::remove(qEnvironmentVariable("PRINTERS"));
    } else if (walk == "printer-added") {
        writePrinters({WithDriver});
    } else if (walk == "driver-version") {
        writePrinters({QString(WithDriver).replace("1.2.44-1", "1.2.50-1")});
    } else if (walk == "driver-lists") {
        writePrinters({QString(WithDriver) + "unreadable"});
    } else {
        // What a desktop often has: the ET-8550 as the desktop set it up by itself, the ET-8550 added with
        // Epson's driver, and a printer of another make.
        writePrinters({WithoutDriver, WithDriver, OtherPrinter});
    }
    // $MINPATH is a folder that holds the stand-in lp and nothing else.
    if (walk == "programs-missing") qputenv("PATH", qgetenv("MINPATH"));
    // $LATE_PROGRAMS holds a stand-in for pdftocairo that can answer late, and can fail.
    if (walk == "drawing-words") qputenv("PATH", qgetenv("LATE_PROGRAMS") + ":" + qgetenv("PATH"));
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    if (argc < 4) {
        std::fprintf(stderr, "usage: window-check files pictures step...\n");
        return 2;
    }
    // Nothing may ever reach a real printer: the lp the app runs has to be the stand-in that keeps the pages.
    QFile lp(QStandardPaths::findExecutable("lp"));
    if (!lp.open(QIODevice::ReadOnly) || !lp.readAll().contains("test stand-in")) {
        std::fprintf(stderr, "window-check: the lp first on PATH isn't the test stand-in, so nothing runs\n");
        return 2;
    }
    if (qEnvironmentVariableIsEmpty("PRINTERS") || qEnvironmentVariableIsEmpty("OUT")) {
        std::fprintf(stderr, "window-check: PRINTERS and OUT aren't set; tests/window/run.sh sets them\n");
        return 2;
    }
    QStringList steps;
    for (int i = 3; i < argc; i++) steps << argv[i];
    // The room words take depends on the font, so what the window shows is only the same with the same font.
    std::printf("font '%s'\n", qPrintable(QFontInfo(app.font()).family()));
    WindowCheck::prepare(steps.first());
    MainWindow window;
    window.show();
    WindowCheck check(window, argv[1], argv[2]);
    check.run(steps);
    return 0;
}
