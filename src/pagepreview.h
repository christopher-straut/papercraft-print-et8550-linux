#pragma once

#include "openfile.h"
#include "photofile.h"

#include <QImage>
#include <QLabel>
#include <QPointF>
#include <QTimer>
#include <QWidget>
#include <memory>
#include <optional>

/// One side of a sheet of paper as the printer will get it, whole, with a caption above: how the page sits on
/// the paper. Dragging a photo chooses which part of the photo prints.
class PagePreview : public QWidget {
    Q_OBJECT
    friend class WindowCheck;

public:
    explicit PagePreview(QWidget *parent = nullptr);

    void setCaption(const QString &text, bool printsNext);
    void showPage(const std::shared_ptr<OpenFile> &file, const SheetKey &key, QImage picture);
    /// Empties the frame. waiting says what is being drawn for it, "Drawing page 2…": the frame shows the words
    /// once the wait is long enough to notice, until a page is shown or the frame is emptied without them.
    void clear(const QString &waiting = {});
    /// Ends the wait for a page that won't come.
    void stopWaiting();

    /// What is on show, so a page already on show isn't loaded again.
    bool isShowing(const std::shared_ptr<OpenFile> &file, const SheetKey &key) const;

    /// Whether the page on show is this page of this file, whatever part of a photo prints.
    bool isShowingApartFromTrim(const std::shared_ptr<OpenFile> &file, const SheetKey &key) const;

    /// A picture of the dots, for the screen.
    static QImage toImage(const Dots &dots);

signals:
    /// A photo was dragged: the part of the photo to print now.
    void trimmed(Trim trim);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    /// The frame around the page, the largest with the sheet's shape that fits under the caption.
    QRect frameRect() const;
    /// Where the page is drawn, inside the frame.
    QRect viewRect() const;
    /// Whether a photo has anything to trim, and can be dragged.
    bool canTrim() const;
    void dragPhoto(QPointF by);

    QLabel *m_caption;
    /// What is being drawn for the empty frame, and whether the wait has been long enough to say so.
    QString m_waiting;
    bool m_waitingShown = false;
    QTimer *m_waitingTimer;
    bool m_printsNext = true;
    QImage m_picture;
    QImage m_fitted;
    QImage m_photo;
    QSize m_sheet{1, 1};
    std::shared_ptr<OpenFile> m_file;
    std::optional<SheetKey> m_key;
    std::optional<PhotoPlace> m_place;
    Trim m_trim;
    /// While a photo is dragged, the preview shows a white sheet, the part that prints, and the whole photo.
    bool m_paper = false;
    bool m_pressed = false;
    bool m_dragged = false;
    QPointF m_pressedAt;
    QPointF m_lastAt;
};
