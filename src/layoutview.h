#pragma once

#include "plan.h"
#include "sheet.h"

#include <QTimer>
#include <QHash>
#include <QImage>
#include <QList>
#include <QWidget>
#include <optional>

class FlowLayout;
class QLabel;
class QPushButton;
class QScrollArea;
class QToolButton;
class QVBoxLayout;

/// The pictures of a sheet of paper as it will come out: the front, and on a sheet printed on both sides
/// the back peeking out from behind. A click turns a sheet printed on both sides over.
class SheetPicture : public QWidget {
    Q_OBJECT
    friend class WindowCheck;

public:
    SheetPicture(bool twoSided, QSize size, QWidget *parent = nullptr);
    void setPicture(bool back, QImage picture);
    /// While pictures are being drawn, a sheet without its picture says so.
    void setWaiting(bool waiting);
    /// Whether the back is on top.
    bool showsBack() const { return m_turned; }
    void setFaded(bool faded);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    bool m_twoSided;
    QSize m_size;
    QImage m_front;
    QImage m_back;
    bool m_turned = false;
    bool m_faded = false;
    bool m_waiting = false;
};

/// One sheet of paper in the layout, or one page left out: its pictures, what it carries, and a menu.
class SheetCard : public QWidget {
    Q_OBJECT
    friend class WindowCheck;

public:
    /// A sheet of paper, or a page left out when leftOut.
    SheetCard(const PrintPlan::SheetOfPaper &sheet, bool leftOut, QWidget *parent = nullptr);

    const PrintPlan::SheetOfPaper &sheet() const { return m_sheet; }
    void showLook(int page, const PageLook &look);
    SheetPicture *picture() const { return m_picture; }
    QLabel *label() const { return m_label; }
    QToolButton *menuButton() const { return m_menuButton; }

private:
    PrintPlan::SheetOfPaper m_sheet;
    SheetPicture *m_picture;
    QLabel *m_label;
    QToolButton *m_menuButton;
};

/// The Layout step: the pages laid out on sheets of paper in printing order, the two buttons for the
/// usual layouts, each sheet's menu, and the pages left out. Every change goes out as a request; the
/// window changes the plan and shows it again.
class LayoutView : public QWidget {
    Q_OBJECT
    friend class WindowCheck;

public:
    explicit LayoutView(QWidget *parent = nullptr);

    /// Shows the plan's layout. locked turns every control off. The cards are built anew only when the layout
    /// differs from the one on show, so a menu that is open stays open when the window shows the same layout again.
    void show(const PrintPlan &plan, bool locked);
    /// A page's small picture; kept for when the layout is shown again.
    void showLook(int page, const PageLook &look);
    /// Whether small pictures are being drawn. Once the wait is long enough to notice, each sheet that has no
    /// picture yet says "Drawing…", until the drawing ends.
    void setDrawing(bool drawing);
    /// For another file: the next layout shown starts with cards that have no pictures yet.
    void forgetLooks()
    {
        m_looks.clear();
        m_built.reset();
    }

    /// What the step says under its heading: for the checks.
    QString summary() const;
    const QList<SheetCard *> &cards() const { return m_cards; }
    const QList<SheetCard *> &leftOutCards() const { return m_leftOutCards; }

signals:
    void bothSidesChosen();
    void oneSideChosen();
    void nextOnBackChosen(int sheet);
    void ownSheetChosen(int sheet);
    void moveChosen(int sheet, int by);
    void leaveOutChosen(int sheet);
    void putBackChosen(int page);

private:
    /// Everything the cards and their menus are made from.
    struct Layout {
        QList<PrintPlan::SheetOfPaper> sheets;
        QList<int> leftOut;
        int pageCount = 0;

        bool operator==(const Layout &) const = default;
    };

    void build(const PrintPlan &plan);
    void fillMenu(SheetCard *card, int index, const PrintPlan &plan);

    /// The layout the cards on show were built from: nothing before the first, and after forgetLooks.
    std::optional<Layout> m_built;
    QLabel *m_summary;
    QPushButton *m_both;
    QPushButton *m_one;
    QScrollArea *m_scroll;
    QHash<int, PageLook> m_looks;
    /// Whether the sheets without pictures say they are being drawn, and the wait before they do.
    bool m_drawing = false;
    QTimer *m_drawingTimer;
    void sayDrawing(bool drawing);
    QList<SheetCard *> m_cards;
    QList<SheetCard *> m_leftOutCards;
};
