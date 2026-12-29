#include "core/building/Length.h"

#include "core/materials/Material.h"
#include "core/slabs/Slabs.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace viga::building {

LongFloor longestFloor(const model::StructuralModel& m) {
    std::map<model::NodeId, model::NodeId> up;
    for (const auto& [id, n] : m.nodes()) up[id] = id;
    const auto root = [&](model::NodeId n) {
        while (up.at(n) != n) n = up.at(n) = up.at(up.at(n));
        return n;
    };
    for (const auto& [id, e] : m.elements()) {
        const auto material = m.materials().find(e.material);
        if (m.level(id) && material != m.materials().end() && model::looksConcrete(material->second)) up.at(root(e.start)) = root(e.end);
    }
    for (const auto& floor : slabs::diaphragms(m))
        for (const auto node : floor) up.at(root(node)) = root(floor.front());
    struct Box { double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300, z = 0; };
    std::map<model::NodeId, Box> boxes;
    for (const auto& [id, parent] : up) {
        const auto p = m.point3d(id);
        auto& box = boxes[root(id)];
        box = {std::min(box.x0, p.x), std::max(box.x1, p.x), std::min(box.y0, p.y), std::max(box.y1, p.y), p.z};
    }
    LongFloor out;
    for (const auto& [id, box] : boxes)
        for (int axis = 0; axis < 2; ++axis)
            if (const double length = axis ? box.y1 - box.y0 : box.x1 - box.x0; length > out.length + 1e-9) out = {length, axis, box.z};
    return out;
}
}
