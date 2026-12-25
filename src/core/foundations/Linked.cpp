#include "core/foundations/Linked.h"

#include "core/concrete/Formulas.h"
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
using model::FootingKind;
using model::StructuralModel;

// Cargas dos dois pilares medidas ao longo da viga: t = 0 no pilar do nó, no sentido do outro.
struct State {
    double n1 = 0, n2 = 0;      // normais
    double t1 = 0, t2 = 0;      // onde agem, já com o momento e a força horizontal na base
    double side1 = 0, side2 = 0;  // excentricidade para o lado
};

State stateOf(const Layout& plan, const Case& first, const Case* second) {
    const auto place = [&](const Case& c, double& n, double& along, double& across) {
        const Base q = atBase(c, plan.height, 0);
        n = c.reaction[2];
        along = plan.sign * (plan.alongX ? q.ex : q.ey);
        across = plan.alongX ? q.ey : q.ex;
    };
    State out;
    place(first, out.n1, out.t1, out.side1);
    if (second) place(*second, out.n2, out.t2, out.side2);
    out.t2 += plan.distance;
    return out;
}

// Resultante na base da sapata: normal e posição a partir do centro.
struct Resultant {
    double n = 0, along = 0, across = 0;
    double lift = 0;  // o que a viga de equilíbrio tira do pilar interno
};
// weight: sapata e aterro, no centro; strap: a viga fora da sapata.
Resultant resultantOf(const Footing& f, const Layout& plan, const State& s, double weight, double strap) {
    const double length = plan.alongX ? f.a : f.b, centre = plan.from + length / 2;
    Resultant out;
    if (f.kind == FootingKind::Boundary) {
        // Viga isostática: a sapata recebe a carga no centro, e o pilar interno segura a ponta.
        const double arm = plan.distance - centre, end = plan.from + length;
        const double soil = (s.n1 * (plan.distance - s.t1) + strap * std::max(0.0, plan.distance - (end + plan.to) / 2)) / arm;
        out.lift = s.n1 * (plan.distance - s.t1) / arm - s.n1;
        out.n = soil + weight;
        out.across = out.n > 0 ? s.n1 * s.side1 / out.n : 0;
        return out;
    }
    out.n = s.n1 + s.n2 + weight;
    if (out.n > 0) {
        out.along = (s.n1 * (s.t1 - centre) + s.n2 * (s.t2 - centre)) / out.n;
        out.across = (s.n1 * s.side1 + s.n2 * s.side2) / out.n;
    }
    return out;
}

std::optional<Contact> pressOf(const Footing& f, const Layout& plan, const Resultant& r) {
    const double along = plan.sign * r.along;
    return contact(f.a, f.b, r.n, plan.alongX ? along : r.across, plan.alongX ? r.across : along);
}

// Carga do solo por metro de viga na posição t (a partir do nó).
double lineLoad(const Footing& f, const Layout& plan, const Contact& c, double t) {
    const double length = plan.alongX ? f.a : f.b, across = plan.alongX ? f.b : f.a;
    const double x = plan.sign * (t - plan.from - length / 2);
    const double base = c.plane[0] + c.plane[plan.alongX ? 1 : 2] * x, tilt = c.plane[plan.alongX ? 2 : 1];
    // Integral da parte positiva de base + tilt·y.
    if (std::abs(tilt) * across / 2 <= base) return base * across;
    if (std::abs(tilt) * across / 2 <= -base) return 0;
    const double pressed = base / std::abs(tilt) + across / 2;
    return std::abs(tilt) * pressed * pressed / 2;
}

// A viga sob a reação do solo, apoiada nos dois pilares, em um modelo só dela.
std::optional<concrete::Design> designGirder(const Footing& f, const Layout& plan, const concrete::Params& p,
                                             const std::vector<std::pair<State, Contact>>& states,
                                             const std::vector<std::string>& names) {
    const double length = plan.alongX ? f.a : f.b;
    std::vector<double> marks{plan.from, 0, plan.distance, plan.from + length, plan.to};
    std::sort(marks.begin(), marks.end());
    std::vector<double> places;
    for (double t : marks)
        if (places.empty() || t - places.back() > 0.02) places.push_back(t);
    StructuralModel beam;
    model::Material concrete{0, "C", 25e9, "GPa", 2e6, p.fck, 0, 0.2};
    model::Section section{0, "Viga", 0, 0, "cm2", "cm4", "rectangle", {f.beamWidth, f.beamHeight}, "cm"};
    if (beam.putMaterial(concrete) || beam.putSection(section)) return std::nullopt;
    std::vector<int> bars;
    int first = 0, second = 0;
    for (std::size_t i = 0; i < places.size(); ++i) {
        int node = 0;
        if (beam.addNodeAt(places[i] - plan.from, 0, false, &node)) return std::nullopt;
        if (std::abs(places[i]) < 0.021) first = node;
        if (std::abs(places[i] - plan.distance) < 0.021) second = node;
        if (i == 0) continue;
        int bar = 0;
        if (beam.addElement(node - 1, node, &bar)) return std::nullopt;
        bars.push_back(bar);
    }
    if (!first || !second || beam.assign(bars, 1, 1)) return std::nullopt;
    if (beam.setSupport(first, model::Support{true, true, false}) || beam.setSupport(second, model::Support{false, true, false}))
        return std::nullopt;
    std::deque<solver::Results> results;
    std::vector<concrete::LoadCase<solver::Results>> cases;
    for (std::size_t k = 0; k < states.size(); ++k) {
        auto loaded = beam;
        const auto& [s, soil] = states[k];
        // Linear quando a base toda está comprimida; senão, em trechos.
        const int slices = soil.share > 1 - 1e-9 ? 1 : 24;
        for (int i = 0; i < slices; ++i) {
            const double t0 = plan.from + length * i / slices, t1 = plan.from + length * (i + 1) / slices;
            const double q0 = lineLoad(f, plan, soil, t0), q1 = lineLoad(f, plan, soil, t1);
            if (q0 + q1 < 1) continue;
            model::Load load{0, model::LoadType::Distributed, q0};
            load.valueEnd = q1;
            if (loaded.addLoad(load, model::Point{t0 - plan.from, 0}, model::Point{t1 - plan.from, 0})) return std::nullopt;
        }
        // O pilar aplica a normal fora do eixo por causa do momento dele.
        for (const auto& [node, n, off] : {std::tuple{first, s.n1, s.t1}, std::tuple{second, s.n2, s.t2 - plan.distance}})
            if (std::abs(n * off) > 1 && (node == first || f.kind == FootingKind::Combined)) {
                model::Load load{0, model::LoadType::PointMoment, -n * off};
                if (loaded.addLoadOnNode(load, node)) return std::nullopt;
            }
        auto analysis = solver::analyze(loaded);
        if (!analysis.results) return std::nullopt;
        results.push_back(std::move(*analysis.results));
        cases.push_back({&results.back(), 1, names[k]});
    }
    return concrete::design(beam, cases, concrete::BeamDetail{0, bars, p});
}
}

FootingDesign designLinked(const StructuralModel& m, const Footing& f, const Loads& loads) {
    FootingDesign out;
    out.id = f.id, out.node = f.node, out.kind = f.kind;
    const Layout plan = layoutOf(m, f);
    const bool strap = f.kind == FootingKind::Boundary;
    out.column = plan.column, out.ap = plan.ap, out.bp = plan.bp;
    out.partner = plan.partner, out.ap2 = plan.ap2, out.bp2 = plan.bp2, out.beamStart = plan.from;
    const auto refuse = [&](std::string why) {
        out.errors.push_back(std::move(why));
        return out;
    };
    if (!plan.error.empty()) return refuse(plan.error);
    const auto material = m.materials().find(f.material);
    if (material == m.materials().end() || material->second.strengthCompression < 20e6 - 1 ||
        material->second.strengthCompression > concrete::kMaxFck + 1)
        return refuse("Escolha um concreto de C20 a C50 para a sapata.");
    if (loads.soil.empty() || loads.ultimate.empty() || loads.partnerSoil.size() != loads.soil.size() ||
        loads.partnerUltimate.size() != loads.ultimate.size())
        return refuse("Sem resultados: calcule a estrutura (F5).");
    const double length = plan.alongX ? f.a : f.b, across = plan.alongX ? f.b : f.a;
    const double column = plan.alongX ? plan.bp : plan.ap, column2 = plan.alongX ? plan.bp2 : plan.ap2;
    const double centre = plan.from + length / 2;
    if (f.beamHeight < f.h - 1e-9) return refuse("A altura da viga precisa ser pelo menos a da sapata.");
    if (across < f.beamWidth - 1e-9) return refuse("A sapata é mais estreita que a viga.");
    if (f.depth < f.beamHeight - 1e-9)
        return refuse("A profundidade da base (" + cm(f.depth) + ") é menor que a altura da viga (" + cm(f.beamHeight) + ").");
    if (strap && centre > 0.8 * plan.distance)
        return refuse("A sapata chega perto demais do pilar interno: use uma sapata associada.");

    concrete::Params p;
    p.fck = out.fck = material->second.strengthCompression;
    p.cover = f.cover, p.gammaF = 1, p.crackLimit = 0;
    const double unit = material->second.unitWeight > 0 ? material->second.unitWeight : 25e3;
    const double outside = f.beamWidth * f.beamHeight * std::max(0.0, plan.to - plan.from - length) * unit;
    out.volume = plan.volume;
    out.self = plan.volume * unit - outside;
    out.backfill = std::max(0.0, plan.area - f.beamWidth * length) * (f.depth - f.h) * f.soilWeight +
                   f.beamWidth * length * (f.depth - f.beamHeight) * f.soilWeight;

    if (std::min(f.a, f.b) < 0.60 - 1e-9) out.failures.push_back("Lado menor que 60 cm, o mínimo da NBR 6122.");
    const double reach = plan.distance + (plan.alongX ? plan.ap2 : plan.bp2) / 2;
    if (!strap && (plan.from > -(plan.alongX ? plan.ap : plan.bp) / 2 + 1e-6 || plan.from + length < reach - 1e-6))
        out.failures.push_back("A sapata não cobre os dois pilares: aumente o comprimento ou acerte o centro.");
    if (f.beamWidth < std::max(column, column2) - 1e-9)
        out.failures.push_back("A viga é mais estreita que o pilar (" + cm(std::max(column, column2)) + "): os arranques não cabem.");
    out.rigidity = (across - f.beamWidth) / 3;
    if (f.h < out.rigidity - 1e-6)
        out.failures.push_back("Aba flexível: para ser rígida, a altura precisa de " + cm(out.rigidity) + " (NBR 6118, 22.6.1).");

    // Solo.
    const double own = out.self + out.backfill;
    double least = 1e300;
    bool tipped = false, raised = false;
    for (std::size_t i = 0; i < loads.soil.size(); ++i) {
        const Case& c = loads.soil[i];
        const State s = stateOf(plan, c, &loads.partnerSoil[i]);
        const double carried = std::max(s.n1, 0.0) + (strap ? 0 : std::max(s.n2, 0.0));
        const auto heavy = resultantOf(f, plan, s, std::max(own, 0.05 * carried), outside);
        const auto real = resultantOf(f, plan, s, own, outside);
        out.lifts.push_back(real.lift);
        const auto& r = c.reaction;
        const auto& r2 = loads.partnerSoil[i].reaction;
        out.sliders.push_back({real.n, r[0] + (strap ? 0 : r2[0]), r[1] + (strap ? 0 : r2[1])});
        const auto pressed = pressOf(f, plan, heavy), stable = pressOf(f, plan, real);
        if (!pressed || !stable || s.n1 <= 0) {
            if (!tipped) out.failures.push_back("A resultante cai fora da base, ou o pilar é arrancado, em \"" + c.name + "\".");
            tipped = true;
            continue;
        }
        if (strap && !raised && s.n2 - real.lift <= 0) {
            out.failures.push_back("A viga de equilíbrio levanta o pilar interno em \"" + c.name + "\": alívio de " +
                                   fixed(real.lift / 1000, 0) + " kN para " + fixed(s.n2 / 1000, 0) +
                                   " kN de carga. Use uma sapata mais estreita no sentido da viga.");
            raised = true;
        }
        if (pressed->peak > out.peak * (1 + 1e-9)) {
            out.peak = pressed->peak, out.lowest = pressed->lowest, out.soilCase = c.name;
            out.n = heavy.n;
            const double along = plan.sign * heavy.along;
            out.ex = plan.alongX ? along : heavy.across, out.ey = plan.alongX ? heavy.across : along;
            out.lift = heavy.lift, out.reaction = s.n1 + heavy.lift;
        }
        out.share = std::min(out.share, stable->share);
        const double horizontal = std::hypot(out.sliders.back()[1], out.sliders.back()[2]);
        if (f.friction > 0 && horizontal > 1) least = std::min(least, f.friction * real.n / horizontal);
    }
    if (least < 1e299) out.sliding = least;
    if (out.peak > f.soil * (1 + 1e-6))
        out.failures.push_back("Tensão no solo de " + fixed(out.peak / 1000, 0) + " kPa, acima da admissível (" +
                               fixed(f.soil / 1000, 0) + " kPa).");
    if (out.share < 2.0 / 3 - 1e-6)
        out.failures.push_back("Só " + fixed(out.share * 100, 0) +
                               "% da base fica comprimida; a NBR 6122 pede 2/3 com as cargas de serviço.");
    if (out.sliding > 0 && out.sliding < 1.5 - 1e-6) {
        out.slidingFailure = "Segurança ao deslizamento de " + fixed(out.sliding, 2) +
                             ", menor que 1,5: ligue as fundações por vigas baldrame, aprofunde a base ou reveja o atrito.";
        out.failures.push_back(out.slidingFailure);
    }

    // Concreto: aba em balanço a partir da viga e a viga toda, com as cargas de cálculo.
    const std::size_t main = plan.alongX ? 1 : 0, other = 1 - main;
    const double guess = f.phi > 0 ? f.phi : 0.0125;
    out.steel[main].d = f.h - f.cover - guess / 2;
    out.steel[other].d = out.steel[main].d - guess;
    if (!(out.steel[other].d > 0.05)) return refuse("Altura pequena demais para o cobrimento.");
    out.steel[main].arm = across / 2 - 0.35 * f.beamWidth;
    out.tauLimit = 0.27 * (1 - out.fck / 250e6) * concrete::fcd(p);
    const double deep = f.beamHeight - f.cover - 0.02;
    const auto momentShare = [](double along, double beside) {
        const double r = std::clamp(along / beside, 0.5, 3.0);
        return r <= 1 ? 0.45 + (r - 0.5) * 0.30 : r <= 2 ? 0.60 + (r - 1) * 0.10 : 0.70 + (r - 2) * 0.10;
    };
    const auto shear = [&](const Case& c, double ap, double bp, bool atEdge) {
        // Na divisa, a face de fora do pilar não transmite.
        const double perimeter = 2 * (ap + bp) - (atEdge ? (plan.alongX ? bp : ap) : 0);
        const double axial = std::max(c.reaction[2], 0.0) / (perimeter * deep);
        const double tau = axial + momentShare(ap, bp) * std::abs(c.reaction[4]) / ((ap * ap / 2 + ap * bp) * deep) +
                           momentShare(bp, ap) * std::abs(c.reaction[3]) / ((bp * bp / 2 + ap * bp) * deep);
        if (tau > out.tau) out.tau = tau, out.tauAxial = axial, out.tauCase = c.name;
    };
    std::vector<std::pair<State, Contact>> states;
    std::vector<std::string> names;
    bool lifted = false;
    for (std::size_t i = 0; i < loads.ultimate.size(); ++i) {
        const Case& c = loads.ultimate[i];
        const State s = stateOf(plan, c, &loads.partnerUltimate[i]);
        const auto net = resultantOf(f, plan, s, 0, 0), whole = resultantOf(f, plan, s, own, outside);
        out.liftsUltimate.push_back(net.lift);
        const auto pressed = pressOf(f, plan, net), full = pressOf(f, plan, whole);
        if (!pressed || !full || s.n1 <= 0) {
            if (!lifted && !tipped)
                out.failures.push_back("Com as cargas de cálculo de \"" + c.name + "\", a sapata tomba ou é arrancada.");
            lifted = true;
            continue;
        }
        out.shareUltimate = std::min(out.shareUltimate, full->share);
        for (int sign : {-1, 1}) {
            // A armadura é uniforme: vale o trecho mais carregado ao longo da viga.
            const double q0 = lineLoad(f, plan, *pressed, plan.from), q1 = lineLoad(f, plan, *pressed, plan.from + length);
            const double uneven = std::max({1.0, q0 * length / net.n, q1 * length / net.n});
            const double md = uneven * momentAt(*pressed, f.a, f.b, static_cast<int>(main), sign, 0.35 * f.beamWidth, 0);
            if (md > out.steel[main].md) out.steel[main].md = md, out.steel[main].worst = c.name;
        }
        shear(c, plan.ap, plan.bp, strap || f.atLimit);
        if (!strap) shear(loads.partnerUltimate[i], plan.ap2, plan.bp2, false);
        states.emplace_back(s, *pressed), names.push_back(c.name);
    }
    if (out.shareUltimate < 0.5 - 1e-6 && !lifted)
        out.failures.push_back("Com as cargas de cálculo, só " + fixed(out.shareUltimate * 100, 0) +
                               "% da base fica comprimida; a NBR 6122 pede metade.");
    if (out.tau > out.tauLimit * (1 + 1e-6))
        out.failures.push_back("Compressão diagonal junto ao pilar: " + fixed(out.tau / 1e6, 2) + " MPa, acima de " +
                               fixed(out.tauLimit / 1e6, 2) + " MPa. Aumente a altura da viga.");
    out.starter = std::max(loads.starter, strap ? 0.0 : loads.partnerStarter);
    if (!(loads.starter > 0) || (!strap && !(loads.partnerStarter > 0))) {
        out.starter = std::max(out.starter, 0.0125);
        out.notes.push_back("Há pilar ainda não detalhado: a altura foi conferida para arranques de 12,5 mm ou mais.");
    }
    out.anchorage = concrete::anchorageLength(p, out.starter, true);
    out.reach = deep;
    if (deep < out.anchorage - 1e-6)
        out.failures.push_back("Altura insuficiente para ancorar os arranques de " + fixed(out.starter * 1000, 1) +
                               " mm: a altura útil precisa de " + cm(out.anchorage) + ".");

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
        out.beam = designGirder(f, plan, p, states, names);
        const std::string name = strap ? "Viga de equilíbrio: " : "Viga de rigidez: ";
        if (!out.beam) {
            out.failures.push_back(name + "não foi possível calcular.");
        } else {
            for (const auto& list : {out.beam->errors, out.beam->failures})
                for (const auto& text : list) out.failures.push_back(name + text);
            out.steelMass += out.beam->steelMass + out.beam->stirrupMass + out.beam->lapMass;
        }
    }
    std::string near;
    for (int id : overlapping(m, f)) near += (near.empty() ? "" : ", ") + nameOf(m.footings().at(id));
    if (!near.empty()) out.failures.push_back("Sobrepõe " + near + ": mude as medidas ou use uma sapata associada.");
    if (out.share < 1 - 1e-6 && out.share >= 2.0 / 3 - 1e-6)
        out.notes.push_back("Parte da base descola em alguma combinação; a tensão considera só a área comprimida.");
    if (strap)
        out.notes.push_back("A viga de equilíbrio leva a excentricidade ao pilar interno, que recebe um alívio de " +
                            fixed(out.lift / 1000, 0) + " kN. A fundação dele é verificada com e sem esse alívio.");
    else
        out.notes.push_back("Solo com tensão em plano (sapata muito mais rígida que o solo).");
    out.notes.push_back("Recalque não calculado neste tipo de fundação: apoios indeslocáveis.");
    return out;
}

std::array<std::vector<double>, 2> strapLifts(const StructuralModel& m, const Footing& f, const Loads& loads) {
    std::array<std::vector<double>, 2> out;
    const Layout plan = layoutOf(m, f);
    if (f.kind != FootingKind::Boundary || !plan.error.empty()) return out;
    for (std::size_t k = 0; k < 2; ++k)
        for (const Case& c : k ? loads.ultimate : loads.soil)
            out[k].push_back(resultantOf(f, plan, stateOf(plan, c, nullptr), 0, 0).lift);
    return out;
}

namespace {
// Motivo de não atender que mais altura de viga resolve.
bool girderFails(const FootingDesign& d) {
    return d.tau > d.tauLimit || (d.beam && !d.beam->ok()) || !d.beam;
}
}

std::optional<Footing> sizeLinked(const StructuralModel& m, Footing f, const Loads& loads, std::string* error) {
    const auto fail = [&](const std::string& why) -> std::optional<Footing> {
        if (error) *error = why;
        return std::nullopt;
    };
    const bool strap = f.kind == FootingKind::Boundary;
    f.a = f.b = 1;
    Layout plan = layoutOf(m, f);
    if (!plan.error.empty()) return fail(plan.error);
    if (loads.soil.empty() || loads.partnerSoil.size() != loads.soil.size()) return fail("Sem resultados: calcule a estrutura (F5).");
    const auto material = m.materials().find(f.material);
    if (material == m.materials().end()) return fail("Escolha o concreto da sapata.");
    concrete::Params p;
    p.fck = material->second.strengthCompression;
    if (p.fck < 20e6 - 1 || p.fck > concrete::kMaxFck + 1) return fail("Escolha um concreto de C20 a C50 para a sapata.");
    if (!(f.soil > 0)) return fail("Informe a tensão admissível do solo.");
    const double column = plan.alongX ? plan.bp : plan.ap, column2 = plan.alongX ? plan.bp2 : plan.ap2;
    f.beamWidth = std::max(0.20, upTo(std::max(column, strap ? column : column2) + 0.05));
    if (strap) f.beamWidth = std::max(f.beamWidth, upTo(column2));
    const double starter = std::max({loads.starter, strap ? 0.0 : loads.partnerStarter, 0.0125});
    const double anchored = concrete::anchorageLength(p, starter, true) + f.cover + 0.02;
    const double depth = f.depth;
    const double low = std::max({0.40, upTo(anchored), upTo(plan.distance / 12)});
    auto& along = plan.alongX ? f.a : f.b;
    auto& across = plan.alongX ? f.b : f.a;
    const auto slab = [&] { return std::max(0.30, upTo((across - f.beamWidth) / 3)); };
    // Só o solo, para achar os lados depressa.
    const auto rests = [&](double unit) {
        f.h = slab(), f.beamHeight = std::max(low, f.h), f.depth = std::max(depth, f.beamHeight);
        const Layout now = layoutOf(m, f);
        const double outside = f.beamWidth * f.beamHeight * std::max(0.0, now.to - now.from - along) * unit;
        const double own = now.volume * unit - outside + now.area * (f.depth - f.h) * f.soilWeight;
        for (std::size_t i = 0; i < loads.soil.size(); ++i) {
            const State s = stateOf(now, loads.soil[i], &loads.partnerSoil[i]);
            const double carried = std::max(s.n1, 0.0) + (strap ? 0 : std::max(s.n2, 0.0));
            const auto heavy = pressOf(f, now, resultantOf(f, now, s, std::max(own, 0.05 * carried), outside));
            const auto real = pressOf(f, now, resultantOf(f, now, s, own, outside));
            if (!heavy || !real || s.n1 <= 0 || heavy->peak > f.soil || real->share < 2.0 / 3) return false;
        }
        return true;
    };
    const double unit = material->second.unitWeight > 0 ? material->second.unitWeight : 25e3;
    // Mais altura só se a viga ou a diagonal comprimida pedirem.
    const auto finish = [&]() -> bool {
        for (; f.beamHeight <= 2.5; f.beamHeight += kStep) {
            f.depth = std::max(depth, f.beamHeight);
            const auto d = designLinked(m, f, loads);
            if (!d.errors.empty()) return false;
            if (!girderFails(d)) return d.peak <= f.soil * (1 + 1e-6) && d.share >= 2.0 / 3 - 1e-6;
        }
        return false;
    };
    if (strap) {
        // Curta no sentido da viga: até duas vezes mais larga que comprida.
        for (along = 0.60; along <= std::min(6.0, 1.2 * plan.distance); along += kStep)
            for (across = std::max(0.60, upTo(f.beamWidth)); across <= 2 * along + 1e-9; across += kStep)
                if (rests(unit)) {
                    const Footing found = f;
                    if (finish()) return f;
                    f = found;
                    break;
                }
        return fail("Nenhuma sapata de divisa atende: reveja a tensão admissível, a profundidade ou use uma sapata associada.");
    }
    // Associada: o centro fica na resultante do caso mais carregado.
    double heaviest = -1, middle = 0;
    f.beamHeight = low;
    plan = layoutOf(m, f);
    for (std::size_t i = 0; i < loads.soil.size(); ++i) {
        const State s = stateOf(plan, loads.soil[i], &loads.partnerSoil[i]);
        if (s.n1 + s.n2 > heaviest) heaviest = s.n1 + s.n2, middle = (s.n1 * s.t1 + s.n2 * s.t2) / heaviest;
    }
    if (!(heaviest > 0)) return fail("Os pilares não comprimem a fundação.");
    const double edge = -((plan.alongX ? plan.ap : plan.bp) / 2 + f.gap);
    const double end = plan.distance + (plan.alongX ? plan.ap2 : plan.bp2) / 2 + f.gap;
    std::optional<Footing> best;
    double cheapest = std::numeric_limits<double>::max();
    const double shortest = f.atLimit ? upTo(2 * (middle - edge)) : upTo(2 * std::max(middle - edge, end - middle));
    if (f.atLimit && edge + shortest < end - kStep)
        return fail("O pilar da divisa carrega mais que o interno: a sapata retangular centrada na resultante não alcança o "
                    "outro pilar. Use a viga de equilíbrio.");
    for (along = shortest; along <= std::min(20.0, f.atLimit ? shortest + 0.01 : shortest + 0.6 * plan.distance); along += 0.10) {
        f.shift = f.atLimit ? edge + along / 2 : std::round(middle * 100) / 100;
        for (across = std::max(0.60, upTo(f.beamWidth)); across <= 12; across += kStep) {
            if (!rests(unit)) continue;
            const Footing found = f;
            // Volume com a viga já na altura que atende.
            if (const double rough = f.a * f.b * f.h; rough < cheapest && finish()) {
                const double volume = layoutOf(m, f).volume;
                if (volume < cheapest) cheapest = volume, best = f;
            }
            f = found;
            break;
        }
    }
    if (!best) return fail("Nenhuma sapata associada atende: reveja a tensão admissível ou a profundidade.");
    return best;
}
}
