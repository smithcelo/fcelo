#include "core/stairs/Stairs.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace viga::stairs {
namespace {
using model::ElementId;
using model::NodeId;
using model::StairShape;
using model::StructuralModel;
using slabs::Rect;
using slabs::Side;

constexpr double kTol = 1e-6;
// O número da direção é o de quartos de volta a partir de +X.
constexpr int kCos[4] = {1, 0, -1, 0}, kSin[4] = {0, 1, 0, -1};

std::string centimetres(double metres) {
    std::string out = std::to_string(static_cast<long>(std::lround(std::abs(metres) * 1000)));
    while (out.size() < 2) out.insert(out.begin(), '0');
    const char last = out.back();
    out.pop_back();
    return last == '0' ? out : out + "," + last;
}
std::string metresText(double value) {
    const long c = std::lround(std::abs(value) * 100);
    std::string out = std::to_string(c % 100);
    if (out.size() < 2) out.insert(out.begin(), '0');
    return (value < -0.004 ? "-" : "") + std::to_string(c / 100) + "," + out;
}

// Eixos locais: u no sentido do 1º lance, v para a esquerda.
struct Frame {
    double x = 0, y = 0;
    int direction = 0;
    model::Point at(double u, double v) const {
        const int c = kCos[direction], s = kSin[direction];
        return {x + c * u - s * v, y + s * u + c * v};
    }
    // Linha entre dois pontos locais, paralela a um dos eixos.
    Side line(double u0, double v0, double u1, double v1) const {
        const auto a = at(u0, v0), b = at(u1, v1);
        const bool alongX = std::abs(a.y - b.y) < std::abs(a.x - b.x);
        return alongX ? Side{true, a.y, std::min(a.x, b.x), std::max(a.x, b.x)}
                      : Side{false, a.x, std::min(a.y, b.y), std::max(a.y, b.y)};
    }
    Panel panel(double u0, double u1, double v0, double v1, double z0, double z1, int turn, int treads) const {
        const auto a = at(u0, v0), b = at(u1, v1);
        return {std::min(a.x, b.x), std::max(a.x, b.x), std::min(a.y, b.y), std::max(a.y, b.y), z0, z1,
                turn < 0 ? -1 : (direction + turn) % 4, treads};
    }
};

struct Beamline {
    ElementId id = 0;
    double at = 0, from = 0, to = 0, z = 0;
};
std::vector<Beamline> parallel(const StructuralModel& m, bool alongX) {
    std::vector<Beamline> out;
    for (const auto& [id, e] : m.elements()) {
        const auto a = m.point3d(e.start), b = m.point3d(e.end);
        if (std::abs(a.z - b.z) > kTol) continue;
        if (alongX && std::abs(a.y - b.y) < kTol) out.push_back({id, a.y, std::min(a.x, b.x), std::max(a.x, b.x), a.z});
        if (!alongX && std::abs(a.x - b.x) < kTol) out.push_back({id, a.x, std::min(a.y, b.y), std::max(a.y, b.y), a.z});
    }
    return out;
}

// O que falta, com a viga paralela mais próxima, para o usuário acertar a medida.
std::string missing(const StructuralModel& m, const Side& side, double z, const std::string& what) {
    std::string out = "falta viga " + what + " (cota " + metresText(z) + " m, " + (side.alongX ? "Y" : "X") + " = " +
                      metresText(side.at) + " m, de " + (side.alongX ? "X" : "Y") + " = " + metresText(side.from) + " a " +
                      metresText(side.to) + " m)";
    double best = 1.0;
    const Beamline* near = nullptr;
    const auto lines = parallel(m, side.alongX);
    for (const auto& line : lines) {
        if (line.to < side.from + kTol || line.from > side.to - kTol) continue;
        const double off = std::hypot(line.at - side.at, line.z - z);
        if (off < best) best = off, near = &line;
    }
    if (!near) return out;
    out += "; a mais próxima é a " + m.elementName(near->id);
    if (std::abs(near->at - side.at) > kFit) out += ", a " + centimetres(near->at - side.at) + " cm em planta";
    if (std::abs(near->z - z) > kFit) out += ", na cota " + metresText(near->z) + " m";
    if (best <= kFit) out += ", que não cobre a largura toda";
    return out;
}

// Carga uniforme (N/m, para baixo) numa linha apoiada em vigas.
void spread(StructuralModel& target, int& next, const StructuralModel& m, const Side& side, double z, Pressure q) {
    std::vector<Beamline> lines;
    const auto bars = beamsUnder(m, side, z);
    for (const auto& line : parallel(m, side.alongX))
        if (std::count(bars.begin(), bars.end(), line.id)) lines.push_back(line);
    std::sort(lines.begin(), lines.end(), [](const auto& a, const auto& b) { return a.from < b.from; });
    double reached = side.from, covered = 0;
    std::vector<std::tuple<ElementId, double, double>> spans;
    for (const auto& line : lines) {
        const double a = std::max(reached, line.from), b = std::min(side.to, line.to);
        if (b <= a + kTol) continue;
        spans.emplace_back(line.id, a, b);
        reached = b, covered += b - a;
    }
    if (!(covered > 0)) return;
    // A viga pode ser até kFit mais curta que a linha: a força total não muda.
    const double scale = (side.to - side.from) / covered;
    for (const auto& [id, a, b] : spans) {
        const auto start = m.point3d(m.elements().at(id).start);
        const double origin = side.alongX ? start.x : start.y;
        const double s0 = std::min(std::abs(a - origin), std::abs(b - origin)), s1 = std::max(std::abs(a - origin), std::abs(b - origin));
        for (const auto& [value, action] : {std::pair{q.dead, model::Action::Permanent}, std::pair{q.live, model::Action::Live}}) {
            if (!(value > 0)) continue;
            model::Load load{next++, model::LoadType::Distributed, -value * scale};
            load.segments = {{id, s0, std::min(s1, m.length(id))}};
            load.action = action;
            target.insertLoad(load);
        }
    }
}

bool overlaps(const Rect& r, double x0, double x1, double y0, double y1) {
    const double edge = 0.05;  // encostar na borda não é tampar
    return r.x0 < x1 - edge && r.x1 > x0 + edge && r.y0 < y1 - edge && r.y1 > y0 + edge;
}
}

std::vector<ElementId> beamsUnder(const StructuralModel& m, const Side& side, double z) {
    std::vector<Beamline> lines;
    for (const auto& line : parallel(m, side.alongX))
        if (std::abs(line.at - side.at) <= kFit && std::abs(line.z - z) <= kFit && line.to > side.from + kTol &&
            line.from < side.to - kTol)
            lines.push_back(line);
    std::sort(lines.begin(), lines.end(), [](const auto& a, const auto& b) { return a.from < b.from; });
    std::vector<ElementId> out;
    double reached = side.from + kFit;
    for (const auto& line : lines) {
        if (line.from > reached + kTol) return {};
        reached = std::max(reached, line.to);
        out.push_back(line.id);
    }
    return reached >= side.to - kFit ? out : std::vector<ElementId>{};
}

std::vector<Part> Strip::statical() const {
    auto out = parts;
    const auto half = [](Part& p) { p.load.dead /= 2, p.load.live /= 2; };
    if (fromLanding) half(out.front());
    if (toLanding) half(out.back());
    return out;
}

double Strip::span() const {
    double out = 0;
    for (const auto& p : statical()) out += p.length;
    return out;
}

Beam solve(const std::vector<Part>& parts, double dead, double live) {
    Beam out;
    double force = 0, moment = 0;
    for (const auto& p : parts) {
        const double q = dead * p.load.dead + live * p.load.live;
        force += q * p.length, moment += q * p.length * (out.length + p.length / 2);
        out.length += p.length;
    }
    if (!(out.length > 0)) return out;
    out.b = moment / out.length, out.a = force - out.b;
    double shear = out.a, m = 0, x = 0;
    out.x.push_back(0), out.moment.push_back(0);
    for (const auto& p : parts) {
        if (!(p.length > 0)) continue;
        const double q = dead * p.load.dead + live * p.load.live;
        constexpr int kSteps = 60;
        const double from = x, m0 = m, v0 = shear;
        const auto at = [&](double s) { return m0 + v0 * s - q * s * s / 2; };
        for (int i = 1; i <= kSteps; ++i) {
            const double s = p.length * i / kSteps;
            out.x.push_back(from + s), out.moment.push_back(at(s));
        }
        // Onde a cortante se anula está o máximo.
        const double zero = q > 0 ? v0 / q : -1;
        for (double s : {zero > 0 && zero < p.length ? zero : 0.0, p.length})
            if (at(s) > out.most) out.most = at(s), out.at = from + s;
        x = from + p.length, m = at(p.length), shear = v0 - q * p.length;
    }
    return out;
}

std::pair<Pressure, Pressure> reactions(const Strip& strip) {
    auto parts = strip.statical();
    // A carga do patamar já está toda na faixa principal.
    if (strip.fromLanding) parts.front().length /= 2, parts.front().load = {};
    if (strip.toLanding) parts.back().length /= 2, parts.back().load = {};
    const Beam g = solve(parts, 1, 0), q = solve(parts, 0, 1);
    std::pair<Pressure, Pressure> out{{g.a, q.a}, {g.b, q.b}};
    if (strip.carries) {
        auto& landing = parts.front().landing ? out.first : out.second;
        landing.dead *= kLandingShare, landing.live *= kLandingShare;
    }
    return out;
}

Layout layout(const StructuralModel& m, const model::Stair& s, bool selfWeight, bool supports) {
    Layout out;
    const auto refuse = [&](const std::string& why) {
        out.error = why;
        return out;
    };
    if (!m.nodes().count(s.node)) return refuse("sem o nó de referência");
    const auto material = m.materials().find(s.material);
    if (material == m.materials().end()) return refuse("sem material");
    const auto base = m.point3d(s.node);
    const int total = s.risers1 + s.risers2;
    out.z0 = base.z, out.z1 = base.z + s.rise;
    out.riser = s.rise / total;
    out.zLanding = out.z0 + out.riser * s.risers1;
    out.angle = std::atan2(out.riser, s.tread);
    const Frame f{base.x + s.dx, base.y + s.dy, s.direction};
    const double gamma = selfWeight ? material->second.unitWeight : 0;
    const Pressure flat{gamma * s.thickness + s.finishes, s.live};
    const Pressure sloped{gamma * (s.thickness / std::cos(out.angle) + out.riser / 2) + s.finishes, s.live};
    const double run1 = (s.risers1 - 1) * s.tread, run2 = std::max(0, s.risers2 - 1) * s.tread;
    const double zl = out.zLanding;
    const auto level = [&](double length, double z, bool landing, Pressure q) {
        return Part{length, z, z, false, landing, q};
    };
    const auto add = [](std::vector<Part>& list, Part part) {
        if (part.length > kTol) list.push_back(part);
    };

    if (s.shape == StairShape::Straight) {
        Strip strip;
        strip.name = "Escada", strip.width = s.width1;
        double u = 0;
        const auto put = [&](Part part, int treads) {
            if (!(part.length > kTol)) return;
            out.panels.push_back(f.panel(u, u + part.length, 0, s.width1, part.z0, part.z1, part.flight ? 0 : -1, treads));
            u += part.length;
            strip.parts.push_back(part);
        };
        put(level(s.start, out.z0, false, flat), 0);
        if (s.risers2 > 0) {
            put({run1, out.z0, zl, true, false, sloped}, s.risers1 - 1);
            put(level(s.landing, zl, true, flat), 0);
            put({run2, zl, out.z1, true, false, sloped}, s.risers2 - 1);
        } else {
            put({run1, out.z0, out.z1, true, false, sloped}, s.risers1 - 1);
        }
        put(level(s.end, out.z1, false, flat), 0);
        strip.from = f.line(0, 0, 0, s.width1), strip.to = f.line(u, 0, u, s.width1);
        strip.zFrom = out.z0, strip.zTo = out.z1, strip.fromGround = s.ground;
        out.strips = {strip};
    } else {
        const bool turnU = s.shape == StairShape::UShape;
        const double depth = turnU ? s.landing : s.width2;  // patamar no sentido do 1º lance
        const double fold = s.start + run1, far = fold + depth;
        Strip first, second;
        first.name = "1º lance", first.width = s.width1, second.name = "2º lance", second.width = s.width2;
        first.from = f.line(0, 0, 0, s.width1), first.zFrom = out.z0, first.zTo = zl, first.fromGround = s.ground;
        second.zFrom = zl, second.zTo = out.z1;
        add(first.parts, level(s.start, out.z0, false, flat));
        add(first.parts, {run1, out.z0, zl, true, false, sloped});
        if (s.start > kTol) out.panels.push_back(f.panel(0, s.start, 0, s.width1, out.z0, out.z0, -1, 0));
        out.panels.push_back(f.panel(s.start, fold, 0, s.width1, out.z0, zl, 0, s.risers1 - 1));
        const Part flight2{run2, zl, out.z1, true, false, sloped};
        if (turnU) {
            // A folga entre os lances também carrega o patamar: metade para cada faixa.
            const auto shared = [&](double width) {
                const double k = (width + s.gap / 2) / width;
                return level(depth, zl, true, {flat.dead * k, flat.live * k});
            };
            const double v0 = s.left ? s.width1 + s.gap : -s.gap - s.width2, v1 = v0 + s.width2;
            const double low = std::min(0.0, v0), high = std::max(s.width1, v1);
            out.panels.push_back(f.panel(fold, far, low, high, zl, zl, -1, 0));
            out.panels.push_back(f.panel(fold - run2, fold, v0, v1, zl, out.z1, 2, s.risers2 - 1));
            if (s.end > kTol) out.panels.push_back(f.panel(fold - run2 - s.end, fold - run2, v0, v1, out.z1, out.z1, -1, 0));
            add(first.parts, shared(s.width1));
            first.to = f.line(far, 0, far, s.width1);
            second.parts = {shared(s.width2), flight2};
            add(second.parts, level(s.end, out.z1, false, flat));
            second.from = f.line(far, v0, far, v1);
            const double last = fold - run2 - s.end;
            second.to = f.line(last, v0, last, v1);
        } else {
            // O 2º lance sai do patamar para +v (esquerda) ou -v (direita).
            const double edge = s.left ? s.width1 : 0, sign = s.left ? 1 : -1, back = s.left ? 0 : s.width1;
            const double last = edge + sign * run2, stop = last + sign * s.end;
            const int turn = s.left ? 1 : 3;
            out.panels.push_back(f.panel(fold, far, 0, s.width1, zl, zl, -1, 0));
            out.panels.push_back(f.panel(fold, far, edge, last, zl, out.z1, turn, s.risers2 - 1));
            if (s.end > kTol) out.panels.push_back(f.panel(fold, far, last, stop, out.z1, out.z1, -1, 0));
            add(first.parts, level(depth, zl, true, flat));
            first.to = f.line(far, 0, far, s.width1);
            second.parts = {level(s.width1, zl, true, flat), flight2};
            add(second.parts, level(s.end, out.z1, false, flat));
            second.from = f.line(fold, back, far, back);
            second.to = f.line(fold, stop, far, stop);
            Strip& main = s.carrier == 2 ? second : first;
            Strip& other = s.carrier == 2 ? first : second;
            (s.carrier == 2 ? other.toLanding : other.fromLanding) = true;
            out.carrier = s.carrier == 2 ? 1 : 0;
            main.carries = true;
            // O outro lance entra na principal com o vão até a borda do patamar, que dá a
            // maior reação ali.
            auto own = other.parts;
            std::erase_if(own, [](const Part& p) { return p.landing; });
            const Beam g = solve(own, 1, 0), q = solve(own, 0, 1);
            const Pressure rest = s.carrier == 2 ? Pressure{g.b, q.b} : Pressure{g.a, q.a};
            for (auto& p : main.parts)
                if (p.landing) p.load.dead += rest.dead / main.width, p.load.live += rest.live / main.width;
        }
        out.strips = {first, second};
    }
    if (!supports) return out;
    for (const Strip& strip : out.strips) {
        if (!strip.fromGround && !strip.fromLanding && beamsUnder(m, strip.from, strip.zFrom).empty())
            return refuse(missing(m, strip.from, strip.zFrom, strip.zFrom > out.z0 + kTol ? "no patamar" : "na partida") +
                          (strip.zFrom > out.z0 + kTol ? "" : ". Se ela nasce no chão, marque \"apoiada no solo\""));
        if (!strip.toLanding && beamsUnder(m, strip.to, strip.zTo).empty())
            return refuse(missing(m, strip.to, strip.zTo, strip.zTo < out.z1 - kTol ? "no patamar" : "na chegada"));
    }
    return out;
}

namespace {
bool over(const slabs::Region& slab, double x0, double x1, double y0, double y1) {
    const auto parts = slab.parts();
    return std::any_of(parts.begin(), parts.end(), [&](const Rect& r) { return overlaps(r, x0, x1, y0, y1); });
}
}

std::vector<int> slabsOver(const StructuralModel& m, const model::Stair& stair) {
    std::vector<int> out;
    const auto plan = layout(m, stair, false, false);
    for (const auto& [id, slab] : m.slabs()) {
        const auto r = slabs::region(m, slab);
        if (!r || r->z < plan.z0 + kFit || r->z > plan.z1 + kFit) continue;
        if (std::any_of(plan.panels.begin(), plan.panels.end(),
                        [&](const Panel& p) { return over(*r, p.x0, p.x1, p.y0, p.y1); }))
            out.push_back(id);
    }
    return out;
}

double shaftBottom(const StructuralModel& m, const model::Elevator& e) {
    double low = 1e30;
    for (const auto& [id, n] : m.nodes()) low = std::min(low, m.point3d(id).z);
    const auto r = slabs::rectangle(m, e.corners);
    return r && e.height > 0 ? std::max(low, r->z - e.height) : low;
}

std::vector<int> slabsOver(const StructuralModel& m, const model::Elevator& e) {
    std::vector<int> out;
    const auto shaft = slabs::rectangle(m, e.corners);
    if (!shaft) return out;
    const double bottom = shaftBottom(m, e);
    for (const auto& [id, slab] : m.slabs()) {
        const auto r = slabs::region(m, slab);
        // No piso de cima pode haver a laje do elevador; no fundo, a do poço.
        if (!r || r->z > shaft->z - kFit || r->z < bottom + kFit) continue;
        if (over(*r, shaft->x0, shaft->x1, shaft->y0, shaft->y1)) out.push_back(id);
    }
    return out;
}

namespace {
std::vector<int> bearingEdges(const model::Elevator& e) {
    return e.bearing == 1 ? std::vector<int>{0, 2} : e.bearing == 2 ? std::vector<int>{1, 3} : std::vector<int>{0, 1, 2, 3};
}
}

std::string check(const StructuralModel& m, const model::Elevator& e) {
    const auto r = slabs::rectangle(m, e.corners);
    if (!r) return "os cantos não formam um retângulo nivelado com os lados paralelos a X e Y";
    for (int edge = 0; edge < 4; ++edge)
        if (slabs::edgeBars(m, *r, edge).empty())
            return std::string("falta viga no lado de ") + slabs::kEdgeNames[edge] + ", no piso que recebe as cargas";
    return {};
}

bool any(const StructuralModel& m) { return !m.slabs().empty() || !m.stairs().empty() || !m.elevators().empty(); }

Floors pour(const StructuralModel& m, bool selfWeight, const slabs::MeshOptions& mesh) {
    Floors out;
    slabs::Loaded floor = slabs::loaded(m, selfWeight, mesh);
    out.errors = std::move(floor.errors);
    std::vector<std::pair<const model::Stair*, Layout>> stairs;
    for (const auto& [id, stair] : m.stairs()) {
        auto plan = layout(m, stair, selfWeight);
        if (!plan.error.empty()) out.errors.push_back("Escada ESC" + std::to_string(id) + ": " + plan.error + ".");
        else stairs.emplace_back(&stair, std::move(plan));
    }
    for (const auto& [id, elevator] : m.elevators())
        if (const auto why = check(m, elevator); !why.empty())
            out.errors.push_back("Elevador EL" + std::to_string(id) + ": " + why + ".");
    if (!out.errors.empty()) return out;
    out.model = std::move(floor.model);
    out.slabs = floor.total, out.slabWeight = floor.selfWeight, out.slabOf = std::move(floor.origin), out.meshed = floor.meshed;
    int next = out.model.loads().empty() ? 1 : out.model.loads().rbegin()->first + 1;
    for (const auto& [id, stair] : m.stairs()) out.model.removeStair(id);
    for (const auto& [id, elevator] : m.elevators()) out.model.removeElevator(id);

    for (const auto& [stair, plan] : stairs) {
        const double gamma = m.materials().at(stair->material).unitWeight;
        for (const Strip& strip : plan.strips) {
            const auto [a, b] = reactions(strip);
            if (strip.fromGround) out.stairGround += a.total() * strip.width;
            else if (!strip.fromLanding) spread(out.model, next, m, strip.from, strip.zFrom, a), out.stairs += a.total() * strip.width;
            if (!strip.toLanding) spread(out.model, next, m, strip.to, strip.zTo, b), out.stairs += b.total() * strip.width;
            if (!selfWeight) continue;
            for (const Part& p : strip.parts) {
                if (p.landing && (strip.fromLanding || strip.toLanding)) continue;  // conta na principal
                const double k = p.landing && stair->shape == StairShape::UShape ? strip.width + stair->gap / 2 : strip.width;
                out.stairWeight += gamma * k * p.length *
                                   (p.flight ? stair->thickness / std::cos(plan.angle) + plan.riser / 2 : stair->thickness);
            }
        }
    }
    for (const auto& [id, e] : m.elevators()) {
        const Rect r = *slabs::rectangle(m, e.corners);
        const auto edges = bearingEdges(e);
        for (int edge : edges) {
            const Side s = slabs::side(r, edge);
            const double middle = (s.from + s.to) / 2;
            const model::Point3 at = s.alongX ? model::Point3{middle, s.at, r.z} : model::Point3{s.at, middle, r.z};
            for (const auto& [value, action] :
                 {std::pair{e.machine + e.impact * e.suspended, model::Action::Permanent},
                  std::pair{e.impact * e.capacity, model::Action::Live}}) {
                if (!(value > 0)) continue;
                const double force = value / static_cast<double>(edges.size());
                model::Load load{next++, model::LoadType::PointForce, -force};
                load.action = action;
                if (const auto node = m.nodeAtPoint(at)) {
                    load.node = *node;
                } else if (const auto bar = m.element3d(at)) {
                    const auto start = m.point3d(m.elements().at(*bar).start);
                    const double s0 = std::abs(middle - (s.alongX ? start.x : start.y));
                    load.segments = {{*bar, s0, s0}};
                }
                out.model.insertLoad(load);
                out.elevators += force;
            }
        }
    }
    return out;
}

namespace {
// Linha do patamar que vai a uma viga, e a cota dela.
std::optional<std::pair<Side, double>> landingLine(const StructuralModel& m, const model::Stair& stair) {
    const auto plan = layout(m, stair, false, false);
    if (!plan.error.empty()) return std::nullopt;
    if (stair.shape == StairShape::Straight) return std::nullopt;
    for (const Strip& strip : plan.strips) {
        if (&strip == &plan.strips.front() && !strip.toLanding) return std::pair{strip.to, strip.zTo};
        if (&strip == &plan.strips.back() && !strip.fromLanding) return std::pair{strip.from, strip.zFrom};
    }
    return std::nullopt;
}
}

bool needsLandingBeam(const StructuralModel& m, const model::Stair& stair) {
    const auto plan = layout(m, stair, false, false);
    if (!plan.error.empty() || stair.shape == StairShape::Straight) return false;
    const auto& first = plan.strips.front();
    const auto& last = plan.strips.back();
    return (!first.toLanding && beamsUnder(m, first.to, first.zTo).empty()) ||
           (!last.fromLanding && beamsUnder(m, last.from, last.zFrom).empty());
}

std::optional<std::string> addLandingBeam(StructuralModel& m, const model::Stair& stair, ElementId* created) {
    auto found = landingLine(m, stair);
    if (!found) return "Esta escada não tem patamar apoiado em viga.";
    auto [line, z] = *found;
    if (stair.shape == StairShape::UShape) {
        // Uma viga só para os dois lances.
        const auto plan = layout(m, stair, false, false);
        const Side other = plan.strips.back().from;
        line.from = std::min(line.from, other.from), line.to = std::max(line.to, other.to);
    }
    // O pilar mais próximo de cada lado, no alinhamento e passando pela cota do patamar.
    double low = -1e30, high = 1e30;
    for (const auto& [id, e] : m.elements()) {
        if (!m.vertical(id)) continue;
        const auto a = m.point3d(e.start), b = m.point3d(e.end);
        if (std::min(a.z, b.z) > z + kTol || std::max(a.z, b.z) < z - kTol) continue;
        if (std::abs((line.alongX ? a.y : a.x) - line.at) > kFit) continue;
        const double t = line.alongX ? a.x : a.y;
        if (t <= line.from + kFit) low = std::max(low, t);
        if (t >= line.to - kFit) high = std::min(high, t);
    }
    if (low < -1e29 || high > 1e29)
        return "Não há pilar nos dois lados do patamar (cota " + metresText(z) + " m) para apoiar a viga: desenhe-a.";
    // A posição exata é a dos pilares, até kFit da linha calculada.
    double at = line.at;
    for (const auto& [id, e] : m.elements()) {
        if (!m.vertical(id)) continue;
        const auto a = m.point3d(e.start);
        const double t = line.alongX ? a.x : a.y, across = line.alongX ? a.y : a.x;
        if (std::abs(t - low) < kTol && std::abs(across - line.at) <= kFit) at = across;
    }
    // A viga de chegada empresta a seção e o material.
    const auto plan = layout(m, stair, false, false);
    const auto above = beamsUnder(m, plan.strips.back().to, plan.strips.back().zTo);
    StructuralModel next = m;
    const auto node = [&](double t, NodeId& out) -> std::optional<std::string> {
        const model::Point3 p = line.alongX ? model::Point3{t, at, z} : model::Point3{at, t, z};
        if (const auto there = next.nodeAtPoint(p)) {
            out = *there;
            return std::nullopt;
        }
        return next.addNode3d(p, true, &out);
    };
    NodeId a = 0, b = 0;
    ElementId made = 0;
    if (const auto error = node(low, a)) return error;
    if (const auto error = node(high, b)) return error;
    if (const auto error = next.addElement(a, b, &made)) return error;
    if (!above.empty()) {
        const auto& like = m.elements().at(above.front());
        if (like.material || like.section)
            if (const auto error = next.assign({made}, like.material ? std::optional(like.material) : std::nullopt,
                                               like.section ? std::optional(like.section) : std::nullopt))
                return error;
    }
    m = std::move(next);
    if (created) *created = made;
    return std::nullopt;
}

std::vector<Bay> bays(const StructuralModel& m) {
    std::vector<Bay> out;
    std::set<long> levels;  // milímetros
    for (const auto& [id, e] : m.elements())
        if (m.level(id)) levels.insert(std::lround(m.point3d(e.start).z * 1000));
    for (const auto& corners : slabs::bays(m)) {
        const auto r = slabs::rectangle(m, corners);
        if (!r) continue;
        // Vão que já tem escada não está livre.
        const bool taken = std::any_of(m.stairs().begin(), m.stairs().end(), [&](const auto& item) {
            const auto plan = layout(m, item.second, false, false);
            return std::abs(plan.z1 - r->z) < kFit && std::any_of(plan.panels.begin(), plan.panels.end(), [&](const Panel& p) {
                       return overlaps(*r, p.x0, p.x1, p.y0, p.y1);
                   });
        });
        if (taken) continue;
        // O piso de vigas logo abaixo: de preferência com viga nos quatro lados, porque a viga
        // de um patamar, no meio da altura, não é um piso.
        for (int wanted : {4, 1}) {
            const auto below = std::find_if(levels.rbegin(), levels.rend(), [&](long level) {
                const double z = static_cast<double>(level) / 1000;
                if (z > r->z - 1.0) return false;
                int sides = 0;
                for (int edge = 0; edge < 4; ++edge) sides += !beamsUnder(m, slabs::side(*r, edge), z).empty();
                return sides >= wanted;
            });
            if (below == levels.rend()) continue;
            out.push_back({*r, static_cast<double>(*below) / 1000, r->z});
            break;
        }
    }
    return out;
}

std::optional<std::string> fit(const StructuralModel& m, const Bay& bay, int side, model::Stair& s) {
    const Rect& r = bay.rect;
    // Quem parte do lado "side" sobe para dentro do vão; o canto fica à direita.
    static constexpr int kDirection[4] = {1, 2, 3, 0};
    const double cornerX = side == 0 || side == 1 ? r.x1 : r.x0, cornerY = side == 1 || side == 2 ? r.y1 : r.y0;
    s.direction = kDirection[side];
    const double along = side % 2 == 0 ? r.ly() : r.lx(), across = side % 2 == 0 ? r.lx() : r.ly();
    s.rise = bay.z1 - bay.z0;
    const int total = std::max(2, static_cast<int>(std::ceil(s.rise / 0.18 - 1e-6)));
    s.tread = 0.28, s.start = s.end = 0;
    const auto room = [](double needed, double there, const std::string& what) {
        return "Não cabe: " + what + " precisa de " + metresText(needed) + " m e o vão tem " + metresText(there) + " m.";
    };
    double offset = 0;  // do canto direito até a escada
    if (s.shape == StairShape::Straight) {
        const bool split = s.rise > 3.2 + 1e-9;
        s.width1 = s.width2 = across;
        s.risers1 = split ? (total + 1) / 2 : total, s.risers2 = split ? total - s.risers1 : 0;
        if (split) s.landing = std::max(1.2, s.landing);
        const double run = (s.risers1 - 1) * s.tread + (split ? s.landing + (s.risers2 - 1) * s.tread : 0);
        if (run > along + kTol) return room(run, along, "a escada reta");
        s.start = s.end = (along - run) / 2;
    } else if (s.shape == StairShape::UShape) {
        s.width1 = s.width2 = (across - s.gap) / 2;
        if (s.width1 < 0.6) return room(1.2 + s.gap, across, "a largura dos dois lances");
        s.risers1 = (total + 1) / 2, s.risers2 = total - s.risers1;
        const double run1 = (s.risers1 - 1) * s.tread, run2 = (s.risers2 - 1) * s.tread;
        s.landing = std::min(std::max(s.width1, 0.8), along - run1);
        if (s.landing < 0.8 - kTol) return room(run1 + 0.8, along, "a escada em U");
        s.start = along - s.landing - run1, s.end = along - s.landing - run2;
        if (!s.left) offset = s.gap + s.width2;
    } else {
        double best = -1;
        int choice = 0;
        for (int n = 2; n <= total - 2; ++n) {
            const double w2 = along - (n - 1) * s.tread, w1 = across - (total - n - 1) * s.tread;
            if (std::min(w1, w2) > best + kTol) best = std::min(w1, w2), choice = n;
        }
        if (best < 0.8) return "Não cabe: a escada em L ficaria com lance de menos de 80 cm de largura neste vão.";
        s.risers1 = choice, s.risers2 = total - choice;
        s.width2 = along - (s.risers1 - 1) * s.tread, s.width1 = across - (s.risers2 - 1) * s.tread;
        if (!s.left) offset = across - s.width1;
    }
    // Nó de referência: o mais próximo do canto na cota de saída.
    const int c = kCos[s.direction], n = kSin[s.direction];
    const double x = cornerX - n * offset, y = cornerY + c * offset;
    double nearest = 1e30;
    s.node = 0;
    for (const auto& [id, node] : m.nodes()) {
        const auto p = m.point3d(id);
        if (std::abs(p.z - bay.z0) > kFit) continue;
        const double d = std::hypot(p.x - x, p.y - y);
        if (d < nearest - kTol) nearest = d, s.node = id, s.dx = x - p.x, s.dy = y - p.y;
    }
    if (!s.node) return "Não há nó na cota de saída.";
    for (double* v : {&s.dx, &s.dy, &s.start, &s.end})
        if (std::abs(*v) < 1e-9) *v = 0;
    if (s.shape == StairShape::LShape) {
        // Vale o lance que tiver a viga do patamar.
        for (int carrier : {1, 2}) {
            s.carrier = carrier;
            if (layout(m, s, false).error.empty()) return std::nullopt;
        }
        s.carrier = 1;
    }
    return std::nullopt;
}
}
