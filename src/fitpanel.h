#pragma once

#include "advice.h"
#include "fit.h"

#include <QFrame>
#include <QPushButton>
#include <optional>

class QLabel;
class QMenu;
class QToolButton;
class QVBoxLayout;

/// A push button whose label wraps onto more lines when the button is narrow.
class WrappingButton : public QPushButton {
    Q_OBJECT

public:
    explicit WrappingButton(const QString &label = {}, QWidget *parent = nullptr);

    void setLabel(const QString &label);
    QString label() const;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    QMargins padding() const;

    QLabel *m_label;
};

/// The panel above the Load the paper box: why some artwork on the pages that print won't print on the
/// paper chosen in Print settings, then the changes to Print settings that print all of it. Each fix
/// changes settings shown in Print settings, and nothing else.
class FitPanel : public QFrame {
    Q_OBJECT
    friend class WindowCheck;
    friend class SheetChecks;

public:
    explicit FitPanel(QWidget *parent = nullptr);

    /// Shows what a check found, with the shrinking percentage when known. A report with no problem
    /// hides the panel.
    void setReport(const Fit::Report &report, const Advice::FitWords &words, std::optional<int> shrinkPercent);
    void clear();
    const Fit::Report &report() const { return m_report; }

    /// The panel's height is the height its wrapped text and buttons need at its width, set as its
    /// smallest height, so the column around it plans with the real height.
    bool hasHeightForWidth() const override { return false; }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void sizeChosen(const Fit::SizeFix &fix);
    void groupsChosen(const QList<Fit::Group> &groups);
    void borderlessChosen();
    void shrinkChosen();

protected:
    bool event(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    /// Asks for the height the wrapped text and buttons need at the present width.
    void fitHeight();
    QColor kindColor() const;
    void setIcon();

    Fit::Report m_report;
    bool m_error = false;
    QLabel *m_icon;
    QLabel *m_headline;
    QLabel *m_line;
    QWidget *m_others;
    QVBoxLayout *m_otherLines;
    QFrame *m_divider;
    QLabel *m_heading;
    QWidget *m_sizeRow;
    WrappingButton *m_size;
    QToolButton *m_sizeMenu;
    QMenu *m_sizes;
    WrappingButton *m_groups;
    WrappingButton *m_borderless;
    WrappingButton *m_shrink;
};
