#include "core/building/Columns.h"
#include "core/concrete/Column.h"
#include "core/slabs/Slabs.h"
#include "core/solver/Spatial.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace viga::building {
using model::Element;
using model::ElementId;
using model::NodeId;
using model::StructuralModel;

namespace {
double low(const StructuralModel& m, ElementId id) {
    const auto& e = m.elements().at(id);
    return std::min(m.point3d(e.start).z, m.point3d(e.end).z);
}
NodeId topOf(const StructuralModel& m, ElementId id) {
    const auto& e = m.elements().at(id);
    return m.point3d(e.end).z > m.point3d(e.start).z ? e.end : e.start;
}
NodeId footOf(const StructuralModel& m, ElementId id) {
    const auto& e = m.elements().at(id);
    return topOf(m, id) == e.end ? e.start : e.end;
}
}

const Stretch* ColumnLine::at(double z) const {
    for (const auto& s : stretches)
        if (z > s.z0 - 1e-6 && z < s.z1 + 1e-6) return &s;
    return nullptr;
}

std::vector<ColumnLine> columnLines(const StructuralModel& m) {
    std::map<NodeId, ElementId> above;  // a barra que sobe de cada nó
    std::set<NodeId> tops;
    std::vector<ElementId> all;
    for (const auto& [id, e] : m.elements())
        if (m.vertical(id)) above.emplace(footOf(m, id), id), tops.insert(topOf(m, id)), all.push_back(id);
    std::set<NodeId> floors;
    for (const auto& [id, e] : m.elements())
        if (!m.vertical(id)) floors.insert(e.start), floors.insert(e.end);
    std::vector<ColumnLine> out;
    for (ElementId id : all) {
        if (tops.count(footOf(m, id))) continue;  // há outra embaixo
        ColumnLine line;
        const auto foot = m.point3d(footOf(m, id));
        line.x = foot.x, line.y = foot.y;
        for (ElementId bar = id;;) {
            line.bars.push_back(bar);
            const auto next = above.find(topOf(m, bar));
            if (next == above.end()) break;
            bar = next->second;
        }
        for (ElementId bar : line.bars) {
            const NodeId node = footOf(m, bar);
            const bool starts = line.stretches.empty() || floors.count(node) || m.supports().count(node) || slabs::touchesSlab(m, node);
            if (starts) line.stretches.push_back({m.point3d(node).z, 0, {}});
            line.stretches.back().bars.push_back(bar);
            line.stretches.back().z1 = m.point3d(topOf(m, bar)).z;
        }
        out.push_back(std::move(line));
    }
    return out;
}

std::optional<std::array<double, 2>> sidesOf(const StructuralModel& m, const ColumnLine& line, ElementId bar) {
    const auto found = m.sections().find(m.elements().at(bar).section);
    if (found == m.sections().end() || found->second.dimensions.empty()) return std::nullopt;
    const auto& s = found->second;
    if (s.shape != "rectangle" && s.shape != "square" && s.shape != "circle") return std::nullopt;
    double b = s.dimensions[0], h = s.shape == "rectangle" && s.dimensions.size() > 1 ? s.dimensions[1] : b;
    const auto axes = solver::localAxes(m, line.bars.front()), own = solver::localAxes(m, bar);
    const double along = std::abs(own.y.x * axes.y.x + own.y.y * axes.y.y);
    if (along < 0.02) std::swap(b, h);
    else if (along < 0.98) return std::nullopt;
    return std::array{b, h};
}

Settled settleColumns(const StructuralModel& before, StructuralModel& next, bool propagate) {
    Settled out;
    if (std::none_of(next.elements().begin(), next.elements().end(), [](const auto& item) { return item.second.follow; })) return out;
    for (const auto& line : columnLines(next)) {
        const bool linked = std::any_of(line.bars.begin(), line.bars.end(), [&](ElementId id) { return next.elements().at(id).follow; });
        if (!linked) continue;
        next.setFollow(line.bars.front(), false);  // não há o que seguir
        for (std::size_t i = 1; i < line.bars.size(); ++i) {
            const ElementId id = line.bars[i];
            const Element below = next.elements().at(line.bars[i - 1]), own = next.elements().at(id);
            const bool same = below.section == own.section && std::abs(below.roll - own.roll) < 1e-9;
            const auto old = before.elements().find(id);
            if (old == before.elements().end()) {
                // Barra nova num pilar vinculado: metade de uma dividida, ou mais um andar. Segue, se
                // for igual ou ainda não tiver seção.
                if (same) next.setFollow(id, true);
                else if (!own.section && below.section) {
                    next.assign({id}, own.material || !below.material ? std::nullopt : std::optional(below.material), below.section);
                    next.setRoll(id, below.roll);
                    next.setFollow(id, true);
                    ++out.changed;
                } else next.setFollow(id, false);
                continue;
            }
            if (!own.follow || same) continue;
            const bool touched = old->second.section != own.section || std::abs(old->second.roll - own.roll) > 1e-9;
            if ((touched && old->second.follow) || !propagate || !below.section) {
                next.setFollow(id, false);
                ++out.released;
                continue;
            }
            next.assign({id}, std::nullopt, below.section);
            next.setRoll(id, below.roll);
            ++out.changed;
        }
        // O pilar com um detalhamento só continua com um só quando ganha mais um trecho.
        const int detail = next.detailOf(line.bars.front());
        if (!detail || next.details().at(detail).elements.size() >= line.bars.size()) continue;
        if (std::all_of(line.bars.begin(), line.bars.end(), [&](ElementId id) {
                const int own = next.detailOf(id);
                return own == detail || (!own && !before.elements().count(id));
            })) {
            auto whole = next.details().at(detail);
            whole.elements = line.bars;
            if (concrete::checkColumn(next, whole.elements).empty()) next.setDetail(whole);
        }
    }
    return out;
}

int linkEqual(StructuralModel& m, const ColumnLine& line, std::size_t first) {
    int count = 0;
    for (std::size_t i = std::max<std::size_t>(first, 1); i < line.bars.size(); ++i) {
        const auto &below = m.elements().at(line.bars[i - 1]), &own = m.elements().at(line.bars[i]);
        if (own.follow || !own.section || own.section != below.section || std::abs(own.roll - below.roll) > 1e-9) continue;
        m.setFollow(line.bars[i], true);
        ++count;
    }
    return count;
}

void unlink(StructuralModel& m, const ColumnLine& line) {
    for (ElementId id : line.bars) m.setFollow(id, false);
}

std::array<int, 2> alignment(const StructuralModel& m, const ColumnLine& line) {
    const int detail = m.detailOf(line.bars.front());
    if (!detail) return {0, 0};
    const auto& d = m.details().at(detail);
    return {d.alignB, d.alignH};
}

std::optional<std::string> align(StructuralModel& m, const ColumnLine& line, std::array<int, 2> faces) {
    concrete::BeamDetail detail;
    if (const int own = m.detailOf(line.bars.front())) detail = m.details().at(own);
    else {
        // O mesmo detalhamento automático que o F5 criaria.
        detail.column = true;
        double fck = 50e6;
        for (ElementId id : line.bars) {
            const auto material = m.materials().find(m.elements().at(id).material);
            if (material == m.materials().end() || !model::looksConcrete(material->second))
                return "O alinhamento é dos pilares de concreto: " + m.elementName(id) + " não tem um concreto com resistências informadas.";
            fck = std::min(fck, material->second.strengthCompression);
        }
        detail.params.fck = std::max(fck, 20e6);
    }
    if (faces == std::array{0, 0} && !detail.id) return std::nullopt;
    detail.elements = line.bars;
    if (const auto wrong = concrete::checkColumn(m, detail.elements); !wrong.empty()) return wrong;
    detail.alignB = faces[0], detail.alignH = faces[1];
    return m.setDetail(detail);
}

namespace {
// Os eixos locais z (largura) e y (altura) em planta, cada um levado ao eixo da tela mais próximo.
struct Turn {
    bool zAlongX = true;
    int z = 1, y = 1;  // sentido
};
Turn turnOf(const StructuralModel& m, const ColumnLine& line) {
    const auto axes = solver::localAxes(m, line.bars.front());
    Turn t;
    t.zAlongX = std::abs(axes.z.x) >= std::abs(axes.z.y) - 1e-9;
    t.z = (t.zAlongX ? axes.z.x : axes.z.y) < 0 ? -1 : 1;
    t.y = (t.zAlongX ? axes.y.y : axes.y.x) < 0 ? -1 : 1;
    return t;
}
}

std::array<int, 2> facesFromPlan(const StructuralModel& m, const ColumnLine& line, std::array<int, 2> plan) {
    const Turn t = turnOf(m, line);
    return {t.z * plan[t.zAlongX ? 0 : 1], t.y * plan[t.zAlongX ? 1 : 0]};
}

std::array<int, 2> planFromFaces(const StructuralModel& m, const ColumnLine& line, std::array<int, 2> faces) {
    const Turn t = turnOf(m, line);
    std::array<int, 2> out{};
    out[t.zAlongX ? 0 : 1] = t.z * faces[0], out[t.zAlongX ? 1 : 0] = t.y * faces[1];
    return out;
}
}
