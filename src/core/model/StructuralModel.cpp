#include "core/model/StructuralModel.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace viga::model {
namespace {
bool validCoordinate(double x) { return std::isfinite(x) && std::abs(x) <= kMaxCoordinate; }

template <class Map>
int nextId(const Map& m) { return m.empty() ? 1 : m.rbegin()->first + 1; }
}

std::optional<std::string> StructuralModel::addNode(double x, bool splitElement, NodeId* created) {
    if (!validCoordinate(x)) return "Coordenada inválida.";
    for (const auto& [id, n] : nodes_)
        if (std::abs(n.x - x) <= kCoincidence) return "Já existe um nó nesta posição.";
    const auto host = elementContaining(x);
    if (host && !splitElement) return "O ponto está sobre um elemento.";
    const NodeId id = nextId(nodes_);
    nodes_[id] = {id, x};
    if (host) {
        const ElementId right = nextId(elements_);
        Element& left = elements_.at(*host);
        Element piece = left;  // as propriedades são preservadas
        piece.id = right;
        piece.start = id;
        left.end = id;
        elements_[right] = piece;
    }
    if (created) *created = id;
    return std::nullopt;
}

std::optional<std::string> StructuralModel::addElement(NodeId a, NodeId b, ElementId* created) {
    if (!nodes_.count(a) || !nodes_.count(b)) return "Nó inexistente.";
    if (a == b) return "Um elemento precisa de dois nós diferentes.";
    StructuralModel copy = *this;
    const ElementId id = nextId(elements_);
    copy.elements_[id] = {id, a, b};
    copy.orient();
    if (!copy.validate().empty()) return "O elemento se sobrepõe a outro ou passa por cima de um nó.";
    *this = std::move(copy);
    if (created) *created = id;
    return std::nullopt;
}

std::optional<std::string> StructuralModel::moveNode(NodeId id, double x) {
    if (!nodes_.count(id)) return "Nó inexistente.";
    if (!validCoordinate(x)) return "Coordenada inválida.";
    StructuralModel copy = *this;
    copy.nodes_.at(id).x = x;
    copy.orient();
    const auto problems = copy.validate();
    if (!problems.empty()) return "Movimento recusado: " + problems.front();
    *this = std::move(copy);
    return std::nullopt;
}

void StructuralModel::remove(const std::vector<NodeId>& nodes, const std::vector<ElementId>& elements) {
    for (ElementId id : elements) elements_.erase(id);
    for (NodeId id : nodes) {
        for (ElementId e : elementsOf(id)) elements_.erase(e);
        nodes_.erase(id);
    }
}

std::optional<ElementId> StructuralModel::elementContaining(double x) const {
    for (const auto& [id, e] : elements_)
        if (x > nodes_.at(e.start).x + kCoincidence && x < nodes_.at(e.end).x - kCoincidence) return id;
    return std::nullopt;
}

std::vector<ElementId> StructuralModel::elementsOf(NodeId node) const {
    std::vector<ElementId> out;
    for (const auto& [id, e] : elements_)
        if (e.start == node || e.end == node) out.push_back(id);
    return out;
}

double StructuralModel::length(ElementId id) const {
    const Element& e = elements_.at(id);
    return nodes_.at(e.end).x - nodes_.at(e.start).x;
}

bool StructuralModel::insertNode(const Node& n) { return n.id > 0 && nodes_.emplace(n.id, n).second; }

bool StructuralModel::insertElement(const Element& e) {
    if (e.id <= 0 || !nodes_.count(e.start) || !nodes_.count(e.end)) return false;
    return elements_.emplace(e.id, e).second;
}

std::vector<std::string> StructuralModel::validate() const {
    std::vector<std::string> problems;
    std::vector<double> xs;
    for (const auto& [id, n] : nodes_) {
        if (!validCoordinate(n.x)) problems.push_back("coordenada inválida no nó N" + std::to_string(id));
        if (n.y != 0 || n.z != 0) problems.push_back("o nó N" + std::to_string(id) + " está fora do eixo X");
        xs.push_back(n.x);
    }
    std::sort(xs.begin(), xs.end());
    for (std::size_t i = 1; i < xs.size(); ++i)
        if (xs[i] - xs[i - 1] <= kCoincidence) problems.push_back("dois nós na mesma posição.");
    std::set<std::pair<NodeId, NodeId>> pairs;
    for (const auto& [id, e] : elements_) {
        const std::string name = "E" + std::to_string(id);
        const double a = nodes_.at(e.start).x, b = nodes_.at(e.end).x;
        if (b - a <= kCoincidence) problems.push_back("elemento " + name + " sem comprimento.");
        if (!pairs.insert({e.start, e.end}).second) problems.push_back("elemento " + name + " duplicado.");
        for (const auto& [nid, n] : nodes_)
            if (n.x > a + kCoincidence && n.x < b - kCoincidence)
                problems.push_back("elemento " + name + " passa por cima do nó N" + std::to_string(nid) + ".");
    }
    return problems;
}

void StructuralModel::orient() {
    for (auto& [id, e] : elements_)
        if (nodes_.at(e.start).x > nodes_.at(e.end).x) std::swap(e.start, e.end);
}
}
