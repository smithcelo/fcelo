#include "core/works/Retaining.h"

#include "core/slabs/SlabDesign.h"
#include "core/works/Common.h"
#include "core/works/Earth.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace viga::works {
namespace {
using model::RetainingWall;
double rad(double degrees) { return degrees * std::numbers::pi / 180; }

double widthOf(const RetainingWall& w) { return w.toe + w.bottom + w.heel; }
double stemHeight(const RetainingWall& w) { return w.height - w.base; }
// Faces da parede no topo: x da livre e da terra.
double freeTop(const RetainingWall& w) { return w.toe + (w.frontBatter ? w.bottom - w.top : 0); }
double backTop(const RetainingWall& w) { return freeTop(w) + w.top; }
// Altura da terra, do fundo da base, na parede e no plano vertical que passa pelo fim do talão.
double soilAtStem(const RetainingWall& w) { return w.height - w.drop; }
double backAt(const RetainingWall& w, double level) {
    const double t = std::clamp((level - w.base) / stemHeight(w), 0.0, 1.0), foot = w.toe + w.bottom;
    return foot + (backTop(w) - foot) * t;
}
double soilAtEnd(const RetainingWall& w) {
    return soilAtStem(w) + (widthOf(w) - backAt(w, soilAtStem(w))) * std::tan(rad(w.slope));
}

struct Mass {
    double force = 0, x = 0;
};
struct Masses {
    std::vector<Mass> concrete, soil;
    Mass surcharge, line;
};
Masses massesOf(const RetainingWall& w, double weight) {
    Masses out;
    const double b = widthOf(w), foot = w.toe + w.bottom, top = soilAtStem(w);
    const std::vector<Point> stem{{w.toe, w.base}, {foot, w.base}, {backTop(w), w.height}, {freeTop(w), w.height}};
    out.concrete.push_back({weight * areaOf(stem), centreOf(stem).x});
    out.concrete.push_back({weight * b * w.base, b / 2});
    if (w.keyDepth > 0) out.concrete.push_back({weight * w.keyWidth * w.keyDepth, w.toe + w.bottom / 2});
    if (w.heel > 0) {
        const double edge = backAt(w, top);
        std::vector<Point> soil{{foot, w.base}, {b, w.base}, {b, soilAtEnd(w)}, {edge, top}};
        const auto wet = below(soil, w.water);
        const double all = areaOf(soil), low = wet.size() > 2 ? areaOf(wet) : 0;
        const double centre = centreOf(soil).x, lowCentre = low > 0 ? centreOf(wet).x : 0;
        const double dry = all - low;
        if (dry > 1e-12) out.soil.push_back({w.soil * dry, (all * centre - low * lowCentre) / dry});
        if (low > 1e-12) out.soil.push_back({w.saturated * low, lowCentre});
        out.surcharge = {w.surcharge * (b - edge), (b + edge) / 2};
    }
    out.line = {w.line, (freeTop(w) + backTop(w)) / 2};
    return out;
}

struct Loads {                         // verticais, momentos em relação à ponta, e o empuxo
    double weight = 0, moment = 0, lifted = 0, push = 0, over = 0, down = 0;
};
Loads loadsOf(const RetainingWall& w, double weight, bool onHeel, double weights, double pushes) {
    Loads out;
    const Masses mass = massesOf(w, weight);
    const auto add = [&](const Mass& q) { out.weight += weights * q.force, out.moment += weights * q.force * q.x; };
    for (const auto& q : mass.concrete) add(q);
    for (const auto& q : mass.soil) add(q);
    add(mass.line);
    if (onHeel) add(mass.surcharge);
    const double b = widthOf(w), depth = soilAtEnd(w);
    const auto diagram = pressures(w, depth, w.water);
    const Thrust all = thrust(diagram, depth), water = thrust(diagram, depth, Share::Water);
    out.push = pushes * all.force, out.over = pushes * all.moment;
    // A parcela vertical do empuxo inclinado desce no fim do talão.
    out.down = pushes * (all.force - water.force) * std::tan(rad(pushOf(w).tilt));
    out.weight += out.down, out.moment += out.down * b;
    if (w.uplift && w.water > 0) {
        // De toda a pressão no fim do talão a zero na ponta, onde a água escoa.
        out.lifted = pushes * kWater * w.water * b / 2;
        out.over += out.lifted * b * 2 / 3;
    }
    return out;
}
}

double thicknessAt(const RetainingWall& w, double y) { return w.bottom + (w.top - w.bottom) * std::clamp(y / stemHeight(w), 0.0, 1.0); }

Contact contactOf(double n, double x, double b) {
    Contact out;
    if (!(n > 0) || x <= 0 || x >= b) return out;
    if (x >= b / 3 && x <= b * 2 / 3) {
        const double e = b / 2 - x;
        out = {n / b * (1 + 6 * e / b), n / b * (1 - 6 * e / b), b};
    } else if (x < b / 3) out = {2 * n / (3 * x), 0, 3 * x};
    else out = {0, 2 * n / (3 * (b - x)), b};  // só o fim do talão: não acontece num muro em equilíbrio
    return out;
}

Section stemAt(const RetainingWall& w, double y) {
    const double top = soilAtStem(w) - w.base, depth = top - y;
    if (!(depth > 0)) return {};
    const auto diagram = pressures(w, top, std::max(0.0, w.water - w.base));
    const Thrust t = thrust(diagram, depth);
    return {t.moment, t.force};
}

Stability stabilityOf(const RetainingWall& w, double weight) {
    Stability out;
    out.stem = stemAt(w, 0);
    const double b = widthOf(w), mu = std::tan(rad(w.baseFriction * w.interface));
    const bool two = w.surcharge > 0 && !w.surchargeStays && w.heel > 0;
    for (const bool onHeel : two ? std::vector<bool>{false, true} : std::vector<bool>{w.surchargeStays}) {
        const Loads l = loadsOf(w, weight, onHeel, 1, 1);
        Balance one;
        one.surchargeOnHeel = onHeel;
        one.weight = l.weight, one.moment = l.moment, one.lifted = l.lifted, one.push = l.push, one.over = l.over;
        const double kp = rankinePassive(w.baseFriction), deep = w.front + w.keyDepth;
        const double passive = w.passive * w.frontSoil * kp * deep * deep / 2;
        one.contact = contactOf(one.normal(), one.resultant(), b);
        one.resisting = std::max(0.0, one.normal()) * mu + w.adhesion * w.baseCohesion * (one.contact.length > 0 ? one.contact.length : 0) + passive;
        out.cases.push_back(one);
    }
    return out;
}

Slabs slabsOf(const RetainingWall& w, double weight, bool onHeel, double weights, double pushes) {
    Slabs out;
    const double b = widthOf(w), foot = w.toe + w.bottom;
    const Loads l = loadsOf(w, weight, onHeel, weights, pushes);
    const double n = l.weight - l.lifted, x = n > 0 ? (l.moment - l.over) / n : 0;
    const Contact soil = contactOf(n, x, b);
    const double own = weights * weight * w.base;
    const double rise = w.uplift && w.water > 0 ? pushes * kWater * w.water / b : 0;  // N/m² por metro
    constexpr int kSteps = 400;
    const auto sum = [&](double from, double to, double face, const auto& load) {
        Section s;
        const double step = (to - from) / kSteps;
        for (int i = 0; i < kSteps; ++i) {
            const double at = from + (i + 0.5) * step, f = load(at) * step;
            s.v += f, s.m += f * std::abs(at - face);
        }
        return s;
    };
    if (w.toe > 0) {
        if (soil.length > 0) out.toe = sum(0, w.toe, w.toe, [&](double at) { return soil.at(at) + rise * at - own; });
        else out.toe = {n * w.toe, n};  // a resultante na ponta: o limite
    }
    if (w.heel > 0) {
        // A terra sobre o talão, já com a cunha da face inclinada, tomada por faixas verticais.
        const double tan = std::tan(rad(w.slope)), top = soilAtStem(w), edge = backAt(w, top);
        const auto earth = [&](double at) {
            const double high = top + std::max(0.0, at - edge) * tan;
            const double wet = std::clamp(w.water - w.base, 0.0, high - w.base);
            return w.saturated * wet + w.soil * (high - w.base - wet) + (onHeel ? w.surcharge : 0);
        };
        out.heel = sum(foot, b, foot, [&](double at) { return weights * earth(at) + own - soil.at(at) - rise * at; });
        out.heel.m += l.down * w.heel, out.heel.v += l.down;
    }
    return out;
}

WorkDesign designWall(const RetainingWall& w, const Concrete& c, const Factors& factors) {
    WorkDesign out;
    out.kind = model::WorkKind::Wall, out.fck = c.fck;
    {
        model::Work check;
        check.data = w, check.cover = c.cover;
        if (auto error = model::workError(check); !error.empty()) {
            out.errors.push_back(std::move(error));
            return out;
        }
    }
    auto p = paramsOf(c, w.crack);
    const double b = widthOf(w), hs = stemHeight(w), foot = w.toe + w.bottom, inner = w.length - 2 * c.cover;
    const double modulus = c.modulus > 0 ? c.modulus : 25e9;
    const Stability s = stabilityOf(w, c.weight);

    // Estabilidade, no pior dos casos da sobrecarga.
    double turn = 1e9, slide = 1e9, most = 0, contact = b;
    const Balance* worst = &s.cases.front();
    for (const auto& one : s.cases) {
        turn = std::min(turn, one.turn()), slide = std::min(slide, one.slide());
        contact = std::min(contact, one.contact.length);
        const double peak = std::max(one.contact.left, one.contact.right);
        if (peak >= most) most = peak, worst = &one;
    }
    out.checks.push_back({"Segurança ao tombamento", "", turn, w.safetyOver, true, 2});
    out.checks.push_back({"Segurança ao deslizamento", "", slide, w.safetySlide, true, 2});
    if (contact > 0) {
        out.checks.push_back({"Tensão no solo", "kPa", most / 1e3, w.bearing / 1e3, false, 1});
        out.checks.push_back({"Base comprimida", "%", 100 * contact / b, 100 * 2.0 / 3, true, 0});
    } else {
        out.failures.push_back("A resultante cai fora da base: o muro tomba.");
    }
    const Push push = pushOf(w);
    out.facts.push_back({"Coeficiente de empuxo", number(push.coefficient, 3) + (w.pressure == 1 ? " (ativo, Coulomb)" : w.pressure == 2 ? " (repouso)" : " (ativo, Rankine)")});
    const auto deep = pressures(w, soilAtEnd(w), w.water);
    const auto part = [&](Share share) { return thrust(deep, soilAtEnd(w), share).force / 1e3; };
    out.facts.push_back({"Empuxo horizontal", number(s.cases.front().push / 1e3, 1) + " kN/m: terra " + number(part(Share::Earth), 1) + ", sobrecarga " +
                                                  number(part(Share::Surcharge), 1) + ", água " + number(part(Share::Water), 1)});
    out.facts.push_back({"Vertical na base", number(worst->normal() / 1e3, 1) + " kN/m, a " + centimetres(worst->resultant()) + " cm da ponta"});
    out.facts.push_back({"Momentos em relação à ponta", number(s.cases.front().moment / 1e3, 1) + " kN·m/m seguram e " + number(s.cases.front().over / 1e3, 1) + " tombam"});

    // Esforços de cálculo.
    const Factors& g = factors;
    const double gamma = std::max(g.dead, g.live);
    Slabs design, service;
    for (const auto& one : s.cases) {
        const auto keep = [](Section& a, const Section& q) { a.m = std::max(a.m, q.m), a.v = std::max(a.v, q.v); };
        for (const double weights : {g.dead, 1.0}) {
            const Slabs q = slabsOf(w, c.weight, one.surchargeOnHeel, weights, gamma);
            keep(design.toe, q.toe), keep(design.heel, q.heel);
        }
        const Slabs q = slabsOf(w, c.weight, one.surchargeOnHeel, 1, 1);
        keep(service.toe, q.toe), keep(service.heel, q.heel);
    }
    const auto stemNeeds = [&](double y) {
        const Section q = stemAt(w, y);
        const double h = thicknessAt(w, y), phi = w.phi > 0 ? w.phi : 0.0125, d = h - c.cover - phi / 2;
        const double steel = concrete::requiredSteel(p, 1, d, gamma * q.m);
        return steel < 0 ? -1.0 : std::max(steel, concrete::minimumRatio(c.fck) * h);
    };
    out.facts.push_back({"Pé da parede", "Mk = " + number(s.stem.m / 1e3, 1) + " kN·m/m, Vk = " + number(s.stem.v / 1e3, 1) + " kN/m"});
    out.facts.push_back({"Ponta", "Md = " + number(design.toe.m / 1e3, 1) + " kN·m/m, Vd = " + number(design.toe.v / 1e3, 1) + " kN/m"});
    out.facts.push_back({"Talão", "Md = " + number(design.heel.m / 1e3, 1) + " kN·m/m, Vd = " + number(design.heel.v / 1e3, 1) + " kN/m"});

    // Armaduras. Uma peça que não fecha sai como falha, sem barras.
    const auto main = [&](const char* where, double h, double md, double mk, double vd) {
        const double rough = h - c.cover - 0.00625, need = concrete::requiredSteel(p, 1, rough, md), least = concrete::minimumRatio(c.fck) * h;
        Mesh mesh;
        if (need < 0) {
            out.failures.push_back(std::string(where) + ": momento alto demais para a espessura. Aumente-a ou o fck.");
            return mesh;
        }
        // A altura útil depende da bitola: confere com a escolhida.
        double area = std::max(need, least);
        for (int i = 0; i < 6; ++i) {
            mesh = pickCracked(p, h, c.cover, area, std::min(0.20, 2 * h), {{mk, 0}}, modulus, w.phi, 0.008);
            if (!mesh) break;
            const double own = concrete::requiredSteel(p, 1, h - c.cover - mesh.diameter / 2, md);
            if (own >= 0 && mesh.area >= own - 1e-12) break;
            area = own < 0 ? area * 1.1 : own;
        }
        if (!mesh) {
            out.failures.push_back(std::string(where) + ": as barras não cabem. Aumente a espessura.");
            return mesh;
        }
        const double d = h - c.cover - mesh.diameter / 2, limit = slabs::plainShear(p, d, mesh.area / d);
        out.checks.push_back({std::string(where) + ", cortante sem estribos", "kN/m", vd / 1e3, limit / 1e3, false, 1});
        return mesh;
    };
    const Mesh stem = main("Parede", w.bottom, gamma * s.stem.m, s.stem.m, gamma * s.stem.v);
    const Mesh toe = w.toe > 0 ? main("Ponta", w.base, design.toe.m, service.toe.m, design.toe.v) : Mesh{};
    const Mesh heel = w.heel > 0 ? main("Talão", w.base, design.heel.m, service.heel.m, design.heel.v) : Mesh{};

    out.volume = w.length * (areaOf({{w.toe, w.base}, {foot, w.base}, {backTop(w), w.height}, {freeTop(w), w.height}}) + b * w.base + w.keyWidth * w.keyDepth);
    out.form = w.length * (hs + std::hypot(hs, w.bottom - w.top) + 2 * w.base) + 2 * (out.volume / w.length);

    // Vista: corte transversal, a terra à direita.
    View cut;
    cut.title = "Corte";
    std::vector<Point> shape{{0, 0}};
    if (w.keyDepth > 0) {
        const double k0 = w.toe + w.bottom / 2 - w.keyWidth / 2;
        for (const Point& q : {Point{k0, 0}, Point{k0, -w.keyDepth}, Point{k0 + w.keyWidth, -w.keyDepth}, Point{k0 + w.keyWidth, 0}}) shape.push_back(q);
    }
    for (const Point& q : {Point{b, 0}, Point{b, w.base}, Point{foot, w.base}, Point{backTop(w), w.height}, Point{freeTop(w), w.height}, Point{w.toe, w.base}, Point{0, w.base}})
        shape.push_back(q);
    cut.outlines.push_back(shape);
    const double far = b + 0.35;
    cut.ground.push_back({{backAt(w, soilAtStem(w)), soilAtStem(w)}, {far, soilAtEnd(w) + (far - b) * std::tan(rad(w.slope))}});
    cut.ground.push_back({{-0.35, std::max(w.front, 0.0)}, {w.front > w.base ? w.toe : 0, std::max(w.front, 0.0)}});
    if (w.water > 0) cut.water.push_back({{w.water > w.base ? backAt(w, w.water) : b, w.water}, {far, w.water}});
    const double low = -w.keyDepth - 0.27;
    cut.sizes = {{{0, low}, {w.toe, low}, centimetres(w.toe)}, {{w.toe, low}, {foot, low}, centimetres(w.bottom)}, {{foot, low}, {b, low}, centimetres(w.heel)},
                 {{0, low - 0.18}, {b, low - 0.18}, centimetres(b)}, {{-0.15, 0}, {-0.15, w.base}, centimetres(w.base)}, {{-0.15, w.base}, {-0.15, w.height}, centimetres(hs)},
                 {{freeTop(w), w.height + 0.12}, {backTop(w), w.height + 0.12}, centimetres(w.top)}};
    std::erase_if(cut.sizes, [](const Size& q) { return std::hypot(q.a.x - q.b.x, q.a.y - q.b.y) < 1e-6; });
    if (w.keyDepth > 0) {
        const double k1 = w.toe + w.bottom / 2 + w.keyWidth / 2;
        cut.sizes.push_back({{k1 + 0.12, -w.keyDepth}, {k1 + 0.12, 0}, centimetres(w.keyDepth), -1});
    }
    out.views.push_back(cut);

    if (stem && (toe || !(w.toe > 0)) && (heel || !(w.heel > 0))) {
        const double cover = c.cover, lean = (backTop(w) - foot) / hs;
        const auto backBar = [&](double y, double phi) { return Point{foot - cover - phi / 2 + lean * y, w.base + y}; };
        const double leanFront = (freeTop(w) - w.toe) / hs;
        const auto frontBar = [&](double y, double phi) { return Point{w.toe + cover + phi / 2 + leanFront * y, w.base + y}; };
        const auto bar = [&](std::string label, const Mesh& mesh, int count, std::vector<Point> path, std::vector<Point> dots = {}) {
            Bar one;
            one.label = std::move(label), one.diameter = mesh.diameter, one.spacing = mesh.spacing, one.count = count, one.view = 0;
            if (!path.empty()) one.length = lengthOf(path), one.shape = path, one.lines.push_back(std::move(path));
            one.dots = std::move(dots);
            if (one.shape.empty()) one.length = inner, one.shape = {{0, 0}, {inner, 0}};
            out.bars.push_back(std::move(one));
        };
        // Principal da parede: desce até o fundo da base e dobra para a ponta, até ancorar.
        const double phi = stem.diameter, bent = cover + (toe ? toe.diameter : 0) + phi / 2, straight = w.base - bent;
        const double anchor = concrete::anchorageLength(p, phi, true);
        const double need = std::max(anchor - straight, 12 * phi), room = foot - cover - phi - cover;
        if (need > room + 1e-9)
            out.failures.push_back("As barras da parede não ancoram na base: faltam " + centimetres(need - room) + " cm. Aumente a base, a ponta ou use bitola menor.");
        const double leg = std::min(need, std::max(room, 0.0)), topStop = hs - cover;
        // Metade das barras para onde a outra metade basta, mais o deslocamento do diagrama e a ancoragem.
        double half = topStop;
        for (int i = 1; i <= 100; ++i) {
            const double y = topStop * i / 100, needs = stemNeeds(y);
            if (needs >= 0 && needs <= stem.area / 2 && 2 * stem.spacing <= 0.33 + 1e-9) {
                half = y + 1.5 * thicknessAt(w, y) + std::max(anchor, 10 * phi);
                break;
            }
        }
        const int all = countOf(inner, stem.spacing);
        const auto upright = [&](double to) {
            const double x = foot - cover - phi / 2;
            return std::vector<Point>{{x - leg, bent}, {x, bent}, {x, w.base}, {backBar(to, phi).x, w.base + to}};
        };
        if (half < 0.85 * topStop) {
            half = std::ceil(half * 20) / 20;
            Mesh shared = stem;
            shared.spacing = 2 * stem.spacing;
            bar("vertical, lado da terra, até o topo", shared, (all + 1) / 2, upright(topStop));
            bar("vertical, lado da terra, alternada com a anterior", shared, all / 2, upright(half));
        } else {
            bar("vertical, lado da terra", stem, all, upright(topStop));
        }
        // Face livre e horizontais: 0,10% da seção por face; as horizontais, também 20% da principal.
        const double thin = (w.top + w.bottom) / 2, skin = 0.001 * w.bottom;
        const Mesh front = pick(skin, 0.20, 0, 0.0063, 0.0125);
        const double foreLeg = std::max(10 * front.diameter, 0.15);
        const double fx = frontBar(0, front.diameter).x;
        bar("vertical, face livre", front, countOf(inner, front.spacing),
            {{std::min(fx + foreLeg, foot - cover), bent}, {fx, bent}, {fx, w.base}, {frontBar(topStop, front.diameter).x, w.base + topStop}});
        const Mesh across = pick(std::max({0.2 * stem.area, 0.9e-4, 0.001 * thin}), 0.20, 0, 0.0063, 0.0125);
        const int rows = countOf(hs - 2 * cover, across.spacing);
        const auto stack = [&](bool back) {
            std::vector<Point> dots;
            for (int i = 0; i < rows; ++i) {
                const double y = cover + (hs - 2 * cover) * i / std::max(1, rows - 1);
                const Point q = back ? backBar(y, phi) : frontBar(y, front.diameter);
                dots.push_back({q.x + (back ? -1 : 1) * (phi + across.diameter) / 2, q.y});
            }
            return dots;
        };
        bar("horizontal, lado da terra", across, rows, {}, stack(true));
        bar("horizontal, face livre", across, rows, {}, stack(false));
        // Base: de ponta a ponta, com as pontas dobradas.
        const double hook = std::min(std::max(0.10, w.base - 2 * cover - 0.02), w.base - 2 * cover - 0.01);
        const Mesh none = pick(std::max(concrete::minimumRatio(c.fck) * w.base / 2, 0.9e-4), 0.20, 0, 0.0063, 0.0125);
        const Mesh under = toe ? toe : none, over = heel ? heel : none;
        const double y0 = cover + under.diameter / 2, y1 = w.base - cover - over.diameter / 2;
        bar("base, embaixo, transversal", under, countOf(inner, under.spacing), {{cover, y0 + hook}, {cover, y0}, {b - cover, y0}, {b - cover, y0 + hook}});
        bar("base, em cima, transversal", over, countOf(inner, over.spacing), {{cover, y1 - hook}, {cover, y1}, {b - cover, y1}, {b - cover, y1 - hook}});
        const auto along = [&](const Mesh& mesh, double y, const char* label) {
            const Mesh spread = pick(std::max({0.2 * mesh.area, 0.9e-4, concrete::minimumRatio(c.fck) * w.base / 2}), 0.20, 0, 0.0063, 0.0125);
            const int n = countOf(b - 2 * cover, spread.spacing);
            std::vector<Point> dots;
            const double off = (mesh.diameter + spread.diameter) / 2 * (y < w.base / 2 ? 1 : -1);
            for (int i = 0; i < n; ++i) dots.push_back({cover + (b - 2 * cover) * i / std::max(1, n - 1), y + off});
            bar(label, spread, n, {}, std::move(dots));
        };
        along(under, y0, "base, embaixo, longitudinal");
        along(over, y1, "base, em cima, longitudinal");
        if (w.keyDepth > 0) {
            // O dente é um balanço curto com o passivo todo que poderia agir nele.
            const double kp = rankinePassive(w.baseFriction), a = w.front, k = w.keyDepth, d = w.keyWidth - cover - 0.005;
            const double pa = w.frontSoil * kp * a, pb = w.frontSoil * kp * (a + k), v = (pa + pb) / 2 * k;
            const double moment = gamma * (pa * k * k / 2 + (pb - pa) * k * k / 3);
            const double steel = concrete::requiredSteel(p, 1, d, moment);
            const Mesh loop = steel < 0 ? Mesh{} : pick(std::max(steel, concrete::minimumRatio(c.fck) * w.keyWidth), 0.20, 0, 0.008, 0.0125);
            if (!loop) out.failures.push_back("Dente: aumente a largura.");
            else {
                out.checks.push_back({"Dente, cortante sem estribos", "kN/m", gamma * v / 1e3, slabs::plainShear(p, d, loop.area / d) / 1e3, false, 1});
                const double k0 = w.toe + w.bottom / 2 - w.keyWidth / 2 + cover, k1 = k0 + w.keyWidth - 2 * cover;
                const double up = std::min(w.base - cover, concrete::anchorageLength(p, loop.diameter, true));
                bar("dente", loop, countOf(inner, loop.spacing), {{k0, up}, {k0, -k + cover}, {k1, -k + cover}, {k1, up}});
                bar("dente, longitudinal", {0.008, 0, 0}, 4, {}, {{k0 + 0.01, -k + cover + 0.01}, {k1 - 0.01, -k + cover + 0.01}, {k0 + 0.01, -k / 2}, {k1 - 0.01, -k / 2}});
            }
        }
    }
    if (!(w.water > 0))
        out.notes.push_back("Conta com a drenagem funcionando: dreno no pé, camada filtrante e barbacãs. Se a água puder acumular atrás do muro, informe a altura dela.");
    if (w.length > 15) out.notes.push_back("Muro com " + number(w.length, 1) + " m: preveja juntas de dilatação a cada 10 a 15 m. A lista de aço está para o comprimento todo, sem elas.");
    if (w.slope > 0 && w.pressure == 1) out.notes.push_back("Coulomb com terreno inclinado: o empuxo age com o ângulo δ informado.");
    if (w.pressure == 1 && w.wallFriction > w.friction * 2 / 3 + 1e-6) out.notes.push_back("δ acima de 2/3 do ângulo de atrito do aterro: confirme com quem fez a sondagem.");
    if (w.passive > 0) out.notes.push_back("O empuxo passivo só existe se a terra da frente não for escavada nem erodida.");
    out.notes.push_back("Não verifica a ruptura global do talude, o recalque da base nem sismo: são da análise geotécnica.");
    finish(out);
    return out;
}

bool suggestWall(RetainingWall& w, const Concrete& c, const Factors& factors) {
    const auto round = [](double v) { return std::ceil(v * 20 - 1e-6) / 20; };
    double best = 1e300;
    RetainingWall chosen = w;
    // Proporção de mercado: aço a 10 vezes o preço do quilo de concreto, fôrma igual para todos.
    for (double bottom = std::max(0.15, round(w.height / 16)); bottom <= std::max(0.40, w.height / 5); bottom += 0.05)
        for (double base = std::max(0.20, round(w.height / 16)); base <= std::max(0.45, w.height / 5); base += 0.05)
            for (double share : {0.0, 0.15, 0.25, 0.35, 0.5}) {
                for (double width = round(0.35 * w.height); width <= 1.6 * w.height; width += 0.10) {
                    RetainingWall one = w;
                    one.bottom = bottom, one.base = base, one.top = std::min(std::max(0.15, std::min(w.top, bottom)), bottom);
                    one.toe = share > 0 ? round(share * (width - bottom)) : 0, one.heel = width - bottom - one.toe;
                    if (one.heel < 0.2) continue;
                    const double concrete = one.length * ((one.top + bottom) / 2 * (one.height - base) + width * base);
                    if (concrete * 500 > best) break;
                    // Primeiro a estabilidade, que é barata de conferir.
                    const Stability s = stabilityOf(one, c.weight);
                    if (std::any_of(s.cases.begin(), s.cases.end(), [&](const Balance& q) {
                            return q.turn() < w.safetyOver || q.slide() < w.safetySlide || !(q.contact.length >= 2.0 / 3 * width - 1e-9) ||
                                   std::max(q.contact.left, q.contact.right) > w.bearing;
                        }))
                        continue;
                    const WorkDesign d = designWall(one, c, factors);
                    if (!d.ok()) continue;
                    if (const double cost = d.volume * 500 + d.steelMass * 10; cost < best) best = cost, chosen = one;
                    break;
                }
            }
    if (best > 1e299) return false;
    w = chosen;
    return true;
}
}
