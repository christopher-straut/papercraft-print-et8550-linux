#include "pagepreview.h"

#include <QMouseEvent>
#include <QPainter>
#include <QVBoxLayout>

namespace {

constexpr int Border = 3;
/// How long a frame stays empty before it says what is being drawn, in milliseconds: a page drawn sooner
/// shows without the words flashing by.
constexpr int WaitBeforeSaying = 250;

} // namespace

PagePreview::PagePreview(QWidget *parent) : QWidget(parent), m_caption(new QLabel(this)), m_waitingTimer(new QTimer(this))
{
    m_waitingTimer->setSingleShot(true);
    m_waitingTimer->setInterval(WaitBeforeSaying);
    connect(m_waitingTimer, &QTimer::timeout, this, [this] {
        m_waitingShown = true;
        update();
    });
    m_caption->setAlignment(Qt::AlignHCenter);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_caption);
    layout->addStretch();
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setMinimumSize(160, 200);
}

void PagePreview::setCaption(const QString &text, bool printsNext)
{
    m_caption->setText(text);
    m_printsNext = printsNext;
    m_caption->setEnabled(printsNext);
    update();
}

QImage PagePreview::toImage(const Dots &dots)
{
    return QImage(dots.bytes.data(), dots.width, dots.height, dots.width * 3, QImage::Format_RGB888).copy();
}

void PagePreview::showPage(const std::shared_ptr<OpenFile> &file, const SheetKey &key, QImage picture)
{
    stopWaiting();
    m_picture = std::move(picture);
    m_fitted = QImage();
    m_paper = false;
    m_sheet = m_picture.size();
    bool sameFile = m_file == file;
    m_file = file;
    m_key = key;

    auto *photo = dynamic_cast<PhotoFile *>(file.get());
    m_trim = key.trim;
    m_place = photo ? std::optional(photo->placeOn(key.size, key.trim.whole)) : std::nullopt;
    if (photo && (m_photo.isNull() || !sameFile)) m_photo = toImage(photo->copy());
    setToolTip(canTrim() ? "Drag to choose which part of the photo prints." : QString());
    if (canTrim()) setCursor(Qt::OpenHandCursor);
    else unsetCursor();
    update();
}

void PagePreview::stopWaiting()
{
    m_waitingTimer->stop();
    m_waiting.clear();
    m_waitingShown = false;
    update();
}

void PagePreview::clear(const QString &waiting)
{
    // The same wait goes on: asked again for the page being drawn, the frame keeps counting from the first time.
    if (waiting.isEmpty()) {
        stopWaiting();
    } else if (waiting != m_waiting) {
        m_waiting = waiting;
        m_waitingShown = false;
        m_waitingTimer->start();
    }
    m_picture = QImage();
    m_fitted = QImage();
    m_photo = QImage();
    m_paper = false;
    m_place.reset();
    m_file.reset();
    m_key.reset();
    setToolTip(QString());
    unsetCursor();
    update();
}

bool PagePreview::isShowing(const std::shared_ptr<OpenFile> &file, const SheetKey &key) const
{
    return m_file && m_file == file && m_key && *m_key == key;
}

bool PagePreview::isShowingApartFromTrim(const std::shared_ptr<OpenFile> &file, const SheetKey &key) const
{
    if (!m_file || m_file != file || !m_key) return false;
    SheetKey shown = *m_key;
    shown.trim = key.trim;
    return shown == key;
}

QRect PagePreview::frameRect() const
{
    int top = m_caption->geometry().bottom() + 6;
    QRect space(0, top, width(), height() - top);
    if (space.width() <= 0 || space.height() <= 0) return {};
    QSize shape = QSize(m_sheet.width() + 0, m_sheet.height()).scaled(
        space.size() - QSize(4 * Border, 4 * Border), Qt::KeepAspectRatio) + QSize(4 * Border, 4 * Border);
    return QRect(space.x() + (space.width() - shape.width()) / 2, space.y() + (space.height() - shape.height()) / 2,
        shape.width(), shape.height());
}

QRect PagePreview::viewRect() const { return frameRect().adjusted(2 * Border, 2 * Border, -2 * Border, -2 * Border); }

bool PagePreview::canTrim() const
{
    return m_place && !m_trim.whole && (m_place->spareX() >= 1 || m_place->spareY() >= 1);
}

void PagePreview::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    QRect frame = frameRect();
    if (frame.isEmpty()) return;
    QColor edge = m_printsNext ? palette().color(QPalette::Highlight) : palette().color(QPalette::Mid);
    painter.fillRect(frame, palette().color(QPalette::Base));
    painter.setPen(QPen(edge, Border));
    painter.drawRect(QRectF(frame).adjusted(Border / 2.0, Border / 2.0, -Border / 2.0, -Border / 2.0));

    QRect view = viewRect();
    if (m_picture.isNull() && m_waitingShown) {
        painter.setPen(palette().color(QPalette::Text));
        painter.drawText(frame.adjusted(Border + 6, Border + 6, -Border - 6, -Border - 6), Qt::AlignCenter | Qt::TextWordWrap, m_waiting);
    }
    if (m_picture.isNull() || view.isEmpty()) return;
    painter.setClipRect(view);
    // Shrunk straight to the screen's own pixels: on a scaled screen (145%, say), a picture shrunk to the view's
    // size in points would be stretched again by the desktop, without smoothing, and text would come out jagged.
    double ratio = devicePixelRatioF();
    QSize pixels(qRound(view.width() * ratio), qRound(view.height() * ratio));
    if (m_fitted.size() != pixels) {
        m_fitted = m_picture.scaled(pixels, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        m_fitted.setDevicePixelRatio(ratio);
    }
    painter.drawImage(view.topLeft(), m_fitted);

    if (!m_paper || !m_place) return;
    double scaleX = double(view.width()) / m_sheet.width(), scaleY = double(view.height()) / m_sheet.height();
    painter.fillRect(view, Qt::white);
    QRectF window(view.x() + m_place->area.x() * scaleX, view.y() + m_place->area.y() * scaleY,
        m_place->area.width() * scaleX, m_place->area.height() * scaleY);
    painter.setClipRect(window.intersected(QRectF(view)));
    QRectF photo(window.x() - m_place->spareX() * m_trim.x * scaleX, window.y() - m_place->spareY() * m_trim.y * scaleY,
        m_place->photoWidth * scaleX, m_place->photoHeight * scaleY);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(photo, m_photo);
}

void PagePreview::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    update();
}

void PagePreview::mousePressEvent(QMouseEvent *event)
{
    if (m_picture.isNull() || event->button() != Qt::LeftButton || !canTrim()) return;
    m_pressedAt = m_lastAt = event->position();
    m_pressed = true;
    m_dragged = false;
}

void PagePreview::mouseMoveEvent(QMouseEvent *event)
{
    QPointF at = event->position(), by = at - m_lastAt;
    m_lastAt = at;
    if (!m_pressed || !canTrim()) return;
    if (!m_dragged && QLineF(at, m_pressedAt).length() < 4) return;
    m_dragged = true;
    dragPhoto(by);
    update();
}

void PagePreview::mouseReleaseEvent(QMouseEvent *event)
{
    if (!m_pressed || event->button() != Qt::LeftButton) return;
    m_pressed = false;
    if (m_dragged) emit trimmed(m_trim);
}

void PagePreview::dragPhoto(QPointF by)
{
    QRect view = viewRect();
    double spareX = m_place->spareX() * view.width() / m_sheet.width();
    double spareY = m_place->spareY() * view.height() / m_sheet.height();
    if (spareX > 0) m_trim.x = float(std::clamp(m_trim.x - by.x() / spareX, 0.0, 1.0));
    if (spareY > 0) m_trim.y = float(std::clamp(m_trim.y - by.y() / spareY, 0.0, 1.0));
    m_paper = true;
}
