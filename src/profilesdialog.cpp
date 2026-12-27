#include "profilesdialog.h"

#include <QApplication>
#include <QDialogButtonBox>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QVBoxLayout>

namespace {

/// Draws a profile's name, then the marker after the name in italics and another color, so the marker
/// doesn't read as part of the name.
class MarkedNames : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QStyleOptionViewItem item = option;
        initStyleOption(&item, index);
        QString name = item.text;
        QString marker = index.data(Qt::UserRole).toString();
        item.text.clear();
        QStyle *style = item.widget ? item.widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &item, painter, item.widget);

        QRect place = style->subElementRect(QStyle::SE_ItemViewItemText, &item, item.widget);
        bool chosen = item.state & QStyle::State_Selected;
        QFontMetrics plain(item.font);
        QString shown = plain.elidedText(name, Qt::ElideRight, place.width());
        painter->save();
        painter->setFont(item.font);
        painter->setPen(item.palette.color(QPalette::Normal, chosen ? QPalette::HighlightedText : QPalette::Text));
        painter->drawText(place, Qt::AlignVCenter | Qt::AlignLeft, shown);
        if (!marker.isEmpty()) {
            QFont italic = item.font;
            italic.setItalic(true);
            int x = place.left() + plain.horizontalAdvance(shown) + plain.horizontalAdvance(' ');
            painter->setFont(italic);
            painter->setPen(item.palette.color(QPalette::Normal, chosen ? QPalette::HighlightedText : QPalette::Link));
            painter->drawText(QRect(x, place.top(), std::max(0, place.right() - x), place.height()),
                Qt::AlignVCenter | Qt::AlignLeft, marker);
        }
        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QSize size = QStyledItemDelegate::sizeHint(option, index);
        QString marker = index.data(Qt::UserRole).toString();
        if (!marker.isEmpty()) {
            QFont italic = option.font;
            italic.setItalic(true);
            size.rwidth() += QFontMetrics(italic).horizontalAdvance(" " + marker);
        }
        return size;
    }
};

} // namespace

ProfilesDialog::ProfilesDialog(const SavedSettings &saved, const Profile &printSettings, const QSet<QString> &unlisted,
    QWidget *parent)
    : QDialog(parent), m_edits(saved), m_printSettings(printSettings), m_list(new QListWidget),
      m_new(new QPushButton("New")), m_duplicate(new QPushButton("Duplicate")), m_delete(new QPushButton("Delete")),
      m_name(new QLineEdit), m_settings(new SettingsControls), m_summary(new Messages(Qt::AlignLeft))
{
    setWindowTitle("Edit profiles");
    auto *window = new QVBoxLayout(this);
    auto *sides = new QHBoxLayout;
    sides->setSpacing(16);
    window->addLayout(sides, 1);

    auto *left = new QVBoxLayout;
    left->addWidget(new QLabel("Profiles"));
    m_list->setMinimumWidth(300);
    m_list->setItemDelegate(new MarkedNames(m_list));
    left->addWidget(m_list, 1);
    auto *listButtons = new QHBoxLayout;
    listButtons->addWidget(m_new);
    listButtons->addWidget(m_duplicate);
    listButtons->addWidget(m_delete);
    left->addLayout(listButtons);
    sides->addLayout(left, 1);

    auto *right = new QVBoxLayout;
    m_settings->setUnlisted(unlisted);
    m_settings->insertRow(0, "Name", m_name);
    right->addWidget(m_settings);
    right->addStretch();
    sides->addLayout(right, 1);

    window->addWidget(m_summary);
    auto *buttons = new QDialogButtonBox;
    m_save = buttons->addButton("Save", QDialogButtonBox::AcceptRole);
    m_cancel = buttons->addButton("Cancel", QDialogButtonBox::RejectRole);
    window->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &ProfilesDialog::reject);

    connect(m_list, &QListWidget::currentRowChanged, this, [this](int) { refresh(); });
    connect(m_name, &QLineEdit::textEdited, this, [this](const QString &name) {
        if (row() < 0) return;
        m_edits.rename(row(), name);
        refreshList();
        refresh();
    });
    connect(m_settings, &SettingsControls::changed, this, [this](const Profile &settings) {
        if (row() < 0) return;
        m_edits.setSettings(row(), settings);
        refreshList();
        refresh();
    });
    connect(m_new, &QPushButton::clicked, this, [this] { choose(m_edits.addNew(m_printSettings)); });
    connect(m_duplicate, &QPushButton::clicked, this, [this] {
        if (row() >= 0) choose(m_edits.duplicate(row()));
    });
    connect(m_delete, &QPushButton::clicked, this, [this] {
        int at = row();
        if (at < 0) return;
        m_edits.remove(at);
        refreshList();
        m_list->setCurrentRow(std::min(at, m_edits.count() - 1));
        refresh();
    });

    refreshList();
    m_list->setCurrentRow(saved.selected >= 0 && saved.selected < m_edits.count() ? saved.selected : 0);
    refresh();
    resize(820, 560);
}

/// Shows a profile just added, with the name ready to type over.
void ProfilesDialog::choose(int index)
{
    refreshList();
    m_list->setCurrentRow(index);
    refresh();
    m_name->setFocus();
    m_name->selectAll();
}

void ProfilesDialog::refreshList()
{
    QSignalBlocker quiet(m_list);
    int at = m_list->currentRow();
    while (m_list->count() > m_edits.count()) delete m_list->takeItem(m_list->count() - 1);
    while (m_list->count() < m_edits.count()) m_list->addItem(QString());
    for (int i = 0; i < m_edits.count(); i++) {
        QListWidgetItem *item = m_list->item(i);
        QString name = m_edits.entries()[size_t(i)].profile.name, marker = m_edits.marker(i);
        item->setText(name);
        item->setData(Qt::UserRole, marker);
        item->setData(Qt::AccessibleTextRole, marker.isEmpty() ? name : name + " " + marker);
    }
    m_list->viewport()->update();
    if (at >= 0 && at < m_edits.count()) m_list->setCurrentRow(at);
}

void ProfilesDialog::refresh()
{
    int at = row();
    bool any = at >= 0 && at < m_edits.count();
    if (any) {
        const Profile &profile = m_edits.entries()[size_t(at)].profile;
        if (m_name->text() != profile.name) m_name->setText(profile.name);
        m_settings->display(profile);
    }
    m_name->setEnabled(any);
    m_settings->setLocked(!any);
    m_duplicate->setEnabled(any);
    m_delete->setEnabled(any && m_edits.count() > 1);

    QString problem = m_edits.problem(at);
    if (problem.isEmpty()) m_summary->setMessage(Message::Plain, m_edits.summary());
    else m_summary->setMessage(Message::Error, problem);
    m_summary->setVisible(!m_summary->isEmpty());
    m_save->setEnabled(m_edits.hasChanges() && problem.isEmpty());
}

void ProfilesDialog::reject()
{
    if (m_edits.hasChanges()) {
        QMessageBox ask(QMessageBox::Question, "Leave without saving?",
            "The changes to the profiles will be discarded.", QMessageBox::NoButton, this);
        QPushButton *discard = ask.addButton("Discard changes", QMessageBox::DestructiveRole);
        QPushButton *keep = ask.addButton("Keep editing", QMessageBox::RejectRole);
        ask.setDefaultButton(keep);
        ask.exec();
        if (ask.clickedButton() != discard) return;
    }
    QDialog::reject();
}
