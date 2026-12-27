#include "plan.h"

#include "commands.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <algorithm>

PrintPlan::PrintPlan(int pageCount, const Profile &paper) : m_pageCount(std::max(0, pageCount))
{
    m_papers = {paper.copy("")};
    for (int page = 1; page <= m_pageCount; page++) m_sheets.append({page, 0});
}

void PrintPlan::setCopies(int copies)
{
    copies = std::clamp(copies, 1, 99);
    if (copies != m_copies) m_copiesSent.clear();
    m_copies = copies;
}

void PrintPlan::setCopiesSent(int page, int copies)
{
    copies = std::clamp(copies, 0, m_copies - 1);
    if (copies > 0) m_copiesSent.insert(page, copies);
    else m_copiesSent.remove(page);
}

void PrintPlan::setShrinks(bool shrinks)
{
    if (shrinks != m_shrinks) m_copiesSent.clear();
    m_shrinks = shrinks;
}

// ---- Layout

QList<int> PrintPlan::pages() const
{
    QList<int> pages;
    for (const SheetOfPaper &sheet : m_sheets) pages << sheet.pages();
    return pages;
}

QList<int> PrintPlan::leftOut() const
{
    QList<int> pages;
    for (int page = 1; page <= m_pageCount; page++)
        if (!isPrinting(page)) pages << page;
    return pages;
}

int PrintPlan::sheetOf(int page) const
{
    for (int i = 0; i < m_sheets.size(); i++)
        if (m_sheets[i].front == page || m_sheets[i].back == page) return i;
    return -1;
}

Sides PrintPlan::sides() const
{
    Sides sides;
    for (const SheetOfPaper &sheet : m_sheets) {
        if (!sheet.twoSided()) continue;
        sides.insert(sheet.front, sheet.back);
        sides.insert(sheet.back, sheet.front);
    }
    return sides;
}

bool PrintPlan::hasTwoSided(int index) const
{
    return std::any_of(m_sheets.begin(), m_sheets.end(),
        [&](const SheetOfPaper &sheet) { return sheet.twoSided() && paperOf(sheet.front) == index; });
}

Profile PrintPlan::printsWith(int index) const
{
    Profile settings = m_papers[index];
    if (hasTwoSided(index) && !Et8550::isThick(settings.paper)) settings.source = Et8550::RearFeed;
    return settings;
}

bool PrintPlan::canPutNextOnBack(int sheet) const
{
    return sheet >= 0 && sheet < m_sheets.size() && !m_sheets[sheet].twoSided() && m_sheets[sheet].front < m_pageCount;
}

void PrintPlan::putNextOnBack(int sheet)
{
    if (!canPutNextOnBack(sheet)) return;
    int page = m_sheets[sheet].front + 1;
    // The page is a front where it prints now: its own front would be this sheet's, printed on one side.
    int at = sheetOf(page);
    if (at >= 0 && m_sheets[at].twoSided()) {
        m_sheets[at] = {m_sheets[at].back, 0};
    } else if (at >= 0) {
        m_sheets.removeAt(at);
        if (at < sheet) sheet--;
    } else {
        m_states.remove(page);
    }
    m_sheets[sheet].back = page;
    reprintBacks();
    orderPapers();
}

void PrintPlan::giveBackItsOwnSheet(int sheet)
{
    if (sheet < 0 || sheet >= m_sheets.size() || !m_sheets[sheet].twoSided()) return;
    int back = m_sheets[sheet].back;
    m_sheets[sheet].back = 0;
    m_sheets.insert(sheet + 1, {back, 0});
}

bool PrintPlan::canMove(int sheet, int by) const
{
    return sheet >= 0 && sheet < m_sheets.size() && by != 0 && sheet + by >= 0 && sheet + by < m_sheets.size();
}

void PrintPlan::move(int sheet, int by)
{
    if (!canMove(sheet, by)) return;
    m_sheets.move(sheet, sheet + by);
    orderPapers();
}

void PrintPlan::leaveOut(int sheet)
{
    if (!canLeaveOut(sheet)) return;
    m_sheets.removeAt(sheet);
    orderPapers();
}

void PrintPlan::putBack(int page)
{
    if (page < 1 || page > m_pageCount || isPrinting(page)) return;
    auto later = std::find_if(m_sheets.begin(), m_sheets.end(), [&](const SheetOfPaper &sheet) { return sheet.front > page; });
    m_sheets.insert(later, {page, 0});
    m_states.remove(page);
    orderPapers();
}

void PrintPlan::everyPageOnBothSides()
{
    QList<int> order = pages();
    QList<SheetOfPaper> sheets;
    for (int i = 0; i < order.size(); i++) {
        if (i + 1 < order.size() && order[i + 1] == order[i] + 1) {
            sheets.append({order[i], order[i + 1]});
            i++;
        } else {
            sheets.append({order[i], 0});
        }
    }
    m_sheets = sheets;
    reprintBacks();
    orderPapers();
}

void PrintPlan::reprintBacks()
{
    for (const SheetOfPaper &sheet : m_sheets)
        if (sheet.twoSided() && state(sheet.front) == State::ToDo && state(sheet.back) == State::Done) setState(sheet.back, State::ToDo);
}

void PrintPlan::everyPageOnOneSide()
{
    QList<SheetOfPaper> sheets;
    for (int page : pages()) sheets.append({page, 0});
    m_sheets = sheets;
}

bool PrintPlan::anyTwoSided() const
{
    return std::any_of(m_sheets.begin(), m_sheets.end(), [](const SheetOfPaper &sheet) { return sheet.twoSided(); });
}

bool PrintPlan::isEveryPageOnBothSides() const
{
    PrintPlan both = *this;
    both.everyPageOnBothSides();
    return both.m_sheets == m_sheets;
}

// ---- Steps and progress

QList<PrintPlan::Step> PrintPlan::steps() const
{
    QList<Step> steps;
    for (int i = 0; i < m_sheets.size(); i++) {
        const SheetOfPaper &sheet = m_sheets[i];
        for (int page : sheet.pages()) steps.append({page, page == sheet.back, sheet.twoSided(), i, paperOf(page), state(page)});
    }
    return steps;
}

QList<PrintPlan::Run> PrintPlan::runs() const
{
    QList<Run> runs;
    QList<Step> all = steps();
    for (int i = 0; i < all.size(); i++) {
        bool joins = i > 0 && !all[i].twoSided && !all[i - 1].twoSided && all[i - 1].paper == all[i].paper;
        if (joins) runs.last().count++;
        else runs.append({i, 1});
    }
    return runs;
}

std::optional<int> PrintPlan::currentRun() const
{
    QList<Run> all = runs();
    for (int i = 0; i < all.size(); i++)
        if (!toDo(all[i]).isEmpty()) return i;
    return std::nullopt;
}

QList<PrintPlan::Step> PrintPlan::toDo(const Run &run) const
{
    QList<Step> all = steps(), waiting;
    for (int i = run.first; i < run.first + run.count && i < all.size(); i++)
        if (all[i].state == State::ToDo) waiting << all[i];
    return waiting;
}

PrintPlan::State PrintPlan::state(int page) const { return m_states.value(page, State::ToDo); }

void PrintPlan::setState(int page, State state)
{
    if (page < 1 || page > m_pageCount) return;
    m_copiesSent.remove(page);
    if (state == State::ToDo) m_states.remove(page);
    else m_states.insert(page, state);
}

void PrintPlan::reprintFronts(int paper)
{
    for (const SheetOfPaper &sheet : m_sheets) {
        if (!sheet.twoSided() || (paper >= 0 && paperOf(sheet.front) != paper)) continue;
        if (state(sheet.front) != State::Done || state(sheet.back) != State::ToDo) continue;
        setState(sheet.front, State::ToDo);
        setState(sheet.back, State::ToDo);
    }
}

void PrintPlan::startOver()
{
    m_states.clear();
    m_copiesSent.clear();
}

bool PrintPlan::hasStarted() const
{
    QList<int> all = pages();
    return std::any_of(all.begin(), all.end(), [&](int page) { return state(page) == State::Done; });
}

bool PrintPlan::isFinished() const
{
    QList<int> all = pages();
    return !all.isEmpty() && std::none_of(all.begin(), all.end(), [&](int page) { return state(page) == State::ToDo; });
}

// ---- Print settings

int PrintPlan::groupCount() const
{
    QSet<int> used;
    for (int page : pages()) used.insert(paperOf(page));
    return int(used.size());
}

QList<int> PrintPlan::pagesOn(int paper) const
{
    QList<int> on;
    for (int page : pages())
        if (paperOf(page) == paper) on << page;
    return on;
}

void PrintPlan::setPaper(int index, const Profile &settings)
{
    if (index < 0 || index >= m_papers.size()) return;
    if (!m_papers[index].sameSettings(settings)) m_copiesSent.clear();
    m_papers[index] = settings.copy("");
}

int PrintPlan::setPaperOf(const QList<int> &pages, const Profile &settings)
{
    m_papers << settings.copy("");
    int index = int(m_papers.size()) - 1;
    Sides other = sides();
    for (int page : pages) {
        if (page < 1 || page > m_pageCount) continue;
        m_paperOf.insert(page, index);
        if (other.contains(page)) m_paperOf.insert(other.value(page), index);
    }
    return orderPapers().value(index, -1);
}

void PrintPlan::setOnePaper(const Profile &settings)
{
    m_papers = {settings.copy("")};
    m_paperOf.clear();
}

int PrintPlan::joinSamePapers(int keep)
{
    QList<int> to(m_papers.size(), -1), firsts;
    for (int i = 0; i < m_papers.size(); i++) {
        if (i != keep)
            for (int first : firsts)
                if (first != keep && m_papers[first].sameSettings(m_papers[i])) {
                    to[i] = to[first];
                    break;
                }
        if (to[i] < 0) {
            to[i] = int(firsts.size());
            firsts << i;
        }
    }
    renumberPapers(to, int(firsts.size()));
    QList<int> order = orderPapers();
    return keep >= 0 && keep < to.size() ? order.value(to[keep], -1) : -1;
}

QList<int> PrintPlan::orderPapers()
{
    for (const SheetOfPaper &sheet : m_sheets)
        if (sheet.twoSided()) {
            if (int front = paperOf(sheet.front)) m_paperOf.insert(sheet.back, front);
            else m_paperOf.remove(sheet.back);
        }
    QList<int> to(m_papers.size(), -1);
    int count = 0;
    for (const QList<int> &pages : {this->pages(), leftOut()})
        for (int page : pages)
            if (to[paperOf(page)] < 0) to[paperOf(page)] = count++;
    if (count == 0) to[0] = count++;
    renumberPapers(to, count);
    return to;
}

void PrintPlan::renumberPapers(const QList<int> &to, int count)
{
    QList<Profile> papers(count);
    QList<bool> filled(count, false);
    for (int i = 0; i < m_papers.size(); i++) {
        if (to[i] < 0 || filled[to[i]]) continue;
        papers[to[i]] = m_papers[i];
        filled[to[i]] = true;
    }
    QHash<int, int> paperOf;
    for (int page = 1; page <= m_pageCount; page++) {
        int index = std::max(0, to[this->paperOf(page)]);
        if (index != 0) paperOf.insert(page, index);
    }
    m_papers = papers;
    m_paperOf = paperOf;
}

// ---- Saving

namespace {

QString stateName(PrintPlan::State state) { return state == PrintPlan::State::Done ? "Done" : "Skipped"; }

} // namespace

QJsonObject PrintPlan::toJson() const
{
    QJsonArray sheets, papers;
    for (const SheetOfPaper &sheet : m_sheets) {
        QJsonArray pages;
        for (int page : sheet.pages()) pages.append(page);
        sheets.append(pages);
    }
    for (const Profile &paper : m_papers) papers.append(profileToJson(paper));
    QJsonObject states, paperOf;
    for (auto it = m_states.begin(); it != m_states.end(); ++it) states.insert(QString::number(it.key()), stateName(it.value()));
    for (auto it = m_paperOf.begin(); it != m_paperOf.end(); ++it) paperOf.insert(QString::number(it.key()), it.value());
    return {
        {"PageCount", m_pageCount},
        {"Copies", m_copies},
        {"Shrink", m_shrinks},
        {"Sheets", sheets},
        {"States", states},
        {"Papers", papers},
        {"PaperOf", paperOf},
    };
}

std::optional<PrintPlan> PrintPlan::fromJson(const QJsonObject &json, int pageCount)
{
    if (json.value("PageCount").toInt() != pageCount || pageCount < 1) return std::nullopt;
    PrintPlan plan;
    plan.m_pageCount = pageCount;
    plan.m_copies = std::clamp(json.value("Copies").toInt(1), 1, 99);
    plan.m_shrinks = json.value("Shrink").toBool();
    QSet<int> seen;
    for (const QJsonValue &value : json.value("Sheets").toArray()) {
        QJsonArray pages = value.toArray();
        if (pages.isEmpty() || pages.size() > 2) return std::nullopt;
        SheetOfPaper sheet{pages[0].toInt(), pages.size() == 2 ? pages[1].toInt() : 0};
        if (sheet.front < 1 || sheet.front > pageCount || (sheet.back && sheet.back != sheet.front + 1)) return std::nullopt;
        for (int page : sheet.pages()) {
            if (page > pageCount || seen.contains(page)) return std::nullopt;
            seen.insert(page);
        }
        plan.m_sheets << sheet;
    }
    if (plan.m_sheets.isEmpty()) return std::nullopt;
    const QJsonObject states = json.value("States").toObject();
    for (auto it = states.begin(); it != states.end(); ++it) {
        int page = it.key().toInt();
        if (page < 1 || page > pageCount) return std::nullopt;
        QString state = it.value().toString();
        if (state == "Done") plan.m_states.insert(page, State::Done);
        else if (state == "Skipped") plan.m_states.insert(page, State::Skipped);
        else return std::nullopt;
    }
    plan.m_papers.clear();
    for (const QJsonValue &value : json.value("Papers").toArray()) {
        Profile paper = profileFromJson(value.toObject());
        paper.repair();
        plan.m_papers << paper;
    }
    if (plan.m_papers.isEmpty()) return std::nullopt;
    const QJsonObject paperOf = json.value("PaperOf").toObject();
    for (auto it = paperOf.begin(); it != paperOf.end(); ++it) {
        int page = it.key().toInt(), paper = it.value().toInt(-1);
        if (page < 1 || page > pageCount || paper < 0 || paper >= plan.m_papers.size()) return std::nullopt;
        if (paper != 0) plan.m_paperOf.insert(page, paper);
    }
    // The two sides of a sheet of paper print with the same settings.
    for (const SheetOfPaper &sheet : plan.m_sheets)
        if (sheet.twoSided() && plan.paperOf(sheet.back) != plan.paperOf(sheet.front)) return std::nullopt;
    plan.joinSamePapers();
    return plan;
}

namespace PlanFile {

namespace {

/// The plans kept, by file.
QJsonObject readAll()
{
    QFile saved(path());
    if (!saved.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(saved.readAll()).object().value("Plans").toObject();
}

void writeAll(const QJsonObject &plans)
{
    if (plans.isEmpty()) {
        QFile::remove(path());
        return;
    }
    QDir().mkpath(QFileInfo(path()).absolutePath());
    QSaveFile saved(path());
    QJsonObject json{{"Plans", plans}};
    if (!saved.open(QIODevice::WriteOnly) || saved.write(QJsonDocument(json).toJson(QJsonDocument::Indented)) < 0 || !saved.commit())
        throw PrintProblem(QString("The printing plan could not be saved. %1").arg(saved.errorString()));
}

} // namespace

QString path()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/papercraft-print-et8550/plan.json";
}

void save(const QString &file, const QDateTime &written, const PrintPlan &plan)
{
    QJsonObject plans = readAll();
    // A file that's gone has nothing left to print.
    for (const QString &other : plans.keys())
        if (other != file && !QFileInfo::exists(other)) plans.remove(other);
    plans.insert(file, QJsonObject{
                           {"Written", written.toUTC().toString(Qt::ISODateWithMs)},
                           {"Plan", plan.toJson()},
                       });
    writeAll(plans);
}

std::optional<PrintPlan> load(const QString &file, const QDateTime &written, int pageCount)
{
    QJsonObject json = readAll().value(file).toObject();
    if (json.isEmpty()) return std::nullopt;
    QDateTime when = QDateTime::fromString(json.value("Written").toString(), Qt::ISODateWithMs);
    if (!when.isValid() || when.toUTC() != written.toUTC()) return std::nullopt;
    std::optional<PrintPlan> plan = PrintPlan::fromJson(json.value("Plan").toObject(), pageCount);
    if (!plan || !plan->hasStarted() || plan->isFinished()) return std::nullopt;
    return plan;
}

void clear() { QFile::remove(path()); }

void forget(const QString &file)
{
    QJsonObject plans = readAll();
    if (!plans.contains(file)) return;
    plans.remove(file);
    writeAll(plans);
}

} // namespace PlanFile
