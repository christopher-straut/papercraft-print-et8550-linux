#include "alignmentdialog.h"

#include <QDialogButtonBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QPainter>
#include <QRegularExpressionValidator>
#include <QVBoxLayout>
#include <cmath>

namespace {

constexpr int UsualSheets = 3;
constexpr int MostSheets = 5;

QLabel *wrapped(const QString &words = {})
{
    auto *label = new QLabel(words);
    label->setWordWrap(true);
    return label;
}

QLabel *bold(const QString &words)
{
    auto *label = new QLabel(words);
    QFont font = label->font();
    font.setBold(true);
    label->setFont(font);
    return label;
}

QVBoxLayout *column()
{
    auto *layout = new QVBoxLayout;
    layout->setSpacing(10);
    return layout;
}

/// Buttons side by side at the left, each as wide as its words.
void addRow(QVBoxLayout *layout, std::initializer_list<QWidget *> widgets)
{
    auto *row = new QHBoxLayout;
    row->setSpacing(10);
    for (QWidget *widget : widgets) row->addWidget(widget);
    row->addStretch();
    layout->addLayout(row);
}

/// Every paper the printer's driver lists, once each: how fine it prints makes no difference here, so each paper
/// goes with high quality, or with the first quality listed.
void addPapers(QComboBox *box, const QSet<QString> &unlisted)
{
    for (const Choice &paper : Et8550::papers()) {
        if (unlisted.contains("MediaType=" + paper.code)) continue;
        QString name = Et8550::isThick(paper.code) ? paper.name : paper.name.section(", ", 0, 0);
        int row = box->findText(name);
        if (row < 0) box->addItem(name, paper.code);
        else if (paper.name.endsWith(", high")) box->setItemData(row, paper.code);
    }
}

/// Three lines of set A as they look against a light: the middle one straight, and the others broken in the middle.
class Example : public QWidget {
public:
    Example()
    {
        setFixedSize(3 * Apart, 66);
        setAccessibleName("Three upright lines: +0.5 and +0.7 are broken in the middle, and +0.6 is straight.");
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(Qt::white);
        painter.drawRoundedRect(rect(), 4, 4);
        const char *numbers[] = {"+0.5", "+0.6", "+0.7"};
        for (int i = 0; i < 3; i++) {
            int x = Apart / 2 + i * Apart;
            painter.setPen(Qt::black);
            QFont small = font();
            small.setBold(i == 1);
            painter.setFont(small);
            painter.drawText(QRect(x - Apart / 2, 4, Apart, 18), Qt::AlignCenter, numbers[i]);
            // The front has the upper half, and the back has the lower half.
            painter.fillRect(x - 1, 25, 3, 17, Qt::black);
            painter.fillRect(x - 1 + (1 - i) * 4, 42, 3, 17, Qt::black);
        }
    }

private:
    static constexpr int Apart = 46;
};

/// A number as typed, in tenths of a millimeter: nothing when it isn't one from the gauges.
std::optional<int> typed(QString text)
{
    bool number = false;
    double mm = text.trimmed().replace(',', '.').toDouble(&number);
    int tenths = int(std::lround(mm * 10));
    if (!number || std::abs(tenths) > BackOffset::Most) return std::nullopt;
    return tenths;
}

} // namespace

AlignmentDialog::AlignmentDialog(const QMap<QString, BackOffset> &offsets, int tolerance, const QSet<QString> &unlisted, QWidget *parent)
    : QDialog(parent), m_offsets(offsets), m_before(offsets), m_unlisted(unlisted), m_type(new QComboBox), m_size(new QComboBox),
      m_problem(new Messages(Qt::AlignLeft)), m_sheets(new QSpinBox), m_load(wrapped()), m_fronts(new QPushButton),
      m_turn(wrapped()), m_check(wrapped()), m_backs(new QPushButton), m_table(new QGridLayout), m_tolerance(new QDoubleSpinBox), m_useA(new QDoubleSpinBox),
      m_useB(new QDoubleSpinBox), m_findings(new Messages(Qt::AlignLeft)), m_checkFront(new QPushButton("Print the front")),
      m_checkBack(new QPushButton("Print the back")), m_status(new Messages(Qt::AlignLeft))
{
    setWindowTitle("Line up fronts and backs");
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(16, 16, 16, 16);
    outer->setSpacing(14);
    outer->addWidget(wrapped("Every printer has small mechanical errors, so on a two-sided print the back may not line up exactly with the "
                             "front. To correct for them, use this page to print a few test sheets and tell the app what you see on them. "
                             "The app will then work out how far off the back is, and move it by that much on every two-sided print so that "
                             "both sides line up as closely as possible."));
    auto *columns = new QHBoxLayout;
    columns->setSpacing(32);
    outer->addLayout(columns, 1);

    // At the left, printing.
    auto *left = column();
    columns->addLayout(left, 1);
    addPapers(m_type, unlisted);
    for (const PaperSize &size : Et8550::sizes())
        if (!unlisted.contains("PageSize=" + size.code)) m_size->addItem(size.name, size.code);
    m_size->setCurrentIndex(std::max(0, m_size->findData("Letter")));
    auto *paper = new QGridLayout;
    paper->setHorizontalSpacing(10);
    paper->setVerticalSpacing(6);
    paper->setColumnStretch(2, 1);
    for (auto [row, name, box] : {std::tuple(0, "Paper type", m_type), std::tuple(1, "Paper size", m_size)}) {
        auto *label = new QLabel(name);
        label->setBuddy(box);
        paper->addWidget(label, row, 0);
        paper->addWidget(box, row, 1);
        connect(box, &QComboBox::activated, this, &AlignmentDialog::choosePaper);
    }
    left->addLayout(paper);
    left->addWidget(m_problem);
    left->addSpacing(6);
    left->addWidget(bold("1. Print the fronts"));
    left->addWidget(wrapped("Three sheets are best, so that the app can compare them."));
    left->addWidget(m_load);
    m_sheets->setRange(1, MostSheets);
    m_sheets->setValue(UsualSheets);
    auto *sheetsName = new QLabel("Sheets of paper");
    sheetsName->setBuddy(m_sheets);
    addRow(left, {m_fronts, sheetsName, m_sheets});
    left->addSpacing(6);
    left->addWidget(bold("2. Print the backs"));
    left->addWidget(m_turn);
    addRow(left, {m_backs});
    left->addSpacing(6);
    left->addWidget(bold("3. Look at each sheet"));
    left->addWidget(wrapped("Hold the sheet up to a window or a lamp, with the front facing you, so that the lines on the back show "
                            "through. There are two sets of short lines, and every line has a number:"));
    left->addWidget(wrapped("<b>Set A</b> is the upright lines near the top. Use set A to find how far the back is off to one side."));
    left->addWidget(wrapped("<b>Set B</b> is the flat lines below set A. Use set B to find how far the back is too high or too low."));
    left->addWidget(wrapped("In each set, most of the lines are broken in the middle. Find the one line that is straight from end to end."));
    auto *example = new QHBoxLayout;
    example->setSpacing(14);
    example->addWidget(new Example);
    example->addWidget(wrapped("In this example, the straight line is +0.6. If two lines look equally straight, choose either one."), 1);
    left->addLayout(example);
    left->addStretch();

    // At the right, what the person found on the sheets, and what the app makes of it.
    auto *right = column();
    columns->addLayout(right, 1);
    right->addWidget(bold("4. Type in the numbers"));
    right->addWidget(wrapped("For each sheet, type the number of the straight line in set A and the number of the straight line in set B."));
    m_table->setHorizontalSpacing(12);
    m_table->setVerticalSpacing(6);
    m_table->addWidget(bold("Set A:\nside to side"), 0, 1);
    m_table->addWidget(bold("Set B:\nup and down"), 0, 2);
    m_table->setColumnStretch(3, 1);
    for (int i = 0; i < MostSheets; i++) {
        auto *name = new QLabel(QString("Sheet %1").arg(i + 1));
        m_names << name;
        m_table->addWidget(name, i + 1, 0);
        for (QList<QLineEdit *> *boxes : {&m_readA, &m_readB}) {
            auto *box = new QLineEdit;
            box->setValidator(new QRegularExpressionValidator(QRegularExpression(R"([+-]?[0-2]?([.,]\d?)?)"), box));
            box->setAccessibleName(QString("Sheet %1, %2").arg(i + 1).arg(boxes == &m_readA ? "A" : "B"));
            box->setFixedWidth(90);
            *boxes << box;
            m_table->addWidget(box, i + 1, boxes == &m_readA ? 1 : 2);
            connect(box, &QLineEdit::textChanged, this, &AlignmentDialog::study);
        }
    }
    auto *toleranceName = new QLabel("How close is close enough?");
    toleranceName->setBuddy(m_tolerance);
    m_tolerance->setDecimals(1);
    m_tolerance->setSingleStep(0.1);
    m_tolerance->setRange(Alignment::LeastTolerance / 10.0, Alignment::MostTolerance / 10.0);
    m_tolerance->setValue(tolerance / 10.0);
    m_tolerance->setSuffix(" mm");
    m_tolerance->setToolTip("How far off the back can be before it bothers you. 0.2 mm is about the thickness of two sheets of paper.");
    m_table->addWidget(toleranceName, MostSheets + 1, 0);
    m_table->addWidget(m_tolerance, MostSheets + 1, 1);
    connect(m_tolerance, &QDoubleSpinBox::valueChanged, this, &AlignmentDialog::study);
    m_table->addWidget(bold("The app will move the back by"), MostSheets + 2, 0);
    for (QDoubleSpinBox *box : {m_useA, m_useB}) {
        box->setDecimals(1);
        box->setSingleStep(0.1);
        box->setRange(-BackOffset::Most / 10.0, BackOffset::Most / 10.0);
        box->setSuffix(" mm");
        box->setToolTip("The app works this out from the numbers you type above. You can change it if you want to.");
        m_table->addWidget(box, MostSheets + 2, box == m_useA ? 1 : 2);
        connect(box, &QDoubleSpinBox::valueChanged, this, &AlignmentDialog::keepOffset);
    }
    right->addLayout(m_table);
    right->addWidget(m_findings);
    right->addSpacing(6);
    right->addWidget(bold("5. Check the result"));
    right->addWidget(m_check);
    addRow(right, {m_checkFront, m_checkBack});
    right->addStretch();

    outer->addWidget(m_status);
    auto *buttons = new QDialogButtonBox;
    m_save = buttons->addButton("Save", QDialogButtonBox::AcceptRole);
    buttons->addButton("Cancel", QDialogButtonBox::RejectRole);
    outer->addWidget(buttons);
    // Enter in a number saves, and never prints.
    m_save->setDefault(true);

    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_fronts, &QPushButton::clicked, this, [this] { send(false, Sheets::Test); });
    connect(m_backs, &QPushButton::clicked, this, [this] { send(true, Sheets::Test); });
    connect(m_checkFront, &QPushButton::clicked, this, [this] { send(false, Sheets::Check); });
    connect(m_checkBack, &QPushButton::clicked, this, [this] { send(true, Sheets::Check); });
    connect(m_sheets, &QSpinBox::valueChanged, this, [this] {
        fitTable();
        study();
        refresh();
    });
    fitTable();
    choosePaper();
    // Wide enough that the instructions are a few lines each, and as tall as they need at that width.
    int width = std::max(980, sizeHint().width());
    setMinimumWidth(width);
    resize(width, std::max(outer->totalHeightForWidth(width), minimumSizeHint().height()));
}

void AlignmentDialog::choosePaper()
{
    // Black lines clear of the edges, from where sheets to print on both sides go.
    Profile settings;
    settings.paper = m_type->currentData().toString();
    settings.size = m_size->currentData().toString();
    settings.borderless = false;
    settings.source = Et8550::RearFeed;
    settings.ink = m_unlisted.contains("Ink=MONO") ? "COLOR" : "MONO";
    settings.repair();
    // The numbers entered were read from sheets of the other paper.
    if (!settings.sameSettings(m_settings)) clearReadings();
    m_settings = settings;
    m_status->clear();
    showOffset();
    refresh();
}

void AlignmentDialog::send(bool back, Sheets which)
{
    if (m_sending) return;
    m_sending = true;
    int count = back ? m_waiting : which == Sheets::Check ? 1 : m_sheets->value();
    m_which = which;
    m_status->setMessage(Message::Plain, QString("Sending the %1 to the printer…").arg(QString(back ? "back" : "front") + (count > 1 ? "s" : "")));
    refresh();
    emit printChosen(back, which, count);
}

void AlignmentDialog::sent(bool back)
{
    m_sending = false;
    int count = back ? m_waiting : m_which == Sheets::Check ? 1 : m_sheets->value();
    m_waiting = back ? 0 : count;
    bool many = count > 1;
    QString next = m_which == Sheets::Test ? QString("go to step %1.").arg(back ? 3 : 2)
        : back ? QString("hold the sheet up to a window or a lamp.") : QString("put the sheet back in the same way as before, and print the back.");
    m_status->setMessage(Message::Plain, QString("The %1 sent to the printer. When %2 finished printing, %3")
        .arg(QString(back ? "back" : "front") + (many ? "s were" : " was"), many ? "they have" : "it has", next));
    // New sheets to read start with an empty table.
    if (!back && m_which == Sheets::Test) clearReadings();
    refresh();
    if (!back) (m_which == Sheets::Test ? m_backs : m_checkBack)->setFocus();
    else if (m_which == Sheets::Test) m_readA.first()->setFocus();
    else m_save->setFocus();
}

void AlignmentDialog::failed(const QString &problem)
{
    m_sending = false;
    m_status->setMessage(Message::Error, problem);
    refresh();
}

void AlignmentDialog::fitTable()
{
    for (int i = 0; i < MostSheets; i++) {
        bool shown = i < m_sheets->value();
        for (QWidget *each : std::initializer_list<QWidget *>{m_names[i], m_readA[i], m_readB[i]}) each->setVisible(shown);
    }
}

void AlignmentDialog::clearReadings()
{
    for (const QList<QLineEdit *> &boxes : {m_readA, m_readB})
        for (QLineEdit *box : boxes) {
            QSignalBlocker quiet(box);
            box->clear();
        }
    m_workedOutA.reset();
    m_workedOutB.reset();
    m_findings->clear();
}

QList<std::optional<int>> AlignmentDialog::readings(const QList<QLineEdit *> &boxes) const
{
    QList<std::optional<int>> numbers;
    for (int i = 0; i < m_sheets->value(); i++) numbers << typed(boxes[i]->text());
    return numbers;
}

void AlignmentDialog::study()
{
    using Alignment::Finding;
    QList<Message> lines;
    bool differ = false;
    BackOffset kept = m_before.value(m_settings.source);
    auto each = [&](const QList<QLineEdit *> &boxes, QDoubleSpinBox *use, std::optional<int> &workedOut, const QString &gauge, int before) {
        Finding finding = Alignment::study(readings(boxes), tolerance());
        if (finding.kind == Finding::Nothing) return;
        int number = finding.number.value_or(before);
        if (workedOut != number) use->setValue(number / 10.0);
        workedOut = number;
        bool apart = finding.kind == Finding::Helps || finding.kind == Finding::Scattered, warns = apart || finding.kind == Finding::MostSheets;
        differ = differ || apart;
        lines.append({warns ? Message::Warning : Message::Note, Alignment::explain(finding, gauge)});
    };
    each(m_readA, m_useA, m_workedOutA, "A", kept.sideways);
    each(m_readB, m_useB, m_workedOutB, "B", kept.lengthwise);
    if (differ) lines.append({Message::Warning, Alignment::loadingTip(Et8550::isThick(m_settings.paper))});
    m_findings->setMessages(lines);
}

bool AlignmentDialog::event(QEvent *event)
{
    bool handled = QDialog::event(event);
    // The window has its first height from the constructor.
    if (event->type() == QEvent::LayoutRequest && isVisible()) {
        int needed = layout()->totalHeightForWidth(width());
        if (needed > height()) resize(width(), needed);
    }
    return handled;
}

int AlignmentDialog::tolerance() const { return int(std::lround(m_tolerance->value() * 10)); }

void AlignmentDialog::showOffset()
{
    BackOffset kept = offset();
    QSignalBlocker quietA(m_useA), quietB(m_useB);
    m_useA->setValue(kept.sideways / 10.0);
    m_useB->setValue(kept.lengthwise / 10.0);
}

void AlignmentDialog::keepOffset()
{
    BackOffset entered = BackOffset{int(std::lround(m_useA->value() * 10)), int(std::lround(m_useB->value() * 10))}.limited();
    if (entered.isNone()) m_offsets.remove(m_settings.source);
    else m_offsets.insert(m_settings.source, entered);
}

void AlignmentDialog::refresh()
{
    bool can = m_settings.source != Et8550::RearFeed || !m_unlisted.contains("InputSlot=" + Et8550::RearFeed);
    if (can) m_problem->clear();
    else m_problem->setMessage(Message::Error, "The test sheets can't be printed, because the chosen printer doesn't offer the rear paper feed.");
    m_problem->setVisible(!m_problem->isEmpty());
    int sheets = m_sheets->value();
    bool one = sheets == 1, free = !m_sending && m_waiting == 0, waits = !m_sending && m_waiting > 0;
    m_fronts->setText(one ? "Print the front" : QString("Print %1 fronts").arg(sheets));
    m_backs->setText(one ? "Print the back" : QString("Print %1 backs").arg(sheets));
    m_load->setText(Et8550::loadBlank(m_settings, sheets));
    bool thick = Et8550::isThick(m_settings.paper);
    QString wait = one ? QString("Wait until the front is printed") : QString("Wait until all %1 fronts are printed").arg(sheets);
    QString same = one ? "the same sheet" : "the same sheets", side = one ? "the blank side" : "the blank sides";
    m_turn->setText((thick ? QString("%1, then print the %2. When the printer asks for paper, put %3 in the rear paper feed slot%4, with %5 facing up.")
                                 .arg(wait, one ? "back" : "backs", same, one ? "" : ", one at a time", side)
                           : QString("%1. Then put %2 back in the rear paper feed, with %3 facing you.").arg(wait, same, side))
        + QString(" The words at the top of %1 show which edge goes in first.").arg(one ? "the sheet" : "each sheet"));
    m_check->setText(QString("Print one more sheet, front and back, the same way as before. Hold it up to a window or a lamp. The crosses in the "
                             "corners of the front and the back should line up. If they do, click Save. The app will then do this for all your "
                             "two-sided prints%1.").arg(thick ? " on thick paper" : ", except on thick paper"));
    // The backs go on the same paper as their fronts. Fronts can print again, when something went wrong with them.
    m_type->setEnabled(free);
    m_size->setEnabled(free);
    m_sheets->setEnabled(free);
    m_fronts->setEnabled(can && (free || (waits && m_which == Sheets::Test)));
    m_backs->setEnabled(waits && m_which == Sheets::Test);
    m_checkFront->setEnabled(can && (free || (waits && m_which == Sheets::Check)));
    m_checkBack->setEnabled(waits && m_which == Sheets::Check);
}
