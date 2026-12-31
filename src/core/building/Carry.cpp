#include "core/building/Carry.h"

#include "core/model/Axes.h"
#include "core/sections/Shapes.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace viga::building {
namespace {
using namespace model;
constexpr double kPi = std::numbers::pi;
constexpr double kAligned = 1e-9;

double distance(Point3 a, Point3 b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z); }
bool same(Point3 a, Point3 b) { return distance(a, b) <= 2 * kCoincidence; }

void note(Fragment& out, const std::string& text) {
    if (std::find(out.notes.begin(), out.notes.end(), text) == out.notes.end()) out.notes.push_back(text);
}

// Em planta, só espelhos e giros que levam X e Y a X e Y; a vertical continua vertical.
bool square(const Motion& t) {
    return std::abs(std::abs(t.r[2][2]) - 1) < kAligned && (std::abs(t.r[0][0]) < kAligned || std::abs(t.r[0][1]) < kAligned);
}
bool turnsPlan(const Motion& t) { return std::abs(t.r[0][0]) < 0.5; }  // X vira Y

double wrapped(double angle) {
    double a = std::remainder(angle, 2 * kPi);
    if (a <= -kPi + 1e-9) a += 2 * kPi;
    const double degrees = std::round(a * 180 / kPi);  // graus inteiros sem resto
    return std::abs(a - degrees * kPi / 180) < 1e-9 ? degrees * kPi / 180 + 0.0 : a;
}

// A mesma barra, com o início e o fim na ordem do modelo.
bool swapped(Point3 a, Point3 b) {
    const bool sameX = std::abs(a.x - b.x) <= kCoincidence, sameY = std::abs(a.y - b.y) <= kCoincidence;
    return !(!sameX ? a.x < b.x : !sameY ? a.y < b.y : a.z < b.z);
}

struct Turned {
    double roll = 0;
    bool swapLegs = false;  // cantoneira de abas diferentes
    bool exact = true;
};

// Giro da seção no lugar novo. Entre os que dão o mesmo desenho, o mais perto do que ela tinha: um pilar
// retangular espelhado não passa a ter "180°".
Turned turned(const Section* section, double roll, const Motion& motion, const Axes& old, const Axes& plain) {
    const Point3 y = motion.direction(old.y), z = motion.direction(old.z);
    const bool flipped = dot(cross(plain.x, y), z) < 0;
    const auto angle = [&](Point3 v) { return std::atan2(dot(v, plain.z), dot(v, plain.y)); };
    const std::string shape = section ? section->shape : "custom";
    Turned out;
    std::vector<double> ways{0};
    double base = angle(y);
    if (shape == "circle" || shape == "circular_tube") return {roll};
    if (shape == "square") ways = {0, kPi / 2, kPi, -kPi / 2};
    else if (shape == "u" || shape == "ue" || shape == "ud") ways = {flipped ? kPi : 0};
    else if (shape == "ze") ways = {0, kPi}, out.exact = !flipped;
    else if (shape == "l") {
        if (flipped) {  // a aba de pé passa a ser a deitada
            base = angle(z);
            out.swapLegs = std::abs(section->dimensions.at(0) - section->dimensions.at(1)) > 1e-9;
        }
    } else if (shape != "t" && shape != "t_inverted" && shape != "cr") ways = {0, kPi};
    double best = 1e9;
    for (const double way : ways) {
        const double candidate = wrapped(base + way), off = std::abs(std::remainder(candidate - roll, 2 * kPi));
        if (off < best - 1e-9) best = off, out.roll = candidate;
    }
    return out;
}

int swappedLegs(StructuralModel& m, int id) {
    Section made = m.sections().at(id);
    std::swap(made.dimensions.at(0), made.dimensions.at(1));
    for (const auto& [other, s] : m.sections())
        if (s.shape == made.shape && s.dimensions == made.dimensions) return other;
    const auto p = sections::compute(made.shape, made.dimensions);
    if (!p) return id;
    made.id = 0, made.name += " (espelhada)", made.area = p->area, made.inertia = p->inertia;
    int created = 0;
    return m.putSection(made, &created) ? id : created;
}

// O apoio trava as mesmas direções, já viradas. Vazio: num eixo inclinado isso não existe.
std::optional<Support> turned(const Support& s, const Motion& t) {
    const auto carry = [&](std::array<bool, 3> held) -> std::optional<std::array<bool, 3>> {
        std::array<bool, 3> out{};
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) {
                double sum = 0;
                for (int k = 0; k < 3; ++k) sum += held[k] * t.r[i][k] * t.r[j][k];
                if (i != j ? std::abs(sum) > 1e-6 : std::abs(sum) > 1e-6 && std::abs(sum - 1) > 1e-6) return {};
                if (i == j) out[i] = sum > 0.5;
            }
        return out;
    };
    const auto moves = carry({s.ux, s.ud, s.uy}), turns = carry({s.rx, s.rz, s.rv});
    if (!moves || !turns) return {};
    Support out;
    out.ux = (*moves)[0], out.ud = (*moves)[1], out.uy = (*moves)[2];
    out.rx = (*turns)[0], out.rz = (*turns)[1], out.rv = (*turns)[2];
    return out;
}

std::optional<Facing> turned(Facing f, const Motion& t) {
    const Point3 to = t.direction(f == Facing::Down ? Point3{0, 0, -1} : f == Facing::Up ? Point3{0, 0, 1}
                                  : f == Facing::Left ? Point3{-1, 0, 0} : Point3{1, 0, 0});
    if (std::abs(to.z) > 1 - kAligned) return to.z < 0 ? Facing::Down : Facing::Up;
    if (std::abs(to.x) > 1 - kAligned) return to.x < 0 ? Facing::Left : Facing::Right;
    return {};
}

// O vento que empurrava para +X empurra, na cópia espelhada, para −X.
std::optional<Action> turned(Action a, const Motion& t) {
    if (!isWind(a)) return a;
    const int way = windDirection(a);
    const double sign = way % 2 ? -1 : 1;
    const Point3 to = t.direction(way < 2 ? Point3{sign, 0, 0} : Point3{0, sign, 0});
    int now = -1;
    if (std::abs(to.x) > 1 - kAligned) now = to.x > 0 ? 0 : 1;
    else if (std::abs(to.y) > 1 - kAligned) now = to.y > 0 ? 2 : 3;
    if (now < 0) return {};
    return static_cast<Action>(static_cast<int>(a) - way + now);
}

// Uma carga pode virar até três: a que ficou inclinada em relação aos eixos é decomposta.
void carryLoad(Fragment& out, const Fragment::CopiedLoad& load, const Motion& t, const std::vector<Axes>& now) {
    std::vector<Fragment::CopiedLoad> made;
    const auto put = [&](const Load& spec, const Fragment::Spread& part, double k) {
        Fragment::Spread moved = part;
        moved.first *= k, moved.last *= k;
        for (auto& other : made)
            if (other.spec.direction == spec.direction && other.spec.axis == spec.axis && other.spec.type == spec.type && other.spec.offset == spec.offset)
                return other.parts.push_back(moved);
        made.push_back({spec, {moved}});
    };
    Load spec = load.spec;
    if (const auto action = turned(spec.action, t)) spec.action = *action;
    else note(out, "Carga de vento em eixo inclinado: a cópia ficou no mesmo caso de vento. Confira.");
    const auto moments = [&](Load like, const Fragment::Spread& part, Point3 v) {
        like.type = LoadType::PointMoment, like.direction = LoadDirection::Y, like.offset = 0, like.valueEnd.reset();
        const std::pair<MomentAxis, double> parts[] = {{MomentAxis::X, v.x}, {MomentAxis::Front, -v.y}, {MomentAxis::Z, v.z}};
        for (const auto& [axis, k] : parts)
            if (std::abs(k) > kAligned) like.axis = axis, put(like, part, k);
    };
    const auto forces = [&](Load like, const Fragment::Spread& part, Point3 v) {
        const std::pair<LoadDirection, double> parts[] = {{LoadDirection::X, v.x}, {LoadDirection::Depth, v.y}, {LoadDirection::Y, v.z}};
        for (const auto& [direction, k] : parts)
            if (std::abs(k) > kAligned) like.direction = direction, put(like, part, k);
    };
    for (const auto& old : load.parts) {
        Fragment::Spread part = old;
        part.a = t(old.a), part.b = t(old.b);
        // O que está no eixo continua servindo aos dois lados: repetir dobraria a carga.
        if ((same(part.a, old.a) && same(part.b, old.b)) || (same(part.a, old.b) && same(part.b, old.a))) continue;
        part.up = t.direction(old.up);
        if (spec.type == LoadType::PointMoment) {
            const Point3 v = spec.axis == MomentAxis::X ? Point3{1, 0, 0} : spec.axis == MomentAxis::Z ? Point3{0, 0, 1} : Point3{0, -1, 0};
            moments(spec, part, scaled(t.direction(v), t.mirrored() ? -1 : 1));
            continue;
        }
        // O y local que a barra copiada passou a ter.
        double side = 0;
        if (part.bar >= 0)
            if (const double k = dot(part.up, now[static_cast<std::size_t>(part.bar)].y); std::abs(std::abs(k) - 1) < 1e-6) side = k > 0 ? 1 : -1;
        Load like = spec;
        Point3 way;
        double k = 1;
        switch (spec.direction) {
        case LoadDirection::X: way = {1, 0, 0}; break;
        case LoadDirection::Depth: way = {0, 1, 0}; break;
        case LoadDirection::Local: way = old.up; break;
        case LoadDirection::Y: way = {0, 0, 1}; break;
        case LoadDirection::ProjectedY: {
            way = {0, 0, 1};
            const double length = distance(old.a, old.b);
            if (length > kCoincidence) k = std::hypot(old.b.x - old.a.x, old.b.y - old.a.y) / length;
            break;
        }
        }
        const Point3 force = t.direction(way);
        if (spec.offset != 0) {
            if (side) {
                like.offset = spec.offset * side;
            } else {
                moments(spec, part, cross(scaled(part.up, spec.offset), force));
                like.offset = 0;
            }
        }
        if (spec.direction == LoadDirection::Local && side) put(like, part, side);
        else if (spec.direction == LoadDirection::ProjectedY && std::abs(std::abs(force.z) - 1) < kAligned) put(like, part, force.z > 0 ? 1 : -1);
        else forces(like, part, scaled(force, k));
    }
    if (made.size() > 1) note(out, "Cargas que ficaram inclinadas em relação aos eixos foram divididas em componentes.");
    for (auto& one : made) out.loads.push_back(std::move(one));
}

std::vector<PlanPoint> turned(const std::vector<PlanPoint>& loop, const Motion& t) {
    std::vector<PlanPoint> out;
    for (const auto& p : loop) {
        const Point3 q = t.direction({p[0], p[1], 0});
        out.push_back({std::round(q.x * 1e9) / 1e9 + 0.0, std::round(q.y * 1e9) / 1e9 + 0.0});
    }
    if (t.mirrored() != (t.r[2][2] < 0)) std::reverse(out.begin(), out.end());  // o mesmo sentido de antes
    return out;
}
}

std::optional<std::string> obstacle(const StructuralModel& m, const Fragment& piece, const Motion& motion) {
    // Alguma coisa cai fora do original? Um trecho simétrico em torno do eixo é a própria imagem.
    bool moves = false;
    const auto known = [&](Point3 p) {
        return std::any_of(piece.vertices.begin(), piece.vertices.end(), [&](const auto& v) { return same(v.at, p); });
    };
    for (const auto& v : piece.vertices) moves |= !known(motion(v.at));
    for (const auto& bar : piece.bars) {
        if (moves) break;
        const Point3 p = motion(piece.vertices[bar.a].at), q = motion(piece.vertices[bar.b].at);
        moves = std::none_of(piece.bars.begin(), piece.bars.end(), [&](const auto& other) {
            const Point3 a = piece.vertices[other.a].at, b = piece.vertices[other.b].at;
            return (same(p, a) && same(q, b)) || (same(p, b) && same(q, a));
        });
    }
    if (piece.vertices.empty())
        for (const auto& load : piece.loads)
            for (const auto& part : load.parts) moves |= !same(motion(part.a), part.a) || !same(motion(part.b), part.b);
    if (!moves) return "A cópia cairia em cima do original. Escolha outro ponto ou outra direção.";
    const auto through = [&](Point3 a, Point3 b) {  // a cópia se sobrepõe a um pedaço da própria barra
        const Point3 p = motion(a), q = motion(b);
        if ((same(p, a) && same(q, b)) || (same(p, b) && same(q, a))) return false;
        const Point3 d{b.x - a.x, b.y - a.y, b.z - a.z};
        const double length = std::sqrt(dot(d, d));
        const Point3 u = scaled(d, 1 / length);
        double lo = 1e18, hi = -1e18;
        for (const Point3 e : {p, q}) {
            const Point3 w{e.x - a.x, e.y - a.y, e.z - a.z};
            const double s = dot(w, u);
            if (distance(w, scaled(u, s)) > 2 * kCoincidence) return false;
            lo = std::min(lo, s), hi = std::max(hi, s);
        }
        return std::min(hi, length) - std::max(lo, 0.0) > 2 * kCoincidence;
    };
    for (const auto& bar : piece.bars)
        if (through(piece.vertices[bar.a].at, piece.vertices[bar.b].at)) {
            const int id = bar.properties.id;
            return "O eixo corta a barra " + (m.elements().count(id) ? m.elementName(id) : std::to_string(id)) +
                   ": a cópia cairia em cima de um pedaço dela. Use a ponta ou o meio da barra.";
        }
    return {};
}

Fragment carried(StructuralModel& m, const Fragment& piece, const Motion& t) {
    Fragment out = piece;
    out.loads.clear(), out.floors.clear(), out.stairs.clear(), out.elevators.clear(), out.footings.clear();
    bool lostSupport = false;
    for (auto& v : out.vertices) {
        const Point3 old = v.at;
        v.at = t(old);
        if (!v.support) continue;
        if (same(old, v.at)) {
            v.support.reset(), v.facing.reset();
            continue;
        }
        v.support = turned(*v.support, t);
        lostSupport |= !v.support;
        if (v.facing) v.facing = turned(*v.facing, t);
        if (!v.support) v.facing.reset();
    }
    if (lostSupport) note(out, "Apoio que trava só algumas direções não existe em eixo inclinado: não foi copiado.");

    std::vector<Axes> before, now;
    std::vector<char> crossed;  // b e h da seção trocaram de lugar
    int zees = 0;
    for (auto& bar : out.bars) {
        Element& p = bar.properties;
        const Axes old = axesOf(piece.vertices[bar.a].at, piece.vertices[bar.b].at, p.roll);
        if (swapped(out.vertices[bar.a].at, out.vertices[bar.b].at)) {
            std::swap(bar.a, bar.b), std::swap(p.releaseStart, p.releaseEnd), std::swap(p.springStart, p.springEnd);
        }
        const Point3 a = out.vertices[bar.a].at, b = out.vertices[bar.b].at;
        const Section* section = m.sections().count(p.section) ? &m.sections().at(p.section) : nullptr;
        const Turned fit = turned(section, p.roll, t, old, axesOf(a, b, 0));
        p.roll = fit.roll;
        if (fit.swapLegs) p.section = swappedLegs(m, p.section);
        zees += !fit.exact;
        before.push_back(old), now.push_back(axesOf(a, b, p.roll));
        crossed.push_back(std::abs(dot(t.direction(old.y), now.back().y)) < 0.5);
    }
    if (zees) note(out, std::to_string(zees) + " perfil(is) Z ficaram com a aba virada para o mesmo lado do original: confira a posição deles.");

    bool wind = false;
    for (const auto& load : piece.loads) {
        if (madeByWind(load.spec.origin)) wind = true;
        else carryLoad(out, load, t, now);
    }
    if (wind) note(out, "O vento calculado pelo programa não foi copiado: refaça-o para a estrutura inteira");

    const bool plan = square(t), upright = plan && t.r[2][2] > 0;
    const auto swapWay = [&](int way, int x, int y) { return !turnsPlan(t) ? way : way == x ? y : way == y ? x : way; };
    for (Fragment::Floor floor : piece.floors) {
        if (!plan) {
            note(out, "Lajes só existem com os lados em X e Y, na horizontal: não foram copiadas.");
            break;
        }
        Slab& s = floor.properties;
        const auto whole = [&](const Fragment::Floor& f, const std::vector<Fragment::Vertex>& at) {
            std::vector<std::array<long long, 3>> points;
            const Point3 o = at[f.corners[0]].at;
            for (const auto& p : f.properties.outline)
                points.push_back({std::llround((o.x + p[0]) * 1e4), std::llround((o.y + p[1]) * 1e4), std::llround(o.z * 1e4)});
            std::sort(points.begin(), points.end());
            return points;
        };
        const auto original = floor;
        s.outline = turned(s.outline, t);
        for (auto& hole : s.openings) hole = turned(hole, t);
        s.way = swapWay(s.way, 2, 3), s.ribs.way = swapWay(s.ribs.way, 1, 2);
        if (s.freeform() && whole(floor, out.vertices) == whole(original, piece.vertices)) continue;  // simétrica em torno do eixo
        out.floors.push_back(floor);
    }
    for (Fragment::Flight flight : piece.stairs) {
        if (!upright) {
            note(out, "Escadas não foram copiadas: o 1º lance precisa subir em X ou em Y.");
            break;
        }
        Stair& s = flight.properties;
        const double dx = s.direction == 0 ? 1 : s.direction == 2 ? -1 : 0, dy = s.direction == 1 ? 1 : s.direction == 3 ? -1 : 0;
        Point3 corner{s.dx, s.dy, 0};
        if (t.mirrored()) {  // o canto direito passa a ser o esquerdo
            corner = sum(corner, scaled({-dy, dx, 0}, s.width1));
            s.left = !s.left;
        }
        const Point3 way = t.direction({dx, dy, 0}), at = t.direction(corner);
        s.direction = std::abs(way.x) > 0.5 ? (way.x > 0 ? 0 : 2) : way.y > 0 ? 1 : 3;
        s.dx = std::round(at.x * 1e9) / 1e9 + 0.0, s.dy = std::round(at.y * 1e9) / 1e9 + 0.0;
        out.stairs.push_back(flight);
    }
    for (Fragment::Shaft shaft : piece.elevators) {
        if (!upright) {
            note(out, "Poços de elevador só existem com os lados em X e Y: não foram copiados.");
            break;
        }
        shaft.properties.bearing = swapWay(shaft.properties.bearing, 1, 2);
        out.elevators.push_back(shaft);
    }
    for (Fragment::Base base : piece.footings) {
        if (!out.vertices[base.vertex].support) continue;
        // O bloco de três estacas aponta para um lado.
        if (!upright || (base.properties.kind == FootingKind::PileCap && base.properties.piles == 3)) {
            note(out, "Algumas fundações não foram copiadas: refaça-as em Fundações.");
            continue;
        }
        if (turnsPlan(t)) {
            std::swap(base.properties.a, base.properties.b);
            if (base.properties.kind == FootingKind::PileCap) base.properties.turned = !base.properties.turned;
        }
        out.footings.push_back(base);
    }
    for (auto& detail : out.details) {
        if (!detail.column || detail.elements.empty()) continue;
        // Os lados são os da barra de baixo; de cabeça para baixo, ela é outra.
        const auto lowest = [&](const Fragment& f) {
            return static_cast<std::size_t>(*std::min_element(detail.elements.begin(), detail.elements.end(), [&](int a, int b) {
                const auto &p = f.bars[static_cast<std::size_t>(a)], &q = f.bars[static_cast<std::size_t>(b)];
                return std::min(f.vertices[p.a].at.z, f.vertices[p.b].at.z) < std::min(f.vertices[q.a].at.z, f.vertices[q.b].at.z);
            }));
        };
        const auto was = lowest(piece), is = lowest(out);
        const Point3 lean = t.direction(sum(scaled(before[was].y, detail.alignH), scaled(before[was].z, detail.alignB)));
        detail.alignH = static_cast<int>(std::lround(dot(lean, now[is].y))), detail.alignB = static_cast<int>(std::lround(dot(lean, now[is].z)));
        if (crossed[was]) std::swap(detail.barsB, detail.barsH);
    }
    return out;
}

PasteReport paste(StructuralModel& m, const Fragment& piece, const Motion& motion, int copies, const PasteOptions& options) {
    PasteReport report;
    for (int k = 1; k <= copies; ++k) {
        const Fragment moved = carried(m, piece, motion.power(k));
        report.add(model::paste(m, moved, {}, 1, options));
        for (const auto& text : moved.notes)
            if (std::find(report.problems.begin(), report.problems.end(), text) == report.problems.end()) report.problems.push_back(text);
    }
    return report;
}
}
