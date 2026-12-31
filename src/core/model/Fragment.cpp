#include "core/model/Fragment.h"
#include "core/model/Axes.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace viga::model {
namespace {
Point3 add(Point3 a, Point3 b, double k = 1) { return {a.x + b.x * k, a.y + b.y * k, a.z + b.z * k}; }
double distance(Point3 a, Point3 b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z); }
std::string number(int id) { return std::to_string(id); }
}

bool Fragment::empty() const {
    return bars.empty() && loads.empty() && supportCount() == 0 &&
           std::none_of(vertices.begin(), vertices.end(), [](const Vertex& v) { return v.create; });
}

void PasteReport::add(const PasteReport& o) {
    nodes.insert(o.nodes.begin(), o.nodes.end());
    elements.insert(o.elements.begin(), o.elements.end());
    loads.insert(o.loads.begin(), o.loads.end());
    supports += o.supports, mergedNodes += o.mergedNodes, slabs += o.slabs, stairs += o.stairs, elevators += o.elevators;
    joints += o.joints, footings += o.footings;
    skippedBars += o.skippedBars, skippedSupports += o.skippedSupports, skippedLoads += o.skippedLoads;
    for (const auto& p : o.problems)
        if (std::find(problems.begin(), problems.end(), p) == problems.end()) problems.push_back(p);
}

int Fragment::supportCount() const {
    return static_cast<int>(
        std::count_if(vertices.begin(), vertices.end(), [](const Vertex& v) { return v.support.has_value(); }));
}

Point3 Fragment::base() const {
    std::vector<Point3> points;
    for (const auto& v : vertices)
        if (v.create || v.support) points.push_back(v.at);
    if (points.empty())
        for (const auto& load : loads)
            for (const auto& part : load.parts) points.push_back(part.a), points.push_back(part.b);
    if (points.empty()) return {};
    return *std::min_element(points.begin(), points.end(), [](Point3 a, Point3 b) {
        if (std::abs(a.z - b.z) > kCoincidence) return a.z < b.z;
        if (std::abs(a.x - b.x) > kCoincidence) return a.x < b.x;
        return a.y < b.y;
    });
}

Fragment copyFragment(const StructuralModel& m, const Selection& chosen) {
    Fragment out;
    std::map<NodeId, int> index;
    const auto vertex = [&](NodeId node, bool create) {
        if (const auto it = index.find(node); it != index.end()) {
            out.vertices[it->second].create |= create;
            return it->second;
        }
        Fragment::Vertex v;
        v.at = m.point3d(node);
        v.create = create;
        index[node] = static_cast<int>(out.vertices.size());
        out.vertices.push_back(v);
        return index[node];
    };

    std::map<ElementId, int> barIndex;
    for (ElementId id : chosen.elements) {
        if (!m.elements().count(id)) continue;
        const Element& e = m.elements().at(id);
        const int a = vertex(e.start, true), b = vertex(e.end, true);
        barIndex[id] = static_cast<int>(out.bars.size());
        out.bars.push_back({a, b, e});
    }
    for (NodeId node : chosen.nodes)
        if (m.nodes().count(node)) vertex(node, true);

    std::set<NodeId> supported = chosen.supports;
    for (NodeId node : chosen.nodes) supported.insert(node);
    for (NodeId node : supported) {
        if (!m.supports().count(node)) continue;
        const int i = vertex(node, false);
        out.vertices[i].support = m.supports().at(node);
        if (m.chosenFacings().count(node)) out.vertices[i].facing = m.chosenFacings().at(node);
    }
    for (const auto& [node, i] : index)
        if (out.vertices[i].create && m.hinges().count(node)) out.vertices[i].hinge = true;

    for (const auto& [id, slab] : m.slabs()) {
        Fragment::Floor floor{{}, slab};
        bool whole = true;
        for (std::size_t c = 0; c < (slab.freeform() ? 1u : 4u); ++c) {
            const auto found = index.find(slab.corners[c]);
            whole = whole && found != index.end() && out.vertices[found->second].create;
            if (whole) floor.corners[c] = found->second;
        }
        if (whole) out.floors.push_back(floor);
    }
    const auto taken = [&](NodeId node) {
        const auto found = index.find(node);
        return found != index.end() && out.vertices[found->second].create ? found->second : -1;
    };
    for (const auto& [id, stair] : m.stairs())
        if (const int v = taken(stair.node); v >= 0) out.stairs.push_back({v, stair});
    for (const auto& [id, elevator] : m.elevators()) {
        Fragment::Shaft shaft{{}, elevator};
        bool whole = true;
        for (std::size_t c = 0; c < 4; ++c) {
            shaft.corners[c] = taken(elevator.corners[c]);
            whole = whole && shaft.corners[c] >= 0;
        }
        if (whole) out.elevators.push_back(shaft);
    }

    for (const auto& [id, load] : m.loads()) {
        const bool picked = chosen.loads.count(id) > 0;
        Fragment::CopiedLoad copy{load, {}};
        copy.spec.id = 0;
        copy.spec.node = 0;
        copy.spec.segments.clear();
        if (load.node) {
            const bool travels = picked || (index.count(load.node) && out.vertices[index.at(load.node)].create);
            if (!travels) continue;
            const Point3 at = m.point3d(load.node);
            copy.parts.push_back({at, at, load.value, load.value});
        } else {
            double total = 0, at = 0;
            for (const auto& s : load.segments) total += s.b - s.a;
            for (const auto& s : load.segments) {
                const double share0 = total > 0 ? at / total : 0;
                at += s.b - s.a;
                const double share1 = total > 0 ? at / total : 0;
                if (!picked && !barIndex.count(s.element)) continue;
                const double first = load.value + (load.endValue() - load.value) * share0;
                const double last = load.value + (load.endValue() - load.value) * share1;
                const Point3 a = m.pointOn3d(s.element, s.a), b = m.pointOn3d(s.element, s.b);
                // Trechos vizinhos voltam a ser uma carga só.
                if (load.type == LoadType::Distributed && !copy.parts.empty() &&
                    distance(copy.parts.back().b, a) <= kCoincidence) {
                    auto& previous = copy.parts.back();
                    const double whole = distance(previous.a, b);
                    if (std::abs(distance(previous.a, previous.b) + distance(a, b) - whole) <= 10 * kCoincidence) {
                        previous.b = b;
                        previous.last = last;
                        continue;
                    }
                }
                const Element& host = m.elements().at(s.element);
                copy.parts.push_back({a, b, first, last, barIndex.count(s.element) ? barIndex.at(s.element) : -1,
                                      axesOf(m.point3d(host.start), m.point3d(host.end), host.roll).y});
            }
            if (copy.parts.empty()) continue;
        }
        out.loads.push_back(std::move(copy));
    }

    for (const auto& [id, detail] : m.details()) {
        concrete::BeamDetail copy = detail;
        copy.id = 0;
        copy.elements.clear();
        for (ElementId element : detail.elements)
            if (barIndex.count(element)) copy.elements.push_back(barIndex.at(element));
        if (copy.elements.size() == detail.elements.size()) out.details.push_back(std::move(copy));
    }
    // A ligação foi pensada para as barras que chegam ali: só vai se todas elas foram.
    for (const auto& [id, joint] : m.joints()) {
        const int v = taken(joint.node);
        const auto at = m.elementsOf(joint.node);
        if (v < 0 || !std::all_of(at.begin(), at.end(), [&](ElementId e) { return barIndex.count(e) > 0; })) continue;
        Fragment::Link link{v, joint.bar ? barIndex.at(joint.bar) : -1, joint};
        link.properties.id = 0, link.properties.node = 0, link.properties.bar = 0;
        out.joints.push_back(link);
    }
    for (const auto& [id, footing] : m.footings()) {
        const auto found = index.find(footing.node);
        if (found == index.end() || !out.vertices[found->second].support) continue;
        if (footing.kind != FootingKind::Isolated && footing.kind != FootingKind::PileCap) continue;
        out.footings.push_back({found->second, footing});
    }
    return out;
}

PasteReport paste(StructuralModel& m, const Fragment& f, Point3 offset, int copies, const PasteOptions& options) {
    PasteReport report;
    const auto problem = [&report](const std::string& text) {
        if (std::find(report.problems.begin(), report.problems.end(), text) == report.problems.end())
            report.problems.push_back(text);
    };
    for (int copy = 1; copy <= copies; ++copy) {
        // Quem já existia antes desta cópia.
        std::set<NodeId> before;
        for (const auto& [id, n] : m.nodes()) before.insert(id);
        std::set<NodeId> occupied;
        for (const auto& [id, e] : m.elements()) occupied.insert(e.start), occupied.insert(e.end);

        std::vector<NodeId> node(f.vertices.size(), 0);
        for (std::size_t i = 0; i < f.vertices.size(); ++i) {
            const auto& v = f.vertices[i];
            const Point3 at = add(v.at, offset, copy);
            if (const auto found = m.nodeAtPoint(at)) {
                node[i] = *found;
                if (v.create && before.count(*found)) ++report.mergedNodes;
            } else if (v.create || (v.support && m.element3d(at))) {
                NodeId created = 0;
                if (const auto error = m.addNode3d(at, true, &created)) {
                    problem("Nó não colado: " + *error);
                    continue;
                }
                node[i] = created;
                report.nodes.insert(created);
            }
        }

        std::vector<ElementId> element(f.bars.size(), 0);
        std::set<int> held;  // vértices que receberam o apoio agora
        for (std::size_t i = 0; i < f.bars.size(); ++i) {
            const auto& bar = f.bars[i];
            const NodeId a = node[bar.a], b = node[bar.b];
            if (!a || !b) {
                ++report.skippedBars;
                continue;
            }
            const auto at = m.elementsOf(a);
            const bool exists = std::any_of(at.begin(), at.end(), [&](ElementId id) {
                const Element& e = m.elements().at(id);
                return (e.start == a && e.end == b) || (e.start == b && e.end == a);
            });
            if (exists) {
                ++report.skippedBars;
                continue;
            }
            ElementId id = 0;
            if (const auto error = m.addElement(a, b, &id)) {
                ++report.skippedBars;
                problem("Barra não colada (passaria por cima de um nó ou de outra barra).");
                continue;
            }
            element[i] = id;
            report.elements.insert(id);
            const Element& p = bar.properties;
            const std::optional<int> material = m.materials().count(p.material) ? std::optional(p.material)
                                                                                : std::nullopt;
            const std::optional<int> section = m.sections().count(p.section) ? std::optional(p.section)
                                                                             : std::nullopt;
            m.assign({id}, material, section);
            // A translação mantém a orientação: início continua sendo início.
            m.setReleases(id, p.releaseStart, p.releaseEnd);
            if (p.springStart > 0) m.setSpring(id, true, p.springStart);
            if (p.springEnd > 0) m.setSpring(id, false, p.springEnd);
            m.setRoll(id, p.roll);
            m.setSteelRules(id, p.steel);
            for (int group : groupsOf(p))
                if (m.groups().count(group)) m.joinGroup({id}, group);
        }

        for (std::size_t i = 0; i < f.vertices.size(); ++i) {
            const auto& v = f.vertices[i];
            if (v.hinge && node[i] && report.nodes.count(node[i])) m.setHinge(node[i], true);
            if (!v.support || !options.supports) continue;
            if (!node[i]) {
                ++report.skippedSupports;
                problem("Apoio não colado: não há nó nem barra na posição de destino.");
                continue;
            }
            // Ao duplicar um andar, o apoio da base do pilar cairia sobre a
            // estrutura que já existe: ali ele não é criado.
            if (!f.bars.empty() && occupied.count(node[i])) {
                ++report.skippedSupports;
                problem("Apoio não colado onde o nó de destino já fazia parte da estrutura.");
                continue;
            }
            if (const auto error = m.setSupport(node[i], *v.support)) {
                ++report.skippedSupports;
                problem("Apoio não colado: " + *error);
                continue;
            }
            if (v.facing && !m.chosenFacings().count(node[i])) m.insertFacing(node[i], *v.facing);
            ++report.supports;
            held.insert(static_cast<int>(i));
        }

        if (options.loads) {
            for (const auto& load : f.loads) {
                for (const auto& part : load.parts) {
                    const Point3 a = add(part.a, offset, copy), b = add(part.b, offset, copy);
                    // Sobre barras que não foram coladas (já existiam), a carga não se repete.
                    if (!f.bars.empty()) {
                        const Point3 middle{(a.x + b.x) / 2, (a.y + b.y) / 2, (a.z + b.z) / 2};
                        bool onNew = false;
                        if (const auto at = m.nodeAtPoint(middle)) {
                            for (ElementId id : m.elementsOf(*at)) onNew |= report.elements.count(id) > 0;
                            onNew |= report.nodes.count(*at) > 0;
                        } else if (const auto host = m.element3d(middle)) {
                            onNew = report.elements.count(*host) > 0;
                        }
                        if (!onNew) {
                            ++report.skippedLoads;
                            continue;
                        }
                    }
                    Load spec = load.spec;
                    spec.value = part.first;
                    if (spec.type == LoadType::Distributed) spec.valueEnd = part.last;
                    int id = 0;
                    if (const auto error = m.addLoad3d(spec, a, b, &id)) {
                        ++report.skippedLoads;
                        problem("Carga não colada: " + *error);
                    } else {
                        report.loads.insert(id);
                    }
                }
            }
        }

        // As cargas das lajes (revestimento e sobrecarga) vão junto com elas.
        for (const auto& floor : f.floors) {
            Slab slab = floor.properties;
            slab.id = 0;
            for (int group : groupsOf(slab))
                if (!m.groups().count(group)) leave(slab, group);
            bool whole = m.materials().count(slab.material) > 0;
            for (std::size_t c = 0; c < (slab.freeform() ? 1u : 4u); ++c) {
                slab.corners[c] = node[floor.corners[c]];
                whole = whole && slab.corners[c];
            }
            if (!whole) continue;
            const std::set<NodeId> corners(slab.corners.begin(), slab.corners.end());
            const bool exists = std::any_of(m.slabs().begin(), m.slabs().end(), [&](const auto& other) {
                return other.second.outline == slab.outline && std::set<NodeId>(other.second.corners.begin(), other.second.corners.end()) == corners;
            });
            if (exists) continue;
            if (const auto error = m.putSlab(slab)) problem("Laje não colada: " + *error);
            else ++report.slabs;
        }

        for (const auto& flight : f.stairs) {
            Stair stair = flight.properties;
            stair.id = 0, stair.node = node[flight.vertex];
            for (int group : groupsOf(stair))
                if (!m.groups().count(group)) leave(stair, group);
            if (!stair.node || !m.materials().count(stair.material)) continue;
            const bool exists = std::any_of(m.stairs().begin(), m.stairs().end(), [&](const auto& other) {
                Stair same = other.second;
                same.id = 0, copyGroups(same, stair);
                return same == stair;
            });
            if (exists) continue;
            if (const auto error = m.putStair(stair)) problem("Escada não colada: " + *error);
            else ++report.stairs;
        }
        for (const auto& shaft : f.elevators) {
            Elevator elevator = shaft.properties;
            elevator.id = 0;
            for (int group : groupsOf(elevator))
                if (!m.groups().count(group)) leave(elevator, group);
            bool whole = true;
            for (std::size_t c = 0; c < 4; ++c) elevator.corners[c] = node[shaft.corners[c]], whole = whole && elevator.corners[c];
            if (!whole) continue;
            const std::set<NodeId> corners(elevator.corners.begin(), elevator.corners.end());
            const bool exists = std::any_of(m.elevators().begin(), m.elevators().end(), [&](const auto& other) {
                return std::set<NodeId>(other.second.corners.begin(), other.second.corners.end()) == corners;
            });
            if (exists) continue;
            if (const auto error = m.putElevator(elevator)) problem("Elevador não colado: " + *error);
            else ++report.elevators;
        }

        for (const auto& detail : f.details) {
            concrete::BeamDetail made = detail;
            made.elements.clear();
            for (int i : detail.elements)
                if (element[i]) made.elements.push_back(element[i]);
            if (made.elements.size() == detail.elements.size()) m.setDetail(made);
        }
        // Num nó que já recebia outras barras, a ligação copiada não seria mais a mesma.
        for (const auto& link : f.joints) {
            Joint joint = link.properties;
            joint.id = 0, joint.node = node[link.vertex];
            if (!joint.node || occupied.count(joint.node) || (link.bar >= 0 && !element[link.bar])) continue;
            joint.bar = link.bar >= 0 ? element[link.bar] : 0;
            if (!m.putJoint(joint)) ++report.joints;
        }
        for (const auto& base : f.footings) {
            Footing footing = base.properties;
            footing.id = 0, footing.node = node[base.vertex];
            if (!held.count(base.vertex) || m.footingUnder(footing.node) || !m.materials().count(footing.material)) continue;
            for (int group : groupsOf(footing))
                if (!m.groups().count(group)) leave(footing, group);
            if (!m.putFooting(footing)) ++report.footings;
        }
    }
    return report;
}

}
