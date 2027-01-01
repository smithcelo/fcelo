#include "visualization/Solids.h"

#include "core/foundations/FootingDesign.h"
#include "core/sections/Folded.h"
#include "core/slabs/Ribs.h"
#include "core/slabs/Slabs.h"
#include "core/concrete/Supports.h"
#include "core/solver/Joints.h"
#include "core/solver/Spatial.h"
#include "visualization/Parallel.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace viga::view {
namespace {
using model::Point3;
using Point = Outline::Point;

Point3 cross(Point3 a, Point3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

std::vector<Point> box(double z0, double y0, double z1, double y1) {
    return {{z0, y0}, {z1, y0}, {z1, y1}, {z0, y1}};
}

double signedArea(const std::vector<Point>& loop) {
    double sum = 0;
    for (std::size_t i = 0; i < loop.size(); ++i) {
        const auto &a = loop[i], &b = loop[(i + 1) % loop.size()];
        sum += (a.first * b.second - b.first * a.second) / 2;
    }
    return sum;
}

// Prisma do contorno ao longo de um eixo, com os lados e as duas tampas.
void extrude(Solid& out, const Outline& shape, Point3 from, Point3 to, Point3 y, Point3 z) {
    const auto place = [&](Point3 base, Point p) { return base + z * p.first + y * p.second; };
    for (const auto& part : shape.parts)
        for (const Point3 base : {from, to}) {
            SolidFace face;
            for (const Point& p : part) face.corners.push_back(place(base, p));
            out.faces.push_back(std::move(face));
        }
    for (const auto& loop : shape.loops)
        for (std::size_t i = 0; i < loop.size(); ++i) {
            const Point a = loop[i], b = loop[(i + 1) % loop.size()];
            out.faces.push_back({{place(from, a), place(from, b), place(to, b), place(to, a)}, shape.smooth});
        }
}

Outline sectionOf(const model::StructuralModel& m, model::ElementId id) {
    const auto section = m.sections().find(m.elements().at(id).section);
    if (section == m.sections().end()) return {};
    return outlineOf(section->second.shape, section->second.dimensions);
}

// Num canto em que só chegam vigas, cada uma avança até a face da outra.
double cornerReach(const model::StructuralModel& m, model::ElementId id, model::NodeId node, Point3 way) {
    double reach = 0;
    int others = 0;
    for (const model::ElementId other : m.elementsOf(node)) {
        if (other == id) continue;
        const auto& e = m.elements().at(other);
        const Point3 d = m.point3d(e.start == node ? e.end : e.start) - m.point3d(node);
        const double length = norm(d);
        if (length < 1e-9 || std::abs(d.z) > 1e-6) return 0;  // o pilar já cobre o canto
        const double along = dot(d, way) / length;
        if (std::abs(along) > 0.5) return 0;  // a viga continua, ou chega de lado
        ++others;
        reach = std::max(reach, sectionOf(m, other).halfWidth());
    }
    return others == 1 ? reach : 0;
}
}

double Outline::top() const {
    double out = 0;
    for (const auto& loop : loops)
        for (const Point& p : loop) out = std::max(out, p.second);
    return out;
}

double Outline::halfWidth() const {
    double out = 0;
    for (const auto& loop : loops)
        for (const Point& p : loop) out = std::max(out, std::abs(p.first));
    return out;
}

double Outline::area() const {
    double sum = 0;
    for (const auto& part : parts) sum += std::abs(signedArea(part));
    return sum;
}

Outline outlineOf(const std::string& shape, const std::vector<double>& d) {
    Outline out;
    if (!sections::compute(shape, d)) return out;
    const auto ring = [](double radius) {
        constexpr int kSides = 32;
        std::vector<Point> loop;
        for (int i = 0; i < kSides; ++i) {
            const double a = 2 * std::numbers::pi * i / kSides;
            loop.push_back({radius * std::cos(a), radius * std::sin(a)});
        }
        return loop;
    };
    const auto between = [&](const std::vector<Point>& outer, const std::vector<Point>& inner) {
        for (std::size_t i = 0; i < outer.size(); ++i) {
            const std::size_t j = (i + 1) % outer.size();
            out.parts.push_back({outer[i], outer[j], inner[j], inner[i]});
        }
        out.loops = {outer, inner};
    };
    if (shape == "rectangle" || shape == "square") {
        const double b = d[0], h = shape == "square" ? b : d[1];
        out.parts = {box(-b / 2, -h / 2, b / 2, h / 2)};
        out.loops = out.parts;
    } else if (shape == "circle") {
        out.parts = {ring(d[0] / 2)};
        out.loops = out.parts, out.smooth = true;
    } else if (shape == "circular_tube") {
        between(ring(d[0] / 2), ring(d[0] / 2 - d[1])), out.smooth = true;
    } else if (shape == "rectangular_tube") {
        const double b = d[0] / 2, h = d[1] / 2, t = d[2];
        between(box(-b, -h, b, h), box(-b + t, -h + t, b - t, h - t));
    } else if (shape == "i" || shape == "h" || shape == "w" || shape == "u") {
        const double h = d[0] / 2, b = d[1] / 2, tw = d[2], tf = d[3];
        const double left = shape == "u" ? -b : -tw / 2, right = left + tw;
        out.parts = {box(-b, h - tf, b, h), box(left, -h + tf, right, h - tf), box(-b, -h, b, -h + tf)};
        std::vector<Point> loop{{-b, h}, {b, h}, {b, h - tf}, {right, h - tf}, {right, -h + tf}, {b, -h + tf}, {b, -h}, {-b, -h}};
        if (shape != "u")
            for (const Point p : {Point{-b, -h + tf}, Point{left, -h + tf}, Point{left, h - tf}, Point{-b, h - tf}}) loop.push_back(p);
        out.loops = {loop};
    } else if (sections::isFolded(shape)) {
        // Uma volta só pela chapa, com as dobras em arco; as partes vão de trecho em trecho.
        const auto loops = sections::drawn(sections::foldedOf(shape, d), 3);
        std::vector<std::vector<Point>> all;
        for (const auto& loop : loops) {
            all.emplace_back();
            for (const auto& q : loop) all.back().push_back({q[0], q[1]});
        }
        if (all.size() == 2) between(all[0], all[1]);
        else {
            const auto& one = all.front();
            for (std::size_t i = 0, n = one.size(); i + 1 < n / 2; ++i) out.parts.push_back({one[i], one[i + 1], one[n - 2 - i], one[n - 1 - i]});
            out.loops = all;
        }
    } else if (shape == "t" || shape == "t_inverted") {
        const double h = d[0], b = d[1] / 2, w = d[2] / 2, hf = d[3];
        const double sign = shape == "t" ? 1 : -1;  // y medido da face da mesa para dentro
        const auto y = [&](double down) { return -sign * down; };
        out.parts = {{{-b, y(0)}, {b, y(0)}, {b, y(hf)}, {-b, y(hf)}}, {{-w, y(hf)}, {w, y(hf)}, {w, y(h)}, {-w, y(h)}}};
        out.loops = {{{-b, y(0)}, {b, y(0)}, {b, y(hf)}, {w, y(hf)}, {w, y(h)}, {-w, y(h)}, {-w, y(hf)}, {-b, y(hf)}}};
    } else if (shape == "l") {
        const double h = d[0], b = d[1], t = d[2];
        out.parts = {box(0, 0, b, t), box(0, t, t, h)};
        out.loops = {{{0, 0}, {b, 0}, {b, t}, {t, t}, {t, h}, {0, h}}};
    }
    // Origem no centro de gravidade.
    double area = 0, atZ = 0, atY = 0;
    for (const auto& part : out.parts) {
        const double a = signedArea(part);
        double cz = 0, cy = 0;
        for (std::size_t i = 0; i < part.size(); ++i) {
            const auto &p = part[i], &q = part[(i + 1) % part.size()];
            const double c = p.first * q.second - q.first * p.second;
            cz += (p.first + q.first) * c / 6, cy += (p.second + q.second) * c / 6;
        }
        const double sign = a < 0 ? -1 : 1;
        area += std::abs(a), atZ += sign * cz, atY += sign * cy;
    }
    if (!(area > 0)) return {};
    for (auto* group : {&out.parts, &out.loops})
        for (auto& loop : *group)
            for (Point& p : loop) p.first -= atZ / area, p.second -= atY / area;
    return out;
}

namespace {
// Pilar com face alinhada: a seção sai do prumo dos nós.
Point3 shiftOf(const model::StructuralModel& m, model::ElementId id) {
    const auto all = solver::columnShifts(m);
    const auto found = all.find(id);
    return found == all.end() ? Point3{} : Point3{found->second[0], found->second[1], 0};
}
}

Solid barSolid(const model::StructuralModel& m, model::ElementId id) {
    Solid out;
    out.item = {m.level(id) ? SolidKind::Beam : SolidKind::Column, id};
    const Outline shape = sectionOf(m, id);
    const auto& e = m.elements().at(id);
    if (shape.empty() || m.length(id) < 1e-9) return out;
    const auto axes = solver::localAxes(m, id);
    Point3 a = m.point3d(e.start), b = m.point3d(e.end);
    const bool truss = joints::inTruss(m, id);  // no eixo do nó: as diagonais entram no banzo
    if (m.level(id) && !truss) {
        a = a - axes.x * cornerReach(m, id, e.start, axes.x);
        b = b + axes.x * cornerReach(m, id, e.end, axes.x);
        double top = 0;
        for (const auto& loop : shape.loops)
            for (const Point& p : loop) top = std::max(top, axes.z.z * p.first + axes.y.z * p.second);
        const double drop = concrete::beamDrop(m, id) - (sections::isFolded(m.sections().at(e.section).shape) ? joints::purlinLift(m, id) : 0);
        if (joints::isGirt(m, id)) {
            // Longarina: por fora da face do pilar, na altura do nó.
            const double lift = joints::purlinLift(m, id), reach = lift > 0 ? lift - shape.top() : 0;
            a = a + axes.y * reach, b = b + axes.y * reach;
        } else {
            a.z -= top + drop, b.z -= top + drop;
            if (const double aside = joints::stayAside(m, id); aside > 0) a = a + axes.z * aside, b = b + axes.z * aside;
            // Terça que entra entre as mesas do pilar de aço para antes da alma dele.
            if (sections::isFolded(m.sections().at(e.section).shape))
                for (auto* tip : {&a, &b})
                    if (const double cut = joints::purlinCut(m, tip == &a ? e.start : e.end, id); cut > joints::kPurlinGap / 2 + 1e-9) *tip = *tip + axes.x * (tip == &a ? cut : -cut);
        }
    } else {
        a = a + shiftOf(m, id) + joints::landing(m, id, e.start), b = b + shiftOf(m, id) + joints::landing(m, id, e.end);
        if (m.vertical(id)) {
            auto& top = a.z > b.z ? a : b;
            top.z -= joints::seatDrop(m, a.z > b.z ? e.start : e.end);
        }
    }
    extrude(out, shape, a, b, axes.y, axes.z);
    return out;
}

Solid columnCut(const model::StructuralModel& m, model::ElementId id, double z) {
    Solid out;
    out.item = {SolidKind::Column, id};
    const Outline shape = sectionOf(m, id);
    const auto& e = m.elements().at(id);
    const Point3 a = m.point3d(e.start), b = m.point3d(e.end);
    if (shape.empty() || std::abs(b.z - a.z) < 1e-9) return out;
    const auto axes = solver::localAxes(m, id);
    const Point3 at = a + (b - a) * ((z - a.z) / (b.z - a.z)) + shiftOf(m, id);
    extrude(out, shape, at, at + Point3{0, 0, 0.02}, axes.y, axes.z);
    return out;
}

Solid slabSolid(const model::StructuralModel& m, int id) {
    Solid out;
    out.item = {SolidKind::Slab, id};
    const auto& slab = m.slabs().at(id);
    const auto shape = slabs::region(m, slab);
    if (!shape) return out;
    const double top = shape->z, bottom = top - (slab.ribbed() ? slab.ribs.topping : slab.thickness);
    if (slab.ribbed()) {
        // Nervuras e faixas maciças penduradas na capa.
        const double under = top - slab.thickness;
        const auto block = [&](double x0, double x1, double y0, double y1) {
            const Point3 a{x0, y0, under}, b{x1, y0, under}, c{x1, y1, under}, d{x0, y1, under};
            const auto up = [&](Point3 p) { return Point3{p.x, p.y, bottom}; };
            out.faces.push_back({{a, b, c, d}});
            for (const auto& [p, q] : {std::pair{a, b}, {b, c}, {c, d}, {d, a}}) out.faces.push_back({{p, q, up(q), up(p)}});
        };
        const auto ways = slabs::ribWays(slab, shape->box());
        const double s = slab.ribs.spacing, half = slab.ribs.width / 2, full = slab.ribs.solid;
        for (const bool alongX : {true, false}) {
            if (!(alongX ? ways.x : ways.y)) continue;
            for (const auto& r : shape->parts(alongX)) {
                const double from = alongX ? r.y0 : r.x0, to = alongX ? r.y1 : r.x1;
                const int n = std::max(1, static_cast<int>(std::ceil((to - from) / s - 1e-6)));
                for (int k = 0; k < n; ++k) {
                    const double at = (from + to) / 2 + (k - (n - 1) / 2.0) * s, low = std::max(from, at - half), high = std::min(to, at + half);
                    if (high > low) alongX ? block(r.x0, r.x1, low, high) : block(low, high, r.y0, r.y1);
                }
                if (full > 0) {
                    alongX ? block(r.x0, std::min(r.x1, r.x0 + full), r.y0, r.y1) : block(r.x0, r.x1, r.y0, std::min(r.y1, r.y0 + full));
                    alongX ? block(std::max(r.x0, r.x1 - full), r.x1, r.y0, r.y1) : block(r.x0, r.x1, std::max(r.y0, r.y1 - full), r.y1);
                }
            }
        }
    }
    for (const auto& r : shape->parts())
        for (const double z : {top, bottom}) out.faces.push_back({{{r.x0, r.y0, z}, {r.x1, r.y0, z}, {r.x1, r.y1, z}, {r.x0, r.y1, z}}});
    const auto around = [&](const std::vector<model::PlanPoint>& loop) {
        for (std::size_t i = 0; i < loop.size(); ++i) {
            const auto &a = loop[i], &b = loop[(i + 1) % loop.size()];
            out.faces.push_back({{{a[0], a[1], top}, {b[0], b[1], top}, {b[0], b[1], bottom}, {a[0], a[1], bottom}}});
        }
    };
    around(shape->outline);
    for (const auto& hole : shape->holes) around(hole);
    return out;
}

std::vector<FootingPart> footingParts(const model::StructuralModel& m, const model::Footing& f) {
    std::vector<FootingPart> out;
    const auto plan = foundations::layoutOf(m, f);
    const double base = -plan.height;
    if (plan.edge < plan.height - 1e-6 && f.sloped) {
        // Inclinada: a borda reta e, em cima, o tronco de pirâmide até a mesa.
        const double u = plan.topA / 2, v = plan.topB / 2;
        out.push_back({plan.outline, base, base + plan.edge, false, {}});
        out.push_back({plan.outline, base + plan.edge, 0, false, {{-u, -v}, {u, -v}, {u, v}, {-u, v}}});
        return out;
    }
    out.push_back({plan.outline, base, f.kind == model::FootingKind::PileCap ? 0 : base + f.h, false, {}});
    if (plan.beam && plan.error.empty()) {
        const auto strip = [&](double from, double to, double low) {
            const double half = f.beamWidth / 2, t0 = std::min(plan.sign * from, plan.sign * to), t1 = std::max(plan.sign * from, plan.sign * to);
            if (t1 - t0 < 1e-6 || low > -1e-6) return;
            if (plan.alongX) out.push_back({{{t0, -half}, {t1, -half}, {t1, half}, {t0, half}}, low, 0, false, {}});
            else out.push_back({{{-half, t0}, {half, t0}, {half, t1}, {-half, t1}}, low, 0, false, {}});
        };
        const double end = plan.from + (plan.alongX ? f.a : f.b);
        strip(plan.from, end, base + f.h);  // sobre a sapata
        strip(end, plan.to, base);
    }
    constexpr int kSides = 16;
    for (const auto& pile : plan.piles) {
        FootingPart part{{}, base - 1.0, base, true, {}};
        for (int i = 0; i < kSides; ++i) {
            const double turn = 2 * std::numbers::pi * i / kSides;
            part.outline.push_back({pile[0] + f.pileDiameter / 2 * std::cos(turn), pile[1] + f.pileDiameter / 2 * std::sin(turn)});
        }
        out.push_back(std::move(part));
    }
    return out;
}

Solid footingSolid(const model::StructuralModel& m, int id) {
    Solid out;
    out.item = {SolidKind::Footing, id};
    const auto& f = m.footings().at(id);
    const Point3 top = m.point3d(f.node);
    for (const auto& part : footingParts(m, f)) {
        if (!part.top.empty()) {
            const auto corner = [&](std::size_t i, bool above) {
                const auto& q = (above ? part.top : part.outline)[i % part.outline.size()];
                return top + Point3{q[0], q[1], above ? part.high : part.low};
            };
            SolidFace roof;
            for (std::size_t i = 0; i < part.outline.size(); ++i) {
                roof.corners.push_back(corner(i, true));
                out.faces.push_back({{corner(i, false), corner(i + 1, false), corner(i + 1, true), corner(i, true)}, false});
            }
            out.faces.push_back(roof);
            continue;
        }
        Outline plan;
        plan.parts.emplace_back();
        for (const auto& p : part.outline) plan.parts.front().push_back({p[0], p[1]});
        plan.loops = plan.parts;
        plan.smooth = part.pile;
        extrude(out, plan, top + Point3{0, 0, part.low}, top + Point3{0, 0, part.high}, {0, 1, 0}, {1, 0, 0});
    }
    return out;
}

Solid workSolid(const model::StructuralModel& m, const model::Work& w) {
    static constexpr double kCos[] = {1, 0, -1, 0}, kSin[] = {0, 1, 0, -1};
    Solid out;
    out.item = {SolidKind::Work, w.id};
    const Point3 origin = m.workOrigin(w);
    const double c = kCos[w.direction], s = kSin[w.direction];
    // x no sentido da peça, y à esquerda dele, z para cima.
    const auto at = [&](double x, double y, double z) { return Point3{origin.x + c * x - s * y, origin.y + s * x + c * y, origin.z + z}; };
    // Prisma de contorno convexo em (x, z), de y0 a y1.
    const auto prism = [&](const std::vector<std::array<double, 2>>& shape, double y0, double y1) {
        SolidFace front, back;
        for (std::size_t i = 0; i < shape.size(); ++i) {
            const auto &a = shape[i], &b = shape[(i + 1) % shape.size()];
            front.corners.push_back(at(a[0], y0, a[1])), back.corners.push_back(at(a[0], y1, a[1]));
            out.faces.push_back({{at(a[0], y0, a[1]), at(b[0], y0, b[1]), at(b[0], y1, b[1]), at(a[0], y1, a[1])}});
        }
        out.faces.push_back(front), out.faces.push_back(back);
    };
    const auto box = [&](double x0, double x1, double y0, double y1, double z0, double z1) { prism({{{x0, z0}}, {{x1, z0}}, {{x1, z1}}, {{x0, z1}}}, y0, y1); };
    if (const auto* wall = std::get_if<model::RetainingWall>(&w.data)) {
        const double b = wall->toe + wall->bottom + wall->heel, lean = wall->bottom - wall->top, x0 = wall->toe, x1 = x0 + wall->bottom;
        box(0, b, 0, wall->length, 0, wall->base);
        prism({{{x0, wall->base}}, {{x1, wall->base}}, {{x1 - (wall->frontBatter ? 0 : lean), wall->height}}, {{x0 + (wall->frontBatter ? lean : 0), wall->height}}}, 0, wall->length);
        const double k = x0 + wall->bottom / 2;
        if (wall->keyDepth > 0) box(k - wall->keyWidth / 2, k + wall->keyWidth / 2, 0, wall->length, -wall->keyDepth, 0);
    } else if (const auto* tank = std::get_if<model::Tank>(&w.data)) {
        const double t = tank->wall, a = tank->lx + t, x1 = tank->cells * a + t / 2, y1 = tank->ly + 1.5 * t, low = tank->bottom, top = low + tank->height;
        box(-t / 2, x1, -t / 2, y1, 0, low);
        box(-t / 2, x1, -t / 2, t / 2, low, top), box(-t / 2, x1, y1 - t, y1, low, top);
        for (int i = 0; i <= tank->cells; ++i) box(i * a - t / 2, i * a + t / 2, t / 2, y1 - t, low, top);
        if (tank->covered) box(-t / 2, x1, -t / 2, y1, top, top + tank->lid);
    } else if (const auto* corbel = std::get_if<model::Corbel>(&w.data)) {
        const double x0 = corbel->column / 2, x1 = x0 + corbel->reach;
        prism({{{x0, -corbel->height}}, {{x1, -corbel->edge}}, {{x1, 0}}, {{x0, 0}}}, -corbel->width / 2, corbel->width / 2);
    }
    return out;
}

Solid jointSolid(const joints::JointDesign& d) {
    Solid out;
    out.item = {SolidKind::Joint, d.id};
    for (const auto& block : d.blocks) {
        SolidFace front{block.outline, false}, back;
        for (const auto& p : block.outline) back.corners.push_back(p + block.depth);
        for (std::size_t i = 0; i < block.outline.size(); ++i) {
            const auto &a = block.outline[i], &b = block.outline[(i + 1) % block.outline.size()];
            out.faces.push_back({{a, b, b + block.depth, a + block.depth}, false});
        }
        out.faces.push_back(std::move(front)), out.faces.push_back(std::move(back));
    }
    return out;
}

Solid stairSolid(int id, const stairs::Layout& layout, double thickness) {
    Solid out;
    out.item = {SolidKind::Stair, id};
    for (const auto& q : layout.panels) {
        const bool alongX = q.direction < 0 || q.direction % 2 == 0;
        const bool backwards = q.direction == 2 || q.direction == 3;
        const double length = alongX ? q.x1 - q.x0 : q.y1 - q.y0;
        const int steps = q.direction < 0 ? 1 : std::max(1, q.treads);
        const double rise = q.direction < 0 ? 0 : (q.z1 - q.z0) / (steps + 1);
        const double slope = rise > 0 ? (q.z1 - q.z0) / length : 0;
        const double drop = thickness * std::sqrt(1 + slope * slope);  // espessura medida na vertical
        const auto at = [&](double s, double side, double z) {
            const double along = backwards ? length - s : s;
            return alongX ? Point3{q.x0 + along, side < 0 ? q.y0 : q.y1, z} : Point3{side < 0 ? q.x0 : q.x1, q.y0 + along, z};
        };
        for (int i = 0; i < steps; ++i) {
            const double s0 = length * i / steps, s1 = length * (i + 1) / steps;
            const double top = q.z0 + (i + 1) * rise;
            const double under0 = q.z0 + slope * s0 - drop, under1 = q.z0 + slope * s1 - drop;
            const auto side = [&](double k) {
                return std::vector<Point3>{at(s0, k, under0), at(s1, k, under1), at(s1, k, top), at(s0, k, top)};
            };
            const auto left = side(-1), right = side(1);
            for (std::size_t k = 0; k < 4; ++k) {
                const std::size_t next = (k + 1) % 4;
                out.faces.push_back({{left[k], left[next], right[next], right[k]}});
            }
            out.faces.push_back({left}), out.faces.push_back({right});
        }
    }
    return out;
}

struct SolidImage::Face {
    struct Corner {
        double x, y, z;
    };
    std::size_t first = 0, count = 0;  // cantos em "all"
    const std::vector<Corner>* all = nullptr;
    double gx = 0, gy = 0;             // profundidade linear na tela: z = z0 + gx·(x − x0) + gy·(y − y0)
    int top = 0, bottom = 0;           // linhas da imagem
    std::uint32_t colour = 0, plane = 0;
    std::int32_t item = 0;
};

void SolidImage::begin(int width, int height, double detail) {
    width_ = std::max(width, 0), height_ = std::max(height, 0), detail_ = detail;
    const auto count = static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_);
    // Só o tamanho: cada faixa limpa a sua parte em draw().
    colour_.resize(count), depth_.resize(count), plane_.resize(count), item_.resize(count);
    items_.clear();
}

void SolidImage::fill(const Face& face, int from, int to) {
    const Face::Corner* c = face.all->data() + face.first;
    for (int row = std::max(from, face.top); row < std::min(to, face.bottom); ++row) {
        const double y = row + 0.5;
        double left = 1e30, right = -1e30;
        for (std::size_t i = 0; i < face.count; ++i) {
            const Face::Corner &p = c[i], &q = c[i + 1 == face.count ? 0 : i + 1];
            if ((p.y <= y) == (q.y <= y)) continue;
            const double x = p.x + (q.x - p.x) * (y - p.y) / (q.y - p.y);
            left = std::min(left, x), right = std::max(right, x);
        }
        const int start = static_cast<int>(std::clamp(std::ceil(left - 0.5), 0.0, static_cast<double>(width_)));
        const int end = static_cast<int>(std::clamp(std::ceil(right - 0.5), 0.0, static_cast<double>(width_)));
        const auto line = static_cast<std::size_t>(row) * static_cast<std::size_t>(width_);
        for (int x = start; x < end; ++x) {
            const auto z = static_cast<float>(c[0].z + face.gx * (x + 0.5 - c[0].x) + face.gy * (y - c[0].y));
            const std::size_t k = line + static_cast<std::size_t>(x);
            if (z >= depth_[k] - 1e-4f) continue;
            depth_[k] = z, colour_[k] = face.colour, plane_[k] = face.plane, item_[k] = face.item;
        }
    }
}

void SolidImage::draw(const std::vector<Solid>& solids, const Camera3D& camera) {
    if (!width_ || !height_) return;
    const Point3 look = camera.forward();
    constexpr Point3 kLight{-0.35, -0.50, 0.79};
    std::vector<Face::Corner> corners;
    std::vector<Face> faces;
    for (const auto& solid : solids) {
        if (solid.faces.empty()) continue;
        items_.push_back(solid.item);
        const auto item = static_cast<std::int32_t>(items_.size());
        // Faces no mesmo plano (topo da viga e da laje): vale sempre a mesma ordem.
        const double bias = 0.001 * (solid.item.kind == SolidKind::Slab ? 4 : solid.item.kind == SolidKind::Stair ? 3
                                     : solid.item.kind == SolidKind::Beam ? 2 : solid.item.kind == SolidKind::Footing ? 1 : 0);
        for (const auto& face : solid.faces) {
            if (face.corners.size() < 3) continue;
            // Normal pela soma dos produtos: serve mesmo se dois cantos coincidirem.
            Point3 n{};
            for (std::size_t i = 1; i + 1 < face.corners.size(); ++i)
                n = n + cross(face.corners[i] - face.corners[0], face.corners[i + 1] - face.corners[0]);
            const double size = norm(n);
            if (size < 1e-14) continue;
            n = n * (1 / size);
            if (dot(n, look) > 0) n = n * -1;
            if (std::abs(dot(n, look)) < 1e-9) continue;  // vista de perfil
            const double light = std::clamp(0.70 + 0.34 * dot(n, kLight), 0.45, 1.0);
            const auto tone = [&](int shift) {
                return static_cast<std::uint32_t>(std::lround(((solid.colour >> shift) & 0xff) * light)) << shift;
            };
            Face out;
            out.item = item, out.colour = 0xff000000u | tone(16) | tone(8) | tone(0);
            // Mesma face plana, mesmo número: barras em sequência não ganham linha entre elas.
            std::uint32_t plane = 2166136261u;
            const auto mix = [&plane](long long v) { plane = (plane ^ static_cast<std::uint32_t>(v)) * 16777619u; plane ^= plane >> 13; };
            mix(static_cast<int>(solid.item.kind) + 1);
            if (face.smooth) mix(solid.item.id), mix(-7);
            else mix(std::llround(n.x * 500)), mix(std::llround(n.y * 500)), mix(std::llround(n.z * 500)),
                 mix(std::llround(dot(n, face.corners[0]) * 200));
            out.plane = plane;
            out.first = corners.size(), out.count = face.corners.size();
            double top = 1e30, bottom = -1e30;
            for (const Point3& p : face.corners) {
                const QPointF s = camera.toScreen(p);
                corners.push_back({s.x() * detail_, s.y() * detail_, camera.depth(p) + bias});
                top = std::min(top, corners.back().y), bottom = std::max(bottom, corners.back().y);
            }
            const Face::Corner* c = corners.data() + out.first;
            double best = 0;
            for (std::size_t i = 1; i + 1 < out.count; ++i) {
                const double ax = c[i].x - c[0].x, ay = c[i].y - c[0].y, bx = c[i + 1].x - c[0].x, by = c[i + 1].y - c[0].y;
                const double det = ax * by - bx * ay;
                if (std::abs(det) <= std::abs(best)) continue;
                best = det;
                const double az = c[i].z - c[0].z, bz = c[i + 1].z - c[0].z;
                out.gx = (az * by - bz * ay) / det, out.gy = (ax * bz - bx * az) / det;
            }
            out.top = static_cast<int>(std::clamp(std::ceil(top - 0.5), 0.0, static_cast<double>(height_)));
            out.bottom = static_cast<int>(std::clamp(std::ceil(bottom - 0.5), 0.0, static_cast<double>(height_)));
            if (std::abs(best) < 1e-9 || out.top >= out.bottom) {
                corners.resize(out.first);
                continue;
            }
            faces.push_back(out);
        }
    }
    for (auto& face : faces) face.all = &corners;
    const auto w = static_cast<std::size_t>(width_);
    inBands(height_, [&](int from, int to) {
        const auto first = static_cast<std::ptrdiff_t>(static_cast<std::size_t>(from) * w), last = static_cast<std::ptrdiff_t>(static_cast<std::size_t>(to) * w);
        std::fill(colour_.begin() + first, colour_.begin() + last, 0u), std::fill(plane_.begin() + first, plane_.begin() + last, 0u);
        std::fill(depth_.begin() + first, depth_.begin() + last, std::numeric_limits<float>::max()), std::fill(item_.begin() + first, item_.begin() + last, 0);
        for (const auto& face : faces) fill(face, from, to);
    });
    // Linhas: onde a face muda, do lado da peça da frente. Cada pixel só olha os vizinhos.
    const auto dark = [](std::uint32_t c) {
        const auto part = [c](int shift) { return static_cast<std::uint32_t>(((c >> shift) & 0xff) * 0.38) << shift; };
        return 0xff000000u | part(16) | part(8) | part(0);
    };
    inBands(height_, [&](int from, int to) {
        for (int row = from; row < to; ++row)
            for (std::size_t x = 0; x < w; ++x) {
                const std::size_t k = static_cast<std::size_t>(row) * w + x;
                const std::uint32_t plane = plane_[k];
                const float depth = depth_[k];
                const bool edge = (x + 1 < w && plane != plane_[k + 1] && depth <= depth_[k + 1]) || (x > 0 && plane != plane_[k - 1] && depth < depth_[k - 1]) ||
                                  (row + 1 < height_ && plane != plane_[k + w] && depth <= depth_[k + w]) || (row > 0 && plane != plane_[k - w] && depth < depth_[k - w]);
                if (edge) colour_[k] = dark(colour_[k]);
            }
    });
}

bool SolidImage::covers(Point3 p, const Camera3D& camera, double slack) const {
    const QPointF s = camera.toScreen(p);
    const int x = static_cast<int>(std::floor(s.x() * detail_)), y = static_cast<int>(std::floor(s.y() * detail_));
    if (x < 0 || y < 0 || x >= width_ || y >= height_) return false;
    const std::size_t k = static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) + static_cast<std::size_t>(x);
    return item_[k] && depth_[k] < camera.depth(p) - slack;
}

const SolidItem* SolidImage::at(QPointF screen) const {
    const int x = static_cast<int>(std::floor(screen.x() * detail_)), y = static_cast<int>(std::floor(screen.y() * detail_));
    if (x < 0 || y < 0 || x >= width_ || y >= height_) return nullptr;
    const auto item = item_[static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) + static_cast<std::size_t>(x)];
    return item ? &items_[static_cast<std::size_t>(item - 1)] : nullptr;
}
}
