#include "core/model/StructuralModel.h"

#include "core/sections/Shapes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <set>

namespace viga::model {
namespace {
bool validCoordinate(double x) { return std::isfinite(x) && std::abs(x) <= kMaxCoordinate; }

template <class Map>
int nextId(const Map& m) { return m.empty() ? 1 : m.rbegin()->first + 1; }

bool positive(double v) { return std::isfinite(v) && v > 0; }

Point3 minus(Point3 a, Point3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
// Sem a terceira componente o resultado é exatamente o das estruturas planas.
double norm(Point3 v) { return v.y == 0 ? std::hypot(v.x, v.z) : std::hypot(v.x, v.y, v.z); }

// Posição de p em relação ao segmento a-b: distância ao longo e afastamento da reta.
std::pair<double, double> alongAndOff(Point3 p, Point3 a, Point3 b) {
    const Point3 d = minus(b, a), r = minus(p, a);
    const double L = norm(d);
    if (!(L > 0)) return {0, norm(r)};
    const Point3 t{d.x / L, d.y / L, d.z / L};
    const double s = r.x * t.x + r.y * t.y + r.z * t.z;
    return {s, norm({r.x - t.x * s, r.y - t.y * s, r.z - t.z * s})};
}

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

std::optional<std::string> StructuralModel::addNodeAt(double x, double y, bool splitElement, NodeId* created) {
    return addNode3d({x, 0, y}, splitElement, created);
}

std::optional<std::string> StructuralModel::addNode3d(Point3 p, bool splitElement, NodeId* created) {
    if (!validCoordinate(p.x) || !validCoordinate(p.y) || !validCoordinate(p.z)) return "Coordenada inválida.";
    if (nodeAtPoint(p)) return "Já existe um nó nesta posição.";
    const auto host = element3d(p);
    if (host && !splitElement) return "O ponto está sobre um elemento.";
    const NodeId id = nextId(nodes_);
    nodes_[id] = {id, p.x, p.z, p.y};
    if (host) {
        const ElementId right = nextId(elements_);
        Element& left = elements_.at(*host);
        const double at = norm(minus(p, point3d(left.start)));
        Element piece = left;  // as propriedades são preservadas
        piece.id = right;
        piece.start = id;
        left.end = id;
        left.releaseEnd = 0;  // liberações e molas ficam nas extremidades originais
        piece.releaseStart = 0;
        left.springEnd = 0;
        piece.springStart = 0;
        elements_[right] = piece;
        splitLoads(*host, right, id, at);
        // A barra nova continua fazendo parte da viga detalhada.
        for (auto& [detailId, detail] : details_)
            if (std::count(detail.elements.begin(), detail.elements.end(), *host)) detail.elements.push_back(right);
    }
    if (created) *created = id;
    return std::nullopt;
}

std::string StructuralModel::groupName(int id) const {
    const auto found = groups_.find(id);
    return found == groups_.end() ? "Padrão" : found->second;
}

std::optional<std::string> StructuralModel::putGroup(int id, const std::string& name, int* created) {
    if (name.find_first_not_of(" \t") == std::string::npos) return "Dê um nome ao grupo.";
    if (id && !groups_.count(id)) return "Grupo inexistente.";
    if (name == "Padrão") return "O nome Padrão é o do grupo inicial.";
    for (const auto& [other, text] : groups_)
        if (other != id && text == name) return "Já existe um grupo com este nome.";
    const int target = id ? id : groups_.empty() ? 1 : groups_.rbegin()->first + 1;
    groups_[target] = name;
    if (created) *created = target;
    return std::nullopt;
}

void StructuralModel::removeGroup(int id) {
    if (!groups_.erase(id)) return;
    for (auto& [element, e] : elements_)
        if (e.group == id) e.group = 0;
}

std::optional<std::string> StructuralModel::setGroup(const std::vector<ElementId>& elements, int group) {
    if (group && !groups_.count(group)) return "Grupo inexistente.";
    for (ElementId id : elements)
        if (!elements_.count(id)) return "Barra inexistente.";
    for (ElementId id : elements) elements_.at(id).group = group;
    return std::nullopt;
}

bool StructuralModel::insertGroup(int id, const std::string& name) {
    return id > 0 && !name.empty() && groups_.emplace(id, name).second;
}

bool StructuralModel::sameExceptGroups(const StructuralModel& other) const {
    const auto plain = [](StructuralModel m) {
        m.groups_.clear();
        for (auto& [id, e] : m.elements_) e.group = 0;
        return m;
    };
    return plain(*this) == plain(other);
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

std::optional<std::string> StructuralModel::moveNodeTo(NodeId id, double x, double y) {
    if (!nodes_.count(id)) return "Nó inexistente.";
    return moveNode3d(id, {x, nodes_.at(id).depth, y});
}

std::optional<std::string> StructuralModel::moveNode3d(NodeId id, Point3 p) {
    if (!nodes_.count(id)) return "Nó inexistente.";
    if (!validCoordinate(p.x) || !validCoordinate(p.y) || !validCoordinate(p.z)) return "Coordenada inválida.";
    StructuralModel copy = *this;
    copy.nodes_.at(id) = {id, p.x, p.z, p.y};
    copy.orient();
    const auto problems = copy.validate();
    if (!problems.empty()) return "Movimento recusado: " + problems.front();
    *this = std::move(copy);
    return std::nullopt;
}

std::optional<std::string> StructuralModel::setReleases(ElementId id, unsigned start, unsigned end) {
    if (!elements_.count(id)) return "Elemento inexistente.";
    if (start > 7 || end > 7) return "Liberação inválida.";
    if (start & end & (kReleaseAxial | kReleaseShear))
        return "Liberar o mesmo esforço (normal ou cortante) nas duas pontas deixa a barra solta.";
    Element& e = elements_.at(id);
    e.releaseStart = start;
    e.releaseEnd = end;
    if (start & kReleaseMoment) e.springStart = 0;
    if (end & kReleaseMoment) e.springEnd = 0;
    return std::nullopt;
}

std::optional<std::string> StructuralModel::setSpring(ElementId id, bool atStart, double stiffness) {
    if (!elements_.count(id)) return "Elemento inexistente.";
    if (!std::isfinite(stiffness) || stiffness < 0) return "A rigidez da ligação não pode ser negativa.";
    Element& e = elements_.at(id);
    (atStart ? e.springStart : e.springEnd) = stiffness;
    if (stiffness > 0) (atStart ? e.releaseStart : e.releaseEnd) &= ~kReleaseMoment;
    return std::nullopt;
}

std::optional<ElementId> StructuralModel::elementContaining(double x, double y) const {
    return element3d({x, 0, y});
}

std::optional<ElementId> StructuralModel::element3d(Point3 p) const {
    for (const auto& [id, e] : elements_) {
        const auto [s, off] = alongAndOff(p, point3d(e.start), point3d(e.end));
        if (off <= kCoincidence && s > kCoincidence && s < length(id) - kCoincidence) return id;
    }
    return std::nullopt;
}

std::optional<NodeId> StructuralModel::nodeAtPoint(Point3 p) const {
    for (const auto& [id, n] : nodes_)
        if (norm(minus(point3d(id), p)) <= kCoincidence) return id;
    return std::nullopt;
}

Point3 StructuralModel::pointOn3d(ElementId id, double s) const {
    const Element& e = elements_.at(id);
    const Point3 a = point3d(e.start), d = minus(point3d(e.end), a);
    const double L = norm(d);
    const double share = L > 0 ? s / L : 0;
    return {a.x + d.x * share, a.y + d.y * share, a.z + d.z * share};
}

bool StructuralModel::vertical(ElementId id) const {
    const Element& e = elements_.at(id);
    const Node &a = nodes_.at(e.start), &b = nodes_.at(e.end);
    return std::abs(a.x - b.x) <= kCoincidence && std::abs(a.depth - b.depth) <= kCoincidence;
}

std::string StructuralModel::elementName(ElementId id) const {
    if (!elements_.count(id)) return "E" + std::to_string(id);
    const auto kind = [this](ElementId e) {
        const Element& x = elements_.at(e);
        if (!nodes_.count(x.start) || !nodes_.count(x.end)) return 'E';
        return vertical(e) ? 'P' : level(e) ? 'V' : 'E';
    };
    const char own = kind(id);
    int number = 0;
    for (const auto& [other, e] : elements_) {
        if (other > id) break;
        number += kind(other) == own;
    }
    return own + std::to_string(number);
}

std::string StructuralModel::elementNames(const std::vector<ElementId>& ids) const {
    std::string out;
    for (ElementId id : ids) out += (out.empty() ? "" : ", ") + elementName(id);
    return out;
}

bool StructuralModel::level(ElementId id) const {
    const Element& e = elements_.at(id);
    return std::abs(nodes_.at(e.start).y - nodes_.at(e.end).y) <= kCoincidence;
}

bool StructuralModel::planar() const {
    for (const auto& [id, n] : nodes_)
        if (std::abs(n.depth) > kCoincidence) return false;
    return true;
}

bool StructuralModel::spatial() const {
    if (!planar()) return true;
    for (const auto& [id, load] : loads_)
        if (load.outOfPlane()) return true;
    return false;
}

std::optional<std::string> StructuralModel::setRoll(ElementId id, double radians) {
    if (!elements_.count(id)) return "Elemento inexistente.";
    if (!std::isfinite(radians)) return "Ângulo inválido.";
    elements_.at(id).roll = radians;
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
    return norm(minus(point3d(e.end), point3d(e.start)));
}

Point StructuralModel::direction(ElementId id) const {
    const Element& e = elements_.at(id);
    const Point a = position(e.start), b = position(e.end);
    const double L = length(id);
    return L > 0 ? Point{(b.x - a.x) / L, (b.y - a.y) / L} : Point{1, 0};
}

Point StructuralModel::pointOn(ElementId id, double s) const {
    const Point a = position(elements_.at(id).start), t = direction(id);
    return {a.x + t.x * s, a.y + t.y * s};
}

bool StructuralModel::horizontal() const {
    for (const auto& [id, n] : nodes_)
        if (std::abs(n.y - nodes_.begin()->second.y) > kCoincidence) return false;
    return true;
}

bool StructuralModel::insertNode(const Node& n) { return n.id > 0 && nodes_.emplace(n.id, n).second; }

bool StructuralModel::insertElement(const Element& e) {
    if (e.id <= 0 || !nodes_.count(e.start) || !nodes_.count(e.end)) return false;
    return elements_.emplace(e.id, e).second;
}

std::optional<std::string> StructuralModel::putMaterial(Material m, int* created) {
    if (!positive(m.e)) return "O módulo de elasticidade deve ser maior que zero.";
    for (double strength : {m.strengthTension, m.strengthCompression})
        if (!(strength >= 0) || !std::isfinite(strength)) return "A resistência não pode ser negativa.";
    if (!(m.unitWeight >= 0) || !std::isfinite(m.unitWeight)) return "O peso específico não pode ser negativo.";
    if (!(m.poisson >= 0) || !(m.poisson < 0.5)) return "O coeficiente de Poisson deve estar entre 0 e 0,5.";
    return put(materials_, std::move(m), created);
}

std::optional<std::string> StructuralModel::putSection(Section s, int* created) {
    if (s.shape != "custom") {
        std::string error;
        const auto p = sections::compute(s.shape, s.dimensions, &error);
        if (!p) return error;
        s.area = p->area;
        s.inertia = p->inertia;
        s.inertiaWeak = s.torsion = 0;  // vêm das medidas
    } else {
        s.dimensions.clear();
    }
    if (!positive(s.area)) return "A área deve ser maior que zero.";
    if (!positive(s.inertia)) return "O momento de inércia deve ser maior que zero.";
    for (double extra : {s.inertiaWeak, s.torsion})
        if (!(extra >= 0) || !std::isfinite(extra)) return "Inércia lateral e constante de torção não podem ser negativas.";
    return put(sections_, std::move(s), created);
}

int StructuralModel::materialUse(int id) const {
    int n = 0;
    for (const auto& [key, e] : elements_) n += e.material == id;
    for (const auto& [key, slab] : slabs_) n += slab.material == id;
    return n;
}

int StructuralModel::sectionUse(int id) const {
    int n = 0;
    for (const auto& [key, e] : elements_) n += e.section == id;
    return n;
}

std::optional<std::string> StructuralModel::removeMaterial(int id) {
    if (const int n = materialUse(id)) return "Material em uso por " + std::to_string(n) + " elemento(s) ou laje(s).";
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
    putMaterial({0, "Aço (exemplo)", 200e9, "GPa", 250e6, 250e6, 78.5e3, 0.3});
    putMaterial({0, "Concreto (exemplo)", 25e9, "GPa", 2.6e6, 25e6, 25e3, 0.2});
    putMaterial({0, "Madeira (exemplo)", 12e9, "GPa", 0, 0, 8e3});
    putSection({0, "Retangular 20x40 cm (exemplo)", 0, 0, "cm2", "cm4", "rectangle", {0.2, 0.4}, "cm"});
}

std::optional<std::string> StructuralModel::setDetail(concrete::BeamDetail detail, int* created) {
    if (detail.elements.empty()) return "Selecione as barras da viga.";
    for (int id : detail.elements)
        if (!elements_.count(id)) return "Barra inexistente.";
    std::erase_if(details_, [&](const auto& item) {
        return item.first != detail.id &&
               std::any_of(item.second.elements.begin(), item.second.elements.end(), [&](int id) {
                   return std::count(detail.elements.begin(), detail.elements.end(), id) > 0;
               });
    });
    if (!detail.id) detail.id = details_.empty() ? 1 : details_.rbegin()->first + 1;
    if (created) *created = detail.id;
    details_[detail.id] = std::move(detail);
    return std::nullopt;
}

int StructuralModel::detailOf(ElementId element) const {
    for (const auto& [id, detail] : details_)
        if (std::count(detail.elements.begin(), detail.elements.end(), element)) return id;
    return 0;
}

bool StructuralModel::insertDetail(const concrete::BeamDetail& d) {
    if (d.id <= 0 || d.elements.empty()) return false;
    for (int id : d.elements)
        if (!elements_.count(id) || detailOf(id)) return false;
    return details_.emplace(d.id, d).second;
}

std::optional<std::string> StructuralModel::putSlab(Slab slab, int* created) {
    for (std::size_t i = 0; i < slab.corners.size(); ++i) {
        if (!nodes_.count(slab.corners[i])) return "Nó de canto inexistente.";
        for (std::size_t j = 0; j < i; ++j)
            if (slab.corners[i] == slab.corners[j]) return "Os quatro cantos da laje têm de ser nós diferentes.";
    }
    if (!materials_.count(slab.material)) return "Escolha o material da laje.";
    if (!(slab.thickness >= 0.05 && slab.thickness <= 0.5)) return "A espessura da laje deve ficar entre 5 e 50 cm.";
    if (!(slab.finishes >= 0 && slab.live >= 0 && slab.finishes < 1e5 && slab.live < 1e5))
        return "As cargas da laje não podem ser negativas.";
    if (!(slab.cover >= 0.01 && slab.cover < slab.thickness / 2))
        return "O cobrimento da laje deve ficar entre 1 cm e metade da espessura.";
    if (!(slab.psi2 >= 0 && slab.psi2 <= 1)) return "ψ2 deve ficar entre 0 e 1.";
    if (slab.id && !slabs_.count(slab.id)) return "Laje inexistente.";
    if (!slab.id) slab.id = slabs_.empty() ? 1 : slabs_.rbegin()->first + 1;
    if (created) *created = slab.id;
    slabs_[slab.id] = slab;
    return std::nullopt;
}

bool StructuralModel::insertSlab(const Slab& slab) {
    if (slab.id <= 0 || slabs_.count(slab.id)) return false;
    Slab copy = slab;
    copy.id = 0;
    int made = 0;
    if (putSlab(copy, &made)) return false;
    auto node = slabs_.extract(made);
    node.key() = slab.id;
    node.mapped().id = slab.id;
    slabs_.insert(std::move(node));
    return true;
}

bool StructuralModel::insertMaterial(const Material& m) { return m.id > 0 && materials_.emplace(m.id, m).second; }
bool StructuralModel::insertSection(const Section& s) { return s.id > 0 && sections_.emplace(s.id, s).second; }

std::vector<std::string> StructuralModel::validate() const {
    std::vector<std::string> problems;
    std::vector<std::array<double, 3>> points;
    for (const auto& [id, n] : nodes_) {
        if (!validCoordinate(n.x) || !validCoordinate(n.y) || !validCoordinate(n.depth))
            problems.push_back("coordenada inválida no nó N" + std::to_string(id));
        points.push_back({n.x, n.y, n.depth});
    }
    std::sort(points.begin(), points.end());
    for (std::size_t i = 0; i < points.size(); ++i)
        for (std::size_t j = i + 1; j < points.size() && points[j][0] - points[i][0] <= kCoincidence; ++j)
            if (std::abs(points[j][1] - points[i][1]) <= kCoincidence &&
                std::abs(points[j][2] - points[i][2]) <= kCoincidence)
                problems.push_back("dois nós na mesma posição.");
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
            problems.push_back("elemento " + elementName(id) + " aponta material ou seção inexistente.");
    for (const auto& [node, s] : supports_)
        if (!nodes_.count(node)) problems.push_back("apoio em nó inexistente.");
    for (NodeId node : hinges_)
        if (!nodes_.count(node)) problems.push_back("rótula em nó inexistente.");
    for (const auto& [id, load] : loads_) {
        bool ok = std::isfinite(load.value) && std::isfinite(load.endValue()) && std::isfinite(load.offset) &&
                  (load.value != 0 || load.endValue() != 0) &&
                  (load.node ? nodes_.count(load.node) && load.segments.empty() : !load.segments.empty());
        for (const auto& seg : load.segments)
            ok = ok && elements_.count(seg.element) && std::isfinite(seg.a) && std::isfinite(seg.b) && seg.b >= seg.a;
        if (!ok) problems.push_back("carga C" + std::to_string(id) + " inválida.");
    }
    std::set<std::pair<NodeId, NodeId>> pairs;
    for (const auto& [id, e] : elements_) {
        const std::string name = elementName(id);
        const double L = length(id);
        if (L <= kCoincidence) problems.push_back("elemento " + name + " sem comprimento.");
        if (!pairs.insert(std::minmax(e.start, e.end)).second) problems.push_back("elemento " + name + " duplicado.");
        if (e.releaseStart > 7 || e.releaseEnd > 7 ||
            (e.releaseStart & e.releaseEnd & (kReleaseAxial | kReleaseShear)))
            problems.push_back("elemento " + name + " com liberações inválidas.");
        if (!std::isfinite(e.springStart) || !std::isfinite(e.springEnd) || e.springStart < 0 || e.springEnd < 0)
            problems.push_back("elemento " + name + " com rigidez de ligação inválida.");
        const Point3 a = point3d(e.start), b = point3d(e.end);
        for (const auto& [nid, n] : nodes_) {
            const auto [along, off] = alongAndOff(point3d(nid), a, b);
            if (off <= kCoincidence && along > kCoincidence && along < L - kCoincidence)
                problems.push_back("elemento " + name + " passa por cima do nó N" + std::to_string(nid) + ".");
        }
    }
    return problems;
}

void StructuralModel::orient() {
    for (auto& [id, e] : elements_) {
        const Point3 a = point3d(e.start), b = point3d(e.end);
        // Da esquerda para a direita; barras em Y, da frente para o fundo; pilares, de baixo para cima.
        const bool sameX = std::abs(a.x - b.x) <= kCoincidence, sameY = std::abs(a.y - b.y) <= kCoincidence;
        const bool ordered = !sameX ? a.x < b.x : !sameY ? a.y < b.y : a.z < b.z;
        if (ordered) continue;
        std::swap(e.start, e.end);
        std::swap(e.releaseStart, e.releaseEnd);
        std::swap(e.springStart, e.springEnd);
        e.roll = -e.roll;  // a seção não muda de posição no espaço
        // As distâncias passam a ser medidas do outro nó; a carga não sai do lugar relativo.
        const double length = this->length(id);
        for (auto& [key, load] : loads_) {
            const bool only = load.segments.size() == 1 && load.segments.front().element == id;
            for (auto& s : load.segments)
                if (s.element == id) s = {id, length - s.b, length - s.a};
            if (only && load.valueEnd) std::swap(load.value, *load.valueEnd);
        }
    }
}
}
