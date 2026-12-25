#include "core/concrete/Node.h"
#include "core/concrete/Supports.h"

#include "core/solver/Joints.h"
#include "core/solver/Spatial.h"

#include <algorithm>
#include <cmath>

namespace viga::concrete {
namespace {
std::string millimetres(double diameter) {
    std::string out = std::to_string(static_cast<int>(std::lround(diameter * 1e4)));
    if (out.ends_with('0')) return out.substr(0, out.size() - 1);
    return out.substr(0, out.size() - 1) + "," + out.back();
}
}

std::vector<ColumnBar> columnBarsAt(const model::StructuralModel& m, const ColumnDesign& column, model::ElementId element) {
    std::vector<ColumnBar> out;
    const Lance* lance = column.lanceOf(element);
    if (!lance || !lance->bars()) return out;
    const auto index = static_cast<std::size_t>(lance - column.lances.data());
    const auto axes = solver::localAxes(m, element);
    const auto shifts = solver::columnShifts(m);
    const auto shiftOf = [&](model::ElementId id) {
        const auto found = shifts.find(id);
        return found == shifts.end() ? std::array{0.0, 0.0} : found->second;
    };
    const auto put = [&](const SteelBar& bar, double diameter, BarFate fate, bool starter, const std::array<double, 2>& shift) {
        out.push_back({bar.z * axes.z.x + bar.y * axes.y.x + shift[0], bar.z * axes.z.y + bar.y * axes.y.y + shift[1], diameter, fate, starter});
    };
    const Transition* above = column.transitionAbove(index);
    const auto bars = barsOf(*lance, column.cover);
    const auto own = shiftOf(element);
    for (std::size_t i = 0; i < bars.size(); ++i) {
        BarFate fate = index + 1 == column.lances.size() ? BarFate::End : BarFate::Straight;
        if (above)
            for (const auto& link : above->links)
                if (link.lower == static_cast<int>(i)) fate = link.fate;
        put(bars[i], lance->phi, fate, false, own);
    }
    if (above && above->starters && index + 1 < column.lances.size()) {
        const Lance& next = column.lances[index + 1];
        const auto upper = barsOf(next, column.cover);
        const auto shift = shiftOf(next.elements.front());
        for (const auto& link : above->links)
            if (link.lower < 0) put(upper[static_cast<std::size_t>(link.upper)], above->starterDiameter, BarFate::Straight, true, shift);
    }
    return out;
}

std::vector<NodeCheck> checkNodes(const model::StructuralModel& m, const BeamDetail& detail, const Design& d,
                                  const std::map<int, ColumnDesign>& columns) {
    std::vector<NodeCheck> out;
    if (!d.errors.empty() || d.elements.empty()) return out;
    const int id = detail.id;
    const auto& p = detail.params;
    const auto& first = m.elements().at(d.elements.front());
    const auto a = m.point3d(first.start), b = m.point3d(first.end);
    const double run = std::hypot(b.x - a.x, b.y - a.y), nx = -(b.y - a.y) / run, ny = (b.x - a.x) / run;
    for (std::size_t k = 0; k < d.holders.size(); ++k) {
        const BeamSupport& support = d.holders[k];
        if (support.kind != SupportKind::Column) continue;
        NodeCheck check;
        check.beam = id, check.support = k, check.column = m.detailOf(support.element);
        const auto column = columns.find(check.column);
        if (column == columns.end() || !column->second.errors.empty()) {
            out.push_back(check);
            continue;
        }
        // Faixa dentro do estribo da viga, com as barras do pilar no caminho.
        const double from = -d.width / 2 + p.cover + d.phiStirrup, to = -from;
        std::vector<std::pair<double, double>> blocked;
        for (const auto& bar : columnBarsAt(m, column->second, support.element)) {
            const double u = bar.x * nx + bar.y * ny;
            blocked.push_back({u - bar.diameter / 2, u + bar.diameter / 2});
        }
        std::sort(blocked.begin(), blocked.end());
        struct Row { int count = 0; double diameter = 0; };
        std::map<std::pair<Face, int>, Row> rows;
        for (const double x : {support.x - 1e-3, support.x + 1e-3}) {
            if (x < 0 || x > d.length) continue;
            std::map<std::pair<Face, int>, Row> here;
            for (const auto* bar : d.barsAt(x)) {
                if (bar->face != Face::Bottom && bar->face != Face::Top) continue;
                if (std::abs(bar->across - d.boxWidth() / 2) > d.width / 2) continue;  // na mesa
                Row& row = here[{bar->face, bar->layer}];
                ++row.count, row.diameter = std::max(row.diameter, bar->diameter);
            }
            for (const auto& [key, row] : here)
                if (row.count > rows[key].count) rows[key] = row;
        }
        for (const auto& [key, row] : rows) {
            const double gap = std::max({0.02, row.diameter, 1.2 * p.aggregate});
            int room = 0;
            double at = from;
            const auto count = [&](double end) {
                const double wide = end - at;
                if (wide >= row.diameter - 1e-4) room += 1 + static_cast<int>(std::floor((wide - row.diameter) / (row.diameter + gap) + 1e-6));
            };
            for (const auto& [low, high] : blocked) {
                if (high <= from || low >= to) continue;
                count(std::min(low, to));
                at = std::max(at, high);
            }
            count(to);
            if (room >= row.count) continue;
            check.passes = false, check.face = key.first, check.room = room;
            check.problem = "No pilar " + m.elementNames({support.element}) + " não passam as " + std::to_string(row.count) + " barras φ" +
                            millimetres(row.diameter) + " da " + std::to_string(key.second) + "ª camada " +
                            (key.first == Face::Top ? "de cima" : "de baixo") + ": entre as barras do pilar cabem " + std::to_string(room) +
                            ". Use menos barras por camada na viga ou mude o número de barras do pilar.";
            break;
        }
        out.push_back(check);
    }
    return out;
}

std::vector<NodeCheck> checkNodes(const model::StructuralModel& m, const std::map<int, Design>& beams,
                                  const std::map<int, ColumnDesign>& columns) {
    std::vector<NodeCheck> out;
    for (const auto& [id, d] : beams) {
        const auto detail = m.details().find(id);
        if (detail == m.details().end()) continue;
        const auto own = checkNodes(m, detail->second, d, columns);
        out.insert(out.end(), own.begin(), own.end());
    }
    return out;
}

std::vector<JointShear> jointShears(const model::StructuralModel& m, const BeamDetail& detail, const Design& d) {
    std::vector<JointShear> out;
    if (!d.errors.empty() || d.elements.empty()) return out;
    const auto wayOf = [&](model::ElementId id, model::NodeId from) {
        const auto& e = m.elements().at(id);
        const auto a = m.point3d(from), b = m.point3d(e.start == from ? e.end : e.start);
        const double run = std::hypot(b.x - a.x, b.y - a.y);
        return std::array{(b.x - a.x) / run, (b.y - a.y) / run};
    };
    const auto& first = m.elements().at(d.elements.front());
    const auto way = wayOf(d.elements.front(), first.start);
    const std::array<double, 2> normal{-way[1], way[0]};
    for (std::size_t k = 0; k < d.holders.size(); ++k) {
        const BeamSupport& s = d.holders[k];
        // Com outra viga na continuação, detalhada à parte, falta o momento do outro lado.
        if (s.kind != SupportKind::Column || s.through || !(s.swing > 500)) continue;
        model::NodeId node = first.start;
        double at = 0;
        for (model::ElementId id : d.elements) {
            at += m.length(id);
            if (std::abs(at - s.x) < 1e-6) node = m.elements().at(id).end;
        }
        // O pilar segue para cima? E que vigas chegam de lado?
        bool above = false;
        std::array<double, 2> lateral{};
        for (model::ElementId id : m.elementsOf(node)) {
            const auto& e = m.elements().at(id);
            if (m.vertical(id)) {
                const double z = m.point3d(e.start == node ? e.end : e.start).z - m.point3d(node).z;
                above = above || z >= s.width() - 1e-9;
            } else if (m.level(id)) {
                const auto other = wayOf(id, node);
                const double side = other[0] * normal[0] + other[1] * normal[1];
                const auto section = m.sections().find(m.elements().at(id).section);
                if (std::abs(side) < 0.9 || section == m.sections().end() || section->second.dimensions.empty()) continue;
                const auto& q = section->second;
                const double web = q.shape == "t" || q.shape == "t_inverted" ? q.dimensions[2] : q.dimensions[0];
                lateral[side > 0 ? 1 : 0] = std::max(lateral[side > 0 ? 1 : 0], web);
            }
        }
        const bool confined = std::min(lateral[0], lateral[1]) >= 0.75 * s.width() - 1e-9;
        const bool passes = s.x > 1e-6 && s.x < d.length - 1e-6;  // a viga existe dos dois lados
        JointShear j;
        j.beam = detail.id, j.support = k, j.column = s.element;
        const int steps = (above ? 1 : 0) + (passes ? 1 : 0) + (confined ? 1 : 0);
        j.factor = steps == 3 ? 24 : steps == 2 ? 20 : steps == 1 ? 15 : 12;
        // Largura útil: a do pilar, até a da viga mais a altura do nó, e centrada na viga.
        const auto outline = columnPlan(m, s.element);
        double low = 1e9, high = -1e9;
        for (const auto& q : outline) low = std::min(low, q[0] * normal[0] + q[1] * normal[1]), high = std::max(high, q[0] * normal[0] + q[1] * normal[1]);
        const double wide = high - low, nearest = std::min(high, -low);
        const double b = std::min({wide, d.width + s.width(), 2 * std::max(nearest, d.width / 2)});
        j.area = b * s.width();
        const auto& p = detail.params;
        j.resistance = 0.75 * j.factor * 0.083 * std::sqrt(p.fck / 1e6) * 1e6 * j.area;
        j.force = s.swing / (0.9 * std::min(d.d, d.dTop));
        out.push_back(j);
    }
    return out;
}
}
