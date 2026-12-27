#include "mainwindow.h"

#include "advice.h"
#include "alignmentdialog.h"
#include "commands.h"
#include "fit.h"
#include "pdffile.h"
#include "photofile.h"
#include "printer.h"
#include "profilesdialog.h"

#include <QApplication>
#include <QCloseEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPointer>
#include <QScreen>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QStyle>
#include <QThreadPool>
#include <QToolButton>
#include <algorithm>
#include <future>

// ---- A label that shortens its text

void ShortenedLabel::setFullText(const QString &text)
{
    m_full = text;
    fit();
}

QSize ShortenedLabel::minimumSizeHint() const { return QSize(0, QLabel::minimumSizeHint().height()); }

void ShortenedLabel::resizeEvent(QResizeEvent *event)
{
    QLabel::resizeEvent(event);
    fit();
}

void ShortenedLabel::fit() { setText(fontMetrics().elidedText(m_full, Qt::ElideRight, width())); }

// ---- A box as tall as its wrapped text

void FittedGroupBox::fit()
{
    int needed = layout() ? layout()->totalHeightForWidth(width()) : -1;
    if (needed < 0 && layout()) needed = layout()->totalSizeHint().height();
    if (needed >= 0 && minimumHeight() != needed) setMinimumHeight(needed);
}

QSize FittedGroupBox::sizeHint() const
{
    // The height its text needs at its width, and no more: Qt's own hint guesses at a narrower width.
    return QSize(QGroupBox::sizeHint().width(), minimumHeight());
}

QSize FittedGroupBox::minimumSizeHint() const
{
    return QSize(QGroupBox::minimumSizeHint().width(), minimumHeight());
}

bool FittedGroupBox::event(QEvent *event)
{
    bool handled = QGroupBox::event(event);
    if (event->type() == QEvent::LayoutRequest) fit();
    return handled;
}

void FittedGroupBox::resizeEvent(QResizeEvent *event)
{
    QGroupBox::resizeEvent(event);
    fit();
}

// ---- The place to drop a file

void DropArea::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    // The text color, faded: it shows against the background on light and dark desktops alike.
    QColor edge = palette().color(QPalette::WindowText);
    edge.setAlpha(110);
    QPen dashes(edge, 2, Qt::DashLine);
    painter.setPen(dashes);
    painter.setBrush(palette().color(QPalette::Base));
    painter.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 12, 12);
}

// ---- The window

MainWindow::MainWindow(const QStringList &files)
{
    QString problem;
    m_saved = SavedSettings::load(problem);
    buildWindow();
    connectControls();
    fillProfiles();
    refresh();
    if (!problem.isEmpty()) tell(Message::Warning, problem);
    lookForPrinters();

    // Looks for printers again each time the window comes back to the front: one may have been set up.
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive && m_search) lookForPrinters();
    });

    take(files, true);
}

MainWindow::~MainWindow()
{
    // Nobody waits for the pages still being drawn, so the app doesn't either.
    ++*m_listRequest;
    if (m_file) m_file->abandon();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    // The page on its way to the printer gets there, and no page after it is sent.
    if (m_stopAsked) m_stopAsked->store(true);
    if (m_sending) {
        m_closeWhenSent = true;
        hide();
        event->ignore();
        return;
    }
    QWidget::closeEvent(event);
}

void MainWindow::buildWindow()
{
    setWindowTitle("Papercraft Print ET-8550");
    setAcceptDrops(true);
    // Tall enough that the settings and the fit panel show without scrolling, when the screen has room;
    // the title bar and a taskbar take some of the screen.
    QSize size(1360, 960);
    if (QScreen *screen = QGuiApplication::primaryScreen())
        size = size.boundedTo(screen->availableGeometry().size() - QSize(40, 80));
    resize(size);

    auto *window = new QVBoxLayout(this);
    window->setContentsMargins(16, 12, 16, 16);
    window->setSpacing(12);

    // The trail across the top, and the file open.
    auto *top = new QHBoxLayout;
    top->setSpacing(12);
    m_trail = new Trail({"File", "Layout", "Print settings", "Print"});
    m_fileName = new ShortenedLabel;
    m_fileName->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_fileName->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_waitingNote = new QPushButton;
    m_waitingNote->setAutoDefault(false);
    m_waitingNote->setToolTip("Open a file from the waiting list now");
    // The menu belongs to the window, so it stays open and usable whatever happens to its button.
    m_waitingMenu = new QMenu(this);
    m_waitingMenu->setToolTipsVisible(true);
    m_waitingNote->setMenu(m_waitingMenu);
    m_waitingNote->hide();
    top->addWidget(m_trail);
    top->addWidget(m_fileName, 1);
    top->addWidget(m_waitingNote);
    m_menu = new QToolButton;
    m_menu->setIcon(QIcon::fromTheme("application-menu", QIcon::fromTheme("open-menu-symbolic")));
    m_menu->setText("☰");  // shows when the desktop has no icon for a menu
    m_menu->setAutoRaise(true);
    m_menu->setPopupMode(QToolButton::InstantPopup);
    m_menu->setToolTip("Menu");
    m_menu->setAccessibleName("Menu");
    auto *menu = new QMenu(m_menu);
    menu->setToolTipsVisible(true);
    m_lineUp = menu->addAction("Line up fronts and backs…", this, &MainWindow::lineUp);
    menu->addSeparator();
    m_about = menu->addAction("About Papercraft Print ET-8550", this, &MainWindow::showAbout);
    m_menu->setMenu(menu);
    top->addWidget(m_menu);
    window->addLayout(top);
    auto *line = new QFrame;
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Sunken);
    window->addWidget(line);

    m_setupNote = new Messages(Qt::AlignLeft);
    window->addWidget(m_setupNote);

    m_stack = new QStackedWidget;
    m_stack->addWidget(buildFileStep());
    m_layout = new LayoutView;
    m_stack->addWidget(m_layout);
    m_stack->addWidget(buildSettingsStep());
    m_stack->addWidget(buildPrintStep());
    window->addWidget(m_stack, 1);

    // Along the bottom: Back, the line that says how things went, and Next.
    auto *bottom = new QHBoxLayout;
    bottom->setSpacing(12);
    m_back = new QPushButton(QIcon::fromTheme("go-previous"), "Back");
    m_status = new Messages(Qt::AlignLeft);
    m_status->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_stop = new QPushButton(QIcon::fromTheme("process-stop"), "Stop");
    m_quit = new QPushButton(QIcon::fromTheme("application-exit"), "Quit");
    m_forward = new QPushButton("Next");
    m_forward->setIcon(QIcon::fromTheme("go-next"));
    m_forward->setLayoutDirection(Qt::RightToLeft);
    for (QPushButton *button : {m_back, m_stop, m_quit, m_forward}) button->setMinimumWidth(120);
    bottom->addWidget(m_back, 0, Qt::AlignBottom);
    // One line sits level with the buttons. Lines that need more height than the buttons fill the row, with the
    // buttons at its bottom.
    bottom->addWidget(m_status, 1, Qt::AlignVCenter);
    bottom->addWidget(m_stop, 0, Qt::AlignBottom);
    bottom->addWidget(m_quit, 0, Qt::AlignBottom);
    bottom->addWidget(m_forward, 0, Qt::AlignBottom);
    window->addLayout(bottom);
}

QWidget *MainWindow::buildFileStep()
{
    auto *step = new QWidget;
    auto *outer = new QVBoxLayout(step);
    outer->addStretch(2);
    auto *area = new DropArea;
    area->setMinimumSize(560, 280);
    area->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Maximum);
    auto *inside = new QVBoxLayout(area);
    inside->setContentsMargins(48, 40, 48, 40);
    inside->setSpacing(20);
    inside->addStretch();
    auto *drop = new QLabel("Drop a PDF or a photo here");
    QFont larger = drop->font();
    larger.setPointSizeF(larger.pointSizeF() * 1.6);
    drop->setFont(larger);
    drop->setAlignment(Qt::AlignCenter);
    inside->addWidget(drop);
    m_open = new QPushButton(QIcon::fromTheme("document-open"), "Open a PDF or a photo…");
    m_open->setFocus();
    m_open->setMinimumSize(m_open->sizeHint() + QSize(48, 16));
    inside->addWidget(m_open, 0, Qt::AlignHCenter);
    inside->addStretch();
    outer->addWidget(area, 0, Qt::AlignHCenter);

    // The files that wait their turn, under the place to drop a file and as wide.
    m_waitingBox = new QWidget;
    m_waitingBox->setFixedWidth(area->minimumWidth());
    auto *waiting = new QVBoxLayout(m_waitingBox);
    waiting->setContentsMargins(0, 20, 0, 0);
    waiting->setSpacing(6);
    auto *heading = new QLabel("Waiting list");
    QFont bold = heading->font();
    bold.setBold(true);
    bold.setPointSizeF(bold.pointSizeF() * 1.2);
    heading->setFont(bold);
    waiting->addWidget(heading);
    waiting->addWidget(new QLabel("Click a file to open it."));
    // A long list scrolls, so the window is no taller for it.
    m_waitingScroll = new QScrollArea;
    m_waitingScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_waitingScroll->setWidgetResizable(true);
    m_waitingScroll->setFrameShape(QFrame::NoFrame);
    auto *rows = new QWidget;
    m_waitingRows = new QVBoxLayout(rows);
    m_waitingRows->setContentsMargins(0, 0, 0, 0);
    m_waitingRows->setSpacing(4);
    m_waitingScroll->setWidget(rows);
    waiting->addWidget(m_waitingScroll);
    m_waitingBox->hide();
    outer->addWidget(m_waitingBox, 0, Qt::AlignHCenter);
    outer->addStretch(3);
    return step;
}

QWidget *MainWindow::buildSettingsStep()
{
    auto *step = new QWidget;
    auto *outer = new QVBoxLayout(step);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(10);
    m_settingsHeading = new QLabel;
    QFont heading = m_settingsHeading->font();
    heading.setBold(true);
    heading.setPointSizeF(heading.pointSizeF() * 1.4);
    m_settingsHeading->setFont(heading);
    outer->addWidget(m_settingsHeading);

    auto *middle = new QHBoxLayout;
    middle->setSpacing(16);
    outer->addLayout(middle, 1);

    // The pages on the paper, large, with the notes about them under them.
    auto *pages = new QWidget;
    auto *column = new QVBoxLayout(pages);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(10);
    m_previews = new QWidget;
    auto *previews = new QHBoxLayout(m_previews);
    previews->setContentsMargins(0, 0, 0, 0);
    previews->setSpacing(16);
    m_first = new PagePreview;
    m_second = new PagePreview;
    previews->addWidget(m_first);
    previews->addWidget(m_second);
    column->addWidget(m_previews, 1);
    m_notice = new Messages(Qt::AlignHCenter);
    column->addWidget(m_notice);
    m_steps = new QWidget;
    auto *steps = new QHBoxLayout(m_steps);
    steps->setContentsMargins(0, 0, 0, 0);
    steps->setSpacing(12);
    m_previous = new QPushButton("Previous page");
    m_position = new QLabel;
    m_position->setMinimumWidth(220);
    m_position->setAlignment(Qt::AlignCenter);
    m_next = new QPushButton("Next page");
    steps->addStretch();
    steps->addWidget(m_previous);
    steps->addWidget(m_position);
    steps->addWidget(m_next);
    steps->addStretch();
    column->addWidget(m_steps);
    middle->addWidget(pages, 1);

    // The settings, beside the pages.
    auto *panel = new QFrame;
    panel->setFrameShape(QFrame::StyledPanel);
    auto *side = new QVBoxLayout(panel);
    side->setContentsMargins(0, 0, 0, 0);
    // In a short window the settings scroll, and the fit panel stays in sight.
    auto *scroll = new QScrollArea;
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    side->addWidget(scroll);
    auto *content = new QWidget;
    auto *settings = new QVBoxLayout(content);
    settings->setContentsMargins(14, 14, 14, 14);
    settings->setSpacing(6);
    scroll->setWidget(content);

    m_profile = new QComboBox;
    leaveWheelToColumn(m_profile);
    // A profile name you chose can be any length: the list is as wide as the longest built-in name, and
    // a longer name shows in full when the list is open and when pointed at.
    m_profile->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    {
        QComboBox longest;
        longest.setSizeAdjustPolicy(QComboBox::AdjustToContents);
        longest.ensurePolished();
        for (const BuiltInProfile &builtIn : builtInProfiles()) longest.addItem(builtIn.profile.name);
        longest.addItem("Custom settings");
        m_profile->setMinimumWidth(longest.sizeHint().width());
    }
    m_editProfiles = new QPushButton("Edit profiles…");
    auto *editRow = new QWidget;
    auto *edit = new QHBoxLayout(editRow);
    edit->setContentsMargins(0, 0, 0, 0);
    edit->addWidget(m_editProfiles);
    edit->addStretch();
    m_whole = new QCheckBox("Print the whole photo");
    m_whole->setToolTip("On: the whole photo prints, with white strips where the photo and the paper have different "
                        "shapes.\nOff: the photo fills the paper, and the edges that don't fit are trimmed. Drag the photo in "
                        "the preview to choose which part prints.");
    m_shrink = new QCheckBox("Shrink pages to fit the paper");
    m_settings = new SettingsControls;
    m_settings->insertRow(0, "Profile", m_profile);
    m_settings->insertRow(1, QString(), editRow);
    // Shrinking and the whole photo fit the pages to the paper, so they sit with the paper size and Borderless.
    m_settings->addBelowBorderless(m_shrink);
    m_settings->addBelowBorderless(m_whole);
    settings->addWidget(m_settings);
    m_settingsProblem = new Messages(Qt::AlignLeft);
    settings->addWidget(m_settingsProblem);
    settings->addStretch();

    // Under the settings and always in sight: why some artwork won't print, and other settings for some pages.
    auto *below = new QVBoxLayout;
    below->setContentsMargins(14, 6, 14, 14);
    below->setSpacing(10);
    m_fit = new FitPanel;
    below->addWidget(m_fit);
    m_otherSettings = new QPushButton("Print some of these pages with other print settings…");
    below->addWidget(m_otherSettings, 0, Qt::AlignLeft);
    side->addLayout(below);

    // The column is as wide as its settings need, so no list is ever cut short; more room goes to the pages.
    // The desktop's style sets the lists' sizes, so it comes first.
    panel->ensurePolished();
    int needed = content->minimumSizeHint().width() + scroll->verticalScrollBar()->sizeHint().width() + 2 * scroll->frameWidth()
        + 2 * panel->frameWidth();
    needed = std::max(needed, m_otherSettings->sizeHint().width() + 28 + 2 * panel->frameWidth());
    panel->setMinimumWidth(std::max(380, needed));
    middle->addWidget(panel);
    return step;
}

QWidget *MainWindow::buildPrintStep()
{
    auto *step = new QWidget;
    auto *outer = new QVBoxLayout(step);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(12);

    // The printer and the copies: choices about this print job, not about the pages.
    auto *choices = new QHBoxLayout;
    choices->setSpacing(10);
    m_printerLabel = new QLabel("Printer");
    m_printer = new QComboBox;
    m_printer->setMinimumWidth(340);
    m_copies = new QSpinBox;
    m_copies->setRange(1, 99);
    auto *copiesLabel = new QLabel("Copies");
    copiesLabel->setBuddy(m_copies);
    m_printerLabel->setBuddy(m_printer);
    choices->addWidget(m_printerLabel);
    choices->addWidget(m_printer);
    choices->addSpacing(24);
    choices->addWidget(copiesLabel);
    choices->addWidget(m_copies);
    choices->addStretch();
    outer->addLayout(choices);

    m_printSummary = new QLabel;
    QFont bold = m_printSummary->font();
    bold.setBold(true);
    bold.setPointSizeF(bold.pointSizeF() * 1.2);
    m_printSummary->setFont(bold);
    outer->addWidget(m_printSummary);
    m_journey = new JourneyView;
    outer->addWidget(m_journey);
    m_progress = new QLabel;
    outer->addWidget(m_progress);

    // The step printing goes on with, large, beside the page it prints.
    auto *now = new QHBoxLayout;
    now->setSpacing(16);
    m_loadBox = new FittedGroupBox;
    m_loadBox->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_loadBox->setAlignment(Qt::AlignLeft);
    QFont title = m_loadBox->font();
    title.setBold(true);
    title.setPointSizeF(title.pointSizeF() * 1.2);
    m_loadBox->setFont(title);
    auto *load = new QVBoxLayout(m_loadBox);
    load->setContentsMargins(16, 16, 16, 16);
    load->setSpacing(14);
    // Only the title is bold: what's inside says so for itself.
    QFont plain = font();
    plain.setBold(false);
    m_instruction = new QLabel;
    m_instruction->setWordWrap(true);
    QFont larger = plain;
    larger.setPointSizeF(larger.pointSizeF() * 1.15);
    m_instruction->setFont(larger);
    // Once every page is printed, a tick beside the line that says so, in place of a heading.
    m_doneIcon = new QLabel;
    int tick = QFontMetrics(larger).height() * 3 / 2;
    m_doneIcon->setPixmap(QIcon::fromTheme("dialog-ok-apply", style()->standardIcon(QStyle::SP_DialogApplyButton))
                              .pixmap(QSize(tick, tick), devicePixelRatioF()));
    m_doneIcon->hide();
    auto *line = new QHBoxLayout;
    line->setSpacing(12);
    line->addWidget(m_doneIcon, 0, Qt::AlignTop);
    line->addWidget(m_instruction, 1);
    load->addLayout(line);
    m_printProblem = new Messages(Qt::AlignLeft);
    m_printProblem->setFont(plain);
    load->addWidget(m_printProblem);
    m_print = new QPushButton;
    m_print->setDefault(true);
    m_print->setMinimumSize(320, 56);
    QFont large = plain;
    large.setPointSizeF(large.pointSizeF() * 1.4);
    m_print->setFont(large);
    load->addWidget(m_print, 0, Qt::AlignHCenter);
    auto *left = new QVBoxLayout;
    left->addWidget(m_loadBox);
    left->addStretch();
    now->addLayout(left, 3);
    m_printPreview = new PagePreview;
    now->addWidget(m_printPreview, 2);
    outer->addLayout(now, 1);
    return step;
}

// ---- What each control does

void MainWindow::connectControls()
{
    connect(m_open, &QPushButton::clicked, this, &MainWindow::chooseFile);
    connect(m_trail, &Trail::stepChosen, this, [this](int step) {
        if (step == 2) goTo(Step::Settings, groupStarts().value(0));
        else goTo(Step(step));
    });
    connect(m_back, &QPushButton::clicked, this, &MainWindow::goBack);
    connect(m_forward, &QPushButton::clicked, this, &MainWindow::goNext);
    connect(m_stop, &QPushButton::clicked, this, &MainWindow::stopPrinting);
    connect(m_quit, &QPushButton::clicked, this, &QWidget::close);

    // Layout
    connect(m_layout, &LayoutView::bothSidesChosen, this, [this] {
        m_saved.bothSides = true;
        save();
        changeLayout([&] { m_plan.everyPageOnBothSides(); });
    });
    connect(m_layout, &LayoutView::oneSideChosen, this, [this] {
        m_saved.bothSides = false;
        save();
        changeLayout([&] { m_plan.everyPageOnOneSide(); });
    });
    connect(m_layout, &LayoutView::nextOnBackChosen, this,
        [this](int sheet) { changeLayout([&] { m_plan.putNextOnBack(sheet); }); });
    connect(m_layout, &LayoutView::ownSheetChosen, this,
        [this](int sheet) { changeLayout([&] { m_plan.giveBackItsOwnSheet(sheet); }); });
    connect(m_layout, &LayoutView::moveChosen, this,
        [this](int sheet, int by) { changeLayout([&] { m_plan.move(sheet, by); }); });
    connect(m_layout, &LayoutView::leaveOutChosen, this,
        [this](int sheet) { changeLayout([&] { m_plan.leaveOut(sheet); }); });
    connect(m_layout, &LayoutView::putBackChosen, this,
        [this](int page) { changeLayout([&] { m_plan.putBack(page); }); });

    // Print settings
    connect(m_previous, &QPushButton::clicked, this, [this] {
        QList<int> sheets = sheetsOnShow();
        int at = int(sheets.indexOf(m_plan.sheetOf(m_page)));
        if (at > 0) showSheetOf(m_plan.sheets()[sheets[at - 1]].front);
    });
    connect(m_next, &QPushButton::clicked, this, [this] {
        QList<int> sheets = sheetsOnShow();
        int at = int(sheets.indexOf(m_plan.sheetOf(m_page)));
        if (at >= 0 && at + 1 < sheets.size()) showSheetOf(m_plan.sheets()[sheets[at + 1]].front);
    });
    connect(m_whole, &QCheckBox::toggled, this, [this](bool on) {
        Trim trim = m_trim;
        trim.whole = on;
        setTrim(trim);
    });
    for (PagePreview *preview : {m_first, m_printPreview}) connect(preview, &PagePreview::trimmed, this, &MainWindow::setTrim);
    connect(m_shrink, &QCheckBox::toggled, this, [this](bool on) {
        m_shrinkOn = on;
        m_plan.setShrinks(on);
        percentKnown();
        startOverIfFinished();
        savePlan();
        say("");
        refresh();
        showEverything();
    });
    connect(m_settings, &SettingsControls::changed, this,
        [this](const Profile &settings) { changeSettings([&] { m_saved.current.takeSettings(settings); }); });
    // Choosing a profile copies the profile's settings into the print settings, also when the profile
    // is chosen again.
    connect(m_profile, &QComboBox::activated, this, [this](int index) {
        int chosen = m_profile->itemData(index).toInt();
        if (chosen < 0) {
            refresh();
            return;
        }
        changeSettings([&] {
            m_saved.selected = chosen;
            m_saved.current = m_saved.profiles[size_t(chosen)].copy("");
        });
    });
    connect(m_editProfiles, &QPushButton::clicked, this, &MainWindow::editProfiles);
    connect(m_otherSettings, &QPushButton::clicked, this, &MainWindow::chooseOtherSettings);

    // The fit panel's fixes change the print settings on show, as choosing the same settings there would.
    connect(m_fit, &FitPanel::sizeChosen, this, [this](const Fit::SizeFix &fix) {
        changeSettings([&] {
            m_saved.current.size = fix.code;
            m_saved.current.borderless = fix.borderless;
        });
    });
    connect(m_fit, &FitPanel::borderlessChosen, this, [this] { changeSettings([&] { m_saved.current.borderless = true; }); });
    connect(m_fit, &FitPanel::groupsChosen, this, [this](const QList<Fit::Group> &groups) {
        // The pages that stay keep these settings on show; the others get settings of their own.
        QList<int> staying;
        for (const Fit::Group &group : groups) {
            if (group.stays) {
                staying << group.pages;
                continue;
            }
            Profile paper = m_saved.current.copy("");
            paper.size = group.size.code;
            paper.borderless = group.size.borderless;
            paper.repair();
            m_plan.reprintFronts(m_plan.setPaperOf(group.pages, paper));
        }
        int shown = !staying.isEmpty() ? staying.first() : groups.value(0).pages.value(0, m_page);
        m_group = m_plan.joinSamePapers(m_plan.paperOf(shown));
        m_page = shown;
        showPaperOf(m_page);
        papersChanged();
    });
    connect(m_fit, &FitPanel::shrinkChosen, this, [this] { m_shrink->setChecked(true); });

    // Print
    connect(m_print, &QPushButton::clicked, this, &MainWindow::printPressed);
    connect(m_journey, &JourneyView::stateChosen, this, [this](const QList<int> &pages, PrintPlan::State state) {
        for (int page : pages) m_plan.setState(page, state);
        planChanged();
    });
    connect(m_copies, &QSpinBox::valueChanged, this, [this](int count) {
        m_plan.setCopies(count);
        // So there are as many backs as fronts.
        m_plan.reprintFronts();
        savePlan();
        refresh();
        showPages();
    });
    connect(m_printer, &QComboBox::activated, this, [this](int index) {
        if (!m_search || index < 0 || index >= m_search->printers.size()) return;
        m_saved.printer = m_search->printers[index].name;
        save();
        noteNewDriver();
        refresh();
    });
}

template <typename Result>
void MainWindow::later(std::function<Result()> work, std::function<void(Result)> done,
    std::function<void(const QString &)> failed)
{
    if (!failed) failed = [this](const QString &problem) { complain(problem); };
    QPointer<MainWindow> window(this);
    QThreadPool::globalInstance()->start([window, work = std::move(work), done = std::move(done),
                                             failed = std::move(failed)]() mutable {
        auto report = [&](const QString &problem) {
            QMetaObject::invokeMethod(window, [failed, problem] { failed(problem); }, Qt::QueuedConnection);
        };
        try {
            auto result = std::make_shared<Result>(work());
            QMetaObject::invokeMethod(window, [done, result] { done(std::move(*result)); }, Qt::QueuedConnection);
        } catch (const PrintProblem &problem) {
            report(problem.message());
        } catch (const std::exception &problem) {
            qWarning("%s", problem.what());
            report(QString::fromStdString(problem.what()));
        }
    });
}

// ---- The steps

bool MainWindow::skipsLayout() const { return !m_file || isPhoto() || m_file->pageCount() == 1; }

QList<int> MainWindow::groupStarts() const
{
    QList<int> starts;
    for (int group = 0; group < m_plan.groupCount(); group++) starts << m_plan.pagesOn(group).value(0, 1);
    return starts;
}

void MainWindow::goTo(Step step, int page, bool keepApart)
{
    if (m_busy || (step != Step::File && !m_file)) return;
    if (step == Step::Layout && skipsLayout()) step = Step::Settings;
    // Leaving the settings on show: settings that became the same as others become one with them.
    if (m_step == Step::Settings) {
        m_plan.joinSamePapers(keepApart && page > 0 ? m_plan.paperOf(page) : -1);
        savePlan();
    }
    m_step = step;
    if (step == Step::Settings) {
        if (page < 1 || !m_plan.isPrinting(page)) page = groupStarts().value(0, 1);
        m_page = page;
        m_group = m_plan.paperOf(page);
        showPaperOf(page);
    }
    m_stack->setCurrentIndex(int(step));
    // A fit check for the step left, or for another file, offers nothing here.
    ++m_fitRequest;
    m_fit->clear();
    say("");
    refresh();
    // The keyboard starts on the step's main button.
    QPushButton *main = step == Step::File ? m_open : step == Step::Print && !m_plan.isFinished() ? m_print : m_forward;
    if (main->isEnabled()) main->setFocus();
    showEverything();
}

void MainWindow::goNext()
{
    QList<int> starts = groupStarts();
    switch (m_step) {
    case Step::File:
        goTo(skipsLayout() ? Step::Settings : Step::Layout, starts.value(0));
        break;
    case Step::Layout:
        goTo(Step::Settings, starts.value(0));
        break;
    case Step::Settings: {
        // Settings that became the same as these join them first, so Next moves on to settings not yet on show.
        QList<int> shown = m_plan.pagesOn(m_group);
        m_plan.joinSamePapers();
        int at = m_plan.paperOf(shown.value(0, 1));
        starts = groupStarts();
        if (at + 1 < starts.size()) goTo(Step::Settings, starts[at + 1]);
        else goTo(Step::Print);
        break;
    }
    case Step::Print:
        // Once every page is printed: on to the next file, the first that waits when some do.
        if (!m_plan.isFinished()) break;
        if (m_waiting.isEmpty()) goTo(Step::File);
        else openWaiting(m_waiting.first());
        break;
    }
}

void MainWindow::goBack()
{
    QList<int> starts = groupStarts();
    switch (m_step) {
    case Step::File:
        break;
    case Step::Layout:
        goTo(Step::File);
        break;
    case Step::Settings:
        if (m_group > 0 && m_group <= starts.size()) goTo(Step::Settings, starts[m_group - 1]);
        else goTo(skipsLayout() ? Step::File : Step::Layout);
        break;
    case Step::Print:
        goTo(Step::Settings, starts.value(starts.size() - 1));
        break;
    }
}

// ---- Opening and showing a file

void MainWindow::chooseFile()
{
    QString folder = QDir(m_saved.folder).exists() ? m_saved.folder : QString();
    QString path = QFileDialog::getOpenFileName(this, "Open a PDF or a photo", folder,
        "PDFs and photos (*.pdf *.jpg *.jpeg *.png *.heic *.heif *.PDF *.JPG *.JPEG *.PNG *.HEIC *.HEIF)");
    if (!path.isEmpty()) openAt(path);
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls()) event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *event)
{
    // The first file dropped opens, as a file chosen with Open does; the others go on the waiting list.
    QStringList paths;
    for (const QUrl &url : event->mimeData()->urls())
        if (url.isLocalFile()) paths << url.toLocalFile();
    take(paths, true);
}

// ---- The waiting list

namespace {

QString waitingCount(qsizetype files) { return files == 1 ? QString("1 file") : QString("%1 files").arg(files); }

} // namespace

void MainWindow::takeFiles(const QStringList &paths)
{
    // A window closed while pages were being sent comes back: there is more to print.
    if (m_closeWhenSent) {
        m_closeWhenSent = false;
        show();
    }
    // A file on show stays on show, and so does a window open in front of this one.
    take(paths, m_step == Step::File && !QApplication::activeModalWidget());
}

void MainWindow::take(QStringList paths, bool now)
{
    QString first;
    if (now && !m_busy && !paths.isEmpty()) first = paths.takeFirst();
    qsizetype added = 0;
    for (const QString &path : paths) {
        bool onShow = first.isEmpty() && m_file && m_step != Step::File && m_file->filePath() == path;
        if (path == first || onShow || m_waiting.contains(path)) continue;
        m_waiting << path;
        added++;
    }
    if (!first.isEmpty()) {
        m_waiting.removeAll(first);
        showWaiting();
        openAt(first, 1, [this] {
            // Whatever opening the file had to say stays.
            if (m_waiting.isEmpty() || !m_status->isEmpty()) return;
            qsizetype count = m_waiting.size();
            tell(Message::Note, count == 1 ? QString("1 more file is on the waiting list. To open it now, click Waiting list at the top.")
                                           : QString("%1 more files are on the waiting list. To open one of them now, click Waiting list at the top.").arg(count));
        });
        return;
    }
    if (added == 0) return;
    showWaiting();
    refresh();
    // The File step shows the list itself; on every other step, the button at the top opens it.
    QString how = m_step == Step::File ? QString() : added == 1 ? QString(" To open it now, click Waiting list at the top.")
                                                                 : QString(" To open one of them now, click Waiting list at the top.");
    tell(Message::Note, (added == 1 ? QString("%1 was added to the waiting list.").arg(QFileInfo(m_waiting.last()).fileName())
                                    : QString("%1 were added to the waiting list.").arg(waitingCount(added))) + how);
}

void MainWindow::openWaiting(QString path)
{
    if (m_busy) return;
    // A file that can't be opened is off the list too, so the next file isn't held up by it.
    m_waiting.removeAll(path);
    showWaiting();
    openAt(path, 1, {}, false, true);
}

void MainWindow::showWaiting()
{
    while (QLayoutItem *item = m_waitingRows->takeAt(0)) {
        if (QWidget *row = item->widget()) row->deleteLater();
        delete item;
    }
    m_waitingOpen.clear();
    m_waitingRemove.clear();
    m_waitingMenu->clear();
    // A long name is shortened in the middle, and shows in full when pointed at. An & in a name shows as it is.
    auto shortened = [](const QWidget *on, const QString &name, int width) {
        return on->fontMetrics().elidedText(name, Qt::ElideMiddle, width).replace(QString("&"), QString("&&"));
    };
    int rowHeight = 0;
    for (const QString &path : std::as_const(m_waiting)) {
        QString name = QFileInfo(path).fileName();
        // On every step but File, the menu of the button at the top lists the file. The menu has closed by the time
        // the file opens, so the list can be made anew.
        QAction *pick = m_waitingMenu->addAction(shortened(m_waitingMenu, name, 420));
        pick->setToolTip(path);
        connect(pick, &QAction::triggered, this, [this, path] {
            if (!m_printing) openWaiting(path);
        }, Qt::QueuedConnection);
        auto *row = new QWidget;
        auto *line = new QHBoxLayout(row);
        line->setContentsMargins(0, 0, 0, 0);
        line->setSpacing(6);
        auto *open = new QPushButton;
        open->setText(shortened(open, name, m_waitingBox->width() - 120));
        open->setToolTip(path);
        open->setAccessibleName(QString("Open %1").arg(name));
        auto *remove = new QToolButton;
        remove->setIcon(QIcon::fromTheme("list-remove", style()->standardIcon(QStyle::SP_DialogCloseButton)));
        remove->setAutoRaise(true);
        remove->setToolTip(QString("Remove %1 from the waiting list").arg(name));
        remove->setAccessibleName(remove->toolTip());
        connect(open, &QPushButton::clicked, this, [this, path] { openWaiting(path); });
        connect(remove, &QToolButton::clicked, this, [this, path] {
            m_waiting.removeAll(path);
            m_setAside.remove(path);
            showWaiting();
            refresh();
        });
        line->addWidget(open, 1);
        line->addWidget(remove);
        m_waitingRows->addWidget(row);
        m_waitingOpen << open;
        m_waitingRemove << remove;
        rowHeight = std::max(open->sizeHint().height(), remove->sizeHint().height());
    }
    m_waitingRows->addStretch();
    // Four files show at once.
    int rows = std::min(4, int(m_waiting.size()));
    m_waitingScroll->setFixedHeight(rows * rowHeight + std::max(0, rows - 1) * m_waitingRows->spacing());
    m_waitingBox->setVisible(!m_waiting.isEmpty());
}

void MainWindow::openAt(const QString &path, int page, std::function<void()> opened, bool reload, bool fromList)
{
    if (m_busy) return;
    // While other files wait, the file left waits with them. With no waiting list, a file opened takes its place.
    bool keepsLast = fromList || !m_waiting.isEmpty();
    setBusy(true);
    say(QString("Opening %1…").arg(QFileInfo(path).fileName()));
    later<std::shared_ptr<OpenFile>>([path] { return OpenFile::open(path); },
        [this, page, opened, reload, keepsLast](std::shared_ptr<OpenFile> file) {
            std::shared_ptr<OpenFile> last = m_file;
            m_file = file;
            if (last) last->abandon();
            bool sameFile = last && last->filePath() == m_file->filePath();
            // The file left goes to the end of the waiting list as it is, when it still has pages to print.
            QString setAside;
            if (keepsLast && last && !sameFile && !m_plan.isFinished()) {
                // Settings that became the same as others become one with them, as on leaving Print settings.
                if (m_step == Step::Settings) m_plan.joinSamePapers();
                m_setAside.insert(last->filePath(), {m_plan, m_trim, last->written()});
                if (!m_waiting.contains(last->filePath())) m_waiting << last->filePath();
                setAside = last->fileName();
            }
            // The file on show waits no longer, however it was opened.
            if (m_waiting.removeAll(m_file->filePath()) > 0 || !setAside.isEmpty()) showWaiting();
            // A file opened starts afresh, the same file opened again too; a file read again after a change doesn't.
            if (!reload || !sameFile) {
                QSignalBlocker quiet(m_copies);
                m_copies->setValue(1);
                m_trim = Trim::middle();
                m_shrinkOn = false;
            }
            // The same file read again after a change keeps its plan; a file opened gets the plan kept for it, when
            // printing had started and not finished, or else a new plan.
            bool samePlan = reload && sameFile && last->pageCount() == m_file->pageCount();
            bool kept = false;
            if (!samePlan) {
                std::optional<PrintPlan> plan;
                // A file set aside comes back as it was left, when it is still the file as written then.
                bool wasSetAside = false;
                if (auto found = m_setAside.constFind(m_file->filePath()); found != m_setAside.constEnd()) {
                    if (found->written == m_file->written() && found->plan.pageCount() == m_file->pageCount()) {
                        plan = found->plan;
                        m_trim = found->trim;
                        wasSetAside = true;
                    }
                    m_setAside.remove(m_file->filePath());
                }
                if (!plan && !isPhoto()) plan = PlanFile::load(m_file->filePath(), m_file->written(), m_file->pageCount());
                if (plan) {
                    m_plan = *plan;
                    QSignalBlocker quiet(m_copies);
                    m_copies->setValue(m_plan.copies());
                    // The pages go on printing at the size they started at.
                    m_shrinkOn = m_plan.shrinks();
                    // A plan kept from an earlier run of the app has always started; a file set aside may not have.
                    kept = m_plan.hasStarted();
                } else {
                    newPlan();
                }
                m_layout->forgetLooks();
                // A plan kept from an earlier run of the app goes on printing. A file set aside was left with printing
                // stopped, and comes back so: the way to the other files stays open.
                m_printing = kept && !wasSetAside;
                m_printingOn.clear();
                m_knownPercent.reset();
            }
            checkShrinking();
            m_saved.folder = QFileInfo(m_file->filePath()).absolutePath();
            save();
            setBusy(false);
            // A plan that goes on opens on Print; another file goes on from File; the same file stays where it was.
            if (kept) {
                goTo(Step::Print);
                tell(Message::Note, QString("Printing %1 goes on where it stopped.").arg(m_file->fileName()));
            } else if (!samePlan) {
                if (m_step == Step::Settings) m_step = Step::File;  // the old file's settings have nothing to join
                goTo(skipsLayout() ? Step::Settings : Step::Layout, std::min(page, m_file->pageCount()));
            } else {
                // The plan goes on with the file as written now.
                savePlan();
                say("");
                refresh();
                showEverything();
            }
            // Whatever opening the file had to say stays.
            if (!setAside.isEmpty() && m_status->isEmpty()) tell(Message::Note, QString("%1 is now on the waiting list.").arg(setAside));
            if (opened) opened();
        },
        [this](const QString &problem) {
            setBusy(false);
            complain(problem);
        });
}

void MainWindow::showEverything()
{
    showPages([this] {
        if (m_step == Step::Layout) fillLooks();
    });
}

void MainWindow::showSheetOf(int page)
{
    if (!m_file || !m_plan.isPrinting(page)) return;
    m_page = page;
    say("");
    refresh();
    showPages();
}

void MainWindow::setTrim(Trim trim)
{
    m_trim = trim;
    startOverIfFinished();
    refresh();
    showPages();
}

SheetKey MainWindow::keyOf(int page) const
{
    Sides sides = m_plan.sides();
    SheetKey key{page, isBack(sides, page), m_saved.sheetOf(paperOf(page)), m_trim};
    key.otherSide = sides.value(page);
    key.percent = percent();
    return key;
}

int MainWindow::percent() const
{
    bool shrinking = m_shrinkOn && m_shrinking && m_shrinking->needed && !isPhoto();
    return shrinking ? m_shrinking->percent : 100;
}

QList<SheetKey> MainWindow::pagesOnShow() const
{
    if (!m_file) return {};
    if (m_step == Step::Settings) {
        int sheet = m_plan.sheetOf(m_page);
        if (sheet < 0) return {keyOf(m_page)};
        QList<SheetKey> keys;
        for (int page : m_plan.sheets()[sheet].pages()) keys << keyOf(page);
        return keys;
    }
    if (m_step == Step::Print) {
        std::optional<int> run = m_plan.currentRun();
        if (!run) return {};
        return {keyOf(m_plan.toDo(m_plan.runs()[*run]).first().page)};
    }
    return {};
}

void MainWindow::showPages(std::function<void()> shown)
{
    std::shared_ptr<OpenFile> file = m_file;
    QList<PagePreview *> previews = m_step == Step::Settings ? QList<PagePreview *>{m_first, m_second}
        : m_step == Step::Print                              ? QList<PagePreview *>{m_printPreview}
                                                             : QList<PagePreview *>{};
    QList<SheetKey> keys = pagesOnShow();
    if (!file || previews.isEmpty()) {
        if (shown) shown();
        return;
    }
    int request = ++m_previewRequest;
    file->keepOnly(keys);
    m_noticeRequest++;  // a notice still on its way is about the pages shown before
    m_notice->clear();
    if (keys.isEmpty())
        for (PagePreview *preview : previews) preview->clear();

    struct Drawing {
        int preview;
        SheetKey key;
        QImage picture;
    };
    QList<Drawing> wanted;
    for (int i = 0; i < keys.size() && i < previews.size(); i++) {
        const SheetKey &key = keys[i];
        if (previews[i]->isShowing(file, key)) continue;
        // A photo that is only trimmed differently stays on show until the new picture is ready. An empty frame
        // says what is being drawn for it.
        if (!previews[i]->isShowingApartFromTrim(file, key))
            previews[i]->clear(isPhoto() ? QString("Drawing the photo…") : QString("Drawing page %1…").arg(key.page));
        wanted.append({i, key, {}});
    }
    auto finish = [this, file, keys, request, shown] {
        if (request == m_previewRequest) showNotice(file, keys);
        if (shown) shown();
    };
    if (wanted.isEmpty()) {
        finish();
        return;
    }
    later<QList<Drawing>>(
        [file, wanted]() mutable {
            std::vector<std::future<QImage>> drawings;
            for (const Drawing &drawing : wanted)
                drawings.push_back(std::async(std::launch::async, [file, key = drawing.key] {
                    return PagePreview::toImage(*file->draw(key)->onPaper);
                }));
            for (int i = 0; i < wanted.size(); i++) wanted[i].picture = drawings[size_t(i)].get();
            return wanted;
        },
        [this, file, request, previews, finish](QList<Drawing> drawn) {
            if (request != m_previewRequest) return;
            for (Drawing &drawing : drawn) previews[drawing.preview]->showPage(file, drawing.key, std::move(drawing.picture));
            finish();
        },
        [this, file, keys, request, previews, finish](const QString &problem) {
            if (file != m_file) return;  // another file is on show by now
            // The page won't come, so the frames stop saying that the page is being drawn.
            if (request == m_previewRequest)
                for (PagePreview *preview : previews) preview->stopWaiting();
            // The fit panel tells about a page too long to print at its true size.
            auto *pdf = dynamic_cast<PdfFile *>(file.get());
            bool tooLong = pdf && std::any_of(keys.begin(), keys.end(), [&](const SheetKey &key) { return !pdf->canDraw(key.page, key.percent); });
            if (!tooLong) complain(problem);
            finish();
        });
}

void MainWindow::showNotice(const std::shared_ptr<OpenFile> &file, const QList<SheetKey> &keys)
{
    int request = ++m_noticeRequest;
    if (m_step != Step::Settings) return;
    later<QList<Message>>(
        [file, keys] {
            QList<Message> lines;
            for (const SheetKey &key : keys) {
                PageLook look = file->look(key);
                if (std::optional<QString> note = file->sizeNote(key, look.turned)) lines.append({Message::Note, *note});
            }
            return lines;
        },
        [this, request](QList<Message> lines) {
            if (request == m_noticeRequest) m_notice->setMessages(lines);
        },
        [this, request](const QString &) {
            if (request == m_noticeRequest) m_notice->clear();
        });
    checkFit();
}

void MainWindow::checkFit()
{
    int request = ++m_fitRequest;
    auto pdf = std::dynamic_pointer_cast<PdfFile>(m_file);
    // A shrunk page fits by its percentage; while the percentage is worked out, there's nothing to say yet.
    if (!pdf || m_step != Step::Settings || percent() < 100 || (m_shrinkOn && !m_shrinking)) {
        m_fit->clear();
        return;
    }
    const FoundPrinter *printer = chosenPrinter();
    QSet<QString> unlisted = printer && printer->unlisted ? *printer->unlisted : QSet<QString>();
    // The pages that print with the settings on show.
    QList<int> pages = m_plan.pagesOn(m_group);
    Profile settings = m_plan.printsWith(m_group).copy("");
    Sides sides = m_plan.sides();
    Shift backShift = m_saved.sheetOf(settings).backShift;
    later<Fit::Report>([pdf, pages, settings, sides, unlisted, backShift] { return Fit::check(*pdf, pages, settings, sides, unlisted, backShift); },
        [this, request, pdf, settings](Fit::Report report) {
            if (request != m_fitRequest) return;
            std::optional<int> shrinkTo;
            if (m_shrinking && m_shrinking->needed) shrinkTo = m_shrinking->percent;
            m_fit->setReport(report, Advice::fitWords(report, *pdf, settings), shrinkTo);
        },
        [this, request](const QString &) {
            if (request == m_fitRequest) m_fit->clear();
        });
}

// ---- Shrinking

void MainWindow::checkShrinking()
{
    m_shrinking.reset();
    int request = ++m_shrinkRequest;
    auto pdf = std::dynamic_pointer_cast<PdfFile>(m_file);
    if (!pdf) return;
    // Each page fits the paper it prints on, all at the same percentage.
    PdfFile::Sheets sheets;
    for (int page = 1; page <= pdf->pageCount(); page++) sheets << m_saved.sheetOf(paperOf(page));
    Sides sides = m_plan.sides();
    // Pages left out don't decide how much the pages that print shrink.
    QList<int> printing = m_plan.pages();
    later<Shrinking>(
        [pdf, sheets, sides, printing] {
            Shrinking shrinking;
            shrinking.needed = pdf->needsShrinking(sheets, sides, printing);
            if (shrinking.needed) shrinking.percent = pdf->shrinkPercent(sheets, sides, printing);
            return shrinking;
        },
        [this, request](Shrinking shrinking) {
            if (request != m_shrinkRequest) return;
            m_shrinking = shrinking;
            if (!shrinking.needed) {
                m_shrinkOn = false;
                m_plan.setShrinks(false);
            }
            percentKnown();
            refresh();
            showEverything();
        },
        [this, request](const QString &) {
            // A page that can't be drawn says why when it is on show; shrinking stays off.
            if (request != m_shrinkRequest) return;
            m_shrinking = Shrinking{};
            m_shrinkOn = false;
            m_plan.setShrinks(false);
            percentKnown();
            refresh();
        });
}

void MainWindow::percentKnown()
{
    int now = percent();
    if (m_knownPercent && *m_knownPercent != now) {
        m_plan.reprintFronts();
        savePlan();
    }
    m_knownPercent = now;
}

// ---- The plan

void MainWindow::newPlan()
{
    int pages = m_file ? m_file->pageCount() : 0;
    m_plan = PrintPlan(pages, m_saved.current);
    // Laid out as last time: on both sides when the last layout chosen was every page on both sides.
    if (m_saved.bothSides && !isPhoto()) m_plan.everyPageOnBothSides();
    m_plan.setCopies(copies());
    m_plan.setShrinks(m_shrinkOn);
}

void MainWindow::startOverIfFinished()
{
    // Every page printed or skipped: a change makes a new job, with every page to print.
    if (m_plan.isFinished()) m_plan.startOver();
}

void MainWindow::changeLayout(const std::function<void()> &change)
{
    // Leaving out the last page still to print finishes the job; only a change to a job that was already finished
    // makes a new one.
    bool finished = m_plan.isFinished();
    change();
    if (finished) startOverIfFinished();
    savePlan();
    checkShrinking();
    refresh();
    showEverything();
}

void MainWindow::planChanged()
{
    // Every page printed or skipped: printing is no longer under way.
    if (m_plan.isFinished()) m_printing = false;
    savePlan();
    refresh();
    showPages();
}

void MainWindow::savePlan()
{
    if (!m_file || isPhoto()) return;
    try {
        if (m_plan.hasStarted() && !m_plan.isFinished()) PlanFile::save(m_file->filePath(), m_file->written(), m_plan);
        else PlanFile::forget(m_file->filePath());
    } catch (const PrintProblem &problem) {
        complain(problem.message());
    }
}

Profile MainWindow::paperOf(int page) const
{
    return m_file && m_plan.pageCount() > 0 ? m_plan.printsWith(m_plan.paperOf(page)) : m_saved.current;
}

void MainWindow::papersChanged()
{
    startOverIfFinished();
    savePlan();
    checkShrinking();
    refresh();
    showEverything();
}

void MainWindow::showPaperOf(int page)
{
    if (!m_file || m_plan.pageCount() == 0) return;
    // As chosen: the source stays with the settings while sheets printed on both sides go in the rear paper feed.
    m_saved.current.takeSettings(m_plan.paper(m_plan.paperOf(page)));
}

QList<int> MainWindow::sheetsOnShow() const
{
    QList<int> sheets;
    const QList<PrintPlan::SheetOfPaper> &all = m_plan.sheets();
    for (int i = 0; i < all.size(); i++)
        if (m_plan.paperOf(all[i].front) == m_group) sheets << i;
    return sheets;
}

namespace {

/// Whether two print settings need different paper in the printer: another paper type or size.
bool otherPaper(const Profile &a, const Profile &b) { return a.paper != b.paper || a.size != b.size; }

} // namespace

std::pair<QString, QString> MainWindow::describeRun(int index) const
{
    QList<PrintPlan::Run> runs = m_plan.runs();
    QList<PrintPlan::Step> steps = m_plan.steps();
    const PrintPlan::Run &run = runs[index];
    const PrintPlan::Step &first = steps[run.first];
    const Profile paper = m_plan.printsWith(first.paper);
    int count = copies();
    if (first.back) return {QString("Turn the paper over"), Et8550::turnOver(paper, first.page - 1, m_plan.copiesLeft(first.page))};
    // The sheets of paper to load: one for each copy of a front, otherwise one for each copy of each page still to print.
    int pages = int(m_plan.toDo(run).size());
    if (pages == 0) pages = run.count;
    int sent = m_plan.toDo(run).isEmpty() ? 0 : m_plan.copiesSent(m_plan.toDo(run).first().page);
    int sheets = (first.twoSided ? count : pages * count) - sent;
    bool changes = index > 0 && otherPaper(m_plan.paper(steps[runs[index - 1].first].paper), paper);
    return {changes ? QString("Change the paper") : QString("Load the paper"), Et8550::loadBlank(paper, sheets)};
}

QString MainWindow::runLabel(const PrintPlan::Run &run) const
{
    QList<PrintPlan::Step> steps = m_plan.steps();
    const PrintPlan::Step &first = steps[run.first];
    if (isPhoto()) return "Photo";
    if (first.twoSided) return QString("Page %1, %2").arg(first.page).arg(first.back ? "back" : "front");
    QList<int> pages;
    for (int i = run.first; i < run.first + run.count; i++) pages << steps[i].page;
    return Advice::pagesList(pages);
}

QList<JourneyView::Choice> MainWindow::choicesOf(const PrintPlan::Run &run) const
{
    using State = PrintPlan::State;
    QList<PrintPlan::Step> steps = m_plan.steps();
    QList<JourneyView::Choice> choices;
    for (int i = run.first; i < run.first + run.count; i++) {
        const PrintPlan::Step &step = steps[i];
        if (!step.twoSided) {
            int page = step.page;
            if (step.state == State::ToDo) choices.append({QString("Skip page %1").arg(page), {page}, State::Skipped});
            else if (step.state == State::Skipped) choices.append({QString("Don't skip page %1").arg(page), {page}, State::ToDo});
            else choices.append({QString("Print page %1 again").arg(page), {page}, State::ToDo});
            continue;
        }
        const PrintPlan::SheetOfPaper &sheet = m_plan.sheets()[step.sheet];
        QString both = QString("pages %1 and %2").arg(sheet.front).arg(sheet.back);
        State front = m_plan.state(sheet.front), back = m_plan.state(sheet.back);
        // Printing either side again needs a new sheet of paper, so both sides print again.
        if (step.state == State::Done) {
            choices.append({QString("Print %1 again").arg(both), {sheet.front, sheet.back}, State::ToDo});
        } else if (!step.back || front == State::Skipped) {
            // The front decides for the sheet: skipped, the back has nothing to go on.
            if (front == State::Skipped) {
                QList<int> pages{sheet.front};
                if (back == State::Skipped) pages << sheet.back;
                choices.append({QString("Don't skip %1").arg(both), pages, State::ToDo});
            } else {
                QList<int> pages{sheet.front};
                if (back == State::ToDo) pages << sheet.back;
                choices.append({QString("Skip %1").arg(both), pages, State::Skipped});
            }
        } else if (back == State::ToDo) {
            choices.append({QString("Skip page %1").arg(sheet.back), {sheet.back}, State::Skipped});
        } else {
            choices.append({QString("Don't skip page %1").arg(sheet.back), {sheet.back}, State::ToDo});
        }
    }
    return choices;
}

QString MainWindow::captionOf(int page) const
{
    if (isPhoto()) return "Photo";
    Sides sides = m_plan.sides();
    if (!sides.contains(page)) return QString("Page %1").arg(page);
    return QString("Page %1, %2").arg(page).arg(isBack(sides, page) ? "back" : "front");
}

void MainWindow::fillLooks()
{
    std::shared_ptr<OpenFile> file = m_file;
    if (!file) return;
    int request = ++*m_listRequest;
    QList<std::pair<int, SheetKey>> wanted;
    for (int page = 1; page <= file->pageCount(); page++) wanted.append({page, keyOf(page)});
    QPointer<MainWindow> window(this);
    std::shared_ptr<std::atomic<int>> current = m_listRequest;
    // Until the last picture is in, a sheet without its picture says that the picture is being drawn.
    m_layout->setDrawing(true);
    QThreadPool::globalInstance()->start([window, file, wanted, request, current] {
        for (const auto &[page, key] : wanted) {
            if (request != current->load()) return;
            PageLook look;
            try {
                look = file->look(key);
            } catch (const std::exception &) {
                continue;  // the page says why when it is on show; the pages after it still get pictures
            }
            QMetaObject::invokeMethod(window, [window, page, look, request, current] {
                if (request == current->load() && window) window->m_layout->showLook(page, look);
            }, Qt::QueuedConnection);
        }
        QMetaObject::invokeMethod(window, [window, request, current] {
            if (request == current->load() && window) window->m_layout->setDrawing(false);
        }, Qt::QueuedConnection);
    });
}

void MainWindow::chooseOtherSettings()
{
    QList<int> sheets = sheetsOnShow();
    if (sheets.size() < 2 || m_busy) return;
    QDialog dialog(this);
    dialog.setWindowTitle("Other print settings");
    auto *column = new QVBoxLayout(&dialog);
    auto *words = new QLabel("Choose the pages that print with other print settings.");
    words->setWordWrap(true);
    column->addWidget(words);
    auto *list = new QListWidget;
    for (int sheet : sheets) {
        const PrintPlan::SheetOfPaper &each = m_plan.sheets()[sheet];
        auto *item = new QListWidgetItem(each.twoSided() ? QString("Pages %1 and %2").arg(each.front).arg(each.back)
                                                         : QString("Page %1").arg(each.front));
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Unchecked);
        item->setData(Qt::UserRole, sheet);
        list->addItem(item);
    }
    column->addWidget(list);
    auto *buttons = new QDialogButtonBox;
    QPushButton *use = buttons->addButton("Use other print settings", QDialogButtonBox::AcceptRole);
    buttons->addButton(QDialogButtonBox::Cancel);
    use->setDefault(true);
    use->setEnabled(false);
    column->addWidget(buttons);
    // Some pages, not all: the others keep these settings.
    auto chosen = [list] {
        QList<int> pages;
        for (int i = 0; i < list->count(); i++)
            if (list->item(i)->checkState() == Qt::Checked) pages << list->item(i)->data(Qt::UserRole).toInt();
        return pages;
    };
    connect(list, &QListWidget::itemChanged, &dialog, [&] {
        int count = int(chosen().size());
        use->setEnabled(count > 0 && count < list->count());
    });
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.resize(420, std::min(560, 160 + 28 * int(sheets.size())));
    if (dialog.exec() != QDialog::Accepted) return;
    QList<int> pages;
    for (int sheet : chosen()) pages << m_plan.sheets()[sheet].pages();
    if (pages.isEmpty()) return;
    m_plan.setPaperOf(pages, m_saved.current);
    startOverIfFinished();
    // The new settings start the same as these, and stay apart while they're changed.
    goTo(Step::Settings, pages.first(), true);
    savePlan();
}

// ---- Printing

void MainWindow::printPressed()
{
    // Everything printed or skipped: the same job prints again from the start. Printing is under way once
    // a page is sent.
    if (m_plan.isFinished()) m_plan.startOver();
    printNext();
}

void MainWindow::printNext()
{
    std::optional<int> run = m_plan.currentRun();
    if (!run) return;
    QList<PrintPlan::Step> next = m_plan.toDo(m_plan.runs()[*run]);
    if (next.first().twoSided) {
        printSide(next.first().page);
        return;
    }
    QList<int> pages;
    for (const PrintPlan::Step &step : next) pages << step.page;
    printPages(pages);
}

namespace {

/// What sending a page came to: how many of its copies were sent, and what stopped the others.
struct Sent {
    int copies = 0;
    QString problem;
};

/// What to say when sending stopped at a page: how many of the count copies were sent, and why the others weren't.
QString stoppedAt(int page, const Sent &sent, int count)
{
    if (sent.copies == 0) return sent.problem;
    return QString("%1 of %2 copies of page %3 %4 sent to the printer, then printing stopped. %5")
        .arg(sent.copies).arg(count).arg(page).arg(sent.copies == 1 ? "was" : "were", sent.problem);
}

/// What to say when the person stopped the sending after something was sent: whole names the pages every copy of
/// which was sent, and some the copies sent of the page after them; one of the two may be empty.
QString stoppedOnRequest(const QString &whole, const QString &some, bool one)
{
    if (some.isEmpty()) return QString("Printing was stopped. %1 %2 sent to the printer.").arg(whole, one ? "was" : "were");
    if (whole.isEmpty()) return QString("Printing was stopped. %1 %2 sent to the printer.").arg(some, one ? "was" : "were");
    return QString("Printing was stopped. %1 and %2 were sent to the printer.").arg(whole, some);
}

/// Some of a page's copies, as stoppedOnRequest names them: nothing when none was sent.
QString copiesOf(const QString &what, int sent, int count)
{
    return sent == 0 ? QString() : QString("%1 of %2 copies of %3").arg(sent).arg(count).arg(what);
}

} // namespace

QString MainWindow::stoppedBefore(int page) const
{
    bool earlier = m_plan.hasStarted() || m_plan.copiesSent(page) > 0;
    return earlier ? "Printing was stopped. Nothing more was sent to the printer." : "Printing was stopped. Nothing was sent to the printer.";
}

void MainWindow::pageSent(int page)
{
    m_plan.setState(page, PrintPlan::State::Done);
    savePlan();
}

void MainWindow::startSending() { m_sending = true; }

void MainWindow::endSending(const QString &printer, bool problem)
{
    m_sending = false;
    if (m_printing) {
        m_printingOn = printer;
        const QList<FoundPrinter> found = m_search ? m_search->printers : QList<FoundPrinter>();
        for (const FoundPrinter &each : found)
            if (each.name == printer) m_printingOnShown = each.shown;
    }
    if (!m_closeWhenSent) return;
    m_closeWhenSent = false;
    if (problem) show();  // the window says what went wrong
    else QCoreApplication::quit();
}

void MainWindow::printSide(int page)
{
    std::shared_ptr<OpenFile> file = m_file;
    const FoundPrinter *printer = chosenPrinter();
    if (m_busy || !file || !printer || reopenIfChanged(file)) return;
    int count = m_plan.copiesLeft(page);
    QString printerName = printer->name;
    SheetKey key = keyOf(page);
    Profile settings = paperOf(page).copy("");
    QString title = QString("%1 page %2").arg(file->fileName()).arg(page);
    std::shared_ptr<std::atomic<bool>> stop = m_stopAsked = std::make_shared<std::atomic<bool>>(false);
    setBusy(true);
    say(QString("Sending page %1 to the printer…").arg(page));
    startSending();
    later<Sent>(
        [file, key, title, count, settings, printerName, stop] {
            Sent sent;
            try {
                if (!stop->load())
                    Printer::print(*file->draw(key)->dots, title, count, settings, printerName, key.back ? key.size.backShift : Shift{},
                        &sent.copies, stop.get());
            } catch (const PrintProblem &problem) {
                sent.problem = problem.message();
            }
            return sent;
        },
        [this, page, count, printerName](Sent sent) {
            // Without a problem, only Stop keeps copies from being sent.
            bool stopped = sent.problem.isEmpty() && sent.copies < count;
            if (sent.problem.isEmpty() && !stopped) pageSent(page);
            else m_plan.setCopiesSent(page, m_plan.copiesSent(page) + sent.copies);
            if (sent.copies > 0) m_printing = !m_plan.isFinished();
            if (stopped) m_printing = false;
            if (!sent.problem.isEmpty()) complain(stoppedAt(page, sent, count));
            else if (stopped) say(sent.copies == 0 ? stoppedBefore(page)
                                                   : stoppedOnRequest({}, copiesOf(QString("page %1").arg(page), sent.copies, count), sent.copies == 1));
            else say(count == 1 ? QString("Page %1 was sent to the printer.").arg(page)
                                : QString("%1 copies of page %2 were sent to the printer.").arg(count).arg(page));
            m_stopAsked.reset();
            setBusy(false);
            showPages();
            endSending(printerName, !sent.problem.isEmpty());
        },
        [this, printerName](const QString &problem) {
            m_stopAsked.reset();
            setBusy(false);
            complain(problem);
            endSending(printerName, true);
        });
}

void MainWindow::printPages(QList<int> pages)
{
    std::shared_ptr<OpenFile> file = m_file;
    const FoundPrinter *printer = chosenPrinter();
    if (m_busy || pages.isEmpty() || !file || !printer || reopenIfChanged(file)) return;
    int count = copies();
    QString printerName = printer->name;
    // Every page of a run prints with the same settings.
    Profile settings = paperOf(pages.first()).copy("");
    bool photo = isPhoto();
    QList<SheetKey> keys;
    for (int page : pages) keys << keyOf(page);
    // The first page may have had some of its copies sent already.
    int firstCount = m_plan.copiesLeft(pages.first());
    std::shared_ptr<std::atomic<bool>> stop = m_stopAsked = std::make_shared<std::atomic<bool>>(false);
    setBusy(true);

    struct Result {
        /// How many pages were sent whole, and what the page after them came to when sending stopped there.
        int sent = 0;
        Sent stopped;
    };
    auto send = [this, file, pages, keys, count, firstCount, settings, printerName, photo, stop] {
        QPointer<MainWindow> window(this);
        startSending();
        later<Result>(
            [window, file, pages, keys, count, firstCount, settings, printerName, photo, stop] {
                Result result;
                for (int i = 0; i < pages.size(); i++) {
                    if (stop->load()) return result;
                    int page = pages[i];
                    QMetaObject::invokeMethod(window, [window, photo, page, stop] {
                        if (stop->load()) return;  // the window says Stopping by now
                        window->say(photo ? QString("Sending the photo to the printer…")
                                          : QString("Sending page %1 to the printer…").arg(page));
                    }, Qt::QueuedConnection);
                    Sent sent;
                    int wanted = i == 0 ? firstCount : count;
                    try {
                        QString title = photo ? file->fileName() : QString("%1 page %2").arg(file->fileName()).arg(page);
                        Printer::print(*file->draw(keys[i])->dots, title, wanted, settings, printerName, {}, &sent.copies, stop.get());
                    } catch (const PrintProblem &problem) {
                        sent.problem = problem.message();
                        result.stopped = sent;
                        return result;
                    }
                    // Without a problem, only Stop keeps copies from being sent.
                    if (sent.copies < wanted) {
                        result.stopped = sent;
                        return result;
                    }
                    result.sent++;
                    QMetaObject::invokeMethod(window, [window, page] { window->pageSent(page); }, Qt::QueuedConnection);
                    file->keepOnly({keys[i]});
                }
                return result;
            },
            [this, pages, count, firstCount, photo, printerName](Result result) {
                // Each page sent whole is marked already.
                const Sent &stopped = result.stopped;
                bool problem = !stopped.problem.isEmpty();
                // Without a problem, only Stop keeps pages from being sent.
                bool onRequest = !problem && result.sent < pages.size();
                if (problem || onRequest) m_plan.setCopiesSent(pages[result.sent], m_plan.copiesSent(pages[result.sent]) + stopped.copies);
                if (result.sent > 0 || stopped.copies > 0) m_printing = !m_plan.isFinished();
                if (onRequest) m_printing = false;
                m_stopAsked.reset();
                setBusy(false);
                endSending(printerName, problem);
                if (onRequest) {
                    int wanted = result.sent == 0 ? firstCount : count;
                    if (result.sent == 0 && stopped.copies == 0) {
                        say(stoppedBefore(pages[0]));
                    } else if (photo) {
                        say(stoppedOnRequest({}, copiesOf("the photo", stopped.copies, wanted), stopped.copies == 1));
                    } else {
                        QString whole = result.sent == 0   ? QString()
                                        : result.sent == 1 ? QString("Page %1").arg(pages[0])
                                                           : QString("Pages up to page %1").arg(pages[result.sent - 1]);
                        QString some = copiesOf(QString("page %1").arg(pages[result.sent]), stopped.copies, wanted);
                        say(stoppedOnRequest(whole, some, some.isEmpty() ? result.sent == 1 : stopped.copies == 1));
                    }
                    showPages();
                    return;
                }
                if (problem) {
                    if (result.sent == 0 || stopped.copies > 0) {
                        complain(photo && stopped.copies > 0
                                ? QString("%1 of %2 copies of the photo %3 sent to the printer, then printing stopped. %4")
                                      .arg(stopped.copies).arg(firstCount).arg(stopped.copies == 1 ? "was" : "were", stopped.problem)
                                : stoppedAt(pages[result.sent], stopped, result.sent == 0 ? firstCount : count));
                        showPages();
                        return;
                    }
                    QString done = result.sent == 1 ? QString("Page %1 was sent").arg(pages[0])
                                                    : QString("Pages up to page %1 were sent").arg(pages[result.sent - 1]);
                    complain(QString("%1 to the printer, then printing stopped. %2").arg(done, stopped.problem));
                    showPages();
                    return;
                }
                int sent = result.sent;
                if (pages.size() == 1 && firstCount == 1 && photo) say("The photo was sent to the printer.");
                else if (pages.size() == 1 && photo) say(QString("%1 copies of the photo were sent to the printer.").arg(firstCount));
                else if (pages.size() == 1 && firstCount == 1) say(QString("Page %1 was sent to the printer.").arg(pages[0]));
                else if (pages.size() == 1) say(QString("%1 copies of page %2 were sent to the printer.").arg(firstCount).arg(pages[0]));
                else if (count == 1) say(QString("%1 pages were sent to the printer.").arg(sent));
                else say(QString("%1 pages, %2 copies of each, were sent to the printer.").arg(sent).arg(count));
                showPages();
            },
            [this, printerName](const QString &problem) {
                m_stopAsked.reset();
                setBusy(false);
                complain(problem);
                endSending(printerName, true);
            });
    };

    if (pages.size() == 1) {
        send();
        return;
    }
    QPointer<MainWindow> window(this);
    later<QList<int>>(
        [window, file, pages, keys, stop] {
            QList<int> cut;
            for (int i = 0; i < pages.size() && !stop->load(); i++) {
                int page = pages[i];
                QMetaObject::invokeMethod(window, [window, page, stop] {
                    if (!stop->load()) window->say(QString("Checking page %1…").arg(page));
                }, Qt::QueuedConnection);
                if (file->look(keys[i]).cutOff) cut << page;
            }
            return cut;
        },
        [this, send, stop, pages](QList<int> cut) {
            bool stopped = stop->load();
            if (stopped || !acceptCutOffs(cut)) {
                if (stopped) m_printing = false;
                say(stopped ? stoppedBefore(pages.first()) : QString("Nothing was printed."));
                m_stopAsked.reset();
                setBusy(false);
                return;
            }
            send();
        },
        [this](const QString &problem) {
            m_stopAsked.reset();
            setBusy(false);
            complain(problem);
        });
}

bool MainWindow::acceptCutOffs(const QList<int> &cut)
{
    if (cut.isEmpty()) return true;
    QMessageBox ask(QMessageBox::Warning, "Artwork will be cut off",
        QString("Some artwork on %1 is outside the area the printer can reach, and will be cut off.").arg(Advice::pageSpan(cut)),
        QMessageBox::Cancel, this);
    QPushButton *anyway = ask.addButton("Print anyway", QMessageBox::AcceptRole);
    ask.setDefaultButton(QMessageBox::Cancel);
    ask.exec();
    return ask.clickedButton() == anyway;
}

bool MainWindow::reopenIfChanged(const std::shared_ptr<OpenFile> &file)
{
    if (!file->hasChanged()) return false;
    QString name = file->fileName();
    openAt(file->filePath(), m_page, [this, name] {
        tell(Message::Note, QString("%1 has changed, so nothing was printed. The preview now shows the new version.").arg(name));
    }, true);
    return true;
}

void MainWindow::stopPrinting()
{
    // While pages are checked or sent, the work ends before the next page goes to the printer, and then says how far it got.
    if (m_stopAsked) {
        m_stopAsked->store(true);
        say("Stopping…");
        refresh();
        return;
    }
    m_printing = false;
    say("");
    refresh();
}

QList<Advice::Unlisted> MainWindow::unlistedOf(const Profile &settings) const
{
    const FoundPrinter *printer = chosenPrinter();
    if (!printer || !printer->unlisted) return {};
    return Advice::chosenUnlisted(settings, *printer->unlisted);
}

void MainWindow::lineUp()
{
    const FoundPrinter *printer = chosenPrinter();
    if (m_busy || m_printing || !printer) return;
    QString printerName = printer->name;
    AlignmentDialog dialog(m_saved.backOffsets, m_saved.backTolerance, printer->unlisted.value_or(QSet<QString>()), this);
    connect(&dialog, &AlignmentDialog::printChosen, this, [this, &dialog, printerName](bool back, AlignmentDialog::Sheets which, int count) {
        QPointer<AlignmentDialog> open(&dialog);
        Profile settings = dialog.settings().copy("");
        // The backs go the same way as every back, moved by the numbers to use.
        SheetSize size = settings.sheet();
        BackOffset offset = dialog.offset();
        size.backShift = offset.shift();
        bool check = which == AlignmentDialog::Sheets::Check;
        later<bool>(
            [settings, printerName, back, check, count, size, offset] {
                if (back) {
                    Printer::print(*Sheet::place(Alignment::back(size, offset), size, true, false).dots, "Test page, back", count, settings,
                        printerName, size.backShift);
                    return true;
                }
                // Each front says which sheet it is, to go with its row in the table.
                for (int sheet = 1; sheet <= count; sheet++) {
                    QString name = check ? QString("Check sheet") : QString("Sheet %1").arg(sheet);
                    Printer::print(*Sheet::place(Alignment::front(size, name), size, false, false).dots, "Test page, " + name.toLower(), 1,
                        settings, printerName);
                }
                return true;
            },
            [open, back](bool) {
                if (open) open->sent(back);
            },
            [open](const QString &problem) {
                if (open) open->failed(problem);
            });
    });
    if (dialog.exec() != QDialog::Accepted) return;
    if (dialog.tolerance() != m_saved.backTolerance) {
        m_saved.backTolerance = dialog.tolerance();
        save();
    }
    if (dialog.offsets() == m_saved.backOffsets) return;
    m_saved.backOffsets = dialog.offsets();
    m_plan.reprintFronts();
    startOverIfFinished();
    savePlan();
    save();
    checkShrinking();
    refresh();
    showEverything();
}

void MainWindow::showAbout()
{
    const FoundPrinter *printer = chosenPrinter();
    QString driver = !printer ? QString("no ET-8550 found")
        : printer->version.isEmpty() ? QString("version unknown") : "version " + printer->version;
    QMessageBox about(this);
    about.setWindowTitle("About Papercraft Print ET-8550");
    about.setTextFormat(Qt::PlainText);
    if (QIcon icon = QApplication::windowIcon(); !icon.isNull()) about.setIconPixmap(icon.pixmap(QSize(64, 64), about.devicePixelRatioF()));
    about.setText("Papercraft Print ET-8550");
    about.setInformativeText(QString("Version %1\nEpson's driver: %2\n\n"
                                     "Papercraft Print ET-8550 is an independent project. It is not affiliated with, endorsed by, or supported "
                                     "by Epson. EPSON is a registered trademark of Seiko Epson Corporation.\n\nMIT license")
                                 .arg(APP_VERSION, driver));
    about.setStandardButtons(QMessageBox::Close);
    about.exec();
}

// ---- Printers

const FoundPrinter *MainWindow::chosenPrinter() const
{
    if (!m_search || m_search->printers.isEmpty()) return nullptr;
    bool started = m_printing && !m_printingOn.isEmpty();
    for (const FoundPrinter &printer : m_search->printers)
        if (printer.name == (started ? m_printingOn : m_saved.printer)) return &printer;
    if (started) return nullptr;
    return &m_search->printers.first();
}

void MainWindow::lookForPrinters()
{
    int request = ++m_searchRequest;
    struct Look {
        PrinterSearch search;
        QStringList missing;
    };
    later<Look>(
        [] {
            Look look{Printers::find(), {}};
            for (QString program : {"pdftocairo", "heif-dec"})
                if (!Commands::isInstalled(program)) look.missing << program;
            return look;
        },
        [this, request](Look look) {
            if (request != m_searchRequest) return;
            // The same printers and programs as last time leave the window as it is, so a list or a menu that is open
            // stays open.
            if (m_search && *m_search == look.search && m_missingPrograms == look.missing) return;
            m_search = std::move(look.search);
            m_missingPrograms = look.missing;
            // With no printer picked yet, the first printer found counts as picked from here on, so a printer set up
            // later doesn't take its place, however the two sort. The choice is kept with the next thing saved.
            if (m_saved.printer.isEmpty() && !m_search->printers.isEmpty()) m_saved.printer = m_search->printers.first().name;
            QSignalBlocker quiet(m_printer);
            m_printer->clear();
            for (const FoundPrinter &printer : m_search->printers) {
                m_printer->addItem(printer.shown);
                m_printer->setItemData(m_printer->count() - 1, printer.name, Qt::ToolTipRole);
            }
            noteNewDriver();
            refresh();
            if (m_file) showNotice(m_file, pagesOnShow());
        });
}

void MainWindow::noteNewDriver()
{
    const FoundPrinter *printer = chosenPrinter();
    if (!printer || printer->version == Et8550::CheckedVersion) return;
    QString version = versionKey(*printer);
    if (version == m_saved.driverNoted) return;
    m_driverNote = version;
    m_saved.driverNoted = version;
    save();
}

QString MainWindow::versionKey(const FoundPrinter &printer)
{
    return printer.version.isEmpty() ? QString("unknown") : printer.version;
}

void MainWindow::showSetupNote(const FoundPrinter *printer)
{
    QList<Message> lines;
    auto add = [&](Message::Kind kind, const QString &line) { lines.append({kind, line}); };
    const QString looksAgain = "Papercraft Print ET-8550 looks for the printer again each time you come back to "
                               "this window.";

    if (m_search && !m_search->problem.isEmpty()) {
        add(Message::Error, m_search->problem);
    } else if (m_search && m_search->printers.isEmpty()) {
        add(Message::Error,
            m_search->withoutDriver
                ? "An ET-8550 was found, but that ET-8550 isn't set up with Epson's driver, which Papercraft Print "
                  "ET-8550 needs. Install Epson's driver, epson-inkjet-printer-escpr2, and add the ET-8550 again "
                  "with that driver. " + looksAgain
                : "No ET-8550 set up with Epson's driver was found. Install Epson's driver, "
                  "epson-inkjet-printer-escpr2, and add the ET-8550 with that driver. " + looksAgain);
    }

    if (printer) {
        if (!printer->unlisted)
            add(Message::Warning, "Papercraft Print ET-8550 can't read which settings Epson's driver lists for the "
                                  "chosen printer, so the chosen settings aren't checked against the driver.");
        QStringList unlisted = unlistedNames(*printer);
        if (!unlisted.isEmpty())
            add(Message::Note, QString("Papercraft Print ET-8550 can't print with these settings, which Epson's driver "
                                       "for the chosen printer doesn't list: %1.").arg(unlisted.join("; ")));
        if (!m_driverNote.isEmpty() && m_driverNote == versionKey(*printer)) {
            QString which = !printer->version.isEmpty()
                ? QString("The chosen printer's Epson driver is version %1.").arg(printer->version)
                : QString("Epson's driver for the chosen printer doesn't say which version the driver is.");
            add(Message::Warning,
                QString("%1 Papercraft Print ET-8550 was checked with version %2, so margins, borderless edges and "
                        "the sizes 11x14, 11x17 (Tabloid) and 12x12 may print slightly differently.")
                    .arg(which, Et8550::CheckedVersion));
        }
    }

    for (const QString &program : m_missingPrograms)
        add(Message::Error,
            program == "heif-dec"
                ? QString("HEIC photos can't be opened until the package %1 is installed.").arg(Commands::packageOf(program))
                : QString("PDFs can't be opened until the package %1 is installed.").arg(Commands::packageOf(program)));

    m_setupNote->setMessages(lines);
    m_setupNote->setVisible(!m_setupNote->isEmpty());
}

QStringList MainWindow::unlistedNames(const FoundPrinter &printer)
{
    QStringList names;
    if (!printer.unlisted) return names;
    const QSet<QString> &missing = *printer.unlisted;
    for (const Choice &paper : Et8550::papers())
        if (missing.contains("MediaType=" + paper.code)) names << paper.name;
    for (const PaperSize &size : Et8550::sizes()) {
        bool bordered = missing.contains("PageSize=" + size.code);
        bool borderless = missing.contains("PageSize=T" + size.code);
        if (bordered && borderless) names << size.name;
        else if (bordered) names << size.name + ", with borders";
        else if (borderless) names << size.name + ", borderless";
    }
    for (const Choice &source : Et8550::sources())
        if (missing.contains("InputSlot=" + source.code)) names << source.name;
    for (const Choice &ink : Et8550::inks())
        if (missing.contains("Ink=" + ink.code)) names << ink.name;
    return names;
}

// ---- Profiles

void MainWindow::changeSettings(const std::function<void()> &change)
{
    SheetSize before = m_saved.sheetOf(m_saved.current);
    change();
    m_saved.current.repair();
    // The print settings on show are the settings of a set of pages: those pages take the change.
    if (m_file && m_plan.pageCount() > 0 && m_step == Step::Settings) {
        Profile printed = m_plan.printsWith(m_group);
        m_plan.setPaper(m_group, m_saved.current);
        if (!printed.sameSettings(m_plan.printsWith(m_group))) m_plan.reprintFronts(m_group);
        startOverIfFinished();
        savePlan();
    }
    save();
    refresh();
    if (!(m_saved.sheetOf(m_saved.current) == before)) {
        checkShrinking();
        refresh();
        showEverything();
    }
}

void MainWindow::editProfiles()
{
    const FoundPrinter *printer = chosenPrinter();
    QSet<QString> unlisted = printer && printer->unlisted ? *printer->unlisted : QSet<QString>();
    ProfilesDialog dialog(m_saved, m_saved.current, unlisted, this);
    if (dialog.exec() != QDialog::Accepted) return;
    dialog.edits().applyTo(m_saved);
    save();
    refresh();
}

/// The profile list: every profile, and "Custom settings" first while the print settings differ from
/// the profile chosen last.
void MainWindow::fillProfiles()
{
    QSignalBlocker quiet(m_profile);
    bool custom = m_saved.selected < 0 || !m_saved.current.sameSettings(selected());
    QList<std::pair<QString, int>> rows;
    if (custom) rows.append({"Custom settings", -1});
    for (int i = 0; i < int(m_saved.profiles.size()); i++) rows.append({m_saved.profiles[size_t(i)].name, i});
    // The list is filled anew only when its rows differ, so a list that is open stays as it is.
    bool same = m_profile->count() == rows.size();
    for (int i = 0; same && i < rows.size(); i++)
        same = m_profile->itemText(i) == rows[i].first && m_profile->itemData(i).toInt() == rows[i].second;
    if (!same) {
        m_profile->clear();
        for (const auto &[name, index] : rows) m_profile->addItem(name, index);
        // A name too long for the closed list shows in full in the open list and when pointed at.
        m_profile->view()->setMinimumWidth(m_profile->view()->sizeHintForColumn(0) + 2 * m_profile->view()->frameWidth() + 8);
    }
    m_profile->setCurrentIndex(custom ? 0 : m_saved.selected);
    m_profile->setToolTip(m_profile->currentText());
}

void MainWindow::save()
{
    try {
        m_saved.save();
    } catch (const PrintProblem &problem) {
        complain(problem.message());
    }
}

// ---- Keeping the window up to date

void MainWindow::setBusy(bool busy)
{
    m_busy = busy;
    refresh();
}

bool MainWindow::isPhoto() const { return dynamic_cast<PhotoFile *>(m_file.get()) != nullptr; }

void MainWindow::refresh()
{
    bool ready = m_file && !m_busy;
    m_fileName->setFullText(m_file ? m_file->fileName() : QString());
    m_fileName->setToolTip(m_file ? m_file->filePath() : QString());
    m_stack->setCurrentIndex(int(m_step));

    // The trail: every step once a file is open, but none while pages print or are being sent.
    bool free = ready && !m_printing;
    m_trail->show(int(m_step), {free || !m_file, free, free, free}, {false, m_file && skipsLayout(), false, false});
    m_open->setEnabled(!m_busy);

    // Along the bottom.
    m_back->setVisible(m_step != Step::File);
    m_back->setEnabled(free);
    // On Print, once every page is printed, the button to go on is for the next file.
    bool finished = m_step == Step::Print && m_file && m_plan.isFinished();
    m_forward->setVisible(m_step != Step::Print || finished);
    // With files on the waiting list, the next file is the first of them.
    bool next = finished && !m_waiting.isEmpty();
    m_forward->setText(next ? "Print the next file" : finished ? "Print another file" : "Next");
    m_forward->setToolTip(next ? QFileInfo(m_waiting.first()).fileName() : QString());
    m_waitingBox->setEnabled(!m_busy);
    m_waitingNote->setVisible(!m_waiting.isEmpty() && m_step != Step::File);
    // Like the trail: another file opens once pages are no longer printing or being sent.
    m_waitingNote->setEnabled(free);
    if (!m_waiting.isEmpty()) m_waitingNote->setText(QString("Waiting list: %1").arg(waitingCount(m_waiting.size())));
    m_forward->setEnabled(ready);
    m_forward->setDefault(finished);
    // Stop ends printing between steps, and stops pages that are being checked or sent: once asked, it has done its work.
    m_stop->setVisible(m_step == Step::Print && (m_printing || m_stopAsked));
    m_stop->setEnabled(m_stopAsked ? !m_stopAsked->load() : !m_busy);
    // Once every page is printed, the other way on is to close the app: nothing is left to keep.
    m_quit->setVisible(finished);
    m_quit->setEnabled(!m_busy);

    const FoundPrinter *printer = chosenPrinter();
    bool anyPrinter = m_search && !m_search->printers.isEmpty();
    m_printer->setVisible(anyPrinter);
    m_printerLabel->setVisible(anyPrinter);
    if (anyPrinter) m_printer->setCurrentIndex(printer ? int(printer - m_search->printers.constData()) : -1);
    showSetupNote(printer);
    // Between a front and its back, the amount to move the back by has to stay as it was.
    m_lineUp->setEnabled(!m_busy && !m_printing && printer);
    m_lineUp->setToolTip(m_busy || m_printing ? "You can do this when no print is under way."
            : printer                         ? QString()
                                              : "The app needs an ET-8550 to print test sheets on.");

    if (m_step == Step::Layout && m_file) m_layout->show(m_plan, !ready);
    if (m_step == Step::Settings && m_file) refreshSettingsStep();
    if (m_step == Step::Print && m_file) refreshPrintStep();
}

void MainWindow::refreshSettingsStep()
{
    const Profile &current = m_saved.current;
    int groups = m_plan.groupCount();
    if (m_group < 0 || m_group >= groups) m_group = 0;
    QList<int> pages = m_plan.pagesOn(m_group);
    if (!pages.contains(m_page)) m_page = pages.value(0, 1);
    if (groups <= 1) m_settingsHeading->setText("Print settings");
    else m_settingsHeading->setText(QString("Print settings for %1 · %2 of %3").arg(Advice::pageSpan(pages)).arg(m_group + 1).arg(groups));

    // The sheet of paper on show: both sides of a sheet printed on both sides.
    int sheet = m_plan.sheetOf(m_page);
    PrintPlan::SheetOfPaper shown = sheet >= 0 ? m_plan.sheets()[sheet] : PrintPlan::SheetOfPaper{m_page, 0};
    m_first->setCaption(captionOf(shown.front), true);
    m_second->setVisible(shown.twoSided());
    if (shown.twoSided()) m_second->setCaption(captionOf(shown.back), true);
    QList<int> sheets = sheetsOnShow();
    int at = int(sheets.indexOf(sheet));
    int total = m_file->pageCount();
    m_position->setText(shown.twoSided() ? QString("Pages %1 and %2 of %3").arg(shown.front).arg(shown.back).arg(total)
                                         : QString("Page %1 of %2").arg(shown.front).arg(total));
    m_steps->setVisible(sheets.size() > 1);
    m_previous->setEnabled(!m_busy && at > 0);
    m_next->setEnabled(!m_busy && at >= 0 && at + 1 < sheets.size());

    fillProfiles();
    {
        QSignalBlocker quiet(m_whole);
        m_whole->setChecked(m_trim.whole);
    }
    m_settings->setRowVisible(m_whole, isPhoto());
    {
        bool available = m_shrinking && m_shrinking->needed;
        QSignalBlocker quiet(m_shrink);
        // While the check runs, shrinking stays as it was, but can't be changed.
        m_shrink->setChecked(m_shrinkOn && (available || !m_shrinking));
        m_settings->setRowVisible(m_shrink, !isPhoto());
        m_shrink->setEnabled(!m_busy && available);
        if (available)
            m_shrink->setToolTip("Every page of the PDF prints smaller by the same amount, just enough for the artwork of every "
                                 "page to fit the chosen paper, so the pages stay in scale with each other. Shrinking is off for "
                                 "each file you open.");
        else if (m_shrinking)
            m_shrink->setToolTip("Every page prints whole at exact size on the chosen paper, so no page needs shrinking.");
        else
            m_shrink->setToolTip({});
    }
    for (QWidget *control : std::initializer_list<QWidget *>{m_whole, m_profile, m_editProfiles}) control->setEnabled(!m_busy);
    bool bothSides = m_plan.hasTwoSided(m_group);
    m_settings->display(current);
    m_settings->setBothSides(bothSides);
    m_settings->setLocked(m_busy);
    const FoundPrinter *printer = chosenPrinter();
    // Lists that couldn't be read turn nothing off.
    m_settings->setUnlisted(printer && printer->unlisted ? *printer->unlisted : QSet<QString>());
    QList<Advice::Unlisted> unlisted = unlistedOf(m_plan.printsWith(m_group));
    if (unlisted.isEmpty()) m_settingsProblem->clear();
    else m_settingsProblem->setMessage(Message::Error, Advice::unlistedChosen(unlisted));
    m_settingsProblem->setVisible(!m_settingsProblem->isEmpty());
    m_otherSettings->setVisible(sheets.size() > 1);
    m_otherSettings->setEnabled(!m_busy);
}

void MainWindow::refreshPrintStep()
{
    bool ready = m_file && !m_busy;
    QList<PrintPlan::Run> runs = m_plan.runs();
    QList<PrintPlan::Step> steps = m_plan.steps();
    std::optional<int> current = m_plan.currentRun();

    // The journey, and how many steps it takes.
    QList<JourneyView::Run> shown;
    int changes = 0;
    for (int i = 0; i < runs.size(); i++) {
        auto [heading, instruction] = describeRun(i);
        shown.append({heading, runLabel(runs[i]), current == i, m_plan.toDo(runs[i]).isEmpty(), choicesOf(runs[i])});
        if (i > 0 && otherPaper(m_plan.paper(steps[runs[i - 1].first].paper), m_plan.paper(steps[runs[i].first].paper))) changes++;
    }
    // Skipping or printing again the only page there is would be Print again by another name.
    m_journey->show(shown, !ready, m_plan.pages().size() > 1);
    QString summary = runs.size() == 1 ? QString("Printing takes 1 step") : QString("Printing takes %1 steps").arg(runs.size());
    if (changes) summary += QString(", with %1 %2 of paper").arg(changes).arg(changes == 1 ? "change" : "changes");
    m_printSummary->setText(summary + ".");

    // How far printing has got.
    QList<int> printing = m_plan.pages();
    int sent = int(std::count_if(printing.begin(), printing.end(), [&](int page) { return m_plan.state(page) == PrintPlan::State::Done; }));
    int skipped = int(std::count_if(printing.begin(), printing.end(), [&](int page) { return m_plan.state(page) == PrintPlan::State::Skipped; }));
    QString progress = QString("%1 of %2 %3 sent to the printer").arg(sent).arg(printing.size()).arg(printing.size() == 1 ? "page" : "pages");
    if (skipped) progress += QString(", %1 skipped").arg(skipped);
    m_progress->setText(progress + ".");
    m_progress->setVisible(sent > 0 || skipped > 0);

    // The printer and the copies stay as they are while printing is under way, so the backs match the fronts.
    m_printer->setEnabled(!m_busy && !m_printing);
    m_copies->setEnabled(!m_busy && !m_printing);

    // Start printing is off while some pages' settings aren't listed by the chosen printer's driver.
    QList<Message> problems;
    int groups = m_plan.groupCount();
    for (int group = 0; group < groups; group++) {
        QList<Advice::Unlisted> unlisted = unlistedOf(m_plan.printsWith(group));
        if (!unlisted.isEmpty())
            problems.append({Message::Error, Advice::unlistedBeforePrinting(unlisted, groups > 1 ? m_plan.pagesOn(group) : QList<int>())});
    }
    if (m_printing && !m_printingOn.isEmpty() && m_search && !m_search->printers.isEmpty() && !chosenPrinter())
        problems.append({Message::Error, QString("Printing started on %1, and the app can't find that printer now. The app looks for the "
                                                 "printer again each time you come back to this window. To use another printer, click Stop.")
                                             .arg(m_printingOnShown)});
    m_printProblem->setMessages(problems);
    m_printProblem->setVisible(!problems.isEmpty());
    const FoundPrinter *printer = chosenPrinter();
    // With shrinking on, nothing prints until the percentage for the paper is known.
    bool sizeKnown = !(m_shrinkOn && !m_shrinking && !isPhoto());
    m_print->setEnabled(ready && printer && problems.isEmpty() && sizeKnown);

    QFont line = m_instruction->font();
    line.setBold(!current);
    line.setPointSizeF(font().pointSizeF() * (current ? 1.15 : 1.4));
    m_instruction->setFont(line);
    m_doneIcon->setVisible(!current);
    // The big button prints; once every page is printed, going on to the next file is the main button.
    m_print->setDefault(bool(current));
    if (!current) {
        bool anySkipped = skipped > 0;
        m_loadBox->setTitle(QString());
        m_instruction->setText(anySkipped ? QString("Every page was sent to the printer or skipped.")
                                          : QString("Every page was sent to the printer."));
        m_print->setText("Print again");
        m_printPreview->hide();
        m_loadBox->fit();
        if (m_print->hasFocus()) m_forward->setFocus();
        return;
    }
    auto [heading, instruction] = describeRun(*current);
    m_loadBox->setTitle(heading);
    m_instruction->setText(instruction);
    QList<PrintPlan::Step> next = m_plan.toDo(runs[*current]);
    m_printPreview->show();
    m_printPreview->setCaption(captionOf(next.first().page), true);
    // One page at a time, the copies still to send; for several pages, the copies of each.
    bool one = next.size() == 1 || next.first().twoSided;
    int copiesEach = one ? m_plan.copiesLeft(next.first().page) : copies();
    QString text;
    if (sent == 0 && m_plan.copiesSent(next.first().page) == 0) {
        text = "Start printing";
    } else if (next.first().twoSided) {
        const PrintPlan::Step &step = next.first();
        QString side = step.back ? "back" : "front";
        text = copiesEach == 1 ? QString("Print page %1 on the %2").arg(step.page).arg(side)
                               : QString("Print %1 copies of page %2 on the %3").arg(copiesEach).arg(step.page).arg(side);
    } else {
        int count = int(next.size()), only = next.first().page;
        if (count == 1 && copiesEach == 1 && isPhoto()) text = "Print the photo";
        else if (count == 1 && isPhoto()) text = QString("Print %1 copies of the photo").arg(copiesEach);
        else if (count == 1 && copiesEach == 1) text = QString("Print page %1").arg(only);
        else if (count == 1) text = QString("Print %1 copies of page %2").arg(copiesEach).arg(only);
        else if (copiesEach == 1) text = count == m_plan.pageCount() ? QString("Print all %1 pages").arg(count) : QString("Print %1 pages").arg(count);
        else text = QString("Print %1 pages, %2 copies of each").arg(count).arg(copiesEach);
    }
    m_print->setText(text);
    m_loadBox->fit();
}

void MainWindow::say(const QString &text) { tell(Message::Plain, text); }

void MainWindow::tell(Message::Kind kind, const QString &text) { m_status->setMessage(kind, text); }
