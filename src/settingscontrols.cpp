#include "settingscontrols.h"

#include <QEvent>
#include <QFormLayout>
#include <QLabel>
#include <QListView>
#include <QStandardItemModel>

namespace {

template <typename List>
int indexOf(const List &choices, const QString &code)
{
    auto found = std::find_if(choices.begin(), choices.end(), [&](const auto &choice) { return choice.code == code; });
    return found == choices.end() ? -1 : int(found - choices.begin());
}

/// Turns off each choice the printer's driver doesn't list at all, and says why.
template <typename List>
void turnOffUnlisted(QComboBox *options, const List &choices, const QString &option, const QString &setting,
    const QSet<QString> &unlisted)
{
    auto *model = qobject_cast<QStandardItemModel *>(options->model());
    for (int i = 0; i < int(choices.size()); i++) {
        const QString &code = choices[size_t(i)].code;
        bool off = unlisted.contains(option + "=" + code)
            && (option != "PageSize" || unlisted.contains("PageSize=T" + code));
        if (model) model->item(i)->setEnabled(!off);
        options->setItemData(i, off ? QVariant(QString("Epson's driver for the chosen printer doesn't list this %1.").arg(setting))
                                    : QVariant(), Qt::ToolTipRole);
    }
}

/// Turns off each paper source that doesn't hold this size of paper, and says why.
void turnOffTooSmall(QComboBox *options, const PaperSize &size)
{
    auto *model = qobject_cast<QStandardItemModel *>(options->model());
    const std::vector<Choice> &sources = Et8550::sources();
    for (int i = 0; i < int(sources.size()); i++) {
        if (Et8550::holds(sources[size_t(i)].code, size.code)) continue;
        if (model) model->item(i)->setEnabled(false);
        options->setItemData(i, QString("%1 is too small for %2 paper.").arg(sources[size_t(i)].name, size.name), Qt::ToolTipRole);
    }
}

class WheelFilter : public QObject {
public:
    using QObject::QObject;

    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() != QEvent::Wheel) return false;
        event->ignore();  // goes on to the column
        return true;
    }
};

} // namespace

void leaveWheelToColumn(QComboBox *list) { list->installEventFilter(new WheelFilter(list)); }

SettingsControls::SettingsControls(QWidget *parent)
    : QWidget(parent), m_form(new QFormLayout(this)), m_paper(new QComboBox), m_size(new QComboBox),
      m_borderless(new QCheckBox("Borderless")), m_source(new QComboBox), m_ink(new QComboBox)
{
    m_form->setContentsMargins(0, 0, 0, 0);
    m_form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_form->setRowWrapPolicy(QFormLayout::DontWrapRows);
    auto add = [&](const QString &name, QWidget *control) { m_form->addRow(name, control); };
    for (QComboBox *list : {m_paper, m_size, m_source, m_ink}) {
        list->setSizeAdjustPolicy(QComboBox::AdjustToContents);
        leaveWheelToColumn(list);
    }
    m_borderless->setToolTip("On: printing reaches the edges of the paper.\n"
                             "Off: the outer 1/8 inch of the paper stays white.\n"
                             "Thick paper can't be printed borderless, and its bottom 3/4 inch stays white.");
    add("Paper type", m_paper);
    add("Paper size", m_size);
    m_form->addRow(QString(), m_borderless);
    add("Paper source", m_source);
    add("Ink", m_ink);
    for (const Choice &choice : Et8550::papers()) m_paper->addItem(choice.name);
    for (const PaperSize &choice : Et8550::sizes()) m_size->addItem(choice.name);
    for (const Choice &choice : Et8550::sources()) m_source->addItem(choice.name);
    // Thick paper's slot shows only for thick paper, when the list is off: it's never a choice. The list is
    // as wide as the slot's name all the same, so the column doesn't change width with the paper type.
    m_source->addItem(Et8550::thickSource().name);
    int slot = int(Et8550::sources().size());
    if (auto *model = qobject_cast<QStandardItemModel *>(m_source->model())) model->item(slot)->setEnabled(false);
    if (auto *view = qobject_cast<QListView *>(m_source->view())) view->setRowHidden(slot, true);
    for (const Choice &choice : Et8550::inks()) m_ink->addItem(choice.name);

    connect(m_paper, &QComboBox::activated, this,
        [this](int index) { change([&](Profile &p) { p.paper = Et8550::papers()[size_t(index)].code; }); });
    connect(m_size, &QComboBox::activated, this,
        [this](int index) { change([&](Profile &p) { p.size = Et8550::sizes()[size_t(index)].code; }); });
    connect(m_borderless, &QCheckBox::toggled, this, [this](bool on) { change([&](Profile &p) { p.borderless = on; }); });
    connect(m_source, &QComboBox::activated, this, [this](int index) {
        if (index < 0 || index >= int(Et8550::sources().size())) return;
        change([&](Profile &p) { p.source = Et8550::sources()[size_t(index)].code; });
    });
    connect(m_ink, &QComboBox::activated, this,
        [this](int index) { change([&](Profile &p) { p.ink = Et8550::inks()[size_t(index)].code; }); });
}

void SettingsControls::insertRow(int row, const QString &name, QWidget *control) { m_form->insertRow(row, name, control); }

void SettingsControls::addBelowBorderless(QWidget *control) { addBelow(m_borderless, control); }

void SettingsControls::addBelow(QWidget *above, QWidget *control)
{
    int row = -1;
    QFormLayout::ItemRole role;
    m_form->getWidgetPosition(above, &row, &role);
    m_form->insertRow(row + 1, QString(), control);
}

void SettingsControls::setRowVisible(QWidget *control, bool visible) { m_form->setRowVisible(control, visible); }

void SettingsControls::display(const Profile &settings)
{
    m_shown = settings.copy(settings.name);
    refresh();
}

void SettingsControls::setUnlisted(const QSet<QString> &unlisted)
{
    m_unlisted = unlisted;
    refresh();
}

void SettingsControls::setLocked(bool locked)
{
    m_locked = locked;
    refresh();
}

void SettingsControls::setBothSides(bool bothSides)
{
    m_bothSides = bothSides;
    refresh();
}

void SettingsControls::change(const std::function<void(Profile &)> &how)
{
    Profile next = m_shown;
    how(next);
    next.repair();
    m_shown = next;
    refresh();
    emit changed(next);
}

void SettingsControls::refresh()
{
    QSignalBlocker quiet(m_borderless);
    m_paper->setCurrentIndex(indexOf(Et8550::papers(), m_shown.paper));
    m_size->setCurrentIndex(indexOf(Et8550::sizes(), m_shown.size));
    m_borderless->setChecked(m_shown.borderless);
    bool thick = Et8550::isThick(m_shown.paper);
    m_source->setCurrentIndex(thick ? int(Et8550::sources().size()) : indexOf(Et8550::sources(), m_bothSides ? Et8550::RearFeed : m_shown.source));
    m_ink->setCurrentIndex(indexOf(Et8550::inks(), m_shown.ink));
    for (QWidget *control : std::initializer_list<QWidget *>{m_paper, m_size, m_ink}) control->setEnabled(!m_locked);
    m_borderless->setEnabled(!m_locked && !thick);
    m_source->setEnabled(!m_locked && !thick && !m_bothSides);
    m_source->setToolTip(thick     ? "Thick paper always goes in the rear paper feed slot."
                         : m_bothSides ? "Paper to print on both sides always goes in the rear paper feed."
                                       : "");
    turnOffUnlisted(m_paper, Et8550::papers(), "MediaType", "paper type", m_unlisted);
    turnOffUnlisted(m_size, Et8550::sizes(), "PageSize", "paper size", m_unlisted);
    turnOffUnlisted(m_source, Et8550::sources(), "InputSlot", "paper source", m_unlisted);
    if (int size = indexOf(Et8550::sizes(), m_shown.size); size >= 0) turnOffTooSmall(m_source, Et8550::sizes()[size_t(size)]);
    turnOffUnlisted(m_ink, Et8550::inks(), "Ink", "ink setting", m_unlisted);
}
