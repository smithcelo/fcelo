#include "core/works/Common.h"

#include "core/materials/Material.h"

#include <algorithm>
#include <cmath>

// Consolos curtos (NBR 6118, 22.5, e NBR 9062, 7.3): biela e tirante de 0,5 < a/d <= 1, atrito-
// cisalhamento abaixo disso.
namespace viga::works {
using model::Corbel;

WorkDesign designCorbel(const Corbel& b, const Concrete& c, const Factors& factors) {
    WorkDesign out;
    out.kind = model::WorkKind::Corbel, out.fck = c.fck;
    {
        model::Work check;
        check.data = b, check.cover = c.cover;
        if (auto error = model::workError(check); !error.empty()) {
            out.errors.push_back(std::move(error));
            return out;
        }
    }
    const auto p = paramsOf(c, 0);
    const double cover = c.cover, area = b.reach * (b.height + b.edge) / 2;
    out.volume = area * b.width;
    out.form = 2 * area + b.width * (b.edge + std::hypot(b.reach, b.height - b.edge));
    const double own = area * b.width * c.weight;
    out.dead = b.dead + own, out.live = b.live;
    const double vertical = b.dead + b.live, sideways = b.share ? 0.2 * vertical : b.horizontal;
    // O peso do consolo, que age mais perto do pilar, entra como se estivesse na força.
    const double vd = b.gammaN * (factors.dead * (b.dead + own) + factors.live * b.live);
    const double hd = b.gammaN * (vertical > 0 ? (factors.dead * b.dead + factors.live * b.live) / vertical : factors.live) * sideways;
    const double fyd = std::min(concrete::fyd(p), 435e6), fcd = concrete::fcd(p), a = b.distance;

    struct Tie {
        double phi = 0;
        int loops = 0, layers = 0;
        double d = 0, area = 0, need = 0, fromLoad = 0;
        bool veryShort = false, fits = false;
    };
    // Laços deitados, de duas pernas: até dois na mesma camada (um dentro do outro) e até duas camadas.
    const auto demand = [&](double d) {
        const double ratio = a / d;
        const double friction = 0.8 * vd / (b.joint == 0 ? 1.4 : b.joint == 1 ? 1.0 : 0.6);
        const double truss = (0.1 + ratio) * vd;
        // Nos muito curtos, e onde há junta com o pilar, vale o maior dos dois modelos.
        const bool both = ratio <= 0.5 || b.joint != 0;
        const double pull = both ? std::max(friction, truss) : truss, whole = std::max(both ? friction + hd : 0, truss + 1.2 * hd);
        const double least = 0.04 * c.fck / p.fyk * b.width * d;
        return std::pair{std::max(whole / fyd, least), pull / fyd};
    };
    // O laço também precisa caber: no pilar, para ancorar em gancho, e entre o apoio e a ponta, para dobrar.
    const bool good = b.height <= 0.30;
    const double beyond = b.reach - a - b.plate / 2;
    const auto anchorOf = [&](double phi, double used) {
        return std::max({0.7 * concrete::anchorageLength(p, phi, good) * std::min(1.0, used), 10 * phi, 0.10});
    };
    const auto turnOf = [&](double phi) { return cover + (phi < 0.0199 ? 3.5 : 5.0) * phi; };
    Tie best;
    for (double phi : {0.008, 0.010, 0.0125, 0.016, 0.020, 0.025}) {
        if (b.phi > 0 && std::abs(phi - b.phi) > 1e-6) continue;
        for (int loops = 1; loops <= 4; ++loops) {
            Tie one;
            one.phi = phi, one.loops = loops, one.layers = loops > 2 ? 2 : 1;
            const int abreast = 2 * ((loops + one.layers - 1) / one.layers);
            const double gap = std::max(0.02, phi);
            // A dobra do laço: o pino de dobramento é de 5φ (8φ a partir de φ20).
            const double bend = (phi < 0.0199 ? 5 : 8) * phi, inner = b.width - 2 * cover - 2 * phi * (abreast / 2) - 2 * gap * (abreast / 2 - 1);
            if (inner < bend - 1e-9) continue;
            one.d = b.height - cover - phi / 2 - (one.layers - 1) * (phi + gap) / 2;
            one.veryShort = a / one.d <= 0.5;
            const auto [need, load] = demand(one.d);
            one.need = need, one.fromLoad = load, one.area = 2 * loops * concrete::barArea(phi);
            one.fits = one.area >= need - 1e-12 && anchorOf(phi, need / one.area) <= b.column - cover && turnOf(phi) <= beyond + 1e-9;
            // Entre os que bastam, uma camada só e, depois, menos aço.
            const bool better = !best.loops || (one.fits && !best.fits) ||
                                (one.fits == best.fits && (one.fits ? std::pair{one.layers, one.area} < std::pair{best.layers, best.area}
                                                                    : one.area - one.need > best.area - best.need));
            if (better) best = one;
        }
    }
    if (!best.loops) {
        out.failures.push_back("Os laços do tirante não cabem na largura. Aumente a largura ou use bitola menor.");
        return out;
    }
    const double d = best.d, ratio = a / d, tau = vd / (b.width * d);
    out.facts.push_back({"Força vertical de cálculo", number(vd / 1e3, 1) + " kN (com γn = " + number(b.gammaN, 2) + ")"});
    out.facts.push_back({"Força horizontal de cálculo", number(hd / 1e3, 1) + " kN" + (b.share ? " (20% da vertical)" : "")});
    out.facts.push_back({"Altura útil", centimetres(d) + " cm"});
    out.facts.push_back({"Tipo", ratio > 1 ? "não é consolo" : best.veryShort ? "muito curto (a/d ≤ 0,5): atrito-cisalhamento" : "curto (0,5 < a/d ≤ 1): biela e tirante"});
    out.checks.push_back({"a/d", "", ratio, 1, false, 2});
    if (ratio > 1) {
        out.failures.push_back("Com a > d a peça é uma viga em balanço: aumente a altura ou desenhe-a como barra.");
        finish(out);
        return out;
    }
    out.checks.push_back({"Tirante, área necessária", "cm²", best.need * 1e4, best.area * 1e4, false, 2});
    const double share = best.area / (b.width * d), mechanical = share * fyd / fcd;
    out.checks.push_back({"Tirante, taxa mecânica ω", "", mechanical, 0.15, false, 3});
    const double alpha = 1 - c.fck / 250e6;
    if (best.veryShort) {
        const double limit = std::min({3.0e6 + 0.9 * share * fyd, 0.27 * alpha * fcd, 8e6});
        out.checks.push_back({"Tensão de cisalhamento na face do pilar", "MPa", tau / 1e6, limit / 1e6, false, 2});
    } else {
        // Biela de largura 0,2d, entre a força e a base do consolo na face do pilar, com braço 0,9d.
        const double strut = tau / 0.18 * std::hypot(0.9, ratio);
        out.checks.push_back({"Tensão na biela", "MPa", strut / 1e6, (b.hung ? 0.85 : 1.0) * fcd / 1e6, false, 2});
    }
    out.checks.push_back({"Tensão sob o apoio", "MPa", vd / (b.plate * b.plateWidth) / 1e6, 0.72 * alpha * fcd / 1e6, false, 2});
    out.checks.push_back({"Altura na ponta", "cm", b.edge * 100, d / 2 * 100, true, 1});
    // Do apoio até a ponta cabe a dobra do laço.
    const double phi = best.phi;
    out.checks.push_back({"Do apoio à ponta do consolo", "cm", beyond * 100, turnOf(phi) * 100, true, 1});
    // No pilar, as pontas descem em gancho de 90°.
    const double anchor = anchorOf(phi, best.need / best.area);
    out.checks.push_back({"Ancoragem do tirante no pilar", "cm", anchor * 100, (b.column - cover) * 100, false, 1});

    // Costura: estribos deitados nos 2/3 de d junto ao tirante.
    const double stitch = (best.veryShort ? 0.5 : 0.4) * best.fromLoad, zone = 2 * d / 3;
    Bar hoop;
    for (double q : {0.0063, 0.008, 0.010, 0.0125}) {
        const double step = std::min(0.10, a);
        int n = std::max({static_cast<int>(std::ceil(stitch / (2 * concrete::barArea(q)) - 1e-9)), static_cast<int>(std::ceil(zone / step - 1e-9)), 2});
        if (zone / n < 0.05 - 1e-9 && q < 0.012) continue;
        hoop.diameter = q, hoop.count = n, hoop.spacing = zone / n;
        break;
    }
    out.facts.push_back({"Tirante", number(best.need * 1e4, 2) + " cm² pedidos, " + number(best.area * 1e4, 2) + " cm² em " + std::to_string(best.loops) + " laço(s) φ" + centimetres(phi * 10)});
    out.facts.push_back({"Costura", number(stitch * 1e4, 2) + " cm² pedidos, " + number(2 * hoop.count * concrete::barArea(hoop.diameter) * 1e4, 2) + " cm²"});

    // Vista de lado: x do fundo do pilar para fora, y da base do consolo para cima.
    const double hc = b.column, tip = hc + b.reach, y1 = b.height;
    View side;
    side.title = "Vista de lado";
    side.outlines.push_back({{0, -0.35}, {hc, -0.35}, {hc, 0}, {tip, y1 - b.edge}, {tip, y1}, {hc, y1}, {hc, y1 + 0.35}, {0, y1 + 0.35}});
    side.outlines.push_back({{hc + a - b.plate / 2, y1}, {hc + a + b.plate / 2, y1}, {hc + a + b.plate / 2, y1 + 0.015}, {hc + a - b.plate / 2, y1 + 0.015}});
    side.sizes = {{{0, -0.45}, {hc, -0.45}, centimetres(hc)}, {{hc, -0.45}, {tip, -0.45}, centimetres(b.reach)}, {{hc, y1 + 0.12}, {hc + a, y1 + 0.12}, centimetres(a)},
                  {{tip + 0.25, y1 - b.edge}, {tip + 0.25, y1}, centimetres(b.edge), -1}, {{tip + 0.37, 0}, {tip + 0.37, y1}, centimetres(b.height), -1}};
    out.views.push_back(side);
    View above;
    above.title = "Vista de cima";
    above.outlines.push_back({{0, 0}, {hc, 0}, {hc, b.width}, {0, b.width}});
    above.outlines.push_back({{hc, 0}, {tip, 0}, {tip, b.width}, {hc, b.width}});
    above.sizes = {{{-0.10, 0}, {-0.10, b.width}, centimetres(b.width)}};
    out.views.push_back(above);

    const double hook = std::ceil((12 * phi) * 100) / 100, gap = std::max(0.02, phi);
    for (int i = 0; i < best.loops; ++i) {
        const int layer = best.layers == 2 ? i / 2 : 0, nested = best.layers == 2 ? i % 2 : i;
        const double y = y1 - cover - phi / 2 - layer * (phi + gap), inset = cover + phi / 2 + nested * (phi + gap);
        const double end = tip - inset;
        Bar one;
        one.label = "tirante, laço deitado com as pontas em gancho no pilar", one.diameter = phi, one.count = 1, one.view = 0;
        one.lines = {{{cover + phi / 2, y - hook}, {cover + phi / 2, y}, {end, y}}};
        one.also = 1, one.alsoLines = {{{cover + phi / 2, inset}, {end, inset}, {end, b.width - inset}, {cover + phi / 2, b.width - inset}}};
        one.length = 2 * (end - cover - phi / 2 + hook) + (b.width - 2 * inset);
        // Solta, em planta: as duas pernas e a volta; os ganchos saem do plano.
        one.shape = {{0, 0}, {end - cover, 0}, {end - cover, b.width - 2 * inset}, {0, b.width - 2 * inset}};
        out.bars.push_back(one);
    }
    hoop.label = "costura, estribos deitados em volta do pilar", hoop.view = 0;
    const double first = d - hoop.spacing / 2;
    const auto faceAt = [&](double y) { return tip - (y >= y1 - b.edge ? 0 : (y1 - b.edge - y) / std::max(1e-9, b.height - b.edge) * b.reach); };
    double lengths = 0;
    for (int i = 0; i < hoop.count; ++i) {
        const double y = std::max(cover, first - i * hoop.spacing), x = std::max(hc, faceAt(y) - cover * 1.2);
        hoop.lines.push_back({{cover, y}, {x, y}});
        lengths += 2 * (x - cover) + 2 * (b.width - 2 * cover) + 2 * std::max(0.05, 10 * hoop.diameter);
    }
    hoop.length = lengths / hoop.count;
    hoop.shape = {{0, 0}, {tip - 2 * cover, 0}, {tip - 2 * cover, b.width - 2 * cover}, {0, b.width - 2 * cover}, {0, 0}};
    out.bars.push_back(hoop);
    // Estribos em pé: 0,14% da largura e 20% do tirante.
    const double upright = std::max(0.0014 * b.width * b.reach, 0.2 * best.need);
    Bar stirrup;
    stirrup.diameter = 0.0063, stirrup.view = 0, stirrup.label = "estribos em pé";
    if (upright / (2 * concrete::barArea(0.0063)) > b.reach / 0.07) stirrup.diameter = 0.008;
    stirrup.count = std::max({2, static_cast<int>(std::ceil(upright / (2 * concrete::barArea(stirrup.diameter)) - 1e-9)), static_cast<int>(std::ceil((b.reach - 2 * cover) / 0.15 - 1e-9)) + 1});
    stirrup.spacing = (b.reach - 2 * cover) / std::max(1, stirrup.count - 1);
    double total = 0;
    for (int i = 0; i < stirrup.count; ++i) {
        const double x = hc + cover + i * stirrup.spacing, low = (x - hc) / b.reach * (b.height - b.edge) + cover * 1.2;
        stirrup.lines.push_back({{x, low}, {x, y1 - cover}});
        total += 2 * (y1 - cover - low) + 2 * (b.width - 2 * cover) + 2 * std::max(0.05, 10 * stirrup.diameter);
    }
    stirrup.length = total / stirrup.count;
    stirrup.shape = {{0, 0}, {b.width - 2 * cover, 0}, {b.width - 2 * cover, (b.height + b.edge) / 2 - 2 * cover}, {0, (b.height + b.edge) / 2 - 2 * cover}, {0, 0}};
    out.bars.push_back(stirrup);
    // Acompanha a face inclinada: posiciona a costura e os estribos.
    Bar lower;
    lower.label = "construtiva, na face de baixo", lower.diameter = 0.010, lower.count = 2, lower.view = 0;
    const double slant = std::atan2(b.height - b.edge, b.reach), nx = std::sin(slant), ny = std::cos(slant), off = cover * 1.2 + 0.005;
    const Point foot{hc - nx * off, ny * off}, top{tip - cover, 0};
    const Point turn{top.x, foot.y + (top.x - foot.x) * std::tan(slant)};
    const Point start{std::max(cover, foot.x - 0.30), std::max(-0.33, foot.y - 0.30 * std::tan(slant))};
    lower.lines = {{start, foot, turn, {turn.x, std::max(turn.y, y1 - 2 * cover - phi)}}};
    lower.shape = lower.lines.front(), lower.length = lengthOf(lower.shape);
    out.bars.push_back(lower);

    out.notes.push_back("O pilar precisa ser calculado com a força fora do eixo dele: " + centimetres(a + hc / 2) + " cm até o centro do pilar.");
    if (b.share) out.notes.push_back("Força horizontal de 20% da vertical, por falta de um valor. Com apoio rígido ou soldado ela é maior: informe a de projeto.");
    if (b.joint) out.notes.push_back("Consolo concretado depois do pilar: as barras têm de atravessar a junta já ancoradas, e a junta precisa ser " + std::string(b.joint == 1 ? "rugosa (rugosidade de 5 mm)." : "limpa."));
    if (b.hung) out.notes.push_back("Carga pendurada: a armadura que a suspende até o topo do consolo não está incluída.");
    finish(out);
    return out;
}

bool suggestCorbel(Corbel& b, const Concrete& c, const Factors& factors) {
    double best = 1e300;
    Corbel chosen = b;
    for (double h = 0.20; h <= 2.0; h += 0.05) {
        Corbel one = b;
        one.height = h, one.edge = std::max(0.15, std::ceil(h * 10) / 20);
        one.edge = std::min(one.edge, h);
        const double least = b.distance + b.plate / 2 + c.cover;
        for (double reach = std::ceil(least * 20) / 20; reach <= least + 0.25; reach += 0.05) {
            one.reach = reach;
            const WorkDesign d = designCorbel(one, c, factors);
            if (!d.ok()) continue;
            if (const double cost = d.volume * 500 + d.form * 80 + d.steelMass * 10; cost < best) best = cost, chosen = one;
            break;
        }
    }
    if (best > 1e299) return false;
    b = chosen;
    return true;
}
}
