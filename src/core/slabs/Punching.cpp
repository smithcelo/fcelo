#include "core/slabs/Punching.h"

#include "core/concrete/Formulas.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace viga::slabs {
namespace {
constexpr double kPi = std::numbers::pi;
constexpr double kFar = 1e9;

// Pedaço do contorno: meio, comprimento e o quanto dele conta.
struct Sample {
    double x = 0, y = 0, length = 0;
};

// O contorno inteiro, paralelo ao pilar: lados retos e arcos nos cantos.
std::vector<Sample> trace(const PunchingColumn& column, double distance) {
    std::vector<Sample> out;
    const double r = column.radius + distance;
    const auto arc = [&](const Point2& at, double from, double sweep) {
        const int n = std::max(8, static_cast<int>(std::ceil(sweep / (kPi / 180))));
        for (int i = 0; i < n; ++i) {
            const double t = from + sweep * (i + 0.5) / n;
            out.push_back({at[0] + r * std::cos(t), at[1] + r * std::sin(t), r * sweep / n});
        }
    };
    if (column.round()) {
        arc(column.hull.front(), 0, 2 * kPi);
        return out;
    }
    const std::size_t n = column.hull.size();
    for (std::size_t i = 0; i < n; ++i) {
        const auto &a = column.hull[i], &b = column.hull[(i + 1) % n], &c = column.hull[(i + 2) % n];
        const double dx = b[0] - a[0], dy = b[1] - a[1], length = std::hypot(dx, dy);
        const double nx = dy / length, ny = -dx / length;  // para fora, no sentido anti-horário
        constexpr int kParts = 200;
        for (int k = 0; k < kParts; ++k) {
            const double t = (k + 0.5) / kParts;
            out.push_back({a[0] + dx * t + nx * r, a[1] + dy * t + ny * r, length / kParts});
        }
        if (!(r > 0)) continue;
        const double from = std::atan2(ny, nx);
        double sweep = std::atan2(-(c[0] - b[0]), c[1] - b[1]) - from;
        while (sweep < -1e-12) sweep += 2 * kPi;
        arc(b, from, sweep);
    }
    return out;
}

double distanceTo(const PunchingColumn& column, double x, double y) {
    if (column.round()) return std::max(0.0, std::hypot(x - column.hull[0][0], y - column.hull[0][1]) - column.radius);
    double best = kFar;
    bool in = true;
    for (std::size_t i = 0; i < column.hull.size(); ++i) {
        const auto &a = column.hull[i], &b = column.hull[(i + 1) % column.hull.size()];
        const double dx = b[0] - a[0], dy = b[1] - a[1];
        in = in && dx * (y - a[1]) - dy * (x - a[0]) >= 0;
        const double t = std::clamp(((x - a[0]) * dx + (y - a[1]) * dy) / (dx * dx + dy * dy), 0.0, 1.0);
        best = std::min(best, std::hypot(x - a[0] - t * dx, y - a[1] - t * dy));
    }
    return in ? 0 : best;
}

// A abertura fica entre as tangentes que passam por este ponto do contorno, vistas do pilar?
bool shadowed(const std::vector<Point2>& hole, double x, double y) {
    for (std::size_t i = 0; i < hole.size(); ++i) {
        const auto &a = hole[i], &b = hole[(i + 1) % hole.size()];
        // Raio t·(x, y), t > 0, contra o lado a + s·(b − a).
        const double ex = b[0] - a[0], ey = b[1] - a[1], det = x * -ey + ex * y;
        if (std::abs(det) < 1e-14) continue;
        const double t = (a[0] * -ey + ex * a[1]) / det, s = (x * a[1] - y * a[0]) / det;
        if (t > 0 && s >= -1e-9 && s <= 1 + 1e-9) return true;
    }
    return false;
}

struct Edges {
    std::array<bool, 4> free{};
    std::array<double, 4> gap{kFar, kFar, kFar, kFar};  // da face do pilar à borda
};
// Bordas livres paralelas aos eixos: a borda que o contorno a "distance" alcança.
Edges edgesOf(const PunchingInput& in, double distance) {
    Edges out;
    if (!in.inside) return out;
    const auto low = in.column.low(), high = in.column.high();
    for (std::size_t k = 0; k < 4; ++k) {
        const std::size_t axis = k / 2, other = 1 - axis;
        const double sign = k % 2 ? 1 : -1, face = sign > 0 ? high[axis] : low[axis];
        const auto slabAt = [&](double out_) {
            // Pelo menos metade da largura do pilar tem laje na frente.
            int held = 0;
            for (double t : {0.1, 0.5, 0.9}) {
                Point2 p{};
                p[axis] = face + sign * out_, p[other] = low[other] + t * (high[other] - low[other]);
                held += in.inside(p[0], p[1]);
            }
            return held >= 2;
        };
        const double step = std::max(distance / 100, 0.002);
        for (double t = step; t <= distance * (1 + 1e-9); t += step)
            if (!slabAt(t)) {
                out.gap[k] = t - step, out.free[k] = true;
                break;
            }
    }
    return out;
}

// Aberturas a menos de 8d do pilar.
std::vector<const std::vector<Point2>*> nearHoles(const PunchingInput& in) {
    std::vector<const std::vector<Point2>*> near;
    for (const auto& hole : in.openings) {
        double best = kFar;
        for (std::size_t i = 0; i < hole.size(); ++i)
            for (int k = 0; k < 10; ++k) {
                const auto &a = hole[i], &b = hole[(i + 1) % hole.size()];
                best = std::min(best, distanceTo(in.column, a[0] + (b[0] - a[0]) * k / 10, a[1] + (b[1] - a[1]) * k / 10));
            }
        if (best < 8 * in.d) near.push_back(&hole);
    }
    return near;
}

// O contorno com as bordas livres: reduced encurta os lados perpendiculares à borda.
Contour measure(const PunchingInput& in, double distance, const std::array<bool, 4>& free, bool reduced, std::vector<Sample>* kept = nullptr) {
    Contour out;
    out.distance = distance;
    const auto low = in.column.low(), high = in.column.high();
    std::array<double, 2> from{-kFar, -kFar}, to{kFar, kFar};
    for (std::size_t axis = 0; axis < 2; ++axis) {
        const double side = high[axis] - low[axis], a = std::min(1.5 * in.d, 0.5 * side);
        if (free[2 * axis]) from[axis] = reduced ? high[axis] - a : low[axis];
        if (free[2 * axis + 1]) to[axis] = reduced ? low[axis] + a : high[axis];
        if (from[axis] > to[axis]) from[axis] = to[axis] = (low[axis] + high[axis]) / 2;
    }
    const auto near = nearHoles(in);
    for (const auto& s : trace(in.column, distance)) {
        // Lado que atravessa o limite: só a parte de dentro (as amostras são curtas).
        if (s.x < from[0] - 1e-9 || s.x > to[0] + 1e-9 || s.y < from[1] - 1e-9 || s.y > to[1] + 1e-9) continue;
        const bool lost = std::any_of(near.begin(), near.end(), [&](const auto* hole) { return shadowed(*hole, s.x, s.y); }) ||
                          (in.inside && !in.inside(s.x, s.y));
        if (lost) {
            out.cut += s.length;
            continue;
        }
        if (kept) kept->push_back(s);
        out.length += s.length;
        out.modulus[0] += std::abs(s.x) * s.length, out.modulus[1] += std::abs(s.y) * s.length;
        out.offset[0] += s.x * s.length, out.offset[1] += s.y * s.length;
    }
    if (out.length > 0) out.offset[0] /= out.length, out.offset[1] /= out.length;
    return out;
}

// O contorno que vai reto até as bordas, quando a laje passa do pilar (Eurocode 2, figura 6.15): só
// conta como borda a que fica mais perto que ele. Módulos em torno do centro do próprio contorno.
Contour measureOpen(const PunchingInput& in, double distance, const Edges& edges, std::vector<Sample>* kept = nullptr) {
    Contour out;
    out.distance = distance;
    const auto low = in.column.low(), high = in.column.high();
    std::array<bool, 4> cut{};
    for (std::size_t k = 0; k < 4; ++k) cut[k] = edges.free[k] && edges.gap[k] < distance;
    std::vector<Sample> all;
    for (const auto& s : trace(in.column, distance)) {
        const Point2 p{s.x, s.y};
        bool past = false;
        for (std::size_t k = 0; k < 4; ++k) past = past || (cut[k] && (k % 2 ? p[k / 2] > high[k / 2] : p[k / 2] < low[k / 2]));
        if (!past) all.push_back(s);
    }
    constexpr int kParts = 100;
    for (std::size_t k = 0; k < 4; ++k) {
        if (!cut[k]) continue;
        const std::size_t axis = k / 2, other = 1 - axis;
        for (std::size_t side = 0; side < 2; ++side) {
            if (cut[2 * other + side]) continue;
            for (int i = 0; i < kParts; ++i) {
                const double t = edges.gap[k] * (i + 0.5) / kParts;
                Point2 p{};
                p[axis] = k % 2 ? high[axis] + t : low[axis] - t;
                p[other] = side ? high[other] + distance : low[other] - distance;
                all.push_back({p[0], p[1], edges.gap[k] / kParts});
            }
        }
    }
    const auto near = nearHoles(in);
    std::vector<Sample> held;
    for (const auto& s : all) {
        const bool lost = std::any_of(near.begin(), near.end(), [&](const auto* hole) { return shadowed(*hole, s.x, s.y); }) ||
                          (in.inside && !in.inside(s.x, s.y));
        if (lost) {
            out.cut += s.length;
            continue;
        }
        held.push_back(s);
        out.length += s.length;
        out.offset[0] += s.x * s.length, out.offset[1] += s.y * s.length;
    }
    if (out.length > 0) out.offset[0] /= out.length, out.offset[1] /= out.length;
    for (const auto& s : held)
        out.modulus[0] += std::abs(s.x - out.offset[0]) * s.length, out.modulus[1] += std::abs(s.y - out.offset[1]) * s.length;
    if (kept) *kept = std::move(held);
    return out;
}

// Área da base dentro do contorno, para o alívio do solo.
double insideArea(const PunchingInput& in, double distance, const Edges& edges, bool open) {
    const auto low = in.column.low(), high = in.column.high();
    if (std::none_of(edges.free.begin(), edges.free.end(), [](bool free) { return free; })) {
        // Contorno inteiro: a área do pilar, a faixa em volta e os cantos.
        double area = 0, around = 0;
        const std::size_t n = in.column.hull.size();
        for (std::size_t i = 0; i < n && n > 2; ++i) {
            const auto &a = in.column.hull[i], &b = in.column.hull[(i + 1) % n];
            area += (a[0] * b[1] - b[0] * a[1]) / 2, around += std::hypot(b[0] - a[0], b[1] - a[1]);
        }
        const double r = in.column.radius + distance;
        return area + around * r + kPi * r * r;
    }
    std::array<double, 2> from{-kFar, -kFar}, to{kFar, kFar};
    for (std::size_t axis = 0; axis < 2 && !open; ++axis) {
        const double a = std::min(1.5 * in.d, 0.5 * (high[axis] - low[axis]));
        if (edges.free[2 * axis]) from[axis] = high[axis] - a;
        if (edges.free[2 * axis + 1]) to[axis] = low[axis] + a;
    }
    constexpr int kCells = 40;
    const double x0 = low[0] - distance, y0 = low[1] - distance, dx = (high[0] - low[0] + 2 * distance) / kCells, dy = (high[1] - low[1] + 2 * distance) / kCells;
    int held = 0;
    for (int i = 0; i < kCells; ++i)
        for (int j = 0; j < kCells; ++j) {
            const Point2 p{x0 + (i + 0.5) * dx, y0 + (j + 0.5) * dy};
            if (p[0] < from[0] || p[0] > to[0] || p[1] < from[1] || p[1] > to[1]) continue;
            if (distanceTo(in.column, p[0], p[1]) <= distance && (!in.inside || in.inside(p[0], p[1]))) ++held;
        }
    return held * dx * dy;
}

// Um contorno pronto para todos os casos: o reduzido da norma e, com laje além do pilar, o aberto.
struct Geometry {
    Contour reduced;  // com os módulos do contorno sem redução
    double area = 0;
    std::optional<Contour> open;
    double openArea = 0;
};
Geometry geometryAt(const PunchingInput& in, double distance, const Edges& edges, bool allowOpen) {
    Geometry out;
    out.reduced = measure(in, distance, edges.free, true);
    out.reduced.modulus = measure(in, distance, edges.free, false).modulus;
    const bool relieved = std::any_of(in.cases.begin(), in.cases.end(), [](const auto& c) { return c.relief > 0; });
    if (relieved && distance > 0) out.area = insideArea(in, distance, edges, false);
    if (!allowOpen) return out;
    out.open = measureOpen(in, distance, edges);
    if (relieved && distance > 0) out.openArea = insideArea(in, distance, edges, true);
    return out;
}
// A laje passa de cada borda livre pelo menos meia altura útil: o contorno pode ir até ela.
bool overhangs(const PunchingInput& in, const Edges& edges) {
    bool any = false;
    for (std::size_t k = 0; k < 4; ++k) {
        if (!edges.free[k]) continue;
        if (edges.gap[k] < 0.5 * in.d) return false;
        any = true;
    }
    return any;
}

struct Stress {
    double tau = 0, force = 0;
    std::array<double, 2> moment{}, share{};
    bool open = false;
};
Stress stressAt(const PunchingInput& in, const PunchingCase& c, const Geometry& at, const std::array<bool, 4>& free) {
    Stress out;
    const Contour& reduced = at.reduced;
    out.force = c.force;
    if (c.relief > 0) out.force = std::max(0.0, c.force - c.relief * at.area);
    const double c1 = in.column.side(0), c2 = in.column.side(1);
    if (!(reduced.length > 0)) {
        out.tau = kFar;
        return out;
    }
    const double base = out.force / (reduced.length * in.d);
    const auto term = [&](std::size_t axis, double moment, double share) {
        return reduced.modulus[axis] > 0 ? share * std::abs(moment) / (reduced.modulus[axis] * in.d) : 0;
    };
    const auto shareOf = [&](std::size_t axis) {
        if (in.column.round()) return 0.6;
        const std::size_t other = 1 - axis;
        const double own = axis ? c2 : c1, across = axis ? c1 : c2;
        // Momento paralelo a uma borda livre: c1/c2 dá lugar a c2/(2·c1).
        const bool parallel = !free[2 * axis] && !free[2 * axis + 1] && (free[2 * other] || free[2 * other + 1]);
        return momentShare(own, parallel ? 2 * across : across);
    };
    out.share = {shareOf(0), shareOf(1)};
    std::array<double, 2> left = c.moment;
    std::array<bool, 2> cut{};
    for (std::size_t axis = 0; axis < 2; ++axis) {
        if (free[2 * axis] == free[2 * axis + 1]) continue;
        cut[axis] = true;
        // Para dentro da laje, a redução do contorno já cobre F·e* do momento.
        const double inward = free[2 * axis] ? 1 : -1, moment = inward * c.moment[axis];
        left[axis] = moment >= 0 ? std::max(0.0, moment - out.force * inward * reduced.offset[axis]) : -moment;
    }
    out.moment = left;
    if (cut[0] && cut[1]) {
        // No canto cada borda é verificada sozinha, com o momento perpendicular a ela.
        const double tx = term(0, left[0], out.share[0]), ty = term(1, left[1], out.share[1]);
        out.tau = base + std::max(tx, ty);
        out.moment[tx > ty ? 1 : 0] = 0;
    } else {
        out.tau = base + term(0, left[0], out.share[0]) + term(1, left[1], out.share[1]);
    }
    if (!at.open || !(at.open->length > 0)) return out;
    // Contorno aberto: o momento vale em torno do centro dele.
    const Contour& o = *at.open;
    Stress wide;
    wide.open = true, wide.force = std::max(0.0, c.force - c.relief * at.openArea);
    wide.share = {in.column.round() ? 0.6 : momentShare(c1, c2), in.column.round() ? 0.6 : momentShare(c2, c1)};
    wide.tau = wide.force / (o.length * in.d);
    for (std::size_t axis = 0; axis < 2; ++axis) {
        wide.moment[axis] = std::abs(c.moment[axis] - wide.force * o.offset[axis]);
        if (o.modulus[axis] > 0) wide.tau += wide.share[axis] * wide.moment[axis] / (o.modulus[axis] * in.d);
    }
    return wide.tau < out.tau ? wide : out;
}
}

std::array<double, 2> PunchingColumn::low() const {
    std::array<double, 2> out{kFar, kFar};
    for (const auto& p : hull) out = {std::min(out[0], p[0] - radius), std::min(out[1], p[1] - radius)};
    return out;
}
std::array<double, 2> PunchingColumn::high() const {
    std::array<double, 2> out{-kFar, -kFar};
    for (const auto& p : hull) out = {std::max(out[0], p[0] + radius), std::max(out[1], p[1] + radius)};
    return out;
}

double StudLayout::mass() const {
    // Cada cabeça, com 3φ de diâmetro e φ/2 de altura, pesa como 4,5φ de haste.
    return count() * (height + 9 * diameter) * concrete::barMass(diameter);
}

double PunchingResult::worstRatio() const {
    const double face_ = limitFace > 0 ? tauFace / limitFace : 0;
    if (!studs.layers) return std::max(face_, plain > 0 ? std::max(bare, needsStuds() ? tau : 0) / plain : 0);
    return std::max({face_, tauStuds > 0 ? tau / tauStuds : 0, plain > 0 ? tauOuter / plain : 0});
}

double momentShare(double c1, double c2) {
    constexpr double at[] = {0.5, 1, 2, 3}, value[] = {0.45, 0.60, 0.70, 0.80};
    const double ratio = c2 > 0 ? c1 / c2 : 1;
    if (ratio <= at[0]) return value[0];
    for (int i = 0; i < 3; ++i)
        if (ratio <= at[i + 1]) return value[i] + (value[i + 1] - value[i]) * (ratio - at[i]) / (at[i + 1] - at[i]);
    return value[3];
}

double plainPunching(double fck, double d, double rho) {
    const double size = std::min(2.0, 1 + std::sqrt(0.20 / d));
    return 0.13 * size * std::cbrt(100 * std::min(rho, 0.02) * fck / 1e6) * 1e6;
}

double studStrength(double h) { return 1e6 * (300 + 135 * std::clamp((h - 0.15) / 0.20, 0.0, 1.0)); }

Contour contourAt(const PunchingInput& in, double distance) {
    const auto edges = edgesOf(in, std::max(2 * in.d, distance));
    Contour out = measure(in, distance, edges.free, true);
    out.modulus = measure(in, distance, edges.free, false).modulus;
    return out;
}

std::vector<std::vector<Point2>> contourPath(const PunchingInput& in, double distance, bool open) {
    std::vector<Sample> kept;
    if (open) {
        // Pedaços soltos: o meio e as pernas até a borda.
        measureOpen(in, distance, edgesOf(in, 2 * in.d), &kept);
        std::sort(kept.begin(), kept.end(), [&, middle = std::array{(in.column.low()[0] + in.column.high()[0]) / 2, (in.column.low()[1] + in.column.high()[1]) / 2}](
                                                const Sample& a, const Sample& b) {
            return std::atan2(a.y - middle[1], a.x - middle[0]) < std::atan2(b.y - middle[1], b.x - middle[0]);
        });
    } else {
        measure(in, distance, edgesOf(in, std::max(2 * in.d, distance)).free, true, &kept);
    }
    std::vector<std::vector<Point2>> out;
    const auto apart = [](const Sample& a, const Sample& b) { return std::hypot(a.x - b.x, a.y - b.y) > 2 * (a.length + b.length); };
    for (std::size_t i = 0; i < kept.size(); ++i) {
        if (!i || apart(kept[i - 1], kept[i])) out.emplace_back();
        out.back().push_back({kept[i].x, kept[i].y});
    }
    if (kept.size() > 1 && !apart(kept.back(), kept.front())) {
        if (out.size() == 1) out.front().push_back(out.front().front());
        else out.back().insert(out.back().end(), out.front().begin(), out.front().end()), out.erase(out.begin());
    }
    return out;
}

PunchingResult checkPunching(const PunchingInput& in) {
    PunchingResult out;
    out.d = in.d, out.rho = in.rho, out.size = std::min(2.0, 1 + std::sqrt(0.20 / in.d));
    const double fcd = in.fck / 1.4;
    out.limitFace = 0.27 * (1 - in.fck / 250e6) * fcd;
    out.plain = plainPunching(in.fck, in.d, in.rho);
    const Edges near = edgesOf(in, 2 * in.d);
    const bool beyond = overhangs(in, near);  // na face do pilar, o perímetro inteiro trabalha
    bool open = beyond;
    const auto worstAt = [&](double distance, Contour* kept, bool record) {
        double worst = -1;
        const Geometry at = geometryAt(in, distance, near, open || (beyond && !(distance > 0)));
        for (const auto& c : in.cases) {
            const Stress s = stressAt(in, c, at, near.free);
            if (s.tau <= worst) continue;
            worst = s.tau;
            if (kept) *kept = s.open ? *at.open : at.reduced;
            if (record) out.force = s.force, out.moment = s.moment, out.share = s.share, out.worst = c.name, out.open = s.open;
        }
        return std::max(worst, 0.0);
    };
    out.freeSides = near.free;
    const bool alongX = near.free[0] || near.free[1], alongY = near.free[2] || near.free[3];
    out.place = alongX && alongY ? ColumnPlace::Corner : alongX || alongY ? ColumnPlace::Edge : ColumnPlace::Inner;
    const bool relieved = std::any_of(in.cases.begin(), in.cases.end(), [](const auto& c) { return c.relief > 0; });
    const auto measureAll = [&] {
        out.nearer = 0;
        out.tauFace = worstAt(0, &out.face, false);
        out.tau = worstAt(2 * in.d, &out.critical, true);
        if (!relieved) return;
        for (double a = 0.5 * in.d; a < 1.9 * in.d; a += 0.25 * in.d) {
            const double same = worstAt(a, nullptr, false) * a / (2 * in.d);
            if (same > out.tau) worstAt(a, nullptr, true), out.tau = same, out.nearer = a;
        }
    };
    measureAll();
    out.bare = out.tau;
    // Os conectores seguem o contorno reduzido da norma.
    if (open && out.needsStuds()) open = false, measureAll();
    // Borda um pouco além de 2d: o contorno que vai reto até ela pode ser menor que o fechado.
    const Edges far = edgesOf(in, 8 * in.d);
    for (std::size_t k = 0; k < 4; ++k) {
        if (near.free[k] || !far.free[k]) continue;
        const std::size_t axis = k / 2;
        const double wide = 2 * (in.column.side(static_cast<int>(axis)) + far.gap[k]) + in.column.side(static_cast<int>(1 - axis)) + 2 * kPi * in.d;
        if (out.place != ColumnPlace::Inner || wide >= out.critical.length || !(out.critical.length > 0)) continue;
        out.tau *= out.critical.length / wide;
        out.critical.length = wide, out.bare = out.tau;
    }
    if (out.tauFace > out.limitFace * (1 + 1e-9))
        out.failures.push_back("esmaga junto ao pilar: aumente a espessura, o pilar ou o fck");
    if (!out.needsStuds()) return out;

    // Conectores: τRd3 em C' e linhas até C'' dispensar armadura.
    StudLayout s;
    s.fywd = studStrength(in.h);
    s.first = std::floor(0.5 * in.d * 200 + 1e-6) / 200, s.spacing = std::floor(0.75 * in.d * 200 + 1e-6) / 200;
    s.height = in.h - 2 * in.cover;
    if (!(s.first > 0) || !(s.spacing > 0) || !(s.height > 0.05)) {
        out.failures.push_back("precisa de conectores, que não cabem nesta espessura: aumente a laje");
        return out;
    }
    const double own = out.plain * 0.10 / 0.13;
    s.required = std::max(0.0, out.tau - own) * out.critical.length * s.spacing / (1.5 * s.fywd);
    constexpr int kMostLayers = 12;
    for (s.layers = 3; s.layers <= kMostLayers; ++s.layers) {
        out.tauOuter = worstAt(s.reach() + 2 * in.d, &out.outer, false);
        if (out.tauOuter <= out.plain * (1 + 1e-9)) break;
    }
    if (s.layers > kMostLayers) {
        out.failures.push_back("nem com conectores a punção passa: aumente a espessura ou o pilar");
        return out;
    }
    // Na última linha, no máximo 2d entre conectores vizinhos.
    const int step = out.place == ColumnPlace::Inner ? 4 : 1, least = out.place == ColumnPlace::Inner ? 8 : out.place == ColumnPlace::Edge ? 6 : 4;
    const double around = measure(in, s.reach(), near.free, false).length;
    const int spread = std::max(least, static_cast<int>(std::ceil(around / (2 * in.d) - 1e-6)));
    const double inner = measure(in, s.first, near.free, false).length;
    double best = kFar;
    StudLayout chosen;
    for (double phi : {0.008, 0.010, 0.0125, 0.016}) {
        StudLayout t = s;
        t.diameter = phi;
        t.each = std::max(spread, static_cast<int>(std::ceil(s.required / concrete::barArea(phi) - 1e-6)));
        t.each = (t.each + step - 1) / step * step;
        t.provided = t.each * concrete::barArea(phi);
        if (inner / t.each < std::max(3 * phi + 0.02, 0.04)) continue;  // as cabeças se encostam
        if (t.mass() < best - 1e-9) best = t.mass(), chosen = t;
    }
    if (!chosen.each) {
        out.failures.push_back("os conectores não cabem em volta do pilar: aumente a espessura ou o pilar");
        return out;
    }
    out.studs = chosen;
    out.tauStuds = own + 1.5 * (in.d / chosen.spacing) * chosen.provided * chosen.fywd / (out.critical.length * in.d);
    return out;
}

std::vector<Point2> studPlaces(const PunchingInput& in, const PunchingResult& result) {
    std::vector<Point2> out;
    const auto& s = result.studs;
    for (int layer = 0; layer < s.layers; ++layer) {
        const auto low = in.column.low(), high = in.column.high();
        std::vector<Sample> line;
        double length = 0;
        for (const auto& q : trace(in.column, s.first + layer * s.spacing)) {
            // Junto da borda livre, só depois do cobrimento e das barras de borda.
            const double back = in.cover + 0.02;
            if ((result.freeSides[0] && q.x < low[0] + back) || (result.freeSides[1] && q.x > high[0] - back) || (result.freeSides[2] && q.y < low[1] + back) ||
                (result.freeSides[3] && q.y > high[1] - back))
                continue;
            line.push_back(q), length += q.length;
        }
        if (line.empty()) continue;
        // Nas bordas o traço abre: começa no pedaço que vem depois do vazio.
        for (std::size_t i = 1; i < line.size(); ++i)
            if (std::hypot(line[i].x - line[i - 1].x, line[i].y - line[i - 1].y) > 3 * (line[i].length + line[i - 1].length)) {
                std::rotate(line.begin(), line.begin() + static_cast<std::ptrdiff_t>(i), line.end());
                break;
            }
        const bool closed = result.place == ColumnPlace::Inner;
        double along = 0, next = closed ? length / s.each / 2 : 0;
        const double gap = closed ? length / s.each : length / std::max(1, s.each - 1);
        int put = 0;
        for (const auto& q : line) {
            along += q.length;
            if (put < s.each && along >= next - 1e-9) out.push_back({q.x, q.y}), ++put, next = (closed ? gap / 2 : 0) + put * gap;
        }
        if (put < s.each) out.push_back({line.back().x, line.back().y});
    }
    return out;
}
}
