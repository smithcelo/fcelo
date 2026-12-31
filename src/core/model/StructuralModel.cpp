#include "core/model/StructuralModel.h"

#include "core/sections/Shapes.h"

#include <algorithm>
#include <limits>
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
    // No cruzamento de barras, todas são divididas: nenhuma pode passar por cima de um nó.
    const auto hosts = elementsAt(p);
    if (!hosts.empty() && !splitElement) return "O ponto está sobre um elemento.";
    const NodeId id = nextId(nodes_);
    nodes_[id] = {id, p.x, p.z, p.y};
    for (const ElementId host : hosts) {
        const ElementId right = nextId(elements_);
        Element& left = elements_.at(host);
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
        index_.drop();
        splitLoads(host, right, id, at);
        for (auto& [jointId, joint] : joints_)
            if (joint.bar == host && joint.node == piece.end) joint.bar = right;
        // A barra nova continua fazendo parte da viga detalhada.
        for (auto& [detailId, detail] : details_)
            if (std::count(detail.elements.begin(), detail.elements.end(), host)) detail.elements.push_back(right);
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
        leave(e, id);
    for (auto& [key, slab] : slabs_)
        leave(slab, id);
    for (auto& [key, footing] : footings_)
        leave(footing, id);
    for (auto& [key, stair] : stairs_)
        leave(stair, id);
    for (auto& [key, elevator] : elevators_)
        leave(elevator, id);
}

std::optional<std::string> StructuralModel::setGroup(const std::vector<ElementId>& elements, int group) {
    if (group && !groups_.count(group)) return "Grupo inexistente.";
    for (ElementId id : elements)
        if (!elements_.count(id)) return "Barra inexistente.";
    for (ElementId id : elements) elements_.at(id).group = group, elements_.at(id).moreGroups.clear();
    return std::nullopt;
}

std::optional<std::string> StructuralModel::joinGroup(const std::vector<ElementId>& elements, int group, bool in) {
    if (!groups_.count(group)) return "Grupo inexistente.";
    for (ElementId id : elements)
        if (!elements_.count(id)) return "Barra inexistente.";
    for (ElementId id : elements) in ? join(elements_.at(id), group) : leave(elements_.at(id), group);
    return std::nullopt;
}

bool StructuralModel::insertGroup(int id, const std::string& name) {
    return id > 0 && !name.empty() && groups_.emplace(id, name).second;
}

bool StructuralModel::sameAnalysis(const StructuralModel& other) const {
    const auto plain = [](StructuralModel m) {
        m.groups_.clear();
        m.footings_.clear();
        m.joints_.clear();
        for (auto& [id, e] : m.elements_) clearGroups(e), e.follow = false, e.steel = {};
        for (auto& [id, type] : m.floorTypes_) type.name.clear();
        for (auto& [id, slab] : m.slabs_) clearGroups(slab);
        for (auto& [id, stair] : m.stairs_) clearGroups(stair);
        for (auto& [id, elevator] : m.elevators_) clearGroups(elevator);
        // Muro, reservatório no chão e peça que não descarrega no prédio não mudam os esforços dele.
        std::erase_if(m.works_, [](const auto& item) {
            const auto* tank = std::get_if<Tank>(&item.second.data);
            return !item.second.toBuilding || item.second.kind() == WorkKind::Wall || (tank && tank->place != 0);
        });
        // Material ou seção que nada da análise usa também não a altera.
        std::erase_if(m.materials_, [&m](const auto& item) { return m.materialUse(item.first) == 0; });
        std::erase_if(m.sections_, [&m](const auto& item) { return m.sectionUse(item.first) == 0; });
        return m;
    };
    return soilSprings() == other.soilSprings() && plain(*this) == plain(other);
}

void StructuralModel::setFollow(ElementId id, bool follow) {
    if (const auto found = elements_.find(id); found != elements_.end()) found->second.follow = follow;
}

void StructuralModel::setSteelRules(ElementId id, const metal::Rules& rules) {
    if (const auto found = elements_.find(id); found != elements_.end()) found->second.steel = rules;
}

std::optional<std::string> StructuralModel::putFloorType(FloorType type, int* created) {
    if (type.id && !floorTypes_.count(type.id)) return "Pavimento-tipo inexistente.";
    std::sort(type.levels.begin(), type.levels.end());
    type.levels.erase(std::unique(type.levels.begin(), type.levels.end(), [](double a, double b) { return std::abs(a - b) < 1e-4; }),
                      type.levels.end());
    if (type.levels.size() < 2) return "O pavimento-tipo precisa de pelo menos dois pisos.";
    for (const auto& [id, other] : floorTypes_)
        for (double a : other.levels)
            for (double b : type.levels)
                if (id != type.id && std::abs(a - b) < 1e-4) return "Este piso já faz parte de \"" + other.name + "\".";
    if (!type.id) type.id = floorTypes_.empty() ? 1 : floorTypes_.rbegin()->first + 1;
    if (type.name.find_first_not_of(" \t") == std::string::npos) type.name = type.id == 1 ? "Pavimento-tipo" : "Pavimento-tipo " + std::to_string(type.id);
    if (created) *created = type.id;
    floorTypes_[type.id] = std::move(type);
    return std::nullopt;
}

bool StructuralModel::insertFloorType(int id, FloorType type) {
    if (floorTypes_.count(id)) return false;
    type.id = 0;
    StructuralModel trial;  // as mesmas regras, sem mudar o número
    trial.floorTypes_ = floorTypes_;
    int made = 0;
    if (trial.putFloorType(type, &made)) return false;
    auto checked = trial.floorTypes_.at(made);
    checked.id = id;
    return floorTypes_.emplace(id, std::move(checked)).second;
}

std::optional<std::string> StructuralModel::addElement(NodeId a, NodeId b, ElementId* created) {
    if (!nodes_.count(a) || !nodes_.count(b)) return "Nó inexistente.";
    if (a == b) return "Um elemento precisa de dois nós diferentes.";
    // Só a barra nova pode trazer problema: conferir o modelo inteiro a cada uma levaria minutos ao colar um prédio.
    const char* clash = "O elemento se sobrepõe a outro ou passa por cima de um nó.";
    const Point3 from = point3d(a), to = point3d(b);
    const double L = norm(minus(to, from));
    if (L <= kCoincidence) return clash;
    for (const auto& [id, e] : elements_)
        if ((e.start == a && e.end == b) || (e.start == b && e.end == a)) return clash;
    for (const auto& [id, n] : nodes_) {
        const auto [along, off] = alongAndOff(point3d(id), from, to);
        if (off <= kCoincidence && along > kCoincidence && along < L - kCoincidence) return clash;
    }
    const bool sameX = std::abs(from.x - to.x) <= kCoincidence, sameY = std::abs(from.y - to.y) <= kCoincidence;
    if (!(!sameX ? from.x < to.x : !sameY ? from.y < to.y : from.z < to.z)) std::swap(a, b);  // como em orient()
    const ElementId id = nextId(elements_);
    elements_[id] = {id, a, b};
    index_.drop();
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
    copy.index_.drop();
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

std::vector<ElementId> StructuralModel::elementsAt(Point3 p) const {
    std::vector<ElementId> out;
    for (const auto& [id, e] : elements_) {
        const auto [s, off] = alongAndOff(p, point3d(e.start), point3d(e.end));
        if (off <= kCoincidence && s > kCoincidence && s < length(id) - kCoincidence) out.push_back(id);
    }
    return out;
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

std::shared_ptr<const ModelIndex::Data> ModelIndex::of(const StructuralModel& m) const {
    if (auto ready = data_.load()) return ready;
    if (asked_.fetch_add(1) < 3) return nullptr;
    auto made = std::make_shared<Data>();
    made->names.reserve(m.elements().size()), made->meetings.reserve(2 * m.elements().size());
    int count[3] = {0, 0, 0};
    for (const auto& [id, e] : m.elements()) {
        const int kind = !m.nodes().count(e.start) || !m.nodes().count(e.end) ? 2 : m.vertical(id) ? 0 : m.level(id) ? 1 : 2;
        made->names.emplace_back(id, "PVE"[kind] + std::to_string(++count[kind]));
        made->meetings.emplace_back(e.start, id);
        if (e.end != e.start) made->meetings.emplace_back(e.end, id);
    }
    std::sort(made->meetings.begin(), made->meetings.end());
    data_.store(made);
    return made;
}

std::string StructuralModel::elementName(ElementId id) const {
    if (!elements_.count(id)) return "E" + std::to_string(id);
    if (const auto ready = index_.of(*this)) {
        const auto found = std::lower_bound(ready->names.begin(), ready->names.end(), id, [](const auto& item, ElementId at) { return item.first < at; });
        return found->second;
    }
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
    // Pilar partido só pelas longarinas da parede: "P10 a P13", com um nome por ponta, e não um por trecho.
    if (ids.size() > 2) {
        auto sorted = ids;
        std::sort(sorted.begin(), sorted.end());
        const auto number = [&](ElementId id) {
            const auto name = elementName(id);
            const auto at = name.find_first_of("0123456789");
            return at == std::string::npos || name.find_first_not_of("0123456789", at) != std::string::npos ? -1 : std::stoi(name.substr(at));
        };
        // Primeiro se há longarina, que é barato; o número do nome percorre o modelo.
        bool run = true, girts = false;
        for (std::size_t i = 0; run && i < sorted.size(); ++i) {
            run = elements_.count(sorted[i]) && vertical(sorted[i]) && (i == 0 || elements_.at(sorted[i]).start == elements_.at(sorted[i - 1]).end);
            if (!run) break;
            for (ElementId other : elementsOf(elements_.at(sorted[i]).end)) girts = girts || elements_.at(other).steel.sheeted;
        }
        for (std::size_t i = 1; run && girts && i < sorted.size(); ++i) run = number(sorted[i - 1]) >= 0 && number(sorted[i]) == number(sorted[i - 1]) + 1;
        if (run && girts) return elementName(sorted.front()) + " a " + elementName(sorted.back());
    }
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
    if (const auto ready = index_.of(*this)) {
        for (auto at = std::lower_bound(ready->meetings.begin(), ready->meetings.end(), std::pair{node, ElementId{std::numeric_limits<ElementId>::min()}}); at != ready->meetings.end() && at->first == node; ++at) out.push_back(at->second);
        return out;
    }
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

bool StructuralModel::insertNode(const Node& n) {
    index_.drop();
    return n.id > 0 && nodes_.emplace(n.id, n).second;
}

bool StructuralModel::insertElement(const Element& e) {
    if (e.id <= 0 || !nodes_.count(e.start) || !nodes_.count(e.end)) return false;
    index_.drop();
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
    for (const auto& [key, footing] : footings_) n += footing.material == id;
    for (const auto& [key, stair] : stairs_) n += stair.material == id;
    for (const auto& [key, work] : works_) n += work.material == id;
    return n;
}

int StructuralModel::sectionUse(int id) const {
    int n = 0;
    for (const auto& [key, e] : elements_) n += e.section == id;
    return n;
}

std::optional<std::string> StructuralModel::removeMaterial(int id) {
    if (const int n = materialUse(id)) return "Material em uso por " + std::to_string(n) + " elemento(s), laje(s), sapata(s) ou escada(s).";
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
    if (slab.freeform()) {
        if (!nodes_.count(slab.corners[0])) return "Nó de referência inexistente.";
        slab.corners[1] = slab.corners[2] = slab.corners[3] = 0;
        if (slab.outline.size() < 4) return "O contorno da laje precisa de pelo menos quatro cantos.";
    } else {
        for (std::size_t i = 0; i < slab.corners.size(); ++i) {
            if (!nodes_.count(slab.corners[i])) return "Nó de canto inexistente.";
            for (std::size_t j = 0; j < i; ++j)
                if (slab.corners[i] == slab.corners[j]) return "Os quatro cantos da laje têm de ser nós diferentes.";
        }
    }
    const auto sane = [](const std::vector<PlanPoint>& loop) {
        return loop.size() <= 200 && std::all_of(loop.begin(), loop.end(), [](const PlanPoint& p) {
            return std::isfinite(p[0]) && std::isfinite(p[1]) && std::abs(p[0]) < 1e4 && std::abs(p[1]) < 1e4;
        });
    };
    if (!sane(slab.outline) || slab.openings.size() > 50 || !std::all_of(slab.openings.begin(), slab.openings.end(), sane))
        return "Contorno da laje inválido.";
    if (slab.way < 0 || slab.way > 3) return "Direção de apoio da laje inválida.";
    if (!(slab.edgeLoad >= 0 && slab.edgeLoad < 1e5)) return "A carga na borda da laje não pode ser negativa.";
    if (!materials_.count(slab.material)) return "Escolha o material da laje.";
    if (!(slab.thickness >= 0.05 && slab.thickness <= 0.5)) return "A espessura da laje deve ficar entre 5 e 50 cm.";
    if (!(slab.finishes >= 0 && slab.live >= 0 && slab.finishes < 1e5 && slab.live < 1e5))
        return "As cargas da laje não podem ser negativas.";
    if (!(slab.cover >= 0.01 && slab.cover < slab.thickness / 2))
        return "O cobrimento da laje deve ficar entre 1 cm e metade da espessura.";
    if (slab.ribbed()) {
        const auto& r = slab.ribs;
        if (!(r.topping >= 0.02 && r.topping < slab.thickness - 0.03)) return "A capa da laje deve ter pelo menos 2 cm e sobrar altura para a nervura.";
        if (!(r.width >= 0.04 && r.width <= 0.60)) return "A largura da nervura deve ficar entre 4 e 60 cm.";
        if (!(r.spacing > r.width + 0.05 && r.spacing <= 1.50)) return "A distância entre eixos das nervuras deve passar da largura delas e ir até 150 cm.";
        if (!(r.filler >= 0 && r.filler <= 25e3)) return "O peso do enchimento deve ficar entre 0 e 25 kN/m³.";
        if (!(r.solid >= 0 && r.solid <= 3)) return "A faixa maciça deve ficar entre 0 e 3 m.";
        if (!(r.camber >= 0 && r.camber <= 0.2)) return "A contraflecha deve ficar entre 0 e 20 cm.";
        if (r.way < 0 || r.way > 3 || (r.way == 3 && slab.kind == SlabKind::Joist)) return "Direção das nervuras inválida.";
    }
    if (!(slab.psi2 >= 0 && slab.psi2 <= 1)) return "ψ2 deve ficar entre 0 e 1.";
    if (slab.id && !slabs_.count(slab.id)) return "Laje inexistente.";
    if (!slab.id) slab.id = slabs_.empty() ? 1 : slabs_.rbegin()->first + 1;
    if (created) *created = slab.id;
    slabs_[slab.id] = slab;
    return std::nullopt;
}

std::optional<std::string> StructuralModel::setSlabGroup(int slab, int group) {
    if (!slabs_.count(slab)) return "Laje inexistente.";
    if (group && !groups_.count(group)) return "Grupo inexistente.";
    slabs_.at(slab).group = group, slabs_.at(slab).moreGroups.clear();
    return std::nullopt;
}

namespace {
// Item novo recebe o próximo número; de arquivo, o número gravado.
template <class T>
void store(std::map<int, T>& items, T item, int* created) {
    if (!item.id) item.id = items.empty() ? 1 : items.rbegin()->first + 1;
    if (created) *created = item.id;
    items[item.id] = item;
}
}

std::optional<std::string> StructuralModel::putStair(Stair s, int* created) {
    if (!nodes_.count(s.node)) return "Escolha o nó de referência da escada.";
    if (!materials_.count(s.material)) return "Escolha o concreto da escada.";
    for (int group : groupsOf(s))
        if (!groups_.count(group)) return "Grupo inexistente.";
    if (s.direction < 0 || s.direction > 3) return "Sentido da escada inválido.";
    for (double v : {s.dx, s.dy})
        if (!std::isfinite(v) || std::abs(v) > 1000) return "Posição da escada inválida.";
    if (!(s.rise >= 0.3 && s.rise <= 20)) return "O desnível da escada deve ficar entre 30 cm e 20 m.";
    const bool turns = s.shape != StairShape::Straight;
    if (s.risers1 < 2 || s.risers1 > 60) return "O 1º lance deve ter de 2 a 60 espelhos.";
    if (s.risers2 < 0 || s.risers2 > 60 || s.risers2 == 1 || (turns && !s.risers2))
        return "O 2º lance deve ter de 2 a 60 espelhos.";
    const double riser = s.rise / (s.risers1 + s.risers2);
    if (!(riser >= 0.05 && riser <= 0.30)) return "O espelho resultante deve ficar entre 5 e 30 cm: ajuste o número de espelhos.";
    if (!(s.tread >= 0.15 && s.tread <= 0.6)) return "O piso do degrau deve ficar entre 15 e 60 cm.";
    if (!(s.start >= 0 && s.start <= 10 && s.end >= 0 && s.end <= 10)) return "Os trechos planos devem ficar entre 0 e 10 m.";
    if (!(s.width1 >= 0.5 && s.width1 <= 10) || (turns && !(s.width2 >= 0.5 && s.width2 <= 10)))
        return "A largura dos lances deve ficar entre 50 cm e 10 m.";
    if (s.shape != StairShape::LShape && s.risers2 && !(s.landing >= 0.5 && s.landing <= 10))
        return "O patamar deve ter de 50 cm a 10 m.";
    if (!(s.gap >= 0 && s.gap <= 10)) return "A folga entre os lances deve ficar entre 0 e 10 m.";
    if (s.carrier != 1 && s.carrier != 2) return "Escolha o lance que segue pelo patamar.";
    if (!(s.thickness >= 0.07 && s.thickness <= 0.5)) return "A espessura da escada deve ficar entre 7 e 50 cm.";
    if (!(s.finishes >= 0 && s.live >= 0 && s.finishes < 1e5 && s.live < 1e5)) return "As cargas da escada não podem ser negativas.";
    if (!(s.cover >= 0.01 && s.cover < s.thickness / 2)) return "O cobrimento da escada deve ficar entre 1 cm e metade da espessura.";
    if (!(s.psi2 >= 0 && s.psi2 <= 1)) return "ψ2 deve ficar entre 0 e 1.";
    if (!(s.phi >= 0 && s.phi <= 0.025)) return "Bitola inválida.";
    if (s.id && !stairs_.count(s.id)) return "Escada inexistente.";
    store(stairs_, s, created);
    return std::nullopt;
}

bool StructuralModel::insertStair(const Stair& s) {
    if (s.id <= 0 || stairs_.count(s.id)) return false;
    stairs_[s.id] = s;
    if (!putStair(s)) return true;
    stairs_.erase(s.id);
    return false;
}

std::optional<std::string> StructuralModel::putElevator(Elevator e, int* created) {
    if (std::set<NodeId>(e.corners.begin(), e.corners.end()).size() != 4)
        return "Os quatro cantos do poço têm de ser nós diferentes.";
    for (NodeId id : e.corners)
        if (!nodes_.count(id)) return "Nó de canto inexistente.";
    for (int group : groupsOf(e))
        if (!groups_.count(group)) return "Grupo inexistente.";
    if (!(e.height >= 0 && e.height <= 1000)) return "A altura do poço não pode ser negativa.";
    for (double load : {e.machine, e.suspended, e.capacity})
        if (!(load >= 0 && load <= 1e8)) return "As cargas do elevador não podem ser negativas.";
    if (!(e.impact >= 1 && e.impact <= 5)) return "O coeficiente de impacto deve ficar entre 1 e 5.";
    if (e.bearing < 0 || e.bearing > 2) return "Escolha as vigas que recebem as cargas do elevador.";
    if (e.id && !elevators_.count(e.id)) return "Elevador inexistente.";
    store(elevators_, e, created);
    return std::nullopt;
}

bool StructuralModel::insertElevator(const Elevator& e) {
    if (e.id <= 0 || elevators_.count(e.id)) return false;
    elevators_[e.id] = e;
    if (!putElevator(e)) return true;
    elevators_.erase(e.id);
    return false;
}

std::optional<std::string> StructuralModel::putJoint(Joint j, int* created) {
    if (!nodes_.count(j.node)) return "O nó da ligação não existe.";
    // Sem barra, o gusset junta todas as diagonais do nó; com ela, só as do plano dela.
    if (j.kind == JointKind::Truss || j.kind == JointKind::Seat) j.bar = 0;
    if ((j.kind == JointKind::Gusset || j.kind == JointKind::Truss || j.kind == JointKind::Seat) && !j.bar) {
    } else if (const auto e = elements_.find(j.bar); e == elements_.end() || (e->second.start != j.node && e->second.end != j.node)) return "A barra da ligação não chega a este nó.";
    if (auto error = jointError(j); !error.empty()) return error;
    if (j.id && !joints_.count(j.id)) return "Ligação inexistente.";
    for (const auto& [id, other] : joints_)
        // O apoio da tesoura e o nó soldado dela ficam no mesmo nó.
        if (id != j.id && other.node == j.node && other.bar == j.bar && (j.bar || (other.kind == JointKind::Seat) == (j.kind == JointKind::Seat))) return "Esta ponta já tem a ligação " + jointName(other) + ".";
    store(joints_, j, created);
    return std::nullopt;
}

bool StructuralModel::insertJoint(const Joint& j) {
    if (j.id <= 0 || joints_.count(j.id)) return false;
    joints_[j.id] = j;
    if (!putJoint(j)) return true;
    joints_.erase(j.id);
    return false;
}

std::optional<std::string> StructuralModel::putWork(Work w, int* created) {
    if (w.node && !nodes_.count(w.node)) return "O nó de referência não existe.";
    if (!materials_.count(w.material)) return "Escolha o concreto.";
    if (auto error = workError(w); !error.empty()) return error;
    if (w.id && !works_.count(w.id)) return "Peça inexistente.";
    store(works_, w, created);
    return std::nullopt;
}

bool StructuralModel::insertWork(const Work& w) {
    if (w.id <= 0 || works_.count(w.id)) return false;
    works_[w.id] = w;
    if (!putWork(w)) return true;
    works_.erase(w.id);
    return false;
}

Point3 StructuralModel::workOrigin(const Work& w) const {
    Point3 out;
    if (w.node && nodes_.count(w.node)) out = point3d(w.node);
    return {out.x + w.dx, out.y + w.dy, out.z + w.dz};
}

int StructuralModel::footingAt(NodeId node) const {
    for (const auto& [id, f] : footings_)
        if (f.node == node) return id;
    return 0;
}

int StructuralModel::footingUnder(NodeId node) const {
    for (const auto& [id, f] : footings_)
        if (f.serves(node)) return id;
    return 0;
}

std::map<NodeId, SoilSpring> StructuralModel::soilSprings() const {
    std::map<NodeId, SoilSpring> out;
    for (const auto& [id, f] : footings_)
        if (f.subgrade > 0 && f.kind == FootingKind::Isolated)
            out[f.node] = {f.subgrade * f.a * f.b, f.subgrade * f.a * f.b * f.b * f.b / 12,
                           f.subgrade * f.b * f.a * f.a * f.a / 12};
    return out;
}

void StructuralModel::forgetSoil() {
    for (auto& [id, f] : footings_)
        if (f.kind == FootingKind::Isolated) f.subgrade = 0;
}

std::optional<std::string> StructuralModel::putFooting(Footing f, int* created) {
    if (!nodes_.count(f.node)) return "Nó inexistente.";
    if (!supports_.count(f.node)) return "A sapata precisa de um apoio no nó N" + std::to_string(f.node) + ".";
    if (!materials_.count(f.material)) return "Escolha o concreto da sapata.";
    for (int group : groupsOf(f))
        if (!groups_.count(group)) return "Grupo inexistente.";
    for (double side : {f.a, f.b})
        if (!(side >= 0.3 && side <= (f.elastic() ? 150 : 20)))
            return f.elastic() ? "Os lados devem ficar entre 30 cm e 150 m." : "Os lados da sapata devem ficar entre 30 cm e 20 m.";
    if (!(f.h >= 0.15 && f.h <= 5)) return "A altura da sapata deve ficar entre 15 cm e 5 m.";
    if (!(f.depth >= 0.15 && f.depth <= 20)) return "A profundidade da base deve ficar entre 15 cm e 20 m.";
    if (!(f.soil >= 10e3 && f.soil <= 20e6)) return "A tensão admissível do solo deve ficar entre 10 kPa e 20 MPa.";
    if (!(f.soilWeight >= 0 && f.soilWeight <= 30e3)) return "O peso do aterro deve ficar entre 0 e 30 kN/m³.";
    if (!(f.friction >= 0 && f.friction <= 1)) return "O atrito com o solo deve ficar entre 0 e 1.";
    if (!(f.cover >= 0.02 && f.cover <= 0.15)) return "O cobrimento da sapata deve ficar entre 2 e 15 cm.";
    if (!(f.phi >= 0 && f.phi <= 0.04)) return "Bitola inválida.";
    if (!(f.subgrade == 0 || (f.subgrade >= 1e6 && f.subgrade <= 1e10)))
        return "O coeficiente de reação do solo deve ficar entre 1000 e 10 000 000 kN/m³ (0 = apoio sem recalque).";
    if (f.kind == FootingKind::Boundary || f.kind == FootingKind::Combined) {
        if (!f.partner || f.partner == f.node) return "Escolha o outro pilar da sapata.";
        if (!nodes_.count(f.partner) || !supports_.count(f.partner)) return "O outro pilar precisa de um apoio no pé.";
        if (!(f.gap >= 0 && f.gap <= 1)) return "A folga até a divisa deve ficar entre 0 e 1 m.";
        if (!(f.beamWidth >= 0.12 && f.beamWidth <= 3)) return "A largura da viga deve ficar entre 12 cm e 3 m.";
        if (!(f.beamHeight >= 0.2 && f.beamHeight <= 5)) return "A altura da viga deve ficar entre 20 cm e 5 m.";
        if (!(std::abs(f.shift) <= 30)) return "O centro da sapata está longe demais do pilar.";
    } else {
        f.partner = 0;
    }
    if (f.elastic()) {
        if (f.kind == FootingKind::Strip && f.others.empty()) return "A sapata corrida precisa de dois pilares ou mais.";
        for (std::size_t i = 0; i < f.others.size(); ++i) {
            const NodeId other = f.others[i];
            if (!nodes_.count(other) || !supports_.count(other)) return "Todos os pilares da fundação precisam de um apoio no pé.";
            if (other == f.node || std::count(f.others.begin(), f.others.end(), other) > 1) return "Pilar repetido na fundação.";
        }
        if (!(f.gap >= 0 && f.gap <= 10)) return "A borda além dos pilares deve ficar entre 0 e 10 m.";
        if (!(std::abs(f.shift) <= 150 && std::abs(f.shiftY) <= 150)) return "O centro da fundação está longe demais do pilar.";
        if (!(f.added >= 0 && f.added <= 1e6)) return "Carga a mais inválida.";
        if (f.kind == FootingKind::Strip && !(f.beamWidth >= 0.12 && f.beamWidth <= 3)) return "A largura da viga deve ficar entre 12 cm e 3 m.";
        if (f.kind == FootingKind::Strip && !(f.beamHeight >= 0.2 && f.beamHeight <= 5)) return "A altura da viga deve ficar entre 20 cm e 5 m.";
    } else {
        f.others.clear(), f.shiftY = 0, f.added = 0;
    }
    // Campos dos outros tipos ficam no valor inicial, como num arquivo reaberto.
    const Footing usual;
    if (f.kind != FootingKind::PileCap) {
        f.piles = usual.piles, f.pileDiameter = usual.pileDiameter, f.pileLoad = usual.pileLoad, f.pileSpacing = usual.pileSpacing;
        f.pileEmbed = usual.pileEmbed, f.pileMargin = usual.pileMargin, f.turned = usual.turned;
    }
    if (!f.partner) {
        if (!f.elastic()) f.gap = usual.gap, f.shift = usual.shift, f.atLimit = usual.atLimit;
        if (f.kind != FootingKind::Strip) f.beamWidth = usual.beamWidth, f.beamHeight = usual.beamHeight;
    }
    if (f.kind == FootingKind::Combined && footingAt(f.partner)) return "O outro pilar já tem fundação própria: exclua-a antes.";
    if (f.kind == FootingKind::PileCap) {
        if (f.piles < 1 || f.piles > 5) return "O bloco pode ter de 1 a 5 estacas.";
        if (!(f.pileDiameter >= 0.15 && f.pileDiameter <= 2)) return "O diâmetro das estacas deve ficar entre 15 cm e 2 m.";
        if (!(f.pileLoad >= 10e3 && f.pileLoad <= 20e6)) return "A carga admissível da estaca deve ficar entre 10 e 20 000 kN.";
        if (!(f.pileSpacing > f.pileDiameter && f.pileSpacing <= 10)) return "A distância entre estacas deve passar do diâmetro e ir até 10 m.";
        if (!(f.pileEmbed >= 0.03 && f.pileEmbed <= 0.5)) return "A estaca deve entrar no bloco de 3 a 50 cm.";
        if (!(f.pileMargin >= 0.05 && f.pileMargin <= 1)) return "A folga da estaca à face do bloco deve ficar entre 5 cm e 1 m.";
    }
    for (const auto& [id, other] : footings_)
        if (other.kind == FootingKind::Combined && other.partner == f.node && id != f.id)
            return "Este pilar já está na sapata associada S" + std::to_string(id) + ".";
    // Um pilar descarrega numa fundação só.
    for (const auto& [id, other] : footings_) {
        if (id == f.id || other.node == f.node) continue;
        if (other.elastic() && other.serves(f.node)) return "Este pilar já está na fundação S" + std::to_string(id) + ".";
        for (NodeId node : f.others)
            if (other.serves(node)) return "O pilar do nó N" + std::to_string(node) + " já tem fundação própria: exclua-a antes.";
        if (f.kind == FootingKind::Combined && other.elastic() && other.serves(f.partner))
            return "O outro pilar já tem fundação própria: exclua-a antes.";
    }
    if (f.id && !footings_.count(f.id)) return "Sapata inexistente.";
    const int there = footingAt(f.node);
    if (!f.id) f.id = there ? there : footings_.empty() ? 1 : footings_.rbegin()->first + 1;
    else if (there && there != f.id) return "Já existe uma sapata neste nó.";
    if (created) *created = f.id;
    footings_[f.id] = f;
    return std::nullopt;
}

bool StructuralModel::insertFooting(const Footing& f) {
    if (f.id <= 0 || footings_.count(f.id) || footingAt(f.node)) return false;
    Footing copy = f;
    copy.id = 0;
    int made = 0;
    if (putFooting(copy, &made)) return false;
    auto item = footings_.extract(made);
    item.key() = f.id;
    item.mapped().id = f.id;
    footings_.insert(std::move(item));
    return true;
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
        index_.drop();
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
