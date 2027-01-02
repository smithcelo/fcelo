#include "core/building/Carry.h"
#include "core/sections/Folded.h"
#include "core/steel/Bracing.h"
#include "core/steel/Catalog.h"
#include "core/foundations/Starters.h"
#include "ui/Document.h"

#include "core/actions/ShedWind.h"

#include "core/concrete/Node.h"

#include "core/materials/Material.h"

#include "core/materials/Presets.h"
#include "core/solver/Joints.h"
#include "core/units/Number.h"
#include "persistence/GlobalLibrary.h"
#include "ui/PresetItems.h"

#include <QDir>
#include <QFileInfo>
#include <QUndoCommand>
#include <atomic>
#include <chrono>
#include <cmath>
#include <numbers>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <future>
#include <thread>
#include <tuple>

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

// O vento que acompanha uma mudança do modelo, para o desfazer levar os dois.
class WindChange : public QUndoCommand {
public:
    WindChange(Document* d, actions::WindSettings before, actions::WindSettings after) : document_(d), before_(std::move(before)), after_(std::move(after)) {}
    void undo() override { document_->restoreWind(before_); }
    void redo() override { document_->restoreWind(after_); }

private:
    Document* document_;
    actions::WindSettings before_, after_;
};

std::filesystem::path toPath(const QString& s) { return std::filesystem::path(s.toStdU16String()); }
}

Document::Document(QObject* parent) : QObject(parent) {
    project_.model.addExampleLibrary();
    project_.analysis.selfWeight = true;
    project_.analysis.combinations.enabled = true;
    project_.analysis.diaphragm = true;
    project_.analysis.slabEdgeSteel = true;
    project_.analysis.soil = false;
    connect(&undo_, &QUndoStack::cleanChanged, this, &Document::changed);
}

// Ao ser destruída, a pilha ainda emite cleanChanged; o painel já não existe.
Document::~Document() { undo_.disconnect(this); }

void Document::select(QSet<int> nodes, QSet<int> elements, QSet<int> loads, QSet<int> supports) {
    if (nodes == nodes_ && elements == elements_ && loads == loads_ && supports == supports_ && slabs_.isEmpty() &&
        footings_.isEmpty() && stairs_.isEmpty() && works_.isEmpty())
        return;
    slabs_.clear();
    footings_.clear();
    stairs_.clear();
    works_.clear();
    nodes_ = std::move(nodes);
    elements_ = std::move(elements);
    loads_ = std::move(loads);
    supports_ = std::move(supports);
    emit selectionChanged();
}

void Document::selectSlabs(const QSet<int>& ids) {
    if (ids.isEmpty()) return clearSelection();
    if (ids == slabs_) return;
    nodes_.clear(), elements_.clear(), loads_.clear(), supports_.clear(), footings_.clear(), stairs_.clear(), works_.clear();
    slabs_ = ids;
    emit selectionChanged();
}

void Document::selectFootings(const QSet<int>& ids) {
    if (ids.isEmpty()) return clearSelection();
    if (ids == footings_) return;
    nodes_.clear(), elements_.clear(), loads_.clear(), supports_.clear(), slabs_.clear(), stairs_.clear(), works_.clear();
    footings_ = ids;
    emit selectionChanged();
}

void Document::selectStairs(const QSet<int>& ids) {
    if (ids.isEmpty()) return clearSelection();
    if (ids == stairs_) return;
    nodes_.clear(), elements_.clear(), loads_.clear(), supports_.clear(), slabs_.clear(), footings_.clear(), works_.clear();
    stairs_ = ids;
    emit selectionChanged();
}

void Document::selectWorks(const QSet<int>& ids) {
    if (ids.isEmpty()) return clearSelection();
    if (ids == works_) return;
    nodes_.clear(), elements_.clear(), loads_.clear(), supports_.clear(), slabs_.clear(), footings_.clear(), stairs_.clear();
    works_ = ids;
    emit selectionChanged();
}

int Document::adoptMaterial(model::StructuralModel& m, int id) {
    if (id >= 0) return id;
    const auto preset = model::presetMaterials().at(static_cast<std::size_t>(-id - 1));
    for (const auto& [other, item] : m.materials())
        if (item.name == preset.name) return other;
    int created = 0;
    m.putMaterial(preset, &created);
    return created;
}

int Document::adoptSection(model::StructuralModel& m, int id) {
    if (id >= 0) return id;
    const auto preset = model::presetSections().at(static_cast<std::size_t>(-id - 1));
    for (const auto& [other, item] : m.sections())
        if (item.name == preset.name) return other;
    int created = 0;
    m.putSection(preset, &created);
    return created;
}

void Document::discardResults() {
    footingDesigns_.reset(), steelDesigns_.reset(), jointDesigns_.reset(), jointEnds_.reset(), shop_.reset();
    if (!results_ && !overload_ && !spatial_ && !vibration_) return;
    shown_ = kCharacteristic;
    combined_.reset();
    vibration_.reset();
    results_.reset();
    spatial_.reset();
    overload_.reset();
    designs_.clear();
    columns_.clear();
    if (project_.analysis.slabFrames || project_.analysis.strain.enabled) floors_.reset();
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

template <class R>
concrete::ServiceLoads<R> Document::serviceLoads() const {
    const auto of = [](const auto& a) -> const R* {
        if constexpr (std::is_same_v<R, solver::Results>) return a.results ? &*a.results : nullptr;
        else return a.spatial ? &*a.spatial : nullptr;
    };
    concrete::ServiceLoads<R> out;
    if (!combined_) {
        // Sem combinações, o carregamento lançado vale como quase permanente.
        if constexpr (std::is_same_v<R, solver::Results>) out.quasi = results_ ? &*results_ : nullptr;
        else out.quasi = spatial_ ? &*spatial_ : nullptr;
        if (out.quasi) out.crack.push_back({out.quasi, 1, "carregamento lançado"});
        return out;
    }
    for (std::size_t i = 0; i < combined_->list.size(); ++i) {
        const auto& c = combined_->list[i];
        const R* results = of(combined_->analyses[i]);
        if (!results) continue;
        if (c.state == solver::LimitState::QuasiPermanent) out.quasi = results;
        if (c.state == solver::LimitState::QuasiPermanent || c.state == solver::LimitState::Frequent)
            out.crack.push_back({results, 1, c.name()});
    }
    return out;
}

void Document::mergeBeamDeflections() {
    const bool mixed = metal::anyComposite(project_.model);
    const auto merge = [this, mixed](auto& r) {
        for (auto& w : r.spans) {
            if (w.elastic > 0) w.deflection = w.elastic, w.elastic = 0;
            for (const auto& [id, d] : designs_)
                for (const auto& span : d.spans)
                    if (span.elements == w.elements) w.elastic = span.elastic, w.deflection = span.net();
            // Viga mista: a flecha com a laje, e não a do aço sozinho.
            if (mixed)
                if (const auto* d = steelAt(w.elements.front()); d && d->composite && std::all_of(w.elements.begin(), w.elements.end(), [&](int id) { return std::find(d->elements.begin(), d->elements.end(), id) != d->elements.end(); }))
                    w.elastic = w.deflection, w.deflection = std::max(d->composite->sag, 0.0);
        }
        r.deflectionWarnings.clear();
        for (const auto& w : r.spans)
            if (w.deflection > w.limit * (1 + 1e-9)) r.deflectionWarnings.push_back(w);
    };
    if (results_) merge(*results_);
    if (spatial_) merge(*spatial_);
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

namespace {
// O nó de cima do pilar.
int headOf(const model::StructuralModel& m, const std::vector<model::ElementId>& bars) {
    int head = 0;
    for (int id : bars)
        if (const auto e = m.elements().find(id); e != m.elements().end())
            for (int node : {e->second.start, e->second.end})
                if (!head || m.point3d(node).z > m.point3d(head).z) head = node;
    return head;
}
}

std::map<int, double> Document::topTies() const {
    std::map<int, double> out;
    if (project_.model.joints().empty() || !steelBlocked().empty()) return out;
    for (const auto& [id, j] : project_.model.joints())
        if ((j.kind == model::JointKind::Base || j.kind == model::JointKind::Seat) && j.blockSteel && (j.anchorShear || (j.kind == model::JointKind::Base && j.lug > 0)))
            if (const double area = joints::designJoint(project_.model, j, jointEnds(), true).ties; area > 0) out[j.node] = std::max(out[j.node], area);
    return out;
}

concrete::ColumnDesign Document::columnWith(const model::StructuralModel& m, const concrete::BeamDetail& detail) const {
    concrete::ColumnDesign none;
    if (const auto blocked = designBlocked(); !blocked.empty()) {
        none.errors.push_back(blocked);
        return none;
    }
    const auto run = [&](const concrete::BeamDetail& with) {
        if (combined_ && results_) return concrete::designColumn(m, designCases<solver::Results>(), with);
        if (combined_ && spatial_) return concrete::designColumn(m, designCases<solver::Results3d>(), with);
        if (results_) return concrete::designColumn(m, *results_, with);
        if (spatial_) return concrete::designColumn(m, *spatial_, with);
        auto empty = none;
        empty.errors.push_back("Não há resultados para este pilar: calcule a estrutura.");
        return empty;
    };
    auto out = run(detail);
    if (topTies_.empty() || out.elements.empty() || out.lances.empty()) return out;
    const auto wanted = topTies_.find(headOf(m, out.elements));
    if (wanted == topTies_.end()) return out;
    double missing = concrete::tieTop(out, wanted->second);
    if (missing > 0 && !(detail.params.phiStirrup > 0)) {
        auto thicker = detail;
        thicker.params.phiStirrup = missing;
        out = run(thicker);
        missing = concrete::tieTop(out, wanted->second);
    }
    if (missing != 0)
        out.failures.push_back("A ligação de aço no topo pede " + tr("%1 cm²").arg(QString::number(wanted->second * 1e4, 'f', 2).replace('.', ',')).toStdString() + " de estribo nos 15 cm de cima" +
                               (missing > 0 ? ": use φ" + QString::number(missing * 1000, 'f', 1).replace('.', ',').toStdString() + " ou mais." : ", e nem o mais grosso basta: aumente o pilar ou diminua a força."));
    return out;
}

// Viga de pavimento-tipo: os esforços da mesma viga nos outros pisos entram como mais combinações, e
// a armadura sai para o pior deles. A flecha continua sendo a de cada piso.
template <class R>
struct Document::Borrowed {
    std::list<R> store;  // endereços que não mudam
    std::vector<concrete::LoadCase<R>> cases;
    concrete::ServiceLoads<R> service;
};

template <class R>
Document::Borrowed<R> Document::borrow(const model::StructuralModel& m, const concrete::BeamDetail& detail,
                                       const std::vector<concrete::LoadCase<R>>& cases, const concrete::ServiceLoads<R>& service) const {
    Borrowed<R> out{{}, cases, service};
    if (m.floorTypes().empty()) return out;
    for (const auto& twin : building::twins(m, detail.elements)) {
        // As barras da viga e as que cruzam com ela, com os números deste piso.
        std::map<int, int> same;
        for (std::size_t i = 0; i < twin.bars.size(); ++i) same[twin.bars[i]] = detail.elements[i];
        for (int bar : detail.elements)
            for (int node : {m.elements().at(bar).start, m.elements().at(bar).end})
                for (int other : m.elementsOf(node)) {
                    if (!m.level(other) || std::any_of(same.begin(), same.end(), [other](const auto& s) { return s.second == other; })) continue;
                    for (const auto& pair : building::twins(m, {other}))
                        if (std::abs(pair.z - twin.z) < 1e-6) same[pair.bars.front()] = other;
                }
        const auto take = [&](const std::vector<concrete::LoadCase<R>>& from, std::vector<concrete::LoadCase<R>>& to) {
            const QString floor = tr("piso %1").arg(QString::number(twin.z, 'f', 2).replace('.', ','));
            const std::vector<concrete::LoadCase<R>> source = from;  // "to" pode ser a mesma lista
            for (const auto& c : source) {
                R& part = out.store.emplace_back();
                part.rigidJoints = c.results->rigidJoints;
                for (const auto& [there, here] : same) {
                    const auto& all = c.results->pieces;  // em ordem de elemento
                    auto at = std::lower_bound(all.begin(), all.end(), there, [](const auto& piece, int id) { return piece.element < id; });
                    for (; at != all.end() && at->element == there; ++at) {
                        part.pieces.push_back(*at);
                        part.pieces.back().element = here;
                    }
                }
                to.push_back({&part, c.factor, (c.name.empty() ? floor : QString::fromStdString(c.name) + " (" + floor + ")").toStdString()});
            }
        };
        take(cases, out.cases);
        take(service.crack, out.service.crack);
    }
    return out;
}

void Document::evenTwins() {
    if (project_.model.floorTypes().empty()) return;
    const auto& m = project_.model;
    for (auto& [id, design] : designs_) {
        if (!m.details().count(id) || !design.errors.empty()) continue;
        auto least = design.most;
        for (const auto& twin : building::twins(m, m.details().at(id).elements))
            if (const auto other = designs_.find(m.detailOf(twin.bars.front())); other != designs_.end())
                for (std::size_t face = 0; face < 2; ++face)
                    if (const int most = other->second.most[face]; most > 0) least[face] = least[face] > 0 ? std::min(least[face], most) : most;
        if (least == design.most) continue;
        auto tight = designWith(m, m.details().at(id), 1, least);
        if (tight.ok() || !design.ok()) design = std::move(tight);
    }
}

concrete::Design Document::designWith(const model::StructuralModel& m, const concrete::BeamDetail& detail, double stretch,
                                      std::array<int, 2> most, const std::vector<concrete::Crossing>& pushed) const {
    concrete::Design none;
    if (const auto blocked = designBlocked(); !blocked.empty()) {
        none.errors.push_back(blocked);
        return none;
    }
    const auto service = [stretch](auto loads) {
        loads.stretch = stretch;
        return loads;
    };
    // Sem combinações, um conjunto só, com o γf do detalhamento.
    const auto run = [&]<class R>(const R& single) {
        const auto cases = combined_ ? designCases<R>() : std::vector<concrete::LoadCase<R>>{{&single, detail.params.gammaF, {}}};
        const auto all = borrow<R>(m, detail, cases, service(serviceLoads<R>()));
        return concrete::design(m, all.cases, detail, all.service, most, pushed);
    };
    if (results_) return run(*results_);
    if (spatial_) return run(*spatial_);
    none.errors.push_back("Não há resultados para esta viga: calcule a estrutura.");
    return none;
}

concrete::ColumnDesign Document::columnFor(const concrete::BeamDetail& detail) const {
    return columnWith(project_.model, detail);
}

concrete::Design Document::designFor(const concrete::BeamDetail& detail) const {
    return settled(detail, fitted(detail));
}

concrete::Design Document::settled(const concrete::BeamDetail& detail, concrete::Design design) const {
    const auto& m = project_.model;
    std::vector<concrete::Crossing> pushed;
    for (int pass = 0; pass < 3 && design.ok(); ++pass) {
        bool failing = false;
        std::set<int> nodes;
        for (int bar : design.elements) nodes.insert(m.elements().at(bar).start), nodes.insert(m.elements().at(bar).end);
        for (int node : nodes)
            for (const auto& s : concrete::nodeStack(m, node, designs_, &detail, &design).settles) {
                if (s.beam != detail.id || s.ok()) continue;
                failing = true;
                const double held = design.sinkAt(s.x, s.face) - (s.face == concrete::Face::Top ? design.slabSink : 0);
                pushed.push_back({s.x, s.against, held + s.extra, s.face == concrete::Face::Bottom});
            }
        if (!failing) break;
        auto next = designWith(m, detail, 1, design.most, pushed);
        if (!next.ok()) break;  // fica como estava, e a lista de pendências diz onde não cabe
        design = std::move(next);
    }
    return design;
}

void Document::settleBeams() {
    // Uma viga refeita muda o nó das vizinhas: duas voltas costumam bastar.
    for (int round = 0; round < 3; ++round) {
        std::set<int> failing;
        for (const auto& stack : concrete::nodeStacks(project_.model, designs_))
            for (const auto& s : stack.settles)
                if (!s.ok() && designs_.at(s.beam).ok()) failing.insert(s.beam);
        if (failing.empty()) return;
        // Todas olham para as mesmas vizinhas: o resultado não depende da ordem nem dos núcleos.
        std::vector<std::pair<int, concrete::Design>> redone;
        for (int id : failing) redone.push_back({id, {}});
        std::atomic<std::size_t> next{0};
        std::vector<std::future<void>> running;
        for (std::size_t w = 0; w < std::min<std::size_t>(std::max(1u, std::thread::hardware_concurrency()), redone.size()); ++w)
            running.push_back(std::async(std::launch::async, [&] {
                for (std::size_t i = next++; i < redone.size(); i = next++)
                    redone[i].second = settled(project_.model.details().at(redone[i].first), designs_.at(redone[i].first));
            }));
        for (auto& r : running) r.get();
        for (auto& [id, d] : redone) designs_.at(id) = std::move(d);
    }
}

concrete::Design Document::fitted(const concrete::BeamDetail& detail) const {
    const auto& m = project_.model;
    const concrete::Design free = designWith(m, detail);
    if (!free.ok() || columns_.empty()) return free;
    const auto tight = [&](const concrete::Design& d) -> std::optional<concrete::NodeCheck> {
        for (const auto& check : concrete::checkNodes(m, detail, d, columns_))
            if (!check.passes) return check;
        return std::nullopt;
    };
    std::array<int, 2> most{};
    auto problem = tight(free);
    for (int pass = 0; problem && pass < 4; ++pass) {
        const auto face = static_cast<std::size_t>(problem->face == concrete::Face::Top ? 1 : 0);
        // Com menos de duas não há canto de estribo; e o limite só aperta.
        const int room = most[face] > 0 ? std::min(problem->room, most[face] - 1) : problem->room;
        if (room < 2) break;
        most[face] = room;
        concrete::Design other = designWith(m, detail, 1, most);
        // Só vale se a viga continua atendendo e o aço não dispara; senão, fica o aviso.
        if (!other.ok() || other.steelMass > 1.25 * free.steelMass) break;
        problem = tight(other);
        if (!problem) {
            other.notes.push_back("Barras por camada limitadas para passarem entre as do pilar.");
            return other;
        }
    }
    return free;
}

std::vector<sizing::Member> Document::trySections(bool columns, const QSet<int>& bars, bool keepWidth,
                                                  const std::function<bool(int, int)>& progress) {
    if (!solved() && !analyze()) return {};
    if (const auto blocked = designBlocked(); !blocked.empty()) {
        refuse(blocked);
        return {};
    }
    const auto& m = project_.model;
    std::vector<int> skipped;
    auto out = sizing::members(m, columns, {bars.begin(), bars.end()}, &skipped);
    if (!skipped.empty())
        emit message(tr("Fora da sugestão (só concreto C20 a C50 de seção retangular ou quadrada): %1.")
                         .arg(QString::fromStdString(m.elementNames(skipped))));
    struct Job {
        sizing::Member* member;
        std::size_t trial;
    };
    std::vector<Job> jobs;
    for (auto& member : out) {
        member.trials.push_back({member.current, false, {}, {}});
        for (const auto& shape : sizing::usualShapes(columns, keepWidth ? member.current.b : 0))
            if (shape != member.current || member.mixed) member.trials.push_back({shape, false, {}, {}});
        for (std::size_t t = 0; t < member.trials.size(); ++t) jobs.push_back({&member, t});
    }
    const auto run = [&](const Job& job) {
        auto& member = *job.member;
        auto& trial = member.trials[job.trial];
        // As bitolas escolhidas à mão valem para a seção de agora; nas outras, o programa escolhe.
        auto detail = member.detail;
        if (job.trial) {
            detail.params.phiBottom = detail.params.phiTop = detail.params.phiStirrup = detail.params.phiBottom2 = detail.params.phiTop2 = 0;
            detail.barsB = detail.barsH = 0;
        }
        const auto changed = job.trial ? sizing::withShape(m, detail.elements, trial.shape) : m;
        const auto keep = [&](const auto& design) {
            trial.ok = design.ok();
            if (!design.errors.empty()) trial.reason = design.errors.front();
            else if (!design.failures.empty()) trial.reason = design.failures.front();
            const double steel = design.steelMass + design.stirrupMass;
            trial.use = sizing::consumption(member, trial.shape, columns, steel);
            if (!job.trial) trial.use = member.now, trial.use.steel = steel;
        };
        const auto inertia = [](const sizing::Shape& s) { return s.b * s.h * s.h * s.h; };
        if (columns) keep(columnWith(changed, detail));
        else keep(designWith(changed, detail, inertia(member.current) / inertia(trial.shape)));
    };
    std::atomic<std::size_t> next{0}, finished{0};
    std::atomic<bool> stop{false};
    std::vector<std::future<void>> running;
    const std::size_t workers = std::min<std::size_t>(std::max(1u, std::thread::hardware_concurrency()), jobs.size());
    for (std::size_t w = 0; w < workers; ++w)
        running.push_back(std::async(std::launch::async, [&] {
            for (std::size_t i = next++; i < jobs.size() && !stop; i = next++) run(jobs[i]), ++finished;
        }));
    for (auto& r : running)
        while (r.wait_for(std::chrono::milliseconds(40)) != std::future_status::ready)
            if (progress && !progress(static_cast<int>(finished), static_cast<int>(jobs.size()))) stop = true;
    for (auto& r : running) r.get();
    if (stop) return {};
    return out;
}

bool Document::applySections(const std::vector<std::pair<concrete::BeamDetail, sizing::Shape>>& chosen, bool detail) {
    if (chosen.empty()) return false;
    auto next = project_.model;
    for (const auto& [wanted, shape] : chosen) {
        if (std::any_of(wanted.elements.begin(), wanted.elements.end(),
                        [&, &shape = shape](int bar) { return !sizing::hasShape(next, bar, shape); })) {
            const int section = sizing::sectionFor(next, shape);
            if (!section) return refuse("Não foi possível criar a seção sugerida.");
            if (const auto error = next.assign(wanted.elements, std::nullopt, section)) return refuse(*error);
        }
        auto own = wanted;
        if (!own.id && !detail) continue;
        // A bitola fixada antes pode não servir à nova seção: volta a ser automática.
        own.params.phiBottom = own.params.phiTop = own.params.phiStirrup = own.params.phiBottom2 = own.params.phiTop2 = 0;
        own.barsB = own.barsH = 0;
        if (const auto error = next.setDetail(own)) return refuse(*error);
    }
    return commit(next, tr("Aplicar seções sugeridas"), true) && analyze();
}

namespace {
bool curved(const solver::Options& o) { return o.type == solver::AnalysisType::PDelta || o.type == solver::AnalysisType::LargeDisplacement; }

// Combinações últimas e vãos com flecha: o que a verificação do aço usa de um cálculo pronto.
template <class Run>
auto withSteelCases(const model::StructuralModel& m, const solver::Options& options, const std::optional<solver::Results>& plane, const std::optional<solver::Results3d>& space, const solver::Combined* combined, Run run, bool design = true) {
    // As vigas mistas pedem os momentos de cada fase, que as combinações não guardam.
    const auto stages = design && metal::anyComposite(m) ? std::make_shared<const metal::Stages>(metal::stagesOf(m, options)) : nullptr;
    const auto go = [&]<class R>(const R& base) {
        std::vector<concrete::LoadCase<R>> cases;
        if (!combined) cases.push_back({&base, 1.5, "cargas lançadas × 1,5"});
        else
            for (int index : combined->ultimate()) {
                const auto& a = combined->analyses[static_cast<std::size_t>(index)];
                const R* at = nullptr;
                if constexpr (std::is_same_v<R, solver::Results>) at = a.results ? &*a.results : nullptr;
                else at = a.spatial ? &*a.spatial : nullptr;
                if (at) cases.push_back({at, 1, combined->list[static_cast<std::size_t>(index)].name()});
            }
        return run(cases, metal::Settings{base.spans, curved(options), stages, options.deflectionRatio});
    };
    return plane ? go(*plane) : go(*space);
}
}

std::string Document::steelBlocked() const {
    if (!solved()) return "Calcule a estrutura (F5).";
    return designBlocked();
}

const std::vector<metal::MemberDesign>& Document::steelDesigns() const {
    if (!steelDesigns_) {
        steelIndex_.clear();
        const auto& m = project_.model;
        const bool any = std::any_of(m.elements().begin(), m.elements().end(), [&](const auto& e) { return metal::isSteel(m, e.first); });
        if (any && steelBlocked().empty())
            steelDesigns_ = withSteelCases(m, project_.analysis, results_, spatial_, combined_ ? &*combined_ : nullptr,
                                           [&](const auto& cases, const metal::Settings& settings) { return metal::designMembers(m, cases, settings); });
        else steelDesigns_.emplace();
        for (std::size_t i = 0; i < steelDesigns_->size(); ++i)
            for (int id : (*steelDesigns_)[i].elements) steelIndex_[id] = i;
    }
    return *steelDesigns_;
}

const metal::MemberDesign* Document::steelAt(int element) const {
    const auto& all = steelDesigns();
    const auto found = steelIndex_.find(element);
    return found == steelIndex_.end() ? nullptr : &all[found->second];
}

namespace {
// As barras inteiras (todos os trechos em linha) que contêm as escolhidas; vazio = todas.
std::vector<std::vector<int>> wholeMembers(const model::StructuralModel& m, const QSet<int>& bars) {
    auto out = metal::steelMembers(m);
    if (!bars.isEmpty())
        std::erase_if(out, [&](const auto& member) { return std::none_of(member.begin(), member.end(), [&](int id) { return bars.contains(id); }); });
    return out;
}
}

bool Document::setSteelRules(const QSet<int>& bars, const metal::Rules& rules) {
    const auto& mix = rules.composite;
    if (mix.on && (!(mix.stud >= 0.010) || mix.stud > 0.025 || mix.studs < 0 || mix.studs > 2000 || !(mix.deck >= 0) || mix.deck > 0.2 || !(mix.pitch >= 0.05) || mix.pitch > 1 || !(mix.camber >= 0) || mix.camber > 0.3))
        return refuse("Viga mista: conector de 10 a 25 mm, fôrma de até 200 mm, nervuras de 5 cm a 1 m e contraflecha de até 30 cm.");
    if (!(rules.lx >= 0) || !(rules.ly >= 0) || !(rules.net > 0) || rules.net > 1 || rules.lx > 200 || rules.ly > 200 || rules.lb > 200)
        return refuse("Comprimentos de 0 a 200 m, e área líquida entre 0 e 100% da bruta.");
    const auto members = wholeMembers(project_.model, bars);
    if (bars.isEmpty() || members.empty()) return refuse("Escolha barras de aço.");
    auto next = project_.model;
    for (const auto& member : members)
        for (int id : member) {
            auto own = rules;
            if (!project_.model.level(id)) own.composite = {};  // pilar e contravento marcados junto não viram mistos
            next.setSteelRules(id, own);
        }
    return commit(next, tr("Dados das barras de aço"));
}

bool Document::setSteelSection(const QSet<int>& bars, int section) {
    const auto members = wholeMembers(project_.model, bars);
    if (bars.isEmpty() || members.empty()) return refuse("Escolha barras de aço.");
    auto next = project_.model;
    const int own = adoptSection(next, section);
    for (const auto& member : members)
        if (const auto error = next.assign(member, std::nullopt, own)) return refuse(*error);
    return commit(next, tr("Trocar perfil"), true) && analyze();
}

solver::Combined Document::combine(const model::StructuralModel& m) const {
    if (!remember_) return solver::analyzeCombinations(m, project_.analysis);
    for (const auto& known : memory_)
        // As regras de aço das barras não mudam os esforços, mas dizem o que é pilar no deslocamento do topo.
        if (known.options == project_.analysis && known.model.elements() == m.elements() && known.model.sameAnalysis(m)) return known.combined;
    Memory fresh{m, project_.analysis, solver::analyzeCombinations(m, project_.analysis)};
    if (memory_.size() >= 2) memory_.erase(memory_.begin());
    memory_.push_back(std::move(fresh));
    return memory_.back().combined;
}

Document::SteelSizing Document::sizeSteel(const QSet<int>& bars, Grouping grouping, const std::function<bool(int)>& progress) const {
    SteelSizing out;
    out.from = out.to = project_.model;
    if (const auto blocked = designBlocked(); !blocked.empty()) {
        out.error = blocked;
        return out;
    }
    const auto familyOf = [&](const std::vector<int>& member) {
        const auto& shape = out.to.sections().at(out.to.elements().at(member.front()).section).shape;
        return std::string(shape == "i" || shape == "h" ? "w" : shape);
    };
    // Banzo e diagonal de treliça em U não trocam de papel: cada um tem a sua lista.
    const auto roleOf = [&](const std::vector<int>& member) { return familyOf(member) + (sections::isFolded(familyOf(member)) ? std::to_string(joints::trussRole(out.to, member)) + (joints::isGirt(out.to, member.front()) ? "g" : "") : std::string()); };
    auto members = wholeMembers(project_.model, bars);
    std::erase_if(members, [&](const auto& member) { return !metal::profileOf(out.to.sections().at(out.to.elements().at(member.front()).section)); });
    if (members.empty()) {
        out.error = "Não há barra de aço com perfil I, H, U, W, tubo, cantoneira ou chapa dobrada entre as escolhidas.";
        return out;
    }
    // Um grupo por perfil a escolher.
    std::vector<std::vector<std::vector<int>>> groups;
    if (grouping != Grouping::Each) {
        std::map<std::pair<std::string, int>, std::vector<std::vector<int>>> alike;
        for (const auto& member : members) alike[{roleOf(member), grouping == Grouping::Alike ? out.to.elements().at(member.front()).section : 0}].push_back(member);
        for (auto& [key, list] : alike) groups.push_back(std::move(list));
    } else
        for (const auto& member : members) groups.push_back({member});
    std::map<std::string, std::vector<model::Section>> lists;
    for (const auto& group : groups) {
        const auto family = familyOf(group.front());
        auto& list = lists[family];
        if (!list.empty()) continue;
        for (const auto& s : metal::catalog())
            if (s.shape == family) list.push_back(s);
        // Sem tabela pronta (tubos, U): os perfis dessa forma que já estão no projeto.
        if (list.empty())
            for (const auto& [id, s] : out.to.sections())
                if (s.shape == family) list.push_back(s);
    }
    // Barras de treliça: só o que entra no banzo, ou o banzo da mesma altura.
    std::vector<std::vector<model::Section>> fitted(groups.size());
    for (std::size_t g = 0; g < groups.size(); ++g)
        if (sections::isFolded(familyOf(groups[g].front()))) {
            std::vector<int> bars;
            for (const auto& member : groups[g]) bars.insert(bars.end(), member.begin(), member.end());
            fitted[g] = joints::trussSections(out.to, bars);
        } else if (familyOf(groups[g].front()) == "w") {
            // Pilar que recebe tesoura de frente: a mesa precisa cobrir o banzo.
            double least = 0;
            for (const auto& member : groups[g]) least = std::max(least, joints::flangeFor(out.to, member));
            if (least > 0)
                for (const auto& s : lists["w"])
                    if (s.dimensions.size() > 1 && s.dimensions[1] >= least - 1e-6) fitted[g].push_back(s);
        }
    // Vizinhas em linha que ficam com o mesmo perfil passam a ser uma barra só.
    const auto holds = [](const metal::MemberDesign& d, const std::vector<int>& member) { return std::find(d.elements.begin(), d.elements.end(), member.front()) != d.elements.end(); };
    const auto sectionOf = [&](const model::StructuralModel& m, const std::vector<int>& member) -> const model::Section& { return m.sections().at(m.elements().at(member.front()).section); };
    // Da quarta volta em diante o perfil só cresce: sem isso, duas barras podem trocar esforço para sempre.
    std::vector<bool> none(groups.size());
    std::vector<metal::MemberDesign> last;
    for (int round = 0; round < 10; ++round) {
        if (progress && !progress(round)) {
            out.error = "Parado.";
            return out;
        }
        solver::Analysis analysis;
        std::optional<solver::Combined> combined;
        if (project_.analysis.combinations.enabled) {
            combined = combine(out.to);
            analysis = combined->characteristic;
        } else analysis = solver::analyze(out.to, project_.analysis);
        if (!analysis.results && !analysis.spatial) {
            out.error = analysis.errors.empty() ? "A estrutura não pôde ser calculada com os perfis novos." : analysis.errors.front();
            return out;
        }
        auto next = out.to;
        bool changed = false;
        withSteelCases(out.to, project_.analysis, analysis.results, analysis.spatial, combined ? &*combined : nullptr, [&](const auto& cases, const metal::Settings& settings) {
            last = metal::designMembers(out.to, cases, settings);
            for (std::size_t g = 0; g < groups.size(); ++g) {
                const auto* best = metal::lightest(out.to, cases, settings, groups[g], fitted[g].empty() ? lists[familyOf(groups[g].front())] : fitted[g]);
                none[g] = !best;
                if (!best) continue;
                double heaviest = 0;
                for (const auto& member : groups[g]) heaviest = std::max(heaviest, metal::massPerMetre(sectionOf(out.to, member)));
                const bool ok = std::all_of(groups[g].begin(), groups[g].end(), [&](const auto& member) {
                    return std::any_of(last.begin(), last.end(), [&](const auto& d) { return d.ok() && holds(d, member); });
                });
                if (round >= 3 && ok && std::abs(heaviest - metal::massPerMetre(sectionOf(out.to, groups[g].front()))) < 1e-9) continue;
                if (round >= 3 && metal::massPerMetre(*best) < heaviest) continue;
                for (const auto& member : groups[g]) {
                    if (sectionOf(next, member).name == best->name) continue;
                    int own = 0;
                    for (const auto& [id, s] : next.sections())
                        if (s.name == best->name && s.shape == best->shape && s.dimensions == best->dimensions) own = id;
                    if (!own) {
                        auto fresh = *best;
                        fresh.id = 0;
                        if (next.putSection(fresh, &own)) continue;
                    }
                    if (!next.assign(member, std::nullopt, own)) changed = true;
                }
            }
            return 0;
        });
        if (!changed) break;
        out.to = std::move(next);
    }
    out.settled = true;
    for (std::size_t g = 0; g < groups.size(); ++g)
        for (const auto& member : groups[g]) {
            const auto found = std::find_if(last.begin(), last.end(), [&](const auto& d) { return holds(d, member); });
            const bool ok = found != last.end() && found->ok();
            const auto &before = sectionOf(out.from, member), &after = sectionOf(out.to, member);
            double length = 0;
            for (int id : member) length += out.from.length(id);
            out.settled = out.settled && ok;
            out.changes.push_back({member, before.name, none[g] && !ok ? std::string() : after.name, found == last.end() ? 0 : found->ratio,
                                   metal::massPerMetre(before) * length, metal::massPerMetre(after) * length});
        }
    return out;
}

const joints::Ends& Document::jointEnds() const {
    if (!jointEnds_) {
        const auto& m = project_.model;
        jointEnds_ = steelBlocked().empty() ? withSteelCases(m, project_.analysis, results_, spatial_, combined_ ? &*combined_ : nullptr, [&](const auto& cases, const metal::Settings&) { return joints::Ends(m, cases); }, false)
                                            : joints::Ends(m, std::vector<concrete::LoadCase<solver::Results>>{});
    }
    return *jointEnds_;
}

const std::vector<joints::JointDesign>& Document::jointDesigns() const {
    if (!jointDesigns_) {
        jointDesigns_.emplace();
        if (!project_.model.joints().empty() && steelBlocked().empty()) *jointDesigns_ = joints::designJoints(project_.model, jointEnds());
    }
    return *jointDesigns_;
}

joints::JointDesign Document::tryJoint(const model::Joint& joint) const { return joints::designJoint(project_.model, joint, jointEnds()); }
bool Document::suggestJoint(model::Joint& joint, bool keepBolt) const { return joints::suggestJoint(project_.model, joint, jointEnds(), keepBolt); }

bool Document::putJoint(const model::Joint& joint, int* created) {
    auto next = project_.model;
    if (const auto error = next.putJoint(joint, created)) return refuse(*error);
    return commit(next, joint.id ? tr("Alterar ligação") : tr("Criar ligação"));
}

bool Document::putJoints(const model::StructuralModel& changed) {
    auto next = project_.model;
    for (const auto& [id, joint] : changed.joints())
        if (const auto error = next.putJoint(joint)) return refuse(*error);
    return commit(next, tr("Alterar ligações"));
}

bool Document::removeJoints(const QSet<int>& ids) {
    auto next = project_.model;
    for (int id : ids) next.removeJoint(id);
    return commit(next, tr("Excluir ligação"));
}

int Document::createJoints(const QSet<int>& bars, const std::function<bool(int, int)>& progress) {
    if (!solved() && !analyze()) return 0;
    if (const auto blocked = steelBlocked(); !blocked.empty()) return refuse(blocked), 0;
    const auto& m = project_.model;
    auto wanted = joints::proposeJoints(m);
    if (!bars.isEmpty())
        std::erase_if(wanted, [&](const model::Joint& j) {
            if (j.bar) return !bars.contains(j.bar);
            const auto here = m.elementsOf(j.node);
            return std::none_of(here.begin(), here.end(), [&](int id) { return bars.contains(id); });
        });
    if (wanted.empty()) return refuse("Não há ponta de barra de aço sem ligação que o programa saiba ligar."), 0;
    std::vector<char> found;
    if (!fitJoints(wanted, found, progress)) return 0;
    auto next = m;
    int made = 0;
    for (const auto& j : wanted) made += !next.putJoint(j);
    // Com os nós soldados no lugar, o chumbador de dentro do banzo pode bater numa diagonal: escolhe o apoio de novo.
    for (const auto& [id, j] : std::map<int, model::Joint>(next.joints()))
        if (j.kind == model::JointKind::Seat && !m.joints().count(id) && !joints::designJoint(next, j, jointEnds(), true).ok())
            if (auto again = j; joints::suggestJoint(next, again, jointEnds())) next.putJoint(again);
    return commit(next, tr("Criar ligações")) ? made : 0;
}

int Document::redoJoints(const std::function<bool(int, int)>& progress) {
    if (!solved() && !analyze()) return 0;
    if (const auto blocked = steelBlocked(); !blocked.empty()) return refuse(blocked), 0;
    const auto& m = project_.model;
    // As que falham e as gêmeas delas, para continuarem iguais.
    const auto plain = [](model::Joint j) { return j.id = j.node = j.bar = 0, j; };
    std::vector<model::Joint> failing, wanted;
    for (const auto& d : jointDesigns())
        if (!d.ok()) failing.push_back(plain(m.joints().at(d.id)));
    if (failing.empty()) return emit message(tr("Todas as ligações atendem: nada a refazer.")), 0;
    for (const auto& [id, j] : m.joints())
        if (std::find(failing.begin(), failing.end(), plain(j)) != failing.end()) {
            auto again = j;
            if (j.kind == model::JointKind::Base) again.lug = 0, again.anchorShear = false;  // a busca decide de novo quem leva a força horizontal
            wanted.push_back(again);
        }
    std::vector<char> found;
    if (!fitJoints(wanted, found, progress)) return 0;
    auto next = m;
    int made = 0, left = 0;
    for (std::size_t i = 0; i < wanted.size(); ++i) {
        const bool was = joints::designJoint(m, m.joints().at(wanted[i].id), jointEnds(), true).ok();
        if (!found[i]) left += !was;  // sem medida que atenda, fica como estava
        else if (!(wanted[i] == m.joints().at(wanted[i].id))) made += !next.putJoint(wanted[i]);
    }
    if (made && !commit(next, tr("Refazer ligações que não atendem"))) return 0;
    emit message(tr("%1 ligação(ões) refeita(s).").arg(made) + (left ? " " + tr("%1 não têm medida usual que atenda: troque o tipo, o perfil ou o pilar.").arg(left) : QString()));
    return made;
}

bool Document::fitJoints(std::vector<model::Joint>& wanted, std::vector<char>& found, const std::function<bool(int, int)>& progress) const {
    const auto& m = project_.model;
    // Iguais: mesmo tipo, mesmo perfil e as mesmas peças em volta.
    std::map<std::string, std::vector<std::size_t>> alike;
    std::vector<double> cost(wanted.size());
    found.assign(wanted.size(), 0);
    // Cada ligação é independente: um núcleo para cada parte. Quem chamou continua aqui, para mostrar o andamento e poder parar.
    {
        const auto& ends = jointEnds();
        std::atomic<std::size_t> next{0}, done{0};
        std::atomic<bool> stop{false};
        std::vector<std::future<void>> running;
        const std::size_t workers = std::min<std::size_t>(std::max(1u, std::thread::hardware_concurrency()), wanted.size());
        for (std::size_t w = 0; w < workers; ++w)
            running.push_back(std::async(std::launch::async, [&] {
                for (std::size_t i = next++; i < wanted.size() && !stop; i = next++, ++done) {
                    // Sem medida que atenda, entra assim mesmo, para aparecer como pendência.
                    found[i] = joints::suggestJoint(m, wanted[i], ends);
                    const auto d = joints::designJoint(m, wanted[i], ends, true);
                    cost[i] = d.mass + d.bolts;
                }
            }));
        for (auto& r : running)
            while (r.wait_for(std::chrono::milliseconds(progress ? 40 : 1000)) != std::future_status::ready)
                if (progress && !stop && !progress(static_cast<int>(done), static_cast<int>(wanted.size()))) stop = true;
        for (auto& r : running) r.get();
        if (stop) return false;
    }
    for (std::size_t i = 0; i < wanted.size(); ++i) {
        const auto& j = wanted[i];
        std::vector<int> around;
        for (int id : m.elementsOf(j.node)) around.push_back(m.elements().at(id).section * 4 + (m.vertical(id) ? 1 : m.level(id) ? 2 : 3));
        std::sort(around.begin(), around.end());
        around.erase(std::unique(around.begin(), around.end()), around.end());
        std::string key = std::to_string(static_cast<int>(j.kind)) + "/" + (j.bar ? std::to_string(m.elements().at(j.bar).section) : std::string("-"));
        for (int id : around) key += "," + std::to_string(id);
        alike[key].push_back(i);
    }
    for (auto& [key, group] : alike) {
        std::stable_sort(group.begin(), group.end(), [&](std::size_t a, std::size_t b) { return cost[a] < cost[b]; });
        // A mais leve que atende em todas do grupo.
        for (std::size_t candidate : group) {
            if (!found[candidate]) continue;
            const auto with = [&](std::size_t i) {
                auto j = wanted[candidate];
                j.id = wanted[i].id, j.node = wanted[i].node, j.bar = wanted[i].bar, j.minimum = wanted[i].minimum;
                if (j.kind == model::JointKind::Girt || (j.kind == model::JointKind::Purlin && joints::isGirt(m, j.bar))) j.offset = wanted[i].offset;  // a folga alinha a parede
                return j;
            };
            if (!std::all_of(group.begin(), group.end(), [&](std::size_t i) { return !found[i] || joints::designJoint(m, with(i), jointEnds(), true).ok(); })) continue;
            std::vector<model::Joint> same;
            for (std::size_t i : group) same.push_back(found[i] ? with(i) : wanted[i]);
            for (std::size_t k = 0; k < group.size(); ++k) wanted[group[k]] = same[k];
            break;
        }
    }
    // Suportes de terça: um só para o mesmo perfil no telhado todo, se algum dos escolhidos servir em todas. Assim as tesouras saem iguais.
    std::map<std::pair<int, int>, std::vector<std::size_t>> seats;  // tipo e perfil
    for (std::size_t i = 0; i < wanted.size(); ++i)
        if ((wanted[i].kind == model::JointKind::Purlin || wanted[i].kind == model::JointKind::Girt || wanted[i].kind == model::JointKind::Fin) && found[i]) seats[{static_cast<int>(wanted[i].kind), m.elements().at(wanted[i].bar).section}].push_back(i);
    for (const auto& [key, group] : seats) {
        const auto moved = [&](const model::Joint& to, std::size_t i) {
            auto j = to;
            j.id = wanted[i].id, j.node = wanted[i].node, j.bar = wanted[i].bar, j.minimum = wanted[i].minimum;
            if (j.kind == model::JointKind::Girt || (j.kind == model::JointKind::Purlin && joints::isGirt(m, j.bar))) j.offset = wanted[i].offset;  // a folga alinha a parede
            return j;
        };
        std::vector<std::pair<double, model::Joint>> kinds;
        for (std::size_t i : group)
            if (std::none_of(kinds.begin(), kinds.end(), [&](const auto& k) { return moved(k.second, i) == wanted[i]; })) {
                const auto d = joints::designJoint(m, wanted[i], jointEnds(), true);
                kinds.push_back({d.mass + d.bolts, wanted[i]});
            }
        // E uma com as chapas e a solda mais grossas de todas, para quando nenhuma delas serve sozinha.
        if (kinds.size() > 1) {
            auto stout = std::max_element(kinds.begin(), kinds.end(), [](const auto& a, const auto& b) { return a.first < b.first; })->second;
            for (const auto& [mass, kind] : kinds) stout.plate = std::max(stout.plate, kind.plate), stout.webPlate = std::max(stout.webPlate, kind.webPlate), stout.weld = std::max(stout.weld, kind.weld);
            kinds.push_back({1e30, stout});
        }
        std::stable_sort(kinds.begin(), kinds.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (const auto& [mass, kind] : kinds) {
            if (!std::all_of(group.begin(), group.end(), [&](std::size_t i) { return joints::designJoint(m, moved(kind, i), jointEnds(), true).ok(); })) continue;
            for (std::size_t i : group) wanted[i] = moved(kind, i);
            break;
        }
    }
    return true;
}

bool Document::applySteel(const SteelSizing& sizing) {
    if (!(sizing.from == project_.model)) return refuse("O projeto mudou depois da sugestão: peça de novo.");
    return commit(sizing.to, tr("Aplicar perfis de aço"), true) && analyze();
}

std::map<int, model::Footing> Document::standardFootings(const QSet<int>& ids, int types) {
    if (!solved() && !analyze()) return {};
    if (const auto blocked = designBlocked(); !blocked.empty()) {
        refuse(blocked);
        return {};
    }
    std::string why;
    const auto& m = project_.model;
    auto out = sizing::standardFootings(m, {ids.begin(), ids.end()}, types, [&](int id) {
        return footingLoads(m, m.footings().at(id));
    }, &why);
    if (!why.empty()) refuse(why);
    return out;
}

bool Document::putFootings(const std::map<int, model::Footing>& footings) {
    auto next = project_.model;
    for (const auto& [id, footing] : footings)
        if (const auto error = next.putFooting(footing)) return refuse(*error);
    const bool had = solved();
    if (!commit(next, tr("Padronizar sapatas"))) return false;
    if (had && !solved()) analyze();
    return true;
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
    // Face alinhada de pilar muda os esforços de todos; viga rebaixada, as que cruzam com ela.
    // A bitola de cima escolhida à mão, a altura útil das que passam por baixo dela.
    const auto levels = [](const auto& details) {
        std::map<int, std::tuple<int, int, double, double>> out;
        for (const auto& [id, d] : details) {
            const double over = d.column ? 0 : std::max(d.params.phiTop, d.params.phiTop2);
            if (d.alignB || d.alignH || d.params.drop != 0 || over > 0) out[id] = {d.alignB, d.alignH, d.params.drop, over};
        }
        return out;
    };
    if (levels(before.details()) != levels(now)) beams.clear(), columns.clear();
    std::erase_if(beams, [&](const auto& item) { return changed(item.first); });
    // Barras de pilar que mudaram: as vigas que chegam nele são refeitas.
    for (const auto& [id, detail] : before.details())
        if (detail.column && changed(id))
            std::erase_if(beams, [&, &bars = detail.elements](const auto& item) {
                return std::any_of(item.second.holders.begin(), item.second.holders.end(), [&](const auto& s) {
                    return std::find(bars.begin(), bars.end(), s.element) != bars.end();
                });
            });
    // As que se cruzam com uma viga alterada foram arrumadas no nó com as barras antigas dela.
    std::set<int> touched;
    for (const auto& [id, detail] : now)
        if (!detail.column && changed(id))
            for (int bar : detail.elements)
                for (int node : {project_.model.elements().at(bar).start, project_.model.elements().at(bar).end}) touched.insert(node);
    if (!touched.empty())
        std::erase_if(beams, [&](const auto& item) {
            return std::any_of(item.second.elements.begin(), item.second.elements.end(), [&](int bar) {
                const auto found = project_.model.elements().find(bar);
                return found == project_.model.elements().end() || touched.count(found->second.start) || touched.count(found->second.end);
            });
        });
    for (const auto& [id, detail] : now)
        if (detail.column && changed(id))
            std::erase_if(beams, [&, &bars = detail.elements](const auto& item) {
                return std::any_of(item.second.holders.begin(), item.second.holders.end(), [&](const auto& s) {
                    return std::find(bars.begin(), bars.end(), s.element) != bars.end();
                });
            });
    std::erase_if(columns, [&](const auto& item) { return changed(item.first); });
    analyzeKeeping(std::move(beams), std::move(columns));
}

bool Document::analyzeKeeping(std::map<int, concrete::Design> beams, std::map<int, concrete::ColumnDesign> columns) {
    solver::Analysis analysis;
    clock_.start(), ++calculations_;
    footingDesigns_.reset(), steelDesigns_.reset(), jointDesigns_.reset(), jointEnds_.reset(), shop_.reset();
    shown_ = kCharacteristic;
    combined_.reset();
    if (project_.analysis.combinations.enabled) {
        auto all = combine(project_.model);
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
    if (project_.analysis.slabFrames || project_.analysis.strain.enabled) floors_.reset();  // dependem dos deslocamentos
    if (solved()) {
        // Cada viga e cada pilar é independente: um núcleo para cada parte. Os lugares
        // são criados antes, e cada tarefa só escreve nos seus.
        topTies_ = topTies();
        // Primeiro os pilares: as barras das vigas precisam passar entre as deles.
        for (const bool column : {true, false}) {
            std::vector<std::function<void()>> jobs;
            for (const auto& [id, detail] : project_.model.details()) {
                const auto* what = &detail;
                if (detail.column != column || designs_.count(id) || columns_.count(id)) continue;
                if (column) jobs.emplace_back([this, what, place = &columns_[id]] { *place = columnFor(*what); });
                else jobs.emplace_back([this, what, place = &designs_[id]] { *place = fitted(*what); });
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
        evenTwins();
        settleBeams();
        mergeBeamDeflections();
    }
    emit resultsChanged();
    for (const auto& error : analysis.errors)
        emit message(tr("Não calculado: %1").arg(QString::fromStdString(error)));
    if (const auto failing = torsionFailures(); !failing.empty() && project_.analysis.torsionStiffness > solver::kNeglectedTorsion)
        emit message(tr("%1 viga(s) detalhada(s) não passam por torção. Se ela for só de compatibilidade, veja Analisar > "
                        "Reduzir a torção de compatibilidade.").arg(failing.size()));
    if (combined_ && !combined_->failures.empty())
        emit message(tr("%1 combinação(ões) sem resultado. A primeira: %2")
                         .arg(combined_->failures.size())
                         .arg(QString::fromStdString(combined_->failures.front())));
    return solved();
}

std::vector<int> Document::torsionFailures() const {
    std::vector<int> out;
    for (const auto& [id, d] : designs_)
        if (d.torsionFails()) out.push_back(id);
    return out;
}

bool Document::vibrate(solver::VibrationSettings settings) {
    settings.planar = !project_.model.spatial();
    settings.torsionStiffness = project_.analysis.torsionStiffness;
    settings.physicalNonlinearity = project_.analysis.physicalNonlinearity;
    settings.diaphragm = project_.analysis.diaphragm;
    settings.slabMesh = project_.analysis.slabMesh;
    settings.rigidJoints = project_.analysis.rigidJoints;
    if (project_.analysis.soilShared) settings.beds = std::make_shared<const std::vector<foundations::Bed>>(foundations::bedsOf(project_.model));
    if (project_.analysis.slabFrames) settings.frames = std::make_shared<const std::vector<slabs::FlatFrame>>(slabs::flatFrames(project_.model));
    auto model = project_.model;
    solver::softenJoints(model, project_.analysis);
    if (!project_.analysis.soil) model.forgetSoil();
    auto result = solver::vibrate(model, settings);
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
        const slabs::MeshOptions mesh{project_.analysis.slabMesh, project_.analysis.torsionStiffness, false, project_.analysis.slabEdgeSteel};
        floors_ = slabs::designSlabs(project_.model, project_.analysis.selfWeight, c.enabled ? c.gammaG : 1.4, c.enabled ? c.gammaQ : 1.4, mesh, slabSwings());
        // O piso tracionado pela retração e pelo frio.
        if (project_.analysis.strain.enabled && combined_ && spatial_) {
            std::vector<slabs::FloorTension> tensions;
            for (const auto& pull : spatial_->pulls)
                if (pull.width > 0.5) tensions.push_back({pull.z, pull.axis, pull.force / pull.width, pull.box});
            slabs::addTension(project_.model, *floors_, tensions);
        }
        if (project_.analysis.slabFrames && !solved())
            for (auto& d : *floors_)
                if (!d.columns.empty()) d.notes.push_back("Ainda sem os momentos do vento: eles entram depois de calcular.");
    }
    return *floors_;
}

std::vector<slabs::Swing> Document::slabSwings() const {
    std::vector<slabs::Swing> out;
    if (!project_.analysis.slabFrames || !solved()) return out;
    if (!combined_) {
        if (spatial_)
            for (const auto& s : spatial_->swings) out.push_back({"Carregamento lançado × 1,4", s.z, 1.4, 1.4, 1.4, s.moved});
        return out;
    }
    for (const int index : combined_->ultimate()) {
        const auto& c = combined_->list[static_cast<std::size_t>(index)];
        const auto& a = combined_->analyses[static_cast<std::size_t>(index)];
        if (!a.spatial) continue;
        for (const auto& s : a.spatial->swings) out.push_back({c.name() + " (" + c.formula() + ")", s.z, c.factors[0], c.factors[1], 1, s.moved});
    }
    return out;
}

namespace {
// O contorno passa a valer a partir de um nó do piso: o que coincide com um canto ou o mais próximo.
bool anchorSlab(const model::StructuralModel& m, double z, const std::vector<model::PlanPoint>& outline, model::Slab& slab) {
    double best = 1e30;
    int node = 0;
    for (const auto& [id, n] : m.nodes()) {
        const auto p = m.point3d(id);
        if (std::abs(p.z - z) > model::kCoincidence) continue;
        for (const auto& q : outline)
            if (const double d = std::hypot(p.x - q[0], p.y - q[1]); d < best - 1e-9) best = d, node = id;
    }
    if (!node) return false;
    const auto at = m.point3d(node);
    slab.corners = {node, 0, 0, 0};
    slab.outline.clear(), slab.openings.clear();
    for (const auto& q : outline) slab.outline.push_back({q[0] - at.x, q[1] - at.y});
    return true;
}
}

model::Slab Document::slabTemplate() const {
    const auto& slabs = project_.model.slabs();
    model::Slab out;
    if (slabTemplate_) out = *slabTemplate_;
    else if (!slabs.empty()) out = slabs.rbegin()->second;
    else out.thickness = 0.12;
    if (!project_.model.materials().count(out.material)) {
        out.material = 0;
        for (const auto& [id, material] : project_.model.materials())
            if (!out.material && model::looksConcrete(material)) out.material = id;
    }
    out.id = 0, clearGroups(out);
    out.corners = {}, out.outline.clear(), out.openings.clear();
    return out;
}

bool Document::drawSlab(double z, const std::vector<model::PlanPoint>& outline) {
    auto next = project_.model;
    auto slab = slabTemplate();
    if (!slab.material) return refuse("Cadastre um material de concreto primeiro.");
    if (!anchorSlab(next, z, outline, slab)) return refuse("Não há nenhum nó nesta cota: a laje precisa de vigas ou pilares.");
    std::string problem;
    const auto shape = slabs::region(next, slab, &problem);
    if (!shape) return refuse("Laje não criada: " + problem + ".");
    const slabs::MeshOptions mesh{true};
    const bool before = slabs::meshedFloor(next, z, {project_.analysis.slabMesh});
    // Dentro de outra laje: abertura.
    for (const auto& [id, other] : project_.model.slabs()) {
        const auto around = slabs::region(next, other);
        if (!around || !slabs::overlap(*around, *shape)) continue;
        auto holed = other;  // commit troca o modelo: id e other deixam de valer
        const auto at = next.point3d(holed.corners[0]);
        auto& hole = holed.openings.emplace_back();
        for (const auto& q : outline) hole.push_back({q[0] - at.x, q[1] - at.y});
        if (!slabs::region(next, holed, &problem)) return refuse("O contorno pega só parte da laje L" + std::to_string(id) + ": " + problem + ".");
        if (const auto error = next.putSlab(holed)) return refuse(*error);
        if (!commit(next, tr("Abertura na laje"))) return false;
        emit message(tr("Abertura feita na laje L%1.").arg(holed.id) + (before ? QString() : " " + tr("Este piso passa a ser calculado por malha.")));
        return true;
    }
    int made = 0;
    if (const auto error = next.putSlab(slab, &made)) return refuse(*error);
    if (const auto wrong = slabs::check(next, next.slabs().at(made), mesh); !wrong.empty()) return refuse("Laje não criada: " + wrong + ".");
    if (!commit(next, tr("Laje de contorno livre"))) return false;
    selectSlabs({made});
    emit message(tr("Laje L%1 criada, com h = %2 cm. Confira os dados no painel Propriedades.")
                     .arg(made).arg(QString::number(slab.thickness * 100, 'g', 4).replace('.', ',')) +
                 (before ? QString() : " " + tr("Este piso passa a ser calculado por malha.")));
    return true;
}

void Document::setSlabEdgeSteel(bool on) {
    auto options = project_.analysis;
    if (options.slabEdgeSteel == on) return;
    const bool had = solved();
    options.slabEdgeSteel = on;
    setAnalysisOptions(options);
    if (had) analyze();
}

void Document::setSlabMesh(bool on) {
    auto options = project_.analysis;
    if (options.slabMesh == on) return;
    const bool had = solved();
    options.slabMesh = on;
    setAnalysisOptions(options);
    if (had) analyze();
}

void Document::setRigidJoints(bool on) {
    auto options = project_.analysis;
    if (options.rigidJoints == on) return;
    const bool had = solved();
    options.rigidJoints = on;
    setAnalysisOptions(options);
    if (had) analyze();
}

bool Document::createFlatSlabs(const model::Slab& model, double beyond, const QSet<int>& nodes) {
    if (model.kind != model::SlabKind::Solid) return refuse("Laje lisa é maciça: troque o tipo para Maciça.");
    if (model.thickness < 0.16 - 1e-9) return refuse("Laje apoiada direto em pilares precisa de 16 cm ou mais (NBR 6118, 13.2.4.1).");
    const auto& m = project_.model;
    // Topo dos pilares, piso a piso.
    std::map<long long, std::vector<std::pair<int, int>>> floors;  // nó e o pilar que chega por baixo
    for (const auto& [id, e] : m.elements()) {
        if (!m.vertical(id) || !model::looksConcrete(m.materials().count(e.material) ? m.materials().at(e.material) : model::Material{})) continue;
        const int top = m.point3d(e.start).z > m.point3d(e.end).z ? e.start : e.end;
        if (nodes.isEmpty() || nodes.contains(top)) floors[std::llround(m.point3d(top).z * 1e4)].push_back({top, id});
    }
    auto next = m;
    int made = 0;
    QStringList skipped;
    for (const auto& [level, tops] : floors) {
        const double z = static_cast<double>(level) / 1e4;
        const QString name = QString::number(z, 'f', 2).replace('.', ',');
        if (tops.size() < 3) continue;
        slabs::Rect axes{1e30, -1e30, 1e30, -1e30}, box = axes;
        for (const auto& [node, column] : tops) {
            const auto p = m.point3d(node);
            axes = {std::min(axes.x0, p.x), std::max(axes.x1, p.x), std::min(axes.y0, p.y), std::max(axes.y1, p.y), z};
            for (const auto& q : concrete::columnPlan(m, column))
                box = {std::min(box.x0, p.x + q[0]), std::max(box.x1, p.x + q[0]), std::min(box.y0, p.y + q[1]), std::max(box.y1, p.y + q[1]), z};
        }
        if (beyond >= 0) box = {axes.x0 - beyond, axes.x1 + beyond, axes.y0 - beyond, axes.y1 + beyond, z};
        if (axes.lx() < 0.5 || axes.ly() < 0.5) continue;
        // Um pilar perto de cada canto: senão o contorno não é um retângulo.
        const bool full = [&] {
            for (const double x : {axes.x0, axes.x1})
                for (const double y : {axes.y0, axes.y1})
                    if (std::none_of(tops.begin(), tops.end(), [&](const auto& t) { return std::hypot(m.point3d(t.first).x - x, m.point3d(t.first).y - y) < 0.6; })) return false;
            return true;
        }();
        if (!full) {
            skipped << tr("cota %1: os pilares não fecham um retângulo").arg(name);
            continue;
        }
        const bool taken = std::any_of(m.slabs().begin(), m.slabs().end(), [&](const auto& item) {
            const auto r = slabs::region(m, item.second);
            return r && std::abs(r->z - z) < 1e-4 && slabs::overlap(*r, box.x0, box.x1, box.y0, box.y1);
        });
        if (taken) {
            skipped << tr("cota %1: já tem laje").arg(name);
            continue;
        }
        auto slab = model;
        slab.id = 0;
        slab.material = adoptMaterial(next, slab.material);
        if (!anchorSlab(next, z, {{box.x0, box.y0}, {box.x1, box.y0}, {box.x1, box.y1}, {box.x0, box.y1}}, slab)) continue;
        if (const auto error = next.putSlab(slab)) return refuse(*error);
        ++made;
    }
    if (!made)
        return refuse((tr("Nenhuma laje lisa criada") + (skipped.isEmpty() ? tr(": não há piso com três pilares ou mais.") : ": " + skipped.join("; ") + ". " +
                       tr("Para outro contorno, desenhe com a ferramenta Laje livre (C)."))).toStdString());
    if (!commit(next, tr("Lajes lisas"))) return false;
    emit message(tr("%1 laje(s) lisa(s) criada(s), apoiadas direto nos pilares.").arg(made) + (skipped.isEmpty() ? QString() : " " + tr("Sem laje: %1.").arg(skipped.join("; "))));
    return true;
}

bool Document::createSlabs(const model::Slab& model, const QSet<int>& elements, const QSet<int>& nodes, bool irregular) {
    const auto found = slabs::bays(project_.model, std::set<model::ElementId>(elements.begin(), elements.end()),
                                   std::set<model::NodeId>(nodes.begin(), nodes.end()));
    const auto odd = irregular && elements.isEmpty() && nodes.isEmpty() ? slabs::irregularBays(project_.model) : std::vector<slabs::Region>{};
    if (found.empty() && odd.empty())
        return refuse(elements.isEmpty() && nodes.isEmpty()
                          ? "Não há vão livre: a laje precisa de vigas nos quatro lados, num retângulo nivelado."
                          : "Não há vão livre entre as barras ou nós selecionados.");
    auto next = project_.model;
    int skipped = 0;
    const auto over = [&](int slab) {
        const auto has = [slab](const std::vector<int>& list) { return std::count(list.begin(), list.end(), slab) > 0; };
        return std::any_of(next.stairs().begin(), next.stairs().end(),
                           [&](const auto& item) { return has(stairs::slabsOver(next, item.second)); }) ||
               std::any_of(next.elevators().begin(), next.elevators().end(),
                           [&](const auto& item) { return has(stairs::slabsOver(next, item.second)); });
    };
    for (const auto& corners : found) {
        auto slab = model;
        slab.id = 0;
        slab.material = adoptMaterial(next, slab.material);
        slab.corners = corners;
        int made = 0;
        if (const auto error = next.putSlab(slab, &made)) return refuse(*error);
        // Vão de escada ou de elevador continua aberto.
        if (over(made)) next.removeSlab(made), ++skipped;
    }
    for (const auto& bay : odd) {
        auto slab = model;
        slab.id = 0;
        slab.material = adoptMaterial(next, slab.material);
        if (!anchorSlab(next, bay.z, bay.outline, slab)) continue;
        const auto at = next.point3d(slab.corners[0]);
        for (const auto& hole : bay.holes) {
            auto& opening = slab.openings.emplace_back();
            for (const auto& q : hole) opening.push_back({q[0] - at.x, q[1] - at.y});
        }
        int made = 0;
        if (const auto error = next.putSlab(slab, &made)) return refuse(*error);
        if (over(made)) next.removeSlab(made), ++skipped;
    }
    const auto created = static_cast<int>(found.size() + odd.size()) - skipped;
    if (!created) return refuse("Os vãos livres são de escada ou de elevador: ali não há laje.");
    if (!commit(next, tr("Lajes"))) return false;
    emit message(tr("%1 laje(s) criada(s).").arg(created) +
                 (skipped ? " " + tr("%1 vão(s) de escada ou elevador ficaram abertos.").arg(skipped) : QString()));
    return true;
}

void Document::forgetFloors() {
    floors_.reset();
    stairDesigns_.reset();
    elevatorChecks_.reset();
}

const std::vector<stairs::StairDesign>& Document::stairDesigns() const {
    if (!stairDesigns_) {
        const auto& c = project_.analysis.combinations;
        stairDesigns_ = c.enabled ? stairs::designStairs(project_.model, project_.analysis.selfWeight, c.gammaG, c.gammaQ)
                                  : stairs::designStairs(project_.model, project_.analysis.selfWeight);
    }
    return *stairDesigns_;
}

const std::vector<stairs::ElevatorCheck>& Document::elevatorChecks() const {
    if (!elevatorChecks_) elevatorChecks_ = stairs::checkElevators(project_.model);
    return *elevatorChecks_;
}

works::Factors Document::workFactors() const {
    const auto& c = project_.analysis.combinations;
    return c.enabled ? works::Factors{c.gammaG, c.gammaQ} : works::Factors{};
}

const std::vector<works::WorkDesign>& Document::workDesigns() const {
    // Um reservatório leva décimos de segundo: só se recalcula o que muda nele.
    const auto factors = workFactors();
    auto& kept = workDesigns_;
    const auto& m = project_.model;
    if (!kept || kept->works != m.works() || kept->materials != m.materials() || kept->factors != factors)
        kept = {m.works(), m.materials(), factors, works::designWorks(m, factors)};
    return kept->designs;
}

works::WorkDesign Document::tryWork(model::Work work) const {
    auto next = project_.model;
    work.material = adoptMaterial(next, work.material);
    return works::designWork(next, work, workFactors());
}

bool Document::suggestWork(model::Work& work) const {
    auto next = project_.model;
    auto one = work;
    one.material = adoptMaterial(next, one.material);
    if (!works::suggestWork(next, one, workFactors())) return false;
    work.data = one.data;
    return true;
}

bool Document::putWork(model::Work work, int* created) {
    auto next = project_.model;
    work.material = adoptMaterial(next, work.material);
    const bool fresh = !work.id;
    int id = work.id;
    if (const auto error = next.putWork(work, fresh ? &id : nullptr)) return refuse(*error);
    if (created) *created = id;
    if (!commit(next, fresh ? tr("Criar peça") : tr("Alterar peça"))) return false;
    selectWorks({id});
    return true;
}

bool Document::removeWorks(const QSet<int>& ids) {
    auto next = project_.model;
    for (int id : ids) next.removeWork(id);
    return commit(next, tr("Excluir muro, reservatório ou consolo"));
}

int Document::createStairs(const model::Stair& data, const std::vector<stairs::Bay>& bays, int side, bool beams) {
    auto next = project_.model;
    const auto& c = project_.analysis.combinations;
    QSet<int> made;
    int added = 0;
    for (const auto& bay : bays) {
        auto stair = data;
        stair.id = 0;
        stair.material = adoptMaterial(next, stair.material);
        if (const auto error = stairs::fit(next, bay, side, stair)) return refuse(*error), 0;
        if (beams && stairs::needsLandingBeam(next, stair)) {
            if (const auto error = stairs::addLandingBeam(next, stair)) return refuse(*error), 0;
            ++added;
        }
        if (const auto least = stairs::leastThickness(next, stair, project_.analysis.selfWeight, c.enabled ? c.gammaG : 1.4,
                                                      c.enabled ? c.gammaQ : 1.4))
            stair.thickness = *least;
        int id = 0;
        if (const auto error = next.putStair(stair, &id)) return refuse(*error), 0;
        made.insert(id);
    }
    if (made.isEmpty() || !commit(next, tr("Escadas"))) return 0;
    selectStairs(made);
    emit message(tr("%1 escada(s) criada(s).").arg(made.size()) +
                 (added ? " " + tr("%1 viga(s) de patamar criada(s), com a seção da viga de chegada.").arg(added) : QString()));
    return static_cast<int>(made.size());
}

bool Document::putStair(model::Stair stair, int* created) {
    auto next = project_.model;
    stair.material = adoptMaterial(next, stair.material);
    if (const auto error = next.putStair(stair, created)) return refuse(*error);
    return commit(next, tr("Escada"));
}

bool Document::changeStairs(const QSet<int>& ids, const std::function<void(model::Stair&)>& change) {
    auto next = project_.model;
    for (int id : ids) {
        if (!next.stairs().count(id)) continue;
        auto stair = next.stairs().at(id);
        change(stair);
        stair.material = adoptMaterial(next, stair.material);
        if (const auto error = next.putStair(stair)) return refuse(*error);
    }
    return commit(next, tr("Alterar escadas"));
}

bool Document::addLandingBeam(int stair) {
    auto next = project_.model;
    if (!next.stairs().count(stair)) return false;
    if (!stairs::needsLandingBeam(next, next.stairs().at(stair)))
        return refuse("O patamar desta escada não precisa de viga nova.");
    if (const auto error = stairs::addLandingBeam(next, next.stairs().at(stair))) return refuse(*error);
    return commit(next, tr("Viga do patamar"));
}

bool Document::putElevator(const model::Elevator& elevator, int* created) {
    auto next = project_.model;
    if (const auto error = next.putElevator(elevator, created)) return refuse(*error);
    return commit(next, tr("Elevador"));
}

bool Document::changeElevators(const QSet<int>& ids, const std::function<void(model::Elevator&)>& change) {
    auto next = project_.model;
    for (int id : ids) {
        if (!next.elevators().count(id)) continue;
        auto elevator = next.elevators().at(id);
        change(elevator);
        if (const auto error = next.putElevator(elevator)) return refuse(*error);
    }
    return commit(next, tr("Alterar elevadores"));
}

bool Document::removeStairs(const QSet<int>& ids) {
    auto next = project_.model;
    for (int id : ids) id > 0 ? next.removeStair(id) : next.removeElevator(-id);
    return commit(next, tr("Excluir escadas ou elevadores"));
}

bool Document::editSlabs(const QSet<int>& ids, const model::Slab& model) {
    auto next = project_.model;
    for (int id : ids) {
        if (!next.slabs().count(id)) continue;
        auto slab = model;
        slab.id = id;
        slab.copyShape(next.slabs().at(id));
        copyGroups(slab, next.slabs().at(id));
        slab.material = adoptMaterial(next, slab.material);
        if (const auto error = next.putSlab(slab)) return refuse(*error);
    }
    return commit(next, tr("Alterar lajes"));
}

bool Document::changeSlabs(const QSet<int>& ids, const std::function<void(model::Slab&)>& change) {
    auto next = project_.model;
    for (int id : ids) {
        if (!next.slabs().count(id)) continue;
        auto slab = next.slabs().at(id);
        change(slab);
        slab.material = adoptMaterial(next, slab.material);
        if (const auto error = next.putSlab(slab)) return refuse(*error);
    }
    return commit(next, tr("Alterar lajes"));
}

foundations::Loads Document::footingLoads(int node, int column) const {
    foundations::Loads out;
    if (!solved()) return out;
    const auto at = [node](const auto& results) { return foundations::reactionAt(results, node); };
    const auto base = results_ ? at(*results_) : at(*spatial_);
    const auto times = [](std::array<double, 6> r, double k) {
        for (double& v : r) v *= k;
        return r;
    };
    if (combined_) {
        const auto& o = project_.analysis.combinations;
        const bool single = o.gammaG == o.gammaQ && o.gammaG == o.gammaW && o.gammaG > 0;
        out.soil.push_back({combined_->base.name() + " (" + combined_->base.formula() + ")", base});
        for (std::size_t i = 0; i < combined_->list.size(); ++i) {
            const auto& c = combined_->list[i];
            const auto& a = combined_->analyses[i];
            if (!a.results && !a.spatial) continue;
            auto r = a.results ? at(*a.results) : at(*a.spatial);
            if (a.spatial) {
                // Contravento em X que só puxa: a diagonal esticada leva a horizontal das duas.
                const auto more = metal::addedPull(project_.model, node, [&](int tie) {
                    for (const auto& p : a.spatial->pieces)
                        if (p.element == tie) return p.at(solver::Effort::Axial, p.s0);
                    return 0.0;
                });
                r[0] -= more.x, r[1] -= more.y;
            }
            const std::string name = c.name() + " (" + c.formula() + ")";
            if (c.state == solver::LimitState::Rare) out.soil.push_back({name, r});
            if (c.state != solver::LimitState::Ultimate) continue;
            out.ultimate.push_back({name, r});
            // A tensão admissível é comparada também com as últimas divididas por γf: a
            // sobrecarga e o vento juntos, com ψ0, passam da combinação rara.
            if (single && !c.imposed() && c.factors[0] == o.gammaG) {
                auto plain = c;
                plain.state = solver::LimitState::Rare;
                for (double& k : plain.factors) k /= o.gammaG;
                out.soil.push_back({c.name() + " ÷ " + units::formatDecimal(o.gammaG) + " (" + plain.formula() + ")",
                                    times(r, 1 / o.gammaG)});
            }
        }
    } else {
        out.soil.push_back({"Carregamento lançado", base});
        out.ultimate.push_back({"Carregamento lançado × 1,4", times(base, 1.4)});
    }
    if (const auto found = columns_.find(project_.model.detailOf(column)); found != columns_.end())
        if (const auto* lance = found->second.lanceOf(column); lance && lance->bars()) out.starter = lance->phi;
    return out;
}

foundations::Loads Document::footingLoads(const model::StructuralModel& m, const model::Footing& f) const {
    using model::FootingKind;
    const auto of = [&](int node) {
        int column = 0;
        foundations::checkNode(m, node, &column);
        return footingLoads(node, column);
    };
    auto out = of(f.node);
    if (f.elastic()) {
        for (int node : f.others) {
            auto other = of(node);
            out.others.push_back({std::move(other.soil), std::move(other.ultimate), other.starter});
        }
        return out;
    }
    if (f.kind == FootingKind::Boundary || f.kind == FootingKind::Combined) {
        auto other = of(f.partner);
        // Viga de equilíbrio que chega a um pilar da associada: o alívio é desprezado; o acréscimo, não.
        if (f.kind == FootingKind::Combined)
            for (const auto& [id, g] : m.footings()) {
                if (g.kind != FootingKind::Boundary || (g.partner != f.node && g.partner != f.partner)) continue;
                const auto lifts = foundations::strapLifts(m, g, of(g.node));
                auto& hit = g.partner == f.node ? out : other;
                for (const auto& [cases, extra] : {std::pair{&hit.soil, &lifts[0]}, std::pair{&hit.ultimate, &lifts[1]}})
                    for (std::size_t i = 0; i < cases->size() && i < extra->size(); ++i) (*cases)[i].reaction[2] += std::max(0.0, -(*extra)[i]);
            }
        out.partnerSoil = other.soil, out.partnerUltimate = other.ultimate, out.partnerStarter = other.starter;
        return out;
    }
    std::vector<double> soil(out.soil.size(), 0), ultimate(out.ultimate.size(), 0);
    bool pulled = false;
    for (const auto& [id, g] : m.footings()) {
        if (g.kind != FootingKind::Boundary || g.partner != f.node || g.node == f.node) continue;
        const auto lifts = foundations::strapLifts(m, g, of(g.node));
        if (lifts[0].size() != soil.size() || lifts[1].size() != ultimate.size()) continue;
        pulled = true;
        for (std::size_t i = 0; i < soil.size(); ++i) soil[i] += lifts[0][i];
        for (std::size_t i = 0; i < ultimate.size(); ++i) ultimate[i] += lifts[1][i];
    }
    if (pulled)
        for (const auto& [cases, lifts, extra] : {std::tuple{&out.soil, &soil, &out.extraSoil}, std::tuple{&out.ultimate, &ultimate, &out.extraUltimate}})
            for (std::size_t i = 0; i < cases->size(); ++i) {
                auto c = (*cases)[i];
                c.reaction[2] -= (*lifts)[i];
                c.name += (*lifts)[i] > 0 ? ", com o alívio da viga de equilíbrio" : ", com a viga de equilíbrio";
                if (c.reaction[2] > 0) extra->push_back(c);
            }
    return out;
}

const std::map<int, foundations::FootingDesign>& Document::footingDesigns() const {
    if (!footingDesigns_) {
        footingDesigns_.emplace();
        const auto blocked = designBlocked();
        for (const auto& [id, f] : project_.model.footings()) {
            auto design = foundations::designFooting(project_.model, f, footingLoads(project_.model, f));
            if (!blocked.empty() && design.errors.empty()) design.errors.push_back(blocked);
            foundations::addStarters(project_.model, f, columns_, design);
            footingDesigns_->emplace(id, std::move(design));
        }
        foundations::shareSliding(project_.model, *footingDesigns_);
    }
    return *footingDesigns_;
}

int Document::createFootings(const model::Footing& data, const QSet<int>& nodes, int limitSide) {
    using model::FootingKind;
    std::vector<int> places;
    const bool limitX = limitSide < 2;
    const int inward = limitSide % 2 ? -1 : 1;  // para dentro do terreno
    // Sapata corrida e radier: os outros pilares de cada fundação, pelo nó que a identifica.
    std::map<int, std::vector<int>> shared;
    if (data.elastic()) {
        const auto& m = project_.model;
        std::vector<int> all;
        for (const auto& [node, support] : m.supports())
            if (nodes.isEmpty() ? foundations::checkNode(m, node).empty() : nodes.contains(node)) all.push_back(node);
        const bool strip = data.kind == FootingKind::Strip, alongX = limitSide == 0;
        // Uma por cota e, na corrida, por alinhamento.
        const auto place = [&](int node) {
            const auto p = m.point3d(node);
            const auto round = [](double v) { return std::lround(v * 50); };
            return std::array<long, 2>{round(p.z), strip ? round(alongX ? p.y : p.x) : 0};
        };
        std::map<std::array<long, 2>, std::vector<int>> lines;
        for (int node : all) lines[place(node)].push_back(node);
        for (auto& [key, line] : lines) {
            std::sort(line.begin(), line.end(), [&](int a, int b) {
                const auto p = m.point3d(a), q = m.point3d(b);
                return std::abs(p.y - q.y) > 0.011 ? p.y < q.y : p.x < q.x;
            });
            if (strip && line.size() < 2) {
                if (!nodes.isEmpty()) emit message(tr("N%1 ficou de fora: não há outro pilar escolhido no mesmo alinhamento.").arg(line.front()));
                continue;
            }
            places.push_back(line.front());
            shared[line.front()].assign(line.begin() + 1, line.end());
        }
        if (places.empty()) {
            refuse(strip ? "A sapata corrida precisa de dois ou mais pilares alinhados na direção escolhida."
                         : "Não há apoio de pilar para o radier.");
            return 0;
        }
    } else if (data.kind == FootingKind::Combined) {
        places = {data.node};
    } else if (data.kind == FootingKind::Boundary && nodes.isEmpty()) {
        // Os pilares a menos de 50 cm do mais próximo da divisa.
        double nearest = 1e300;
        const auto off = [&](int node) {
            const auto p = project_.model.point3d(node);
            return inward * (limitX ? p.x : p.y);
        };
        for (const auto& [node, support] : project_.model.supports())
            if (foundations::checkNode(project_.model, node).empty()) nearest = std::min(nearest, off(node));
        for (const auto& [node, support] : project_.model.supports())
            if (foundations::checkNode(project_.model, node).empty() && off(node) < nearest + 0.5) places.push_back(node);
        if (places.empty()) {
            refuse("Não há apoio de pilar para uma sapata de divisa.");
            return 0;
        }
    } else if (nodes.isEmpty()) {
        places = foundations::freeNodes(project_.model);
        if (places.empty()) {
            refuse("Não há apoio livre para uma sapata: ela precisa de um apoio com um pilar vertical de seção "
                   "Retangular, Quadrada ou Circular.");
            return 0;
        }
    } else {
        for (int node : nodes)
            if (project_.model.supports().count(node)) places.push_back(node);
        if (places.empty()) {
            refuse("Selecione os apoios que recebem sapata.");
            return 0;
        }
        std::sort(places.begin(), places.end());
    }
    if (!solved() && !analyze()) return 0;
    if (const auto blocked = designBlocked(); !blocked.empty()) {
        refuse(blocked);
        return 0;
    }
    auto next = project_.model;
    const int material = adoptMaterial(next, data.material);
    int created = 0;
    QStringList refused, replaced;
    for (int node : places) {
        auto footing = data;
        footing.id = 0, footing.node = node, footing.material = material;
        if (const auto found = shared.find(node); found != shared.end()) {
            footing.others = found->second;
            // Os pilares só podem ter esta fundação.
            for (int id = next.footingUnder(node); id && next.footings().at(id).node != node; id = next.footingUnder(node)) {
                replaced << QString::fromStdString(foundations::nameOf(next.footings().at(id)));
                next.removeFooting(id);
            }
            for (int other : footing.others)
                while (const int id = next.footingUnder(other)) {
                    if (next.footings().at(id).node == node) break;
                    replaced << QString::fromStdString(foundations::nameOf(next.footings().at(id)));
                    next.removeFooting(id);
                }
        }
        if (const int old = next.footingAt(node)) copyGroups(footing, next.footings().at(old));
        std::string why = foundations::checkNode(next, node);
        if (why.empty() && footing.kind == FootingKind::Boundary && !footing.partner) {
            footing.partner = foundations::alignedColumn(next, node, limitX, inward);
            if (!footing.partner) why = "não há pilar alinhado para dentro do terreno, para a viga de equilíbrio.";
        }
        if (why.empty() && footing.kind == FootingKind::Combined)
            if (const int old = next.footingAt(footing.partner)) {
                replaced << QString::fromStdString(foundations::nameOf(next.footings().at(old)));
                next.removeFooting(old);
            }
        std::optional<model::Footing> sized;
        if (why.empty()) sized = foundations::sizeFooting(next, footing, footingLoads(next, footing), &why);
        if (sized)
            if (const auto error = next.putFooting(*sized)) why = *error, sized.reset();
        if (sized) ++created;
        else refused << tr("N%1: %2").arg(node).arg(QString::fromStdString(why));
    }
    if (created) {
        undo_.beginMacro(tr("Sapatas"));
        commit(next, tr("Sapatas"));
        QSet<int> made;
        for (int node : places)
            if (const int id = project_.model.footingAt(node)) made.insert(id);
        settleFootings(made);
        undo_.endMacro();
    }
    if (created) emit message(tr("%1 fundação(ões) dimensionada(s).").arg(created));
    if (created && !replaced.isEmpty()) emit message(tr("A fundação nova tomou o lugar de %1.").arg(replaced.join(", ")));
    for (const auto& text : refused) emit message(tr("Fundação não criada. %1").arg(text));
    return created;
}

int Document::createGroundBeams(double width, double height, int material, double wall, double cover, const QSet<int>& nodes) {
    auto next = project_.model;
    const auto spans = foundations::groundSpans(next, {nodes.begin(), nodes.end()});
    if (spans.empty()) {
        refuse("Não há vão livre entre fundações vizinhas, alinhadas em X ou em Y.");
        return 0;
    }
    const int own = adoptMaterial(next, material), section = sizing::sectionFor(next, {width, height});
    if (!own || !section) {
        refuse("Escolha o concreto e uma seção válida para as vigas baldrame.");
        return 0;
    }
    std::vector<int> bars;
    for (const auto& [a, b] : spans) {
        int id = 0;
        if (const auto error = next.addElement(a, b, &id)) return refuse(*error), 0;
        bars.push_back(id);
    }
    if (const auto error = next.assign(bars, own, section)) return refuse(*error), 0;
    if (wall > 0)
        for (int id : bars) {
            model::Load load{0, model::LoadType::Distributed, -wall};
            if (const auto error = next.addLoadOnElement(load, id, 0, next.length(id))) return refuse(*error), 0;
        }
    // Uma viga por alinhamento, já com o cobrimento contra o solo.
    std::set<int> left(bars.begin(), bars.end());
    while (!left.empty()) {
        std::vector<int> line{*left.begin()};
        left.erase(left.begin());
        for (bool grown = true; grown;) {
            grown = false;
            for (int id : left) {
                auto trial = line;
                trial.push_back(id);
                if (!concrete::checkBeam(next, trial).empty()) continue;
                line = trial, left.erase(id), grown = true;
                break;
            }
        }
        concrete::BeamDetail detail;
        detail.elements = line;
        detail.params.fck = std::clamp(next.materials().at(own).strengthCompression, 20e6, 50e6);
        detail.params.cover = cover;
        if (const auto error = next.setDetail(detail)) return refuse(*error), 0;
    }
    if (!commit(next, tr("Vigas baldrame"))) return 0;
    analyze();
    emit message(tr("%1 viga(s) baldrame criada(s) e detalhada(s).").arg(bars.size()));
    // O peso das paredes e das vigas chega às fundações: avisa se alguma deixou de atender.
    if (solved()) {
        int failing = 0;
        for (const auto& [id, d] : footingDesigns()) failing += !d.ok();
        if (failing) emit message(tr("%1 fundação(ões) não atendem com a carga das baldrames: abra Fundações (B), marque-as e "
                                     "use Redimensionar.").arg(failing));
    }
    return static_cast<int>(bars.size());
}

bool Document::changeFootings(const QSet<int>& ids, const std::function<void(model::Footing&)>& change) {
    auto next = project_.model;
    for (int id : ids) {
        if (!next.footings().count(id)) continue;
        auto footing = next.footings().at(id);
        change(footing);
        footing.material = adoptMaterial(next, footing.material);
        if (const auto error = next.putFooting(footing)) return refuse(*error);
    }
    const bool had = solved();
    const bool done = commit(next, tr("Alterar sapatas"));
    // O solo elástico muda os esforços: quem tinha resultados continua com eles.
    if (done && had && !solved()) analyze();
    return done;
}

void Document::settleFootings(const QSet<int>& ids) {
    for (int pass = 0; pass < 5; ++pass) {
        if (!solved() && !analyze()) return;
        if (!designBlocked().empty()) return;
        auto next = project_.model;
        bool changed = false;
        for (int id : ids) {
            const auto found = next.footings().find(id);
            if (found == next.footings().end() || footingDesigns().at(id).ok()) continue;
            const auto sized = foundations::sizeFooting(next, found->second, footingLoads(next, found->second));
            if (sized && *sized != found->second && !next.putFooting(*sized)) changed = true;
        }
        if (!changed) return;
        commit(next, tr("Dimensionar sapatas"));
    }
}

bool Document::resizeFootings(const QSet<int>& ids, bool anyPiles) {
    if (!solved() && !analyze()) return false;
    if (const auto blocked = designBlocked(); !blocked.empty()) return refuse(blocked);
    auto next = project_.model;
    for (int id : ids) {
        const auto found = next.footings().find(id);
        if (found == next.footings().end()) continue;
        std::string why;
        auto wanted = found->second;
        if (anyPiles && wanted.kind == model::FootingKind::PileCap) wanted.piles = 0;
        const auto sized = foundations::sizeFooting(next, wanted, footingLoads(next, wanted), &why);
        if (!sized) return refuse(foundations::nameOf(found->second) + ": " + why);
        if (const auto error = next.putFooting(*sized)) return refuse(*error);
    }
    undo_.beginMacro(tr("Dimensionar sapatas"));
    const bool done = commit(next, tr("Dimensionar sapatas"));
    settleFootings(ids);
    undo_.endMacro();
    return done;
}

bool Document::removeFootings(const QSet<int>& ids) {
    auto next = project_.model;
    for (int id : ids) next.removeFooting(id);
    const bool had = solved();
    const bool done = commit(next, tr("Excluir sapatas"));
    if (done && had && !solved()) analyze();
    return done;
}

bool Document::removeSlabs(const QSet<int>& ids) {
    auto next = project_.model;
    for (int id : ids) next.removeSlab(id);
    return commit(next, tr("Excluir lajes"));
}

bool Document::applyWind(const actions::WindSettings& settings) {
    if (settings.shed.on) {
        const auto wind = actions::computeShedWind(project_.model, settings);
        if (!wind.errors.empty()) return refuse(wind.errors.front());
        auto next = project_.model;
        const int created = actions::applyShedWind(next, wind);
        if (settings != project_.wind) project_.wind = settings, settingsModified_ = true;
        if (!commit(next, tr("Vento"))) return false;
        emit changed();
        emit message(tr("Vento no galpão: %1 carga(s) nas paredes e no telhado, em %2 sentido(s).").arg(created).arg(wind.cases.size()));
        return true;
    }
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

bool Document::setPurchase(const concrete::Purchase& purchase) {
    if (const auto wrong = concrete::checkPurchase(purchase); !wrong.empty()) return refuse(wrong);
    if (purchase == project_.purchase) return true;
    project_.purchase = purchase;
    settingsModified_ = true;
    emit changed();
    return true;
}

std::map<int, std::array<double, 2>> Document::columnFeet() const {
    std::map<int, std::array<double, 2>> feet;
    if (!solved()) return feet;
    for (const auto& [node, support] : project_.model.supports()) {
        int column = 0;
        if (!foundations::checkNode(project_.model, node, &column).empty()) continue;
        const auto loads = footingLoads(node, column);
        if (loads.soil.empty()) continue;
        auto& range = feet[node] = {-1e30, 1e30};
        for (const auto& c : loads.soil) range[0] = std::max(range[0], c.reaction[2]), range[1] = std::min(range[1], c.reaction[2]);
    }
    return feet;
}

concrete::Takeoff Document::takeoff() const {
    return concrete::takeoff(project_.model, designs_, columnDesigns(), slabDesigns(), footingDesigns(), stairDesigns(),
                             project_.purchase.stock, workDesigns(), jointDesigns(), steelDesigns());
}

const std::vector<concrete::CutGroup>& Document::cutting(const concrete::Takeoff& takeoff) const {
    decltype(cutsOf_) now;
    for (const auto& piece : takeoff.pieces)
        now.emplace_back(piece.place, piece.number, piece.diameter, piece.grade, piece.quantity, piece.length, piece.lap);
    if (now != cutsOf_ || cutsStock_ != project_.purchase.stock) {
        cuts_ = concrete::cutting(takeoff.pieces, project_.purchase.stock);
        cutsOf_ = std::move(now), cutsStock_ = project_.purchase.stock;
    }
    return cuts_;
}

const metal::Shop& Document::shop() const {
    const double stock = project_.purchase.profileStock;
    if (!shop_ || shopStock_ != stock) {
        shop_.emplace(), shopStock_ = stock;
        // Só o que foi verificado e passa vai para a serralheria.
        const auto& designs = steelDesigns();
        if (!designs.empty()) {
            std::set<int> failing;
            for (const auto& [id, e] : project_.model.elements()) failing.insert(id);
            for (const auto& d : designs)
                if (d.ok())
                    for (int id : d.elements) failing.erase(id);
            *shop_ = metal::shopOf(project_.model, stock, failing);
        }
    }
    return *shop_;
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
    if (load.origin == model::LoadOrigin::WindBalance) return false;
    if (hidingAny() &&
        (load.node ? !nodeShown(load.node)
                   : std::none_of(load.segments.begin(), load.segments.end(),
                                  [this](const auto& s) { return elementShown(s.element); })))
        return false;
    if (combined_ && shown_ >= 0) {
        const auto& c = combined_->list[static_cast<std::size_t>(shown_)];
        if (c.pattern && combined_->patterns[static_cast<std::size_t>(c.pattern) - 1].unloaded.count(load.id)) return false;
        return c.factors[action] != 0;
    }
    if (combined_ && shown_ == kCharacteristic) return combined_->base.factors[action] != 0;
    // Antes de calcular, um sentido só: os outros se desenhariam por cima.
    const bool mirrored = model::isWind(load.action) && load.action != model::Action::WindXPlus && (load.action != model::Action::WindYPlus || project_.wind.shed.on);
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
    if (!error) error = next.joinGroup({elements.begin(), elements.end()}, created);
    const auto put = [&](auto piece, auto store) {
        join(piece, created);
        if (!error) error = store(piece);
    };
    for (int id : slabs_) put(next.slabs().at(id), [&](const auto& p) { return next.putSlab(p); });
    for (int id : footings_) put(next.footings().at(id), [&](const auto& p) { return next.putFooting(p); });
    for (int id : stairs_)
        if (id > 0) put(next.stairs().at(id), [&](const auto& p) { return next.putStair(p); });
        else put(next.elevators().at(-id), [&](const auto& p) { return next.putElevator(p); });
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

bool Document::changeGroups(const std::function<void(int& group, std::vector<int>& more)>& change, const QString& text) {
    auto next = project_.model;
    std::optional<std::string> error;
    const auto apply = [&](auto piece, auto put) {
        change(piece.group, piece.moreGroups);
        if (!error) error = put(piece);
    };
    for (int id : slabs_) apply(next.slabs().at(id), [&](const auto& p) { return next.putSlab(p); });
    for (int id : footings_) apply(next.footings().at(id), [&](const auto& p) { return next.putFooting(p); });
    for (int id : stairs_)
        if (id > 0) apply(next.stairs().at(id), [&](const auto& p) { return next.putStair(p); });
        else apply(next.elevators().at(-id), [&](const auto& p) { return next.putElevator(p); });
    for (int id : elements_)
        apply(next.elements().at(id), [&](const model::Element& e) {
            auto wrong = next.setGroup({id}, e.group);
            for (int group : e.moreGroups)
                if (!wrong) wrong = next.joinGroup({id}, group);
            return wrong;
        });
    if (error) return refuse(*error);
    return commit(next, text);
}

namespace {
struct Member {  // o mínimo que Membership.h pede
    int group;
    std::vector<int> moreGroups;
};
}

bool Document::joinGroup(int group, bool in) {
    return changeGroups([group, in](int& first, std::vector<int>& more) {
        Member m{first, more};
        in ? model::join(m, group) : model::leave(m, group);
        first = m.group, more = m.moreGroups;
    }, in ? tr("Pôr no grupo") : tr("Tirar do grupo"));
}

bool Document::assignGroup(int group) {
    return changeGroups([group](int& first, std::vector<int>& more) { first = group, more.clear(); }, tr("Mudar de grupo"));
}

int Document::kindOf(int element) const {
    const auto& m = project_.model;
    return m.level(element) ? kBeams : m.vertical(element) ? kColumns : kBraces;
}

namespace {
// As medidas em centímetros, "20x40": é delas que sai o nome do conjunto, não do nome da seção.
QString sizes(const model::Section& s) {
    const auto cm = [](double metres) { return QString::fromStdString(units::formatDecimal(std::round(metres * 1000) / 10)); };
    if (s.shape == "rectangle") return cm(s.dimensions.at(0)) + "x" + cm(s.dimensions.at(1));
    if (s.shape == "square") return cm(s.dimensions.at(0)) + "x" + cm(s.dimensions.at(0));
    if (s.shape == "circle") return QString::fromUtf8("⌀") + cm(s.dimensions.at(0));
    return QString::fromUtf8(" · ") + QString::fromStdString(s.name);
}
}

const std::vector<Document::GroupView>& Document::groupViews() const {
    if (views_) return *views_;
    const auto& m = project_.model;
    auto& out = views_.emplace();
    // Tipos.
    const std::tuple<int, const char*, QString> kinds[] = {
        {kBeams, "k:vigas", tr("Vigas")}, {kColumns, "k:pilares", tr("Pilares")}, {kBraces, "k:inclinadas", tr("Inclinadas")},
        {kSlabs, "k:lajes", tr("Lajes")}, {kFootings, "k:fundacoes", tr("Fundações")}, {kStairs, "k:escadas", tr("Escadas e elevadores")},
        {kWorks, "k:obras", tr("Muros, reservatórios e consolos")}};
    std::map<int, Pieces> byKind;
    for (const auto& [id, e] : m.elements()) byKind[kindOf(id)].bars << id;
    for (const auto& [id, s] : m.slabs()) byKind[kSlabs].slabs << id;
    for (const auto& [id, f] : m.footings()) byKind[kFootings].footings << id;
    for (const auto& [id, s] : m.stairs()) byKind[kStairs].stairs << id;
    for (const auto& [id, e] : m.elevators()) byKind[kStairs].stairs << -id;
    for (const auto& [id, w] : m.works()) byKind[kWorks].works << id;
    for (const auto& [kind, key, name] : kinds)
        if (byKind.count(kind)) out.push_back({key, name, Family::Kind, kind, byKind[kind]});
    // Pavimentos: as cotas das vigas horizontais e das lajes. Pilares e inclinadas são do piso que
    // alcançam; fundações, do piso mais baixo.
    std::vector<double> floors;
    const auto level = [&](int node) { return m.nodes().at(node).y; };
    for (const auto& [id, e] : m.elements())
        if (m.level(id)) floors.push_back(level(e.start));
    for (const auto& [id, s] : m.slabs()) floors.push_back(level(s.corners[0]));
    std::sort(floors.begin(), floors.end());
    floors.erase(std::unique(floors.begin(), floors.end(), [](double a, double b) { return b - a < 0.01; }), floors.end());
    if (floors.size() > 1 || (floors.size() == 1 && byKind.size() > 1)) {
        std::map<std::size_t, Pieces> byFloor;
        const auto floorOf = [&](double z) {  // o primeiro piso nesta cota ou acima dela
            const auto found = std::find_if(floors.begin(), floors.end(), [z](double f) { return f > z - 0.01; });
            return static_cast<std::size_t>(std::min<std::ptrdiff_t>(found - floors.begin(), static_cast<std::ptrdiff_t>(floors.size()) - 1));
        };
        for (const auto& [id, e] : m.elements()) byFloor[floorOf(std::max(level(e.start), level(e.end)))].bars << id;
        for (const auto& [id, s] : m.slabs()) byFloor[floorOf(level(s.corners[0]))].slabs << id;
        for (const auto& [id, f] : m.footings()) byFloor[0].footings << id;
        for (const auto& [id, s] : m.stairs()) byFloor[floorOf(level(s.node))].stairs << id;
        for (const auto& [id, e] : m.elevators()) byFloor[floorOf(level(e.corners[0]))].stairs << -id;
        for (const auto& [floor, pieces] : byFloor)
            out.push_back({QString("z:%1").arg(std::lround(floors[floor] * 1000)),
                           tr("Cota %1 m").arg(QString::number(floors[floor], 'f', 2).replace('.', ',')), Family::Floor, 0, pieces});
    }
    // Seções: V20x40, P20x40, L12 (espessura da laje).
    std::map<QString, GroupView> bySection;
    const auto into = [&](const QString& name) -> Pieces& {
        auto& view = bySection[name];
        view.key = "s:" + name, view.name = name, view.family = Family::Section;
        return view.pieces;
    };
    for (const auto& [id, e] : m.elements()) {
        const auto section = m.sections().find(e.section);
        const int kind = kindOf(id);
        const QString letter = kind == kBeams ? "V" : kind == kColumns ? "P" : "E";
        into(section == m.sections().end() ? tr("%1 sem seção").arg(letter) : letter + sizes(section->second)).bars << id;
    }
    for (const auto& [id, s] : m.slabs())
        into(tr("Laje h %1").arg(QString::fromStdString(units::formatDecimal(std::round(s.thickness * 1000) / 10)))).slabs << id;
    std::vector<std::pair<QString, QString>> names;
    for (const auto& [name, view] : bySection) names.emplace_back(name, name);
    sortByName(names);
    for (const auto& [name, key] : names) out.push_back(bySection.at(key));
    // Os do usuário.
    std::map<int, Pieces> own;
    const auto add = [&](const auto& piece, QSet<int> Pieces::*where, int id) {
        for (int group : groupsOf(piece)) (own[group].*where) << id;
    };
    for (const auto& [id, e] : m.elements()) add(e, &Pieces::bars, id);
    for (const auto& [id, s] : m.slabs()) add(s, &Pieces::slabs, id);
    for (const auto& [id, f] : m.footings()) add(f, &Pieces::footings, id);
    for (const auto& [id, s] : m.stairs()) add(s, &Pieces::stairs, id);
    for (const auto& [id, e] : m.elevators()) add(e, &Pieces::stairs, -id);
    std::vector<std::pair<QString, int>> mine;
    for (const auto& [id, name] : m.groups()) mine.emplace_back(QString::fromStdString(name), id);
    sortByName(mine);
    for (const auto& [name, id] : mine) out.push_back({QString("g:%1").arg(id), name, Family::Own, id, own[id]});
    return out;
}

Document::Pieces Document::cross(const QStringList& keys) const {
    std::map<Family, Pieces> families;
    for (const auto& view : groupViews())
        if (keys.contains(view.key)) {
            auto& f = families[view.family];
            f.bars += view.pieces.bars, f.slabs += view.pieces.slabs, f.footings += view.pieces.footings, f.stairs += view.pieces.stairs, f.works += view.pieces.works;
        }
    Pieces out;
    bool first = true;
    for (const auto& [family, f] : families) {
        if (first) out = f;
        else out.bars &= f.bars, out.slabs &= f.slabs, out.footings &= f.footings, out.stairs &= f.stairs, out.works &= f.works;
        first = false;
    }
    return out;
}

bool Document::selectPieces(const Pieces& p) {
    if (!p.bars.isEmpty()) select({}, p.bars);
    else if (!p.slabs.isEmpty()) selectSlabs(p.slabs);
    else if (!p.footings.isEmpty()) selectFootings(p.footings);
    else if (!p.stairs.isEmpty()) selectStairs(p.stairs);
    else if (!p.works.isEmpty()) selectWorks(p.works);
    return p.count() > 0;
}

const Document::Pieces& Document::hidden() const {
    if (hidden_) return *hidden_;
    auto& out = hidden_.emplace();
    const auto& m = project_.model;
    const auto hide = [&](const auto& piece, QSet<int>& where, int id, int kind) {
        const auto& v = visibility_;
        const auto mine = groupsOf(piece);
        if (v.kinds.contains(kind) || (mine.empty() && v.groups.contains(kind)) ||
            std::any_of(mine.begin(), mine.end(), [&v](int g) { return v.groups.contains(g); }))
            where << id;
    };
    for (const auto& [id, e] : m.elements()) hide(e, out.bars, id, kindOf(id));
    for (const auto& [id, s] : m.slabs()) hide(s, out.slabs, id, kSlabs);
    for (const auto& [id, f] : m.footings()) hide(f, out.footings, id, kFootings);
    for (const auto& [id, s] : m.stairs()) hide(s, out.stairs, id, kStairs);
    for (const auto& [id, e] : m.elevators()) hide(e, out.stairs, -id, kStairs);
    if (visibility_.kinds.contains(kWorks))
        for (const auto& [id, w] : m.works()) out.works << id;
    if (!visibility_.views.isEmpty())
        for (const auto& view : groupViews())
            if (visibility_.views.contains(view.key))
                out.bars += view.pieces.bars, out.slabs += view.pieces.slabs, out.footings += view.pieces.footings, out.stairs += view.pieces.stairs, out.works += view.pieces.works;
    if (!visibility_.only.isEmpty()) {
        const Pieces kept = cross(visibility_.only);
        for (const auto& [id, e] : m.elements()) if (!kept.bars.contains(id)) out.bars << id;
        for (const auto& [id, s] : m.slabs()) if (!kept.slabs.contains(id)) out.slabs << id;
        for (const auto& [id, f] : m.footings()) if (!kept.footings.contains(id)) out.footings << id;
        for (const auto& [id, s] : m.stairs()) if (!kept.stairs.contains(id)) out.stairs << id;
        for (const auto& [id, e] : m.elevators()) if (!kept.stairs.contains(-id)) out.stairs << -id;
        for (const auto& [id, w] : m.works()) if (!kept.works.contains(id)) out.works << id;
    }
    return out;
}

void Document::setKindShown(int kind, bool shown) {
    auto wanted = visibility_;
    if (shown) wanted.kinds.remove(kind);
    else wanted.kinds.insert(kind);
    setVisibility(std::move(wanted));
}

bool Document::viewShown(const GroupView& view) const {
    const auto& v = visibility_;
    if (!v.only.isEmpty() && !v.only.contains(view.key)) {
        // Vendo só alguns: marcado é o que ainda tem peça à vista.
        const auto& gone = hidden();
        return !(gone.bars.contains(view.pieces.bars) && gone.slabs.contains(view.pieces.slabs) && gone.footings.contains(view.pieces.footings) &&
                 gone.stairs.contains(view.pieces.stairs) && gone.works.contains(view.pieces.works));
    }
    return view.family == Family::Kind ? !v.kinds.contains(view.id) : view.family == Family::Own ? !v.groups.contains(view.id) : !v.views.contains(view.key);
}

void Document::setViewShown(const GroupView& view, bool shown) {
    auto wanted = visibility_;
    const auto set = [shown](auto& where, const auto& what) { shown ? void(where.remove(what)) : void(where.insert(what)); };
    if (view.family == Family::Kind) set(wanted.kinds, view.id);
    else if (view.family == Family::Own) set(wanted.groups, view.id);
    else set(wanted.views, view.key);
    // Marcar algo que "ver só" deixou de fora volta a mostrar tudo, menos o que está desmarcado.
    if (shown && !wanted.only.isEmpty() && !wanted.only.contains(view.key)) wanted.only.clear();
    setVisibility(std::move(wanted));
}

void Document::showOnly(const QStringList& keys) {
    Visibility wanted;
    wanted.only = keys;
    setVisibility(std::move(wanted));
}

void Document::setVisibility(Visibility wanted) {
    if (wanted == visibility_) return;
    visibility_ = std::move(wanted);
    shownNodes_.reset(), hidden_.reset();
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
    QSet<int> slabs = slabs_, footings = footings_, passages = stairs_;
    passages.removeIf([this](int id) { return !stairShown(id); });
    QSet<int> others = works_;
    others.removeIf([this](int id) { return !workShown(id); });
    slabs.removeIf([this](int id) { return !slabShown(project_.model.slabs().at(id)); });
    footings.removeIf([this](int id) { return !footingShown(project_.model.footings().at(id)); });
    emit visibilityChanged();
    if (!slabs_.isEmpty()) selectSlabs(slabs);
    else if (!footings_.isEmpty()) selectFootings(footings);
    else if (!stairs_.isEmpty()) selectStairs(passages);
    else if (!works_.isEmpty()) selectWorks(others);
    else select(nodes, elements, loads, supports);
}

bool Document::elementShown(int id) const { return !hidingAny() || !hidden().bars.contains(id); }

bool Document::nodeShown(int id) const {
    if (!hidingAny()) return true;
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

bool Document::slabShown(const model::Slab& slab) const { return !hidingAny() || !hidden().slabs.contains(slab.id); }
bool Document::footingShown(const model::Footing& footing) const { return !hidingAny() || !hidden().footings.contains(footing.id); }
bool Document::workShown(int id) const { return !hidingAny() || !hidden().works.contains(id); }
bool Document::stairShown(int id) const { return !hidingAny() || !hidden().stairs.contains(id); }

void Document::restore(const model::StructuralModel& m) {
    // Mudar só os grupos ou as sapatas não invalida o cálculo.
    // Com o prédio e a fundação juntos, mudar o radier ou a sapata corrida muda os esforços.
    const auto elastic = [](const model::StructuralModel& one) {
        auto out = one.footings();
        std::erase_if(out, [](const auto& f) { return !f.second.elastic(); });
        return out;
    };
    const bool sameBeds = !project_.analysis.soilShared ||
                          (elastic(project_.model) == elastic(m) && (elastic(m).empty() || project_.model.materials() == m.materials()));
    const bool sameAnalysis = sameBeds && project_.model.sameAnalysis(m);
    const bool sameFootings = project_.model.footings() == m.footings() && project_.model.materials() == m.materials();
    const bool sameWorks = project_.model.works() == m.works();
    const bool sameJoints = project_.model.joints() == m.joints();
    const bool sameSteel = project_.model.elements().size() == m.elements().size() &&
                           std::all_of(m.elements().begin(), m.elements().end(), [&](const auto& e) {
                               const auto old = project_.model.elements().find(e.first);
                               return old != project_.model.elements().end() && old->second.steel == e.second.steel;
                           });
    project_.model = m;
    footingDesigns_.reset(), steelDesigns_.reset(), jointDesigns_.reset(), jointEnds_.reset(), shop_.reset();
    shownNodes_.reset(), hidden_.reset(), views_.reset(), lines_.reset(), positions_.reset();
    // Um conjunto que deixou de existir não pode continuar escondendo, nem deixar a tela vazia.
    if (hidingAny()) {
        QSet<QString> alive;
        for (const auto& view : groupViews()) alive << view.key;
        auto wanted = visibility_;
        wanted.groups.removeIf([&](int id) { return id > 0 && !m.groups().count(id); });
        wanted.views.removeIf([&](const QString& key) { return !alive.contains(key); });
        wanted.only.removeIf([&](const QString& key) { return !alive.contains(key); });
        if (!(wanted == visibility_)) {
            visibility_ = wanted;
            hidden_.reset();
            emit visibilityChanged();
        }
    }
    slabs_.removeIf([&](int id) { return !m.slabs().count(id) || !slabShown(m.slabs().at(id)); });
    footings_.removeIf([&](int id) { return !m.footings().count(id) || !footingShown(m.footings().at(id)); });
    stairs_.removeIf([&](int id) { return !(id > 0 ? m.stairs().count(id) : m.elevators().count(-id)) || !stairShown(id); });
    works_.removeIf([&](int id) { return !m.works().count(id) || !workShown(id); });
    if (sameAnalysis) {
        elements_.removeIf([&](int id) { return !elementShown(id); });
        nodes_.removeIf([&](int id) { return !nodeShown(id); });
        // Ligação de aço trocada: os estribos do topo do pilar que ela pede também mudam.
        if ((!sameJoints || !sameSteel) && solved() && !columns_.empty()) {
            const auto before = std::exchange(topTies_, topTies());
            for (auto& [id, design] : columns_) {
                const int head = headOf(project_.model, design.elements);
                const auto was = before.find(head);
                const auto is = std::as_const(topTies_).find(head);
                if ((was == before.end() ? 0 : was->second) != (is == topTies_.end() ? 0 : is->second) && project_.model.details().count(id)) design = columnFor(project_.model.details().at(id));
            }
        }
        emit changed();
        if ((!sameFootings || !sameWorks || !sameSteel || !sameJoints) && solved()) emit resultsChanged();
        emit selectionChanged();
        return;
    }
    forgetFloors();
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

void Document::adopt(const persistence::Project& project) {
    reset();
    project_ = project;
}

bool Document::applyStudy(const model::StructuralModel& from, const model::StructuralModel& to) {
    if (!(from == project_.model)) return refuse("O projeto mudou depois do estudo: rode o estudo de novo.");
    return commit(to, tr("Aplicar otimização do prédio"), true) && analyze();
}

void Document::restoreWind(const actions::WindSettings& settings) {
    if (settings == project_.wind) return;
    project_.wind = settings, settingsModified_ = true;
    emit changed();
}

bool Document::adoptRoof(const persistence::Project& made) {
    if (!(made.analysis == project_.analysis)) setAnalysisOptions(made.analysis);
    undo_.beginMacro(tr("Montar cobertura"));
    if (made.wind != project_.wind) undo_.push(new WindChange(this, project_.wind, made.wind));
    const bool done = commit(made.model, tr("Montar cobertura"), true);
    undo_.endMacro();
    return done && analyze();
}

foundations::Gap Document::buriedGap() const {
    const auto& m = project_.model;
    if (!project_.wind.shed.on || m.footings().empty() || m.nodes().empty()) return {};
    double lowest = 1e30;
    for (const auto& [node, support] : m.supports()) lowest = std::min(lowest, m.point3d(node).z);
    // Só os apoios do pé do galpão: os que estão na cota mais baixa.
    auto out = foundations::buriedGap(m, lowest - project_.wind.shed.below);
    std::erase_if(out.footings, [&](int id) { return m.point3d(m.footings().at(id).node).z > lowest + 0.01; });
    return out.footings.empty() ? foundations::Gap{} : out;
}

bool Document::lowerSupports() {
    const auto gap = buriedGap();
    if (gap.footings.empty()) return refuse("Os apoios já estão no topo das sapatas.");
    auto next = project_.model;
    if (const auto wrong = foundations::lowerSupports(next, gap); !wrong.empty()) return refuse(wrong);
    auto settings = project_.wind;
    settings.shed.below -= gap.height;
    const auto wind = actions::computeShedWind(next, settings);
    if (!wind.errors.empty()) return refuse(wind.errors.front());
    actions::applyShedWind(next, wind);
    undo_.beginMacro(tr("Descer os apoios"));
    undo_.push(new WindChange(this, project_.wind, settings));
    bool done = commit(next, tr("Descer os apoios")) && analyze() && designBlocked().empty();
    int grown = 0;
    if (done) {
        auto sized = project_.model;
        for (int id : gap.footings) {
            const auto& f = project_.model.footings().at(id);
            if (footingDesigns().at(id).ok()) continue;
            const auto fit = foundations::fitFooting(sized, f, footingLoads(sized, f), gap.height);
            if (!(fit == f) && !sized.putFooting(fit)) ++grown;
        }
        if (grown) done = commit(sized, tr("Dimensionar sapatas")) && analyze();
    }
    undo_.endMacro();
    emit message(tr("%1 apoio(s) desceram %2 cm, até o topo das sapatas, e %3 sapata(s) mudaram de tamanho. Refaça a armadura dos pilares (F6).").arg(gap.footings.size()).arg(std::lround(gap.height * 100)).arg(grown));
    return done;
}

bool Document::commit(const model::StructuralModel& given, const QString& text, bool solution) {
    if (given == project_.model) return true;
    auto next = given;
    const auto settled = building::settleColumns(project_.model, next, !solution);
    const auto synced = next.floorTypes().empty() ? building::Synced{} : building::syncFloors(project_.model, next);
    const auto before = hidingAny() ? std::optional(project_.model) : std::nullopt;
    const auto lost = project_.model.footings().size() > next.footings().size() &&
                      project_.model.supports().size() > next.supports().size();
    undo_.push(new Snapshot(this, project_.model, next, text));
    if (before) reveal(*before);
    if (lost) emit message(tr("A sapata saiu junto com o apoio."));
    if (settled.changed) emit message(tr("%1 trecho(s) de pilar vinculado acompanharam a seção de baixo.").arg(settled.changed));
    if (settled.released) emit message(tr("%1 trecho(s) de pilar ficaram com seção própria; os de cima seguem a partir deles.").arg(settled.released));
    if (synced.floors) emit message(tr("Pavimento-tipo: a mudança foi repetida em %1 piso(s).").arg(synced.floors));
    for (const auto& note : synced.notes) emit message(QString::fromStdString(note));
    for (const auto& problem : synced.problems) emit message(tr("Pavimento-tipo: %1.").arg(QString::fromStdString(problem)));
    return true;
}

// O que acaba de ser criado aparece: o que o escondia deixa de esconder.
void Document::reveal(const model::StructuralModel& before) {
    const auto& m = project_.model;
    auto wanted = visibility_;
    const auto show = [&](bool isNew, bool shown, const auto& piece, int kind, QSet<int> Pieces::*where, int id) {
        if (!isNew || shown) return;
        for (int group : groupsOf(piece)) wanted.groups.remove(group);
        wanted.groups.remove(kind), wanted.kinds.remove(kind);
        for (const auto& view : groupViews())
            if ((view.pieces.*where).contains(id)) wanted.views.remove(view.key);
        if (!wanted.only.isEmpty() && !(cross(wanted.only).*where).contains(id)) wanted.only.clear();
    };
    for (const auto& [id, e] : m.elements()) show(!before.elements().count(id), elementShown(id), e, kindOf(id), &Pieces::bars, id);
    for (const auto& [id, s] : m.slabs()) show(!before.slabs().count(id), slabShown(s), s, kSlabs, &Pieces::slabs, id);
    for (const auto& [id, f] : m.footings()) show(!before.footings().count(id), footingShown(f), f, kFootings, &Pieces::footings, id);
    for (const auto& [id, t] : m.stairs()) show(!before.stairs().count(id), stairShown(id), t, kStairs, &Pieces::stairs, id);
    for (const auto& [id, e] : m.elevators()) show(!before.elevators().count(id), stairShown(-id), e, kStairs, &Pieces::stairs, -id);
    for (const auto& [id, w] : m.works())
        if (!before.works().count(id) && !workShown(id)) wanted.kinds.remove(kWorks), wanted.views.remove("k:obras"), wanted.only.clear();
    setVisibility(std::move(wanted));
}

bool Document::refuse(const std::string& reason) {
    emit message(QString::fromStdString(reason));
    return false;
}

bool Document::addNode(double x, double y) {
    if (project_.model.elementsAt({x, 0, y}).size() > 1) return addNode3d({x, 0, y});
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
    if (const auto crossed = next.elementsAt(at); crossed.size() > 1) {
        // Clicar na interseção é pedir o nó que une as barras: não há o que perguntar.
        if (const auto error = next.addNode3d(at, true)) return refuse(*error);
        const QString names = QString::fromStdString(project_.model.elementNames(crossed));
        if (!commit(next, tr("Inserir nó"))) return false;
        emit message(tr("Nó criado no cruzamento de %1: agora elas estão unidas ali.").arg(names));
        return true;
    }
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
        bool split = next.elementsAt(points[i]).size() > 1;  // na interseção, o nó une as barras
        if (const auto host = split ? std::nullopt : next.element3d(points[i])) {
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
    if (!slabs_.isEmpty()) return removeSlabs(slabs_);
    if (!footings_.isEmpty()) return removeFootings(footings_);
    if (!stairs_.isEmpty()) return removeStairs(stairs_);
    if (!works_.isEmpty()) return removeWorks(works_);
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
    QStringList footings;
    for (const auto& [id, f] : project_.model.footings())
        if (!next.footings().count(id)) footings << QString::fromStdString(foundations::nameOf(f));
    QStringList also;
    if (!elements.isEmpty()) also << tr("elemento(s) %1").arg(elements.join(", "));
    if (!loads.isEmpty()) also << tr("carga(s) %1").arg(loads.join(", "));
    if (!supports.isEmpty()) also << tr("apoio(s) em %1").arg(supports.join(", "));
    if (!footings.isEmpty()) also << tr("sapata(s) %1").arg(footings.join(", "));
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

bool Pasting::wantsPoint() const { return mode != Mode::Move && (!pivot || (mode == Mode::Mirror && axis == Axis::Free)); }

int Pasting::turnAxis() const {
    if (axis == Axis::X || axis == Axis::Y || axis == Axis::Z) return static_cast<int>(axis) - 1;
    return std::abs(away.z) > 0.5 ? 2 : std::abs(away.x) > 0.5 ? 0 : 1;
}

double Pasting::angle() const {
    if (distance) return *distance;
    const int around = turnAxis();
    const double u = around == 0 ? pointed.y : pointed.x, v = around == 2 ? pointed.y : pointed.z;
    if (std::hypot(u, v) <= model::kCoincidence) return 0;
    const double degrees = std::atan2(v, u) * 180 / std::numbers::pi;
    return exact || !(step > 0) ? degrees : std::round(degrees / step) * step;
}

std::optional<model::Motion> Pasting::motion() const {
    if (mode == Mode::Turn) {
        const double degrees = angle();
        if (!pivot || std::abs(std::remainder(degrees, 360)) < 1e-9) return {};
        return model::Motion::turn(*pivot, turnAxis(), degrees * std::numbers::pi / 180);
    }
    if (mode != Mode::Mirror) return {};
    model::Point3 normal = axis == Axis::X ? model::Point3{1, 0, 0} : axis == Axis::Y ? model::Point3{0, 1, 0}
                           : axis == Axis::Z ? model::Point3{0, 0, 1} : pointed;
    if (axis == Axis::Free) normal = {pointed.y * away.z - pointed.z * away.y, pointed.z * away.x - pointed.x * away.z, pointed.x * away.y - pointed.y * away.x};
    if (std::hypot(normal.x, normal.y, normal.z) <= model::kCoincidence) return {};
    if (!pivot && !distance) return {};
    model::Point3 at = pivot.value_or(model::Point3{});
    // Posição digitada: vale nos eixos da tela, onde é uma coordenada só.
    if (distance && axis != Axis::Free) {
        if (std::abs(normal.x) > model::kCoincidence) at.x = *distance;
        else if (std::abs(normal.y) > model::kCoincidence) at.y = *distance;
        else at.z = *distance;
    }
    return model::Motion::mirror(at, normal);
}

const model::Fragment* Document::pasted() const {
    if (!pasting_) return nullptr;
    return pasting_->mode == Pasting::Mode::Move ? clipboard() : &carried_;
}

bool Document::startMotion(Pasting::Mode mode) {
    model::Selection chosen;
    chosen.nodes.insert(nodes_.begin(), nodes_.end());
    chosen.elements.insert(elements_.begin(), elements_.end());
    chosen.loads.insert(loads_.begin(), loads_.end());
    chosen.supports.insert(supports_.begin(), supports_.end());
    auto fragment = model::copyFragment(project_.model, chosen);
    const bool mirror = mode == Pasting::Mode::Mirror;
    if (fragment.empty())
        return refuse(mirror ? "Selecione primeiro os nós e as barras que quer espelhar." : "Selecione primeiro os nós e as barras que quer girar.");
    carried_ = std::move(fragment);
    pasting_ = Pasting{};
    pasting_->mode = mode;
    emit message(mirror ? tr("Espelhar: clique no ponto por onde passa o eixo do espelho (Esc cancela).")
                        : tr("Girar cópia: clique no ponto em torno do qual girar (Esc cancela)."));
    emit pasteChanged();
    return true;
}

bool Document::startMirror() { return startMotion(Pasting::Mode::Mirror); }
bool Document::startTurn() { return startMotion(Pasting::Mode::Turn); }

bool Document::clickPaste() {
    if (!pasting_) return false;
    // Posição do eixo digitada e direção escolhida: o ponto não faz falta.
    if (pasting_->mode != Pasting::Mode::Move && !pasting_->pivot && !pasting_->motion()) {
        pasting_->pivot = pasting_->candidate, pasting_->pointed = {};
        emit message(pasting_->mode == Pasting::Mode::Turn ? tr("Gire com o mouse ou digite o ângulo, e clique para confirmar.")
                     : pasting_->axis == Pasting::Axis::Free ? tr("Clique no segundo ponto do eixo.")
                                                             : tr("Leve o mouse para o lado em que quer a cópia e clique para confirmar."));
        emit pasteChanged();
        return false;
    }
    return confirmPaste();
}

void Document::setSnapChoice(const view::SnapChoice& choice) {
    if (choice == snapChoice_) return;
    snapChoice_ = choice;
    emit snapChanged();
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
    if (!pasting_ || !pasted()) return false;
    if (pasting_->mode != Pasting::Mode::Move) {
        const bool mirror = pasting_->mode == Pasting::Mode::Mirror;
        const auto motion = pasting_->motion();
        if (!motion)
            return refuse(!pasting_->pivot ? (mirror ? "Clique no ponto do eixo do espelho, ou escolha a direção e digite a posição do eixo."
                                                     : "Clique no ponto em torno do qual girar.")
                                           : (mirror ? "Afaste o mouse do ponto, para o lado em que quer a cópia." : "Escolha um ângulo diferente de zero."));
        const int copies = mirror ? 1 : pasting_->copies;
        for (int k = 1; k <= copies; ++k)
            if (const auto why = building::obstacle(project_.model, carried_, motion->power(k))) return refuse(*why);
        auto next = project_.model;
        const auto report = building::paste(next, carried_, *motion, copies, pasting_->options);
        return finishPaste(std::move(next), report, mirror ? tr("Espelhar") : tr("Girar cópia"));
    }
    const model::Point3 offset = pasting_->offset();
    if (std::hypot(offset.x, offset.y, offset.z) <= model::kCoincidence)
        return refuse("Afaste a prévia do original (mova o mouse ou digite a distância).");
    auto next = project_.model;
    const auto report = model::paste(next, *clipboard_, offset, pasting_->copies, pasting_->options);
    return finishPaste(std::move(next), report, tr("Colar"));
}

bool Document::finishPaste(model::StructuralModel next, const model::PasteReport& report, const QString& name) {
    const bool moved = pasting_->mode == Pasting::Mode::Move;
    QStringList notes;
    if (report.mergedNodes) notes << tr("%1 nó(s) unidos a nós existentes").arg(report.mergedNodes);
    if (report.skippedBars) notes << tr("%1 barra(s) não coladas (já existiam ou se sobrepunham)").arg(report.skippedBars);
    if (report.skippedSupports) notes << tr("%1 apoio(s) não colados").arg(report.skippedSupports);
    if (report.skippedLoads) notes << tr("%1 carga(s) não repetidas").arg(report.skippedLoads);
    for (const auto& p : report.problems) {
        QString text = QString::fromStdString(p);
        if (text.endsWith('.')) text.chop(1);
        notes << text;
    }
    if (!report.changed()) {
        emit message((moved ? tr("Nada foi colado: %1") : tr("Nada foi criado: %1")).arg(notes.isEmpty() ? tr("tudo já existe ali.") : notes.join("; ")));
        return false;
    }
    pasting_.reset();
    commit(next, name);
    // O que foi criado fica selecionado, pronto para copiar de novo ou apagar.
    QSet<int> nodes, elements;
    for (int id : report.nodes) nodes.insert(id);
    for (int id : report.elements) elements.insert(id);
    select(nodes, elements);
    emit pasteChanged();
    QString text = (moved ? tr("Colado") : name) + tr(": %1 barra(s), %2 nó(s) novo(s), %3 apoio(s), %4 carga(s).")
                       .arg(report.elements.size())
                       .arg(report.nodes.size())
                       .arg(report.supports)
                       .arg(report.loads.size());
    if (report.slabs) text += tr(" %1 laje(s).").arg(report.slabs);
    if (report.stairs) text += tr(" %1 escada(s).").arg(report.stairs);
    if (report.elevators) text += tr(" %1 elevador(es).").arg(report.elevators);
    if (report.joints) text += tr(" %1 ligação(ões) de aço.").arg(report.joints);
    if (report.footings) text += tr(" %1 fundação(ões).").arg(report.footings);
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

std::vector<int> Document::beamsUnderSlabs() const {
    const auto& m = project_.model;
    std::vector<int> out;
    if (m.slabs().empty()) return out;
    for (const auto& [id, detail] : m.details()) {
        if (detail.column || std::abs(detail.params.drop) >= 0.01) continue;
        const auto section = m.sections().find(m.elements().at(detail.elements.front()).section);
        if (section == m.sections().end() || section->second.dimensions.empty() || (section->second.shape != "rectangle" && section->second.shape != "square")) continue;
        if (slabs::beside(m, detail.elements, section->second.dimensions.front(), false).some) out.push_back(id);
    }
    return out;
}

bool Document::setSlabFlanges(bool on) {
    auto next = project_.model;
    int count = 0;
    for (int id : beamsUnderSlabs()) {
        auto detail = next.details().at(id);
        if (detail.params.slabFlange == on) continue;
        detail.params.slabFlange = on;
        if (const auto error = next.setDetail(detail)) return refuse(*error);
        ++count;
    }
    if (!count) return refuse(on ? "Nenhuma viga retangular detalhada tem laje em cima. Detalhe as vigas antes (Detalhar tudo)." : "Nenhuma viga usa a laje como mesa.");
    const bool had = solved();
    const auto before = project_.model;
    auto beams = designs_;
    auto columns = columns_;
    if (!commit(next, on ? tr("Laje como mesa das vigas") : tr("Vigas só com a alma"))) return false;
    if (had && !solved()) analyzeAgain(before, std::move(beams), std::move(columns));
    emit message(tr("%1 viga(s) %2.").arg(count).arg(on ? tr("passaram a contar com a laje como mesa") : tr("voltaram à seção retangular")));
    return true;
}

const std::vector<building::ColumnLine>& Document::columnLines() const {
    if (!lines_) lines_ = building::columnLines(project_.model);
    return *lines_;
}

const std::vector<building::Position>& Document::columnPositions() const {
    if (!positions_) positions_ = building::positions(project_.model, columnLines());
    return *positions_;
}

const building::ColumnLine* Document::columnLine(int bar) const {
    for (const auto& line : columnLines())
        if (std::find(line.bars.begin(), line.bars.end(), bar) != line.bars.end()) return &line;
    return nullptr;
}

bool Document::setStretch(const QSet<int>& columns, double z, int section, bool carry) {
    auto next = project_.model;
    if (section) section = adoptSection(next, section);
    int count = 0;
    for (const auto& line : columnLines()) {
        const auto* stretch = columns.contains(line.bars.front()) ? line.at(z) : nullptr;
        if (!stretch || (!section && stretch == &line.stretches.front())) continue;
        ++count;
        const auto first = static_cast<std::size_t>(std::find(line.bars.begin(), line.bars.end(), stretch->bars.front()) - line.bars.begin());
        const std::size_t above = first + stretch->bars.size();
        if (carry) building::linkEqual(next, line, above);
        else if (above < line.bars.size()) next.setFollow(line.bars[above], false);
        for (std::size_t i = first; i < line.bars.size(); ++i) {
            const int bar = line.bars[i];
            if (i < above) {
                next.setFollow(bar, i > first || !section);
                if (section)
                    if (const auto error = next.assign({bar}, std::nullopt, section)) return refuse(*error);
            }
            if (!i || !next.elements().at(bar).follow) continue;
            const auto& below = next.elements().at(line.bars[i - 1]);
            if (!below.section) continue;
            const double roll = below.roll;
            next.assign({bar}, std::nullopt, below.section);
            next.setRoll(bar, roll);
        }
    }
    if (!count) return refuse(section ? "Nenhum pilar escolhido passa por esta altura." : "O trecho mais baixo não tem outro embaixo para seguir.");
    return commit(next, tr("Seção do pilar"));
}

bool Document::linkColumns(const QSet<int>& columns, bool link) {
    auto next = project_.model;
    int count = 0, lines = 0;
    for (const auto& line : columnLines()) {
        if (!columns.contains(line.bars.front())) continue;
        ++lines;
        if (link) count += building::linkEqual(next, line);
        else building::unlink(next, line);
    }
    if (!lines) return refuse("Escolha pelo menos um pilar.");
    if (!commit(next, link ? tr("Vincular pilares") : tr("Desvincular pilares"))) return false;
    if (link) emit message(tr("%1 pilar(es) vinculado(s): %2 trecho(s) passam a seguir o de baixo. Nenhuma seção mudou.").arg(lines).arg(count));
    return true;
}

bool Document::alignColumns(const std::map<int, std::array<int, 2>>& wanted) {
    auto next = project_.model;
    int done = 0;
    QStringList refused;
    for (const auto& line : columnLines()) {
        const auto found = wanted.find(line.bars.front());
        if (found == wanted.end()) continue;
        if (const auto error = building::align(next, line, building::facesFromPlan(next, line, found->second)))
            refused << tr("%1: %2").arg(QString::fromStdString(next.elementName(line.bars.front())), QString::fromStdString(*error));
        else ++done;
    }
    for (const auto& text : refused) emit message(text);
    return done > 0 && commit(next, tr("Alinhar pilares"));
}

int Document::makeFloorType(double from, const std::vector<double>& to, const QString& name) {
    auto next = project_.model;
    std::vector<std::string> problems;
    for (double z : to)
        if (std::abs(z - from) > 1e-4) building::copyFloor(next, from, z, problems);
    model::FloorType type;
    type.name = name.trimmed().toStdString();
    type.levels = to;
    type.levels.push_back(from);
    // O piso-modelo pode já ser de um tipo: então ele cresce.
    for (const auto& [id, other] : next.floorTypes())
        if (std::any_of(other.levels.begin(), other.levels.end(), [from](double z) { return std::abs(z - from) < 1e-4; })) {
            type.id = id, type.sameSteel = other.sameSteel;
            if (type.name.empty()) type.name = other.name;
            type.levels.insert(type.levels.end(), other.levels.begin(), other.levels.end());
            break;
        }
    int made = type.id;
    if (const auto error = next.putFloorType(type, &made)) {
        refuse(*error);
        return 0;
    }
    for (const auto& problem : problems) emit message(QString::fromStdString(problem) + ".");
    return commit(next, tr("Pavimento-tipo")) ? made : 0;
}

bool Document::detachFloor(double z) {
    auto next = project_.model;
    for (const auto& [id, given] : project_.model.floorTypes()) {
        auto type = given;
        if (!std::erase_if(type.levels, [z](double l) { return std::abs(l - z) < 1e-4; })) continue;
        if (type.levels.size() < 2) next.removeFloorType(id);
        else if (const auto error = next.putFloorType(type)) return refuse(*error);
        return commit(next, tr("Soltar piso do tipo"));
    }
    return refuse("Este piso não faz parte de um pavimento-tipo.");
}

bool Document::changeFloorType(int id, const std::function<void(model::FloorType&)>& change) {
    auto next = project_.model;
    if (!next.floorTypes().count(id)) return refuse("Pavimento-tipo inexistente.");
    auto type = next.floorTypes().at(id);
    change(type);
    if (const auto error = next.putFloorType(type)) return refuse(*error);
    const bool had = solved();
    if (!commit(next, tr("Pavimento-tipo"))) return false;
    if (had && !solved()) analyze();
    return true;
}

bool Document::removeFloorType(int id) {
    auto next = project_.model;
    if (!next.floorTypes().count(id)) return refuse("Pavimento-tipo inexistente.");
    next.removeFloorType(id);
    const bool had = solved();
    if (!commit(next, tr("Desfazer pavimento-tipo"))) return false;
    if (had && !solved()) analyze();
    return true;
}

std::optional<DetailAll> Document::detailAll() {
    if (!solved() && !analyze()) return std::nullopt;
    if (const auto blocked = designBlocked(); !blocked.empty()) {
        refuse(blocked);
        return std::nullopt;
    }
    DetailAll out;
    const auto original = project_.model.details();
    bool open = false;  // o passo de desfazer só é aberto se algo mudar
    const auto apply = [&](const model::StructuralModel& next) {
        if (next == project_.model) return true;
        if (!open) undo_.beginMacro(tr("Detalhar tudo")), open = true;
        const auto before = project_.model;
        auto beams = designs_;
        auto columns = columns_;
        if (!commit(next, tr("Detalhamento"))) return false;
        if (!solved()) analyzeAgain(before, std::move(beams), std::move(columns));
        return solved();
    };
    auto next = project_.model;
    std::vector<int> added;  // números dos novos e dos aumentados
    for (auto& detail : sizing::toDetail(next, &out.skipped, &out.why)) {
        int id = 0;
        if (const auto error = next.setDetail(detail, &id)) out.why = *error;
        else added.push_back(id);
    }
    bool ran = apply(next);
    if (ran) {
        // O que não dá para detalhar não fica gravado.
        auto revised = project_.model;
        const auto errors = [&](int id) -> const std::vector<std::string>* {
            if (const auto found = designs_.find(id); found != designs_.end()) return &found->second.errors;
            if (const auto found = columns_.find(id); found != columns_.end()) return &found->second.errors;
            return nullptr;
        };
        for (const int id : added) {
            const auto* wrong = errors(id);
            const auto old = original.find(id);
            if (wrong && !wrong->empty()) {
                const auto elements = revised.details().at(id).elements;
                if (out.why.empty()) out.why = wrong->front();
                revised.removeDetail(id);
                if (old != original.end()) revised.setDetail(old->second);
                for (int bar : elements)
                    if (!revised.detailOf(bar)) out.skipped.push_back(bar);
            } else if (old != original.end()) {
                ++out.extended;
            } else {
                ++(revised.details().at(id).column ? out.columns : out.beams);
            }
        }
        // Bitola escolhida à mão que não passa: vale a automática, se ela passar.
        for (const auto& [id, detail] : project_.model.details()) {
            auto free = detail;
            auto& p = free.params;
            p.phiBottom = p.phiTop = p.phiStirrup = p.phiBottom2 = p.phiTop2 = 0;
            free.barsB = free.barsH = 0;
            if (free == detail) continue;
            const bool passes = detail.column ? columns_.count(id) && columns_.at(id).ok()
                                              : designs_.count(id) && designs_.at(id).ok();
            if (!passes && (free.column ? columnFor(free).ok() : designFor(free).ok())) {
                revised.setDetail(free);
                ++out.automatic;
            } else {
                ++out.kept;
            }
        }
        ran = apply(revised);
    }
    if (open) undo_.endMacro();
    if (!ran) return std::nullopt;
    std::sort(out.skipped.begin(), out.skipped.end());
    out.total = static_cast<int>(project_.model.details().size());
    for (const auto& [id, d] : designs_) out.failing += !d.ok();
    for (const auto& [id, d] : columns_) out.failing += !d.ok();
    return out;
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
    if (material) material = adoptMaterial(next, *material);
    if (section) section = adoptSection(next, *section);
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
    forgetFloors();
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
    plans_.clear();
    emit underlaysChanged();
    project_.model.addExampleLibrary();
    project_.analysis.selfWeight = true;  // projeto novo já considera o peso próprio
    project_.analysis.combinations.enabled = true;  // e dimensiona pelas combinações
    project_.analysis.diaphragm = true;             // com as lajes travando os pisos
    project_.analysis.slabEdgeSteel = true;         // e com armadura nas bordas das lajes
    project_.analysis.soil = false;                 // e apoios indeslocáveis, até o usuário pedir o solo
    path_.clear();
    visibility_ = {};
    hidden_.reset(), views_.reset();
    footingDesigns_.reset();
    shownNodes_.reset();
    emit visibilityChanged();
    forgetFloors();
    settingsModified_ = false;
    undo_.clear();
    nodes_.clear();
    elements_.clear();
    loads_.clear();
    supports_.clear();
    slabs_.clear();
    footings_.clear();
    stairs_.clear();
    works_.clear();
    emit analysisChanged();
    emit changed();
    emit selectionChanged();
}

bool Document::open(const QString& path) {
    try {
        auto loaded = persistence::load(toPath(path));
        reset();
        project_ = std::move(loaded);
        shownNodes_.reset(), hidden_.reset(), views_.reset();
        footingDesigns_.reset();
        forgetFloors();
        path_ = path;
        plans_.clear();
        findUnderlays();
        emit underlaysChanged();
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

const Document::UnderlayPlan& Document::underlayPlan(std::size_t index) const {
    const auto& file = project_.underlays.at(index).file;
    auto& slot = plans_[file];
    if (slot) return *slot;
    slot = std::make_shared<UnderlayPlan>();
    try {
        std::ifstream in(toPath(QString::fromStdString(file)), std::ios::binary);
        if (!in) throw std::runtime_error("Arquivo não encontrado.");
        in.seekg(0, std::ios::end);
        if (in.tellg() > std::streamoff{400} << 20) throw std::runtime_error("O arquivo passa de 400 MB.");
        in.seekg(0);
        slot->plan = drawing::readPlan(std::string(std::istreambuf_iterator<char>(in), {}));
        // Retângulos de até 2,5 m são tomados por pilares, na escala deduzida.
        slot->snap.emplace(slot->plan, 2.5 / slot->plan.metres);
    } catch (const std::exception& e) {
        slot->error = QString::fromUtf8(e.what());
    }
    return *slot;
}

int Document::addUnderlay(const QString& path, std::optional<double> level) {
    drawing::Underlay u;
    u.file = QFileInfo(path).absoluteFilePath().toStdString();
    u.level = level;
    plans_.erase(u.file);  // pode ter mudado no disco
    project_.underlays.push_back(u);
    const std::size_t index = project_.underlays.size() - 1;
    const auto& loaded = underlayPlan(index);
    if (!loaded.error.isEmpty()) {
        const QString why = loaded.error;
        project_.underlays.pop_back();
        emit message(tr("Planta não aberta: %1").arg(why));
        return -1;
    }
    auto& placed = project_.underlays.back();
    placed.metres = loaded.plan.metres;
    placed.base = loaded.plan.low;  // o canto de baixo cai na origem; muitos desenhos ficam longe dela
    for (const auto& layer : loaded.plan.layers)
        if (!layer.shown) placed.hidden.insert(layer.name);
    // Outra planta do mesmo prédio costuma ter a mesma base: herda a posição, se o tamanho bate.
    for (std::size_t i = 0; i < index; ++i) {
        const auto& other = project_.underlays[i];
        const auto& known = underlayPlan(i);
        if (!known.error.isEmpty() || std::abs(known.plan.metres / loaded.plan.metres - 1) > 1e-9) continue;
        const double size = loaded.plan.high[0] - loaded.plan.low[0];
        if (std::hypot(known.plan.low[0] - loaded.plan.low[0], known.plan.low[1] - loaded.plan.low[1]) > 0.5 * size) continue;
        placed.metres = other.metres, placed.base = other.base, placed.at = other.at, placed.angle = other.angle;
        break;
    }
    settingsModified_ = true;
    emit underlaysChanged();
    emit changed();
    return static_cast<int>(index);
}

bool Document::changeUnderlay(std::size_t index, const std::function<void(drawing::Underlay&)>& change) {
    if (index >= project_.underlays.size()) return false;
    auto next = project_.underlays[index];
    change(next);
    if (!(next.metres > 0) || !std::isfinite(next.metres) || next.metres > 1e6) return refuse("Escala inválida para a planta.");
    if (next == project_.underlays[index]) return true;
    project_.underlays[index] = std::move(next);
    settingsModified_ = true;
    emit underlaysChanged();
    emit changed();
    return true;
}

bool Document::replaceUnderlayFile(std::size_t index, const QString& path) {
    if (index >= project_.underlays.size()) return false;
    const auto before = project_.underlays[index];
    auto& u = project_.underlays[index];
    u.file = QFileInfo(path).absoluteFilePath().toStdString();
    plans_.erase(u.file);
    if (const auto& loaded = underlayPlan(index); !loaded.error.isEmpty()) {
        const QString why = loaded.error;
        u = before;
        emit message(tr("Planta não aberta: %1").arg(why));
        return false;
    }
    settingsModified_ = true;
    emit underlaysChanged();
    emit changed();
    return true;
}

void Document::removeUnderlay(std::size_t index) {
    if (index >= project_.underlays.size()) return;
    project_.underlays.erase(project_.underlays.begin() + static_cast<std::ptrdiff_t>(index));
    settingsModified_ = true;
    emit underlaysChanged();
    emit changed();
}

std::optional<Document::PlanHit> Document::planPoint(double x, double y, double level, double radius) const {
    std::optional<PlanHit> best;
    double closest = radius;
    for (std::size_t i = 0; i < project_.underlays.size(); ++i) {
        const auto& u = project_.underlays[i];
        if (!u.shown || (u.level && std::abs(*u.level - level) > 0.01)) continue;
        const auto& loaded = underlayPlan(i);
        if (!loaded.snap) continue;
        const auto hit = loaded.snap->nearest(u.toDrawing({x, y}), closest / u.metres, u.hidden);
        if (!hit) continue;
        // Décimo de milímetro: o arquivo traz 3,9999999 onde se desenhou 4.
        const auto q = u.toProject(hit->at);
        best = PlanHit{std::round(q[0] * 1e4) / 1e4 + 0.0, std::round(q[1] * 1e4) / 1e4 + 0.0, hit->kind};
        closest = std::hypot(q[0] - x, q[1] - y);
    }
    return best;
}

void Document::findUnderlays() {
    for (std::size_t i = 0; i < project_.underlays.size(); ++i) {
        auto& u = project_.underlays[i];
        const QString known = QString::fromStdString(u.file);
        if (QFileInfo::exists(known) || path_.isEmpty()) continue;
        const QDir folder = QFileInfo(path_).absoluteDir();
        bool found = false;
        for (const QString& name : {QString::fromStdString(u.relative), QFileInfo(known).fileName()}) {
            const QFileInfo there(folder.filePath(name));
            if (name.isEmpty() || !there.exists()) continue;
            u.file = there.absoluteFilePath().toStdString();
            found = true;
            break;
        }
        if (!found)
            emit message(tr("A planta %1 não foi encontrada. O projeto abre sem ela; em Arquivo > Planta de fundo, use Trocar arquivo.")
                             .arg(QFileInfo(known).fileName()));
    }
}

bool Document::writeCopy(const QString& path) const {
    try {
        persistence::save(toPath(path), project_);
    } catch (const std::exception&) {
        return false;  // a cópia é um extra: falhar aqui não interrompe o trabalho
    }
    return true;
}

std::optional<persistence::RobotImport> Document::importRobot(const QString& path) {
    try {
        auto imported = persistence::importRobot(toPath(path));
        reset();
        project_.model = imported.model;
        project_.analysis.selfWeight = imported.selfWeight;
        settingsModified_ = true;
        shownNodes_.reset(), hidden_.reset(), views_.reset();
        footingDesigns_.reset();
        forgetFloors();
        emit analysisChanged();
        emit changed();
        emit selectionChanged();
        return imported;
    } catch (const std::exception& e) {
        refuse(e.what());
        return std::nullopt;
    }
}

bool Document::openCopy(const QString& path) {
    if (!open(path)) return false;
    path_.clear();
    emit changed();
    return true;
}

bool Document::recover(const QString& copy, const QString& original) {
    if (!open(copy)) return false;
    path_ = original;
    settingsModified_ = true;
    emit changed();
    return true;
}

bool Document::save(const QString& path) {
    for (auto& u : project_.underlays)
        u.relative = QFileInfo(path).absoluteDir().relativeFilePath(QString::fromStdString(u.file)).toStdString();
    try {
        persistence::save(toPath(path), project_);
    } catch (const std::exception& e) {
        return refuse(e.what());
    }
    path_ = path;
    settingsModified_ = false;
    project_.rules = persistence::kDetailingRules;
    undo_.setClean();
    emit changed();
    return true;
}
}
