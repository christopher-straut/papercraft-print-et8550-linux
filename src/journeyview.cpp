#include "journeyview.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPointer>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

/// The number of a step, in a circle; a tick once the step is done.
class StepNumber : public QLabel {
public:
    StepNumber(int number, bool current, bool done, QWidget *parent = nullptr)
        : QLabel(done ? QString("✓") : QString::number(number), parent), m_current(current)
    {
        setAlignment(Qt::AlignCenter);
        int size = fontMetrics().height() + 6;
        setFixedSize(size, size);
        QFont bold = font();
        bold.setBold(true);
        setFont(bold);
        if (current) {
            QPalette colors = palette();
            colors.setColor(QPalette::WindowText, colors.color(QPalette::HighlightedText));
            setPalette(colors);
        }
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        QColor ring = palette().color(m_current ? QPalette::Highlight : QPalette::Mid);
        painter.setPen(QPen(ring, 1.5));
        painter.setBrush(m_current ? ring : Qt::transparent);
        painter.drawEllipse(QRectF(rect()).adjusted(1, 1, -1, -1));
        painter.end();
        QLabel::paintEvent(event);
    }

private:
    bool m_current;
};

constexpr int CardWidth = 210;

} // namespace

// ---- A step of printing

RunCard::RunCard(int number, const QString &heading, const QString &label, bool current, bool done, QWidget *parent)
    : QFrame(parent), m_current(current), m_heading(new QLabel(heading)), m_label(new QLabel(label)), m_menuButton(new QToolButton)
{
    setFixedWidth(CardWidth);
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(10, 10, 6, 10);
    column->setSpacing(6);
    auto *top = new QHBoxLayout;
    top->setSpacing(8);
    top->addWidget(new StepNumber(number, current, done), 0, Qt::AlignTop);
    QFont bold = m_heading->font();
    bold.setBold(current);
    m_heading->setFont(bold);
    m_heading->setWordWrap(true);
    top->addWidget(m_heading, 1);
    column->addLayout(top);
    auto *bottom = new QHBoxLayout;
    bottom->setSpacing(2);
    m_label->setWordWrap(true);
    m_label->setEnabled(!done);
    bottom->addWidget(m_label, 1);
    m_menuButton->setIcon(QIcon::fromTheme("overflow-menu", style()->standardIcon(QStyle::SP_TitleBarUnshadeButton)));
    m_menuButton->setPopupMode(QToolButton::InstantPopup);
    m_menuButton->setAutoRaise(true);
    m_menuButton->setAccessibleName(QString("What to do with %1").arg(label));
    bottom->addWidget(m_menuButton, 0, Qt::AlignTop);
    column->addLayout(bottom);
    column->addStretch();
}

QString RunCard::text() const { return m_heading->text() + ": " + m_label->text(); }

void RunCard::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    QColor edge = m_current ? palette().color(QPalette::Highlight) : palette().color(QPalette::Mid);
    painter.setPen(QPen(edge, m_current ? 2 : 1));
    painter.setBrush(palette().color(QPalette::Base));
    painter.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 6, 6);
}

// ---- The journey

JourneyView::JourneyView(QWidget *parent) : QWidget(parent), m_scroll(new QScrollArea)
{
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    m_scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    column->addWidget(m_scroll);
}

void JourneyView::show(const QList<Run> &runs, bool locked, bool withMenus)
{
    std::pair<QList<Run>, bool> wanted{runs, withMenus};
    if (m_built != wanted) {
        build(runs, withMenus);
        m_built = wanted;
    }
    for (RunCard *card : m_cards) card->menuButton()->setEnabled(!locked);
}

void JourneyView::build(const QList<Run> &runs, bool withMenus)
{
    m_cards.clear();
    if (QWidget *old = m_scroll->takeWidget()) old->deleteLater();
    auto *content = new QWidget;
    auto *row = new QHBoxLayout(content);
    row->setContentsMargins(0, 2, 0, 2);
    row->setSpacing(8);
    RunCard *current = nullptr;
    for (int i = 0; i < runs.size(); i++) {
        const Run &run = runs[i];
        if (i > 0) {
            auto *between = new QLabel("›");
            QFont larger = between->font();
            larger.setPointSizeF(larger.pointSizeF() * 1.4);
            between->setFont(larger);
            between->setEnabled(false);
            row->addWidget(between);
        }
        auto *card = new RunCard(i + 1, run.heading, run.label, run.current, run.done);
        auto *menu = new QMenu(card);
        for (const Choice &choice : run.choices)
            menu->addAction(choice.label, this, [this, choice] { emit stateChosen(choice.pages, choice.state); });
        card->menuButton()->setMenu(menu);
        card->menuButton()->setVisible(withMenus);
        if (run.current) current = card;
        row->addWidget(card);
        m_cards << card;
    }
    row->addStretch();
    m_scroll->setWidget(content);
    // The step printing goes on with in sight.
    m_scroll->setFixedHeight(content->sizeHint().height() + m_scroll->horizontalScrollBar()->sizeHint().height() + 4);
    QPointer<RunCard> target = current;
    QTimer::singleShot(0, this, [this, target] {
        if (target) m_scroll->ensureWidgetVisible(target, 40, 0);
    });
}

QString JourneyView::text() const
{
    QStringList lines;
    for (const RunCard *card : m_cards) lines << card->text();
    return lines.join('\n');
}
