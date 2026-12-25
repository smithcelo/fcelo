#include "core/concrete/Supports.h"

#include "core/concrete/Section.h"
#include "core/solver/Joints.h"
#include "core/solver/Spatial.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace viga::concrete {
namespace {
using model::ElementId;
using model::NodeId;
using model::StructuralModel;

std::array<double, 2> direction(const StructuralModel& m, ElementId id, NodeId from) {
    const auto& e = m.elements().at(id);
    const auto a = m.point3d(from), b = m.point3d(e.start == from ? e.end : e.start);
    const double x = b.x - a.x, y = b.y - a.y, length = std::hypot(x, y);
    return length > 1e-9 ? std::array{x / length, y / length} : std::array{0.0, 0.0};
}

const model::Section* sectionOf(const StructuralModel& m, ElementId id) {
    const auto found = m.sections().find(m.elements().at(id).section);
    return found == m.sections().end() || found->second.dimensions.empty() ? nullptr : &found->second;
}

double webWidth(const model::Section& s) {
    if (s.shape == "t" || s.shape == "t_inverted") return s.dimensions.size() > 2 ? s.dimensions[2] : 0;
    return s.dimensions[0];
}

// Da origem até a saída mais distante do contorno, nos dois sentidos de uma reta.
std::array<double, 2> reach(const std::vector<std::array<double, 2>>& outline, const std::array<double, 2>& at,
                            const std::array<double, 2>& way) {
    double ahead = 0, behind = 0;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const auto &p = outline[i], &q = outline[(i + 1) % outline.size()];
        const double dx = q[0] - p[0], dy = q[1] - p[1], det = way[0] * dy - way[1] * dx;
        if (std::abs(det) < 1e-12) continue;
        const double rx = p[0] - at[0], ry = p[1] - at[1];
        const double t = (rx * dy - ry * dx) / det, s = (rx * way[1] - ry * way[0]) / det;
        if (s < -1e-9 || s > 1 + 1e-9) continue;
        ahead = std::max(ahead, t), behind = std::max(behind, -t);
    }
    return {behind, ahead};
}
}

std::vector<std::array<double, 2>> columnPlan(const StructuralModel& m, ElementId column) {
    const auto* section = sectionOf(m, column);
    if (!section) return {};
    const auto& d = section->dimensions;
    Section2d shape;
    if (section->shape == "circle") shape = circleSection(d[0]);
    else if (section->shape == "l" && d.size() > 2) shape = angleSection(d[1], d[0], d[2]);
    else if (section->shape == "square") shape = rectangleSection(d[0], d[0]);
    else if (section->shape == "rectangle" && d.size() > 1) shape = rectangleSection(d[0], d[1]);
    else return {};
    const auto axes = solver::localAxes(m, column);
    const auto shifts = solver::columnShifts(m);
    const auto found = shifts.find(column);
    const std::array<double, 2> move = found == shifts.end() ? std::array{0.0, 0.0} : found->second;
    std::vector<std::array<double, 2>> out;
    for (const auto& [z, y] : shape.outline)
        out.push_back({z * axes.z.x + y * axes.y.x + move[0], z * axes.z.y + y * axes.y.y + move[1]});
    return out;
}

double beamDepth(const StructuralModel& m, ElementId beam) {
    const auto* s = sectionOf(m, beam);
    if (!s) return 0;
    return s->shape == "rectangle" && s->dimensions.size() > 1 ? s->dimensions[1] : s->dimensions[0];
}

double beamDrop(const StructuralModel& m, ElementId beam) {
    const int detail = m.detailOf(beam);
    return detail ? m.details().at(detail).params.drop : 0;
}

BeamSupport supportAt(const StructuralModel& m, NodeId node, const std::vector<ElementId>& elements,
                      const std::array<double, 2>& way, double width) {
    BeamSupport out;
    ElementId column = 0;
    std::vector<ElementId> crossing;
    const double z = m.point3d(node).z;
    for (ElementId id : m.elementsOf(node)) {
        if (std::find(elements.begin(), elements.end(), id) != elements.end()) continue;
        const auto& e = m.elements().at(id);
        if (m.vertical(id)) {
            const bool below = m.point3d(e.start == node ? e.end : e.start).z < z;
            if (below || !column) column = id;
            out.below = out.below || below;
        } else if (m.level(id)) {
            const auto other = direction(m, id, node);
            const double along = other[0] * way[0] + other[1] * way[1];
            // Uma ponta tem um só lado livre: a outra viga no alinhamento é a continuação.
            if (std::abs(along) > 0.985) out.through = true;
            else crossing.push_back(id);
        }
    }
    const std::array<double, 2> normal{-way[1], way[0]};
    if (column) {
        const auto outline = columnPlan(m, column);
        out.element = column;
        if (!outline.empty()) {
            out.kind = SupportKind::Column;
            // Nos cantos da viga o apoio pode ser menor (pilar circular ou em L): vale o menor.
            out.before = out.after = std::numeric_limits<double>::max();
            for (double offset : {-0.45 * width, 0.0, 0.45 * width}) {
                const auto r = reach(outline, {normal[0] * offset, normal[1] * offset}, way);
                if (r[0] + r[1] < 1e-6) continue;  // esta linha não cruza o pilar
                out.before = std::min(out.before, r[0]), out.after = std::min(out.after, r[1]);
            }
            if (out.before > 1e3) out.before = out.after = 0, out.kind = SupportKind::Point;
            const auto sides = reach(outline, {0, 0}, normal);
            out.side = std::min(sides[0], sides[1]);
        }
        return out;
    }
    if (m.supports().count(node)) return out;
    for (ElementId id : crossing) {
        const auto* s = sectionOf(m, id);
        if (!s) continue;
        const auto other = direction(m, id, node);
        const double sine = std::abs(other[0] * normal[0] + other[1] * normal[1]);
        const double half = webWidth(*s) / 2 / std::max(sine, 0.3), depth = beamDepth(m, id);
        if (out.kind == SupportKind::Beam && depth <= out.height) continue;
        out.kind = SupportKind::Beam, out.element = id, out.height = depth, out.drop = beamDrop(m, id);
        out.before = out.after = half, out.side = 10;
    }
    return out;
}
}
