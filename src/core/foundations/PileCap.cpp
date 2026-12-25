#include "core/foundations/PileCap.h"

#include "core/concrete/Formulas.h"
#include "core/foundations/Parts.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <numbers>

namespace viga::foundations {
namespace {
using namespace parts;
using model::Footing;
using model::StructuralModel;

constexpr double kStrut = 0.95;  // KR: perda de resistência com a carga mantida

// Cargas em cada estaca: bloco rígido, estacas iguais e biarticuladas.
struct Shares {
    double most = -1e300, least = 1e300;
    // Momentos que a disposição não segura (1 estaca, ou 2 na direção transversal), N·m.
    double looseX = 0, looseY = 0;  // excentricidade em X e em Y vezes a normal
};
Shares sharesOf(const Layout& plan, const Case& c, double height, double weight) {
    const Base q = atBase(c, height, weight);
    const double mx = q.n > 0 ? q.n * q.ex : c.reaction[4], my = q.n > 0 ? q.n * q.ey : c.reaction[3];
    double sx = 0, sy = 0;
    for (const auto& p : plan.piles) sx += p[0] * p[0], sy += p[1] * p[1];
    Shares out;
    if (sx < 1e-9) out.looseX = std::abs(mx);
    if (sy < 1e-9) out.looseY = std::abs(my);
    for (const auto& p : plan.piles) {
        const double n = q.n / static_cast<double>(plan.piles.size()) + (sx < 1e-9 ? 0 : mx * p[0] / sx) +
                         (sy < 1e-9 ? 0 : my * p[1] / sy);
        out.most = std::max(out.most, n), out.least = std::min(out.least, n);
    }
    return out;
}

// A combinação de barras mais leve que cabe em "room", com a largura livre de concretagem.
// fits recusa bitolas (ancoragem).
CapBar pick(double area, double room, double least, const std::function<bool(double, double)>& fits, double most = 0.026) {
    CapBar best;
    double lightest = 1e300;
    for (double d : concrete::barDiameters()) {
        if (d < least - 1e-6 || d > most) continue;
        for (int n = std::max(3, static_cast<int>(std::ceil(area / concrete::barArea(d) - 1e-9))); n <= 60; ++n) {
            const double spacing = (room - d) / (n - 1);
            if (spacing - d < std::max(0.03, d)) break;
            const double total = n * concrete::barArea(d);
            if (fits && !fits(d, area / total)) continue;  // mais barras encurtam a ancoragem
            if (total < lightest) lightest = total, best.quantity = n, best.diameter = d, best.spacing = spacing;
            break;
        }
    }
    return best;
}

// Estribos ou malha com espaçamento máximo dado, para uma área por metro.
CapBar pitch(double perMetre, double widest, double length, double least = 0.005) {
    CapBar best;
    double lightest = 1e300;
    for (double d : {0.005, 0.0063, 0.008, 0.010, 0.0125, 0.016}) {
        if (d < least - 1e-6) continue;
        const double s = std::floor(std::min(widest, perMetre > 0 ? concrete::barArea(d) / perMetre : widest) * 200 + 1e-6) / 200;
        if (s < 0.08 - 1e-9) continue;
        const int n = static_cast<int>(std::ceil(length / s - 1e-6)) + 1;
        const double mass = n * concrete::barMass(d);
        if (mass < lightest) lightest = mass, best.quantity = n, best.diameter = d, best.spacing = s;
    }
    return best;
}

double hookOf(double diameter, double height) { return std::min(std::max(12 * diameter, 0.10), height); }
}

double CapBar::mass() const { return quantity * length * concrete::barMass(diameter); }

Struts struts(int piles, double n, double e, double side, double columnArea, double pileArea, double d, double fcd) {
    Struts out;
    const double root2 = std::numbers::sqrt2, root3 = std::numbers::sqrt3;
    // Distância horizontal do eixo da estaca ao ponto do pilar de onde sai a biela.
    double run = 0;
    switch (piles) {
    case 2:
        run = e / 2 - side / 4;
        out.tie = n * (2 * e - side) / (8 * d);
        out.leastDepth = 0.5 * (e - side / 2), out.mostDepth = 0.71 * (e - side / 2);
        out.limitColumn = out.limitPile = 1.4;
        break;
    case 3:
        run = e * root3 / 3 - 0.3 * side;
        out.tie = n * (e * root3 - 0.9 * side) / (9 * d) / root3;  // da direção do centro para os lados
        out.leastDepth = 0.58 * (e - side / 2), out.mostDepth = 0.825 * (e - side / 2);
        out.limitColumn = out.limitPile = 1.75;
        break;
    default:
        run = (2 * e - side) * root2 / 4;
        out.tie = n * (2 * e - side) / (16 * d) * (piles == 5 ? 0.8 : 1.0);
        out.leastDepth = 0.71 * (e - side / 2), out.mostDepth = e - side / 2;
        out.limitColumn = piles == 5 ? 2.6 : 2.1, out.limitPile = 2.1;
    }
    out.slope = d / run;
    const double sine2 = out.slope * out.slope / (1 + out.slope * out.slope);
    out.column = n / (columnArea * sine2);
    out.pile = n / (piles * pileArea * sine2);
    out.limitColumn *= kStrut * fcd, out.limitPile *= kStrut * fcd;
    return out;
}

FootingDesign designCap(const StructuralModel& m, const Footing& f, const Loads& loads) {
    FootingDesign out;
    out.id = f.id, out.node = f.node, out.kind = f.kind;
    const Layout plan = layoutOf(m, f);
    out.column = plan.column, out.ap = plan.ap, out.bp = plan.bp;
    const auto refuse = [&](std::string why) {
        out.errors.push_back(std::move(why));
        return out;
    };
    if (!plan.error.empty()) return refuse(plan.error);
    const auto material = m.materials().find(f.material);
    if (material == m.materials().end() || material->second.strengthCompression < 20e6 - 1 ||
        material->second.strengthCompression > concrete::kMaxFck + 1)
        return refuse("Escolha um concreto de C20 a C50 para o bloco.");
    if (loads.soil.empty() || loads.ultimate.empty()) return refuse("Sem resultados: calcule a estrutura (F5).");
    if (f.depth < f.h - 1e-9)
        return refuse("A profundidade da base (" + cm(f.depth) + ") é menor que a altura do bloco (" + cm(f.h) + ").");
    concrete::Params p;
    p.fck = out.fck = material->second.strengthCompression;
    p.cover = f.cover;
    const double unit = material->second.unitWeight > 0 ? material->second.unitWeight : 25e3;
    out.volume = plan.volume, out.self = plan.volume * unit;
    out.backfill = std::max(0.0, plan.area - plan.ap * plan.bp) * (f.depth - f.h) * f.soilWeight;
    const double weight = out.self + out.backfill;
    const bool many = f.piles > 1;
    if (many && f.pileSpacing < 2.5 * f.pileDiameter - 1e-9)
        out.failures.push_back("Estacas a menos de 2,5 diâmetros entre eixos (3 nas moldadas no local).");

    // Cargas de serviço nas estacas.
    const double slack = 0.1 * f.pileDiameter;  // excentricidade de execução que a NBR 6122 tolera
    const std::size_t count = plan.piles.size();
    out.pilePeak = -1e300, out.pileLowest = 1e300;
    bool looseX = false, looseY = false;
    std::vector<Case> soil = loads.soil, ultimate = loads.ultimate;
    soil.insert(soil.end(), loads.extraSoil.begin(), loads.extraSoil.end());
    ultimate.insert(ultimate.end(), loads.extraUltimate.begin(), loads.extraUltimate.end());
    for (std::size_t i = 0; i < soil.size(); ++i) {
        const Case& c = soil[i];
        const Shares q = sharesOf(plan, c, f.h, weight);
        if (q.most > out.pilePeak) out.pilePeak = q.most, out.soilCase = c.name, out.n = c.reaction[2] + weight;
        out.pileLowest = std::min(out.pileLowest, q.least);
        const double n = std::max(c.reaction[2], 1.0);
        looseX = looseX || q.looseX > n * slack, looseY = looseY || q.looseY > n * slack;
        if (i < loads.soil.size()) out.sliders.push_back({c.reaction[2] + weight, c.reaction[0], c.reaction[1]});
    }
    if (out.pilePeak > f.pileLoad * (1 + 1e-6))
        out.failures.push_back("Estaca com " + fixed(out.pilePeak / 1000, 0) + " kN, acima da carga admissível (" +
                               fixed(f.pileLoad / 1000, 0) + " kN). Use mais estacas ou outras de maior capacidade.");
    if (out.pileLowest < -1)
        out.failures.push_back("Estaca tracionada em alguma combinação (" + fixed(-out.pileLowest / 1000, 0) +
                               " kN): o programa não verifica estaca à tração.");
    for (const auto& [loose, name] : {std::pair{looseX, "X"}, std::pair{looseY, "Y"}})
        if (loose)
            out.failures.push_back(std::string("As estacas não seguram o momento na direção ") + name +
                                   ": ponha uma viga baldrame nessa direção e solte o giro do apoio (o cálculo passa o momento "
                                   "para ela), gire o bloco ou use mais estacas.");

    // Bielas e tirantes: todas as estacas com a carga da mais carregada.
    double worst = -1e300;
    for (const Case& c : ultimate) {
        const Shares q = sharesOf(plan, c, f.h, 0);
        if (q.most > worst) worst = q.most, out.tauCase = c.name;
    }
    out.pileUltimate = worst;
    if (!(worst > 0)) return refuse("O pilar não comprime o bloco.");
    const double nd = worst * static_cast<double>(count);
    const double fyd = concrete::fyd(p), fcd = concrete::fcd(p);
    const double pileArea = std::numbers::pi * f.pileDiameter * f.pileDiameter / 4;
    // As barras de baixo se apoiam no topo das estacas.
    const double under = std::max(f.pileEmbed, f.cover);
    out.depth = f.h - under - 0.01;
    out.starter = loads.starter > 0 ? loads.starter : 0.0125;
    if (loads.starter <= 0) out.notes.push_back("O pilar ainda não foi detalhado: a altura foi conferida para arranques de 12,5 mm.");
    out.anchorage = concrete::anchorageLength(p, out.starter, true);
    out.reach = out.depth;
    if (out.depth < out.anchorage - 1e-6)
        out.failures.push_back("Altura insuficiente para ancorar os arranques de " + fixed(out.starter * 1000, 1) +
                               " mm: a altura útil precisa de " + cm(out.anchorage) + ".");
    const double inside = f.h - under - f.cover;  // altura livre para as dobras
    double width = 0, depthY = 0;
    for (const auto& q : plan.outline) width = std::max(width, 2 * std::abs(q[0])), depthY = std::max(depthY, 2 * std::abs(q[1]));
    const auto add = [&](CapBar bar, double straight, double hook) {
        bar.straight = straight, bar.hook = hook, bar.length = straight + 2 * hook;
        if (bar.quantity) out.bars.push_back(bar);
        return bar.quantity > 0;
    };
    const auto closed = [&](CapBar bar, double side0, double side1) {
        bar.side0 = side0, bar.side1 = side1;
        bar.hook = std::max(10 * bar.diameter, 0.07);
        bar.length = 2 * (side0 + side1) + 2 * bar.hook;
        if (bar.quantity) out.bars.push_back(bar);
    };
    bool fits = true;

    if (!many) {
        // Uma estaca: estribos horizontais contra o fendilhamento, 25% da carga.
        out.leastDepth = 1.2 * f.pileDiameter, out.mostDepth = 3 * f.pileDiameter;
        if (out.depth < out.leastDepth - 1e-6)
            out.failures.push_back("Altura útil de " + cm(out.depth) + ", menor que 1,2 vez o diâmetro da estaca (" +
                                   cm(out.leastDepth) + ").");
        out.tie = 0.25 * nd, out.tieSteel = out.tie / fyd;
        const double clear = width - 2 * f.cover;
        // Cada estribo corta o plano de fendilhamento duas vezes.
        CapBar hoop = pitch(out.tieSteel / 2 / out.depth, 0.15, inside, 0.0063);
        hoop.use = CapUse::Skin, hoop.place = "estribos horizontais";
        closed(hoop, clear, clear);
        for (const char* way : {"paralelos a X", "paralelos a Y"}) {
            CapBar cage = pitch(0, 0.15, clear, 0.0063);
            cage.use = CapUse::Stirrup, cage.place = std::string("estribos verticais ") + way;
            closed(cage, clear, inside);
        }
        out.notes.push_back("Bloco de uma estaca: precisa de vigas baldrame nas duas direções para segurar a excentricidade de "
                            "execução.");
    } else {
        const double e = f.piles == 5 ? f.pileSpacing * std::numbers::sqrt2 : f.pileSpacing;
        const bool alongY = f.turned;  // a direção das duas estacas
        const double side = f.piles == 2 ? (alongY ? plan.bp : plan.ap) : std::sqrt(plan.ap * plan.bp);
        const auto s = struts(f.piles, nd, e, side, plan.ap * plan.bp, pileArea, out.depth, fcd);
        out.leastDepth = s.leastDepth, out.mostDepth = s.mostDepth;
        out.strutColumn = s.column, out.strutPile = s.pile, out.limitColumn = s.limitColumn, out.limitPile = s.limitPile;
        out.tie = s.tie;
        if (out.depth < s.leastDepth - 1e-6)
            out.failures.push_back("Bielas com menos de 45°: a altura útil precisa de " + cm(s.leastDepth) + " (tem " +
                                   cm(out.depth) + ").");
        if (out.depth > s.mostDepth + 1e-6)
            out.notes.push_back("Bielas com mais de 55°, fora da faixa ensaiada por Blévot: a armadura foi calculada com a "
                                "altura útil de " + cm(s.mostDepth) + ".");
        // Acima de 55° o braço não cresce mais.
        const double arm = std::min(out.depth, s.mostDepth);
        out.tie = s.tie * out.depth / arm;
        for (const auto& [stress, limit, where] : {std::tuple{s.column, s.limitColumn, "ao pilar"}, std::tuple{s.pile, s.limitPile, "à estaca"}})
            if (stress > limit * (1 + 1e-6))
                out.failures.push_back(std::string("Biela junto ") + where + " com " + fixed(stress / 1e6, 1) + " MPa, acima de " +
                                       fixed(limit / 1e6, 1) + " MPa: aumente a altura, o fck ou a seção.");
        out.tieSteel = (f.piles == 2 ? 1.15 : 1.0) * out.tie / fyd;

        // Tirantes: sobre as estacas, ancorados a partir da face de dentro delas.
        // No bloco de 3, a faixa fica na largura da estaca e as barras param antes do canto cortado.
        double over = f.pileDiameter / 2 + f.pileMargin - f.cover;
        if (f.piles == 3) over = std::min(over, (over - f.pileDiameter / 4) / std::cos(std::numbers::pi / 6));
        const double anchor = f.pileDiameter / 2 + over;
        const auto anchored = [&](double d, double used) {
            return std::max({0.7 * concrete::anchorageLength(p, d, true) * used, 10 * d, 0.10}) <= anchor + 1e-9;
        };
        const double band = f.piles == 2 ? (alongY ? width : depthY) - 2 * f.cover : f.piles == 3 ? f.pileDiameter
                            : f.pileDiameter + std::min(f.pileMargin, 0.15) - f.cover;
        CapBar tie = pick(out.tieSteel, band, std::max(0.010, f.phi), anchored, f.phi > 0 ? f.phi + 1e-6 : 0.026);
        tie.use = CapUse::Tie;
        const double straight = e + 2 * over;
        if (!tie.quantity) {
            fits = false;
            out.failures.push_back("Os tirantes não cabem ou não ancoram sobre as estacas: aumente a folga até a face do bloco, a "
                                   "altura ou mude a bitola.");
        }
        const double hook = hookOf(tie.diameter, inside);
        // Quatro barras de borda (ou três): cada lado tem as suas.
        const int sides = f.piles == 2 ? 1 : f.piles == 3 ? 3 : 4;
        if (f.piles == 2) tie.place = std::string("tirante, paralelas a ") + (alongY ? "Y" : "X");
        else tie.place = "tirantes, sobre as estacas em cada um dos " + std::to_string(sides) + " lados";
        const int perSide = tie.quantity;
        tie.quantity *= sides;
        add(tie, straight, hook);

        const double upper = 0.2 * out.tieSteel;
        if (f.piles == 2) {
            const double breadth = alongY ? width : depthY, extent = alongY ? depthY : width;
            CapBar top = pick(upper, breadth - 2 * f.cover, 0.008, {}, 0.0126);
            top.use = CapUse::Top, top.place = "em cima";
            add(top, extent - 2 * f.cover, std::min(0.15, inside));
            // Pele e estribos: 0,075% da largura em cada face, nas duas direções.
            const double face = 0.00075 * breadth;
            CapBar skin = pitch(face, std::min(0.20, std::max(out.depth / 3, 0.08)), inside);
            skin.use = CapUse::Skin, skin.place = "estribos horizontais (pele)";
            closed(skin, width - 2 * f.cover, depthY - 2 * f.cover);
            CapBar cage = pitch(face, 0.15, extent - 2 * f.cover);
            cage.use = CapUse::Stirrup, cage.place = "estribos verticais, ao longo do bloco";
            closed(cage, breadth - 2 * f.cover, inside);
        } else {
            // Malha entre os tirantes, dobrada até em cima: faz também a suspensão.
            const double hang = nd / (1.5 * f.piles * fyd) / sides;
            const double net = std::max((f.piles == 3 ? 0.20 : 0.25) * out.tieSteel, hang);
            for (int k = 0; k < 2; ++k) {
                const double breadth = (k ? width : depthY) - 2 * f.cover, extent = (k ? depthY : width) - 2 * f.cover;
                CapBar mesh = pitch(net / breadth, 0.20, breadth, 0.0063);
                mesh.use = CapUse::Mesh, mesh.place = std::string("malha de baixo com pontas até em cima, paralelas a ") + (k ? "Y" : "X");
                fits = add(mesh, extent, inside) && fits;
                CapBar top = pitch(upper / breadth, 0.20, breadth, 0.0063);
                top.use = CapUse::Top, top.place = std::string("malha de cima, paralelas a ") + (k ? "Y" : "X");
                fits = add(top, extent, 0.10) && fits;
            }
            // Pele: um oitavo de toda a armadura principal em cada face.
            const double face = sides * perSide * concrete::barArea(tie.diameter) / 8;
            CapBar skin = pitch(face / std::max(inside, 0.2), std::min(0.20, std::max(out.depth / 3, 0.08)), inside, 0.0063);
            skin.use = CapUse::Skin, skin.place = "estribos horizontais (pele)";
            double around = 0;
            for (std::size_t i = 0; i < plan.outline.size(); ++i) {
                const auto &a = plan.outline[i], &b = plan.outline[(i + 1) % plan.outline.size()];
                around += std::hypot(b[0] - a[0], b[1] - a[1]);
            }
            skin.hook = std::max(10 * skin.diameter, 0.07);
            if (f.piles == 3) skin.straight = around - 2 * std::numbers::pi * f.cover, skin.length = skin.straight + 2 * skin.hook;
            else skin.side0 = width - 2 * f.cover, skin.side1 = depthY - 2 * f.cover, skin.length = 2 * (skin.side0 + skin.side1) + 2 * skin.hook;
            if (skin.quantity) out.bars.push_back(skin);
            else fits = false;
            if (!fits && tie.quantity) out.failures.push_back("Alguma armadura secundária não cabe com espaçamento de 8 cm ou mais: aumente o bloco.");
        }
        if (f.piles == 5) out.notes.push_back("Bloco de cinco estacas: uma no centro, com um quinto da carga.");
    }
    for (const auto& bar : out.bars) out.steelMass += bar.mass();
    std::string near;
    for (int id : overlapping(m, f)) near += (near.empty() ? "" : ", ") + nameOf(m.footings().at(id));
    if (!near.empty()) out.failures.push_back("Sobrepõe " + near + ": o programa não junta blocos.");
    out.notes.push_back("Método das bielas de Blévot, com todas as estacas na carga da mais carregada. A força horizontal nas "
                        "estacas, o recalque e a própria estaca não são verificados.");
    return out;
}

std::optional<Footing> sizeCap(const StructuralModel& m, Footing f, const Loads& loads, std::string* error) {
    const auto fail = [&](const std::string& why) -> std::optional<Footing> {
        if (error) *error = why;
        return std::nullopt;
    };
    if (const auto why = checkNode(m, f.node); !why.empty()) return fail(why);
    if (loads.soil.empty()) return fail("Sem resultados: calcule a estrutura (F5).");
    const double depth = f.depth;
    f.pileSpacing = std::max(f.pileSpacing, 2.5 * f.pileDiameter);
    std::string why;
    // O menor número de estacas que atende; com duas, no melhor sentido.
    const int first = f.piles ? f.piles : 1, final = f.piles ? f.piles : 5;  // 0: o programa escolhe
    for (int piles = first; piles <= final; ++piles)
        for (const bool turned : {false, true}) {
            if (turned && (piles == 1 || piles > 3)) continue;
            f.piles = piles, f.turned = turned;
            for (f.h = 0.40; f.h <= 3.0 + 1e-9; f.h += kStep) {
                f.depth = std::max(depth, f.h);
                const auto d = designCap(m, f, loads);
                if (!d.errors.empty()) return fail(d.errors.front());
                if (d.failures.empty()) return f;
                why = d.failures.front();
                // Mais altura não resolve carga nem momento nas estacas.
                if (d.pilePeak > f.pileLoad || d.pileLowest < -1 || why.find("momento na direção") != std::string::npos) break;
            }
        }
    return fail((final == 5 ? "Nenhum bloco de até 5 estacas atende. No último: " : "O bloco com este número de estacas não atende: ") + why);
}
}
