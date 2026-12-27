#pragma once

#include <QList>
#include <QString>
#include <QWidget>

class QVBoxLayout;

/// A line for the person to read, and what kind of line it is.
struct Message {
    enum Kind {
        /// Nothing can be opened or printed until something is fixed.
        Error,
        /// The print will come out, but maybe not as the person wants.
        Warning,
        /// The print will come out as intended; the line says something about it.
        Note,
        /// Progress, or what was done: no icon.
        Plain,
    };
    Kind kind = Plain;
    QString text;

    bool operator==(const Message &) const = default;
};

/// Lines that each show their kind by the desktop's icon and a color, one line to a row. Errors come
/// first, then warnings, then notes, then plain lines; lines of one kind keep their order.
class Messages : public QWidget {
    Q_OBJECT

public:
    /// alignment: Qt::AlignLeft or Qt::AlignHCenter, for every line.
    explicit Messages(Qt::Alignment alignment = Qt::AlignLeft, QWidget *parent = nullptr);

    void setMessages(QList<Message> messages);
    void setMessage(Message::Kind kind, const QString &text);
    void clear() { setMessages({}); }
    /// The lines in the order shown.
    const QList<Message> &messages() const { return m_messages; }
    bool isEmpty() const { return m_messages.isEmpty(); }

    /// The lines, one to a line, each after the name of its kind in brackets: for the checks.
    QString text() const;

    /// The kind's name as a screen reader says it: Error, Warning, Note, or nothing for a plain line.
    static QString nameOf(Message::Kind kind);
    /// The text color for a kind of line against these colors: red for errors, amber for warnings.
    static QColor colorOf(Message::Kind kind, const QPalette &colors);
    /// The desktop's icon for a kind of line; none for a plain line.
    static QIcon iconOf(Message::Kind kind, const QWidget *for_);

protected:
    bool event(QEvent *event) override;
    void changeEvent(QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void build();
    /// Asks for the height the wrapped lines need at the present width: the layouts around don't ask
    /// how tall wrapped text gets.
    void fitHeight();

    Qt::Alignment m_alignment;
    QVBoxLayout *m_rows;
    QList<Message> m_messages;
};
