#include "core/slabs/SlabDesign.h"

#include "core/concrete/Formulas.h"
#include "core/slabs/MeshDesign.h"

#include <algorithm>
#include <atomic>
#include <future>
#include <thread>
#include <cmath>
#include <map>

namespace viga::slabs {
const std::vector<double>& slabDiameters() {
    static const std::vector<double> all = {0.005, 0.0063, 0.008, 0.010, 0.0125};
    return all;
}

// Inércia equivalente de Branson para uma faixa de 1 m.
double crackingFactor(double h, double d, double fck, double modulus, double moment, double area) {
    constexpr double kEs = 210e9;
    const double fct = concrete::fctm(fck);
    const double mr = fct * h * h / 4;  // α = 1,5: Mr = 1,5 fct Ic / (h/2)
    if (!(moment > mr) || !(area > 0) || !(modulus > 0)) return 1;
    const double ic = h * h * h / 12, ratio = kEs / modulus;
    const double x = ratio * area * (std::sqrt(1 + 2 * d / (ratio * area)) - 1);
    const double second = x * x * x / 3 + ratio * area * (d - x) * (d - x);
    const double part = std::pow(mr / moment, 3);
    const double equivalent = std::min(ic, part * ic + (1 - part) * second);
    return ic / equivalent;
}

double plainShear(const concrete::Params& p, double d, double ratio) {
    return 0.25 * concrete::fctd(p) * std::max(1.6 - d, 1.0) * (1.2 + 40 * std::min(ratio, 0.02)) * d;
}

SupportMoment supportMoment(const std::vector<double>& at, const std::vector<double>& value, const std::vector<double>& ends,
                            double h, double span, const concrete::Params& p, double d) {
    SupportMoment out;
    for (double v : value) out.moment = std::max(out.moment, v);
    if (ends.empty() || at.size() < 2 || !(out.moment > 0)) return out;
    // Integral do momento desde o começo do apoio, linear entre os pontos da malha.
    std::vector<double> sum(at.size(), 0);
    for (std::size_t i = 1; i < at.size(); ++i) sum[i] = sum[i - 1] + (value[i] + value[i - 1]) / 2 * (at[i] - at[i - 1]);
    const auto until = [&](double t) {
        const auto i = std::clamp<std::ptrdiff_t>(std::upper_bound(at.begin(), at.end(), t) - at.begin(), 1, static_cast<std::ptrdiff_t>(at.size()) - 1);
        const auto k = static_cast<std::size_t>(i);
        const double u = t - at[k - 1], length = at[k] - at[k - 1];
        return sum[k - 1] + u * (value[k - 1] + (value[k] - value[k - 1]) * u / length / 2);
    };
    const double length = at.back() - at.front();
    const auto average = [&](double width) {
        if (width >= length) return std::max(0.0, sum.back() / length);
        const int steps = std::max(1, static_cast<int>(std::ceil((length - width) / 0.02)));
        double best = 0;
        for (int i = 0; i <= steps; ++i) {
            const double a = at.front() + (length - width) * i / steps;
            best = std::max(best, (until(a + width) - until(a)) / width);
        }
        return best;
    };
    // Largura permitida para a profundidade da linha neutra que o momento exige.
    const double tight = std::min(3 * h, span / 10), medium = std::min(5 * h, span / 5), wide = span / 4, least = 2 * h;
    const auto allowed = [&](double moment) {
        const double area = d > 0 ? concrete::requiredSteel(p, 1.0, d, 1.4 * moment) : -1;
        if (area < 0) return std::max(least, tight);
        const double x = area * concrete::fyd(p) / (0.8 * concrete::blockStress(p) * d);
        const double w = x <= 0.25   ? wide
                         : x <= 0.30 ? wide + (medium - wide) * (x - 0.25) / 0.05
                                     : medium + (tight - medium) * std::min(1.0, (x - 0.30) / 0.15);
        return std::max(least, w);
    };
    out.width = std::max(least, wide);
    double mean = average(out.width);
    while (out.width > least + 1e-9 && out.width > allowed(mean) + 1e-9) {
        out.width = std::max(least, out.width - 0.02);
        mean = average(out.width);
    }
    out.moment = std::max(mean, 0.6 * average(least));
    for (std::size_t i = 0; i < at.size(); ++i)
        if (std::none_of(ends.begin(), ends.end(), [&](double e) { return std::abs(at[i] - e) < out.width / 2 - 1e-9; }))
            out.moment = std::max(out.moment, value[i]);
    // Também na divisa da faixa, entre dois pontos da malha.
    for (const double e : ends)
        for (const double t : {e - out.width / 2, e + out.width / 2}) {
            if (t < at.front() || t > at.back() || std::any_of(ends.begin(), ends.end(), [&](double o) { return std::abs(t - o) < out.width / 2 - 1e-9; })) continue;
            const auto k = static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(std::upper_bound(at.begin(), at.end(), t) - at.begin(), 1, static_cast<std::ptrdiff_t>(at.size()) - 1));
            out.moment = std::max(out.moment, value[k - 1] + (value[k] - value[k - 1]) * (t - at[k - 1]) / (at[k] - at[k - 1]));
        }
    return out;
}

namespace {
using model::StructuralModel;

constexpr double kGammaF = 1.4, kCreep = 1.32;

std::string fixed(double value, int places) {
    char text[64];
    std::snprintf(text, sizeof text, "%.*f", places, value);
    std::string out = text;
    std::replace(out.begin(), out.end(), '.', ',');
    return out;
}

// Taxa mínima de flexão (NBR 6118, tabela 17.3, usada nas lajes em 19.3.3.2).
double minimumSlabRatio(double fck) { return concrete::minimumRatio(fck); }

}

double slabConcrete(const StructuralModel& m, const model::Slab& slab) {
    const double fck = m.materials().at(slab.material).strengthCompression;
    return fck >= 20e6 - 1 && fck <= concrete::kMaxFck + 1 ? fck : 25e6;
}

double topHook(const model::Slab& slab) { return slab.ribbed() ? 0 : std::max(0.0, slab.thickness - 2 * slab.cover); }

// Bitola e espaçamento (múltiplo de 0,5 cm, de 8 cm até o máximo).
SlabSteel chooseBars(SlabSteel out, double forced, double h) {
    const double widest = std::min(0.20, 2 * h);
    // Bitolas de laje; a de 5 mm é calculada como CA-50, a favor da segurança.
    for (double phi : slabDiameters()) {
        if (forced > 0 && std::abs(phi - forced) > 1e-6) continue;
        if (phi > h / 8 + 1e-9) break;
        const double wanted = concrete::barArea(phi) / out.required;
        const double spacing = std::floor(std::min(wanted, widest) * 200 + 1e-6) / 200;
        out.diameter = phi;
        if (spacing < 0.08 - 1e-9) continue;
        out.spacing = spacing;
        out.provided = concrete::barArea(phi) / spacing;
        break;
    }
    return out;
}

SlabSteel chooseColumnBars(SlabSteel out, double forced, double h) {
    for (double phi : {0.008, 0.010, 0.0125, 0.016, 0.020}) {
        if (forced > 0 && phi < forced - 1e-6) continue;
        if (phi > h / 8 + 1e-9) break;
        const double spacing = std::floor(std::min(concrete::barArea(phi) / out.required, 0.20) * 200 + 1e-6) / 200;
        out.diameter = phi;
        if (spacing < 0.08 - 1e-9) continue;
        out.spacing = spacing;
        out.provided = concrete::barArea(phi) / spacing;
        break;
    }
    return out;
}

namespace {
// Pontos deste lado em que termina uma viga: o canto de uma laje no meio do lado de outra.
std::vector<double> beamEnds(const std::vector<Rect>& floor, const Rect& r, int edge) {
    std::vector<double> out;
    const Side s = side(r, edge);
    const auto on = [&](const Rect& o, double t) {  // o ponto t desta linha está no meio de um lado de o?
        for (int e = s.alongX ? 0 : 1; e < 4; e += 2) {
            const Side f = side(o, e);
            if (std::abs(f.at - s.at) < 1e-4 && t > f.from + 1e-4 && t < f.to - 1e-4) return true;
        }
        return false;
    };
    for (const Rect& o : floor)
        for (int e = s.alongX ? 0 : 1; e < 4; e += 2) {
            const Side f = side(o, e);
            if (std::abs(f.at - s.at) > 1e-4) continue;
            for (double t : {f.from, f.to})
                if (t > s.from - 1e-4 && t < s.to + 1e-4 && std::any_of(floor.begin(), floor.end(), [&](const Rect& q) { return on(q, t); }))
                    out.push_back(t);
        }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end(), [](double a, double b) { return b - a < 1e-4; }), out.end());
    return out;
}

// Momentos negativos dos quatro lados.
void topMoments(SlabDesign& out, const model::Slab& slab, const std::vector<Rect>& floor) {
    const PlateField& f = out.field;
    concrete::Params p;
    p.fck = out.fck, p.cover = slab.cover;
    const double phi = slab.phi > 0 ? slab.phi : 0.008;
    for (int edge = 0; edge < 4; ++edge) {
        const bool alongX = edge % 2 == 0;
        std::vector<double> at, value;
        for (int k = 0; k <= (alongX ? f.nx : f.ny); ++k) {
            const PlatePoint& q = alongX ? f.at(k, edge == 0 ? 0 : f.ny) : f.at(edge == 1 ? f.nx : 0, k);
            at.push_back(alongX ? q.x : q.y), value.push_back(std::max(0.0, alongX ? -q.my[0] : -q.mx[0]));
        }
        const auto e = static_cast<std::size_t>(edge);
        const double d = slab.ribbed() ? 0 : slab.thickness - slab.cover - (alongX ? 1.5 : 0.5) * phi;
        const auto ends = out.continuous[e] ? beamEnds(floor, out.rect, edge) : std::vector<double>{};
        const SupportMoment top = supportMoment(at, value, ends, slab.thickness, std::min(out.rect.lx(), out.rect.ly()), p, d);
        out.top[e] = std::max(0.0, top.moment), out.averaged[e] = top.width;
    }
}

void design(const StructuralModel& m, const model::Slab& slab, SlabDesign& out, bool edgeSteel) {
    const auto& material = m.materials().at(slab.material);
    concrete::Params p;
    p.fck = out.fck;
    p.cover = slab.cover;
    const double h = slab.thickness;
    const Rect& r = out.rect;
    const double shortest = std::min(r.lx(), r.ly()), longest = std::max(r.lx(), r.ly());

    // Momentos característicos no contorno e no interior (Wood-Armer).
    const PlateField& f = out.field;
    for (int j = 0; j <= f.ny; ++j)
        for (int i = 0; i <= f.nx; ++i) {
            const PlatePoint& q = f.at(i, j);
            const double twist = std::abs(q.mxy[0]);
            const bool boundary = i == 0 || j == 0 || i == f.nx || j == f.ny;
            if (!boundary) {
                out.mxBottom = std::max(out.mxBottom, q.mx[0] + twist);
                out.myBottom = std::max(out.myBottom, q.my[0] + twist);
            }
        }
    const RibWays ways = ribWays(slab, r);
    const bool one = ways.one();  // biapoiada
    // Torção nos cantos em que os dois lados são simplesmente apoiados.
    const bool corners[4] = {!one && !out.continuous[0] && !out.continuous[3], !one && !out.continuous[0] && !out.continuous[1],
                             !one && !out.continuous[2] && !out.continuous[1], !one && !out.continuous[2] && !out.continuous[3]};
    const int cornerAt[4][2] = {{0, 0}, {f.nx, 0}, {f.nx, f.ny}, {0, f.ny}};
    for (int c = 0; c < 4; ++c)
        if (corners[c]) out.corner = std::max(out.corner, std::abs(f.at(cornerAt[c][0], cornerAt[c][1]).mxy[0]));

    // Armaduras. A de x fica por fora (d maior).
    const double phiGuess = slab.phi > 0 ? slab.phi : 0.008;
    const double outer = h - slab.cover - phiGuess / 2, inside = h - slab.cover - 1.5 * phiGuess;
    const bool outerX = !one || ways.x;  // na biapoiada, por fora vão as barras do vão
    const double dx = outerX ? outer : inside, dy = outerX ? inside : outer;
    out.d = outer;
    if (!(inside > 0.02)) {
        out.errors.push_back("Laje fina demais para o cobrimento escolhido.");
        return;
    }
    const double rho = minimumSlabRatio(out.fck);
    const auto add = [&](SlabFace face, int edge, double moment, double d, double least) {
        SlabSteel s;
        s.face = face;
        s.edge = edge;
        s.md = kGammaF * moment;
        double area = concrete::requiredSteel(p, 1.0, d, s.md);
        if (area < 0) {
            out.failures.push_back("Momento alto demais para a espessura (x/d > 0,45): aumente h ou o fck.");
            area = concrete::requiredSteel(p, 1.0, d, s.md * 0.5);
            if (area < 0) area = 0.02 * d;
        }
        s.required = std::max(area, least * h);
        s = chooseBars(s, slab.phi, h);
        if (!s.enough())
            out.failures.push_back("Armadura não cabe (bitola até h/8 e 12,5 mm, espaçamento de 8 cm no mínimo): "
                                   "aumente a espessura ou troque a bitola.");
        return s;
    };
    const double inner = 0.10;  // além dos eixos das vigas, para ancorar
    const auto place = [&](SlabSteel s, double across, double length) {
        if (s.enough()) {
            s.bars = static_cast<int>(std::floor((across - 0.10) / s.spacing + 1e-6)) + 1;
            s.length = length;
            s.mass = s.bars * s.length * concrete::barMass(s.diameter);
        }
        out.steel.push_back(s);
    };
    if (!one) {
        place(add(SlabFace::BottomX, -1, out.mxBottom, dx, 0.67 * rho), r.ly(), r.lx() + inner);
        place(add(SlabFace::BottomY, -1, out.myBottom, dy, 0.67 * rho), r.lx(), r.ly() + inner);
    } else {
        // Numa direção (tabela 19.1): ρmin no vão; na outra, 20% dela, 0,9 cm²/m e metade do ρmin, a
        // cada 33 cm no máximo.
        const SlabSteel main = add(ways.x ? SlabFace::BottomX : SlabFace::BottomY, -1, ways.x ? out.mxBottom : out.myBottom, outer, rho);
        SlabSteel cross;
        cross.face = ways.x ? SlabFace::BottomY : SlabFace::BottomX;
        cross.required = std::max({0.2 * main.provided, 0.9e-4, 0.5 * rho * h});
        for (double phi : slabDiameters()) {
            cross.diameter = phi;
            cross.spacing = std::floor(std::min(0.33, concrete::barArea(phi) / cross.required) * 200 + 1e-6) / 200;
            if (cross.spacing >= 0.15) break;
        }
        cross.provided = concrete::barArea(cross.diameter) / cross.spacing;
        const SlabSteel &alongX = ways.x ? main : cross, &alongY = ways.x ? cross : main;
        place(alongX, r.ly(), r.lx() + inner);
        place(alongY, r.lx(), r.ly() + inner);
    }
    const double hook = std::max(0.0, h - 2 * slab.cover);
    for (int edge = 0; edge < 4; ++edge) {
        const bool alongX = edge % 2 == 0;
        if (!out.continuous[static_cast<std::size_t>(edge)]) {
            // Borda (19.3.3.2) ou vizinha nervurada que não conta com a continuidade: só o mínimo.
            const bool beside = neighbour(m, slab, edge);
            // Na biapoiada, sobre os apoios, um quarto do momento do vão entre lajes e 15% na borda, contra
            // fissuras (a proporção do Eurocódigo 2, 9.3.1.2).
            const bool bears = one && (alongX ? ways.y : ways.x);
            const double part = bears ? (beside ? 0.25 : 0.15) * (ways.x ? out.mxBottom : out.myBottom) : 0;
            const double reach = bears ? (ways.x ? r.lx() : r.ly()) : shortest;
            if (beside || edgeSteel)
                place(add(SlabFace::Top, edge, part, alongX ? dy : dx, 0.67 * rho), alongX ? r.lx() : r.ly(), (beside ? 0.25 : 0.15) * reach + hook);
            continue;
        }
        // Um quarto do menor vão para cada lado do apoio; aqui entra a metade desta laje.
        place(add(SlabFace::Top, edge, out.top[static_cast<std::size_t>(edge)], alongX ? dy : dx, rho),
              alongX ? r.lx() : r.ly(), 0.25 * shortest + hook);
    }
    if (corners[0] || corners[1] || corners[2] || corners[3]) {
        SlabSteel s = add(SlabFace::Corner, -1, out.corner, dy, 0.67 * rho);
        if (s.enough()) {
            // Malha em cima, nas duas direções, em um quinto do vão a partir de cada canto.
            const double side = 0.2 * shortest;
            const int count = static_cast<int>(std::floor(side / s.spacing + 1e-6)) + 1;
            const int number = static_cast<int>(std::count(corners, corners + 4, true));
            s.bars = 2 * count * number;
            s.length = side + hook;
            s.mass = s.bars * s.length * concrete::barMass(s.diameter);
        }
        out.steel.push_back(s);
    }
    for (const auto& s : out.steel) out.steelMass += s.mass;
    std::sort(out.failures.begin(), out.failures.end());
    out.failures.erase(std::unique(out.failures.begin(), out.failures.end()), out.failures.end());

    // Cortante sem armadura (19.4.1), com a maior faixa das charneiras.
    double widest = 0;
    for (int edge = 0; edge < 4; ++edge) {
        const double length = edge % 2 == 0 ? r.lx() : r.ly();
        if (one) {
            widest = std::max(widest, strip(slab, r, out.continuous, edge));
            continue;
        }
        for (int i = 0; i <= 200; ++i)
            widest = std::max(widest, tributary(r, out.continuous, edge, length * i / 200));
    }
    out.vd = out.design * widest;
    double area = 1e30;
    for (const auto& s : out.steel)
        if (one ? s.face == (ways.x ? SlabFace::BottomX : SlabFace::BottomY) : s.face == SlabFace::BottomX || s.face == SlabFace::BottomY)
            area = std::min(area, s.provided);
    const double depth = one ? outer : inside;
    out.vrd = plainShear(p, depth, area / depth);
    if (out.vd > out.vrd)
        out.failures.push_back("Cortante acima de VRd1 (" + fixed(out.vd / 1000, 1) + " > " + fixed(out.vrd / 1000, 1) +
                               " kN/m): aumente a espessura (laje sem estribos).");

    // Flecha: elástica × fissuração × fluência.
    double wMax = 0, service = 0;
    bool alongX = true;
    for (int j = 1; j < f.ny; ++j)
        for (int i = 1; i < f.nx; ++i) {
            const PlatePoint& q = f.at(i, j);
            wMax = std::max(wMax, q.w[1]);
            if (q.mx[1] > service) service = q.mx[1], alongX = true;
            if (q.my[1] > service) service = q.my[1], alongX = false;
        }
    double provided = 0;
    for (const auto& s : out.steel)
        if (s.face == (alongX ? SlabFace::BottomX : SlabFace::BottomY)) provided = s.provided;
    out.elastic = wMax;
    out.cracking = crackingFactor(h, alongX ? dx : dy, out.fck, material.e, service, provided);
    out.creep = kCreep;
    out.deflection = wMax * out.cracking * (1 + kCreep);
    out.limit = (one ? (ways.x ? r.lx() : r.ly()) : shortest) / 250;
    if (out.deflection > out.limit * (1 + 1e-6))
        out.failures.push_back("Flecha " + fixed(out.deflection * 1000, 1) + " mm acima do limite l/250 = " +
                               fixed(out.limit * 1000, 1) + " mm: aumente a espessura.");

    // Recados.
    if (one) {
        out.notes.push_back(std::string("Biapoiada: vence o vão em ") + (ways.x ? "X" : "Y") + " e descarrega só nas vigas dos lados que as setas indicam. "
                            "As vigas paralelas ao vão ficam sem carga da laje.");
        if ((ways.x ? r.lx() : r.ly()) > shortest + 1e-6) out.notes.push_back("O vão escolhido é o maior: no menor, a laje ficaria mais leve.");
        else if (longest <= 2 * shortest)
            out.notes.push_back("Lados parecidos: moldada junto com as quatro vigas, a laje real também leva parte da carga às outras duas. "
                                "Confira essas vigas com a laje apoiada nos quatro lados.");
    } else if (longest > 2 * shortest) out.notes.push_back("Vão maior passa de 2 vezes o menor: a laje trabalha quase só no "
                                                    "vão menor.");
    if (p.fck != material.strengthCompression)
        out.notes.push_back("fck de 25 MPa adotado: o material não informa a resistência entre 20 e 50 MPa.");
}
}

namespace {
// Treliçadas e nervuradas nos pisos fora da malha.
void designRibbed(const StructuralModel& m, const model::Slab& slab, SlabDesign& out, bool edgeSteel) {
    const auto& material = m.materials().at(slab.material);
    const Rect& r = out.rect;
    const PlateField& f = out.field;
    const RibWays ways = ribWays(slab, r);
    RibEfforts e;
    e.span = {r.lx(), r.ly()};
    for (int j = 0; j <= f.ny; ++j)
        for (int i = 0; i <= f.nx; ++i) {
            const PlatePoint& q = f.at(i, j);
            out.elastic = std::max(out.elastic, q.w[1]);
            if (i == 0 || j == 0 || i == f.nx || j == f.ny) continue;
            const double twist = ways.one() ? 0 : std::abs(q.mxy[0]);
            out.mxBottom = std::max(out.mxBottom, q.mx[0] + twist), out.myBottom = std::max(out.myBottom, q.my[0] + twist);
            e.service[0] = std::max(e.service[0], q.mx[1]), e.service[1] = std::max(e.service[1], q.my[1]);
        }
    e.elastic = out.elastic;
    e.relief = out.design * (ways.one() ? 1 : kTwoWayRelief);
    e.limitSpan = ways.one() ? (ways.x ? r.lx() : r.ly()) : std::min(r.lx(), r.ly());
    const double span = e.limitSpan, simple = out.design * span * span / 8;  // de cálculo, biapoiada
    if (ways.one()) {
        // Sem contar com a laje vizinha nem com os lados paralelos às nervuras.
        const bool free = ways.x ? !out.continuous[1] && !out.continuous[3] : !out.continuous[0] && !out.continuous[2];
        const RibSection t = ribSection(slab);
        if (free) {
            auto& moment = ways.x ? out.mxBottom : out.myBottom;
            moment = std::max(moment, simple / kGammaF);
            auto& service = e.service[ways.x ? 0 : 1];
            service = std::max(service, out.quasi * span * span / 8);
            e.elastic = std::max(e.elastic, 5 * out.quasi * std::pow(span, 4) / (384 * material.e * t.inertia / t.s));
        }
    }
    e.moment = {kGammaF * out.mxBottom, kGammaF * out.myBottom};
    for (int edge = 0; edge < 4; ++edge) {
        if (!(edge % 2 == 0 ? ways.y : ways.x)) continue;
        if (ways.one()) {
            e.shear = std::max(e.shear, out.design * strip(slab, r, out.continuous, edge));
            continue;
        }
        // Nas duas direções, o cortante de cada nervura é a derivada do momento dela junto do apoio.
        const bool alongX = edge % 2 == 0;
        for (int k = 1; k < (alongX ? f.nx : f.ny); ++k) {
            const PlatePoint& on = alongX ? f.at(k, edge == 0 ? 0 : f.ny) : f.at(edge == 1 ? f.nx : 0, k);
            const PlatePoint& in = alongX ? f.at(k, edge == 0 ? 1 : f.ny - 1) : f.at(edge == 1 ? f.nx - 1 : 1, k);
            const double step = alongX ? std::abs(in.y - on.y) : std::abs(in.x - on.x);
            const double rise = alongX ? in.my[0] - on.my[0] : in.mx[0] - on.mx[0];
            e.shear = std::max(e.shear, kGammaF * rise / step + out.design * step / 2);
        }
    }
    concrete::Params p;
    p.fck = out.fck, p.cover = slab.cover;
    const double d = slab.thickness - slab.cover - 0.010;
    std::vector<SlabSteel> top;
    for (int edge = 0; edge < 4; ++edge) {
        if (!(edge % 2 == 0 ? ways.y : ways.x)) continue;  // paralelo às nervuras: basta a tela da capa
        const bool continuous = out.continuous[static_cast<std::size_t>(edge)], beside = neighbour(m, slab, edge);
        if (!continuous && !beside && !edgeSteel) continue;
        SlabSteel s;
        s.face = SlabFace::Top, s.edge = edge;
        // Sem continuidade, um momento pequeno, contra fissuras: 15% do biapoiado (EN 15037-1).
        s.md = continuous ? kGammaF * out.top[static_cast<std::size_t>(edge)] : beside ? 0.15 * simple : 0;
        const RibTop need = ribTop(p, slab, d, s.md, e.shear, out.design);
        out.ribs.wanted = std::max(out.ribs.wanted, need.wanted);
        if (need.crushed) out.failures.push_back("Momento sobre o apoio alto demais até para a faixa maciça: aumente a altura da laje.");
        s.required = std::max(need.area, ribTopMinimum(slab, out.fck));
        s = chooseBars(s, 0, slab.thickness);
        if (!s.enough()) out.failures.push_back("Armadura de cima não cabe (bitola até h/8 e 12,5 mm, espaçamento de 8 cm no mínimo): aumente a altura da laje.");
        else {
            const double across = edge % 2 == 0 ? r.lx() : r.ly();
            s.bars = static_cast<int>(std::floor((across - 0.10) / s.spacing + 1e-6)) + 1;
            s.length = (continuous ? 0.25 : beside ? 0.20 : 0.15) * span;
            s.mass = s.bars * s.length * concrete::barMass(s.diameter);
        }
        top.push_back(s);
    }
    designRibs(slab, material, out, e);
    out.steel.insert(out.steel.end(), top.begin(), top.end());
    for (const auto& s : out.steel) out.steelMass += s.mass;
    std::sort(out.failures.begin(), out.failures.end());
    out.failures.erase(std::unique(out.failures.begin(), out.failures.end()), out.failures.end());
}

// Armadura de distribuição das barras de cima (20.1): 20% da principal, pelo menos
// 0,9 cm²/m, a cada 33 cm no máximo.
void addDistribution(SlabDesign& d) {
    if (d.ribbed()) return;  // a tela da capa já faz isso
    std::vector<SlabSteel> extra;
    for (const SlabSteel& top : d.steel) {
        if (top.face != SlabFace::Top || !top.enough()) continue;
        SlabSteel s;
        s.face = SlabFace::Distribution;
        s.edge = top.edge;
        s.required = std::max(0.2 * top.provided, 0.9e-4);
        s.diameter = concrete::barArea(0.005) / s.required >= 0.15 ? 0.005 : 0.0063;
        s.spacing = std::floor(std::min(0.33, concrete::barArea(s.diameter) / s.required) * 200 + 1e-6) / 200;
        s.provided = concrete::barArea(s.diameter) / s.spacing;
        s.bars = static_cast<int>(std::floor(top.length / s.spacing + 1e-6)) + 1;
        s.length = top.edge % 2 == 0 ? d.rect.lx() : d.rect.ly();
        s.mass = s.bars * s.length * concrete::barMass(s.diameter);
        extra.push_back(s);
    }
    d.steel.insert(d.steel.end(), extra.begin(), extra.end());
}

// Sobre a viga entre duas lajes passa uma barra só: vale o maior momento dos dois
// lados, com um quarto do maior dos vãos menores para cada lado.
void shareSupports(const StructuralModel& m, std::vector<SlabDesign>& all) {
    const std::vector<SlabDesign> before = all;
    const auto shortest = [](const Rect& r) { return std::min(r.lx(), r.ly()); };
    const auto facing = [](const Rect& a, const Rect& b, int edge) {
        const bool alongX = edge % 2 == 0;
        const double at = edge == 0 ? a.y0 : edge == 1 ? a.x1 : edge == 2 ? a.y1 : a.x0;
        const double other = edge == 0 ? b.y1 : edge == 1 ? b.x0 : edge == 2 ? b.y0 : b.x1;
        const double overlap = alongX ? std::min(a.x1, b.x1) - std::max(a.x0, b.x0)
                                      : std::min(a.y1, b.y1) - std::max(a.y0, b.y0);
        return std::abs(a.z - b.z) < 1e-4 && std::abs(at - other) < 1e-4 && overlap > 1e-4;
    };
    for (std::size_t i = 0; i < all.size(); ++i) {
        SlabDesign& d = all[i];
        if (!d.errors.empty() || d.meshed) continue;
        const model::Slab& slab = m.slabs().at(d.id);
        for (SlabSteel& s : d.steel) {
            if (s.face != SlabFace::Top) continue;
            double span = shortest(d.rect);
            bool shared = false;
            for (std::size_t j = 0; j < before.size(); ++j) {
                const SlabDesign& o = before[j];
                if (j == i || o.meshed || !o.errors.empty() || !facing(d.rect, o.rect, s.edge)) continue;
                for (const SlabSteel& t : o.steel) {
                    if (t.face != SlabFace::Top || t.edge != (s.edge + 2) % 4) continue;
                    span = std::max(span, shortest(o.rect));
                    shared = true;
                    if (d.ribbed() || o.ribbed() ? t.required > s.required : t.md > s.md) {
                        s.md = t.md, s.required = t.required, s.diameter = t.diameter;
                        s.spacing = t.spacing, s.provided = t.provided;
                    }
                }
            }
            if (!shared || !s.enough()) continue;
            const double across = s.edge % 2 == 0 ? d.rect.lx() : d.rect.ly();
            s.bars = static_cast<int>(std::floor((across - 0.10) / s.spacing + 1e-6)) + 1;
            s.length = 0.25 * span + topHook(slab);
            s.mass = s.bars * s.length * concrete::barMass(s.diameter);
        }
        addDistribution(d);
        d.steelMass = 0;
        for (const SlabSteel& s : d.steel) d.steelMass += s.mass;
    }
}
}

std::vector<SlabDesign> designSlabs(const StructuralModel& m, bool selfWeight, double gammaG, double gammaQ,
                                    const MeshOptions& mesh, const std::vector<Swing>& swings) {
    std::vector<SlabDesign> out;
    double top = -1e30;
    for (const auto& [id, n] : m.nodes()) top = std::max(top, m.point3d(id).z);
    // Painéis de cada piso, calculados juntos para a continuidade.
    std::map<long long, std::vector<std::size_t>> floors;
    for (const auto& [id, slab] : m.slabs()) {
        SlabDesign d;
        d.id = id;
        d.h = slab.thickness;
        d.kind = slab.kind;
        if (const std::string problem = check(m, slab, mesh); !problem.empty()) {
            d.errors.push_back(problem + ".");
            out.push_back(std::move(d));
            continue;
        }
        d.region = *region(m, slab);
        d.rect = d.region.box();
        d.meshed = meshedFloor(m, d.rect.z, mesh);
        d.fck = slabConcrete(m, slab);
        if (!d.meshed) d.continuous = continuity(m, slab);
        d.self = selfWeight ? selfLoad(m, slab) : 0;
        d.load = totalLoad(m, slab, selfWeight);
        d.design = gammaG * (d.load - slab.live) + gammaQ * slab.live;
        d.quasi = d.self + slab.finishes + slab.psi2 * slab.live;
        d.reaction = d.load * d.region.area();
        floors[std::llround(d.rect.z * 1e4)].push_back(out.size());
        out.push_back(std::move(d));
    }
    // Um piso não depende do outro: as placas são resolvidas em paralelo, um piso por tarefa.
    std::vector<std::pair<const std::vector<std::size_t>*, std::vector<PlatePanel>>> plates;
    for (const auto& [z, members] : floors) {
        if (out[members.front()].meshed) {
            std::vector<SlabDesign*> list;
            for (std::size_t i : members) list.push_back(&out[i]);
            designMeshed(m, *solveFloor(m, out[members.front()].rect.z, selfWeight, mesh), list, gammaG, gammaQ, swings);
            continue;
        }
        std::vector<PlatePanel> panels;
        const bool ribbed = std::any_of(members.begin(), members.end(), [&](std::size_t i) { return out[i].ribbed() || m.slabs().at(out[i].id).way > 0; });
        for (std::size_t i : members) {
            const SlabDesign& d = out[i];
            const model::Slab& slab = m.slabs().at(d.id);
            const auto& material = m.materials().at(slab.material);
            const double nu = material.poisson > 0 ? material.poisson : 0.2;
            PlatePanel panel{d.rect.x0, d.rect.x1, d.rect.y0, d.rect.y1};
            panel.poisson = nu;
            panel.rigidity = material.e * std::pow(slab.thickness, 3) / (12 * (1 - nu * nu));
            if (slab.ribbed()) panel.ribs = slabStiffness(material, slab, d.region);
            if (ribbed) panel.joined = d.continuous;
            // Numa direção só, as nervuras trabalham como vigas lado a lado (14.7.7).
            // Com as laterais soltas e sem Poisson a flexão é cilíndrica: a rigidez na outra direção
            // não muda o resultado e, igual à das nervuras, deixa a malha precisa.
            if (const RibWays ways = ribWays(slab, d.rect); ways.one()) {
                panel.held = {ways.y, ways.x, ways.y, ways.x};
                const double strong = panel.ribs ? std::max(panel.ribs->dx, panel.ribs->dy) : material.e * std::pow(slab.thickness, 3) / 12;
                panel.ribs = PlateStiffness{strong, strong, 0, strong / 2};
            }
            // Com γg = γq é a carga característica; senão, a que dá os momentos de
            // cálculo certos ao multiplicar por kGammaF.
            panel.load = {d.design / kGammaF, d.quasi};
            panels.push_back(panel);
        }
        plates.emplace_back(&members, std::move(panels));
    }
    std::atomic<std::size_t> next{0};
    std::vector<std::future<void>> running;
    const std::size_t workers = std::min<std::size_t>(std::max(1u, std::thread::hardware_concurrency()), plates.size());
    for (std::size_t w = 0; w < workers; ++w)
        running.push_back(std::async(std::launch::async, [&] {
            for (std::size_t n = next++; n < plates.size(); n = next++) {
                const auto& members = *plates[n].first;
                auto fields = solvePlates(plates[n].second);
                std::vector<Rect> rects;
                for (std::size_t i : members) rects.push_back(out[i].rect);
                for (std::size_t k = 0; k < members.size(); ++k) {
                    SlabDesign& d = out[members[k]];
                    d.field = std::move(fields[k]);
                    topMoments(d, m.slabs().at(d.id), rects);
                }
            }
        }));
    for (auto& r : running) r.get();
    for (auto& d : out) {
        if (!d.errors.empty()) continue;
        const model::Slab& slab = m.slabs().at(d.id);
        if (!d.meshed) slab.ribbed() ? designRibbed(m, slab, d, mesh.edgeSteel) : design(m, slab, d, mesh.edgeSteel);
        if (slab.ribbed()) continue;  // os limites delas são os da capa e da nervura
        // Espessuras mínimas (13.2.4.1): 8 cm em piso, 7 cm em cobertura.
        // Nos balanços, 10 cm.
        // Apoiada direto em pilares, 16 cm.
        const double least = !d.columns.empty() ? 0.16 : d.cantilever ? 0.10 : d.rect.z >= top - 1e-6 ? 0.07 : 0.08;
        if (slab.thickness < least - 1e-9)
            d.failures.push_back("Espessura abaixo do mínimo da norma (" + fixed(least * 100, 0) + " cm).");
    }
    shareSupports(m, out);
    return out;
}

void addTension(const StructuralModel& m, std::vector<SlabDesign>& all, const std::vector<FloorTension>& tensions) {
    for (auto& d : all) {
        if (!d.ok()) continue;
        const model::Slab& slab = m.slabs().at(d.id);
        const double x = (d.rect.x0 + d.rect.x1) / 2, y = (d.rect.y0 + d.rect.y1) / 2;
        for (int axis = 0; axis < 2; ++axis) {
            FloorTension t{d.rect.z, axis, 0};
            for (const auto& one : tensions)
                if (one.axis == axis && std::abs(one.z - d.rect.z) < 1e-3 && x > one.box[0] && x < one.box[1] && y > one.box[2] && y < one.box[3]) t.force = std::max(t.force, one.force);
            if (!(t.force > 0)) continue;
            concrete::Params p;
            p.fck = d.fck;
            const bool alongX = t.axis == 0;
            const std::string force = fixed(t.force / 1e3, 1) + " kN/m em " + (alongX ? "X" : "Y");
            if (t.force < kLeastTension * concrete::fctd(p) * (d.ribbed() ? slab.ribs.topping : d.h)) {
                if (t.force > 1e3) d.notes.push_back("Retração e queda de temperatura: tração de " + force + ", menos de 5% do que o concreto resiste. Sem barras próprias.");
                continue;
            }
            const double room = d.ribbed() ? slab.ribs.topping : d.h;
            SlabSteel s;
            s.face = SlabFace::Tension, s.placed = true, s.alongX = alongX, s.band = d.rect;
            s.required = t.force / concrete::fyd(p);
            // Uma camada em cima, onde no vão não há barras; se φ5 c/33 não basta, metade em cada face.
            const int layers = s.layers = d.ribbed() || s.required <= concrete::barArea(0.005) / 0.33 ? 1 : 2;
            for (double phi : slabDiameters()) {
                s.diameter = phi;
                if (phi > room / 8 + 1e-9 && phi > 0.0051) break;
                const double spacing = std::floor(std::min(0.33, layers * concrete::barArea(phi) / s.required) * 200 + 1e-6) / 200;
                if (spacing < 0.10 - 1e-9) continue;
                s.spacing = spacing;
                break;
            }
            if (!s.enough()) {
                d.failures.push_back("Tração de " + force + " por retração e temperatura: as barras corridas não cabem. Aumente a espessura ou preveja uma junta.");
                d.steel.push_back(s);
                continue;
            }
            s.provided = layers * concrete::barArea(s.diameter) / s.spacing;
            // De viga a viga, com o traspasse que emenda na laje vizinha.
            const double span = alongX ? d.rect.lx() : d.rect.ly(), lap = std::ceil(std::max(2 * concrete::anchorageLength(p, s.diameter, false), 0.20) * 20 - 1e-6) / 20;
            const double width = d.region.area() / span;
            s.length = span + lap;
            s.bars = layers * (static_cast<int>(std::floor(width / s.spacing + 1e-6)) + 1);
            s.mass = s.bars * s.length * concrete::barMass(s.diameter);
            d.steelMass += s.mass;
            d.notes.push_back("Retração e queda de temperatura: tração de " + force + ", com " + fixed(s.provided * 1e4, 2) + " cm²/m de barras corridas a mais, " +
                              (layers == 2 ? "metade em cima e metade embaixo" : d.ribbed() ? "na capa" : "em cima") + ", emendadas por traspasse sobre as vigas. A abertura das fissuras por essa tração não é verificada.");
            d.steel.push_back(s);
        }
    }
}

double steelAcross(const SlabDesign& d, bool beamAlongX, double beamAt) {
    double bottom = 0, top = 0;
    for (const auto& s : d.steel) {
        if (s.face == (beamAlongX ? SlabFace::BottomY : SlabFace::BottomX)) bottom = std::max(bottom, s.provided);
        if (s.face != SlabFace::Top) continue;
        // O lado da laje que encosta na viga, ou, na malha, o apoio que a barra cruza.
        bool here = false;
        if (s.edge >= 0) {
            const bool along = s.edge == 0 || s.edge == 2;
            const double at = s.edge == 0 ? d.rect.y0 : s.edge == 1 ? d.rect.x1 : s.edge == 2 ? d.rect.y1 : d.rect.x0;
            here = along == beamAlongX && std::abs(at - beamAt) < 0.05;
        } else if (s.support >= 0) {
            here = s.alongX != beamAlongX && std::abs(s.at - beamAt) < 0.05;
        }
        if (here) top = std::max(top, s.provided);
    }
    return bottom + top;
}
}
