#include "core/solver/Joints.h"

#include "core/concrete/Supports.h"
#include "core/materials/Material.h"
#include "core/model/StructuralModel.h"
#include "core/solver/Expanded.h"
#include "core/solver/Spatial.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>

namespace viga::solver {
namespace {
using model::ElementId;
using model::NodeId;
using model::StructuralModel;

// Direção horizontal da barra, saindo do nó.
std::optional<std::array<double, 2>> outward(const StructuralModel& m, ElementId id, NodeId from) {
    const auto& e = m.elements().at(id);
    const auto a = m.point3d(from), b = m.point3d(e.start == from ? e.end : e.start);
    const double x = b.x - a.x, y = b.y - a.y, length = std::hypot(x, y);
    if (m.vertical(id) || length < 1e-6) return std::nullopt;
    return std::array{x / length, y / length};
}

bool concrete(const StructuralModel& m, ElementId id) {
    const auto& e = m.elements().at(id);
    const auto material = m.materials().find(e.material);
    return material != m.materials().end() && m.sections().count(e.section) && model::looksConcrete(material->second);
}

// Mola do pilar para o giro no plano vertical da direção dada.
double columnSpring(const StructuralModel& m, ElementId id, const std::array<double, 2>& way, double beamWidth) {
    const auto& e = m.elements().at(id);
    const auto& section = m.sections().at(e.section);
    const LocalAxes axes = localAxes(m, id);
    const double alongY = std::pow(way[0] * axes.y.x + way[1] * axes.y.y, 2);
    const double alongZ = std::pow(way[0] * axes.z.x + way[1] * axes.z.y, 2);
    double weak = section.inertiaWeak, inertia = 0;
    const bool rectangle = section.shape == "rectangle" && section.dimensions.size() == 2;
    if (rectangle) {
        const double b = section.dimensions[0], h = section.dimensions[1];  // z local, y local
        const auto width = [&](double whole) { return beamWidth > 0 ? std::min(whole, 1.5 * beamWidth) : whole; };
        inertia = alongY * width(b) * h * h * h / 12 + alongZ * width(h) * b * b * b / 12;
    } else {
        if (!(weak > 0)) weak = section.inertia;
        inertia = alongY * section.inertia + alongZ * weak;
    }
    return 4 * m.materials().at(e.material).e * inertia / m.length(id);
}
}

int softenJoints(StructuralModel& m, const Options& options) {
    if (!(options.jointReduction >= 1)) return 0;
    std::map<NodeId, std::vector<ElementId>> bars;
    for (const auto& [id, e] : m.elements()) bars[e.start].push_back(id), bars[e.end].push_back(id);
    struct Spring {
        ElementId element;
        bool atStart;
        double value;
    };
    std::vector<Spring> springs;
    for (const auto& [node, around] : bars) {
        if (m.hinges().count(node)) continue;
        // O pilar que chega por baixo; se não houver, o de cima.
        ElementId column = 0;
        for (const ElementId id : around) {
            if (!m.vertical(id) || !concrete(m, id)) continue;
            const auto& e = m.elements().at(id);
            const bool below = m.point3d(e.start == node ? e.end : e.start).z < m.point3d(node).z;
            if (below || !column) column = id;
        }
        if (!column) continue;
        for (const ElementId id : around) {
            const auto way = outward(m, id, node);
            if (!way || !concrete(m, id)) continue;
            const auto& e = m.elements().at(id);
            const bool atStart = e.start == node;
            if ((atStart ? e.springStart : e.springEnd) > 0) continue;
            if ((atStart ? e.releaseStart : e.releaseEnd) & model::kReleaseMoment) continue;
            const bool continues = std::any_of(around.begin(), around.end(), [&](ElementId other) {
                if (other == id) return false;
                const auto back = outward(m, other, node);
                const auto& o = m.elements().at(other);
                return back && !((o.start == node ? o.releaseStart : o.releaseEnd) & model::kReleaseMoment) &&
                       (*back)[0] * (*way)[0] + (*back)[1] * (*way)[1] < -0.985;
            });
            if (continues) continue;
            const auto& section = m.sections().at(e.section);
            const double width =
                section.shape == "rectangle" && section.dimensions.size() == 2 ? section.dimensions[0] : 0;
            springs.push_back({id, atStart, columnSpring(m, column, *way, width) / options.jointReduction});
        }
    }
    int count = 0;
    for (const auto& s : springs)
        if (s.value > 0 && !m.setSpring(s.element, s.atStart, s.value)) ++count;
    return count;
}

std::map<int, std::array<double, 2>> columnShifts(const StructuralModel& m) {
    std::map<int, std::array<double, 2>> out;
    for (const auto& [detail, d] : m.details()) {
        if (!d.column || (!d.alignB && !d.alignH) || d.elements.empty()) continue;
        auto bars = d.elements;
        const auto low = [&](ElementId id) {
            const auto& e = m.elements().at(id);
            return std::min(m.point3d(e.start).z, m.point3d(e.end).z);
        };
        if (std::any_of(bars.begin(), bars.end(), [&](ElementId id) { return !m.elements().count(id) || !m.vertical(id); })) continue;
        std::sort(bars.begin(), bars.end(), [&](ElementId a, ElementId b) { return low(a) < low(b); });
        // Lados nos eixos da barra de baixo, que valem para o pilar todo.
        const LocalAxes axes = localAxes(m, bars.front());
        const auto sides = [&](ElementId id) -> std::optional<std::array<double, 2>> {
            const auto found = m.sections().find(m.elements().at(id).section);
            if (found == m.sections().end() || found->second.dimensions.empty()) return std::nullopt;
            const auto& s = found->second;
            if (s.shape != "rectangle" && s.shape != "square" && s.shape != "circle") return std::nullopt;
            double b = s.dimensions[0], h = s.shape == "rectangle" && s.dimensions.size() > 1 ? s.dimensions[1] : b;
            const LocalAxes own = localAxes(m, id);
            const double along = std::abs(own.y.x * axes.y.x + own.y.y * axes.y.y);
            if (along < 0.02) std::swap(b, h);
            else if (along < 0.98) return std::nullopt;
            return std::array{b, h};
        };
        std::array<double, 2> move{0, 0};
        auto below = sides(bars.front());
        for (std::size_t i = 1; i < bars.size(); ++i) {
            const auto above = sides(bars[i]);
            if (above && below) {
                const double z = d.alignB * ((*below)[0] - (*above)[0]) / 2, y = d.alignH * ((*below)[1] - (*above)[1]) / 2;
                move[0] += z * axes.z.x + y * axes.y.x, move[1] += z * axes.z.y + y * axes.y.y;
            }
            below = above;
            if (std::hypot(move[0], move[1]) > 1e-9) out[bars[i]] = move;
        }
    }
    return out;
}

std::map<int, BarEnds> barEnds(const StructuralModel& m, bool rigid) {
    std::map<int, BarEnds> out;
    const auto shifts = columnShifts(m);
    const auto shiftOf = [&](ElementId id) {
        const auto found = shifts.find(id);
        return found == shifts.end() ? std::array{0.0, 0.0} : found->second;
    };
    if (!shifts.empty())
        for (const auto& [id, e] : m.elements()) {
            if (!m.vertical(id)) continue;
            const bool up = m.point3d(e.end).z > m.point3d(e.start).z;
            const NodeId foot = up ? e.start : e.end;
            const double z = m.point3d(foot).z;
            for (ElementId other : m.elementsOf(foot)) {
                const auto& o = m.elements().at(other);
                if (other == id || !m.vertical(other) || m.point3d(o.start == foot ? o.end : o.start).z > z) continue;
                const auto mine = shiftOf(id), below = shiftOf(other);
                const std::array<double, 2> jump{mine[0] - below[0], mine[1] - below[1]};
                if (std::hypot(jump[0], jump[1]) > 1e-9) out[id].jump = jump, out[id].jumpAtStart = up;
            }
        }
    if (!rigid) return out;
    std::map<NodeId, std::vector<ElementId>> bars;
    for (const auto& [id, e] : m.elements()) bars[e.start].push_back(id), bars[e.end].push_back(id);
    constexpr double kFlexible = 0.3;  // parcela da altura que ainda se deforma dentro do nó
    for (const auto& [node, around] : bars) {
        std::vector<ElementId> columns, beams;
        for (ElementId id : around) {
            if (!concrete(m, id)) continue;
            if (m.vertical(id)) columns.push_back(id);
            else if (m.level(id)) beams.push_back(id);
        }
        if (columns.empty() || beams.empty()) continue;
        double deepest = 0;
        for (ElementId id : beams) deepest = std::max(deepest, viga::concrete::beamDepth(m, id));
        // O pilar de baixo é o que dá a largura do nó; no último piso, também.
        ElementId column = columns.front();
        for (ElementId id : columns) {
            const auto& e = m.elements().at(id);
            if (m.point3d(e.start == node ? e.end : e.start).z < m.point3d(node).z) column = id;
        }
        const auto put = [&](ElementId id, double length) {
            const auto& e = m.elements().at(id);
            // Nunca mais que um quarto da barra: o resto precisa se deformar.
            length = std::min(length, m.length(id) / 4);
            if (length > 0.01) out[id].rigid[e.start == node ? 0 : 1] = length;
        };
        for (ElementId id : beams) {
            const auto way = outward(m, id, node);
            if (!way) continue;
            const auto support = viga::concrete::supportAt(m, node, {id}, *way, 0);
            if (support.kind == viga::concrete::SupportKind::Column)
                put(id, support.after - kFlexible * viga::concrete::beamDepth(m, id));
        }
        for (ElementId id : columns) {
            const auto& d = m.sections().at(m.elements().at(id).section).dimensions;
            if (!d.empty()) put(id, deepest / 2 - kFlexible * *std::max_element(d.begin(), d.end()));
        }
    }
    return out;
}

TorsionTrial tryWithoutTorsion(const StructuralModel& original, const Options& chosen) {
    TorsionTrial out;
    // O vento tem sentidos opostos: somados, não dizem nada. Bastam as cargas verticais.
    StructuralModel m = original;
    std::vector<int> wind;
    for (const auto& [id, load] : m.loads())
        if (load.action != model::Action::Permanent && load.action != model::Action::Live) wind.push_back(id);
    if (!wind.empty()) m.remove({}, {}, wind);
    Options options = chosen;
    options.type = AnalysisType::Linear;
    options.combinations.enabled = false;
    SolveScope scope;
    scope.stability = scope.limits = scope.gammaZ = false;
    std::array<Analysis, 2> run;
    for (int i = 0; i < 2; ++i) {
        options.torsionStiffness = i ? kNeglectedTorsion : 1.0;
        const Expanded expanded = expand(m, options);
        if (!expanded.errors.empty()) {
            out.errors = expanded.errors;
            return out;
        }
        run[i] = solveExpanded(expanded, options, scope);
        if (!run[i].spatial) {
            out.errors = run[i].errors;
            if (out.errors.empty()) out.errors.push_back("A torção só existe em estruturas 3D.");
            return out;
        }
    }
    const auto torsion = [](const Results3d& r) {
        std::map<int, double> most;
        for (const auto& bar : r.members) {
            const Span& s = bar.effort[static_cast<std::size_t>(Effort::Torsion)];
            most[bar.element] = std::max(std::abs(s.max), std::abs(s.min));
        }
        return most;
    };
    const auto whole = torsion(*run[0].spatial), none = torsion(*run[1].spatial);
    double largest = 0;
    for (const auto& [id, value] : none) largest = std::max(largest, value);
    for (const auto& [id, value] : whole)
        // Menos de 1 kN·m, ou desprezível perto da maior que restou, não decide nada.
        if (!m.vertical(id) && none.at(id) > 1000 && none.at(id) > 0.05 * largest && none.at(id) > 0.5 * value)
            out.needed.push_back(id);
    if (run[0].spatial->maxDisplacement > 0)
        out.sway = run[1].spatial->maxDisplacement / run[0].spatial->maxDisplacement;
    return out;
}
}
