#include "ui/CostStudy.h"

#include "core/materials/Presets.h"
#include "core/slabs/SlabDesign.h"
#include "ui/Document.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <future>
#include <limits>
#include <numbers>
#include <set>
#include <thread>

namespace viga::ui {
double StudyBill::material(int which) const {
    double sum = 0;
    for (const auto& part : money) sum += part[static_cast<std::size_t>(which)];
    return sum;
}
double StudyBill::total() const { return material(0) + material(1) + material(2); }
sizing::Consumption StudyBill::sum() const {
    sizing::Consumption out;
    for (const auto& u : use) out.concrete += u.concrete, out.steel += u.steel, out.form += u.form;
    return out;
}

bool StudyResult::improved() const {
    if (!error.empty()) return false;
    if (after.failing.size() != before.failing.size()) return after.failing.size() < before.failing.size();
    return after.bill.total() < before.bill.total() * (1 - 1e-6);
}

namespace {
using model::StructuralModel;
using sizing::Shape;

constexpr double kNever = std::numeric_limits<double>::infinity();
constexpr double kDensity = 7850;

bool same(const Shape& a, const Shape& b) { return std::abs(a.b - b.b) < 1e-6 && std::abs(a.h - b.h) < 1e-6; }
double inertia(const Shape& s) { return s.b * s.h * s.h * s.h; }

// Seções a experimentar. Altura das vigas e lado dos pilares de 5 em 5 cm.
std::vector<Shape> candidates(bool column, double width, double tallest) {
    std::vector<Shape> out;
    if (column) {
        const std::vector<double> widths = width > 0 ? std::vector<double>{width}
                                                     : std::vector<double>{0.14, 0.15, 0.20, 0.25, 0.30, 0.35, 0.40, 0.50, 0.60};
        for (double b : widths)
            for (int h = 20; h <= 120; h += h < 60 ? 5 : 10)
                if (const double side = h / 100.0; side >= b - 1e-9 && side <= 5 * b + 1e-9 && b * side >= 0.036 - 1e-9)
                    out.push_back({b, side});
    } else {
        const std::vector<double> widths = width > 0 ? std::vector<double>{width} : std::vector<double>{0.14, 0.15, 0.20, 0.25, 0.30};
        const double top = tallest > 0 ? tallest : 1.0;
        for (double b : widths)
            for (int h = 25; h / 100.0 <= top + 1e-9; h += h < 80 ? 5 : 10)
                if (h / 100.0 >= b - 1e-9) out.push_back({b, h / 100.0});
    }
    return out;
}

// Mudança de seção de um pilar: da barra "from" (de baixo para cima) em diante.
struct Step {
    int from = 0;  // 0 = não muda
    Shape shape;
    bool operator==(const Step&) const = default;
};
struct State {
    std::vector<Shape> shapes;    // por peça; zero = a do projeto, trecho a trecho
    std::vector<Step> steps;      // por peça
    std::vector<double> slabs;    // por grupo
    int fck = 0;                  // MPa; 0 = o do projeto
    bool operator==(const State&) const = default;
};

struct Merit {
    std::size_t fresh = 0, failing = 0;  // reprovações que o projeto não tinha; todas
    double cost = kNever;
    bool operator<(const Merit& o) const {
        if (fresh != o.fresh) return fresh < o.fresh;
        if (failing != o.failing) return failing < o.failing;
        return cost < o.cost * (1 - 1e-9);
    }
};

struct Tried {
    bool ok = false;
    double steel = 0;
};
using Key = std::pair<int, int>;  // mm
Key keyOf(const Shape& s) { return {static_cast<int>(std::lround(s.b * 1000)), static_cast<int>(std::lround(s.h * 1000))}; }

class Study {
public:
    Study(const persistence::Project& project, const StudySettings& settings, const StudyProgress& progress)
        : set_(settings), progress_(progress) {
        doc_.adopt(project);
    }
    StudyResult run();

private:
    struct Item {
        sizing::Member member;
        bool column = false, fixed = false;  // fixed: esta parte não entra no estudo
        std::vector<Shape> options;
        std::set<Key> banned;                // reprovou quando o prédio foi recalculado com ela
        bool pinned = false;                 // fica na seção do projeto
        std::vector<Key> shortlist;          // as mais promissoras na última busca completa
        std::map<Key, int> strikes;          // quantas vezes reprovou assim nesta busca
        void release() { banned.clear(), strikes.clear(), pinned = false; }
        bool allows(const Key& k) const { return pinned ? k == keyOf(member.current) : !banned.count(k); }
        std::map<Key, Tried> table;          // com os esforços do último cálculo
    };
    struct Group {
        bool joist = false;
        double thickness = 0;
        std::vector<int> slabs;
        std::vector<double> options;
        std::set<int> banned;  // mm
    };
    struct Move {
        std::vector<std::pair<std::size_t, Shape>> shapes;
        int group = -1;
        double thickness = 0;
        double guess = 0;  // variação do custo com os esforços parados
        State on(State s) const {
            for (const auto& [i, shape] : shapes) s.shapes[i] = shape;
            if (group >= 0) s.slabs[static_cast<std::size_t>(group)] = thickness;
            return s;
        }
    };

    bool prepare();
    StructuralModel build(const State& s) const;
    // Vigas iguais de um pavimento-tipo têm uma seção só: a maior das escolhidas.
    State even(State s) const;
    State after(const State& s, const Move& move) const;  // o movimento vale em todos os pisos do tipo
    StudyPoint evaluate(const State& s);
    StudyPoint measure();
    Merit meritOf(const StudyPoint& p) const;
    Shape shapeOf(const State& s, std::size_t i) const {
        return s.shapes[i].b > 0 ? s.shapes[i] : items_[i].member.current;
    }
    bool kept(const State& s, std::size_t i) const { return !(s.shapes[i].b > 0); }
    double fckOf(const Item& item, const State& s) const {
        return std::max(item.member.detail.params.fck / 1e6, static_cast<double>(s.fck));
    }
    // p com a fôrma da peça: forColumns(), forSlabs()...
    std::array<double, 3> moneyOf(const sizing::Consumption& u, double fck, const sizing::Prices& p) const {
        return {u.concrete * (p.concrete + set_.classStep * (fck - 25) / 5), u.steel * p.steel, u.form * p.form};
    }
    double costOf(const Item& item, const State& s, const Shape& shape, double steel, const sizing::Prices& p) const {
        const auto m = moneyOf(sizing::consumption(item.member, shape, item.column, steel), fckOf(item, s), item.column ? p.forColumns() : p);
        return m[0] + m[1] + m[2];
    }
    // Dimensiona as seções que ainda podem ser as mais baratas em algum dos preços. Short: só as
    // da lista curta de cada peça. Listed: as da lista dada.
    enum class Reach { Full, Short, Listed };
    void tryShapes(const State& now, const std::vector<sizing::Prices>& prices, Reach reach, const std::set<Key>* listed = nullptr);
    std::vector<Shape> choose(const State& now, bool column, int types, const sizing::Prices& prices,
                              std::vector<StudyResult::Kinds>* curve = nullptr);
    std::vector<double> chooseSlabs(const State& now, bool all);
    std::vector<Shape> pick(const State& now, Reach reach);
    State slender(const State& from, double share) const;
    // Afina os pilares nos andares de cima, partindo da melhor solução de seção única.
    void stagger(State& best, StudyPoint& point);
    std::vector<std::pair<double, Step>> stepsFor(const State& now, std::size_t index, StructuralModel& m) const;
    void pinFor(const State& now, const StudyPoint& here);
    // Troca tudo de uma vez pela melhor escolha, recalcula e repete até as seções pararem de mudar.
    // near: o ponto de partida já é bom, e a primeira rodada olha só as promissoras.
    void settle(State& best, StudyPoint& point, const std::string& stage, bool near = false);
    bool refine(State& best, StudyPoint& point);
    std::vector<Move> moves(const State& now);
    void review(const State& best, StudyResult& out);
    bool tell(const std::string& stage, const StudyPoint* best) {
        if (progress_ && !progress_(stage, best)) stop_ = true;
        return !stop_;
    }
    double slabArea(const StructuralModel& m, const model::Slab& slab) const {
        const auto shape = slabs::region(m, slab);
        return shape ? shape->area() : 0;
    }

    StudySettings set_;
    StudyProgress progress_;
    Document doc_;
    StructuralModel original_, base_;
    std::vector<Item> items_;
    std::vector<std::vector<std::size_t>> twins_;  // por peça: ela e as iguais nos outros pisos; vazio = nenhuma
    std::vector<Group> groups_;
    std::set<std::string> known_;
    double gammaBefore_ = 0, driftBefore_ = 0;
    std::vector<std::string> outside_;
    double stairConcrete_ = 0, stairSteel_ = 0;
    int superstructure_ = 0;
    std::vector<double> history_;
    Merit record_;
    int analyses_ = 0, trials_ = 0;
    bool stop_ = false;
    std::chrono::steady_clock::time_point deadline_ = std::chrono::steady_clock::time_point::max();
};

bool Study::prepare() {
    original_ = doc_.model();
    base_ = original_;
    std::vector<int> outside;
    for (const bool column : {false, true}) {
        std::vector<int> skipped;
        for (auto& member : sizing::members(base_, column, {}, &skipped)) {
            if (!member.detail.id) {
                int id = 0;
                if (base_.setDetail(member.detail, &id)) {
                    outside.insert(outside.end(), member.detail.elements.begin(), member.detail.elements.end());
                    continue;
                }
                member.detail = base_.details().at(id);
            }
            Item item;
            item.column = column;
            item.fixed = column ? !set_.columns : !set_.beams;
            if (!item.fixed) {
                const bool keep = column ? set_.keepColumnWidth : set_.keepBeamWidth;
                item.options = candidates(column, keep ? member.current.b : 0, set_.maxBeam);
                if (std::none_of(item.options.begin(), item.options.end(), [&](const Shape& s) { return same(s, member.current); }))
                    item.options.push_back(member.current);
            }
            item.member = std::move(member);
            items_.push_back(std::move(item));
        }
        // Circulares, em L e fora das medidas usuais: continuam como estão, mas são verificadas.
        for (int bar : skipped) {
            const auto material = base_.materials().find(base_.elements().at(bar).material);
            if (material == base_.materials().end() || !model::looksConcrete(material->second) || base_.detailOf(bar)) {
                if (!base_.detailOf(bar)) outside.push_back(bar);
                continue;
            }
            concrete::BeamDetail detail;
            detail.elements = column ? concrete::columnThrough(base_, bar) : std::vector<int>{bar};
            detail.column = column;
            detail.params.fck = material->second.strengthCompression;
            if (!(column ? concrete::checkColumn(base_, detail.elements) : concrete::checkBeam(base_, detail.elements)).empty() ||
                base_.setDetail(detail))
                outside.push_back(bar);
        }
    }
    if (!outside.empty()) outside_.push_back(base_.elementNames(outside));
    if (set_.slabs)
        for (const auto& [id, slab] : base_.slabs()) {
            const bool joist = slab.kind == model::SlabKind::Joist;
            if (slab.kind != model::SlabKind::Solid && !(joist && set_.joists)) continue;
            // Mesmo grupo: a mesma espessura e as mesmas cargas de hoje.
            auto found = std::find_if(groups_.begin(), groups_.end(), [&, &slab = slab](const Group& g) {
                const auto& o = base_.slabs().at(g.slabs.front());
                return g.joist == joist && (!joist || o.ribs == slab.ribs) && std::abs(o.thickness - slab.thickness) < 1e-6 && o.finishes == slab.finishes && o.live == slab.live;
            });
            if (found == groups_.end()) {
                groups_.push_back({joist, slab.thickness, {}, {}, {}});
                found = groups_.end() - 1;
            }
            found->slabs.push_back(id);
        }
    for (auto& g : groups_) {
        if (g.joist) {
            // As alturas de enchimento de catálogo, mais a capa que a laje tem.
            const double topping = base_.slabs().at(g.slabs.front()).ribs.topping;
            for (double fill : {0.08, 0.12, 0.16, 0.20, 0.25, 0.30}) g.options.push_back(std::round((fill + topping) * 1000) / 1000);
            if (std::none_of(g.options.begin(), g.options.end(), [&](double h) { return std::abs(h - g.thickness) < 1e-6; }))
                g.options.push_back(g.thickness);
            std::sort(g.options.begin(), g.options.end());
            continue;
        }
        const int from = static_cast<int>(std::lround(std::min(set_.minSlab, g.thickness) * 100));
        const int to = std::max(20, static_cast<int>(std::lround(g.thickness * 100)));
        for (int h = std::max(7, from); h <= to; ++h) g.options.push_back(h / 100.0);
        if (std::none_of(g.options.begin(), g.options.end(), [&](double h) { return std::abs(h - g.thickness) < 1e-6; }))
            g.options.push_back(g.thickness);
    }
    for (const auto& item : items_)
        superstructure_ = std::max(superstructure_, static_cast<int>(std::lround(item.member.detail.params.fck / 1e6)));
    twins_.assign(items_.size(), {});
    std::map<int, std::size_t> owner;
    for (std::size_t i = 0; i < items_.size(); ++i)
        if (!items_[i].column)
            for (int bar : items_[i].member.detail.elements) owner[bar] = i;
    for (std::size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].column) continue;
        const auto& bars = items_[i].member.detail.elements;
        for (const auto& twin : building::twins(base_, bars, false))
            if (const auto k = owner.find(twin.bars.front()); k != owner.end() && items_[k->second].member.detail.elements.size() == bars.size()) {
                if (twins_[i].empty()) twins_[i].push_back(i);
                twins_[i].push_back(k->second);
            }
    }
    return !items_.empty() || !groups_.empty();
}

State Study::even(State s) const {
    for (const auto& same : twins_) {
        if (same.empty() || std::all_of(same.begin(), same.end(), [&](std::size_t i) { return kept(s, i); })) continue;
        const auto size = [&](std::size_t i) { return std::pair(shapeOf(s, i).b * shapeOf(s, i).h, shapeOf(s, i).h); };
        const Shape most = shapeOf(s, *std::max_element(same.begin(), same.end(), [&](std::size_t a, std::size_t b) { return size(a) < size(b); }));
        for (std::size_t i : same)
            if (keyOf(shapeOf(s, i)) != keyOf(most)) s.shapes[i] = most;
    }
    return s;
}

State Study::after(const State& s, const Move& move) const {
    State next = move.on(s);
    for (const auto& [i, shape] : move.shapes)
        for (std::size_t k : twins_[i]) next.shapes[k] = shape;
    return next;
}

StructuralModel Study::build(const State& given) const {
    const State s = even(given);
    StructuralModel m = base_;
    for (std::size_t i = 0; i < items_.size(); ++i) {
        const Step& step = s.steps[i];
        if (kept(s, i) && step.from == 0) continue;
        const auto& own = items_[i].member.detail;
        const Shape low = shapeOf(s, i);
        const auto wanted = [&](std::size_t k) { return step.from > 0 && static_cast<int>(k) >= step.from ? step.shape : low; };
        bool changes = false;
        for (std::size_t k = 0; k < own.elements.size(); ++k) changes = changes || !sizing::hasShape(m, own.elements[k], wanted(k));
        if (!changes) continue;
        for (std::size_t k = 0; k < own.elements.size(); ++k)
            if (const int section = sizing::sectionFor(m, wanted(k))) m.assign({own.elements[k]}, std::nullopt, section);
        auto detail = m.details().at(own.id);
        // As bitolas escolhidas à mão eram para a outra seção.
        detail.params.phiBottom = detail.params.phiTop = detail.params.phiStirrup = detail.params.phiBottom2 = detail.params.phiTop2 = 0;
        detail.barsB = detail.barsH = 0;
        m.setDetail(detail);
    }
    for (std::size_t g = 0; g < groups_.size(); ++g)
        for (int id : groups_[g].slabs) {
            auto slab = m.slabs().at(id);
            if (std::abs(slab.thickness - s.slabs[g]) < 1e-9) continue;
            slab.thickness = s.slabs[g];
            if (groups_[g].joist) slab.ribs.truss.clear();  // a treliça acompanha a altura
            m.putSlab(slab);
        }
    if (s.fck > 0) {
        // O concreto de vigas, pilares e lajes sobe para esta classe; o que já é maior fica.
        std::map<int, int> swapped;
        const auto raised = [&](int id) {
            if (const auto found = swapped.find(id); found != swapped.end()) return found->second;
            const auto found = m.materials().find(id);
            if (found == m.materials().end() || !model::looksConcrete(found->second)) return swapped[id] = id;
            auto next = found->second;
            const double old = next.strengthCompression / 1e6;
            if (old > s.fck - 0.01) return swapped[id] = id;
            next.e *= model::concreteSecantModulus(s.fck) / model::concreteSecantModulus(old);
            next.strengthCompression = s.fck * 1e6;
            next.strengthTension = 0.3 * std::cbrt(static_cast<double>(s.fck) * s.fck) * 1e6;
            const std::string was = "C" + std::to_string(static_cast<int>(std::lround(old))), now = "C" + std::to_string(s.fck);
            if (const auto at = next.name.find(was); at != std::string::npos) next.name.replace(at, was.size(), now);
            else next.name += " " + now;
            for (const auto& [other, known] : m.materials())
                if (known.name == next.name && std::abs(known.strengthCompression - next.strengthCompression) < 1) return swapped[id] = other;
            next.id = 0;
            int created = 0;
            return swapped[id] = m.putMaterial(next, &created) ? id : created;
        };
        std::map<int, std::vector<int>> bars;
        for (const auto& [id, e] : m.elements())
            if (const int to = raised(e.material); to != e.material) bars[to].push_back(id);
        for (const auto& [to, ids] : bars) m.assign(ids, to, std::nullopt);
        for (const auto& [id, slab] : base_.slabs())
            if (const int to = raised(slab.material); to != slab.material) {
                auto next = m.slabs().at(id);
                next.material = to;
                m.putSlab(next);
            }
        for (const auto& [id, detail] : base_.details())
            if (detail.params.fck < s.fck * 1e6 - 1) {
                auto next = m.details().at(id);
                next.params.fck = s.fck * 1e6;
                m.setDetail(next);
            }
    }
    return m;
}

StudyPoint Study::evaluate(const State& s) {
    doc_.restore(build(s));
    if (!doc_.solved()) doc_.analyze();
    ++analyses_;
    if (set_.footings && doc_.solved() && !doc_.model().footings().empty()) {
        // Uma a uma: a que não tem solução fica como está e aparece entre as reprovações.
        std::vector<int> all;
        for (const auto& [id, f] : doc_.model().footings()) all.push_back(id);
        for (int id : all) doc_.resizeFootings({id});
        for (int id : all)
            if (!doc_.footingDesigns().at(id).ok()) doc_.resizeFootings({id});
        if (!doc_.solved()) doc_.analyze();
        doc_.undoStack()->clear();
    }
    auto point = measure();
    const Merit merit = meritOf(point);
    if (merit < record_ || record_.cost == kNever) record_ = merit;
    history_.push_back(record_.cost);
    return point;
}

StudyPoint Study::measure() {
    StudyPoint out;
    const auto& m = doc_.model();
    const auto fail = [&](const std::string& key, const std::string& text) { out.failing.push_back({key, text}); };
    const auto add = [&](int part, const sizing::Consumption& u, double fck) {
        auto& use = out.bill.use[static_cast<std::size_t>(part)];
        use.concrete += u.concrete, use.steel += u.steel, use.form += u.form;
        const auto& p = set_.prices;
        const auto money = moneyOf(u, fck, part == StudyBill::Columns ? p.forColumns() : part == StudyBill::Slabs ? p.forSlabs()
                                           : part == StudyBill::Footings ? p.forFootings() : p);
        for (std::size_t k = 0; k < 3; ++k) out.bill.money[static_cast<std::size_t>(part)][k] += money[k];
    };
    const auto fckOfMaterial = [&](int id) {
        const auto found = m.materials().find(id);
        return found == m.materials().end() ? 25.0 : found->second.strengthCompression / 1e6;
    };
    if (!doc_.solved()) {
        fail("cálculo", doc_.overload() ? "a estrutura perde a estabilidade" : "a estrutura não calcula");
        return out;
    }
    const auto first = [](const auto& design) {
        return design.errors.empty() ? design.failures.empty() ? std::string() : design.failures.front() : design.errors.front();
    };
    for (const auto& [id, detail] : m.details()) {
        double concrete = 0, form = 0;
        for (int bar : detail.elements) {
            const auto& s = m.sections().at(m.elements().at(bar).section);
            const double length = m.length(bar);
            concrete += s.area * length;
            double sides = 0;
            if (s.shape == "circle") sides = std::numbers::pi * s.dimensions.at(0);
            else if (s.shape == "l") sides = 2 * (s.dimensions.at(0) + s.dimensions.at(1));
            else if (!s.dimensions.empty()) {
                const double b = s.dimensions[0], h = s.dimensions.size() > 1 ? s.dimensions[1] : b;
                sides = detail.column ? 2 * (b + h) : b + 2 * h;
            }
            form += sides * length;
        }
        double steel = 0;
        std::string why;
        if (detail.column) {
            const auto found = doc_.columnDesigns().find(id);
            if (found == doc_.columnDesigns().end()) why = "sem cálculo";
            else steel = found->second.steelMass + found->second.stirrupMass, why = first(found->second);
        } else {
            const auto found = doc_.designs().find(id);
            if (found == doc_.designs().end()) why = "sem cálculo";
            else steel = found->second.steelMass + found->second.stirrupMass, why = first(found->second);
        }
        if (!why.empty()) fail("D" + std::to_string(id), m.elementNames(detail.elements) + ": " + why);
        add(detail.column ? StudyBill::Columns : StudyBill::Beams, {concrete, steel, form}, detail.params.fck / 1e6);
    }
    for (const auto& d : doc_.slabDesigns()) {
        const auto& slab = m.slabs().at(d.id);
        const auto shape = slabs::region(m, slab);
        if (const auto why = first(d); !why.empty()) fail("L" + std::to_string(d.id), "L" + std::to_string(d.id) + ": " + why);
        if (!shape) continue;
        const double area = shape->area();
        add(StudyBill::Slabs, {slabs::slabVolumes(slab, *shape).concrete, d.steelMass + d.ribs.trussMass + d.studMass,
                               slab.kind == model::SlabKind::Joist ? 0 : area}, fckOfMaterial(slab.material));
        // O enchimento faz as vezes da fôrma: entra na mesma conta.
        if (slab.kind == model::SlabKind::Joist)
            out.bill.money[StudyBill::Slabs][2] += slabs::slabVolumes(slab, *shape).filler * set_.filler;
    }
    for (const auto& [id, d] : doc_.footingDesigns()) {
        const auto& f = m.footings().at(id);
        if (const auto why = first(d); !why.empty()) fail("S" + std::to_string(id), foundations::nameOf(f) + ": " + why);
        const auto plan = foundations::layoutOf(m, f);
        double around = 0;
        for (std::size_t i = 0; i < plan.outline.size(); ++i) {
            const auto &a = plan.outline[i], &b = plan.outline[(i + 1) % plan.outline.size()];
            around += std::hypot(a[0] - b[0], a[1] - b[1]);
        }
        add(StudyBill::Footings, {plan.volume, d.steelMass + d.starterMass + (d.raft ? d.raft->studMass : 0), around * plan.edge}, fckOfMaterial(f.material));
    }
    for (std::size_t i = 0; i < doc_.stairDesigns().size(); ++i)
        if (const auto why = first(doc_.stairDesigns()[i]); !why.empty()) {
            const auto name = "E" + std::to_string(doc_.stairDesigns()[i].id);
            fail(name, name + ": " + why);
        }
    add(StudyBill::Stairs, {stairConcrete_, stairSteel_, 0}, 25);

    // Limites do prédio.
    const auto sway = [&](const auto& r) {
        if (r)
            for (const auto& g : r->gammaZ)
                if (g) out.gammaZ = std::max(out.gammaZ, g->value);
    };
    sway(doc_.results()), sway(doc_.spatialResults());
    if (doc_.combined())
        for (const auto& a : doc_.combined()->analyses) sway(a.results), sway(a.spatial);
    // Sem 2ª ordem no cálculo, a estrutura precisa ser de nós fixos; com ela, γz vai até 1,3.
    const double most = doc_.analysisOptions().type == solver::AnalysisType::Linear ? 1.1 : 1.3;
    if (out.gammaZ > most + 1e-9) fail("γz", "γz acima de " + std::string(most < 1.2 ? "1,10 com cálculo de 1ª ordem" : "1,30"));
    // Se já passava do limite, pelo menos não pode piorar.
    if (known_.count("γz") && out.gammaZ > gammaBefore_ + 1e-6) fail("γz pior", "γz maior que o de hoje");
    if (doc_.combined())
        for (const auto& d : doc_.combined()->drift) out.drift = std::max(out.drift, d.ratio());
    if (known_.count("vento") && out.drift > driftBefore_ + 1e-6) fail("vento pior", "deslocamento do vento maior que o de hoje");
    if (out.drift > 1 + 1e-9) fail("vento", "deslocamento horizontal do vento acima do limite");
    for (const auto& w : doc_.deflectionWarnings()) {
        std::string key = "F";
        bool detailed = true;
        for (int bar : w.elements) key += std::to_string(bar) + " ", detailed = detailed && m.detailOf(bar);
        if (!detailed) fail(key, "flecha de " + m.elementNames(w.elements) + " acima do limite");
    }
    return out;
}

Merit Study::meritOf(const StudyPoint& p) const {
    Merit out;
    out.failing = p.failing.size(), out.cost = p.bill.total();
    for (const auto& f : p.failing) out.fresh += !known_.count(f.key);
    return out;
}

void Study::tryShapes(const State& now, const std::vector<sizing::Prices>& prices, Reach reach, const std::set<Key>* listed) {
    // Todas as seções entram antes no modelo: cada tentativa só troca o número da seção.
    StructuralModel ready = doc_.model();
    std::map<Key, int> sections;
    std::vector<std::size_t> work;
    for (std::size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].fixed) continue;
        for (const auto& s : items_[i].options)
            if (!sections.count(keyOf(s))) sections[keyOf(s)] = sizing::sectionFor(ready, s);
        work.push_back(i);
    }
    std::atomic<std::size_t> next{0};
    std::atomic<int> count{0};
    std::atomic<bool> stop{false};
    const auto study = [&](std::size_t index, StructuralModel& m) {
        Item& item = items_[index];
        const auto& elements = item.member.detail.elements;
        std::vector<int> was;
        for (int bar : elements) was.push_back(m.elements().at(bar).section);
        const Shape current = shapeOf(now, index);
        // Menos que o concreto, a fôrma e o aço mínimo nenhuma seção custa: as que já passam
        // da melhor encontrada por esse piso não precisam ser dimensionadas.
        const auto floor = [&](const Shape& s, const sizing::Prices& p) {
            const double least = (item.column ? 0.004 : 0.0015) * s.b * s.h * item.member.length * kDensity;
            return costOf(item, now, s, least, p);
        };
        std::vector<double> best(prices.size(), kNever);
        const auto account = [&](const Shape& s, const Tried& t) {
            if (t.ok && item.allows(keyOf(s)))
                for (std::size_t k = 0; k < prices.size(); ++k) best[k] = std::min(best[k], costOf(item, now, s, t.steel, prices[k]));
        };
        const auto attempt = [&](const Shape& s) {
            const Key key = keyOf(s);
            if (item.table.count(key) || stop) return;
            auto detail = m.details().at(item.member.detail.id);
            const bool swap = !same(s, current) || (kept(now, index) && item.member.mixed && !item.pinned);
            if (swap) {
                detail.params.phiBottom = detail.params.phiTop = detail.params.phiStirrup = detail.params.phiBottom2 = detail.params.phiTop2 = 0;
                detail.barsB = detail.barsH = 0;
                m.assign(elements, std::nullopt, sections.at(key));
            }
            Tried t;
            if (item.column) {
                const auto d = doc_.tryColumn(m, detail);
                t = {d.ok(), d.steelMass + d.stirrupMass};
            } else {
                const auto d = doc_.tryBeam(m, detail, inertia(current) / inertia(s));
                t = {d.ok(), d.steelMass + d.stirrupMass};
            }
            if (swap)
                for (std::size_t b = 0; b < elements.size(); ++b) m.assign({elements[b]}, std::nullopt, was[b]);
            item.table[key] = t;
            ++count;
            account(s, t);
        };
        for (const auto& s : item.options)
            if (const auto known = item.table.find(keyOf(s)); known != item.table.end()) account(s, known->second);
        auto order = item.options;
        std::sort(order.begin(), order.end(), [&](const Shape& a, const Shape& b) { return floor(a, prices[0]) < floor(b, prices[0]); });
        attempt(current);
        const auto sweep = [&](const auto& wanted) {
            for (const auto& s : order) {
                if (!item.allows(keyOf(s)) || !wanted(s)) continue;
                bool hope = false;
                for (std::size_t k = 0; k < prices.size() && !hope; ++k) hope = floor(s, prices[k]) < best[k];
                if (hope) attempt(s);
            }
        };
        if (reach == Reach::Listed) {
            // Aqui a seção não precisa ser a melhor da peça: precisa servir a muitas.
            for (const auto& s : order)
                if (listed->count(keyOf(s)) && item.allows(keyOf(s)) && floor(s, prices[0]) < 2 * best[0]) attempt(s);
            return;
        }
        if (reach == Reach::Short && !item.shortlist.empty()) {
            sweep([&](const Shape& s) {
                return std::find(item.shortlist.begin(), item.shortlist.end(), keyOf(s)) != item.shortlist.end() ||
                       (std::abs(s.b - current.b) < 1e-6 && std::abs(s.h - current.h) < 0.0501);
            });
            if (best[0] < kNever) return;
        }
        sweep([](const Shape&) { return true; });
        std::vector<std::pair<double, Key>> ranked;
        for (const auto& s : item.options)
            if (const auto t = item.table.find(keyOf(s)); t != item.table.end())
                ranked.emplace_back(costOf(item, now, s, t->second.steel, prices[0]) * (t->second.ok ? 1 : 1.1), keyOf(s));
        std::sort(ranked.begin(), ranked.end());
        item.shortlist.clear();
        for (const auto& [cost, key] : ranked)
            if (item.shortlist.size() < 6) item.shortlist.push_back(key);
    };
    const auto run = [&] {
        StructuralModel m = ready;
        for (std::size_t w = next++; w < work.size() && !stop; w = next++) study(work[w], m);
    };
    std::vector<std::future<void>> running;
    const std::size_t workers = std::min<std::size_t>(std::max(1u, std::thread::hardware_concurrency()), std::max<std::size_t>(work.size(), 1));
    for (std::size_t w = 0; w < workers; ++w) running.push_back(std::async(std::launch::async, run));
    for (auto& r : running)
        while (r.wait_for(std::chrono::milliseconds(50)) != std::future_status::ready)
            if (!tell({}, nullptr)) stop = true;
    for (auto& r : running) r.get();
    trials_ += count;
}

std::vector<Shape> Study::choose(const State& now, bool column, int types, const sizing::Prices& prices,
                                 std::vector<StudyResult::Kinds>* curve) {
    std::vector<sizing::Member> own;
    std::vector<std::size_t> where;
    std::set<Key> free;
    for (std::size_t i = 0; i < items_.size(); ++i) {
        const auto& item = items_[i];
        if (item.column != column || item.fixed) continue;
        double best = kNever;
        Key key{};
        for (const auto& [k, t] : item.table)
            if (const double c = costOf(item, now, {k.first / 1000.0, k.second / 1000.0}, t.steel, prices); t.ok && item.allows(k) && c < best)
                best = c, key = k;
        if (best < kNever) free.insert(key);
    }
    if (curve || (types > 0 && static_cast<int>(free.size()) > types)) {
        // Candidatas a servir para várias peças: as escolhidas livremente e a altura seguinte.
        auto pool = free;
        for (const auto& k : free) pool.insert({k.first, k.second + 50});
        tryShapes(now, {prices}, Reach::Listed, &pool);
    }
    if (stop_) return now.shapes;
    for (std::size_t i = 0; i < items_.size(); ++i) {
        const auto& item = items_[i];
        if (item.column != column || item.fixed) continue;
        sizing::Member m;
        for (const auto& [k, t] : item.table) {
            const Shape s{k.first / 1000.0, k.second / 1000.0};
            sizing::Trial trial{s, t.ok && item.allows(k), {}, sizing::consumption(item.member, s, column, t.steel)};
            // O preço do concreto muda com a classe da peça: entra como volume equivalente.
            if (prices.concrete > 0)
                trial.use.concrete *= (prices.concrete + set_.classStep * (fckOf(item, now) - 25) / 5) / prices.concrete;
            m.trials.push_back(trial);
        }
        own.push_back(std::move(m));
        where.push_back(i);
    }
    const auto list = sizing::fewTypes(own, column ? prices.forColumns() : prices);
    if (curve)
        for (auto f = list.rbegin(); f != list.rend(); ++f) curve->push_back({f->types, f->cost});
    std::vector<Shape> out = now.shapes;
    if (list.empty()) return out;
    auto chosen = list.begin();
    while (types > 0 && chosen->types > types && std::next(chosen) != list.end()) ++chosen;
    for (std::size_t j = 0; j < where.size(); ++j) {
        if (chosen->picks[j] < 0) continue;
        const Shape shape = own[j].trials[static_cast<std::size_t>(chosen->picks[j])].shape;
        const auto& item = items_[where[j]];
        if (item.pinned) out[where[j]] = {};
        // Sem mudança, o pilar que varia com a altura e a peça original ficam como estão.
        else if (!(kept(now, where[j]) && same(shape, item.member.current))) out[where[j]] = shape;
    }
    return out;
}

std::vector<Shape> Study::pick(const State& now, Reach reach) {
    tryShapes(now, {set_.prices}, reach);
    State next = now;
    for (const bool column : {false, true}) {
        if (stop_) return now.shapes;
        if (!(column ? set_.columns : set_.beams)) continue;
        const auto shapes = choose(now, column, column ? set_.columnTypes : set_.beamTypes, set_.prices);
        for (std::size_t i = 0; i < items_.size(); ++i)
            if (items_[i].column == column) next.shapes[i] = shapes[i];
    }
    return next.shapes;
}

std::vector<double> Study::chooseSlabs(const State& now, bool all) {
    auto out = now.slabs;
    const auto& c = doc_.analysisOptions().combinations;
    const slabs::MeshOptions mesh{doc_.analysisOptions().slabMesh, doc_.analysisOptions().torsionStiffness, false,
                                  doc_.analysisOptions().slabEdgeSteel};
    const auto swings = doc_.slabSwings();
    auto m = doc_.model();
    const auto with = [&](const StructuralModel& from, std::size_t g, double h) {
        auto copy = from;
        for (int id : groups_[g].slabs) {
            auto slab = copy.slabs().at(id);
            slab.thickness = h;
            if (groups_[g].joist && std::abs(h - groups_[g].thickness) > 1e-6) slab.ribs.truss.clear();
            copy.putSlab(slab);
        }
        return copy;
    };
    using Value = std::pair<int, double>;  // reprovadas e custo de concreto e aço de todas as lajes
    const auto valueOf = [&](const StructuralModel& from, std::size_t g, double h) {
        const auto copy = with(from, g, h);
        Value out{0, 0};
        for (const auto& d : slabs::designSlabs(copy, doc_.analysisOptions().selfWeight, c.enabled ? c.gammaG : 1.4,
                                                c.enabled ? c.gammaQ : 1.4, mesh, swings)) {
            out.first += !d.ok();
            const auto& slab = copy.slabs().at(d.id);
            const auto shape = slabs::region(copy, slab);
            if (!shape) continue;
            const auto material = copy.materials().find(slab.material);
            const double fck = material == copy.materials().end() ? 25 : material->second.strengthCompression / 1e6;
            const auto volumes = slabs::slabVolumes(slab, *shape);
            const auto money = moneyOf({volumes.concrete, d.steelMass + d.ribs.trussMass + d.studMass, 0}, fck, set_.prices);
            out.second += money[0] + money[1] + (slab.kind == model::SlabKind::Joist ? volumes.filler * set_.filler : 0);
        }
        return out;
    };
    for (std::size_t g = 0; g < groups_.size() && !stop_; ++g) {
        std::vector<double> options;
        for (double h : groups_[g].options)
            // Depois da primeira busca completa, só as vizinhas.
            if (!groups_[g].banned.count(static_cast<int>(std::lround(h * 1000))) && (all || std::abs(h - now.slabs[g]) < (groups_[g].joist ? 0.0501 : 0.0101)))
                options.push_back(h);
        std::sort(options.begin(), options.end());
        std::vector<Value> values(options.size());
        std::atomic<std::size_t> next{0};
        std::vector<std::future<void>> running;
        const std::size_t workers = std::min<std::size_t>(std::max(1u, std::thread::hardware_concurrency()), options.size());
        for (std::size_t w = 0; w < workers; ++w)
            running.push_back(std::async(std::launch::async, [&] {
                for (std::size_t i = next++; i < options.size(); i = next++) values[i] = valueOf(m, g, options[i]);
            }));
        for (auto& r : running) r.get();
        // O peso também custa nas vigas, nos pilares e nas fundações: no empate, a mais fina.
        std::size_t best = options.size();
        for (std::size_t i = 0; i < options.size(); ++i)
            if (best == options.size() || values[i].first < values[best].first ||
                (values[i].first == values[best].first && values[i].second < values[best].second * (1 - 1e-6)))
                best = i;
        if (best == options.size()) continue;
        out[g] = options[best];
        m = with(m, g, out[g]);
        tell({}, nullptr);
    }
    return stop_ ? now.slabs : out;
}

// Outro ponto de partida: pilares na menor seção (share 0) ou entre ela e a de "from". Pilar
// rígido puxa momento para si e pede uma seção ainda maior; partindo dos esbeltos, os momentos
// ficam nas vigas. A busca corrige os que não aguentam.
State Study::slender(const State& from, double share) const {
    State out = from;
    for (std::size_t i = 0; i < items_.size(); ++i) {
        const auto& item = items_[i];
        if (!item.column || item.fixed) continue;
        const auto area = [](const Shape& s) { return s.b * s.h; };
        double least = kNever;
        for (const auto& s : item.options) least = std::min(least, area(s));
        const double wanted = least + share * (area(shapeOf(from, i)) - least);
        out.shapes[i] = *std::min_element(item.options.begin(), item.options.end(), [&](const Shape& a, const Shape& b) {
            const double da = std::abs(area(a) - wanted), db = std::abs(area(b) - wanted);
            return std::abs(da - db) > 1e-9 ? da < db : a.b > b.b;
        });
    }
    return out;
}

// Fundação que deixou de atender, γz ou vento: as peças que respondem por isso voltam à seção do
// projeto, que atendia.
void Study::pinFor(const State& now, const StudyPoint& here) {
    const auto& m = base_;
    const auto changed = [&](std::size_t i) { return !items_[i].fixed && !items_[i].pinned && !same(shapeOf(now, i), items_[i].member.current); };
    for (const auto& f : here.failing) {
        if (known_.count(f.key)) continue;
        if (f.key.starts_with("γz") || f.key.starts_with("vento")) {
            // As que mais perderam rigidez, um quarto por vez.
            std::vector<std::pair<double, std::size_t>> lost;
            for (std::size_t i = 0; i < items_.size(); ++i)
                if (const double ratio = inertia(shapeOf(now, i)) / inertia(items_[i].member.current); changed(i) && ratio < 1)
                    lost.emplace_back(ratio, i);
            std::sort(lost.begin(), lost.end());
            for (std::size_t k = 0; k < (lost.size() + 3) / 4; ++k) items_[lost[k].second].pinned = true;
        } else if (f.key.starts_with("S")) {
            const auto found = m.footings().find(std::stoi(f.key.substr(1)));
            if (found == m.footings().end()) continue;
            std::set<int> nodes{found->second.node, found->second.partner};
            nodes.insert(found->second.others.begin(), found->second.others.end());
            bool any = false;
            for (const bool columns : {true, false}) {
                for (std::size_t i = 0; i < items_.size() && !(any && !columns); ++i) {
                    if (items_[i].column != columns || !changed(i)) continue;
                    for (int bar : items_[i].member.detail.elements) {
                        const auto& e = m.elements().at(bar);
                        if (nodes.count(e.start) || nodes.count(e.end)) items_[i].pinned = any = true;
                    }
                }
                // Depois, as vigas que chegam a esses pilares.
                for (const auto& item : items_) {
                    const auto& own = item.member.detail.elements;
                    if (!item.column || std::none_of(own.begin(), own.end(), [&](int bar) {
                            return nodes.count(m.elements().at(bar).start) || nodes.count(m.elements().at(bar).end);
                        })) continue;
                    for (int bar : own) nodes.insert(m.elements().at(bar).start), nodes.insert(m.elements().at(bar).end);
                }
            }
        }
    }
}

void Study::settle(State& best, StudyPoint& point, const std::string& stage, bool near) {
    for (auto& item : items_) item.release();
    for (auto& g : groups_) g.banned.clear();
    State now = best;
    StudyPoint here = evaluate(now);
    point = here;
    std::vector<State> seen{now};
    bool confirm = false;
    constexpr auto kMany = std::numeric_limits<std::size_t>::max();
    Merit reached{kMany, kMany, kNever};  // a melhor desde a partida, sem contá-la
    int idle = 0;
    for (int round = 1; round <= 30; ++round) {
        if (std::chrono::steady_clock::now() > deadline_) return;
        if (!tell(stage + ", rodada " + std::to_string(round), &point)) return;
        State next = now;
        if (!groups_.empty() && round <= 4) next.slabs = chooseSlabs(now, round == 1);
        for (auto& item : items_) item.table.clear();
        // Da segunda rodada em diante bastam as promissoras; ao parar de mudar, a busca completa
        // confirma ou recomeça.
        const bool full = confirm || (round == 1 && !near);
        next.shapes = pick(now, full ? Reach::Full : Reach::Short);
        if (stop_) return;
        if (next == now) {
            if (full) return;
            confirm = true;
            continue;
        }
        confirm = false;
        if (std::find(seen.begin(), seen.end(), next) != seen.end()) {
            // Voltou a uma solução já vista: das duas seções que se revezam, a menos rígida sai.
            for (std::size_t i = 0; i < items_.size(); ++i) {
                const Shape a = shapeOf(now, i), b = shapeOf(next, i);
                if (!same(a, b)) items_[i].banned.insert(keyOf(inertia(a) < inertia(b) ? a : b));
            }
            next.shapes = pick(now, Reach::Short);
            if (stop_ || next == now) return;
        }
        now = next;
        seen.push_back(now);
        here = evaluate(now);
        if (meritOf(here) < meritOf(point)) best = now, point = here;
        // Poucas peças se revezando não melhoram mais nada: ficam para a busca fina.
        if (const Merit merit = meritOf(here); merit < reached) reached = merit, idle = 0;
        else if (++idle >= 5) return;
        // Passou com os esforços de antes e reprovou com os da troca: na segunda vez, não volta
        // nesta busca.
        std::set<std::string> failing;
        for (const auto& f : here.failing) failing.insert(f.key);
        for (std::size_t i = 0; i < items_.size(); ++i)
            if (failing.count("D" + std::to_string(items_[i].member.detail.id)))
                if (const Key k = keyOf(shapeOf(now, i)); ++items_[i].strikes[k] > 1) items_[i].banned.insert(k);
        if (round > 2) pinFor(now, here);
        for (std::size_t g = 0; g < groups_.size(); ++g)
            for (int id : groups_[g].slabs)
                if (const auto key = "L" + std::to_string(id); failing.count(key) && !known_.count(key))
                    groups_[g].banned.insert(static_cast<int>(std::lround(now.slabs[g] * 1000)));
    }
}

std::vector<Study::Move> Study::moves(const State& now) {
    std::vector<Move> out;
    const auto cost = [&](const Item& item, const Shape& s) {
        const auto found = item.table.find(keyOf(s));
        return found == item.table.end() ? std::optional<double>() : costOf(item, now, s, found->second.steel, set_.prices);
    };
    // Lajes: 1 cm para cada lado.
    for (std::size_t g = 0; g < groups_.size(); ++g) {
        if (groups_[g].joist) {
            // Treliçadas: a altura de catálogo logo abaixo e a logo acima.
            const auto& o = groups_[g].options;
            const auto at = std::find_if(o.begin(), o.end(), [&](double v) { return std::abs(v - now.slabs[g]) < 1e-6; });
            if (at == o.end()) continue;
            if (at != o.begin()) out.push_back({{}, static_cast<int>(g), *std::prev(at), -1e9});
            if (std::next(at) != o.end()) out.push_back({{}, static_cast<int>(g), *std::next(at), -1e9});
            continue;
        }
        for (double step : {-0.01, 0.01}) {
            const double h = std::round((now.slabs[g] + step) * 1000) / 1000;
            const auto& o = groups_[g].options;
            if (std::none_of(o.begin(), o.end(), [&](double v) { return std::abs(v - h) < 1e-6; })) continue;
            out.push_back({{}, static_cast<int>(g), h, -1e9});
        }
    }
    // Todas as peças de uma mesma seção, juntas.
    std::map<std::pair<bool, Key>, std::vector<std::size_t>> kinds;
    for (std::size_t i = 0; i < items_.size(); ++i)
        if (!items_[i].fixed) kinds[{items_[i].column, keyOf(shapeOf(now, i))}].push_back(i);
    for (const auto& [kind, who] : kinds) {
        if (who.size() < 2) continue;
        for (int step : {-50, 50}) {
            const Shape to{kind.second.first / 1000.0, (kind.second.second + step) / 1000.0};
            Move move;
            bool fits = true;
            for (std::size_t i : who) {
                const auto& o = items_[i].options;
                fits = fits && std::any_of(o.begin(), o.end(), [&](const Shape& s) { return same(s, to); });
                move.shapes.emplace_back(i, to);
                const auto a = cost(items_[i], shapeOf(now, i)), b = cost(items_[i], to);
                if (a && b) move.guess += *b - *a;
            }
            if (fits) out.push_back(move);
        }
    }
    // Uma peça de cada vez: as seções vizinhas e as que custariam pouco a mais com estes esforços.
    std::set<std::pair<bool, Key>> allowed;
    for (const auto& [kind, who] : kinds) allowed.insert(kind);
    for (std::size_t i = 0; i < items_.size(); ++i) {
        const auto& item = items_[i];
        if (item.fixed) continue;
        const Shape s = shapeOf(now, i);
        const auto base = cost(item, s);
        std::vector<Move> own;
        for (const auto& t : item.options) {
            if (same(t, s) || ((item.column ? set_.columnTypes : set_.beamTypes) > 0 && !allowed.count({item.column, keyOf(t)}))) continue;
            const auto c = cost(item, t);
            const bool near = std::abs(t.b - s.b) < 0.0501 && std::abs(t.h - s.h) < 0.0501;
            if (!near && !(c && base && *c < *base * 1.10)) continue;
            own.push_back({{{i, t}}, -1, 0, c && base ? *c - *base : costOf(item, now, t, 0, set_.prices) - costOf(item, now, s, 0, set_.prices)});
        }
        std::sort(own.begin(), own.end(), [](const Move& a, const Move& b) { return a.guess < b.guess; });
        if (own.size() > 6) own.resize(6);
        out.insert(out.end(), own.begin(), own.end());
    }
    std::stable_sort(out.begin(), out.end(), [](const Move& a, const Move& b) { return a.guess < b.guess; });
    // Por último, em dupla: a viga um passo mais baixa com os seus pilares um passo maiores, e o
    // contrário. Sozinha, cada metade reprova ou encarece.
    const auto stepped = [&](std::size_t i, double by) -> std::optional<Shape> {
        const Shape s = shapeOf(now, i);
        for (const auto& t : items_[i].options)
            if (std::abs(t.b - s.b) < 1e-6 && std::abs(t.h - s.h - by) < 1e-6) return t;
        return {};
    };
    for (std::size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].column || items_[i].fixed) continue;
        std::set<int> nodes;
        for (int bar : items_[i].member.detail.elements)
            nodes.insert(base_.elements().at(bar).start), nodes.insert(base_.elements().at(bar).end);
        for (double step : {-0.05, 0.05}) {
            const auto beam = stepped(i, step);
            if (!beam) continue;
            Move move;
            move.shapes.emplace_back(i, *beam);
            for (std::size_t k = 0; k < items_.size(); ++k) {
                if (!items_[k].column || items_[k].fixed) continue;
                const auto& own = items_[k].member.detail.elements;
                if (std::any_of(own.begin(), own.end(), [&](int bar) {
                        return nodes.count(base_.elements().at(bar).start) || nodes.count(base_.elements().at(bar).end);
                    }))
                    if (const auto column = stepped(k, -step)) move.shapes.emplace_back(k, *column);
            }
            const auto fits = [&](const auto& pair) {
                const bool column = items_[pair.first].column;
                return (column ? set_.columnTypes : set_.beamTypes) <= 0 || allowed.count({column, keyOf(pair.second)});
            };
            if (move.shapes.size() > 1 && std::all_of(move.shapes.begin(), move.shapes.end(), fits)) out.push_back(move);
        }
    }
    return out;
}

bool Study::refine(State& best, StudyPoint& point) {
    if (!(set_.refineSeconds > 0)) return false;
    const auto start = std::chrono::steady_clock::now();
    const auto spent = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(); };
    deadline_ = start + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(set_.refineSeconds));
    if (set_.columns)
        for (double share : {0.25, 0.5}) {
            State t = slender(best, share);
            StudyPoint q;
            settle(t, q, "Busca fina, partindo de outros pilares");
            if (meritOf(q) < meritOf(point)) best = t, point = q;
            if (stop_ || spent() > set_.refineSeconds) return false;
        }
    std::vector<State> failed;
    const auto attempt = [&](const State& next) {
        if (next == best || std::find(failed.begin(), failed.end(), next) != failed.end()) return false;
        const auto here = evaluate(next);
        if (meritOf(here) < meritOf(point)) {
            best = next, point = here;
            return true;
        }
        failed.push_back(next);
        return false;
    };
    for (int pass = 1;; ++pass) {
        evaluate(best);  // os esforços da melhor solução
        for (auto& item : items_) item.table.clear(), item.release();
        for (auto& g : groups_) g.banned.clear();
        // Primeiro, todas as trocas de uma vez; depois, uma a uma sobre a melhor até aqui.
        State all = best;
        all.shapes = pick(best, pass == 1 ? Reach::Full : Reach::Short);
        if (stop_) return false;
        const auto list = moves(best);
        bool gained = attempt(all);
        int done = 0;
        for (const auto& move : list) {
            ++done;
            if (spent() > set_.refineSeconds) return false;
            if (!tell("Busca fina, passada " + std::to_string(pass) + ": troca " + std::to_string(done) + " de " + std::to_string(list.size()), &point))
                return false;
            gained = attempt(after(best, move)) || gained;
        }
        if (!gained) return true;
    }
}

// As mudanças de seção de um pilar que custam menos que a seção única, com os esforços do último
// cálculo, da melhor para a pior. O detalhamento já traz arranques, emendas e barras que param.
std::vector<std::pair<double, Step>> Study::stepsFor(const State& now, std::size_t index, StructuralModel& m) const {
    std::vector<std::pair<double, Step>> out;
    const Item& item = items_[index];
    const auto& bars = item.member.detail.elements;
    const Shape low = shapeOf(now, index);
    const auto foot = [&](int bar) {
        const auto& e = m.elements().at(bar);
        return m.point3d(e.start).z < m.point3d(e.end).z ? e.start : e.end;
    };
    // Só onde chega viga; em prédio alto, em três alturas.
    std::vector<int> cuts;
    for (std::size_t k = 1; k < bars.size(); ++k) {
        const auto around = m.elementsOf(foot(bars[k]));
        if (std::any_of(around.begin(), around.end(), [&](int id) { return m.level(id); })) cuts.push_back(static_cast<int>(k));
    }
    if (cuts.size() > 4) {
        const auto n = cuts.size();
        cuts = {cuts[n / 4], cuts[n / 2], cuts[3 * n / 4]};
    }
    std::set<Key> used;
    for (std::size_t i = 0; i < items_.size(); ++i)
        if (items_[i].column) used.insert(keyOf(shapeOf(now, i)));
    std::vector<Shape> uppers;
    for (const auto& s : candidates(true, set_.keepColumnWidth ? low.b : 0, 0)) {
        if (s.b > low.b + 1e-6 || s.h > low.h + 1e-6 || same(s, low)) continue;
        if (set_.columnTypes > 0 && !used.count(keyOf(s)) && static_cast<int>(used.size()) >= set_.columnTypes) continue;
        uppers.push_back(s);
    }
    const auto costOfParts = [&](int from, const Shape& up, double steel) {
        double sum = 0;
        for (std::size_t k = 0; k < bars.size(); ++k) {
            const Shape& s = from > 0 && static_cast<int>(k) >= from ? up : low;
            sizing::Member part;
            part.length = m.length(bars[k]);
            const auto money = moneyOf(sizing::consumption(part, s, true, 0), fckOf(item, now), set_.prices.forColumns());
            sum += money[0] + money[2];
        }
        return sum + steel * set_.prices.steel;
    };
    const auto lowSection = sizing::sectionFor(m, low);
    std::vector<int> was;
    for (int bar : bars) was.push_back(m.elements().at(bar).section);
    auto detail = m.details().at(item.member.detail.id);
    detail.params.phiBottom = detail.params.phiStirrup = 0;
    detail.barsB = detail.barsH = 0;
    const auto designed = [&](int from, const Shape& up) -> std::optional<double> {
        const int section = from > 0 ? sizing::sectionFor(m, up) : lowSection;
        for (std::size_t k = 0; k < bars.size(); ++k)
            m.assign({bars[k]}, std::nullopt, from > 0 && static_cast<int>(k) >= from ? section : lowSection);
        const auto d = doc_.tryColumn(m, detail);
        for (std::size_t k = 0; k < bars.size(); ++k) m.assign({bars[k]}, std::nullopt, was[k]);
        if (!d.ok()) return std::nullopt;
        return costOfParts(from, up, d.steelMass + d.stirrupMass);
    };
    const auto whole = designed(0, low);
    if (!whole) return out;
    for (int from : cuts) {
        auto order = uppers;
        std::sort(order.begin(), order.end(), [&](const Shape& a, const Shape& b) { return costOfParts(from, a, 0) < costOfParts(from, b, 0); });
        // As mais baratas que passam: depois de três, as maiores só pesam mais.
        int passed = 0;
        for (const auto& up : order) {
            if (passed >= 3 || costOfParts(from, up, 0) >= *whole) break;
            const auto cost = designed(from, up);
            if (!cost) continue;
            ++passed;
            if (*cost < *whole * (1 - 1e-6)) out.push_back({*cost - *whole, Step{from, up}});
        }
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    if (out.size() > 4) out.resize(4);
    return out;
}

void Study::stagger(State& best, StudyPoint& point) {
    if (!set_.columns || !set_.stepColumns) return;
    const auto start = std::chrono::steady_clock::now();
    // Tempo próprio, além do da busca fina: poucas voltas bastam.
    const double limit = std::max(20.0, 0.5 * set_.refineSeconds);
    const auto late = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() > limit; };
    for (int round = 1; round <= 3 && !late(); ++round) {
        if (!tell("Pilares menores nos andares de cima, rodada " + std::to_string(round), &point)) return;
        evaluate(best);
        std::vector<std::size_t> who;
        for (std::size_t i = 0; i < items_.size(); ++i)
            if (items_[i].column && !items_[i].fixed && best.steps[i].from == 0 && items_[i].member.detail.elements.size() > 1 &&
                !(kept(best, i) && items_[i].member.mixed))
                who.push_back(i);
        std::vector<std::vector<std::pair<double, Step>>> found(who.size());
        std::atomic<std::size_t> next{0};
        std::vector<std::future<void>> running;
        const std::size_t workers = std::min<std::size_t>(std::max(1u, std::thread::hardware_concurrency()), std::max<std::size_t>(who.size(), 1));
        for (std::size_t w = 0; w < workers; ++w)
            running.push_back(std::async(std::launch::async, [&] {
                StructuralModel m = doc_.model();
                for (std::size_t k = next++; k < who.size(); k = next++) found[k] = stepsFor(best, who[k], m);
            }));
        for (auto& r : running) r.get();
        trials_ += static_cast<int>(who.size());
        std::vector<std::size_t> order;
        for (std::size_t k = 0; k < who.size(); ++k)
            if (!found[k].empty()) order.push_back(k);
        std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return found[a].front().first < found[b].front().first; });
        if (order.empty()) return;
        bool gained = false;
        const auto attempt = [&](const State& s) {
            const auto here = evaluate(s);
            if (!(meritOf(here) < meritOf(point))) return false;
            best = s, point = here;
            return gained = true;
        };
        // Todos de uma vez; se algo reprovar, metade, e assim por diante; por fim, um a um.
        bool grouped = false;
        for (std::size_t many = order.size(); many > 1 && !grouped && !late(); many /= 2) {
            State s = best;
            for (std::size_t k = 0; k < many; ++k) s.steps[who[order[k]]] = found[order[k]].front().second;
            grouped = attempt(s);
            if (!tell({}, &point)) return;
        }
        if (!grouped)
            for (std::size_t k : order)
                for (const auto& [saving, step] : found[k]) {
                    if (late() || !tell({}, &point)) return;
                    State s = best;
                    s.steps[who[k]] = step;
                    if (attempt(s)) break;
                }
        if (!gained) return;
    }
}

void Study::review(const State& solution, StudyResult& out) {
    // Preços e número de seções comparam as peças com uma seção só.
    State best = solution;
    best.steps.assign(items_.size(), {});
    evaluate(best);
    for (auto& item : items_) item.table.clear(), item.release();
    const auto& p = set_.prices;
    const auto priced = [&p](double concrete, double steel, double form) {
        sizing::Prices q = p;
        q.concrete *= concrete, q.steel *= steel;
        for (double* f : {&q.form, &q.columnForm, &q.slabForm, &q.footingForm}) *f *= form;
        return q;
    };
    const std::vector<std::pair<std::string, sizing::Prices>> cases{
        {"Aço 20% mais caro", priced(1, 1.2, 1)},      {"Aço 20% mais barato", priced(1, 0.8, 1)},
        {"Concreto 20% mais caro", priced(1.2, 1, 1)}, {"Concreto 20% mais barato", priced(0.8, 1, 1)},
        {"Fôrma 20% mais cara", priced(1, 1, 1.2)},    {"Fôrma 20% mais barata", priced(1, 1, 0.8)}};
    std::vector<sizing::Prices> all{p};
    for (const auto& c : cases) all.push_back(c.second);
    tryShapes(best, all, Reach::Short);
    if (stop_) return;
    const auto costAt = [&](const State& s, const sizing::Prices& prices) {
        double sum = 0;
        for (std::size_t i = 0; i < items_.size(); ++i) {
            if (items_[i].fixed) continue;
            const Shape shape = shapeOf(s, i);
            if (const auto t = items_[i].table.find(keyOf(shape)); t != items_[i].table.end()) sum += costOf(items_[i], best, shape, t->second.steel, prices);
        }
        return sum;
    };
    // Só o efeito do preço: a referência é a mesma escolha, peça a peça, com os preços de agora.
    // (γz, vento e fundações podem segurar a solução acima dela.)
    const auto chosenAt = [&](const sizing::Prices& prices) {
        State other = best;
        for (const bool column : {false, true}) {
            if (!(column ? set_.columns : set_.beams)) continue;
            const auto shapes = choose(best, column, column ? set_.columnTypes : set_.beamTypes, prices);
            for (std::size_t i = 0; i < items_.size(); ++i)
                if (items_[i].column == column) other.shapes[i] = shapes[i];
        }
        return other;
    };
    const State reference = chosenAt(p);
    for (const auto& [name, prices] : cases) {
        const State other = chosenAt(prices);
        StudyResult::Scenario s{name, costAt(best, prices), 0, 0};
        for (std::size_t i = 0; i < items_.size(); ++i) s.changes += !same(shapeOf(reference, i), shapeOf(other, i));
        s.best = s.kept - std::max(0.0, costAt(reference, prices) - costAt(other, prices));
        out.scenarios.push_back(s);
        if (!tell("Análise de preços", nullptr)) return;
    }
    // Quanto custa ter menos tipos de seção.
    for (const bool column : {false, true}) {
        if (!(column ? set_.columns : set_.beams)) continue;
        choose(best, column, 0, p, column ? &out.columnKinds : &out.beamKinds);
        if (stop_) return;
    }
}

StudyResult Study::run() {
    const auto start = std::chrono::steady_clock::now();
    StudyResult out;
    tell("Preparando", nullptr);
    if (!prepare()) {
        out.error = "Não há vigas ou pilares de concreto nem lajes para estudar.";
        return out;
    }
    out.original = original_;
    out.outside = outside_;
    State first;
    first.shapes.assign(items_.size(), {});
    first.steps.assign(items_.size(), {});
    for (const auto& g : groups_) first.slabs.push_back(g.thickness);

    // Como está hoje, com as fundações de hoje.
    const bool footings = set_.footings;
    set_.footings = false;
    evaluate(first);
    if (!doc_.solved()) {
        out.error = "A estrutura não calcula: resolva antes o que está na aba Mensagens.";
        return out;
    }
    const auto totals = doc_.takeoff();
    stairConcrete_ = totals.stairVolume, stairSteel_ = totals.stairSteelMass;
    out.before = measure();
    out.before.name = "Hoje";
    for (const auto& f : out.before.failing) known_.insert(f.key);
    gammaBefore_ = out.before.gammaZ, driftBefore_ = out.before.drift;
    history_.clear();
    record_ = meritOf(out.before);
    history_.push_back(record_.cost);
    set_.footings = footings;
    std::vector<double> costBefore(items_.size(), 0);
    const auto costs = [&](std::vector<double>& list, std::vector<double>* usage) {
        for (std::size_t i = 0; i < items_.size(); ++i) {
            const auto& item = items_[i];
            const int id = item.member.detail.id;
            double steel = 0, worst = 0;
            if (item.column) {
                const auto& d = doc_.columnDesigns().at(id);
                steel = d.steelMass + d.stirrupMass, worst = d.worst;
            } else {
                const auto& d = doc_.designs().at(id);
                steel = d.steelMass + d.stirrupMass;
            }
            const auto& m = doc_.model();
            sizing::Consumption use{0, steel, 0};
            for (int bar : item.member.detail.elements) {
                const auto& dims = m.sections().at(m.elements().at(bar).section).dimensions;
                sizing::Member part;
                part.length = m.length(bar);
                const auto piece = sizing::consumption(part, {dims.at(0), dims.size() > 1 ? dims[1] : dims[0]}, item.column, 0);
                use.concrete += piece.concrete, use.form += piece.form;
            }
            const auto money = moneyOf(use, m.details().at(id).params.fck / 1e6, item.column ? set_.prices.forColumns() : set_.prices);
            list[i] = money[0] + money[1] + money[2];
            if (usage) (*usage)[i] = worst;
        }
    };
    costs(costBefore, nullptr);
    out.classBefore = superstructure_;

    std::vector<int> classes{0};
    for (int fck : set_.classes)
        if (fck > superstructure_) classes.push_back(fck);
    std::sort(classes.begin(), classes.end());
    State best = first;
    StudyPoint point = out.before;
    State warm = first;
    for (int fck : classes) {
        const int shown = fck ? fck : superstructure_;
        State s = warm;
        s.fck = fck;
        StudyPoint p;
        const std::string stage = "Trocando seções, C" + std::to_string(shown);
        // As classes seguintes partem da solução da anterior.
        const bool opening = out.classes.empty();
        settle(s, p, stage, !opening);
        if (set_.columns && opening && !stop_) {
            State t = slender(s, 0);
            StudyPoint q;
            settle(t, q, stage + ", partindo de pilares esbeltos");
            if (meritOf(q) < meritOf(p)) s = t, p = q;
        }
        if (stop_ && !(meritOf(p) < meritOf(point))) break;
        p.name = "C" + std::to_string(shown);
        out.classes.push_back({shown, p});
        if (meritOf(p) < meritOf(point)) best = s, point = p;
        warm = s;
        if (stop_) break;
    }
    if (!stop_) out.local = refine(best, point);
    if (!stop_) stagger(best, point);
    out.stopped = stop_;
    stop_ = false;
    progress_ = out.stopped ? StudyProgress{} : progress_;
    if (!out.stopped) review(best, out);
    // A solução final: um último cálculo completo, do zero.
    best = even(best);
    out.after = evaluate(best);
    out.after.name = "Otimizado";
    if (meritOf(out.before) < meritOf(out.after)) {
        // Nada melhor que o de hoje.
        best = first;
        const bool keep = set_.footings;
        set_.footings = false;
        out.after = evaluate(best);
        set_.footings = keep;
        out.after.name = "Otimizado";
    }
    out.model = doc_.model();
    out.classAfter = best.fck ? best.fck : superstructure_;
    std::vector<double> costAfter(items_.size(), 0), usage(items_.size(), 0);
    costs(costAfter, &usage);
    for (std::size_t i = 0; i < items_.size(); ++i) {
        const auto& item = items_[i];
        StudyChange c;
        c.name = original_.elementNames(item.member.detail.elements);
        c.column = item.column, c.varied = item.member.mixed && kept(best, i);
        c.before = item.member.current, c.after = shapeOf(best, i);
        if (item.member.mixed && !kept(best, i)) c.varied = true;
        if (const Step& step = best.steps[i]; step.from > 0) {
            const auto& e = original_.elements().at(item.member.detail.elements[static_cast<std::size_t>(step.from)]);
            c.upper = step.shape, c.above = std::min(original_.point3d(e.start).z, original_.point3d(e.end).z);
        }
        c.costBefore = costBefore[i], c.costAfter = costAfter[i], c.usage = usage[i];
        out.changes.push_back(c);
    }
    for (std::size_t g = 0; g < groups_.size(); ++g)
        out.slabs.push_back({groups_[g].thickness, best.slabs[g], static_cast<int>(groups_[g].slabs.size()), groups_[g].joist});
    // O que o número não diz sozinho.
    const auto note = [&](const std::string& text) { out.notes.push_back(text); };
    const auto actions = solver::actionsIn(original_);
    bool wind = false;
    for (std::size_t a = static_cast<std::size_t>(model::Action::WindXPlus); a < actions.size(); ++a) wind = wind || actions[a];
    if (!wind && original_.spatial() && set_.columns)
        note("O projeto está sem vento: os pilares foram escolhidos sem ele e devem aumentar. Lance o vento e rode de novo antes "
             "de usar estas seções.");
    if (!doc_.combined()) note("As combinações de ações estão desligadas: vale o carregamento lançado.");
    if (!out.after.ok())
        note(std::to_string(out.after.failing.size()) + " verificação(ões) não atendem mesmo na melhor solução; o projeto de hoje tem " +
             std::to_string(out.before.failing.size()) + ". O custo só vale depois de resolver isso.");
    if (std::any_of(out.after.failing.begin(), out.after.failing.end(), [](const auto& f) { return f.text.find("Torção") != std::string::npos; }))
        note("Há vigas que não passam por torção em nenhuma altura testada. Se ela for só de compatibilidade, use antes Analisar > "
             "Reduzir a torção de compatibilidade; senão, libere a largura das vigas.");
    if (std::any_of(out.slabs.begin(), out.slabs.end(), [&](const auto& s) { return !s.joist && s.after < s.before - 1e-6 && std::abs(s.after - set_.minSlab) < 1e-6; }))
        note("Há lajes na espessura mínima pedida (" + std::to_string(static_cast<int>(std::lround(set_.minSlab * 100))) +
             " cm): o limite, e não o cálculo, decidiu. Laje fina também pesa no ruído e na vibração, que não entram aqui.");
    if (doc_.analysisOptions().type == solver::AnalysisType::Linear && out.after.gammaZ > 1.09 && out.after.gammaZ < 1.1 + 1e-9)
        note("A estabilidade do prédio segura a solução: γz chegou perto de 1,10, o limite do cálculo de 1ª ordem. Com P-Delta o "
             "limite passa a 1,30, e o estudo pode achar pilares menores.");
    if (set_.maxBeam > 0 && std::any_of(out.changes.begin(), out.changes.end(), [&](const auto& c) { return !c.column && c.after.h > set_.maxBeam - 1e-6; }))
        note("Há vigas na altura máxima pedida: com mais altura o custo pode cair.");
    if (std::any_of(base_.slabs().begin(), base_.slabs().end(), [](const auto& s) { return s.second.kind == model::SlabKind::Joist; }))
        note("Lajes treliçadas: alturas de catálogo (enchimento de 8 a 30 cm mais a capa), com o enchimento no preço informado. A fôrma e o "
             "escoramento delas não entram.");
    if (std::any_of(base_.slabs().begin(), base_.slabs().end(), [](const auto& s) { return s.second.ribbed() && s.second.kind != model::SlabKind::Joist; }))
        note("As lajes nervuradas moldadas na obra ficam como estão.");
    if (std::any_of(best.steps.begin(), best.steps.end(), [](const Step& s) { return s.from > 0; }))
        note("Há pilares com seção menor nos andares de cima, centralizados. Para alinhar uma face, escolha no detalhamento: o momento do desvio "
             "entra no cálculo e a peça precisa ser conferida de novo. Os preços e a curva de seções abaixo comparam pilares de seção única.");
    if (set_.footings && !original_.footings().empty())
        note("As fundações acompanham as cargas novas. Escavação, reaterro e estacas não entram no custo.");
    note("O custo não inclui as emendas do aço, as perdas de corte, o escoramento nem a mão de obra à parte.");
    out.history = history_;
    out.analyses = analyses_, out.trials = trials_;
    out.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    return out;
}
}

StudyResult studyCost(const persistence::Project& project, const StudySettings& settings, const StudyProgress& progress) {
    return Study(project, settings, progress).run();
}
}
