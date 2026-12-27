#include "fitpanel.h"

#include "messages.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

// ---- A button whose label wraps

WrappingButton::WrappingButton(const QString &label, QWidget *parent) : QPushButton(parent), m_label(new QLabel(label, this))
{
    m_label->setWordWrap(true);
    m_label->setAlignment(Qt::AlignCenter);
    m_label->setForegroundRole(QPalette::ButtonText);
    m_label->setAttribute(Qt::WA_TransparentForMouseEvents);
    QSizePolicy policy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    policy.setHeightForWidth(true);
    setSizePolicy(policy);
    setAccessibleName(label);
}

void WrappingButton::setLabel(const QString &label)
{
    m_label->setText(label);
    setAccessibleName(label);
    updateGeometry();
}

QString WrappingButton::label() const { return m_label->text(); }

QMargins WrappingButton::padding() const
{
    int side = style()->pixelMetric(QStyle::PM_ButtonMargin, nullptr, this) + 8;
    return {side, 6, side, 6};
}

QSize WrappingButton::sizeHint() const
{
    QMargins pad = padding();
    int width = m_label->fontMetrics().horizontalAdvance(m_label->text()) + pad.left() + pad.right() + 2;
    return QSize(width, heightForWidth(width));
}

QSize WrappingButton::minimumSizeHint() const
{
    QMargins pad = padding();
    int longest = 0;
    for (const QString &word : m_label->text().split(' ', Qt::SkipEmptyParts))
        longest = std::max(longest, m_label->fontMetrics().horizontalAdvance(word));
    int width = longest + pad.left() + pad.right() + 2;
    return QSize(width, heightForWidth(width));
}

int WrappingButton::heightForWidth(int width) const
{
    QMargins pad = padding();
    int text = m_label->heightForWidth(std::max(1, width - pad.left() - pad.right()));
    // Never lower than an ordinary button with one line.
    return std::max(QPushButton::sizeHint().height(), text + pad.top() + pad.bottom());
}

void WrappingButton::resizeEvent(QResizeEvent *event)
{
    QPushButton::resizeEvent(event);
    m_label->setGeometry(rect().marginsRemoved(padding()));
}

// ---- The panel

FitPanel::FitPanel(QWidget *parent)
    : QFrame(parent), m_icon(new QLabel), m_headline(new QLabel), m_line(new QLabel), m_others(new QWidget),
      m_otherLines(new QVBoxLayout(m_others)), m_divider(new QFrame), m_heading(new QLabel(Advice::fixesHeading())),
      m_sizeRow(new QWidget), m_size(new WrappingButton), m_sizeMenu(new QToolButton), m_sizes(new QMenu(this)),
      m_groups(new WrappingButton), m_borderless(new WrappingButton(Advice::borderlessButton())), m_shrink(new WrappingButton)
{
    auto *panel = new QVBoxLayout(this);
    panel->setContentsMargins(12, 12, 12, 12);
    panel->setSpacing(8);

    // What's wrong: the icon and the headline, then the line and any other causes under the headline.
    int indent = fontMetrics().height() + 8;
    auto *top = new QHBoxLayout;
    top->setSpacing(8);
    m_icon->setFixedWidth(fontMetrics().height());
    top->addWidget(m_icon, 0, Qt::AlignTop);
    QFont bold = m_headline->font();
    bold.setBold(true);
    m_headline->setFont(bold);
    for (QLabel *text : {m_headline, m_line}) text->setWordWrap(true);
    top->addWidget(m_headline, 1);
    panel->addLayout(top);
    auto *about = new QVBoxLayout;
    about->setContentsMargins(indent, 0, 0, 0);
    about->setSpacing(6);
    about->addWidget(m_line);
    m_otherLines->setContentsMargins(0, 0, 0, 0);
    m_otherLines->setSpacing(6);
    about->addWidget(m_others);
    panel->addLayout(about);

    // How to print all of it: a heading, and a button for each fix.
    m_divider->setFrameShape(QFrame::HLine);
    m_divider->setFrameShadow(QFrame::Sunken);
    panel->addWidget(m_divider);
    auto *fixes = new QVBoxLayout;
    fixes->setContentsMargins(indent, 0, 0, 0);
    fixes->setSpacing(8);
    m_heading->setWordWrap(true);
    fixes->addWidget(m_heading);
    auto *split = new QHBoxLayout(m_sizeRow);
    split->setContentsMargins(0, 0, 0, 0);
    split->setSpacing(0);
    split->addWidget(m_size, 1);
    m_sizeMenu->setArrowType(Qt::DownArrow);
    m_sizeMenu->setPopupMode(QToolButton::InstantPopup);
    m_sizeMenu->setMenu(m_sizes);
    m_sizeMenu->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    m_sizeMenu->setAccessibleName("Other paper sizes");
    split->addWidget(m_sizeMenu);
    fixes->addWidget(m_sizeRow);
    fixes->addWidget(m_groups);
    fixes->addWidget(m_borderless);
    fixes->addWidget(m_shrink);
    panel->addLayout(fixes);

    connect(m_size, &QPushButton::clicked, this, [this] {
        if (!m_report.sizes.isEmpty()) emit sizeChosen(m_report.sizes.first());
    });
    connect(m_groups, &QPushButton::clicked, this, [this] {
        if (!m_report.groups.isEmpty()) emit groupsChosen(m_report.groups);
    });
    connect(m_borderless, &QPushButton::clicked, this, &FitPanel::borderlessChosen);
    connect(m_shrink, &QPushButton::clicked, this, &FitPanel::shrinkChosen);
    // As tall as the words and buttons, and no taller: more room goes to the settings above.
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    hide();
}

void FitPanel::setReport(const Fit::Report &report, const Advice::FitWords &words, std::optional<int> shrinkPercent)
{
    if (report.isEmpty()) {
        clear();
        return;
    }
    m_report = report;
    m_error = words.error;
    setIcon();
    m_headline->setText(words.headline);
    m_line->setText(words.line);
    m_line->setVisible(!words.line.isEmpty());

    while (QLayoutItem *item = m_otherLines->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    for (const QString &other : words.others) {
        auto *row = new QWidget;
        auto *line = new QHBoxLayout(row);
        line->setContentsMargins(0, 0, 0, 0);
        line->setSpacing(6);
        line->addWidget(new QLabel("•"), 0, Qt::AlignTop);
        auto *text = new QLabel(other);
        text->setWordWrap(true);
        line->addWidget(text, 1);
        m_otherLines->addWidget(row);
    }
    m_others->setVisible(!words.others.isEmpty());

    m_sizes->clear();
    for (int i = 0; i < report.sizes.size(); i++) {
        Fit::SizeFix fix = report.sizes[i];
        QAction *choice = m_sizes->addAction(Advice::sizeFixEntry(fix, i == 0));
        connect(choice, &QAction::triggered, this, [this, fix] { emit sizeChosen(fix); });
    }
    m_sizeRow->setVisible(!report.sizes.isEmpty());
    if (!report.sizes.isEmpty()) m_size->setLabel(Advice::sizeFixButton(report.sizes.first()));
    m_groups->setVisible(!report.groups.isEmpty());
    if (!report.groups.isEmpty()) m_groups->setLabel(Advice::groupsButton(report.groups));
    m_borderless->setVisible(report.borderless);
    m_shrink->setVisible(bool(shrinkPercent));
    if (shrinkPercent) m_shrink->setLabel(Advice::shrinkButton(*shrinkPercent));
    bool anyFix = !report.sizes.isEmpty() || !report.groups.isEmpty() || report.borderless || shrinkPercent;
    m_divider->setVisible(anyFix);
    m_heading->setVisible(anyFix);

    show();
    fitHeight();
    update();
}

void FitPanel::clear()
{
    m_report = {};
    hide();
}

QColor FitPanel::kindColor() const { return Messages::colorOf(m_error ? Message::Error : Message::Warning, palette()); }

void FitPanel::setIcon()
{
    int size = fontMetrics().height();
    QIcon icon = Messages::iconOf(m_error ? Message::Error : Message::Warning, this);
    m_icon->setPixmap(icon.pixmap(QSize(size, size), devicePixelRatioF()));
    m_icon->setAccessibleName(Messages::nameOf(m_error ? Message::Error : Message::Warning));
}

void FitPanel::paintEvent(QPaintEvent *)
{
    // A box tinted with the kind's color, like the desktop's message bars.
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    QColor edge = kindColor(), fill = palette().color(QPalette::Window);
    fill = QColor::fromRgbF(fill.redF() * 0.86 + edge.redF() * 0.14, fill.greenF() * 0.86 + edge.greenF() * 0.14,
        fill.blueF() * 0.86 + edge.blueF() * 0.14);
    painter.setPen(QPen(edge, 1));
    painter.setBrush(fill);
    painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 5, 5);
}

bool FitPanel::event(QEvent *event)
{
    bool handled = QFrame::event(event);
    // New lines or buttons, or new words in them: the height they need now.
    if (event->type() == QEvent::LayoutRequest) fitHeight();
    return handled;
}

void FitPanel::resizeEvent(QResizeEvent *event)
{
    QFrame::resizeEvent(event);
    fitHeight();
}

void FitPanel::changeEvent(QEvent *event)
{
    QFrame::changeEvent(event);
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange) {
        if (!m_report.isEmpty()) setIcon();
        update();
    }
}

QSize FitPanel::sizeHint() const
{
    // Never wider than it must be: the panel takes the column's width, and doesn't widen the column.
    return minimumSizeHint();
}

QSize FitPanel::minimumSizeHint() const
{
    // The height at the present width. Qt's own hint would be the height at the narrowest width, which
    // layouts take as the height wanted.
    return QSize(layout()->minimumSize().width(), minimumHeight());
}

void FitPanel::fitHeight()
{
    int needed = layout()->totalHeightForWidth(width());
    if (needed < 0) needed = layout()->totalSizeHint().height();
    if (minimumHeight() != needed) setMinimumHeight(needed);
}
