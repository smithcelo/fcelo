// Apoios, rótulas e cargas do modelo estrutural.
#include "core/model/StructuralModel.h"

#include <algorithm>
#include <cmath>

namespace viga::model {
namespace {
std::string name(NodeId id) { return "N" + std::to_string(id); }
}

bool StructuralModel::momentAt(NodeId node) const {
    for (const auto& [id, load] : loads_)
        if (load.type == LoadType::PointMoment && load.node == node) return true;
    return false;
}

std::optional<std::string> StructuralModel::setSupport(NodeId node, Support s) {
    if (!nodes_.count(node)) return "Nó inexistente.";
    if (s.rz && hinges_.count(node))
        return "O nó " + name(node) + " tem rótula interna: engaste e apoio guiado não são permitidos nele.";
    if (s == Support{}) supports_.erase(node);
    else supports_[node] = s;
    return std::nullopt;
}

std::optional<std::string> StructuralModel::setHinge(NodeId node, bool hinge) {
    if (!nodes_.count(node)) return "Nó inexistente.";
    if (!hinge) {
        hinges_.erase(node);
        return std::nullopt;
    }
    if (elementsOf(node).size() != 2) return "A rótula interna precisa de um nó entre dois elementos.";
    if (supports_.count(node) && supports_.at(node).rz)
        return "O nó " + name(node) + " tem apoio que impede o giro; remova-o antes de criar a rótula.";
    if (momentAt(node)) return "Há um momento aplicado em " + name(node) + "; não se sabe de que lado da rótula ele atua.";
    hinges_.insert(node);
    return std::nullopt;
}

std::optional<std::string> StructuralModel::place(Load& load, double x1, double x2) const {
    load.node = 0;
    load.segments.clear();
    if (!std::isfinite(x1) || !std::isfinite(x2)) return "Coordenada inválida.";
    if (load.type != LoadType::Distributed) {
        for (const auto& [id, n] : nodes_)
            if (std::abs(n.x - x1) <= kCoincidence && !elementsOf(id).empty()) load.node = id;
        if (load.node) {
            if (load.type == LoadType::PointMoment && hinges_.count(load.node))
                return "Momento sobre uma rótula não é permitido; aplique-o ao lado dela.";
            return std::nullopt;
        }
        const auto host = elementContaining(x1);
        if (!host) return "Não há viga nesta posição.";
        const double a = x1 - nodes_.at(elements_.at(*host).start).x;
        load.segments.push_back({*host, a, a});
        return std::nullopt;
    }
    if (x1 > x2) std::swap(x1, x2);
    if (x2 - x1 <= kCoincidence) return "A carga distribuída precisa de um comprimento.";
    double covered = 0;
    for (const auto& [id, e] : elements_) {
        const double start = nodes_.at(e.start).x;
        const double lo = std::max(x1, start), hi = std::min(x2, nodes_.at(e.end).x);
        if (hi - lo <= kCoincidence) continue;
        load.segments.push_back({id, lo - start, hi - start});
        covered += hi - lo;
    }
    if (std::abs(covered - (x2 - x1)) > 10 * kCoincidence) return "A carga precisa estar inteiramente sobre a viga.";
    std::sort(load.segments.begin(), load.segments.end(), [this](const Segment& l, const Segment& r) {
        return nodes_.at(elements_.at(l.element).start).x < nodes_.at(elements_.at(r.element).start).x;
    });
    return std::nullopt;
}

std::optional<std::string> StructuralModel::addLoad(LoadType type, double x1, double x2, double value, int* created) {
    if (!std::isfinite(value) || value == 0) return "A carga deve ser diferente de zero.";
    Load load{loads_.empty() ? 1 : loads_.rbegin()->first + 1, type, value, 0, {}};
    if (const auto error = place(load, x1, x2)) return error;
    loads_[load.id] = load;
    if (created) *created = load.id;
    return std::nullopt;
}

std::optional<std::string> StructuralModel::moveLoad(int id, double x1, double x2) {
    if (!loads_.count(id)) return "Carga inexistente.";
    Load load = loads_.at(id);
    if (const auto error = place(load, x1, x2)) return error;
    loads_[id] = load;
    return std::nullopt;
}

std::optional<std::string> StructuralModel::setLoadValue(int id, double value) {
    if (!loads_.count(id)) return "Carga inexistente.";
    if (!std::isfinite(value) || value == 0) return "A carga deve ser diferente de zero.";
    loads_.at(id).value = value;
    return std::nullopt;
}

std::pair<double, double> StructuralModel::loadSpan(int id) const {
    const Load& load = loads_.at(id);
    if (load.node) return {nodes_.at(load.node).x, nodes_.at(load.node).x};
    double lo = 0, hi = 0;
    bool first = true;
    for (const auto& s : load.segments) {
        const double start = nodes_.at(elements_.at(s.element).start).x;
        lo = first ? start + s.a : std::min(lo, start + s.a);
        hi = first ? start + s.b : std::max(hi, start + s.b);
        first = false;
    }
    return {lo, hi};
}

bool StructuralModel::loadInside(int id) const {
    for (const auto& s : loads_.at(id).segments)
        if (s.a < -kCoincidence || s.b > length(s.element) + kCoincidence) return false;
    return true;
}

std::vector<std::string> StructuralModel::diagnose() const {
    std::vector<std::string> out;
    for (NodeId node : hinges_) {
        if (elementsOf(node).size() != 2) out.push_back("A rótula em " + name(node) + " não está entre dois elementos.");
        if (momentAt(node)) out.push_back("Há um momento sobre a rótula em " + name(node) + ".");
    }
    for (const auto& [id, load] : loads_) {
        if (!loadInside(id)) out.push_back("A carga C" + std::to_string(id) + " ficou fora do elemento.");
        if (load.node && elementsOf(load.node).empty())
            out.push_back("A carga C" + std::to_string(id) + " está em um nó sem elemento.");
    }
    return out;
}

void StructuralModel::splitLoads(ElementId left, ElementId right, NodeId node, double at) {
    for (auto& [id, load] : loads_) {
        std::vector<Segment> result;
        for (const Segment& s : load.segments) {
            if (s.element != left) {
                result.push_back(s);
            } else if (load.type != LoadType::Distributed && std::abs(s.a - at) <= kCoincidence) {
                load.node = node;  // a carga estava exatamente no ponto dividido
            } else if (s.a >= at - kCoincidence) {
                result.push_back({right, s.a - at, s.b - at});
            } else if (s.b > at + kCoincidence) {
                result.push_back({left, s.a, at});
                result.push_back({right, 0, s.b - at});
            } else {
                result.push_back(s);
            }
        }
        load.segments = std::move(result);
    }
}

void StructuralModel::remove(const std::vector<NodeId>& nodes, const std::vector<ElementId>& elements,
                             const std::vector<int>& loads) {
    for (int id : loads) loads_.erase(id);
    std::set<ElementId> gone(elements.begin(), elements.end());
    for (NodeId id : nodes)
        for (ElementId e : elementsOf(id)) gone.insert(e);
    for (ElementId id : gone) elements_.erase(id);
    for (NodeId id : nodes) {
        nodes_.erase(id);
        supports_.erase(id);
        hinges_.erase(id);
    }
    for (auto it = loads_.begin(); it != loads_.end();) {
        Load& load = it->second;
        std::erase_if(load.segments, [&](const Segment& s) { return gone.count(s.element) > 0; });
        const bool orphan = load.node ? !nodes_.count(load.node) : load.segments.empty();
        it = orphan ? loads_.erase(it) : std::next(it);
    }
}

bool StructuralModel::insertSupport(NodeId node, const Support& s) {
    return nodes_.count(node) && supports_.emplace(node, s).second;
}
bool StructuralModel::insertHinge(NodeId node) { return nodes_.count(node) && hinges_.insert(node).second; }
bool StructuralModel::insertLoad(const Load& l) { return l.id > 0 && loads_.emplace(l.id, l).second; }
}
