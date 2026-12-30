#include "core/steel/CompositeBeam.h"

#include "core/materials/Material.h"
#include "core/slabs/Slabs.h"
#include "core/solver/Solver.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>

namespace viga::metal {
namespace {
using model::StructuralModel;

std::string decimal(double v, int places) {
    char text[64];
    std::snprintf(text, sizeof text, "%.*f", places, v);
    std::string out = text;
    std::replace(out.begin(), out.end(), '.', ',');
    return out;
}

// Flecha de viga biapoiada para um diagrama M/EI dado em pontos.
double sagOf(const std::vector<Stage>& stages, double length, const std::function<double(const Stage&)>& curvature) {
    // Rotação e deslocamento por trapézios, e a corda para zerar as pontas.
    double turn = 0, move = 0;
    std::vector<std::pair<double, double>> path{{stages.front().at, 0}};
    for (std::size_t i = 1; i < stages.size(); ++i) {
        const double dx = stages[i].at - stages[i - 1].at, a = curvature(stages[i - 1]), b = curvature(stages[i]);
        move += turn * dx + dx * dx * (2 * a + b) / 6, turn += (a + b) / 2 * dx;
        path.push_back({stages[i].at, move});
    }
    double most = 0;
    for (const auto& [x, y] : path) {
        const double sag = move * (x - path.front().first) / length - y;
        if (std::abs(sag) > std::abs(most)) most = sag;
    }
    return most;
}
}

bool anyComposite(const StructuralModel& m) {
    return std::any_of(m.elements().begin(), m.elements().end(), [](const auto& item) { return item.second.steel.composite.on; });
}

Stages stagesOf(const StructuralModel& m, const solver::Options& options) {
    Stages out;
    out.psi2 = options.combinations.psi2;
    solver::Options plain = options;
    plain.type = solver::AnalysisType::Linear, plain.combinations.enabled = false, plain.strain = {}, plain.selfWeight = true, plain.soilShared = false;
    // Só as cargas de uma natureza; as lajes são trocadas inteiras.
    const auto keep = [&](bool permanent, bool live, bool own) {
        auto one = m;
        std::vector<int> drop;
        for (const auto& [id, load] : one.loads())
            if (own || !((permanent && load.action == model::Action::Permanent) || (live && load.action == model::Action::Live))) drop.push_back(id);
        one.remove({}, {}, drop);
        for (auto [id, slab] : m.slabs()) {
            if (own) slab.finishes = 0, slab.edgeLoad = 0, slab.live = live ? 1000 : 0;  // 1 kN/m² de gente e equipamento
            else if (!live) slab.live = 0;
            one.putSlab(slab);
        }
        return one;
    };
    const auto wet = solver::analyze(keep(true, false, true), plain), loaded = solver::analyze(keep(true, true, true), plain), permanent = solver::analyze(keep(true, false, false), plain),
               all = solver::analyze(keep(true, true, false), plain);
    for (const auto* a : {&wet, &loaded, &permanent, &all})
        if (!a->results && !a->spatial) return out.error = a->errors.empty() ? "O cálculo das fases da viga mista não saiu." : a->errors.front(), out;
    const auto sample = [&](const solver::Analysis& a, int bar, double at) {
        const auto look = [&](const auto& pieces, auto read) {
            for (const auto& p : pieces)
                if (p.element == bar && at >= p.s0 - 1e-9 && at <= p.s1 + 1e-9) return read(p);
            return 0.0;
        };
        if (a.spatial) return look(a.spatial->pieces, [&](const auto& p) { return p.at(solver::Effort::MomentZ, at); });
        return look(a.results->pieces, [&](const auto& p) { return p.moment(at); });
    };
    for (const auto& [id, e] : m.elements()) {
        if (!e.steel.composite.on) continue;
        auto& list = out.bars[id];
        const double length = m.length(id);
        constexpr int kSteps = 24;
        for (int i = 0; i <= kSteps; ++i) {
            const double at = length * i / kSteps;
            Stage s{at, sample(wet, id, at), 0, sample(permanent, id, at), 0};
            s.workers = sample(loaded, id, at) - s.wet, s.live = sample(all, id, at) - s.permanent;
            list.push_back(s);
        }
    }
    return out;
}

SlabOver slabOver(const StructuralModel& m, const std::vector<int>& line, double span) {
    SlabOver out;
    struct Over {
        slabs::Region region;
        const model::Slab* slab;
    };
    std::vector<Over> floor;
    const double z = m.point3d(m.elements().at(line.front()).start).z;
    for (const auto& [id, slab] : m.slabs())
        if (std::abs(m.point3d(slab.corners[0]).z - z) < 1e-3)
            if (auto r = slabs::region(m, slab)) floor.push_back({std::move(*r), &slab});
    const auto at = [&](double x, double y) -> const Over* {
        for (const auto& one : floor)
            if (one.region.contains(x, y)) return &one;
        return nullptr;
    };
    const double most = span / 8;
    out.left = out.right = most, out.thickness = 1e9, out.fck = 1e12;
    for (int id : line) {
        const auto& e = m.elements().at(id);
        const auto a = m.point3d(e.start), b = m.point3d(e.end);
        const double length = m.length(id), ux = (b.x - a.x) / length, uy = (b.y - a.y) / length;
        for (double share : {0.02, 0.25, 0.5, 0.75, 0.98}) {
            const double px = a.x + (b.x - a.x) * share, py = a.y + (b.y - a.y) * share;
            for (int side : {0, 1}) {
                const double sign = side ? -1 : 1, nx = -uy * sign, ny = ux * sign;
                // Anda para fora da viga até a laje acabar.
                double reach = 0;
                const auto* first = at(px + nx * 0.02, py + ny * 0.02);
                for (double d = 0.02; first && d < 2 * most + 0.05; d += 0.02) {
                    if (at(px + nx * d, py + ny * d) != first) break;
                    reach = d;
                }
                double width = 0;
                bool free = true;
                if (first) {
                    if (first->slab->kind != model::SlabKind::Solid) return out.error = "a laje de cima é treliçada ou nervurada; a viga mista precisa de laje maciça ou com fôrma de aço", out;
                    const auto material = m.materials().find(first->slab->material);
                    if (material != m.materials().end()) out.fck = std::min(out.fck, material->second.strengthCompression);
                    out.thickness = std::min(out.thickness, first->slab->thickness);
                    // Outra viga ou outra laje do lado de lá: metade da distância. Borda solta: a laje toda.
                    bool shared = at(px + nx * (reach + 0.06), py + ny * (reach + 0.06)) != nullptr;
                    for (const auto& [other, o] : m.elements()) {
                        if (shared) break;
                        if (!m.level(other) || std::abs(m.point3d(o.start).z - z) > 1e-3) continue;
                        const auto p = m.point3d(o.start), q = m.point3d(o.end);
                        const double l = m.length(other), wx = (q.x - p.x) / l, wy = (q.y - p.y) / l, ex = px + nx * (reach + 0.02), ey = py + ny * (reach + 0.02);
                        const double s = (ex - p.x) * wx + (ey - p.y) * wy, away = std::abs((ex - p.x) * wy - (ey - p.y) * wx);
                        shared = away < 0.05 && s > -0.05 && s < l + 0.05;
                    }
                    const bool whole = reach >= 2 * most;
                    free = !shared && !whole;
                    width = std::min(most, shared || whole ? (reach + 0.02) / 2 : reach);
                }
                (side ? out.right : out.left) = std::min(side ? out.right : out.left, width);
                (side ? out.freeRight : out.freeLeft) = (side ? out.freeRight : out.freeLeft) || free;
            }
        }
    }
    if (!(out.left + out.right > 0.05)) out.error = "não há laje sobre a viga toda";
    return out;
}

int CompositeDesign::studsBefore(double at) const {
    // Contados um a um, a partir da ponta mais próxima; o que está bem no ponto não conta para nenhum lado.
    const double near = std::clamp(std::min(at, span - at), 0.0, span / 2);
    return spacing > 0 && near > first + 1e-6 ? rows * std::min(lines, static_cast<int>(std::floor((near - 1e-6 - first) / spacing)) + 1) : 0;
}

CompositeMoment momentAt(const CompositeDesign& d, double at) {
    return compositeMoment(d.section, d.each * d.studsBefore(at));
}

CompositeChoice designComposite(const Profile& p, const Steel& steel, const Composite& rules, const SlabOver& slab, double span, const std::vector<Demand>& demands, const std::vector<Stage>& stages,
                                double psi2, double sagRatio) {
    CompositeChoice out;
    auto& d = out.design;
    const auto refuse = [&](std::string why) { return out.error = std::move(why), out; };
    if (p.family != Family::I) return refuse("o perfil precisa ser I, H ou W");
    if (!slab.error.empty()) return refuse(slab.error);
    if (!(slab.fck >= 15e6 && slab.fck <= 90e6)) return refuse("o material da laje não é um concreto com fck conhecido");
    const double tc = slab.thickness - rules.deck;
    if (rules.deck > 0.075 + 1e-9) return refuse("a fôrma de aço passa de 75 mm de altura, o limite da norma");
    if (tc < 0.05 - 1e-9) return refuse("sobram menos de 5 cm de concreto acima da fôrma");
    d.section = {p, steel.fy, slab.left + slab.right, tc, rules.deck, slab.fck, 0};
    d.slab = slab, d.span = span, d.stud = rules.stud, d.camber = rules.camber;
    if (rules.stud > 2.5 * p.tf + 1e-9) out.failures.push_back("O conector de " + decimal(rules.stud * 1000, 0) + " mm é grosso demais para a mesa de " + decimal(p.tf * 1000, 1) + " mm: até 2,5 vezes ela.");
    // Altura do pino: 4 diâmetros, 40 mm acima da fôrma e 10 mm de concreto por cima.
    d.height = std::ceil(std::max(4 * rules.stud, rules.deck > 0 ? rules.deck + 0.040 : 0.0) / 0.005 - 1e-6) * 0.005;
    if (d.height > slab.thickness - 0.010 + 1e-9) return refuse("a laje é fina demais: o conector precisa de " + decimal(d.height * 1000, 0) + " mm e 10 mm de cobrimento");

    // ---- conectores
    const double wide = 4 * rules.stud, room = p.bf - 2 * 0.020 - rules.stud;  // entre eixos na mesma linha; mesa livre
    const int side = std::max(1, 1 + static_cast<int>(std::floor(room / wide + 1e-6)));  // quantos cabem lado a lado
    const bool ribs = rules.deck > 0 && !rules.alongDeck;
    const double closest = 6 * rules.stud, farthest = std::min(8 * tc, 0.915);
    // Laje maciça: espaços iguais, meio espaço em cada ponta. Com nervuras: em todas, ou em uma a cada tantas.
    const auto arrange = [&](int lines, int rows) {
        d.rows = rows, d.lines = std::max(lines, 2);
        if (ribs) {
            int skip = std::max(1, static_cast<int>(std::floor(farthest / rules.pitch + 1e-6)));
            const auto fit = [&](int every) { return static_cast<int>(std::floor((span - 2 * 0.05) / (every * rules.pitch) + 1e-6)) + 1; };
            while (skip > 1 && fit(skip) < lines) --skip;
            d.lines = fit(skip), d.spacing = skip * rules.pitch;
        } else d.spacing = span / d.lines;
        d.first = (span - (d.lines - 1) * d.spacing) / 2;
        d.studs = d.lines * rows;
        d.each = studCapacity(rules.stud, 415e6, slab.fck, d.section.ec(), studFactors(rules.deck, rules.alongDeck, rows));
        return ribs ? d.lines >= lines : d.spacing >= closest - 1e-9;
    };
    d.least = minimumInteraction(steel.fy, span);
    const double full = d.section.full();
    const auto top = std::max_element(demands.begin(), demands.end(), [](const Demand& a, const Demand& b) { return a.moment < b.moment; });
    const double peak = top == demands.end() ? span / 2 : std::clamp(top->at, 0.02 * span, 0.98 * span);
    const auto interactionNow = [&] { return std::min(1.0, d.each * d.studsBefore(peak) / full); };
    const auto holds = [&] {
        return interactionNow() >= d.least - 1e-9 && std::all_of(demands.begin(), demands.end(), [&](const Demand& q) { return q.moment <= momentAt(d, q.at).value * (1 + 1e-9); });
    };
    const int most = std::min(side, 3);
    if (rules.studs > 0) {
        bool fits = false;
        for (int rows = 1; rows <= most && !fits; ++rows) fits = arrange((rules.studs + rows - 1) / rows, rows);
        if (!fits) out.failures.push_back("Não cabem " + std::to_string(rules.studs) + " conectores nesta viga.");
    } else {
        // Do menor número ao da interação completa; mais por linha só se não couber.
        const int start = std::max(4, 2 * static_cast<int>(std::ceil(span / farthest / 2)));
        bool found = false;
        for (int rows = 1; rows <= most && !found; ++rows) {
            for (int lines = start; !found; lines += 2) {
                if (!arrange(lines, rows)) break;
                found = holds();
                if (interactionNow() >= 1 - 1e-9) break;
                lines = std::max(lines, d.lines - d.lines % 2);
            }
        }
        // Nada atende: fica o maior número que cabe, para mostrar o quanto falta.
        for (int rows = most; rows >= 1 && !found; --rows) {
            int lines = start;
            if (!arrange(lines, rows)) continue;
            while (interactionNow() < 1 - 1e-9 && arrange(lines + 2, rows)) lines += 2;
            found = arrange(lines, rows);
        }
    }
    d.interaction = interactionNow();
    if (d.interaction < d.least - 1e-6)
        out.failures.push_back("Conectores: o grau de interação é " + decimal(d.interaction * 100, 0) + "%, e o mínimo para este vão é " + decimal(d.least * 100, 0) + "%. Use mais conectores" + (rules.studs ? "" : ", mesa mais larga ou perfil menor") + ".");
    if (!ribs && d.spacing > farthest + 1e-6) out.failures.push_back("Conectores a cada " + decimal(d.spacing * 100, 0) + " cm: o máximo é " + decimal(farthest * 100, 0) + " cm.");
    d.moment = momentAt(d, peak);
    if (!d.moment.error.empty()) return refuse(d.moment.error);

    // ---- corte longitudinal: a força da laje de um lado passa para o outro ao longo de meia viga.
    const double force = d.interaction * full, larger = std::max(slab.left, slab.right) / (slab.left + slab.right);
    d.sew = sewing(force * larger, std::min(peak, span - peak), tc, slab.fck);
    // Do lado solto a laje vai pelo menos até a ponta da mesa. Sem espaço para ancorar, a barra vira grampo.
    const auto arm = [&](double width, bool free, double bar) { return free ? std::max(width, p.bf / 2) - 0.025 : width + 44 * bar; };  // barra reta, C20 em diante, boa aderência
    const auto tight = [&](double width, bool free, double bar) { return free && arm(width, free, bar) < 44 * bar; };
    for (double size : {0.0063, 0.008, 0.010, 0.0125}) {
        d.hairpin = tight(slab.left, slab.freeLeft, size) || tight(slab.right, slab.freeRight, size);
        const double area = (d.hairpin ? 2 : 1) * std::acos(-1.0) * size * size / 4, step = std::floor(area / d.sew.steel / 0.01) * 0.01;
        if (step < 0.10 - 1e-9 && size < 0.0125) continue;
        d.bar = size, d.barSpacing = std::clamp(step, 0.05, 0.20);
        break;
    }
    d.bars = static_cast<int>(std::ceil(span / d.barSpacing - 1e-6)) + 1;
    const double one = arm(slab.left, slab.freeLeft, d.bar) + arm(slab.right, slab.freeRight, d.bar);
    d.barLength = std::ceil((d.hairpin ? 2 * one + 0.10 : one) / 0.05 - 1e-6) * 0.05;  // pernas a 10 cm, em volta do conector

    // ---- serviço
    d.limit = span / std::max(350.0, sagRatio > 250.5 ? sagRatio : 0.0);
    if (stages.size() > 1) {
        const double bare = kModulus * p.ix, quick = kModulus * effectiveInertia(d.section, d.interaction, false), slow = kModulus * effectiveInertia(d.section, d.interaction, true);
        d.wetSag = rules.shored ? 0 : sagOf(stages, span, [&](const Stage& s) { return s.wet / bare; });
        d.permanentSag = sagOf(stages, span, [&](const Stage& s) { return (s.permanent - (rules.shored ? 0 : s.wet)) / slow; });
        d.liveSag = sagOf(stages, span, [&](const Stage& s) { return s.live / quick; });
        d.creepSag = sagOf(stages, span, [&](const Stage& s) { return psi2 * s.live * (1 / slow - 1 / quick); });
        d.sag = d.wetSag + d.permanentSag + d.liveSag + d.creepSag - d.camber;
        const double bottom = effectiveBottom(d.section, d.interaction, true);
        for (const auto& s : stages) {
            d.wetMoment = std::max(d.wetMoment, 1.3 * (s.wet + s.workers));
            d.stress = std::max(d.stress, rules.shored ? (s.permanent + s.live) / bottom : s.wet / p.wx + (s.permanent - s.wet + s.live) / bottom);
        }
        // Frequência pela flecha das cargas que estão lá quando o piso vibra: permanente e um quinto da acidental.
        const double still = sagOf(stages, span, [&](const Stage& s) { return (s.permanent + 0.2 * s.live) / quick; });
        d.frequency = still > 0 ? 0.18 * std::sqrt(9.81 / still) : 0;
        if (rules.shored) d.wetMoment = 0;
    }
    return out;
}
}
