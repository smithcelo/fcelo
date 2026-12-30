#include "core/works/Common.h"
#include "core/works/Earth.h"
#include "core/works/TankAnalysis.h"

#include "core/slabs/SlabDesign.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace viga::works {
using model::Tank;
namespace {
// O que uma face pede, longe das pontas (field) e junto delas (edge), por metro e já de cálculo.
struct Need {
    double field = 0, edge = 0;
    std::vector<Service> inField, atEdge;  // de serviço, os que mais tracionam a face
    double most = 0;                       // maior momento característico, para o relatório
};
struct Face {
    Mesh mesh, extra;                      // a malha e o reforço nas pontas, entre as barras dela
    double h = 0, reach = 0;               // até onde vai o reforço, da face da parede vizinha
};

struct Group {
    std::string name;
    double h = 0;                          // espessura
    double alongU = 0, alongV = 0;         // entre eixos
    // Por direção das barras (0 = u, 1 = v) e face (0 = dentro, 1 = fora).
    std::array<std::array<Need, 2>, 2> needs;
    std::array<std::array<Face, 2>, 2> faces;
    std::array<double, 2> pull{};          // maior tração característica
    double shear = 0;                      // N/m, característico, na face do apoio
};
}

WorkDesign designTank(const Tank& t, const Concrete& c, const Factors& factors) {
    WorkDesign out;
    out.kind = model::WorkKind::Tank, out.fck = c.fck;
    {
        model::Work check;
        check.data = t, check.cover = c.cover;
        if (auto error = model::workError(check); !error.empty()) {
            out.errors.push_back(std::move(error));
            return out;
        }
    }
    auto p = paramsOf(c, t.crack);
    const double modulus = c.modulus > 0 ? c.modulus : 25e9, gamma = std::max(factors.dead, factors.live);
    const TankResults r = analyzeTank(t, c);
    if (r.fields.empty()) {
        out.errors.push_back("O cálculo do reservatório não convergiu.");
        return out;
    }
    const double plan = (t.cells * t.lx + (t.cells + 1) * t.wall) * (t.ly + 2 * t.wall);
    out.dead = r.concrete + r.finishes, out.live = r.live + r.water;
    out.volume = r.concrete / c.weight;
    const double outer = t.height + t.bottom + (t.covered ? t.lid : 0);
    out.form = 2 * (t.cells * t.lx + (t.cells + 1) * t.wall + t.ly + 2 * t.wall) * outer + t.cells * 2 * (t.lx + t.ly) * t.height +
               (t.covered ? t.cells * t.lx * t.ly : 0) + (t.place == 0 ? plan : 0);
    out.facts.push_back({"Água", number(r.water / kWater, 1) + " m³ (" + number(r.water / 1e3, 0) + " kN)"});
    out.facts.push_back({"Peso vazio", number((r.concrete + r.finishes) / 1e3, 0) + " kN"});

    // Peças iguais dividem a armadura: envoltória de todos os painéis de cada tipo.
    std::map<Part, Group> groups;
    const auto groupOf = [&](Part part) -> Group& {
        auto [at, fresh] = groups.try_emplace(part);
        auto& g = at->second;
        if (fresh) {
            const bool wall = part == Part::Long || part == Part::End || part == Part::Middle;
            g.name = part == Part::Bottom ? "Fundo" : part == Part::Lid ? "Tampa" : part == Part::Middle ? "Parede do meio" : t.cells == 1 && std::abs(r.a - r.b) < 1e-6 ? "Paredes"
                     : part == Part::Long ? "Paredes ao longo de X" : "Paredes ao longo de Y";
            g.h = part == Part::Bottom ? t.bottom : part == Part::Lid ? t.lid : t.wall;
            g.alongU = part == Part::End || part == Part::Middle ? r.b : r.a, g.alongV = wall ? r.h : r.b;
        }
        return g;
    };
    for (std::size_t q = 0; q < r.cases.size(); ++q)
        for (std::size_t i = 0; i < r.panels.size(); ++i) {
            const auto& panel = r.panels[i];
            // Num reservatório quadrado de uma célula, as quatro paredes são iguais.
            const Part part = panel.part == Part::End && t.cells == 1 && std::abs(r.a - r.b) < 1e-6 ? Part::Long : panel.part;
            auto& g = groupOf(part);
            const auto& field = r.fields[q][i];
            const auto& pull = r.pulls[q][i];
            const auto& shape = r.model.panels[i];
            const int nu = shape.cellsU, nv = shape.cellsV;
            const double lu = field.nodes.back().u, lv = field.nodes.back().v;
            for (int side = 0; side < 4; ++side)
                for (double v : field.edge[static_cast<std::size_t>(side)]) g.shear = std::max(g.shear, std::abs(v));
            const bool wall = panel.part != Part::Bottom && panel.part != Part::Lid;
            const double lowGap = wall ? t.bottom / 2 : t.wall / 2, highGap = wall ? (t.covered ? t.lid / 2 : 0) : t.wall / 2, sideGap = t.wall / 2;
            for (int j = 0; j <= nv; ++j)
                for (int k = 0; k <= nu; ++k) {
                    const auto& n = field.nodes[static_cast<std::size_t>(j * (nu + 1) + k)];
                    // Dentro da espessura da peça vizinha não se dimensiona: vale a face dela.
                    if (n.u < sideGap - 1e-6 || n.u > lu - sideGap + 1e-6 || n.v < lowGap - 1e-6 || n.v > lv - highGap + 1e-6) continue;
                    for (int way = 0; way < 2; ++way) {
                        const double m = way ? n.mv : n.mu, twist = std::abs(n.muv);
                        const auto& line = way ? pull.alongV : pull.alongU;
                        double tension = line.empty() ? 0 : std::max(0.0, line[static_cast<std::size_t>(way ? k : j)]);
                        // A carga do fundo sobe pela parede e se espalha nela: some até a altura do vão.
                        if (way && wall) tension *= std::max(0.0, 1 - n.v / lv);
                        g.pull[static_cast<std::size_t>(way)] = std::max(g.pull[static_cast<std::size_t>(way)], tension);
                        const double at = way ? n.v : n.u, span = way ? lv : lu;
                        const bool start = shape.held[way ? 0u : 3u], end = shape.held[way ? 2u : 1u];
                        const bool edge = (start && at < 0.25 * span) || (end && at > 0.75 * span);
                        for (int side = 0; side < 2; ++side) {
                            // Momento que traciona cada face: a normal aponta para fora quando outward = 1.
                            const double out_ = panel.outward ? panel.outward : 1;
                            const double pulls = (side ? 1 : -1) * out_ * m + twist;
                            auto& need = g.needs[static_cast<std::size_t>(way)][static_cast<std::size_t>(side)];
                            const double h = g.h, d = h - c.cover - (way ? 0.015 : 0.005);
                            double area = 0;
                            Service one{std::max(pulls, 0.0), tension};
                            if (pulls >= 0) {
                                const Pair s = tensionSteel(p, h, d, gamma * pulls, gamma * tension);
                                area = s.near < 0 ? HUGE_VAL : s.near;
                            } else {
                                area = tensionSteel(p, h, d, -gamma * pulls, gamma * tension).far;
                                if (!(area > 0)) continue;
                                // Tração na face de lá: o momento a alivia.
                                one.m = pulls;
                            }
                            need.most = std::max(need.most, pulls);
                            double& most = edge ? need.edge : need.field;
                            auto& list = edge ? need.atEdge : need.inField;
                            if (area > most) {
                                most = area;
                                list.insert(list.begin(), one);
                                if (list.size() > 3) list.pop_back();
                            }
                        }
                    }
                }
        }
    // Nas duas faces iguais da parede do meio, a pior vale para ambas: qualquer célula pode esvaziar.
    if (groups.count(Part::Middle))
        for (auto& way : groups[Part::Middle].needs) {
            const Need one = way[0].edge + way[0].field > way[1].edge + way[1].field ? way[0] : way[1];
            way = {one, one};
            way[0].edge = way[1].edge = std::max(way[0].edge, way[1].edge);
        }

    const double least = concrete::minimumRatio(c.fck);
    for (auto& [part, g] : groups) {
        const bool wall = part != Part::Bottom && part != Part::Lid;
        double widestCrack = 1e-6;
        std::string crackedAt;
        for (std::size_t way = 0; way < 2; ++way)
            for (std::size_t side = 0; side < 2; ++side) {
                Need& need = g.needs[way][side];
                Face& face = g.faces[way][side];
                face.h = g.h;
                const std::string where = g.name + ", " + (way ? wall ? "vertical" : "em Y" : wall ? "horizontal" : "em X") + ", " +
                                          (wall ? part == Part::Middle ? "nas duas faces" : side ? "por fora" : "por dentro" : (part == Part::Bottom) == (side == 0) ? "em cima" : "embaixo");
                if (!std::isfinite(need.field) || !std::isfinite(need.edge)) {
                    out.failures.push_back(where + ": momento alto demais para a espessura. Aumente-a.");
                    continue;
                }
                const double cover = c.cover + (way ? 0.010 : 0);
                const double minimum = std::max(0.67 * least, 0.00125) * g.h, atEdge = need.edge > 0 ? std::max(least * g.h, minimum) : minimum;
                const double widest = std::min(0.20, 2 * g.h);
                face.mesh = pickCracked(p, g.h, cover, std::max(need.field, minimum), widest, need.inField, modulus, t.phi, 0.0063);
                if (!face.mesh) {
                    out.failures.push_back(where + ": as barras não cabem ou a fissura passa do limite. Aumente a espessura.");
                    continue;
                }
                const Mesh whole = pickCracked(p, g.h, cover, std::max(need.edge, atEdge), widest, need.atEdge, modulus, 0, 0.0063);
                if (!whole) {
                    out.failures.push_back(where + ", junto aos cantos: as barras não cabem ou a fissura passa do limite. Aumente a espessura.");
                    continue;
                }
                const double lacking = whole.area - face.mesh.area;
                if (lacking > 0.02 * face.mesh.area) {
                    // Uma barra a mais em cada vão da malha.
                    for (double phi : {0.0063, 0.008, 0.010, 0.0125, 0.016, 0.020})
                        if (concrete::barArea(phi) / face.mesh.spacing >= lacking - 1e-12 && phi <= g.h / 8 + 1e-9) {
                            face.extra = {phi, face.mesh.spacing, concrete::barArea(phi) / face.mesh.spacing};
                            break;
                        }
                    const double span = way ? g.alongV : g.alongU;
                    if (face.extra) face.reach = 0.25 * span + std::max(concrete::anchorageLength(p, face.extra.diameter, true), 10 * face.extra.diameter);
                    // Só compensa se pesar menos do que a malha mais forte de ponta a ponta.
                    if (!face.extra || face.mesh.area * span + 2 * face.extra.area * (face.reach + 0.25) > 0.95 * whole.area * span) face.extra = {}, face.mesh = whole;
                }
                // A abertura que sai com o que foi escolhido.
                double opening = 0;
                Mesh both = face.mesh;
                if (face.extra) both = {std::max(face.mesh.diameter, face.extra.diameter), face.mesh.spacing / 2, face.mesh.area + face.extra.area};
                const double d = g.h - cover - both.diameter / 2;
                for (const auto& s : need.inField) opening = std::max(opening, openingOf(p, g.h, g.h - cover - face.mesh.diameter / 2, face.mesh, s, modulus, cover));
                for (const auto& s : need.atEdge) opening = std::max(opening, openingOf(p, g.h, d, both, s, modulus, cover));
                if (opening > widestCrack) widestCrack = opening, crackedAt = where;
            }
        if (!crackedAt.empty()) out.checks.push_back({"Maior fissura: " + crackedAt, "mm", widestCrack * 1e3, t.crack * 1e3, false, 3});
        const double d = g.h - c.cover - 0.005, ratio = std::max(g.faces[0][0].mesh.area, g.faces[1][0].mesh.area) / d;
        out.checks.push_back({g.name + ", cortante sem estribos", "kN/m", gamma * g.shear / 1e3, slabs::plainShear(p, d, ratio) / 1e3, false, 1});
        const auto text = [&](std::size_t way) {
            if (part == Part::Middle) return number(g.needs[way][0].most / 1e3, 1) + " (nas duas faces)" + (g.pull[way] > 100 ? ", com tração de " + number(g.pull[way] / 1e3, 1) + " kN/m" : "");
            return number(g.needs[way][0].most / 1e3, 1) + " (" + (wall ? "por dentro" : part == Part::Bottom ? "em cima" : "embaixo") + ") e " +
                   number(g.needs[way][1].most / 1e3, 1) + (g.pull[way] > 100 ? ", com tração de " + number(g.pull[way] / 1e3, 1) + " kN/m" : "");
        };
        out.facts.push_back({g.name + ", Mk " + (wall ? "horizontal" : "em X") + " (kN·m/m)", text(0)});
        out.facts.push_back({g.name + ", Mk " + (wall ? "vertical" : "em Y") + " (kN·m/m)", text(1)});
    }

    // Paredes como vigas-parede entre os pilares.
    struct Girder {
        Part part;
        double span = 0, m = 0, v = 0, area = 0, diameter = 0;
        int count = 0;
    };
    std::vector<Girder> girders;
    if (t.place == 0) {
        const auto lineOf = [&](Part part, int cell) {
            // Só o que desce: o fundo e a tampa de cada lado, na média do lado, e o peso da parede.
            double most = 0;
            for (std::size_t q = 0; q < r.cases.size(); ++q) {
                double sum = 0;
                for (std::size_t i = 0; i < r.panels.size(); ++i) {
                    const auto& panel = r.panels[i];
                    if (panel.part != Part::Bottom && panel.part != Part::Lid) continue;
                    const auto add = [&](int side) {
                        const auto s = static_cast<std::size_t>(side);
                        sum += std::max(0.0, -r.fields[q][i].total[s]) / (side % 2 ? r.b : r.a);
                    };
                    if (part == Part::Long && panel.cell == cell) add(0);
                    if (part == Part::End && panel.cell == 0) add(3);
                    if (part == Part::Middle) add(panel.cell == 0 ? 1 : 3);
                }
                most = std::max(most, sum);
            }
            return most + c.weight * t.wall * t.height;
        };
        const double line = std::max(lineOf(Part::Long, 0), t.cells == 2 ? lineOf(Part::Long, 1) : 0);
        const double end = lineOf(Part::End, 0), middle = t.cells == 2 ? lineOf(Part::Middle, 1) : 0;
        const bool spread = t.cells == 2 && !t.middlePillars;
        Girder along{Part::Long, spread ? 2 * r.a : r.a};
        along.m = line * along.span * along.span / 8 + (spread ? middle * r.b / 2 * along.span / 4 : 0);
        along.v = line * along.span / 2 * (t.cells == 2 && t.middlePillars ? 1.25 : 1) + (spread ? middle * r.b / 4 : 0);
        girders.push_back(along);
        girders.push_back({Part::End, r.b, end * r.b * r.b / 8, end * r.b / 2});
        if (t.cells == 2) girders.push_back({Part::Middle, r.b, middle * r.b * r.b / 8, middle * r.b / 2});
        for (auto& g : girders) {
            const std::string name = groupOf(g.part == Part::End && !groups.count(Part::End) ? Part::Long : g.part).name;
            const double slender = g.span / outer;
            const double z = slender <= 1 ? 0.6 * g.span : 0.2 * (std::min(g.span, 2 * outer) + 2 * outer);
            g.area = gamma * g.m / (z * concrete::fyd(p));
            for (double phi : {0.010, 0.0125, 0.016, 0.020, 0.025}) {
                const int n = std::max(2, 2 * static_cast<int>(std::ceil(g.area / (2 * concrete::barArea(phi)) - 1e-9)));
                g.count = n, g.diameter = phi;
                if (n <= 6) break;
            }
            const double height = std::min(outer, g.span);
            out.checks.push_back({name + " como viga-parede, cortante", "kN", gamma * g.v / 1e3, 0.10 * t.wall * height * concrete::fcd(p) / 1e3, false, 0});
            if (g.part == Part::Long || groups.count(g.part))
                out.facts.push_back({name + " como viga-parede", "vão de " + number(g.span, 2) + " m, Mk = " + number(g.m / 1e3, 1) + " kN·m, braço de " + number(z, 2) + " m, " +
                                                                      number(g.area * 1e4, 2) + " cm²: " + std::to_string(g.count) + " φ" + centimetres(g.diameter * 10)});
        }
        // Dois pilares por parede de ponta e, com duas células, mais dois no meio.
        const double total = out.dead + out.live;
        if (t.cells == 2 && t.middlePillars) {
            // Paredes por comprimento, o resto por área; a continuidade das paredes puxaria até 25% a mais para o meio.
            const double walls = c.weight * t.wall * t.height, corner = (total - walls * (4 * r.a + 3 * r.b)) / 8 + walls * (r.a + r.b) / 2;
            out.facts.push_back({"Carga em cada pilar", number(corner / 1e3, 0) + " kN nos cantos e " + number((total / 2 - 2 * corner) / 1e3, 0) + " kN nos do meio"});
        } else out.facts.push_back({"Carga em cada pilar", number(total / 4 / 1e3, 0) + " kN (" + number(out.dead / 4 / 1e3, 0) + " permanentes e " + number(out.live / 4 / 1e3, 0) + " de água e sobrecarga)"});
    } else {
        double most = 0, lowest = 1e30;
        for (std::size_t q = 0; q < r.cases.size(); ++q)
            for (std::size_t i = 0; i < r.panels.size(); ++i)
                for (double s : r.fields[q][i].soil) most = std::max(most, s), lowest = std::min(lowest, s);
        out.checks.push_back({"Tensão no solo", "kPa", most / 1e3, t.bearing / 1e3, false, 1});
        if (lowest < -1) out.notes.push_back("Num dos carregamentos o fundo tende a descolar do solo em parte da área; as molas do modelo não soltam.");
        if (t.groundwater > 0) {
            // Só o peso vazio segura, sem o atrito da terra nas paredes.
            out.checks.push_back({"Segurança à flutuação, vazio", "", (r.concrete) / (kWater * t.groundwater * plan), 1.2, true, 2});
        }
        out.facts.push_back({"Coeficiente do solo kv", number((t.subgrade > 0 ? t.subgrade : 120 * t.bearing) / 1e6, 0) + " MN/m³" + (t.subgrade > 0 ? "" : " (120 × a tensão admissível)")});
    }

    // Barras. Vista 0: corte em pé, pela largura; vista 1: planta das paredes.
    const double cover = c.cover, wx = t.cells * t.lx + (t.cells + 1) * t.wall, wy = t.ly + 2 * t.wall, lid = t.covered ? t.lid : 0;
    View cut, above;
    cut.title = "Corte transversal (na largura)", above.title = "Planta das paredes";
    cut.outlines.push_back({{0, 0}, {wy, 0}, {wy, outer}, {0, outer}});
    if (t.covered) cut.outlines.push_back({{t.wall, t.bottom}, {wy - t.wall, t.bottom}, {wy - t.wall, outer - lid}, {t.wall, outer - lid}});
    else cut.outlines = {{{0, 0}, {wy, 0}, {wy, outer}, {wy - t.wall, outer}, {wy - t.wall, t.bottom}, {t.wall, t.bottom}, {t.wall, outer}, {0, outer}}};
    cut.water.push_back({{t.wall, t.bottom + t.water}, {wy - t.wall, t.bottom + t.water}});
    if (t.place > 0) {
        const double level = t.place == 2 ? t.buried : 0;
        cut.ground.push_back({{-0.6, level}, {0, level}}), cut.ground.push_back({{wy, level}, {wy + 0.6, level}});
    }
    cut.sizes = {{{0, -0.27}, {t.wall, -0.27}, centimetres(t.wall)}, {{t.wall, -0.27}, {wy - t.wall, -0.27}, centimetres(t.ly)}, {{wy - t.wall, -0.27}, {wy, -0.27}, centimetres(t.wall)},
                 {{-0.30, 0}, {-0.30, t.bottom}, centimetres(t.bottom)}, {{-0.30, t.bottom}, {-0.30, outer - lid}, centimetres(t.height)}};
    if (t.covered) cut.sizes.push_back({{-0.30, outer - lid}, {-0.30, outer}, centimetres(lid)});
    above.outlines.push_back({{0, 0}, {wx, 0}, {wx, wy}, {0, wy}});
    for (int cell = 0; cell < t.cells; ++cell) {
        const double x0 = t.wall + cell * (t.lx + t.wall);
        above.outlines.push_back({{x0, t.wall}, {x0 + t.lx, t.wall}, {x0 + t.lx, wy - t.wall}, {x0, wy - t.wall}});
        above.sizes.push_back({{x0, -0.27}, {x0 + t.lx, -0.27}, centimetres(t.lx)});
    }
    above.sizes.push_back({{0, -0.50}, {wx, -0.50}, centimetres(wx)}), above.sizes.push_back({{-0.27, 0}, {-0.27, wy}, centimetres(wy)});
    out.views = {cut, above};
    if (!out.failures.empty()) {
        finish(out);
        return out;
    }

    const auto add = [&](std::string label, const Mesh& mesh, int count, std::vector<Point> shape, int view, std::vector<std::vector<Point>> lines, std::vector<Point> dots = {}) {
        if (!count) return;
        Bar bar;
        bar.label = std::move(label), bar.diameter = mesh.diameter, bar.spacing = mesh.spacing, bar.count = count, bar.length = lengthOf(shape);
        bar.shape = std::move(shape), bar.view = view, bar.lines = std::move(lines), bar.dots = std::move(dots);
        out.bars.push_back(std::move(bar));
    };
    // Dobra nas pontas: o que falta para ancorar depois de atravessar a peça vizinha.
    const auto bend = [&](double phi, double through) {
        return std::ceil(std::max({0.10, 10 * phi, concrete::anchorageLength(p, phi, true) - (through - 2 * cover)}) * 20 - 1e-9) / 20;
    };
    const auto spreadDots = [&](double from, double to, double step, const auto& at) {
        std::vector<Point> dots;
        const int n = countOf(to - from, step);
        for (int i = 0; i < n; ++i) dots.push_back(at(from + (to - from) * i / std::max(1, n - 1)));
        return dots;
    };
    for (auto& [part, g] : groups) {
        const bool wall = part != Part::Bottom && part != Part::Lid, square = t.cells == 1 && std::abs(r.a - r.b) < 1e-6;
        const int copies = part == Part::Long ? (square ? 4 : 2) : part == Part::End ? 2 : 1;
        // Medidas por fora: a barra vai até o cobrimento da peça vizinha.
        const double lu = (part == Part::End || part == Part::Middle ? wy : wx) - 2 * cover, lv = (wall ? outer : wy) - 2 * cover;
        for (std::size_t way = 0; way < 2; ++way)
            for (std::size_t side = 0; side < 2; ++side) {
                const Face& face = g.faces[way][side];
                const double phi = face.mesh.diameter, own = way ? lv : lu, other = way ? lu : lv;
                const double startThick = way && wall ? t.bottom : t.wall, endThick = way && wall ? (t.covered ? lid : 0) : t.wall;
                const double h0 = bend(phi, startThick), h1 = endThick > 0 ? bend(phi, endThick) : std::min(0.10, g.h - 2 * cover);
                std::vector<Point> shape{{0, h0}, {0, 0}, {own, 0}, {own, h1}};
                const std::string direction = way ? wall ? "vertical" : "em Y" : wall ? "horizontal" : "em X";
                const std::string where = wall ? part == Part::Middle ? (side ? "face 2" : "face 1") : side ? "por fora" : "por dentro"
                                               : (part == Part::Bottom) == (side == 0) ? "em cima" : "embaixo";
                std::vector<std::vector<Point>> lines;
                std::vector<Point> dots;
                int view = -1;
                const double off = cover + (way ? 0.012 : 0) + phi / 2;
                // No corte aparecem as paredes ao longo de X, o fundo e a tampa; na planta, as horizontais.
                if (wall && way == 0 && (part == Part::Long || part == Part::End || part == Part::Middle)) {
                    view = 1;
                    const auto lay = [&](double level, bool alongX, double from, double to, double turn, double a, double b) {
                        if (alongX) lines.push_back({{from, level + turn * a}, {from, level}, {to, level}, {to, level + turn * b}});
                        else lines.push_back({{level + turn * a, from}, {level, from}, {level, to}, {level + turn * b, to}});
                    };
                    const double y = side ? off : t.wall - off;
                    if (part == Part::Long) {
                        lay(y, true, cover, wx - cover, 1, h0, h1), lay(wy - y, true, cover, wx - cover, -1, h0, h1);
                        if (square) lay(y, false, cover, wy - cover, 1, h0, h1), lay(wx - y, false, cover, wy - cover, -1, h0, h1);
                    } else if (part == Part::End) {
                        lay(y, false, cover, wy - cover, 1, h0, h1), lay(wx - y, false, cover, wy - cover, -1, h0, h1);
                    } else {
                        const double x = r.a + (side ? off : t.wall - off);
                        lay(x, false, cover, wy - cover, side ? 1 : -1, h0, h1);
                    }
                } else if (part == Part::Long && way == 1) {
                    view = 0;
                    for (const double s : {1.0, -1.0}) {
                        const double x = s > 0 ? (side ? off : t.wall - off) : wy - (side ? off : t.wall - off);
                        lines.push_back({{x + s * h0, cover}, {x, cover}, {x, outer - cover}, {x + (t.covered || side ? s : -s) * h1, outer - cover}});  // sem tampa, dobra para dentro da parede
                    }
                } else if (!wall) {
                    view = 0;
                    const bool upper = (part == Part::Bottom) == (side == 0);
                    const double base = part == Part::Bottom ? 0 : outer - lid, z = base + (upper ? g.h - cover - 0.005 : cover + 0.005) + (way ? 0 : upper ? -0.01 : 0.01);
                    if (way) lines.push_back({{cover, z + (part == Part::Bottom ? h0 : -h0)}, {cover, z}, {wy - cover, z}, {wy - cover, z + (part == Part::Bottom ? h1 : -h1)}});
                    else dots = spreadDots(cover, wy - cover, face.mesh.spacing, [&](double at) { return Point{at, z}; });
                }
                add(g.name + ", " + direction + ", " + where, face.mesh, copies * countOf(other, face.mesh.spacing), std::move(shape), view, std::move(lines), std::move(dots));
                if (!face.extra) continue;
                // Reforço nas pontas presas, com a dobra na peça vizinha.
                const bool both = !(way && wall && !t.covered);
                const double hook = bend(face.extra.diameter, startThick), reach = std::ceil((face.reach + startThick - cover) * 20) / 20;
                const int ends = (both ? 2 : 1) + (part == Part::Long && way == 0 && t.cells == 2 ? 1 : 0);  // sobre a parede do meio, uma barra reta conta como duas pontas
                add(g.name + ", " + direction + ", " + where + ", reforço nas pontas", face.extra, copies * ends * std::max(1, countOf(other, face.extra.spacing) - 1),
                    {{0, hook}, {0, 0}, {reach, 0}}, -1, {});
            }
    }
    for (const auto& g : girders) {
        const bool square = !groups.count(Part::End);
        if (g.part == Part::End && square) continue;
        const int copies = g.part == Part::Long ? (square ? 4 : 2) : g.part == Part::End ? 2 : 1;
        const double length = (g.part == Part::Long ? wx : wy) - 2 * cover, hook = std::max(0.15, 12 * g.diameter);
        std::vector<Point> dots;
        if (g.part == Part::Long)
            for (int i = 0; i < g.count; ++i) {
                const double z = t.bottom / 2 + (i / 2) * 0.06, x = i % 2 ? t.wall - cover - 0.025 : cover + 0.025;
                dots.push_back({x, z}), dots.push_back({wy - x, z});
            }
        add(groups.at(g.part).name + ", viga-parede, embaixo", {g.diameter, 0, 0}, copies * g.count, {{0, hook}, {0, 0}, {length, 0}, {length, hook}}, g.part == Part::Long ? 0 : -1, {}, std::move(dots));
        // Contínua sobre os pilares do meio: a mesma armadura em cima, que fica espalhada na altura.
        if (g.part == Part::Long && t.cells == 2 && t.middlePillars)
            add(groups.at(g.part).name + ", viga-parede, sobre os pilares do meio", {g.diameter, 0, 0}, copies * g.count, {{0, 0}, {std::ceil(r.a * 0.8 * 20) / 20, 0}}, -1, {});
    }
    // Abertura de visita: de cada lado, metade do que ela corta, e uma barra inclinada por canto. Nas duas faces.
    if (t.covered && t.hatch > 0) {
        const Group& lid = groups.at(Part::Lid);
        for (std::size_t way = 0; way < 2; ++way)
            for (std::size_t side = 0; side < 2; ++side) {
                const double cut = lid.faces[way][side].mesh.area * t.hatch;
                Bar around;
                around.diameter = std::max(0.008, lid.faces[way][side].mesh.diameter);
                around.count = 2 * t.cells * std::max(2, static_cast<int>(std::ceil(cut / 2 / concrete::barArea(around.diameter) - 1e-9)));
                around.length = std::ceil((t.hatch + 2 * std::max(concrete::anchorageLength(p, around.diameter, true), 0.30)) * 20 - 1e-9) / 20;
                around.shape = {{0, 0}, {around.length, 0}};
                around.label = std::string("Tampa, reforço da abertura, ") + (way ? "em Y" : "em X") + (side ? ", em cima" : ", embaixo");
                out.bars.push_back(std::move(around));
            }
        Bar corner;
        corner.diameter = 0.010, corner.count = 2 * 4 * t.cells;
        corner.length = std::ceil(2 * std::max(concrete::anchorageLength(p, 0.010, true), 0.40) * 20 - 1e-9) / 20;
        corner.shape = {{0, 0}, {corner.length, 0}}, corner.label = "Tampa, cantos da abertura, inclinadas a 45°, nas duas faces";
        out.bars.push_back(std::move(corner));
        out.notes.push_back("Abertura de visita de " + centimetres(t.hatch) + " cm: ponha-a perto de um canto da célula, a pelo menos " + centimetres(std::max(0.20, t.lid)) + " cm das paredes, com borda erguida de 10 cm contra a água da chuva.");
    } else if (t.covered) {
        out.notes.push_back("Tampa sem abertura de visita: preveja outro acesso para limpeza.");
    }
    if (t.covered && !t.lidJoined) out.notes.push_back("A tampa segura o alto das paredes: mesmo sem engastar, ela tem de estar ligada a elas.");
    out.notes.push_back("Impermeabilização e juntas de concretagem com veda-junta são de projeto próprio. Peça concreto com relação água/cimento baixa.");
    out.notes.push_back(std::string("Cada peça é armada pela pior de todos os carregamentos. ") + (t.place != 0 ? "" : t.wind > 0 ? "O vento de " + number(t.wind / 1e3, 2) + " kN/m² vai para os pilares, com o reservatório cheio e vazio; nas paredes ele é pequeno perto da água." : "Vento no reservatório: informe a pressão para que a força dele vá para os pilares."));
    if (t.place > 0) out.notes.push_back("Recalques desiguais do terreno e a retração presa pelo solo não estão no cálculo.");
    finish(out);
    return out;
}

bool suggestTank(Tank& t, const Concrete& c, const Factors& factors) {
    const auto up = [](double v) { return std::ceil(v * 20 - 1e-6) / 20; };
    double best = 1e300;
    Tank chosen = t;
    int worse = 0;
    // De 15 cm ou 1/17 da altura para cima: mais fina, a parede até passa, mas com aço demais para concretar bem.
    for (double wall = std::max(0.15, up(t.height / 17)); wall <= 0.80 + 1e-9 && worse < 2; wall += 0.05) {
        double here = 1e300;
        for (double bottom = std::max(0.15, wall - 0.05); bottom <= 1.0 + 1e-9; bottom += 0.05) {
            Tank one = t;
            one.wall = wall, one.bottom = bottom;
            if (one.covered) one.lid = std::max(one.lid, std::ceil(std::min(t.lx, t.ly) / 35 * 100 - 1e-6) / 100);
            if (tankWeight(one, 1) * 500 > best) break;
            const WorkDesign d = designTank(one, c, factors);
            if (!d.ok()) continue;
            here = d.volume * 500 + d.steelMass * 10;
            if (here < best) best = here, chosen = one, worse = -1;
            break;  // mais fundo só encarece
        }
        if (best < 1e299) ++worse;
    }
    if (best > 1e299) return false;
    t = chosen;
    return true;
}
}
