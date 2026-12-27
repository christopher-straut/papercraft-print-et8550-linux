#include "messages.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QStyle>
#include <QVBoxLayout>
#include <algorithm>

namespace {

/// A label that wraps its text, and asks for the width of its text on one line, so a short line keeps its
/// width and a long line wraps only where the row runs out of room.
class WrappingLabel : public QLabel {
public:
    explicit WrappingLabel(const QString &text) : QLabel(text) { setWordWrap(true); }

    QSize sizeHint() const override
    {
        QMargins margins = contentsMargins();
        int width = fontMetrics().horizontalAdvance(text()) + margins.left() + margins.right() + 2 * margin() + 1;
        return QSize(width, heightForWidth(width));
    }
};

} // namespace

Messages::Messages(Qt::Alignment alignment, QWidget *parent)
    : QWidget(parent), m_alignment(alignment), m_rows(new QVBoxLayout(this))
{
    m_rows->setContentsMargins(0, 0, 0, 0);
    m_rows->setSpacing(4);
}

void Messages::setMessages(QList<Message> messages)
{
    std::stable_sort(messages.begin(), messages.end(), [](const Message &a, const Message &b) { return a.kind < b.kind; });
    messages.removeIf([](const Message &message) { return message.text.isEmpty(); });
    if (messages == m_messages) return;
    m_messages = std::move(messages);
    build();
}

void Messages::setMessage(Message::Kind kind, const QString &text) { setMessages({{kind, text}}); }

QString Messages::text() const
{
    QStringList lines;
    for (const Message &message : m_messages) {
        QString name = nameOf(message.kind).toLower();
        lines << (name.isEmpty() ? message.text : QString("[%1] %2").arg(name, message.text));
    }
    return lines.join('\n');
}

QString Messages::nameOf(Message::Kind kind)
{
    switch (kind) {
    case Message::Error: return "Error";
    case Message::Warning: return "Warning";
    case Message::Note: return "Note";
    default: return {};
    }
}

QColor Messages::colorOf(Message::Kind kind, const QPalette &colors)
{
    bool dark = colors.color(QPalette::Window).lightness() < 128;
    switch (kind) {
    case Message::Error: return dark ? QColor(255, 140, 128) : QColor(180, 40, 30);
    case Message::Warning: return dark ? QColor(240, 185, 80) : QColor(150, 90, 0);
    default: return colors.color(QPalette::WindowText);
    }
}

QIcon Messages::iconOf(Message::Kind kind, const QWidget *for_)
{
    switch (kind) {
    case Message::Error: return QIcon::fromTheme("dialog-error", for_->style()->standardIcon(QStyle::SP_MessageBoxCritical));
    case Message::Warning:
        return QIcon::fromTheme("dialog-warning", for_->style()->standardIcon(QStyle::SP_MessageBoxWarning));
    case Message::Note:
        return QIcon::fromTheme("dialog-information", for_->style()->standardIcon(QStyle::SP_MessageBoxInformation));
    default: return {};
    }
}

void Messages::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    // A new color scheme or style needs new colors and icons.
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange) build();
}

bool Messages::event(QEvent *event)
{
    bool handled = QWidget::event(event);
    if (event->type() == QEvent::LayoutRequest) fitHeight();
    return handled;
}

void Messages::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    fitHeight();
}

void Messages::fitHeight()
{
    int needed = m_messages.isEmpty() ? 0 : m_rows->totalHeightForWidth(width());
    if (needed < 0) needed = m_rows->totalSizeHint().height();
    if (minimumHeight() != needed) setMinimumHeight(needed);
}

void Messages::build()
{
    while (QLayoutItem *item = m_rows->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    int iconSize = fontMetrics().height();
    for (const Message &message : m_messages) {
        auto *row = new QWidget(this);
        auto *layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(8);
        if (m_alignment & Qt::AlignHCenter) layout->addStretch();
        QIcon icon = iconOf(message.kind, this);
        if (!icon.isNull()) {
            auto *picture = new QLabel(row);
            picture->setPixmap(icon.pixmap(QSize(iconSize, iconSize), devicePixelRatioF()));
            picture->setAlignment(Qt::AlignTop);
            picture->setAccessibleName(nameOf(message.kind));
            layout->addWidget(picture, 0, Qt::AlignTop);
        }
        auto *text = new WrappingLabel(message.text);
        text->setAlignment(Qt::AlignLeft | Qt::AlignTop);  // the first line beside the icon
        QPalette colors = palette();
        colors.setColor(QPalette::WindowText, colorOf(message.kind, palette()));
        text->setPalette(colors);
        QString name = nameOf(message.kind);
        text->setAccessibleName(name.isEmpty() ? message.text : QString("%1: %2").arg(name, message.text));
        // The spaces either side take what the line doesn't need, so a short line stays short.
        layout->addWidget(text);
        layout->addStretch();
        m_rows->addWidget(row);
    }
    fitHeight();
    updateGeometry();
}
