#include "core/combinations/Combinations.h"

#include "core/materials/Material.h"
#include "core/results/Checks.h"
#include "core/solver/Expanded.h"
#include "core/units/Number.h"

#include <algorithm>
#include <cmath>
#include <future>
#include <map>
#include <thread>

namespace viga::solver {
namespace {
using model::Action;
using model::ElementId;
using model::kActions;
using model::StructuralModel;

constexpr Action kWinds[] = {Action::WindXPlus, Action::WindXMinus, Action::WindYPlus, Action::WindYMinus};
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

std::vector<WindDrift> driftOf(const Combined& all) {
    std::vector<WindDrift> out;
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
            const bool alongX = wind == Action::WindXPlus || wind == Action::WindXMinus;
            WindDrift d;
            d.action = wind;
            double below = 0;
            for (std::size_t k = 0; k < moved.size(); ++k) {
                const double u = alongX ? moved[k].x - rest[k].x : moved[k].y - rest[k].y;
                const double h = moved[k].height;
                d.height += h;
                d.top = std::abs(u);
                if (h > 0) {
                    const double step = std::abs(u - below), limit = h / 850;
                    if (d.storeyLimit == 0 || step / limit > d.storey / d.storeyLimit)
                        d.storey = step, d.storeyLimit = limit, d.z = moved[k].z;
                }
                below = u;
            }
            d.topLimit = d.height / 1700;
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
    constexpr const char* names[] = {"G", "Q", "W+X", "W−X", "W+Y", "W−Y"};
    return names[at(a)];
}

const char* actionName(Action a) {
    constexpr const char* names[] = {"Permanente (G)", "Acidental (Q)", "Vento no sentido +X", "Vento no sentido −X",
                                     "Vento no sentido +Y", "Vento no sentido −Y"};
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
    return out.empty() ? "sem cargas" : out;
}

std::array<bool, kActions> actionsIn(const StructuralModel& m) {
    std::array<bool, kActions> out{};
    for (const auto& [id, load] : m.loads())
        if (load.value != 0 || load.endValue() != 0) out[at(load.action)] = true;
    return out;
}

std::vector<Combination> combinationsFor(const std::array<bool, kActions>& present, const CombinationOptions& o) {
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
    return out;
}

std::vector<int> Combined::ultimate() const {
    std::vector<int> out;
    for (std::size_t i = 0; i < list.size(); ++i)
        if (list[i].state == LimitState::Ultimate) out.push_back(static_cast<int>(i));
    return out;
}

Combined analyzeCombinations(const StructuralModel& original, const Options& options) {
    Combined out;
    const Expanded expanded = expand(original, options);
    if (!expanded.errors.empty()) {
        out.characteristic.errors = expanded.errors;
        return out;
    }
    const auto present = actionsIn(expanded.model);
    out.list = combinationsFor(present, options.combinations);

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
        Options o = options;
        SolveScope scope;
        if (c.state != LimitState::Characteristic) {
            scope.stability = false;
            if (o.type == AnalysisType::Buckling) o.type = AnalysisType::Linear;
            if (c.state == LimitState::Ultimate) {
                scope.limits = false;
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
    out.drift = driftOf(out);
    return out;
}
}
