#include "core/foundations/Buried.h"

#include <algorithm>
#include <cmath>

namespace viga::foundations {
using model::ElementId;
using model::NodeId;

Gap buriedGap(const model::StructuralModel& m, double ground) {
    Gap out;
    for (const auto& [id, f] : m.footings()) {
        if (f.kind != model::FootingKind::Isolated || !m.nodes().count(f.node)) continue;
        const double missing = m.point3d(f.node).z - (ground - f.depth + f.h);
        if (missing > 0.12) out.footings.push_back(id), out.height = std::max(out.height, missing);
    }
    return out;
}

std::string lowerSupports(model::StructuralModel& target, const Gap& gap) {
    auto m = target;
    if (gap.footings.empty()) return "Nenhum apoio precisa descer.";
    double lowest = 1e30;
    for (int id : gap.footings) lowest = std::min(lowest, m.point3d(m.footings().at(id).node).z);
    for (int id : gap.footings) {
        auto f = m.footings().at(id);
        ElementId column = 0;
        if (const auto wrong = checkNode(m, f.node, &column); !wrong.empty()) return nameOf(f) + ": " + wrong;
        const auto at = m.point3d(f.node);
        const auto above = m.elements().at(column);
        NodeId foot = 0;
        ElementId piece = 0;
        if (const auto wrong = m.addNode3d({at.x, at.y, lowest - gap.height}, false, &foot)) return *wrong;
        if (const auto wrong = m.addElement(foot, f.node, &piece)) return *wrong;
        if (const auto wrong = m.assign({piece}, above.material, above.section)) return *wrong;
        if (const auto wrong = m.setRoll(piece, above.roll)) return *wrong;  // toda barra em pé vai de baixo para cima: o giro vale igual
        const auto support = m.supports().at(f.node);
        const NodeId old = f.node;
        f.node = foot, f.depth = gap.height + f.h + (at.z - lowest);
        if (const auto wrong = m.setSupport(foot, support)) return *wrong;
        if (const auto wrong = m.putFooting(f)) return *wrong;
        if (const auto wrong = m.setSupport(old, {})) return *wrong;  // depois da sapata: o apoio leva junto a que está nele
    }
    target = m;
    return {};
}

model::Footing fitFooting(const model::StructuralModel& m, model::Footing f, const Loads& loads, double buried, bool* slides, double least) {
    const auto deep = [&] { f.h = std::max(f.h, least), f.depth = buried + f.h; };
    for (int pass = 0; pass < 6; ++pass) {
        deep();
        const double before = f.h;
        if (const auto sized = sizeFooting(m, f, loads)) f = *sized;
        if (std::abs(f.h - before) < 1e-9) break;
    }
    deep();
    for (int step = 0; step <= 60; ++step) {
        const auto trial = designFooting(m, f, loads);
        if (!trial.errors.empty() || trial.failures.empty()) break;
        if (slides && !trial.slidingFailure.empty()) *slides = true;
        f.a += 0.05, f.b += 0.05;
        f.h = std::max(f.h, std::ceil(std::max(f.a - trial.ap, f.b - trial.bp) / 3 * 20 - 1e-6) / 20), deep();
    }
    return f;
}
}
