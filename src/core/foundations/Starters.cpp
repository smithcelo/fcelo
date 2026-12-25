#include "core/foundations/Starters.h"

#include "core/concrete/Node.h"
#include "core/concrete/Schedule.h"

#include <algorithm>
#include <cmath>

namespace viga::foundations {
namespace {
double upTo5(double metres) { return std::ceil(metres * 20 - 1e-6) / 20; }
double downTo1(double metres) { return std::floor(metres * 100 + 1e-6) / 100; }
}

void addStarters(const model::StructuralModel& m, const model::Footing& f, const std::map<int, concrete::ColumnDesign>& columns,
                 FootingDesign& design) {
    design.starters.clear(), design.starterMass = 0;
    if (!design.errors.empty() || !(design.reach > 0)) return;
    const auto origin = m.point3d(f.node);
    std::vector<model::NodeId> nodes{f.node};
    if (f.kind == model::FootingKind::Combined) nodes.push_back(f.partner);
    if (f.elastic()) nodes.insert(nodes.end(), f.others.begin(), f.others.end());
    for (model::NodeId node : nodes) {
        model::ElementId element = 0;
        if (!checkNode(m, node, &element).empty()) continue;
        const int detail = m.detailOf(element);
        const auto found = columns.find(detail);
        if (found == columns.end() || !found->second.ok()) continue;
        const auto& column = found->second;
        const auto* lance = column.lanceOf(element);
        if (!lance || !lance->bars()) continue;
        const auto& p = m.details().at(detail).params;
        ColumnStarter s;
        s.node = node, s.column = element;
        s.bars = lance->bars(), s.diameter = lance->phi;
        // O pé fica em cima da armadura de baixo, na altura em que a ancoragem foi conferida.
        s.down = downTo1(design.reach);
        // Só para apoiar: gancho não conta em barra comprimida.
        s.leg = upTo5(std::max(10 * s.diameter, 0.10));
        // O traspasse do lance; com o pé do pilar tracionado em alguma combinação, o de tração.
        s.up = upTo5(std::max({concrete::anchorageLength(p, s.diameter, true), 15 * s.diameter, 0.20}));
        for (const auto& e : lance->efforts)
            if (std::min(e.nBase, e.nMax) < -1) s.up = std::max(s.up, upTo5(concrete::lapLength(p, s.diameter, true))), s.pulled = true;
        s.phiStirrup = lance->phiStirrup, s.loops = lance->loops;
        s.spacing = lance->spacing;
        s.stirrups = std::max(2, static_cast<int>(std::floor((s.down - 0.05) / s.spacing + 1e-6)) + 1);
        const auto at = m.point3d(node);
        for (const auto& bar : concrete::columnBarsAt(m, column, element))
            if (!bar.starter) s.places.push_back({at.x - origin.x + bar.x, at.y - origin.y + bar.y});
        double stirrup = 0;
        for (const auto& loop : s.loops) stirrup += loop.length;
        design.starterMass += s.bars * s.length() * concrete::barMass(s.diameter) + s.stirrups * stirrup * concrete::barMass(s.phiStirrup);
        design.starters.push_back(std::move(s));
    }
}
}
