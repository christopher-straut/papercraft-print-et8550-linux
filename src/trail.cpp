#include "trail.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>

Trail::Trail(const QStringList &steps, QWidget *parent) : QWidget(parent), m_names(steps)
{
    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(4);
    QFont larger = font();
    larger.setPointSizeF(larger.pointSizeF() * 1.1);
    for (int i = 0; i < steps.size(); i++) {
        if (i > 0) {
            auto *between = new QLabel("›");
            between->setFont(larger);
            between->setEnabled(false);
            row->addWidget(between);
        }
        auto *step = new QPushButton(steps[i]);
        step->setFlat(true);
        step->setFont(larger);
        step->setFocusPolicy(Qt::TabFocus);
        connect(step, &QPushButton::clicked, this, [this, i] { emit stepChosen(i); });
        row->addWidget(step);
        m_steps << step;
    }
}

void Trail::show(int current, const QList<bool> &open, const QList<bool> &skipped)
{
    for (int i = 0; i < m_steps.size(); i++) {
        QPushButton *step = m_steps[i];
        QString mark = skipped.value(i) ? QString() : i == current ? QString("● ") : i < current ? QString("✓ ") : QString("○ ");
        step->setText(mark + m_names[i]);
        QFont font = step->font();
        font.setBold(i == current);
        step->setFont(font);
        step->setEnabled(i != current && open.value(i) && !skipped.value(i));
        // The step on show reads as the step on show, not as a button that's off.
        if (i == current) {
            step->setEnabled(true);
            step->setAttribute(Qt::WA_TransparentForMouseEvents);
            step->setFocusPolicy(Qt::NoFocus);
        } else {
            step->setAttribute(Qt::WA_TransparentForMouseEvents, false);
            step->setFocusPolicy(Qt::TabFocus);
        }
    }
}

QString Trail::text() const
{
    QStringList steps;
    for (const QPushButton *step : m_steps) steps << step->text();
    return steps.join(" › ");
}
