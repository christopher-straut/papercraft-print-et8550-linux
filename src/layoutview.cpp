#include "layoutview.h"

#include "flowlayout.h"
#include "pagepreview.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

/// The room for a sheet of paper's picture.
constexpr QSize PictureSize(150, 194);
/// How far the back peeks out from behind the front.
constexpr int Peek = 12;

QString pageWord(int page) { return QString("page %1").arg(page); }

/// "page 5", or "pages 1 and 2" for a sheet printed on both sides.
QString pagesOf(const PrintPlan::SheetOfPaper &sheet)
{
    return sheet.twoSided() ? QString("pages %1 and %2").arg(sheet.front).arg(sheet.back) : pageWord(sheet.front);
}

QLabel *heading(const QString &text, double scale)
{
    auto *label = new QLabel(text);
    QFont bold = label->font();
    bold.setBold(true);
    bold.setPointSizeF(bold.pointSizeF() * scale);
    label->setFont(bold);
    return label;
}

} // namespace

// ---- A sheet of paper's pictures

SheetPicture::SheetPicture(bool twoSided, QSize size, QWidget *parent) : QWidget(parent), m_twoSided(twoSided), m_size(size)
{
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    if (twoSided) setCursor(Qt::PointingHandCursor);
}

QSize SheetPicture::sizeHint() const { return m_size + QSize(Peek, Peek); }

void SheetPicture::setPicture(bool back, QImage picture)
{
    (back ? m_back : m_front) = std::move(picture);
    update();
}

void SheetPicture::setFaded(bool faded)
{
    m_faded = faded;
    update();
}

void SheetPicture::setWaiting(bool waiting)
{
    if (m_waiting == waiting) return;
    m_waiting = waiting;
    update();
}

void SheetPicture::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    // The paper's shape: the picture's, or a portrait sheet until the picture comes.
    const QImage &shape = !m_front.isNull() ? m_front : m_back;
    QSize paper = shape.isNull() ? QSize(85, 110).scaled(m_size, Qt::KeepAspectRatio) : shape.size().scaled(m_size, Qt::KeepAspectRatio);
    QRect top(QPoint((m_size.width() - paper.width()) / 2, (m_size.height() - paper.height()) / 2), paper);
    auto drawSheet = [&](const QRect &place, const QImage &picture, bool behind) {
        painter.setPen(QPen(palette().color(QPalette::Mid), 1));
        painter.setBrush(Qt::white);
        painter.drawRect(QRectF(place).adjusted(0.5, 0.5, -0.5, -0.5));
        if (!picture.isNull()) painter.drawImage(place.adjusted(1, 1, -1, -1), picture);
        // The sheet on top says that its picture is on the way. The sheet is white in every color scheme.
        if (picture.isNull() && m_waiting && !behind) {
            painter.setPen(QColor(90, 90, 90));
            painter.drawText(place, Qt::AlignCenter, "Drawing…");
        }
        if (behind) {
            QColor veil = palette().color(QPalette::Window);
            veil.setAlpha(120);
            painter.fillRect(place, veil);
        }
    };
    if (m_twoSided) drawSheet(top.translated(Peek, Peek), m_turned ? m_front : m_back, true);
    drawSheet(top, m_turned ? m_back : m_front, false);
    if (m_faded) {
        QColor veil = palette().color(QPalette::Window);
        veil.setAlpha(150);
        painter.fillRect(rect(), veil);
    }
}

void SheetPicture::mouseReleaseEvent(QMouseEvent *event)
{
    if (!m_twoSided || event->button() != Qt::LeftButton || !rect().contains(event->position().toPoint())) return;
    m_turned = !m_turned;
    update();
}

// ---- A sheet of paper in the layout

SheetCard::SheetCard(const PrintPlan::SheetOfPaper &sheet, bool leftOut, QWidget *parent)
    : QWidget(parent), m_sheet(sheet), m_picture(new SheetPicture(sheet.twoSided(), PictureSize, this)), m_label(new QLabel(this)),
      m_menuButton(new QToolButton(this))
{
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(6);
    column->addWidget(m_picture, 0, Qt::AlignLeft);
    auto *row = new QHBoxLayout;
    row->setSpacing(2);
    if (leftOut) m_label->setText(QString("Page %1").arg(sheet.front));
    else if (sheet.twoSided()) m_label->setText(QString("Pages %1 and %2: front and back").arg(sheet.front).arg(sheet.back));
    else m_label->setText(QString("Page %1: one side").arg(sheet.front));
    m_label->setWordWrap(true);
    m_label->setFixedWidth(PictureSize.width() + Peek + 24);
    m_picture->setFaded(leftOut);
    row->addWidget(m_label, 0, Qt::AlignTop);
    m_menuButton->setIcon(QIcon::fromTheme("overflow-menu", style()->standardIcon(QStyle::SP_TitleBarUnshadeButton)));
    m_menuButton->setPopupMode(QToolButton::InstantPopup);
    m_menuButton->setAutoRaise(true);
    m_menuButton->setAccessibleName(QString("What to do with %1").arg(pagesOf(sheet)));
    row->addWidget(m_menuButton, 0, Qt::AlignTop);
    row->addStretch();
    column->addLayout(row);
    if (sheet.twoSided())
        m_picture->setToolTip(QString("Click to see the other side."));
}

void SheetCard::showLook(int page, const PageLook &look)
{
    if (page == m_sheet.front) m_picture->setPicture(false, PagePreview::toImage(look.small));
    else if (page == m_sheet.back) m_picture->setPicture(true, PagePreview::toImage(look.small));
}

// ---- The Layout step

LayoutView::LayoutView(QWidget *parent)
    : QWidget(parent), m_summary(new QLabel), m_both(new QPushButton("Every page on both sides")),
      m_one(new QPushButton("Every page on one side")), m_scroll(new QScrollArea), m_drawingTimer(new QTimer(this))
{
    // A picture drawn within a quarter of a second shows without the word flashing by.
    m_drawingTimer->setSingleShot(true);
    m_drawingTimer->setInterval(250);
    connect(m_drawingTimer, &QTimer::timeout, this, [this] { sayDrawing(true); });
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(10);
    column->addWidget(heading("Lay out the pages on sheets of paper", 1.4));
    column->addWidget(m_summary);
    auto *buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addWidget(m_both);
    buttons->addWidget(m_one);
    buttons->addStretch();
    column->addLayout(buttons);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    column->addWidget(m_scroll, 1);
    connect(m_both, &QPushButton::clicked, this, &LayoutView::bothSidesChosen);
    connect(m_one, &QPushButton::clicked, this, &LayoutView::oneSideChosen);
}

void LayoutView::fillMenu(SheetCard *card, int index, const PrintPlan &plan)
{
    const PrintPlan::SheetOfPaper &sheet = card->sheet();
    auto *menu = new QMenu(card);
    QString what = pagesOf(sheet);
    if (sheet.twoSided()) {
        menu->addAction(QString("Print %1 on its own sheet of paper").arg(pageWord(sheet.back)), this,
            [this, index] { emit ownSheetChosen(index); });
    } else {
        QAction *back = menu->addAction(QString("Put %1 on the back").arg(pageWord(sheet.front + 1)), this,
            [this, index] { emit nextOnBackChosen(index); });
        back->setEnabled(plan.canPutNextOnBack(index));
        back->setVisible(sheet.front < plan.pageCount());
    }
    menu->addSeparator();
    QAction *earlier = menu->addAction(QString("Move %1 earlier").arg(what), this, [this, index] { emit moveChosen(index, -1); });
    earlier->setEnabled(plan.canMove(index, -1));
    QAction *later = menu->addAction(QString("Move %1 later").arg(what), this, [this, index] { emit moveChosen(index, 1); });
    later->setEnabled(plan.canMove(index, 1));
    menu->addSeparator();
    QAction *out = menu->addAction(QString("Leave out %1").arg(what), this, [this, index] { emit leaveOutChosen(index); });
    out->setEnabled(plan.canLeaveOut(index));
    card->menuButton()->setMenu(menu);
}

void LayoutView::show(const PrintPlan &plan, bool locked)
{
    Layout layout{plan.sheets(), plan.leftOut(), plan.pageCount()};
    if (m_built != layout) {
        build(plan);
        m_built = layout;
    }
    for (const QList<SheetCard *> &cards : {m_cards, m_leftOutCards})
        for (SheetCard *card : cards) card->setEnabled(!locked);

    int pages = int(plan.pages().size()), count = int(plan.sheets().size());
    m_summary->setText(QString("%1 %2 on %3 %4 of paper")
                           .arg(pages)
                           .arg(pages == 1 ? "page" : "pages")
                           .arg(count)
                           .arg(count == 1 ? "sheet" : "sheets"));
    m_both->setEnabled(!locked && !plan.isEveryPageOnBothSides());
    m_one->setEnabled(!locked && plan.anyTwoSided());
}

void LayoutView::build(const PrintPlan &plan)
{
    int scrolled = m_scroll->verticalScrollBar()->value();
    m_cards.clear();
    m_leftOutCards.clear();
    if (QWidget *old = m_scroll->takeWidget()) old->deleteLater();
    auto *content = new QWidget;
    auto *column = new QVBoxLayout(content);
    column->setContentsMargins(0, 4, 4, 4);
    column->setSpacing(12);

    auto *sheets = new FlowLayout(nullptr, 18);
    const QList<PrintPlan::SheetOfPaper> &all = plan.sheets();
    for (int i = 0; i < all.size(); i++) {
        auto *card = new SheetCard(all[i], false);
        card->picture()->setWaiting(m_drawing);
        for (int page : all[i].pages())
            if (m_looks.contains(page)) card->showLook(page, m_looks[page]);
        fillMenu(card, i, plan);
        sheets->addWidget(card);
        m_cards << card;
    }
    column->addLayout(sheets);

    QList<int> out = plan.leftOut();
    if (!out.isEmpty()) {
        column->addSpacing(8);
        column->addWidget(heading("Left out", 1.0));
        auto *pages = new FlowLayout(nullptr, 18);
        for (int page : out) {
            auto *card = new SheetCard({page, 0}, true);
            card->picture()->setWaiting(m_drawing);
            if (m_looks.contains(page)) card->showLook(page, m_looks[page]);
            auto *menu = new QMenu(card);
            menu->addAction(QString("Put %1 back").arg(pageWord(page)), this, [this, page] { emit putBackChosen(page); });
            card->menuButton()->setMenu(menu);
            pages->addWidget(card);
            m_leftOutCards << card;
        }
        column->addLayout(pages);
    }
    column->addStretch();
    m_scroll->setWidget(content);
    QTimer::singleShot(0, this, [this, scrolled] { m_scroll->verticalScrollBar()->setValue(scrolled); });
}

void LayoutView::showLook(int page, const PageLook &look)
{
    m_looks.insert(page, look);
    for (SheetCard *card : m_cards) card->showLook(page, look);
    for (SheetCard *card : m_leftOutCards) card->showLook(page, look);
}

void LayoutView::setDrawing(bool drawing)
{
    if (!drawing) {
        m_drawingTimer->stop();
        sayDrawing(false);
    } else if (!m_drawing && !m_drawingTimer->isActive()) {
        // Asked again while pictures are being drawn, the wait keeps counting from the first time.
        m_drawingTimer->start();
    }
}

void LayoutView::sayDrawing(bool drawing)
{
    m_drawing = drawing;
    for (const QList<SheetCard *> &cards : {m_cards, m_leftOutCards})
        for (SheetCard *card : cards) card->picture()->setWaiting(drawing);
}

QString LayoutView::summary() const { return m_summary->text(); }
