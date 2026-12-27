#pragma once

#include "advice.h"
#include "fitpanel.h"
#include "journeyview.h"
#include "layoutview.h"
#include "messages.h"
#include "openfile.h"
#include "pagepreview.h"
#include "plan.h"
#include "printers.h"
#include "profiles.h"
#include "settingscontrols.h"
#include "trail.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QGroupBox>
#include <QHash>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QSpinBox>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>

/// A framed box whose height is the height its wrapped text needs at its width, set as its smallest
/// height, so the column around the box plans with the real height.
class FittedGroupBox : public QGroupBox {
public:
    using QGroupBox::QGroupBox;
    bool hasHeightForWidth() const override { return false; }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    /// Sets the smallest height again, after the text inside changed.
    void fit();

protected:
    bool event(QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
};

/// A label that shortens its text with "…" when the text doesn't fit.
class ShortenedLabel : public QLabel {
public:
    using QLabel::QLabel;
    void setFullText(const QString &text);
    QSize minimumSizeHint() const override;

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    void fit();
    QString m_full;
};

/// The File step's place to drop a file: a dashed frame.
class DropArea : public QWidget {
public:
    using QWidget::QWidget;

protected:
    void paintEvent(QPaintEvent *event) override;
};

/// The app's one window: a walk through four steps, each filling the window. File opens a PDF or a photo;
/// Layout lays the pages out on sheets of paper; Print settings comes once for each set of pages that print
/// with the same settings; Print shows the steps printing takes, left to right, and prints them one after
/// another.
class MainWindow : public QWidget {
    Q_OBJECT

public:
    enum class Step { File, Layout, Settings, Print };

    /// The first of the files is opened right away; the others go on the waiting list.
    explicit MainWindow(const QStringList &files = {});
    ~MainWindow() override;

    /// Takes files from outside the window: from the file manager, or from a copy of the app started while this
    /// window is open. On the File step the first file opens right away and the others go on the waiting list.
    /// On any other step all of them go on the waiting list, so the file on show stays on show.
    void takeFiles(const QStringList &paths);

protected:
    /// Closing the window while pages are being sent stops the sending, as Stop does. The page on its way to the
    /// printer is sent and marked printed before the app ends: the window hides, and comes back only when something
    /// goes wrong.
    void closeEvent(QCloseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    friend class WindowCheck;

    // The window
    void buildWindow();
    QWidget *buildFileStep();
    QWidget *buildSettingsStep();
    QWidget *buildPrintStep();
    void connectControls();

    /// Runs work away from the window, then done with the result in the window. Whatever goes wrong is
    /// shown at the bottom of the window, or handed to failed.
    template <typename Result>
    void later(std::function<Result()> work, std::function<void(Result)> done,
        std::function<void(const QString &)> failed = {});

    // The steps
    /// Goes to a step. For Print settings, page says whose settings: the settings that page prints with,
    /// the page's sheet of paper on show. Leaving Print settings makes settings that became the same one,
    /// but those of page when keepApart, which are about to be changed.
    void goTo(Step step, int page = 0, bool keepApart = false);
    void goNext();
    void goBack();
    /// A photo or a PDF of one page has nothing to lay out.
    bool skipsLayout() const;
    /// The first page of each set of pages that print with the same settings, in printing order.
    QList<int> groupStarts() const;

    // The waiting list
    /// Puts files on the waiting list, each once. With now, the first file opens right away instead, unless the
    /// window is busy.
    void take(QStringList paths, bool now);
    /// Opens a file on the waiting list, and takes it off the list. The path is a copy: the list it came from changes.
    void openWaiting(QString path);
    /// Shows the waiting list on the File step, a row for each file.
    void showWaiting();

    // Opening and showing a file
    void chooseFile();
    /// Opens a file at a page. A file that can't be opened leaves the last file on show. reload reads the file
    /// on show again after it changed, keeping its plan and the step on show. fromList is for a file picked from
    /// the waiting list. While files wait, and for a file from the list, the file left joins the list when it
    /// still has pages to print.
    void openAt(const QString &path, int page = 1, std::function<void()> opened = {}, bool reload = false, bool fromList = false);
    void showEverything();
    /// Shows another sheet of paper of the settings on show, by a page on it.
    void showSheetOf(int page);
    void setTrim(Trim trim);
    SheetKey keyOf(int page) const;
    /// The pages on show: on Print settings, the sheet of paper on show, both sides; on Print, the next
    /// page to print.
    QList<SheetKey> pagesOnShow() const;
    void showPages(std::function<void()> shown = {});
    /// Says when a page isn't the size of the paper, and checks whether all the artwork prints.
    void showNotice(const std::shared_ptr<OpenFile> &file, const QList<SheetKey> &keys);
    /// Finds out whether all the artwork of the pages on the settings on show prints, and shows the fit
    /// panel when not.
    void checkFit();

    // Shrinking
    /// Finds out whether any page's artwork would be cut off at exact size, and how much every page has
    /// to shrink to fit its paper. Shrinking is available only when a page needs it.
    void checkShrinking();
    /// How big PDF pages print: the shrinking percentage while shrinking is on, otherwise 100.
    int percent() const;

    // The plan
    /// A new plan for the open file: every page, in order, with the settings chosen, laid out as last time.
    void newPlan();
    /// A change to a job every page of which was printed or skipped starts a new job.
    void startOverIfFinished();
    /// Changes the layout, keeps the plan, and shows it and the pages again.
    void changeLayout(const std::function<void()> &change);
    /// After a change to how far printing has got: keeps the plan, and shows it again.
    void planChanged();
    /// Keeps a plan printing has started and not finished, for the next time the file opens.
    void savePlan();
    /// What a run says: its heading, and what to do with the paper.
    std::pair<QString, QString> describeRun(int index) const;
    /// The pages a run prints, as the journey names them.
    QString runLabel(const PrintPlan::Run &run) const;
    /// A run's menu: skip a page, don't skip it, or print it again. A sheet of paper printed on both sides
    /// is one sheet: printing either side again prints both again, and skipping the front skips the sheet.
    QList<JourneyView::Choice> choicesOf(const PrintPlan::Run &run) const;
    /// What a page is called over its picture on Print settings and Print.
    QString captionOf(int page) const;
    /// Draws the small pictures one after another, so a long PDF doesn't slow the window down.
    void fillLooks();
    /// Print settings show the settings a page prints with.
    void showPaperOf(int page);
    /// The settings a page prints with: the ones chosen, but from the rear paper feed when any page with those
    /// settings is on a sheet printed on both sides.
    Profile paperOf(int page) const;
    /// After pages moved to other settings: shrinking, the pages and the steps again.
    void papersChanged();
    /// The sheets of paper of the settings on show, as indexes into the plan's sheets, in printing order.
    QList<int> sheetsOnShow() const;
    /// Asks which pages print with other print settings, and goes on to their settings.
    void chooseOtherSettings();

    // Printing
    /// The big button on Print: starts printing, prints the next step, or prints everything again.
    void printPressed();
    /// Prints the run the plan goes on with.
    void printNext();
    /// Prints one side of a sheet of paper printed on both sides, every copy at once, and marks it done.
    void printSide(int page);
    /// Prints pages on one side, without stopping, and marks each page sent done.
    void printPages(QList<int> pages);
    /// Asks before printing several pages when some artwork won't print. One page doesn't need the
    /// question: Print settings already said so.
    bool acceptCutOffs(const QList<int> &cut);
    /// A file changed since it was opened is shown again before anything prints, so only what was seen prints.
    bool reopenIfChanged(const std::shared_ptr<OpenFile> &file);
    /// Marks a page sent, and keeps the plan, so what was printed is known whatever happens next.
    void pageSent(int page);
    /// Before pages are sent, and after: closing the window waits in between. problem says what went wrong, if
    /// anything did.
    void startSending();
    void endSending(const QString &printer, bool problem);
    /// What to say when the person stopped the sending before this page, or another copy of it, was sent.
    QString stoppedBefore(int page) const;
    /// Ends printing for now: the printer and copies can be changed again; what was printed stays printed. While
    /// pages are being checked or sent, no page after the one on its way to the printer is sent.
    void stopPrinting();
    /// The settings of a set of pages that the chosen printer's driver doesn't list.
    QList<Advice::Unlisted> unlistedOf(const Profile &settings) const;

    /// Opens the Line up fronts and backs window, starting from the print settings chosen, and keeps the numbers
    /// the window saves. Works with no file open.
    void lineUp();
    void showAbout();

    // Printers
    /// The printer pages go to: the one last chosen, or else the first found, which then counts as chosen. While
    /// the chosen one is missing, the first found stands in for it. While printing is under way, only the
    /// printer it started on, so the backs never go to another printer than the fronts; nothing while that one is
    /// missing.
    const FoundPrinter *chosenPrinter() const;
    /// Looks for the printers to print with, and for the programs the app runs.
    void lookForPrinters();
    /// Tells about a version of Epson's driver the app wasn't checked with, once for each version.
    void noteNewDriver();
    static QString versionKey(const FoundPrinter &printer);
    /// Says what stands in the way of printing, and which driver version the app wasn't checked with.
    void showSetupNote(const FoundPrinter *printer);
    /// The names of the settings the app sends that the printer's driver doesn't list.
    static QStringList unlistedNames(const FoundPrinter &printer);

    // Profiles
    const Profile &selected() const { return m_saved.profiles[size_t(m_saved.selected)]; }
    void changeSettings(const std::function<void()> &change);
    /// Opens the Edit profiles window, and keeps what the window saves.
    void editProfiles();
    void fillProfiles();
    void save();

    // Keeping the window up to date
    void setBusy(bool busy);
    /// Sets every control from the file, the plan, the step and the settings.
    void refresh();
    void refreshSettingsStep();
    void refreshPrintStep();
    int copies() const { return m_copies->value(); }
    bool isPhoto() const;
    /// Shows a line at the bottom of the window: progress, or what was done.
    void say(const QString &text);
    /// Shows a note, a warning or an error at the bottom of the window.
    void tell(Message::Kind kind, const QString &text);
    void complain(const QString &text) { tell(Message::Error, text); }

    SavedSettings m_saved;
    std::shared_ptr<OpenFile> m_file;
    /// The files that wait their turn, by their whole paths, in the order they print.
    QStringList m_waiting;
    /// A file left for another with pages still to print, as it was then: opened again while the app runs, it
    /// comes back with the layout, the copies and the print progress it was left with.
    struct SetAside {
        PrintPlan plan;
        Trim trim;
        QDateTime written;
    };
    QHash<QString, SetAside> m_setAside;
    /// Which part of a photo prints.
    Trim m_trim;
    Step m_step = Step::File;
    /// On Print settings, a page of the sheet of paper on show; the settings on show are the settings this
    /// page prints with.
    int m_page = 1;
    /// The settings on show on Print settings, as an index into the plan's papers.
    int m_group = 0;
    /// What prints, on which sheets of paper, with which settings, and how far printing has got.
    PrintPlan m_plan;
    /// From Start printing until every page is printed or Stop: the printer and copies stay as they are,
    /// so the backs match the fronts.
    bool m_printing = false;
    /// The printer the printing under way started on: its name in CUPS, and the name shown. Empty until a page is sent.
    QString m_printingOn;
    QString m_printingOnShown;
    /// True while pages are being sent.
    bool m_sending = false;
    /// The window was closed while pages were being sent.
    bool m_closeWhenSent = false;
    /// Set from the click that prints until the pages are checked and sent: true once the person asked to stop,
    /// with Stop or by closing the window. Nothing at other times.
    std::shared_ptr<std::atomic<bool>> m_stopAsked;
    /// True while a file is opening or pages are being sent: every control is off.
    bool m_busy = false;
    /// Goes up with each change of page, so a page drawn too late isn't shown.
    int m_previewRequest = 0;
    /// Goes up each time the notice under the pages is worked out, so a late one isn't shown.
    int m_noticeRequest = 0;
    /// Goes up with each fit check, so a check that ends late doesn't count.
    int m_fitRequest = 0;
    /// Goes up each time the small pictures are drawn again, so the old drawing stops.
    std::shared_ptr<std::atomic<int>> m_listRequest = std::make_shared<std::atomic<int>>(0);
    /// What the last look for printers found: nothing until the first look ends.
    std::optional<PrinterSearch> m_search;
    /// Goes up with each look for printers, so a look that ends late doesn't count.
    int m_searchRequest = 0;
    /// The driver version the setup note tells about until the app closes.
    QString m_driverNote;
    /// The programs for opening files that aren't installed, as of the last look for printers.
    QStringList m_missingPrograms;
    /// Whether the person turned shrinking on. Off for each file opened, and whenever no page needs it.
    bool m_shrinkOn = false;
    /// Whether a page of the open PDF needs shrinking on its paper, and the percentage every page prints
    /// at with shrinking on.
    struct Shrinking {
        bool needed = false;
        int percent = 100;
    };
    /// Nothing until the check for the open PDF and its papers ends.
    std::optional<Shrinking> m_shrinking;
    /// Goes up with each check, so a check that ends late doesn't count.
    int m_shrinkRequest = 0;
    /// How big pages print, as last known for the open file: when that changes, a front already printed doesn't match
    /// its back any more.
    std::optional<int> m_knownPercent;
    void percentKnown();

    // Along the top, on every step
    Trail *m_trail;
    ShortenedLabel *m_fileName;
    /// How many files are on the waiting list, on every step but File, which shows the list itself. Its menu lists
    /// the files: the one picked opens in place of the file on show.
    QPushButton *m_waitingNote;
    QMenu *m_waitingMenu;
    /// The menu is for the app and the printer; whatever is about the file being printed is on the steps.
    QToolButton *m_menu;
    QAction *m_lineUp;
    QAction *m_about;
    Messages *m_setupNote;
    QStackedWidget *m_stack;

    // File
    QPushButton *m_open;
    /// The waiting list, under the place to drop a file: shown while files wait.
    QWidget *m_waitingBox;
    QScrollArea *m_waitingScroll;
    QVBoxLayout *m_waitingRows;
    /// Each waiting file's button, which opens it, and the button beside it, which takes it off the list.
    QList<QPushButton *> m_waitingOpen;
    QList<QToolButton *> m_waitingRemove;

    // Layout
    LayoutView *m_layout;

    // Print settings
    QLabel *m_settingsHeading;
    QWidget *m_previews;
    PagePreview *m_first;
    PagePreview *m_second;
    QWidget *m_steps;
    QPushButton *m_previous;
    QLabel *m_position;
    QPushButton *m_next;
    Messages *m_notice;
    QCheckBox *m_whole;
    QCheckBox *m_shrink;
    QComboBox *m_profile;
    QPushButton *m_editProfiles;
    SettingsControls *m_settings;
    /// Why the chosen settings can't print with the chosen printer's driver.
    Messages *m_settingsProblem;
    /// Why some artwork won't print, and the fixes.
    FitPanel *m_fit;
    QPushButton *m_otherSettings;

    // Print
    QLabel *m_printerLabel;
    QComboBox *m_printer;
    QSpinBox *m_copies;
    QLabel *m_printSummary;
    JourneyView *m_journey;
    /// The step printing goes on with, large: what to do with the paper, and the button that prints it.
    FittedGroupBox *m_loadBox;
    QLabel *m_doneIcon;
    QLabel *m_instruction;
    /// Why Start printing is off.
    Messages *m_printProblem;
    QPushButton *m_print;
    PagePreview *m_printPreview;
    QLabel *m_progress;

    // Along the bottom, on every step
    QPushButton *m_back;
    Messages *m_status;
    QPushButton *m_stop;
    QPushButton *m_quit;
    QPushButton *m_forward;
};
