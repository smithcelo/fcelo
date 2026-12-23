#include "ui/Document.h"

#include "persistence/GlobalLibrary.h"

#include <QUndoCommand>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <future>
#include <thread>

namespace viga::ui {
namespace {
// Os modelos são pequenos: cada comando guarda o estado antes e depois.
class Snapshot : public QUndoCommand {
public:
    Snapshot(Document* d, model::StructuralModel before, model::StructuralModel after, const QString& text)
        : QUndoCommand(text), document_(d), before_(std::move(before)), after_(std::move(after)) {}
    void undo() override { document_->restore(before_); }
    void redo() override { document_->restore(after_); }

private:
    Document* document_;
    model::StructuralModel before_, after_;
};

std::filesystem::path toPath(const QString& s) { return std::filesystem::path(s.toStdU16String()); }
}

Document::Document(QObject* parent) : QObject(parent) {
    project_.model.addExampleLibrary();
    project_.analysis.selfWeight = true;
    project_.analysis.combinations.enabled = true;
    connect(&undo_, &QUndoStack::cleanChanged, this, &Document::changed);
}

// Ao ser destruída, a pilha ainda emite cleanChanged; o painel já não existe.
Document::~Document() { undo_.disconnect(this); }

void Document::select(QSet<int> nodes, QSet<int> elements, QSet<int> loads, QSet<int> supports) {
    if (nodes == nodes_ && elements == elements_ && loads == loads_ && supports == supports_) return;
    nodes_ = std::move(nodes);
    elements_ = std::move(elements);
    loads_ = std::move(loads);
    supports_ = std::move(supports);
    emit selectionChanged();
}

void Document::discardResults() {
    if (!results_ && !overload_ && !spatial_ && !vibration_) return;
    shown_ = kCharacteristic;
    combined_.reset();
    vibration_.reset();
    results_.reset();
    spatial_.reset();
    overload_.reset();
    designs_.clear();
    columns_.clear();
    emit resultsChanged();
}

template <class R>
std::vector<concrete::LoadCase<R>> Document::designCases() const {
    std::vector<concrete::LoadCase<R>> out;
    for (int index : combined_->ultimate()) {
        const auto& analysis = combined_->analyses[static_cast<std::size_t>(index)];
        const R* results = nullptr;
        if constexpr (std::is_same_v<R, solver::Results>) results = analysis.results ? &*analysis.results : nullptr;
        else results = analysis.spatial ? &*analysis.spatial : nullptr;
        const auto& c = combined_->list[static_cast<std::size_t>(index)];
        if (results) out.push_back({results, 1, c.name() + " (" + c.formula() + ")"});
    }
    return out;
}

std::string Document::designBlocked() const {
    if (!combined_) return {};
    for (int index : combined_->ultimate()) {
        const auto& a = combined_->analyses[static_cast<std::size_t>(index)];
        if (a.results || a.spatial) continue;
        const auto& c = combined_->list[static_cast<std::size_t>(index)];
        return "A combinação " + c.name() + " (" + c.formula() + ") não tem resultado: " +
               (a.errors.empty() ? "sem solução." : a.errors.front());
    }
    return {};
}

concrete::ColumnDesign Document::columnFor(const concrete::BeamDetail& detail) const {
    concrete::ColumnDesign none;
    if (const auto blocked = designBlocked(); !blocked.empty()) {
        none.errors.push_back(blocked);
        return none;
    }
    if (combined_ && results_) return concrete::designColumn(project_.model, designCases<solver::Results>(), detail);
    if (combined_ && spatial_) return concrete::designColumn(project_.model, designCases<solver::Results3d>(), detail);
    if (results_) return concrete::designColumn(project_.model, *results_, detail);
    if (spatial_) return concrete::designColumn(project_.model, *spatial_, detail);
    none.errors.push_back("Não há resultados para este pilar: calcule a estrutura.");
    return none;
}

concrete::Design Document::designFor(const concrete::BeamDetail& detail) const {
    concrete::Design none;
    if (const auto blocked = designBlocked(); !blocked.empty()) {
        none.errors.push_back(blocked);
        return none;
    }
    if (combined_ && results_) return concrete::design(project_.model, designCases<solver::Results>(), detail);
    if (combined_ && spatial_) return concrete::design(project_.model, designCases<solver::Results3d>(), detail);
    if (results_) return concrete::design(project_.model, *results_, detail);
    if (spatial_) return concrete::design(project_.model, *spatial_, detail);
    none.errors.push_back("Não há resultados para esta viga: calcule a estrutura.");
    return none;
}

bool Document::showCombination(int index) {
    if (!combined_ || !solved()) return false;
    if (index >= static_cast<int>(combined_->list.size()) || index < kEnvelope) return false;
    if (index >= 0) {
        const auto& a = combined_->analyses[static_cast<std::size_t>(index)];
        if (!a.results && !a.spatial) {
            const auto& c = combined_->list[static_cast<std::size_t>(index)];
            return refuse(c.name() + " não tem resultado: " + (a.errors.empty() ? "sem solução." : a.errors.front()));
        }
    }
    if (index == shown_) return true;
    shown_ = index;
    emit resultsChanged();
    return true;
}

double Document::designDivisor(double gammaF) const {
    if (!combined_) return gammaF;
    if (shown_ == kEnvelope) return 1;
    if (shown_ >= 0 && combined_->list[static_cast<std::size_t>(shown_)].state == solver::LimitState::Ultimate) return 1;
    return project_.analysis.combinations.gammaG;
}

bool Document::analyze() { return analyzeKeeping({}, {}); }

void Document::analyzeAgain(const model::StructuralModel& before, std::map<int, concrete::Design> beams,
                            std::map<int, concrete::ColumnDesign> columns) {
    const auto& now = project_.model.details();
    const auto changed = [&](int id) {
        const auto old = before.details().find(id), current = now.find(id);
        return old == before.details().end() || current == now.end() || !(old->second == current->second);
    };
    std::erase_if(beams, [&](const auto& item) { return changed(item.first); });
    std::erase_if(columns, [&](const auto& item) { return changed(item.first); });
    analyzeKeeping(std::move(beams), std::move(columns));
}

bool Document::analyzeKeeping(std::map<int, concrete::Design> beams, std::map<int, concrete::ColumnDesign> columns) {
    solver::Analysis analysis;
    shown_ = kCharacteristic;
    combined_.reset();
    if (project_.analysis.combinations.enabled) {
        auto all = solver::analyzeCombinations(project_.model, project_.analysis);
        analysis = std::move(all.characteristic);
        all.characteristic = {};
        if (analysis.results || analysis.spatial) combined_ = std::move(all);
    } else {
        analysis = solver::analyze(project_.model, project_.analysis);
    }
    results_ = std::move(analysis.results);
    spatial_ = std::move(analysis.spatial);
    overload_ = std::move(analysis.overload);
    designs_ = std::move(beams);
    columns_ = std::move(columns);
    if (!solved()) designs_.clear(), columns_.clear();
    if (solved()) {
        // Cada viga e cada pilar é independente: um núcleo para cada parte. Os lugares
        // são criados antes, e cada tarefa só escreve nos seus.
        std::vector<std::function<void()>> jobs;
        for (const auto& [id, detail] : project_.model.details()) {
            const auto* what = &detail;
            if (designs_.count(id) || columns_.count(id)) continue;
            if (detail.column)
                jobs.emplace_back([this, what, place = &columns_[id]] { *place = columnFor(*what); });
            else
                jobs.emplace_back([this, what, place = &designs_[id]] { *place = designFor(*what); });
        }
        const std::size_t workers =
            std::min<std::size_t>(std::max(1u, std::thread::hardware_concurrency()), jobs.size());
        std::atomic<std::size_t> next{0};
        std::vector<std::future<void>> running;
        for (std::size_t w = 0; w < workers; ++w)
            running.push_back(std::async(std::launch::async, [&] {
                for (std::size_t i = next++; i < jobs.size(); i = next++) jobs[i]();
            }));
        for (auto& r : running) r.get();
    }
    emit resultsChanged();
    for (const auto& error : analysis.errors)
        emit message(tr("Não calculado: %1").arg(QString::fromStdString(error)));
    if (combined_ && !combined_->failures.empty())
        emit message(tr("%1 combinação(ões) sem resultado. A primeira: %2")
                         .arg(combined_->failures.size())
                         .arg(QString::fromStdString(combined_->failures.front())));
    return solved();
}

bool Document::vibrate(solver::VibrationSettings settings) {
    settings.planar = !project_.model.spatial();
    settings.torsionStiffness = project_.analysis.torsionStiffness;
    settings.physicalNonlinearity = project_.analysis.physicalNonlinearity;
    auto result = solver::vibrate(project_.model, settings);
    for (const auto& error : result.errors)
        emit message(tr("Não calculado: %1").arg(QString::fromStdString(error)));
    if (result.errors.empty()) vibration_ = std::move(result);
    else vibration_.reset();
    emit resultsChanged();
    return vibration_.has_value();
}

const std::vector<slabs::SlabDesign>& Document::slabDesigns() const {
    if (!floors_) {
        const auto& c = project_.analysis.combinations;
        floors_ = c.enabled ? slabs::designSlabs(project_.model, project_.analysis.selfWeight, c.gammaG, c.gammaQ)
                            : slabs::designSlabs(project_.model, project_.analysis.selfWeight);
    }
    return *floors_;
}

bool Document::createSlabs(const model::Slab& model, const QSet<int>& elements, const QSet<int>& nodes) {
    const auto found = slabs::bays(project_.model, std::set<model::ElementId>(elements.begin(), elements.end()),
                                   std::set<model::NodeId>(nodes.begin(), nodes.end()));
    if (found.empty())
        return refuse(elements.isEmpty() && nodes.isEmpty()
                          ? "Não há vão livre: a laje precisa de vigas nos quatro lados, num retângulo nivelado."
                          : "Não há vão livre entre as barras ou nós selecionados.");
    auto next = project_.model;
    for (const auto& corners : found) {
        auto slab = model;
        slab.id = 0;
        slab.corners = corners;
        if (const auto error = next.putSlab(slab)) return refuse(*error);
    }
    if (!commit(next, tr("Lajes"))) return false;
    emit message(tr("%1 laje(s) criada(s).").arg(found.size()));
    return true;
}

bool Document::editSlabs(const QSet<int>& ids, const model::Slab& model) {
    auto next = project_.model;
    for (int id : ids) {
        if (!next.slabs().count(id)) continue;
        auto slab = model;
        slab.id = id;
        slab.corners = next.slabs().at(id).corners;
        if (const auto error = next.putSlab(slab)) return refuse(*error);
    }
    return commit(next, tr("Alterar lajes"));
}

bool Document::removeSlabs(const QSet<int>& ids) {
    auto next = project_.model;
    for (int id : ids) next.removeSlab(id);
    return commit(next, tr("Excluir lajes"));
}

bool Document::applyWind(const actions::WindSettings& settings) {
    const auto wind = actions::computeWind(project_.model, settings);
    if (!wind.errors.empty()) return refuse(wind.errors.front());
    auto next = project_.model;
    const int created = actions::applyWind(next, wind, settings);
    if (settings != project_.wind) project_.wind = settings, settingsModified_ = true;
    if (!commit(next, tr("Vento"))) return false;
    emit changed();
    emit message(tr("Vento: %1 força(s) nos nós, nos sentidos escolhidos.").arg(created));
    return true;
}

bool Document::removeWind() {
    auto next = project_.model;
    actions::Wind nothing;
    nothing.errors.push_back("remover");
    actions::applyWind(next, nothing, project_.wind);
    if (next == project_.model) return refuse("Não há vento criado pelo programa.");
    return commit(next, tr("Remover vento"));
}

bool Document::applyWalls(const QSet<int>& beams, const actions::WallSettings& settings) {
    std::vector<int> ids(beams.begin(), beams.end());
    std::sort(ids.begin(), ids.end());
    auto next = project_.model;
    const auto report = actions::applyWalls(next, ids, settings);
    if (!report.errors.empty()) return refuse(report.errors.front());
    if (!commit(next, tr("Paredes"))) return false;
    emit message(tr("Parede em %1 viga(s): %2 kN no total.")
                     .arg(report.created)
                     .arg(QString::number(report.total / 1000, 'f', 1).replace('.', ',')));
    return true;
}

bool Document::removeWalls(const QSet<int>& beams) {
    auto next = project_.model;
    if (!actions::removeWalls(next, {beams.begin(), beams.end()}))
        return refuse("Não há parede criada pelo programa nessas vigas.");
    return commit(next, tr("Remover paredes"));
}

bool Document::loadShown(const model::Load& load) const {
    const auto action = static_cast<std::size_t>(load.action);
    if (loads_.contains(load.id)) return true;
    if (!hiddenGroups_.isEmpty() &&
        (load.node ? !nodeShown(load.node)
                   : std::none_of(load.segments.begin(), load.segments.end(),
                                  [this](const auto& s) { return elementShown(s.element); })))
        return false;
    if (combined_ && shown_ >= 0) return combined_->list[static_cast<std::size_t>(shown_)].factors[action] != 0;
    if (combined_ && shown_ == kCharacteristic) return combined_->base.factors[action] != 0;
    const bool mirrored = load.action == model::Action::WindXMinus || load.action == model::Action::WindYMinus;
    return !(mirrored && load.origin == model::LoadOrigin::Wind);
}

int Document::putGroup(int id, const QString& name) {
    auto next = project_.model;
    int created = 0;
    if (const auto error = next.putGroup(id, name.trimmed().toStdString(), &created)) {
        refuse(*error);
        return 0;
    }
    commit(next, id ? tr("Renomear grupo") : tr("Criar grupo"));
    return created;
}

int Document::groupWith(const QString& name, const QSet<int>& elements) {
    auto next = project_.model;
    int created = 0;
    auto error = next.putGroup(0, name.trimmed().toStdString(), &created);
    if (!error) error = next.setGroup({elements.begin(), elements.end()}, created);
    if (error) {
        refuse(*error);
        return 0;
    }
    commit(next, tr("Criar grupo"));
    return created;
}

bool Document::removeGroup(int id) {
    auto next = project_.model;
    next.removeGroup(id);
    return commit(next, tr("Excluir grupo"));
}

bool Document::setGroup(const QSet<int>& elements, int group) {
    auto next = project_.model;
    if (const auto error = next.setGroup({elements.begin(), elements.end()}, group)) return refuse(*error);
    return commit(next, tr("Mudar de grupo"));
}

void Document::setHiddenGroups(QSet<int> hidden) {
    if (hidden == hiddenGroups_) return;
    hiddenGroups_ = std::move(hidden);
    shownNodes_.reset();
    // Nada invisível fica selecionado: um Delete não pode apagar o que não se vê.
    QSet<int> nodes = nodes_, elements = elements_, loads = loads_, supports = supports_;
    nodes.removeIf([this](int id) { return !nodeShown(id); });
    elements.removeIf([this](int id) { return !elementShown(id); });
    supports.removeIf([this](int id) { return !nodeShown(id); });
    loads.removeIf([this](int id) {
        const auto& l = project_.model.loads().at(id);
        return l.node ? !nodeShown(l.node)
                      : std::none_of(l.segments.begin(), l.segments.end(),
                                     [this](const auto& s) { return elementShown(s.element); });
    });
    emit visibilityChanged();
    select(nodes, elements, loads, supports);
}

void Document::showOnlyGroup(int id) {
    QSet<int> hidden;
    if (id) hidden.insert(0);
    for (const auto& [other, name] : project_.model.groups())
        if (other != id) hidden.insert(other);
    setHiddenGroups(hidden);
}

bool Document::elementShown(int id) const {
    if (hiddenGroups_.isEmpty()) return true;
    const auto found = project_.model.elements().find(id);
    return found == project_.model.elements().end() || !hiddenGroups_.contains(found->second.group);
}

bool Document::nodeShown(int id) const {
    if (hiddenGroups_.isEmpty()) return true;
    if (!shownNodes_) {
        shownNodes_.emplace();
        QSet<int> joined;
        for (const auto& [element, e] : project_.model.elements()) {
            joined << e.start << e.end;
            if (elementShown(element)) *shownNodes_ << e.start << e.end;
        }
        for (const auto& [node, n] : project_.model.nodes())
            if (!joined.contains(node)) *shownNodes_ << node;
    }
    return shownNodes_->contains(id);
}

bool Document::slabShown(const model::Slab& slab) const {
    if (hiddenGroups_.isEmpty()) return true;
    const auto r = slabs::rectangle(project_.model, slab.corners);
    if (!r) return false;
    for (int edge = 0; edge < 4; ++edge)
        for (int bar : slabs::edgeBars(project_.model, *r, edge))
            if (!elementShown(bar)) return false;
    return true;
}

void Document::restore(const model::StructuralModel& m) {
    // Mudar só os grupos não invalida o cálculo.
    const bool onlyGroups = project_.model.sameExceptGroups(m);
    project_.model = m;
    shownNodes_.reset();
    const auto gone = hiddenGroups_.removeIf([&](int id) { return id && !m.groups().count(id); });
    if (gone) emit visibilityChanged();
    if (onlyGroups) {
        elements_.removeIf([&](int id) { return !elementShown(id); });
        nodes_.removeIf([&](int id) { return !nodeShown(id); });
        emit changed();
        emit selectionChanged();
        return;
    }
    floors_.reset();
    // A seleção é limpa antes de qualquer aviso: quem escuta não pode encontrar
    // um item que já não existe.
    nodes_.removeIf([&](int id) { return !m.nodes().count(id); });
    elements_.removeIf([&](int id) { return !m.elements().count(id); });
    loads_.removeIf([&](int id) { return !m.loads().count(id); });
    supports_.removeIf([&](int id) { return !m.supports().count(id); });
    discardResults();
    emit changed();
    emit selectionChanged();
}

bool Document::commit(const model::StructuralModel& next, const QString& text) {
    if (next == project_.model) return true;
    // O que acaba de ser criado aparece: o grupo dele deixa de estar oculto.
    if (!hiddenGroups_.isEmpty()) {
        auto hidden = hiddenGroups_;
        for (const auto& [id, e] : next.elements())
            if (!project_.model.elements().count(id)) hidden.remove(e.group);
        setHiddenGroups(hidden);
    }
    undo_.push(new Snapshot(this, project_.model, next, text));
    return true;
}

bool Document::refuse(const std::string& reason) {
    emit message(QString::fromStdString(reason));
    return false;
}

bool Document::addNode(double x, double y) {
    auto next = project_.model;
    bool split = false;
    if (const auto host = next.elementContaining(x, y)) {
        split = confirm(tr("O ponto está sobre o elemento %1. Dividir o elemento?").arg(QString::fromStdString(next.elementName(*host))));
        if (!split) return false;
    }
    if (const auto error = next.addNodeAt(x, y, split)) return refuse(*error);
    return commit(next, tr("Inserir nó"));
}

bool Document::addElement(int a, int b) {
    auto next = project_.model;
    if (const auto error = next.addElement(a, b)) return refuse(*error);
    return commit(next, tr("Criar elemento"));
}

bool Document::addNode3d(model::Point3 at) {
    auto next = project_.model;
    bool split = false;
    if (const auto host = next.element3d(at)) {
        split = confirm(tr("O ponto está sobre o elemento %1. Dividir o elemento?").arg(QString::fromStdString(next.elementName(*host))));
        if (!split) return false;
    }
    if (const auto error = next.addNode3d(at, split)) return refuse(*error);
    return commit(next, tr("Inserir nó"));
}

bool Document::addBar(model::Point3 a, model::Point3 b) {
    auto next = project_.model;
    int ends[2] = {0, 0};
    const model::Point3 points[2] = {a, b};
    for (int i = 0; i < 2; ++i) {
        if (const auto node = next.nodeAtPoint(points[i])) {
            ends[i] = *node;
            continue;
        }
        bool split = false;
        if (const auto host = next.element3d(points[i])) {
            split = confirm(tr("O ponto está sobre o elemento %1. Dividir o elemento?").arg(QString::fromStdString(next.elementName(*host))));
            if (!split) return false;
        }
        if (const auto error = next.addNode3d(points[i], split, &ends[i])) return refuse(*error);
    }
    if (const auto error = next.addElement(ends[0], ends[1])) return refuse(*error);
    return commit(next, tr("Criar barra"));
}

bool Document::moveNode3d(int id, model::Point3 to) {
    auto next = project_.model;
    if (const auto error = next.moveNode3d(id, to)) return refuse(*error);
    return commit(next, tr("Mover nó"));
}

bool Document::moveNode(int id, double x) {
    auto next = project_.model;
    if (const auto error = next.moveNode(id, x)) return refuse(*error);
    return commit(next, tr("Mover nó"));
}

bool Document::moveNode(int id, double x, double y) {
    auto next = project_.model;
    if (const auto error = next.moveNodeTo(id, x, y)) return refuse(*error);
    return commit(next, tr("Mover nó"));
}

bool Document::deleteSelection() {
    if (nodes_.isEmpty() && elements_.isEmpty() && loads_.isEmpty() && supports_.isEmpty()) return false;
    auto next = project_.model;
    for (int node : supports_) next.setSupport(node, {});
    next.remove({nodes_.begin(), nodes_.end()}, {elements_.begin(), elements_.end()},
                {loads_.begin(), loads_.end()});
    // Avisa sobre o que some junto sem ter sido selecionado.
    QStringList elements, loads, supports;
    for (const auto& [id, e] : project_.model.elements())
        if (!next.elements().count(id) && !elements_.contains(id)) elements << QString::fromStdString(project_.model.elementName(id));
    for (const auto& [id, l] : project_.model.loads())
        if (!next.loads().count(id) && !loads_.contains(id)) loads << QString("C%1").arg(id);
    for (const auto& [node, support] : project_.model.supports())
        if (!next.supports().count(node) && !supports_.contains(node)) supports << QString("N%1").arg(node);
    QStringList also;
    if (!elements.isEmpty()) also << tr("elemento(s) %1").arg(elements.join(", "));
    if (!loads.isEmpty()) also << tr("carga(s) %1").arg(loads.join(", "));
    if (!supports.isEmpty()) also << tr("apoio(s) em %1").arg(supports.join(", "));
    if (!also.isEmpty() && !confirm(tr("Esta exclusão também remove: %1. Continuar?").arg(also.join("; "))))
        return false;
    return commit(next, tr("Excluir"));
}

model::Point3 Pasting::offset() const {
    if (!distance) return pointed;
    // A distância digitada vale no sentido que o mouse indica; sem indicação,
    // no sentido positivo do eixo travado.
    model::Point3 d = pointed;
    double length = std::hypot(d.x, d.y, d.z);
    if (length <= model::kCoincidence) {
        d = axis == Axis::X ? model::Point3{1, 0, 0} : axis == Axis::Y ? model::Point3{0, 1, 0}
            : axis == Axis::Z ? model::Point3{0, 0, 1} : model::Point3{};
        length = std::hypot(d.x, d.y, d.z);
        if (length == 0) return {};
    }
    const double k = *distance / length;
    return {d.x * k, d.y * k, d.z * k};
}

bool Document::copySelection() {
    model::Selection chosen;
    chosen.nodes.insert(nodes_.begin(), nodes_.end());
    chosen.elements.insert(elements_.begin(), elements_.end());
    chosen.loads.insert(loads_.begin(), loads_.end());
    chosen.supports.insert(supports_.begin(), supports_.end());
    auto fragment = model::copyFragment(project_.model, chosen);
    if (fragment.empty()) return refuse("Selecione o que quer copiar.");
    clipboard_ = std::move(fragment);
    int nodes = 0;
    for (const auto& v : clipboard_->vertices) nodes += v.create;
    QStringList what;
    if (!clipboard_->bars.empty()) what << tr("%1 barra(s)").arg(clipboard_->bars.size());
    if (nodes) what << tr("%1 nó(s)").arg(nodes);
    if (clipboard_->supportCount()) what << tr("%1 apoio(s)").arg(clipboard_->supportCount());
    if (!clipboard_->loads.empty()) what << tr("%1 carga(s)").arg(clipboard_->loads.size());
    emit message(tr("Copiado: %1. Ctrl+V para escolher onde colar.").arg(what.join(", ")));
    return true;
}

bool Document::startPaste() {
    if (!hasClipboard()) return refuse("Nada copiado: selecione e use Ctrl+C.");
    pasting_ = Pasting{};
    emit message(tr("Colar: mova o mouse e confirme com clique ou Enter (Esc cancela). X, Y ou Z travam a direção."));
    emit pasteChanged();
    return true;
}

void Document::cancelPaste() {
    if (!pasting_) return;
    pasting_.reset();
    emit pasteChanged();
}

void Document::editPaste(const std::function<void(Pasting&)>& change) {
    if (!pasting_) return;
    change(*pasting_);
    emit pasteChanged();
}

bool Document::confirmPaste() {
    if (!pasting_ || !clipboard_) return false;
    const model::Point3 offset = pasting_->offset();
    if (std::hypot(offset.x, offset.y, offset.z) <= model::kCoincidence)
        return refuse("Afaste a prévia do original (mova o mouse ou digite a distância).");
    auto next = project_.model;
    const auto report = model::paste(next, *clipboard_, offset, pasting_->copies, pasting_->options);
    QStringList notes;
    if (report.mergedNodes) notes << tr("%1 nó(s) unidos a nós existentes").arg(report.mergedNodes);
    if (report.skippedBars) notes << tr("%1 barra(s) não coladas (já existiam ou se sobrepunham)").arg(report.skippedBars);
    if (report.skippedSupports) notes << tr("%1 apoio(s) não colados").arg(report.skippedSupports);
    if (report.skippedLoads) notes << tr("%1 carga(s) não repetidas").arg(report.skippedLoads);
    for (const auto& p : report.problems) notes << QString::fromStdString(p);
    if (!report.changed()) {
        emit message(tr("Nada foi colado: %1").arg(notes.isEmpty() ? tr("tudo já existe ali.") : notes.join("; ")));
        return false;
    }
    pasting_.reset();
    commit(next, tr("Colar"));
    // O que foi criado fica selecionado, pronto para copiar de novo ou apagar.
    QSet<int> nodes, elements;
    for (int id : report.nodes) nodes.insert(id);
    for (int id : report.elements) elements.insert(id);
    select(nodes, elements);
    emit pasteChanged();
    QString text = tr("Colado: %1 barra(s), %2 nó(s) novo(s), %3 apoio(s), %4 carga(s).")
                       .arg(report.elements.size())
                       .arg(report.nodes.size())
                       .arg(report.supports)
                       .arg(report.loads.size());
    if (report.slabs) text += tr(" %1 laje(s).").arg(report.slabs);
    if (!notes.isEmpty()) text += " " + notes.join("; ") + ".";
    emit message(text);
    return true;
}

bool Document::setSupport(const QSet<int>& nodes, model::Support support) {
    auto next = project_.model;
    for (int node : nodes)
        if (const auto error = next.setSupport(node, support)) return refuse(*error);
    return commit(next, tr("Apoio"));
}

bool Document::setRestraint(const QSet<int>& nodes, bool model::Support::* direction, bool locked) {
    auto next = project_.model;
    for (int node : nodes) {
        auto support = next.supports().count(node) ? next.supports().at(node) : model::Support{};
        support.*direction = locked;
        if (const auto error = next.setSupport(node, support)) return refuse(*error);
    }
    return commit(next, tr("Apoio"));
}

bool Document::setHinge(const QSet<int>& nodes, bool hinge) {
    auto next = project_.model;
    for (int node : nodes)
        if (const auto error = next.setHinge(node, hinge)) return refuse(*error);
    return commit(next, tr("Rótula"));
}

bool Document::rotateSupports(const QSet<int>& nodes) {
    auto next = project_.model;
    bool any = false;
    QStringList now;
    for (int node : nodes) {
        if (!next.supports().count(node)) continue;
        const auto before = next.supports().at(node);
        if (const auto error = next.rotateSupport(node)) return refuse(*error);
        any = true;
        const auto after = next.supports().at(node);
        if (after != before)
            now << tr("N%1 agora trava %2").arg(node).arg(after.ux ? tr("X") : tr("Y"));
    }
    if (!any) return refuse("Selecione um apoio (ou o nó dele) para girar.");
    commit(next, tr("Girar apoio"));
    // Num apoio que trava uma só direção, girar muda o que ele segura: avisa.
    if (!now.isEmpty()) emit message(tr("Apoio girado: %1.").arg(now.join("; ")));
    return true;
}

bool Document::addLoad(model::LoadType type, double x1, double x2, double value) {
    return addLoad(model::Load{0, type, value}, {x1, 0}, {x2, 0});
}

bool Document::addLoad(const model::Load& spec, model::Point a, model::Point b) {
    auto next = project_.model;
    if (const auto error = next.addLoad(spec, a, b)) return refuse(*error);
    return commit(next, tr("Criar carga"));
}

bool Document::moveLoad(int id, double x1, double x2) { return moveLoad(id, {x1, 0}, {x2, 0}); }

bool Document::moveLoad(int id, model::Point a, model::Point b) {
    auto next = project_.model;
    if (const auto error = next.moveLoad(id, a, b)) return refuse(*error);
    return commit(next, tr("Mover carga"));
}

bool Document::addLoadOnNode(const model::Load& spec, int node) {
    auto next = project_.model;
    if (const auto error = next.addLoadOnNode(spec, node)) return refuse(*error);
    return commit(next, tr("Criar carga"));
}

bool Document::addLoadOnElement(const model::Load& spec, int element, double at) {
    auto next = project_.model;
    if (const auto error = next.addLoadOnElement(spec, element, at, at)) return refuse(*error);
    return commit(next, tr("Criar carga"));
}

bool Document::addLoadOnBars(const model::Load& spec, const QSet<int>& elements) {
    auto next = project_.model;
    QList<int> ids(elements.begin(), elements.end());
    std::sort(ids.begin(), ids.end());
    for (int id : ids)
        if (const auto error = next.addLoadOnElement(spec, id, 0, next.length(id))) return refuse(*error);
    return commit(next, tr("Criar carga"));
}

bool Document::addLoad3d(const model::Load& spec, model::Point3 a, model::Point3 b) {
    auto next = project_.model;
    if (const auto error = next.addLoad3d(spec, a, b)) return refuse(*error);
    return commit(next, tr("Criar carga"));
}

bool Document::moveLoad3d(int id, model::Point3 a, model::Point3 b) {
    auto next = project_.model;
    if (const auto error = next.moveLoad3d(id, a, b)) return refuse(*error);
    return commit(next, tr("Mover carga"));
}

bool Document::setRoll(const QSet<int>& elements, double radians) {
    auto next = project_.model;
    for (int id : elements)
        if (const auto error = next.setRoll(id, radians)) return refuse(*error);
    return commit(next, tr("Girar seção"));
}

bool Document::editSelectedLoads(const std::function<void(model::Load&)>& change) {
    auto next = project_.model;
    for (int id : loads_) {
        model::Load load = next.loads().at(id);
        change(load);
        if (const auto error = next.changeLoad(load)) return refuse(*error);
    }
    return commit(next, tr("Carga"));
}

bool Document::setSelectedLoads(std::optional<double> magnitude, std::optional<bool> positive) {
    if (magnitude && !(*magnitude > 0)) return refuse("Informe um valor maior que zero; o sentido é escolhido à parte.");
    return editSelectedLoads([&](model::Load& load) {
        const bool wasUp = load.value != 0 ? load.value > 0 : load.endValue() > 0;
        const bool up = positive ? *positive : wasUp;
        const auto turn = [up](double v) { return up ? std::abs(v) : -std::abs(v); };
        load.value = turn(magnitude ? *magnitude : load.value);
        if (load.valueEnd) load.valueEnd = turn(*load.valueEnd);
    });
}

bool Document::setRelease(const QSet<int>& elements, bool atStart, unsigned bit, bool released) {
    auto next = project_.model;
    for (int id : elements) {
        const auto& e = next.elements().at(id);
        unsigned start = e.releaseStart, end = e.releaseEnd;
        unsigned& side = atStart ? start : end;
        side = released ? side | bit : side & ~bit;
        if (const auto error = next.setReleases(id, start, end)) return refuse(*error);
    }
    return commit(next, tr("Liberação"));
}

bool Document::setDetail(const concrete::BeamDetail& detail) {
    auto next = project_.model;
    if (const auto error = next.setDetail(detail)) return refuse(*error);
    const bool had = solved();
    const auto before = project_.model;
    auto beams = designs_;
    auto columns = columns_;
    if (!commit(next, tr("Detalhamento"))) return false;
    if (had && !solved()) analyzeAgain(before, std::move(beams), std::move(columns));
    return true;
}

bool Document::removeDetail(int id) {
    auto next = project_.model;
    next.removeDetail(id);
    const bool had = solved();
    const auto before = project_.model;
    auto beams = designs_;
    auto columns = columns_;
    if (!commit(next, tr("Remover detalhamento"))) return false;
    if (had && !solved()) analyzeAgain(before, std::move(beams), std::move(columns));
    return true;
}

bool Document::putMaterial(const model::Material& m) {
    auto next = project_.model;
    if (const auto error = next.putMaterial(m)) return refuse(*error);
    const int used = m.id ? project_.model.materialUse(m.id) : 0;
    if (used && next != project_.model &&
        !confirm(tr("Esta alteração afeta %1 elemento(s). Continuar?").arg(used)))
        return false;
    return commit(next, tr("Material"));
}

bool Document::putSection(const model::Section& s) {
    auto next = project_.model;
    if (const auto error = next.putSection(s)) return refuse(*error);
    const int used = s.id ? project_.model.sectionUse(s.id) : 0;
    if (used && next != project_.model &&
        !confirm(tr("Esta alteração afeta %1 elemento(s). Continuar?").arg(used)))
        return false;
    return commit(next, tr("Seção"));
}

bool Document::removeMaterial(int id) {
    auto next = project_.model;
    if (const auto error = next.removeMaterial(id)) return refuse(*error);
    return commit(next, tr("Excluir material"));
}

bool Document::removeSection(int id) {
    auto next = project_.model;
    if (const auto error = next.removeSection(id)) return refuse(*error);
    return commit(next, tr("Excluir seção"));
}

bool Document::assignToSelection(std::optional<int> material, std::optional<int> section) {
    auto next = project_.model;
    if (const auto error = next.assign({elements_.begin(), elements_.end()}, material, section))
        return refuse(*error);
    return commit(next, tr("Propriedades"));
}

bool Document::exportMaterial(int id) {
    try {
        auto library = persistence::loadLibrary(toPath(libraryPath));
        auto item = project_.model.materials().at(id);
        item.id = 0;
        if (const auto error = library.putMaterial(item)) return refuse(*error);
        persistence::saveLibrary(toPath(libraryPath), library);
    } catch (const std::exception& e) {
        return refuse(e.what());
    }
    emit message(tr("Material copiado para a biblioteca global."));
    return true;
}

bool Document::exportSection(int id) {
    try {
        auto library = persistence::loadLibrary(toPath(libraryPath));
        auto item = project_.model.sections().at(id);
        item.id = 0;
        if (const auto error = library.putSection(item)) return refuse(*error);
        persistence::saveLibrary(toPath(libraryPath), library);
    } catch (const std::exception& e) {
        return refuse(e.what());
    }
    emit message(tr("Seção copiada para a biblioteca global."));
    return true;
}

int Document::importLibrary() {
    try {
        const auto library = persistence::loadLibrary(toPath(libraryPath));
        auto next = project_.model;
        int copied = 0;
        // Nomes já existentes no projeto são mantidos como estão.
        for (auto [id, m] : library.materials()) {
            m.id = 0;
            copied += !next.putMaterial(m);
        }
        for (auto [id, s] : library.sections()) {
            s.id = 0;
            copied += !next.putSection(s);
        }
        commit(next, tr("Importar biblioteca"));
        emit message(tr("%1 item(ns) importado(s) da biblioteca global.").arg(copied));
        return copied;
    } catch (const std::exception& e) {
        refuse(e.what());
        return 0;
    }
}

void Document::setSnap(bool enabled, double spacing) {
    if (!(spacing > 0) || (enabled == project_.snap.enabled && spacing == project_.snap.spacing)) return;
    project_.snap = {enabled, spacing};
    settingsModified_ = true;
    emit changed();
}

void Document::setAnalysisOptions(const solver::Options& options) {
    if (options == project_.analysis) return;
    discardResults();
    floors_.reset();
    project_.analysis = options;
    settingsModified_ = true;
    emit analysisChanged();
    emit changed();
}

bool Document::setSpring(const QSet<int>& elements, bool atStart, double stiffness) {
    auto next = project_.model;
    for (int id : elements)
        if (const auto error = next.setSpring(id, atStart, stiffness)) return refuse(*error);
    return commit(next, tr("Ligação semirrígida"));
}

void Document::selectElements(std::optional<bool> vertical) {
    QSet<int> chosen;
    for (const auto& [id, e] : project_.model.elements()) {
        if (!elementShown(id)) continue;
        if (!vertical || (*vertical ? project_.model.vertical(id) : project_.model.level(id))) chosen.insert(id);
    }
    select({}, chosen);
}

void Document::reset() {
    discardResults();
    cancelPaste();
    clipboard_.reset();  // materiais e seções são deste projeto
    project_ = {};
    project_.model.addExampleLibrary();
    project_.analysis.selfWeight = true;  // projeto novo já considera o peso próprio
    project_.analysis.combinations.enabled = true;  // e dimensiona pelas combinações
    path_.clear();
    hiddenGroups_.clear();
    shownNodes_.reset();
    emit visibilityChanged();
    floors_.reset();
    settingsModified_ = false;
    undo_.clear();
    nodes_.clear();
    elements_.clear();
    loads_.clear();
    supports_.clear();
    emit analysisChanged();
    emit changed();
    emit selectionChanged();
}

bool Document::open(const QString& path) {
    try {
        auto loaded = persistence::load(toPath(path));
        reset();
        project_ = std::move(loaded);
        shownNodes_.reset();
        floors_.reset();
        path_ = path;
        emit analysisChanged();
        emit changed();
        emit selectionChanged();
        if (!project_.analysis.combinations.enabled && !project_.model.loads().empty())
            emit message(tr("Este projeto está sem combinações de ações: todas as cargas atuam juntas. Para usá-las, "
                            "ligue em Analisar > Ações e combinações."));
        return true;
    } catch (const std::exception& e) {
        return refuse(e.what());
    }
}

bool Document::save(const QString& path) {
    try {
        persistence::save(toPath(path), project_);
    } catch (const std::exception& e) {
        return refuse(e.what());
    }
    path_ = path;
    settingsModified_ = false;
    undo_.setClean();
    emit changed();
    return true;
}
}
