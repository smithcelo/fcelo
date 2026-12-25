#include "core/slabs/SlabDesign.h"

#include "core/concrete/Formulas.h"
#include "core/slabs/MeshDesign.h"

#include <algorithm>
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
            if (i == 0 || i == f.nx) {
                auto& top = out.top[i == 0 ? 3 : 1];
                top = std::max(top, -q.mx[0]);
            }
            if (j == 0 || j == f.ny) {
                auto& top = out.top[j == 0 ? 0 : 2];
                top = std::max(top, -q.my[0]);
            }
        }
    // Torção nos cantos em que os dois lados são simplesmente apoiados.
    const bool corners[4] = {!out.continuous[0] && !out.continuous[3], !out.continuous[0] && !out.continuous[1],
                             !out.continuous[2] && !out.continuous[1], !out.continuous[2] && !out.continuous[3]};
    const int cornerAt[4][2] = {{0, 0}, {f.nx, 0}, {f.nx, f.ny}, {0, f.ny}};
    for (int c = 0; c < 4; ++c)
        if (corners[c]) out.corner = std::max(out.corner, std::abs(f.at(cornerAt[c][0], cornerAt[c][1]).mxy[0]));

    // Armaduras. A de x fica por fora (d maior).
    const double phiGuess = slab.phi > 0 ? slab.phi : 0.008;
    const double dx = h - slab.cover - phiGuess / 2, dy = h - slab.cover - 1.5 * phiGuess;
    out.d = dx;
    if (!(dy > 0.02)) {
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
    place(add(SlabFace::BottomX, -1, out.mxBottom, dx, 0.67 * rho), r.ly(), r.lx() + inner);
    place(add(SlabFace::BottomY, -1, out.myBottom, dy, 0.67 * rho), r.lx(), r.ly() + inner);
    const double hook = std::max(0.0, h - 2 * slab.cover);
    for (int edge = 0; edge < 4; ++edge) {
        const bool alongX = edge % 2 == 0;
        if (!out.continuous[static_cast<std::size_t>(edge)]) {
            // Borda (19.3.3.2) ou vizinha nervurada que não conta com a continuidade: só o mínimo.
            const bool beside = neighbour(m, slab, edge);
            if (beside || edgeSteel)
                place(add(SlabFace::Top, edge, 0, alongX ? dy : dx, 0.67 * rho), alongX ? r.lx() : r.ly(), (beside ? 0.25 : 0.15) * shortest + hook);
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
        for (int i = 0; i <= 200; ++i)
            widest = std::max(widest, tributary(r, out.continuous, edge, length * i / 200));
    }
    out.vd = out.design * widest;
    double area = 1e30;
    for (const auto& s : out.steel)
        if (s.face == SlabFace::BottomX || s.face == SlabFace::BottomY) area = std::min(area, s.provided);
    out.vrd = plainShear(p, dy, area / dy);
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
    out.limit = shortest / 250;
    if (out.deflection > out.limit * (1 + 1e-6))
        out.failures.push_back("Flecha " + fixed(out.deflection * 1000, 1) + " mm acima do limite l/250 = " +
                               fixed(out.limit * 1000, 1) + " mm: aumente a espessura.");

    // Recados.
    if (longest > 2 * shortest) out.notes.push_back("Vão maior passa de 2 vezes o menor: a laje trabalha quase só no "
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
            if (i == 0 || i == f.nx) out.top[i == 0 ? 3 : 1] = std::max(out.top[i == 0 ? 3 : 1], -q.mx[0]);
            if (j == 0 || j == f.ny) out.top[j == 0 ? 0 : 2] = std::max(out.top[j == 0 ? 0 : 2], -q.my[0]);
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
                                    const MeshOptions& mesh) {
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
    for (const auto& [z, members] : floors) {
        if (out[members.front()].meshed) {
            std::vector<SlabDesign*> list;
            for (std::size_t i : members) list.push_back(&out[i]);
            designMeshed(m, *solveFloor(m, out[members.front()].rect.z, selfWeight, mesh), list, gammaG, gammaQ);
            continue;
        }
        std::vector<PlatePanel> panels;
        const bool ribbed = std::any_of(members.begin(), members.end(), [&](std::size_t i) { return out[i].ribbed(); });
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
                const double strong = std::max(panel.ribs->dx, panel.ribs->dy);
                panel.ribs = PlateStiffness{strong, strong, 0, strong / 2};
            }
            // Com γg = γq é a carga característica; senão, a que dá os momentos de
            // cálculo certos ao multiplicar por kGammaF.
            panel.load = {d.design / kGammaF, d.quasi};
            panels.push_back(panel);
        }
        auto fields = solvePlates(panels);
        for (std::size_t k = 0; k < members.size(); ++k) out[members[k]].field = std::move(fields[k]);
    }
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
}
