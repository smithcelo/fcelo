#include "core/concrete/Node.h"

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

std::vector<NodeCheck> checkNodes(const model::StructuralModel& m, const std::map<int, Design>& beams,
                                  const std::map<int, ColumnDesign>& columns) {
    std::vector<NodeCheck> out;
    for (const auto& [id, d] : beams) {
        const auto detail = m.details().find(id);
        if (!d.errors.empty() || detail == m.details().end() || d.elements.empty()) continue;
        const auto& p = detail->second.params;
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
                check.passes = false;
                check.problem = "No pilar " + m.elementNames({support.element}) + " não passam as " + std::to_string(row.count) + " barras φ" +
                                millimetres(row.diameter) + " da " + std::to_string(key.second) + "ª camada " +
                                (key.first == Face::Top ? "de cima" : "de baixo") + ": entre as barras do pilar cabem " + std::to_string(room) +
                                ". Use menos barras por camada na viga ou mude o número de barras do pilar.";
                break;
            }
            out.push_back(check);
        }
    }
    return out;
}
}
