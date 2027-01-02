#include "core/combinations/Combinations.h"

#include "core/materials/Material.h"
#include "core/results/Checks.h"
#include "core/sections/Folded.h"
#include "core/slabs/Slabs.h"
#include "core/solver/Expanded.h"
#include "core/steel/Member.h"
#include "core/units/Number.h"

#include <algorithm>
#include <cmath>
#include <future>
#include <map>
#include <set>
#include <thread>

namespace viga::solver {
namespace {
using model::Action;
using model::ElementId;
using model::kActions;
using model::StructuralModel;

constexpr Action kWinds[] = {Action::WindXPlus, Action::WindXPlus2, Action::WindXMinus, Action::WindXMinus2, Action::WindYPlus, Action::WindYPlus2, Action::WindYMinus, Action::WindYMinus2};
constexpr std::size_t at(Action a) { return static_cast<std::size_t>(a); }

// Extremos exatos de um polinômio no trecho.
void extremes(const std::array<double, 6>& c, double h, double s0, Envelope::Limit& high, Envelope::Limit& low,
              int combination, bool& first) {
    std::array<double, 6> derivative{};
    for (int i = 1; i < 6; ++i) derivative[i - 1] = i * c[i];
    std::vector<double> points = roots(derivative, h);
    points.push_back(0);
    points.push_back(h);
    for (double x : points) {
        const double v = evaluate(c, x);
        if (first || v > high.value) high = {v, s0 + x, combination};
        if (first || v < low.value) low = {v, s0 + x, combination};
        first = false;
    }
}

void widen(Envelope::Limit& high, Envelope::Limit& low, const Span& span, int combination, bool first) {
    if (first || span.max > high.value) high = {span.max, span.atMax, combination};
    if (first || span.min < low.value) low = {span.min, span.atMin, combination};
}

Envelope envelopeOf(const Combined& all) {
    Envelope out;
    const std::vector<int> cases = all.ultimate();
    bool first = true;
    for (int index : cases) {
        const Analysis& a = all.analyses[static_cast<std::size_t>(index)];
        if (a.spatial) {
            const Results3d& r = *a.spatial;
            if (first) {
                out.bars.resize(r.members.size());
                out.supports.resize(r.reactions.size());
            }
            for (std::size_t i = 0; i < r.members.size() && i < out.bars.size(); ++i) {
                out.bars[i].element = r.members[i].element;
                for (std::size_t e = 0; e < kEfforts; ++e)
                    widen(out.bars[i].max[e], out.bars[i].min[e], r.members[i].effort[e], index, first);
            }
            for (std::size_t i = 0; i < r.reactions.size() && i < out.supports.size(); ++i) {
                auto& s = out.supports[i];
                s.node = r.reactions[i].node;
                s.restrained = r.reactions[i].restrained;
                for (std::size_t c = 0; c < 6; ++c) {
                    const double v = r.reactions[i].value[c];
                    if (first || v > s.max[c].value) s.max[c] = {v, 0, index};
                    if (first || v < s.min[c].value) s.min[c] = {v, 0, index};
                }
            }
            first = false;
        } else if (a.results) {
            const Results& r = *a.results;
            constexpr std::pair<Quantity, Effort> kPairs[] = {{Quantity::Axial, Effort::Axial},
                                                              {Quantity::Shear, Effort::ShearY},
                                                              {Quantity::Moment, Effort::MomentZ}};
            std::map<ElementId, std::size_t> place;
            for (std::size_t i = 0; i < out.bars.size(); ++i) place[out.bars[i].element] = i;
            std::map<ElementId, bool> fresh;
            for (const Piece& p : r.pieces) {
                if (!place.count(p.element)) {
                    place[p.element] = out.bars.size();
                    out.bars.push_back({p.element, {}, {}});
                }
                auto& bar = out.bars[place.at(p.element)];
                const bool start = first && !fresh[p.element];
                for (const auto& [quantity, effort] : kPairs) {
                    const auto e = static_cast<std::size_t>(effort);
                    bool initial = start;
                    extremes(p.polynomial(quantity), p.s1 - p.s0, p.s0, bar.max[e], bar.min[e], index, initial);
                }
                fresh[p.element] = true;
            }
            if (first) out.supports.resize(r.reactions.size());
            for (std::size_t i = 0; i < r.reactions.size() && i < out.supports.size(); ++i) {
                const Reaction& q = r.reactions[i];
                auto& s = out.supports[i];
                s.node = q.node;
                s.restrained = {q.hasForceX, false, q.hasForce, false, q.hasMoment, false};
                const double values[6] = {q.forceX, 0, q.force, 0, q.moment, 0};
                for (std::size_t c = 0; c < 6; ++c) {
                    if (first || values[c] > s.max[c].value) s.max[c] = {values[c], 0, index};
                    if (first || values[c] < s.min[c].value) s.min[c] = {values[c], 0, index};
                }
            }
            first = false;
        }
    }
    std::sort(out.bars.begin(), out.bars.end(),
              [](const Envelope::Bar& a, const Envelope::Bar& b) { return a.element < b.element; });
    std::sort(out.supports.begin(), out.supports.end(),
              [](const Envelope::Support& a, const Envelope::Support& b) { return a.node < b.node; });

    // Curvas: os trechos são os mesmos em todas as combinações.
    const auto sampleAll = [&](std::size_t count, auto piecesOf, auto valueOf) {
        out.high.assign(count, {});
        out.low.assign(count, {});
        bool start = true;
        for (int index : cases) {
            const auto* pieces = piecesOf(all.analyses[static_cast<std::size_t>(index)]);
            if (!pieces || pieces->size() != count) {
                out.high.clear(), out.low.clear();
                return;
            }
            for (std::size_t i = 0; i < count; ++i) {
                const auto& p = (*pieces)[i];
                for (std::size_t e = 0; e < kEfforts; ++e)
                    for (std::size_t k = 0; k < kEnvelopeSamples; ++k) {
                        const double s = p.s0 + (p.s1 - p.s0) * static_cast<double>(k) / (kEnvelopeSamples - 1);
                        const double v = valueOf(p, static_cast<Effort>(e), s);
                        double &high = out.high[i][e][k], &low = out.low[i][e][k];
                        if (start || v > high) high = v;
                        if (start || v < low) low = v;
                    }
            }
            start = false;
        }
    };
    if (cases.empty()) return out;
    if (const auto& r = all.characteristic.spatial) {
        sampleAll(
            r->pieces.size(),
            [](const Analysis& a) { return a.spatial ? &a.spatial->pieces : nullptr; },
            [](const Piece3d& p, Effort e, double s) { return p.at(e, s); });
    } else if (const auto& flat = all.characteristic.results) {
        sampleAll(
            flat->pieces.size(),
            [](const Analysis& a) { return a.results ? &a.results->pieces : nullptr; },
            [](const Piece& p, Effort e, double s) {
                return e == Effort::Axial ? p.axial(s) : e == Effort::ShearY ? p.shear(s)
                       : e == Effort::MomentZ                                ? p.moment(s)
                                                                             : 0.0;
            });
    }
    return out;
}

// Avisos de tensão e flecha: a tensão usa o pior das combinações raras (valores
// característicos); a flecha, a quase permanente nas barras de concreto e a pior
// das raras nas demais.
template <class R, class Get>
void mergeWarnings(const StructuralModel& m, Combined& all, R& base, Get get) {
    std::map<std::pair<ElementId, bool>, StressWarning> stress;
    for (const auto& w : base.stressWarnings) stress[{w.element, w.tension}] = w;
    std::vector<DeflectionWarning> spans = base.spans;
    const R* quasi = nullptr;
    std::vector<const R*> rare;
    for (std::size_t i = 0; i < all.list.size(); ++i) {
        const R* r = get(all.analyses[i]);
        if (!r) continue;
        if (all.list[i].state == LimitState::QuasiPermanent) quasi = r;
        if (all.list[i].state == LimitState::Rare) rare.push_back(r);
    }
    for (const R* r : rare)
        for (const auto& w : r->stressWarnings) {
            auto [found, added] = stress.emplace(std::pair{w.element, w.tension}, w);
            if (!added && w.stress > found->second.stress) found->second = w;
        }
    base.stressWarnings.clear();
    for (const auto& [key, w] : stress) base.stressWarnings.push_back(w);
    for (std::size_t i = 0; i < spans.size(); ++i) {
        const ElementId first = spans[i].elements.front();
        const auto material = m.materials().find(m.elements().at(first).material);
        const bool concrete = material != m.materials().end() && model::looksConcrete(material->second);
        if (concrete && quasi && i < quasi->spans.size()) {
            spans[i] = quasi->spans[i];
        } else if (!concrete) {
            for (const R* r : rare)
                if (i < r->spans.size() && r->spans[i].deflection > spans[i].deflection) spans[i] = r->spans[i];
        }
    }
    base.spans = spans;
    base.deflectionWarnings.clear();
    for (const auto& s : spans)
        if (s.deflection > s.limit * (1 + 1e-9)) base.deflectionWarnings.push_back(s);
}

// Deslocamento médio de cada nível, nas duas direções horizontais.
struct Level {
    double z = 0, height = 0, x = 0, y = 0;
};
std::vector<Level> levelsOf(const Analysis& a) {
    std::vector<Level> out;
    if (a.spatial)
        for (const auto& s : a.spatial->storeys) out.push_back({s.z, s.height, s.ux, s.uy});
    if (a.results)
        for (const auto& s : a.results->storeys) out.push_back({s.y, s.height, s.displacement, 0});
    std::sort(out.begin(), out.end(), [](const Level& p, const Level& q) { return p.z < q.z; });
    return out;
}

// Quanto um nó andou na horizontal.
double shiftOf(const Analysis& a, model::NodeId node, bool alongX) {
    if (a.spatial)
        for (const auto& d : a.spatial->displacements)
            if (d.node == node) return d.value[alongX ? 0 : 1];
    if (a.results && alongX)
        for (const auto& d : a.results->displacements)
            if (d.node == node) return d.u;
    return 0;
}

std::vector<WindDrift> driftOf(const Combined& all, const StructuralModel& m) {
    std::vector<WindDrift> out;
    // Pilares todos de aço seguem os limites da NBR 8800. O pedestal de concreto embaixo deles não é pilar.
    const auto steelAt = [&](ElementId id) {
        const auto material = m.materials().find(m.elements().at(id).material);
        return material != m.materials().end() && model::looksSteel(material->second);
    };
    const auto upper = [&](ElementId id) { const auto& e = m.elements().at(id); return m.point3d(e.start).z > m.point3d(e.end).z ? e.start : e.end; };
    // Barra que não faz piso: longarina, terça, cantoneira ou barra de tesoura de chapa dobrada. O pilar que continua depois dela é o mesmo pavimento.
    const auto light = [&](ElementId id) {
        const auto& e = m.elements().at(id);
        const auto section = m.sections().find(e.section);
        return e.steel.sheeted || e.steel.tie || (section != m.sections().end() && (section->second.shape == "l" || sections::isFolded(section->second.shape)));
    };
    int columns = 0, steel = 0;
    bool floors = false, girted = false;  // girted: longarinas no meio dos pilares
    struct Post {
        model::NodeId top = 0;
        double height = 0;
    };
    std::vector<Post> posts;
    std::set<ElementId> pedestals;
    for (const auto& [support, kind] : m.supports())
        if (const auto head = metal::pedestalHead(m, support))
            for (model::NodeId node = support; node != head;)
                for (ElementId id : m.elementsOf(node))
                    if (m.vertical(id) && upper(id) != node) {
                        pedestals.insert(id), node = upper(id);
                        break;
                    }
    for (const auto& [id, e] : m.elements()) {
        if (!m.vertical(id) || (steelAt(id) && light(id))) continue;  // montante de tesoura e corrente não são pilar
        const model::NodeId head = upper(id);
        bool goesOn = false, floor = !m.slabs().empty(), sheets = false;
        for (ElementId other : m.elementsOf(head)) {
            if (other == id) continue;
            if (m.vertical(other) && upper(other) != head && !(steelAt(other) && light(other))) {
                goesOn = true;
            } else floor = floor || !light(other), sheets = sheets || m.elements().at(other).steel.sheeted;
        }
        if (pedestals.count(id)) continue;
        ++columns, steel += steelAt(id);
        if (goesOn) floors = floors || floor, girted = girted || sheets;
        else {
            // Desce até o pé, enquanto for o mesmo pilar.
            Post post{head, m.length(id)};
            model::NodeId ground = 0;
            for (ElementId at = id, next = id; next; at = next) {
                const auto& now = m.elements().at(at);
                const model::NodeId foot = upper(at) == now.start ? now.end : now.start;
                next = 0, ground = foot;
                for (ElementId below : m.elementsOf(foot))
                    if (below != at && m.vertical(below) && upper(below) == foot && steelAt(below) == steelAt(id) && !m.elements().at(below).steel.tie) next = below;
                if (next) post.height += m.length(next);
            }
            // Montante de treliça laminada não chega ao chão.
            bool stands = m.supports().count(ground) > 0;
            for (ElementId under : m.elementsOf(ground)) stands = stands || (!steelAt(under) && m.vertical(under));
            if (stands) posts.push_back(post);
        }
    }
    const bool metal = columns > 0 && steel == columns, single = !floors && (metal || girted);
    int still = -1;
    for (std::size_t i = 0; i < all.list.size(); ++i)
        if (all.list[i].state == LimitState::QuasiPermanent) still = static_cast<int>(i);
    if (still < 0) return out;
    const auto rest = levelsOf(all.analyses[static_cast<std::size_t>(still)]);
    for (std::size_t i = 0; i < all.list.size(); ++i) {
        const Combination& c = all.list[i];
        if (c.state != LimitState::Frequent) continue;
        for (Action wind : kWinds) {
            if (c.factors[at(wind)] == 0) continue;
            // A diferença para a combinação sem vento (mesmos G e Q) é só o vento.
            const auto moved = levelsOf(all.analyses[i]);
            if (moved.size() != rest.size() || moved.empty()) continue;
            const bool alongX = model::windDirection(wind) < 2;
            WindDrift d;
            d.action = wind, d.steel = metal;
            const double scale = metal ? 1 / c.factors[at(wind)] : 1;
            double below = 0;
            if (single) {
                // Galpão: o topo de cada pilar, com a altura dele, e não a média dos nós do telhado.
                for (const auto& post : posts) {
                    const double u = std::abs(shiftOf(all.analyses[i], post.top, alongX) - shiftOf(all.analyses[static_cast<std::size_t>(still)], post.top, alongX)) * scale;
                    if (d.height == 0 || u / post.height > d.top / d.height) d.top = u, d.height = post.height;
                }
                d.topLimit = d.height / (metal ? 300 : 1700);
                if (d.height > 0) out.push_back(d);
                continue;
            }
            for (std::size_t k = 0; k < moved.size(); ++k) {
                const double u = (alongX ? moved[k].x - rest[k].x : moved[k].y - rest[k].y) * scale;
                const double h = moved[k].height;
                d.height += h;
                d.top = std::abs(u);
                if (h > 0) {
                    const double step = std::abs(u - below), limit = h / (metal ? 500 : 850);
                    if (d.storeyLimit == 0 || step / limit > d.storey / d.storeyLimit)
                        d.storey = step, d.storeyLimit = limit, d.z = moved[k].z;
                }
                below = u;
            }
            d.topLimit = d.height / (metal ? 400 : 1700);
            if (d.height > 0) out.push_back(d);
        }
    }
    return out;
}
}

double WindDrift::ratio() const {
    return std::max(topLimit > 0 ? top / topLimit : 0, storeyLimit > 0 ? storey / storeyLimit : 0);
}

const char* actionSymbol(Action a) {
    constexpr const char* names[] = {"G", "Q", "W+X", "W−X", "W+Y", "W−Y", "W+X₂", "W−X₂", "W+Y₂", "W−Y₂"};
    return names[at(a)];
}

const char* actionName(Action a) {
    constexpr const char* names[] = {"Permanente (G)", "Acidental (Q)", "Vento no sentido +X", "Vento no sentido −X",
                                     "Vento no sentido +Y", "Vento no sentido −Y",
                                     "Vento +X, 2ª pressão interna", "Vento −X, 2ª pressão interna",
                                     "Vento +Y, 2ª pressão interna", "Vento −Y, 2ª pressão interna"};
    return names[at(a)];
}

std::string Combination::name() const {
    switch (state) {
    case LimitState::Characteristic: return "Característico";
    case LimitState::Ultimate: return "ELU " + std::to_string(number);
    case LimitState::QuasiPermanent: return "ELS quase permanente";
    case LimitState::Frequent: return "ELS frequente " + std::to_string(number);
    case LimitState::Rare: return "ELS rara " + std::to_string(number);
    }
    return {};
}

std::string Combination::formula() const {
    std::string out;
    for (std::size_t i = 0; i < factors.size(); ++i) {
        const double k = factors[i];
        if (k == 0) continue;
        if (!out.empty()) out += " + ";
        if (std::abs(k - 1) > 1e-12 || state == LimitState::Ultimate)
            out += units::formatDecimal(std::round(k * 1000) / 1000) + " ";
        out += actionSymbol(static_cast<Action>(i));
    }
    for (const auto& [k, symbol] : {std::pair{std::abs(temperature), temperature < 0 ? "T−" : "T+"}, std::pair{shrinkage, "R"}}) {
        if (k == 0) continue;
        if (!out.empty()) out += " + ";
        if (std::abs(k - 1) > 1e-12 || state == LimitState::Ultimate) out += units::formatDecimal(std::round(k * 1000) / 1000) + " ";
        out += symbol;
    }
    if (!arrangement.empty()) out += " (Q em " + arrangement + ")";
    return out.empty() ? "sem cargas" : out;
}

Strain Combination::strain(const StrainOptions& o) const {
    const double heat = temperature * (temperature < 0 ? o.fall : o.rise) * o.expansion;
    return {heat - shrinkage * o.shrinkage, heat};
}

std::array<bool, kActions> actionsIn(const StructuralModel& m) {
    std::array<bool, kActions> out{};
    for (const auto& [id, load] : m.loads())
        if (load.value != 0 || load.endValue() != 0) out[at(load.action)] = true;
    return out;
}

std::vector<int> needAlternation(const StructuralModel& m, bool selfWeight) {
    std::vector<int> out;
    for (const auto& [id, slab] : m.slabs())
        if (slab.live > 5000 * (1 + 1e-9) || slab.live > 0.5 * slabs::totalLoad(m, slab, selfWeight) * (1 + 1e-9))
            out.push_back(id);
    return out;
}

// Vãos pelos eixos dos pilares e apoios. Em cada direção: xadrez entre vãos e
// pisos (máximo momento no vão) e dois vãos vizinhos carregados, um não (máximo
// sobre o apoio).
std::vector<Pattern> patternsFor(const StructuralModel& original, const Expanded& expanded) {
    const StructuralModel& m = expanded.model;
    std::set<long> lines[2], floors;
    const auto key = [](double v) { return std::lround(v * 1000); };  // milímetros
    const auto addNode = [&](model::NodeId node) {
        const auto p = m.point3d(node);
        lines[0].insert(key(p.x)), lines[1].insert(key(p.y));
    };
    for (const auto& [node, support] : m.supports()) addNode(node);
    for (const auto& [id, e] : m.elements()) {
        if (m.vertical(id)) addNode(e.start);
        else if (m.level(id)) floors.insert(key(m.point3d(e.start).z));
    }
    const auto place = [&](const std::set<long>& at, double v) {
        return static_cast<int>(std::distance(at.begin(), at.lower_bound(key(v))));
    };
    struct Item {
        int load = 0, floor = 0;
        std::array<int, 2> bay{-1, -1};  // −1: sempre carregada nesta direção
    };
    std::vector<Item> items;
    for (const auto& [id, load] : m.loads()) {
        if (load.action != Action::Live || load.node || load.segments.empty()) continue;
        Item item{id, 0, {-1, -1}};
        if (const auto slab = expanded.slabOf.find(id); slab != expanded.slabOf.end()) {
            const auto shape = slabs::region(original, original.slabs().at(slab->second));
            if (!shape) continue;
            const auto r = std::optional(shape->box());
            item.floor = place(floors, r->z);
            item.bay = {place(lines[0], (r->x0 + r->x1) / 2), place(lines[1], (r->y0 + r->y1) / 2)};
        } else {
            const auto& s = load.segments[load.segments.size() / 2];
            if (!m.level(s.element)) continue;
            const auto& e = m.elements().at(s.element);
            const auto p = m.point3d(e.start), q = m.point3d(e.end), at = m.pointOn3d(s.element, (s.a + s.b) / 2);
            item.floor = place(floors, p.z);
            if (std::abs(p.y - q.y) < 1e-6) item.bay[0] = place(lines[0], at.x);
            else if (std::abs(p.x - q.x) < 1e-6) item.bay[1] = place(lines[1], at.y);
        }
        items.push_back(item);
    }
    std::vector<Pattern> out;
    const auto keep = [&](Pattern p) {
        const bool repeated = std::any_of(out.begin(), out.end(), [&](const auto& o) { return o.unloaded == p.unloaded; });
        if (!p.unloaded.empty() && p.unloaded.size() < items.size() && !repeated) out.push_back(std::move(p));
    };
    for (int axis = 0; axis < 2; ++axis) {
        const auto a = static_cast<std::size_t>(axis);
        for (int parity = 0; parity < 2; ++parity) {
            Pattern p{std::string("vãos alternados em ") + "XY"[axis] + ", " + "AB"[parity], {}};
            for (const auto& item : items)
                if (item.bay[a] >= 0 && (item.bay[a] + item.floor + parity) % 2) p.unloaded.insert(item.load);
            keep(std::move(p));
        }
        if (lines[a].size() < 4) continue;  // com dois vãos, os vizinhos são todos
        for (int shift = 0; shift < 3; ++shift) {
            Pattern p{std::string("vãos vizinhos em ") + "XY"[axis] + ", " + "ABC"[shift], {}};
            for (const auto& item : items)
                if (item.bay[a] >= 0 && (item.bay[a] + shift) % 3 == 0) p.unloaded.insert(item.load);
            keep(std::move(p));
        }
    }
    return out;
}

std::vector<Combination> combinationsFor(const std::array<bool, kActions>& present, const CombinationOptions& o,
                                         const std::vector<Pattern>& patterns, const StrainOptions& strain) {
    std::vector<Combination> out;
    std::map<LimitState, int> numbers;
    const bool live = present[at(Action::Live)];
    const auto add = [&](LimitState state, double g, double q, Action wind = Action::Permanent, double w = 0) {
        Combination c;
        c.state = state;
        if (present[at(Action::Permanent)]) c.factors[at(Action::Permanent)] = g;
        if (live) c.factors[at(Action::Live)] = q;
        if (model::isWind(wind)) c.factors[at(wind)] = w;
        const auto nothing = std::all_of(c.factors.begin(), c.factors.end(), [](double k) { return k == 0; });
        const bool repeated = std::any_of(out.begin(), out.end(), [&](const Combination& other) {
            return other.state == state && other.factors == c.factors;
        });
        if (nothing || repeated) return;
        c.number = ++numbers[state];
        out.push_back(c);
    };
    std::vector<Action> winds;
    for (Action w : kWinds)
        if (present[at(w)]) winds.push_back(w);
    const bool variable = live || !winds.empty();

    // Últimas normais. Permanente favorável só faz sentido contra uma variável.
    add(LimitState::Ultimate, o.gammaG, 0);
    std::vector<double> permanents{o.gammaG};
    if (variable && o.gammaGFavourable != o.gammaG) permanents.push_back(o.gammaGFavourable);
    if (live)
        for (double g : permanents) add(LimitState::Ultimate, g, o.gammaQ);
    for (Action w : winds)
        for (double g : permanents) {
            if (live) {
                add(LimitState::Ultimate, g, o.gammaQ, w, o.gammaW * o.psi0Wind);
                add(LimitState::Ultimate, g, o.gammaQ * o.psi0, w, o.gammaW);
            }
            add(LimitState::Ultimate, g, 0, w, o.gammaW);
        }
    if (live)
        for (std::size_t i = 0; i < patterns.size(); ++i)
            for (double g : permanents) {
                Combination c;
                if (present[at(Action::Permanent)]) c.factors[at(Action::Permanent)] = g;
                c.factors[at(Action::Live)] = o.gammaQ;
                c.pattern = static_cast<int>(i) + 1;
                c.arrangement = patterns[i].name;
                c.number = ++numbers[LimitState::Ultimate];
                out.push_back(c);
            }
    // De serviço.
    add(LimitState::QuasiPermanent, 1, o.psi2);
    if (live) add(LimitState::Frequent, 1, o.psi1);
    for (Action w : winds) add(LimitState::Frequent, 1, o.psi2, w, o.psi1Wind);
    if (live) add(LimitState::Rare, 1, 1);
    for (Action w : winds) {
        if (live) {
            add(LimitState::Rare, 1, 1, w, o.psi1Wind);
            add(LimitState::Rare, 1, o.psi1, w, 1);
        }
        add(LimitState::Rare, 1, 0, w, 1);
    }
    if (!strain.enabled) return out;
    // Encurtando: a retração ajuda o resfriamento. Alongando: ela é favorável, e o fator dela é zero.
    const bool shorter = strain.shrinkage > 0 || strain.fall > 0, longer = strain.rise > 0;
    const auto repeat = [&](Combination c, double temperature, double shrinkage) {
        if (shorter) {
            c.temperature = strain.fall > 0 ? -temperature : 0, c.shrinkage = strain.shrinkage > 0 ? shrinkage : 0;
            c.number = ++numbers[c.state], out.push_back(c);
        }
        if (longer) {
            c.temperature = temperature, c.shrinkage = 0;
            c.number = ++numbers[c.state], out.push_back(c);
        }
    };
    const std::vector<Combination> plain = out;
    for (const auto& c : plain)
        if (c.state == LimitState::Ultimate) repeat(c, strain.gamma * strain.psi0, strain.gamma);
    const auto service = [&](LimitState state, double q, double temperature) {
        Combination c;
        c.state = state;
        if (present[at(Action::Permanent)]) c.factors[at(Action::Permanent)] = 1;
        if (live) c.factors[at(Action::Live)] = q;
        repeat(c, temperature, 1);
    };
    // A temperatura como ação principal e, se há sobrecarga, como secundária.
    service(LimitState::Frequent, o.psi2, strain.psi1);
    if (live) service(LimitState::Frequent, o.psi1, strain.psi2);
    service(LimitState::Rare, o.psi1, 1);
    if (live) service(LimitState::Rare, 1, strain.psi1);
    return out;
}

std::vector<int> Combined::ultimate() const {
    std::vector<int> out;
    for (std::size_t i = 0; i < list.size(); ++i)
        if (list[i].state == LimitState::Ultimate) out.push_back(static_cast<int>(i));
    return out;
}

std::vector<WindDrift> windDrift(const StructuralModel& original, const Options& options) {
    const Expanded expanded = expand(original, options);
    if (!expanded.errors.empty()) return {};
    Combined out;
    for (const auto& c : combinationsFor(actionsIn(expanded.model), options.combinations, {}, options.strain))
        if (c.state == LimitState::Frequent || c.state == LimitState::QuasiPermanent) out.list.push_back(c);
    const auto shared = sharedSpatial();
    for (const auto& c : out.list) {
        Expanded own = expanded;
        own.model.scaleLoads(c.factors);
        Options o = options;
        if (o.type == AnalysisType::Buckling) o.type = AnalysisType::Linear;
        o.physicalNonlinearity = false;
        SolveScope scope;
        scope.shared = shared, scope.strain = c.strain(options.strain);
        scope.stability = scope.gammaZ = false;
        out.analyses.push_back(solveExpanded(own, o, scope));
        if (!out.analyses.back().results && !out.analyses.back().spatial) return {};
    }
    return driftOf(out, expanded.model);
}

Combined analyzeCombinations(const StructuralModel& original, const Options& options) {
    Combined out;
    const Expanded expanded = expand(original, options);
    if (!expanded.errors.empty()) {
        out.characteristic.errors = expanded.errors;
        return out;
    }
    const auto present = actionsIn(expanded.model);
    if (options.combinations.alternate) out.patterns = patternsFor(original, expanded);
    out.list = combinationsFor(present, options.combinations, out.patterns, options.strain);
    // A rigidez não depende das cargas: é fatorada uma vez para todas.
    const auto shared = sharedSpatial();

    // Estrutura de aço: os comprimentos de flambagem das barras supõem nós travados. A flambagem do conjunto diz se estão.
    constexpr double kLean = 3;
    const bool metallic = std::any_of(original.elements().begin(), original.elements().end(), [&](const auto& item) {
        const auto found = original.materials().find(item.second.material);
        return found != original.materials().end() && model::looksSteel(found->second);
    });

    // Permanente + acidental; se só houver vento, o primeiro sentido.
    out.base.state = LimitState::Characteristic;
    if (present[at(Action::Permanent)] || present[at(Action::Live)]) {
        out.base.factors[at(Action::Permanent)] = present[at(Action::Permanent)];
        out.base.factors[at(Action::Live)] = present[at(Action::Live)];
    } else {
        for (Action w : kWinds)
            if (present[at(w)]) {
                out.base.factors[at(w)] = 1;
                break;
            }
    }
    const auto solve = [&](const Combination& c) {
        Expanded own = expanded;
        own.model.scaleLoads(c.factors);
        if (c.pattern) {
            const auto& unloaded = out.patterns[static_cast<std::size_t>(c.pattern) - 1].unloaded;
            own.model.remove({}, {}, {unloaded.begin(), unloaded.end()});
        }
        Options o = options;
        SolveScope scope;
        scope.shared = shared, scope.strain = c.strain(options.strain);
        if (c.state != LimitState::Characteristic) {
            scope.stability = false;
            if (o.type == AnalysisType::Buckling) o.type = AnalysisType::Linear;
            if (c.state == LimitState::Ultimate) {
                if (metallic) scope.lean = kLean;
                scope.limits = false;
                if (c.imposed()) scope.gammaZ = false;  // o piso que encurta não é efeito de vento
                o.gammaF = 1;  // as cargas já são as de cálculo
            } else {
                scope.gammaZ = false;
                o.physicalNonlinearity = false;  // em serviço, a seção bruta
            }
        }
        return solveExpanded(own, o, scope);
    };
    out.characteristic = solve(out.base);
    if (!out.solved()) return out;

    // As combinações são independentes: uma parte para cada núcleo.
    out.analyses.resize(out.list.size());
    const std::size_t workers =
        std::clamp<std::size_t>(std::thread::hardware_concurrency(), 1, std::max<std::size_t>(out.list.size(), 1));
    std::vector<std::future<void>> jobs;
    for (std::size_t w = 0; w < workers; ++w)
        jobs.push_back(std::async(std::launch::async, [&, w] {
            for (std::size_t i = w; i < out.list.size(); i += workers) out.analyses[i] = solve(out.list[i]);
        }));
    for (auto& job : jobs) job.get();

    for (std::size_t i = 0; i < out.list.size(); ++i) {
        const Analysis& a = out.analyses[i];
        if (a.results || a.spatial) continue;
        out.failures.push_back(out.list[i].name() + " (" + out.list[i].formula() +
                               "): " + (a.errors.empty() ? "sem resultado." : a.errors.front()));
    }
    out.envelope = envelopeOf(out);
    if (auto& r = out.characteristic.spatial)
        mergeWarnings(original, out, *r,
                      [](const Analysis& a) { return a.spatial ? &*a.spatial : nullptr; });
    else if (auto& flat = out.characteristic.results)
        mergeWarnings(original, out, *flat,
                      [](const Analysis& a) { return a.results ? &*a.results : nullptr; });
    out.drift = driftOf(out, expanded.model);
    // O piso que quer encurtar e os pilares não deixam: a laje fica tracionada.
    if (auto& r = out.characteristic.spatial) {
        // Só o encurtamento, sem carga nenhuma: as outras forças no plano do piso não são dele.
        std::vector<FloorPull> all;  // do maior ao menor
        const auto shorter = std::find_if(out.list.begin(), out.list.end(), [](const Combination& c) { return c.state == LimitState::Ultimate && (c.shrinkage > 0 || c.temperature < 0); });
        if (shorter != out.list.end()) {
            Expanded bare = expanded;
            bare.model.scaleLoads({});
            Options o = options;
            o.type = AnalysisType::Linear;
            SolveScope scope;
            scope.stability = scope.limits = scope.gammaZ = false;
            scope.shared = shared, scope.strain = shorter->strain(options.strain);
            if (const auto only = solveExpanded(bare, o, scope).spatial)
                for (const auto& pull : only->pulls)
                    if (pull.force > 1e3) all.push_back(pull);
        }
        std::stable_sort(all.begin(), all.end(), [](const FloorPull& a, const FloorPull& b) { return a.force > b.force; });
        r->pulls = all;
        if (!all.empty()) {
            const FloorPull& worst = all.front();
            const double steel = worst.force / (500e6 / 1.15);
            r->notes.push_back("Retração e queda de temperatura: os pilares seguram o piso da cota " + units::formatDecimal(std::round(worst.z * 100) / 100) +
                               " m e o deixam tracionado em " + "XY"[worst.axis] + " com até " + units::formatDecimal(std::round(worst.force / 1e3)) +
                               " kN de cálculo. São " +
                               units::formatDecimal(std::round(steel * 1e5) / 10) + " cm² de aço corrido nessa direção, na largura do piso. As lajes trazem barras corridas para isso onde a tração passa de 5% do que o concreto delas resiste; as vigas não contam com ela.");
        }
    }
    if (!options.combinations.alternate)
        if (const auto floors = needAlternation(original, options.selfWeight); !floors.empty()) {
            std::string names;
            for (int id : floors) names += (names.empty() ? "L" : ", L") + std::to_string(id);
            const std::string note = "Sobrecarga acima de 5 kN/m² ou de metade da carga total em " + names +
                                     ": a NBR 6118 (14.6.6.3) pede a alternância de sobrecarga. Ligue em Analisar > "
                                     "Ações e combinações.";
            if (out.characteristic.spatial) out.characteristic.spatial->notes.push_back(note);
            if (out.characteristic.results) out.characteristic.results->notes.push_back(note);
        }
    return out;
}
}
