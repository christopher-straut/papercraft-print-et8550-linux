#pragma once

#include <QList>
#include <QStringList>
#include <QWidget>

class QPushButton;

/// The steps across the top of the window, read left to right: the step on show marked, the steps
/// before it ticked. A step that can be gone to is a button.
class Trail : public QWidget {
    Q_OBJECT
    friend class WindowCheck;

public:
    explicit Trail(const QStringList &steps, QWidget *parent = nullptr);

    /// Marks the step on show. open says which steps can be gone to, and skipped which ones the open file
    /// doesn't have.
    void show(int current, const QList<bool> &open, const QList<bool> &skipped);
    /// What the trail says, as "✓ File › ● Layout › ○ Print settings › ○ Print": for the checks.
    QString text() const;

signals:
    void stepChosen(int step);

private:
    QList<QPushButton *> m_steps;
    QStringList m_names;
};
