#include "core/foundations/Strip.h"

#include "core/concrete/Formulas.h"
#include "core/foundations/Elastic.h"
#include "core/foundations/Parts.h"
#include "core/solver/Solver.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>

namespace viga::foundations {
namespace {
using namespace parts;
using model::Footing;
using model::StructuralModel;

const Case& caseOf(const Loads& loads, std::size_t pillar, bool ultimate, std::size_t i) {
    if (!pillar) return ultimate ? loads.ultimate[i] : loads.soil[i];
    return ultimate ? loads.others[pillar - 1].ultimate[i] : loads.others[pillar - 1].soil[i];
}

// Cargas ao longo da viga (t a partir do nó) e o momento transversal total, com o braço da altura.
struct State {
    elastic::LoadCase load;
    double n = 0, fx = 0, fy = 0, across = 0;
};
State stateOf(const Loads& loads, const Layout& plan, bool ultimate, std::size_t i, double weight) {
    State out;
    out.load.weight = weight;
    for (std::size_t q = 0; q < plan.pillars.size(); ++q) {
        const auto& r = caseOf(loads, q, ultimate, i).reaction;
        const double mx = r[4] - plan.height * r[0], my = r[3] - plan.height * r[1];
        out.load.forces.push_back({r[2], plan.alongX ? mx : my, 0});
        out.across += plan.alongX ? my : mx;
        out.n += r[2], out.fx += r[0], out.fy += r[1];
    }
    return out;
}

// Tensão numa seção transversal: média p e excentricidade e, na largura b.
struct Slice {
    double peak = 0, low = 0, share = 1;
    double inner = 0, slope = 0, edge = 0;  // tensão = inner + slope·y, onde positiva, até y = edge
};
Slice sliceOf(double p, double e, double b) {
    Slice out;
    if (!(p > 0)) {
        out.share = 0;
        return out;
    }
    e = std::abs(e);
    if (e <= b / 6) {
        out.peak = p * (1 + 6 * e / b), out.low = p * (1 - 6 * e / b);
        out.inner = p, out.slope = 12 * p * e / (b * b);
    } else {
        const double pressed = std::max(3 * (b / 2 - e), 1e-3);
        out.share = pressed / b, out.peak = 2 * p * b / pressed;
        out.slope = out.peak / pressed, out.inner = out.peak - out.slope * b / 2;
    }
    out.edge = b / 2;
    return out;
}
double flapMoment(const Slice& s, double from) {
    // ∫ (inner + slope·y)(y − from) dy, da seção à borda mais comprimida.
    const double l = s.edge - from, zero = s.slope > 0 ? -s.inner / s.slope : -1e300;
    if (!(l > 0)) return 0;
    if (zero > from) {  // a parte descolada não empurra
        const double pressed = s.edge - zero;
        return s.slope * pressed * pressed * (pressed / 3 + (zero - from) / 2);
    }
    return (s.inner + s.slope * from) * l * l / 2 + s.slope * l * l * l / 3;
}

struct Basis {
    std::vector<double> ts;
    std::vector<elastic::Column> columns;
    double ei = 0, line = 0, width = 0, length = 0;
};
Basis basisOf(const StructuralModel& m, const Footing& f, const Layout& plan, double subgrade) {
    Basis out;
    const auto& material = m.materials().at(f.material);
    out.width = plan.alongX ? f.b : f.a, out.length = plan.alongX ? f.a : f.b;
    std::vector<double> marks;
    for (const auto& q : plan.pillars) {
        const double t = plan.alongX ? q.x : q.y;
        out.columns.push_back({t, 0, plan.alongX ? q.ap : q.bp, 0}), marks.push_back(t);
    }
    out.ts = elastic::grid(plan.from, plan.to, marks, std::clamp(out.length / 150, 0.05, 0.25));
    // T invertido com a mesa colaborante (NBR 6118, 14.6.2.2): 10% da distância entre momentos nulos
    // para cada lado, com 0,6 do vão médio entre pilares.
    std::sort(marks.begin(), marks.end());
    const double span = (marks.back() - marks.front()) / static_cast<double>(marks.size() - 1);
    const double flange = std::min(out.width, f.beamWidth + 2 * 0.1 * 0.6 * span);
    const double web = std::max(0.0, f.beamHeight - f.h);
    const double a1 = flange * f.h, a2 = f.beamWidth * web, y1 = f.h / 2, y2 = f.h + web / 2, y = (a1 * y1 + a2 * y2) / (a1 + a2);
    const double inertia = flange * std::pow(f.h, 3) / 12 + a1 * (y - y1) * (y - y1) + f.beamWidth * std::pow(web, 3) / 12 + a2 * (y - y2) * (y - y2);
    out.ei = (material.e > 0 ? material.e : 25e9) * inertia;
    out.line = subgrade * out.width;
    return out;
}

// A viga, com a reação do solo de cada caso. As forças se equilibram: dois apoios bastam para
// calcular os esforços, e as forças dos outros pilares entram como cargas.
std::optional<concrete::Design> designRib(const Footing& f, const Layout& plan, const Basis& basis, const concrete::Params& p,
                                          const std::vector<State>& states, const std::vector<std::vector<double>>& lines,
                                          const std::vector<std::string>& names) {
    StructuralModel beam;
    model::Material concrete{0, "C", 25e9, "GPa", 2e6, p.fck, 0, 0.2};
    model::Section section{0, "Viga", 0, 0, "cm2", "cm4", "rectangle", {f.beamWidth, f.beamHeight}, "cm"};
    if (beam.putMaterial(concrete) || beam.putSection(section)) return std::nullopt;
    std::vector<std::size_t> order(plan.pillars.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](auto a, auto b) { return basis.columns[a].x < basis.columns[b].x; });
    std::vector<int> bars, node(order.size(), 0);
    int last = 0;
    const auto add = [&](double t) {
        int made = 0;
        if (beam.addNodeAt(t - plan.from, 0, false, &made)) return 0;
        if (last) {
            int bar = 0;
            if (beam.addElement(last, made, &bar)) return 0;
            bars.push_back(bar);
        }
        return last = made;
    };
    if (basis.columns[order.front()].x - plan.from > 0.02 && !add(plan.from)) return std::nullopt;
    for (std::size_t q : order)
        if (node[q] = add(basis.columns[q].x); !node[q]) return std::nullopt;
    if (plan.to - basis.columns[order.back()].x > 0.02 && !add(plan.to)) return std::nullopt;
    if (beam.assign(bars, 1, 1)) return std::nullopt;
    const std::size_t left = order.front(), right = order.back();
    auto held = beam;
    if (held.setSupport(node[left], model::Support{true, true, false}) || held.setSupport(node[right], model::Support{false, true, false}))
        return std::nullopt;
    for (std::size_t q : order)
        if (beam.setSupport(node[q], model::Support{q == left, true, false})) return std::nullopt;
    std::deque<solver::Results> results;
    std::vector<concrete::LoadCase<solver::Results>> cases;
    const auto& ts = basis.ts;
    const std::size_t step = std::max<std::size_t>(1, (ts.size() - 1) / 60);
    for (std::size_t k = 0; k < states.size(); ++k) {
        auto loaded = held;
        for (std::size_t i = 0; i + 1 < ts.size(); i += step) {
            const std::size_t j = std::min(i + step, ts.size() - 1);
            // Trapézio com a mesma força do trecho.
            double force = 0;
            for (std::size_t s = i; s < j; ++s) force += (lines[k][s] + lines[k][s + 1]) / 2 * (ts[s + 1] - ts[s]);
            const double length = ts[j] - ts[i], mean = force / length, tilt = (lines[k][j] - lines[k][i]) / 2;
            if (std::abs(mean) + std::abs(tilt) < 1) continue;
            model::Load load;
            load.type = model::LoadType::Distributed, load.value = mean - tilt, load.valueEnd = mean + tilt;
            if (loaded.addLoad(load, model::Point{ts[i] - plan.from, 0}, model::Point{ts[j] - plan.from, 0})) return std::nullopt;
        }
        for (std::size_t q = 0; q < order.size(); ++q) {
            const auto& force = states[k].load.forces[q];
            for (const auto& [type, value] : {std::pair{model::LoadType::PointForce, q == left || q == right ? 0 : -force.n},
                                              std::pair{model::LoadType::PointMoment, -force.mx}}) {
                model::Load load;
                load.type = type, load.value = value;
                if (std::abs(value) > 1 && loaded.addLoadOnNode(load, node[q])) return std::nullopt;
            }
        }
        auto analysis = solver::analyze(loaded);
        if (!analysis.results) return std::nullopt;
        results.push_back(std::move(*analysis.results));
        cases.push_back({&results.back(), 1, names[k]});
    }
    return concrete::design(beam, cases, concrete::BeamDetail{0, bars, p});
}

FootingDesign design(const StructuralModel& m, const Footing& f, const Loads& loads, bool soilOnly) {
    FootingDesign out;
    out.id = f.id, out.node = f.node, out.kind = f.kind;
    const Layout plan = layoutOf(m, f);
    out.column = plan.column, out.ap = plan.ap, out.bp = plan.bp, out.beamStart = plan.from;
    const auto refuse = [&](std::string why) {
        out.errors.push_back(std::move(why));
        return out;
    };
    if (!plan.error.empty()) return refuse(plan.error);
    const auto material = m.materials().find(f.material);
    if (material == m.materials().end() || material->second.strengthCompression < 20e6 - 1 ||
        material->second.strengthCompression > concrete::kMaxFck + 1)
        return refuse("Escolha um concreto de C20 a C50 para a sapata.");
    const std::size_t count = plan.pillars.size();
    bool ready = loads.others.size() + 1 == count && !loads.soil.empty() && !loads.ultimate.empty();
    for (const auto& other : loads.others) ready = ready && other.soil.size() == loads.soil.size() && other.ultimate.size() == loads.ultimate.size();
    if (!ready) return refuse("Sem resultados: calcule a estrutura (F5).");
    const double length = plan.alongX ? f.a : f.b, across = plan.alongX ? f.b : f.a;
    if (f.beamHeight < f.h - 1e-9) return refuse("A altura da viga precisa ser pelo menos a da sapata.");
    if (across < f.beamWidth - 1e-9) return refuse("A sapata é mais estreita que a viga.");
    if (f.depth < f.beamHeight - 1e-9)
        return refuse("A profundidade da base (" + cm(f.depth) + ") é menor que a altura da viga (" + cm(f.beamHeight) + ").");
    concrete::Params p;
    p.fck = out.fck = material->second.strengthCompression;
    p.cover = f.cover, p.gammaF = 1, p.crackLimit = 0;
    const double unit = material->second.unitWeight > 0 ? material->second.unitWeight : 25e3;
    out.volume = plan.volume, out.self = plan.volume * unit;
    out.backfill = ((plan.area - f.beamWidth * length) * (f.depth - f.h) + f.beamWidth * length * (f.depth - f.beamHeight)) * f.soilWeight;
    out.guessed = !(f.subgrade > 0);
    out.subgrade = out.guessed ? estimatedSubgrade(f.soil) : f.subgrade;

    if (across < 0.60 - 1e-9) out.failures.push_back("Lado menor que 60 cm, o mínimo da NBR 6122.");
    double wide = 0;
    for (const auto& q : plan.pillars) {
        const double t = plan.alongX ? q.x : q.y, half = (plan.alongX ? q.ap : q.bp) / 2;
        wide = std::max(wide, plan.alongX ? q.bp : q.ap);
        if (t - half < plan.from - 1e-6 || t + half > plan.to + 1e-6)
            out.failures.push_back("A sapata não cobre o pilar " + m.elementName(q.column) + ": aumente o comprimento ou acerte o centro.");
    }
    if (!out.failures.empty()) return out;
    if (f.beamWidth < wide - 1e-9)
        out.failures.push_back("A viga é mais estreita que o pilar (" + cm(wide) + "): os arranques não cabem.");
    out.rigidity = (across - f.beamWidth) / 3;
    if (f.h < out.rigidity - 1e-6)
        out.failures.push_back("Aba flexível: para ser rígida, a altura precisa de " + cm(out.rigidity) + " (NBR 6118, 22.6.1).");

    // Solo: a tensão acompanha o recalque ao longo da viga; de lado a lado, varia em linha reta.
    const Basis basis = basisOf(m, f, plan, out.subgrade);
    const double own = (out.self + out.backfill) / length, weight = own + f.added;
    out.sunk.assign(count, 0);
    for (double t : basis.ts) out.profile.push_back({t, 0, 0});
    std::vector<std::size_t> under;
    for (const auto& c : basis.columns) {
        std::size_t k = 0;
        for (std::size_t i = 1; i < basis.ts.size(); ++i)
            if (std::abs(basis.ts[i] - c.x) < std::abs(basis.ts[k] - c.x)) k = i;
        under.push_back(k);
    }
    const auto half = [&](std::size_t i) {
        return ((i ? basis.ts[i] - basis.ts[i - 1] : 0) + (i + 1 < basis.ts.size() ? basis.ts[i + 1] - basis.ts[i] : 0)) / 2;
    };
    double least = 1e300;
    bool tipped = false;
    for (std::size_t i = 0; i < loads.soil.size(); ++i) {
        const State s = stateOf(loads, plan, false, i, weight);
        const double total = s.n + weight * length;
        out.sliders.push_back({total, s.fx, s.fy});
        const auto field = elastic::solveBeam(basis.ts, basis.ei, basis.line, basis.columns, s.load);
        if (!field || std::abs(s.across) >= total * across / 2) {
            if (!tipped) out.failures.push_back("A sapata tomba ou é arrancada em \"" + loads.soil[i].name + "\".");
            tipped = true;
            continue;
        }
        const double more = std::max(0.0, 0.05 * std::max(s.n, 0.0) / length - own) / across;
        double peak = 0, low = 1e300, pressed = 0;
        for (std::size_t k = 0; k < basis.ts.size(); ++k) {
            const double mean = out.subgrade * std::max(field->w[k], 0.0);
            const Slice slice = sliceOf(mean, mean > 0 ? s.across / length / (mean * across) : 0, across);
            peak = std::max(peak, slice.peak + more), low = std::min(low, slice.low + (slice.low > 0 ? more : 0));
            pressed += slice.share * half(k);
            out.profile[k][1] = std::max(out.profile[k][1], slice.peak + more);
            out.profile[k][2] = std::max(out.profile[k][2], field->w[k] - weight / basis.line);
        }
        if (peak > out.peak * (1 + 1e-9)) {
            out.peak = peak, out.lowest = low, out.soilCase = loads.soil[i].name, out.n = total + more * length * across;
            double along = 0;
            for (std::size_t q = 0; q < count; ++q) along += s.load.forces[q].mx + s.load.forces[q].n * (basis.columns[q].x - (plan.from + plan.to) / 2);
            out.ex = (plan.alongX ? along : s.across) / out.n, out.ey = (plan.alongX ? s.across : along) / out.n;
        }
        out.share = std::min(out.share, pressed / length);
        const double horizontal = std::hypot(s.fx, s.fy);
        if (f.friction > 0 && horizontal > 1) least = std::min(least, f.friction * total / horizontal);
        std::vector<double> down;
        for (std::size_t q = 0; q < count; ++q) {
            down.push_back(field->w[under[q]] - weight / basis.line);
            out.sunk[q] = std::max(out.sunk[q], down[q]);
            if (down[q] > out.settlement) out.settlement = down[q], out.settlementCase = loads.soil[i].name;
        }
        for (std::size_t q = 0; q < count; ++q)
            for (std::size_t r = q + 1; r < count; ++r) {
                const double apart = std::abs(basis.columns[q].x - basis.columns[r].x), step = std::abs(down[q] - down[r]);
                if (apart > 0.1 && (!(out.apart > 0) || step / apart > out.difference / out.apart))
                    out.difference = step, out.apart = apart, out.pair = {plan.pillars[q].column, plan.pillars[r].column};
            }
    }
    if (least < 1e299) out.sliding = least;
    if (out.peak > f.soil * (1 + 1e-6))
        out.failures.push_back("Tensão no solo de " + fixed(out.peak / 1000, 0) + " kPa, acima da admissível (" + fixed(f.soil / 1000, 0) + " kPa).");
    if (out.share < 2.0 / 3 - 1e-6 && !tipped)
        out.failures.push_back("Só " + fixed(out.share * 100, 0) + "% da base fica comprimida; a NBR 6122 pede 2/3 com as cargas de serviço.");
    if (out.sliding > 0 && out.sliding < 1.5 - 1e-6) {
        out.slidingFailure = "Segurança ao deslizamento de " + fixed(out.sliding, 2) +
                             ", menor que 1,5: ligue as fundações por vigas baldrame, aprofunde a base ou reveja o atrito.";
        out.failures.push_back(out.slidingFailure);
    }
    if (soilOnly) return out;

    // Concreto: aba em balanço a partir da viga e a viga toda, com as cargas de cálculo.
    const std::size_t main = plan.alongX ? 1 : 0, other = 1 - main;
    const double guess = f.phi > 0 ? f.phi : 0.0125;
    out.steel[main].d = f.h - f.cover - guess / 2, out.steel[other].d = out.steel[main].d - guess;
    if (!(out.steel[other].d > 0.05)) return refuse("Altura pequena demais para o cobrimento.");
    out.steel[main].arm = across / 2 - 0.35 * f.beamWidth;
    out.tauLimit = 0.27 * (1 - out.fck / 250e6) * concrete::fcd(p);
    const double deep = f.beamHeight - f.cover - 0.02;
    std::vector<State> states;
    std::vector<std::vector<double>> lines;
    std::vector<std::string> names;
    bool lifted = false;
    double lean = 0;
    for (std::size_t i = 0; i < loads.ultimate.size(); ++i) {
        const std::string& name = loads.ultimate[i].name;
        const double heavier = own + 1.4 * f.added;
        const State s = stateOf(loads, plan, true, i, heavier);
        const double total = s.n + heavier * length;
        const auto field = elastic::solveBeam(basis.ts, basis.ei, basis.line, basis.columns, s.load);
        if (!field || std::abs(s.across) >= total * across / 2) {
            if (!lifted && !tipped) out.failures.push_back("Com as cargas de cálculo de \"" + name + "\", a sapata tomba ou é arrancada.");
            lifted = true;
            continue;
        }
        double pressed = 0;
        std::vector<double> line;
        for (std::size_t k = 0; k < basis.ts.size(); ++k) {
            const double mean = out.subgrade * std::max(field->w[k], 0.0);
            pressed += sliceOf(mean, mean > 0 ? s.across / length / (mean * across) : 0, across).share * half(k);
            // O peso da sapata e do aterro desce direto para o solo: fora da viga e da aba.
            const double net = std::max(0.0, mean - own / across);
            const double md = flapMoment(sliceOf(net, net > 0 ? s.across / length / (net * across) : 0, across), 0.35 * f.beamWidth) * length;
            if (md > out.steel[main].md) out.steel[main].md = md, out.steel[main].worst = name;
            line.push_back((mean - heavier / across) * across);
        }
        lean = std::max(lean, std::abs(s.across) / total / across);
        out.shareUltimate = std::min(out.shareUltimate, pressed / length);
        for (std::size_t q = 0; q < count; ++q) {
            const auto& pillar = plan.pillars[q];
            const auto& c = caseOf(loads, q, true, i);
            const double ap = pillar.ap, bp = pillar.bp;
            const double axial = std::max(c.reaction[2], 0.0) / (2 * (ap + bp) * deep);
            const double tau = axial + slabs::momentShare(ap, bp) * std::abs(c.reaction[4]) / ((ap * ap / 2 + ap * bp) * deep) +
                               slabs::momentShare(bp, ap) * std::abs(c.reaction[3]) / ((bp * bp / 2 + ap * bp) * deep);
            if (tau > out.tau) out.tau = tau, out.tauAxial = axial, out.tauCase = name;
        }
        states.push_back(s), lines.push_back(std::move(line)), names.push_back(name);
    }
    if (out.shareUltimate < 0.5 - 1e-6 && !lifted)
        out.failures.push_back("Com as cargas de cálculo, só " + fixed(out.shareUltimate * 100, 0) + "% da base fica comprimida; a NBR 6122 pede metade.");
    if (out.tau > out.tauLimit * (1 + 1e-6))
        out.failures.push_back("Compressão diagonal junto ao pilar: " + fixed(out.tau / 1e6, 2) + " MPa, acima de " + fixed(out.tauLimit / 1e6, 2) +
                               " MPa. Aumente a altura da viga.");
    bool waiting = false;
    out.anchorage = startersNeed(m, plan, loads, p, &out.starter, &waiting), out.reach = deep;
    if (waiting) out.notes.push_back("Há pilar ainda não detalhado: a altura foi conferida para arranques de 12,5 mm.");
    if (deep < out.anchorage - 1e-6)
        out.failures.push_back("Altura insuficiente para ancorar os arranques de " + fixed(out.starter * 1000, 1) + " mm: a altura útil precisa de " +
                               cm(out.anchorage) + ".");

    auto& bent = out.steel[main];
    bent.minimum = concrete::minimumRatio(out.fck) * length * f.h;
    bent.required = std::max(bent.md / (0.85 * bent.d * concrete::fyd(p)), bent.minimum);
    chooseBars(bent, f.phi, across, length, f.cover, f.h);
    // Na direção da viga, armadura de distribuição: um quinto da principal, por metro.
    auto& spread = out.steel[other];
    spread.required = spread.minimum = std::max(0.2 * bent.required / length, 0.9e-4) * across;
    chooseBars(spread, f.phi, length, across, f.cover, f.h);
    for (std::size_t k : {main, other}) {
        if (!out.steel[k].bars)
            out.failures.push_back(std::string("A armadura paralela a ") + (k ? "Y" : "X") +
                                   " não cabe com espaçamento de 10 a 20 cm: mude a bitola ou aumente a altura.");
        out.steelMass += out.steel[k].mass;
    }
    out.beamParams = p;
    if (!states.empty()) {
        out.beam = designRib(f, plan, basis, p, states, lines, names);
        if (!out.beam) {
            out.failures.push_back("Viga de rigidez: não foi possível calcular.");
        } else {
            for (const auto& list : {out.beam->errors, out.beam->failures})
                for (const auto& text : list) out.failures.push_back("Viga de rigidez: " + text);
            out.steelMass += out.beam->steelMass + out.beam->stirrupMass + out.beam->lapMass;
        }
    }
    std::string near;
    for (int id : overlapping(m, f)) near += (near.empty() ? "" : ", ") + nameOf(m.footings().at(id));
    if (!near.empty()) out.failures.push_back("Sobrepõe " + near + ": exclua essas fundações ou mude as medidas.");
    if (out.guessed)
        out.notes.push_back("Coeficiente de reação não informado: usado o estimado, " + fixed(out.subgrade / 1000, 0) +
                            " kN/m³ (120 × tensão admissível). Os momentos e os recalques dependem dele: peça o valor ao geotécnico.");
    if (out.share < 1 - 1e-6 && out.share >= 2.0 / 3 - 1e-6)
        out.notes.push_back("Parte da base descola em alguma combinação; ali o solo não puxa.");
    if (lean > 0.03)
        out.notes.push_back("Há momento dos pilares na direção transversal (excentricidade de " + fixed(lean * across * 100, 0) +
                            " cm). Ele entra na tensão do solo e na aba; a torção que ele causa na viga não é calculada.");
    out.notes.push_back("O recalque da sapata só volta para os esforços do prédio com \"Prédio e fundação juntos\" ligado em Considerações.");
    return out;
}

bool ribFails(const FootingDesign& d) { return d.tau > d.tauLimit || !d.beam || !d.beam->ok(); }
}

std::vector<double> stripFlexibility(const StructuralModel& m, const Footing& f, const Layout& plan) {
    if (plan.pillars.size() < 2) return {};
    const Basis basis = basisOf(m, f, plan, f.subgrade > 0 ? f.subgrade : estimatedSubgrade(f.soil));
    const auto along = elastic::beamFlexibility(basis.ts, basis.ei, basis.line, basis.columns);
    // Torção de Saint-Venant do T: a viga inteira e as abas, cada retângulo com a sua.
    const auto& material = m.materials().at(f.material);
    const auto twist = [](double a, double b) {
        const double l = std::max(a, b), s = std::min(a, b);
        return l * s * s * s * (1.0 / 3 - 0.21 * s / l * (1 - std::pow(s / l, 4) / 12));
    };
    const double shear = (material.e > 0 ? material.e : 25e9) / 2 / (1 + (material.poisson > 0 ? material.poisson : 0.2));
    const double wing = (basis.width - f.beamWidth) / 2;
    const double gj = shear * (twist(f.beamWidth, f.beamHeight) + (wing > 0.01 ? 2 * twist(wing, f.h) : 0));
    const auto across = elastic::twistFlexibility(basis.ts, gj, basis.line * basis.width * basis.width / 12, basis.columns);
    const std::size_t n = plan.pillars.size();
    if (along.size() != 4 * n * n || across.size() != n * n) return {};
    std::vector<double> out(9 * n * n, 0);
    const std::size_t tilt = plan.alongX ? 1 : 2, roll = plan.alongX ? 2 : 1;  // linha da inclinação ao longo e de lado
    for (std::size_t r = 0; r < n; ++r)
        for (std::size_t c = 0; c < n; ++c) {
            const auto put = [&](std::size_t row, std::size_t column, double v) { out[(3 * r + row) * 3 * n + 3 * c + column] = v; };
            put(0, 0, along[2 * r * 2 * n + 2 * c]), put(0, tilt, along[2 * r * 2 * n + 2 * c + 1]);
            put(tilt, 0, along[(2 * r + 1) * 2 * n + 2 * c]), put(tilt, tilt, along[(2 * r + 1) * 2 * n + 2 * c + 1]);
            put(roll, roll, across[r * n + c]);
        }
    return out;
}

FootingDesign designStrip(const StructuralModel& m, const Footing& f, const Loads& loads) { return design(m, f, loads, false); }

std::optional<Footing> sizeStrip(const StructuralModel& m, Footing f, const Loads& loads, std::string* error) {
    const auto fail = [&](const std::string& why) -> std::optional<Footing> {
        if (error) *error = why;
        return std::nullopt;
    };
    const Layout plan = layoutOf(m, f);
    if (!plan.error.empty()) return fail(plan.error);
    const auto material = m.materials().find(f.material);
    if (material == m.materials().end()) return fail("Escolha o concreto da sapata.");
    concrete::Params p;
    p.fck = material->second.strengthCompression;
    if (p.fck < 20e6 - 1 || p.fck > concrete::kMaxFck + 1) return fail("Escolha um concreto de C20 a C50 para a sapata.");
    if (!(f.soil > 0)) return fail("Informe a tensão admissível do solo.");
    if (loads.soil.empty() || loads.others.size() + 1 != plan.pillars.size()) return fail("Sem resultados: calcule a estrutura (F5).");
    double wide = 0, first = 1e300, last = -1e300;
    std::vector<double> at;
    for (const auto& q : plan.pillars) {
        const double t = plan.alongX ? q.x : q.y, half = (plan.alongX ? q.ap : q.bp) / 2;
        wide = std::max(wide, plan.alongX ? q.bp : q.ap);
        first = std::min(first, t - half), last = std::max(last, t + half), at.push_back(t);
    }
    std::sort(at.begin(), at.end());
    double span = 0;
    for (std::size_t i = 1; i < at.size(); ++i) span = std::max(span, at[i] - at[i - 1]);
    f.beamWidth = std::max(0.20, upTo(wide + 0.05));
    const double low = std::max({0.40, upTo(startersNeed(m, plan, loads, p, nullptr, nullptr) + f.cover + 0.02), upTo(span / 12)});
    const double depth = f.depth;
    auto& along = plan.alongX ? f.a : f.b;
    auto& across = plan.alongX ? f.b : f.a;
    auto& centre = plan.alongX ? f.shift : f.shiftY;
    (plan.alongX ? f.shiftY : f.shift) = 0;
    const auto rests = [&] {
        f.h = std::max(0.30, upTo((across - f.beamWidth) / 3));
        f.beamHeight = std::max(f.beamHeight, f.h), f.depth = std::max(depth, f.beamHeight);
        const auto d = design(m, f, loads, true);
        return d.errors.empty() && d.peak > 0 && d.peak <= f.soil && d.share >= 2.0 / 3;
    };
    // Resultante do caso mais carregado: as pontas podem crescer para centrar a base nela.
    double heaviest = 0, middle = (first + last) / 2;
    f.beamHeight = low;
    for (std::size_t i = 0; i < loads.soil.size(); ++i) {
        const State s = stateOf(loads, layoutOf(m, f), false, i, 0);
        double sum = 0;
        for (std::size_t q = 0; q < plan.pillars.size(); ++q)
            sum += s.load.forces[q].mx + s.load.forces[q].n * (plan.alongX ? plan.pillars[q].x : plan.pillars[q].y);
        if (s.n > heaviest) heaviest = s.n, middle = sum / s.n;
    }
    if (!(heaviest > 0)) return fail("Os pilares não comprimem a fundação.");
    std::optional<Footing> best;
    double cheapest = std::numeric_limits<double>::max();
    const double from = first - f.gap, to = last + f.gap, longest = f.atLimit ? 0 : std::max(0.4 * span, 1.0);
    const double wanting = std::clamp(2 * std::abs(middle - (from + to) / 2), 0.0, longest);
    for (const double centred : {0.0, 0.5, 1.0}) {
        if (centred > 0 && wanting < 0.10) break;
        const double extra = centred * wanting, begin = middle < (from + to) / 2 ? from - extra : from, end = middle < (from + to) / 2 ? to : to + extra;
        for (double more = 0; more <= longest; more += 0.20) {
            along = std::max(0.60, upTo(end - begin + 2 * more)), centre = std::round((begin + end) / 2 * 1000) / 1000;
            for (across = std::max(0.60, upTo(f.beamWidth)); across <= 8; across += kStep) {
                f.beamHeight = low;
                if (!rests()) continue;
                if (60 * f.a * f.b * f.h >= cheapest) break;
                // Mais altura se a viga ou a diagonal comprimida pedirem, e enquanto ela trocar aço por
                // menos do que custa: um metro cúbico de concreto vale mais ou menos 60 kg de aço.
                bool good = false;
                double last = std::numeric_limits<double>::max();
                for (int more = 0; f.beamHeight <= 2.5 && more < 6; f.beamHeight += kStep) {
                    f.depth = std::max(depth, f.beamHeight);
                    const auto d = design(m, f, loads, false);
                    if (!d.errors.empty()) break;
                    if (ribFails(d)) continue;
                    if (d.peak > f.soil * (1 + 1e-6) || d.share < 2.0 / 3 - 1e-6) break;
                    good = true, ++more;
                    const double cost = 60 * d.volume + d.steelMass;
                    if (cost >= last) break;
                    last = cost;
                    if (cost < cheapest) cheapest = cost, best = f;
                }
                if (!good) continue;
                // A viga mais alta espalha melhor: com ela, talvez caiba uma base mais estreita.
                while (best && across - kStep >= std::max(0.60, f.beamWidth) - 1e-9) {
                    f.beamHeight = best->beamHeight, across -= kStep;
                    f.h = std::max(0.30, upTo((across - f.beamWidth) / 3)), f.depth = std::max(depth, f.beamHeight);
                    const auto d = design(m, f, loads, false);
                    const double cost = 60 * d.volume + d.steelMass;
                    if (!d.errors.empty() || ribFails(d) || d.peak > f.soil * (1 + 1e-6) || d.share < 2.0 / 3 - 1e-6 || cost >= cheapest) break;
                    cheapest = cost, best = f;
                }
                break;
            }
        }
    }
    if (!best) return fail("Nenhuma sapata corrida atende: reveja a tensão admissível, a profundidade ou use um radier.");
    return best;
}
}
