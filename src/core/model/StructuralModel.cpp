#include "core/model/StructuralModel.h"

#include "core/sections/Shapes.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace viga::model {
namespace {
bool validCoordinate(double x) { return std::isfinite(x) && std::abs(x) <= kMaxCoordinate; }

template <class Map>
int nextId(const Map& m) { return m.empty() ? 1 : m.rbegin()->first + 1; }

bool positive(double v) { return std::isfinite(v) && v > 0; }

// Regras comuns de material e seção: nome preenchido e único.
template <class Map, class Item>
std::optional<std::string> put(Map& map, Item item, int* created) {
    if (item.name.find_first_not_of(" \t") == std::string::npos) return "Informe um nome.";
    for (const auto& [id, other] : map)
        if (id != item.id && other.name == item.name) return "Já existe um item com este nome.";
    if (item.id == 0) item.id = nextId(map);
    else if (!map.count(item.id)) return "Item inexistente.";
    if (created) *created = item.id;
    map[item.id] = item;
    return std::nullopt;
}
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
        const double at = x - nodes_.at(left.start).x;
        Element piece = left;  // as propriedades são preservadas
        piece.id = right;
        piece.start = id;
        left.end = id;
        elements_[right] = piece;
        splitLoads(*host, right, id, at);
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

std::optional<std::string> StructuralModel::putMaterial(Material m, int* created) {
    if (!positive(m.e)) return "O módulo de elasticidade deve ser maior que zero.";
    return put(materials_, std::move(m), created);
}

std::optional<std::string> StructuralModel::putSection(Section s, int* created) {
    if (s.shape != "custom") {
        std::string error;
        const auto p = sections::compute(s.shape, s.dimensions, &error);
        if (!p) return error;
        s.area = p->area;
        s.inertia = p->inertia;
    } else {
        s.dimensions.clear();
    }
    if (!positive(s.area)) return "A área deve ser maior que zero.";
    if (!positive(s.inertia)) return "O momento de inércia deve ser maior que zero.";
    return put(sections_, std::move(s), created);
}

int StructuralModel::materialUse(int id) const {
    int n = 0;
    for (const auto& [key, e] : elements_) n += e.material == id;
    return n;
}

int StructuralModel::sectionUse(int id) const {
    int n = 0;
    for (const auto& [key, e] : elements_) n += e.section == id;
    return n;
}

std::optional<std::string> StructuralModel::removeMaterial(int id) {
    if (const int n = materialUse(id)) return "Material em uso por " + std::to_string(n) + " elemento(s).";
    materials_.erase(id);
    return std::nullopt;
}

std::optional<std::string> StructuralModel::removeSection(int id) {
    if (const int n = sectionUse(id)) return "Seção em uso por " + std::to_string(n) + " elemento(s).";
    sections_.erase(id);
    return std::nullopt;
}

std::optional<std::string> StructuralModel::assign(const std::vector<ElementId>& ids,
                                                   std::optional<int> material, std::optional<int> section) {
    if (material && !materials_.count(*material)) return "Material inexistente.";
    if (section && !sections_.count(*section)) return "Seção inexistente.";
    for (ElementId id : ids)
        if (!elements_.count(id)) return "Elemento inexistente.";
    for (ElementId id : ids) {
        if (material) elements_.at(id).material = *material;
        if (section) elements_.at(id).section = *section;
    }
    return std::nullopt;
}

void StructuralModel::addExampleLibrary() {
    // Valores ilustrativos; o usuário deve conferir os do seu projeto.
    putMaterial({0, "Aço (exemplo)", 200e9, "GPa"});
    putMaterial({0, "Concreto (exemplo)", 25e9, "GPa"});
    putMaterial({0, "Madeira (exemplo)", 12e9, "GPa"});
    putSection({0, "Retangular 20x40 cm (exemplo)", 0, 0, "cm2", "cm4", "rectangle", {0.2, 0.4}, "cm"});
}

bool StructuralModel::insertMaterial(const Material& m) { return m.id > 0 && materials_.emplace(m.id, m).second; }
bool StructuralModel::insertSection(const Section& s) { return s.id > 0 && sections_.emplace(s.id, s).second; }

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
    for (const auto& [id, m] : materials_)
        if (!positive(m.e)) problems.push_back("material \"" + m.name + "\" com E inválido.");
    for (const auto& [id, s] : sections_)
        if (!positive(s.area) || !positive(s.inertia))
            problems.push_back("seção \"" + s.name + "\" com A ou I inválido.");
    // A e I gravados precisam concordar com as medidas.
    for (const auto& [id, s] : sections_) {
        if (s.shape == "custom") continue;
        const auto p = sections::compute(s.shape, s.dimensions);
        if (!p || std::abs(p->area - s.area) > 1e-9 * p->area ||
            std::abs(p->inertia - s.inertia) > 1e-9 * p->inertia)
            problems.push_back("seção \"" + s.name + "\" não confere com suas medidas.");
    }
    for (const auto& [id, e] : elements_)
        if ((e.material && !materials_.count(e.material)) || (e.section && !sections_.count(e.section)))
            problems.push_back("elemento E" + std::to_string(id) + " aponta material ou seção inexistente.");
    for (const auto& [node, s] : supports_)
        if (!nodes_.count(node)) problems.push_back("apoio em nó inexistente.");
    for (NodeId node : hinges_)
        if (!nodes_.count(node)) problems.push_back("rótula em nó inexistente.");
    for (const auto& [id, load] : loads_) {
        bool ok = std::isfinite(load.value) && load.value != 0 &&
                  (load.node ? nodes_.count(load.node) && load.segments.empty() : !load.segments.empty());
        for (const auto& seg : load.segments)
            ok = ok && elements_.count(seg.element) && std::isfinite(seg.a) && std::isfinite(seg.b) && seg.b >= seg.a;
        if (!ok) problems.push_back("carga C" + std::to_string(id) + " inválida.");
    }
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
        if (nodes_.at(e.start).x > nodes_.at(e.end).x) {
            std::swap(e.start, e.end);
            // As distâncias passam a ser medidas do outro nó; a carga não sai do lugar relativo.
            const double length = this->length(id);
            for (auto& [key, load] : loads_)
                for (auto& s : load.segments)
                    if (s.element == id) s = {id, length - s.b, length - s.a};
        }
}
}
