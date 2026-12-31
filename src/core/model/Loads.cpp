// Apoios, rótulas e cargas do modelo estrutural.
#include <array>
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
    // Travamentos novos voltam à orientação automática.
    const bool same = supports_.count(node) && supports_.at(node) == s;
    if (!same) facings_.erase(node);
    if (s == Support{}) {
        supports_.erase(node);
        std::erase_if(footings_, [&](const auto& item) { return item.second.node == node; });
    }
    else supports_[node] = s;
    return std::nullopt;
}

Facing StructuralModel::supportFacing(NodeId node) const {
    if (const auto it = facings_.find(node); it != facings_.end()) return it->second;
    const Support s = supports_.count(node) ? supports_.at(node) : Support{};
    // Quadrantes ocupados por barras que saem do nó.
    std::array<bool, 4> taken{};
    const auto elements = elementsOf(node);
    for (ElementId id : elements) {
        const Element& e = elements_.at(id);
        const Point from = position(node), to = position(e.start == node ? e.end : e.start);
        const double dx = to.x - from.x, dy = to.y - from.y;
        // Empate (45°) conta como vertical.
        const Facing side = std::abs(dy) >= std::abs(dx) * (1 - 1e-9) ? (dy < 0 ? Facing::Down : Facing::Up)
                                                                      : (dx < 0 ? Facing::Left : Facing::Right);
        taken[static_cast<int>(side)] = true;
    }
    // O engaste na ponta de uma barra continua a barra para fora.
    const bool fixed = s.ux && s.uy && s.rz;
    if (fixed && elements.size() == 1)
        for (int i = 0; i < 4; ++i)
            if (taken[i]) return static_cast<Facing>((i + 2) % 4);
    std::vector<Facing> options;
    if (s.ux && !s.uy) options = {Facing::Left, Facing::Right};
    else if (fixed) options = {Facing::Down, Facing::Up, Facing::Left, Facing::Right};
    else options = {Facing::Down, Facing::Up};
    for (Facing option : options)
        if (!taken[static_cast<int>(option)]) return option;
    return options.front();
}

std::optional<std::string> StructuralModel::rotateSupport(NodeId node) {
    if (!supports_.count(node)) return "Não há apoio neste nó.";
    Support& s = supports_.at(node);
    if (!s.ux && !s.uy) return std::nullopt;  // só rotação: o quadrado é simétrico
    const Facing next = static_cast<Facing>((static_cast<int>(supportFacing(node)) + 1) % 4);
    if (s.ux != s.uy) std::swap(s.ux, s.uy);
    facings_[node] = next;
    return std::nullopt;
}

std::optional<std::string> StructuralModel::setHinge(NodeId node, bool hinge) {
    if (!nodes_.count(node)) return "Nó inexistente.";
    if (!hinge) {
        hinges_.erase(node);
        return std::nullopt;
    }
    if (elementsOf(node).size() < 2) return "A rótula interna precisa de um nó entre dois ou mais elementos.";
    if (supports_.count(node) && supports_.at(node).rz)
        return "O nó " + name(node) + " tem apoio que impede o giro; remova-o antes de criar a rótula.";
    if (momentAt(node)) return "Há um momento aplicado em " + name(node) + "; não se sabe de que lado da rótula ele atua.";
    hinges_.insert(node);
    return std::nullopt;
}

// Carga concentrada em um nó. Direção local ou excentricidade dependem da barra:
// nesses casos ela fica guardada em uma das barras do nó.
std::optional<std::string> StructuralModel::onNode(Load& load, NodeId node) const {
    load.node = 0;
    load.segments.clear();
    if (!nodes_.count(node) || elementsOf(node).empty()) return "Não há viga neste nó.";
    if (load.type == LoadType::PointMoment && hinges_.count(node))
        return "Momento sobre uma rótula não é permitido; aplique-o ao lado dela.";
    const bool needsElement =
        load.type == LoadType::PointForce && (load.direction == LoadDirection::Local || load.offset != 0);
    if (!needsElement) {
        load.node = node;
        return std::nullopt;
    }
    const ElementId host = elementsOf(node).front();
    const double s = elements_.at(host).start == node ? 0 : length(host);
    load.segments.push_back({host, s, s});
    return std::nullopt;
}

std::optional<std::string> StructuralModel::place(Load& load, Point3 from, Point3 to) const {
    load.node = 0;
    load.segments.clear();
    for (double v : {from.x, from.y, from.z, to.x, to.y, to.z})
        if (!std::isfinite(v)) return "Coordenada inválida.";
    if (load.type != LoadType::Distributed) {
        for (const auto& [id, n] : nodes_) {
            const Point3 p = point3d(id);
            if (std::hypot(p.x - from.x, p.y - from.y, p.z - from.z) <= kCoincidence && !elementsOf(id).empty())
                return onNode(load, id);
        }
        const auto host = element3d(from);
        if (!host) return "Não há viga nesta posição.";
        const Point3 a = point3d(elements_.at(*host).start);
        const double s = std::hypot(from.x - a.x, from.y - a.y, from.z - a.z);
        load.segments.push_back({*host, s, s});
        return std::nullopt;
    }
    // O início segue a mesma regra das barras: esquerda, frente e baixo primeiro.
    const bool sameX = std::abs(from.x - to.x) <= kCoincidence, sameY = std::abs(from.y - to.y) <= kCoincidence;
    if (!sameX ? from.x > to.x : !sameY ? from.y > to.y : from.z > to.z) {
        std::swap(from, to);
        if (load.valueEnd) std::swap(load.value, *load.valueEnd);
    }
    const double total = std::hypot(to.x - from.x, to.y - from.y, to.z - from.z);
    if (total <= kCoincidence) return "A carga distribuída precisa de um comprimento.";
    const Point3 d{(to.x - from.x) / total, (to.y - from.y) / total, (to.z - from.z) / total};
    std::vector<std::pair<double, Segment>> found;
    double covered = 0;
    for (const auto& [id, e] : elements_) {
        const Point3 a = point3d(e.start), b = point3d(e.end);
        // Distância do ponto à reta da carga e posição dele ao longo dela.
        const auto along = [&](Point3 p) {
            return (p.x - from.x) * d.x + (p.y - from.y) * d.y + (p.z - from.z) * d.z;
        };
        const auto off = [&](Point3 p) {
            const double t = along(p);
            return std::hypot(p.x - from.x - d.x * t, p.y - from.y - d.y * t, p.z - from.z - d.z * t);
        };
        if (off(a) > 10 * kCoincidence || off(b) > 10 * kCoincidence) continue;
        const double start = along(a);
        const double lo = std::max(0.0, start), hi = std::min(total, start + length(id));
        if (hi - lo <= kCoincidence) continue;
        found.push_back({lo, {id, lo - start, hi - start}});
        covered += hi - lo;
    }
    if (std::abs(covered - total) > 10 * kCoincidence) return "A carga precisa estar inteiramente sobre a viga.";
    std::sort(found.begin(), found.end(), [](const auto& l, const auto& r) { return l.first < r.first; });
    for (const auto& [at, segment] : found) load.segments.push_back(segment);
    return std::nullopt;
}

namespace {
std::optional<std::string> checkValues(const Load& load) {
    if (!std::isfinite(load.value) || !std::isfinite(load.endValue()) || !std::isfinite(load.offset))
        return "Valor inválido.";
    if (load.value == 0 && load.endValue() == 0) return "A carga deve ser diferente de zero.";
    return std::nullopt;
}

void normalize(Load& load) {
    if (load.type != LoadType::Distributed || (load.valueEnd && *load.valueEnd == load.value)) load.valueEnd.reset();
    if (load.type != LoadType::PointForce) load.offset = 0;
    if (load.type != LoadType::PointMoment) load.axis = MomentAxis::Front;
    if (load.type == LoadType::PointMoment) load.direction = LoadDirection::Y;
}
}

// As posições 2D são do plano Y = 0.
std::optional<std::string> StructuralModel::addLoad(const Load& spec, Point a, Point b, int* created) {
    return addLoad3d(spec, {a.x, 0, a.y}, {b.x, 0, b.y}, created);
}

std::optional<std::string> StructuralModel::addLoad3d(const Load& spec, Point3 a, Point3 b, int* created) {
    Load load = spec;
    load.id = loads_.empty() ? 1 : loads_.rbegin()->first + 1;
    normalize(load);
    if (const auto error = checkValues(load)) return error;
    if (const auto error = place(load, a, b)) return error;
    loads_[load.id] = load;
    if (created) *created = load.id;
    return std::nullopt;
}

std::optional<std::string> StructuralModel::addLoadOnNode(const Load& spec, NodeId node, int* created) {
    Load load = spec;
    load.id = loads_.empty() ? 1 : loads_.rbegin()->first + 1;
    normalize(load);
    if (const auto error = checkValues(load)) return error;
    if (load.type == LoadType::Distributed) return "Carga distribuída vai sobre uma barra, não sobre um nó.";
    if (const auto error = onNode(load, node)) return error;
    loads_[load.id] = load;
    if (created) *created = load.id;
    return std::nullopt;
}

std::optional<std::string> StructuralModel::addLoadOnElement(const Load& spec, ElementId element, double a,
                                                             double b, int* created) {
    if (!elements_.count(element)) return "Elemento inexistente.";
    const double L = length(element);
    if (spec.type != LoadType::Distributed) b = a;
    if (!(a >= -kCoincidence) || !(b <= L + kCoincidence) || !(b >= a)) return "A carga precisa estar sobre a barra.";
    a = std::clamp(a, 0.0, L), b = std::clamp(b, 0.0, L);
    if (spec.type == LoadType::Distributed) {
        if (b - a <= kCoincidence) return "A carga distribuída precisa de um comprimento.";
    } else if (a <= kCoincidence || a >= L - kCoincidence) {
        return addLoadOnNode(spec, a <= kCoincidence ? elements_.at(element).start : elements_.at(element).end,
                             created);
    }
    Load load = spec;
    load.id = loads_.empty() ? 1 : loads_.rbegin()->first + 1;
    normalize(load);
    if (const auto error = checkValues(load)) return error;
    load.node = 0;
    load.segments = {{element, a, b}};
    loads_[load.id] = load;
    if (created) *created = load.id;
    return std::nullopt;
}

std::optional<std::string> StructuralModel::moveLoad(int id, Point a, Point b) {
    return moveLoad3d(id, {a.x, 0, a.y}, {b.x, 0, b.y});
}

std::optional<std::string> StructuralModel::moveLoad3d(int id, Point3 a, Point3 b) {
    if (!loads_.count(id)) return "Carga inexistente.";
    Load load = loads_.at(id);
    if (const auto error = place(load, a, b)) return error;
    loads_[id] = load;
    return std::nullopt;
}

std::optional<std::string> StructuralModel::changeLoad(const Load& changed) {
    if (!loads_.count(changed.id)) return "Carga inexistente.";
    const Load& old = loads_.at(changed.id);
    Load load = changed;
    load.type = old.type;
    load.node = old.node;
    load.segments = old.segments;
    normalize(load);
    if (const auto error = checkValues(load)) return error;
    // A direção e a excentricidade mudam como a força é guardada (nó ou barra).
    if (load.type == LoadType::PointForce && (load.direction != old.direction || load.offset != old.offset) &&
        loadInside(load.id)) {
        const auto [a, b] = loadEnds3d(load.id);
        if (const auto error = place(load, a, b)) return error;
    }
    loads_[load.id] = load;
    return std::nullopt;
}

std::optional<std::string> StructuralModel::setLoadValue(int id, double value) {
    if (!loads_.count(id)) return "Carga inexistente.";
    Load load = loads_.at(id);
    load.value = value;
    load.valueEnd.reset();
    return changeLoad(load);
}

std::pair<Point, Point> StructuralModel::loadEnds(int id) const {
    const Load& load = loads_.at(id);
    if (load.node) return {position(load.node), position(load.node)};
    return {pointOn(load.segments.front().element, load.segments.front().a),
            pointOn(load.segments.back().element, load.segments.back().b)};
}

std::pair<Point3, Point3> StructuralModel::loadEnds3d(int id) const {
    const Load& load = loads_.at(id);
    if (load.node) return {point3d(load.node), point3d(load.node)};
    return {pointOn3d(load.segments.front().element, load.segments.front().a),
            pointOn3d(load.segments.back().element, load.segments.back().b)};
}

bool StructuralModel::loadInside(int id) const {
    for (const auto& s : loads_.at(id).segments)
        if (s.a < -kCoincidence || s.b > length(s.element) + kCoincidence) return false;
    return true;
}

std::vector<std::string> StructuralModel::diagnose() const {
    std::vector<std::string> out;
    for (NodeId node : hinges_) {
        if (elementsOf(node).size() < 2) out.push_back("A rótula em " + name(node) + " não está entre dois elementos.");
        if (momentAt(node)) out.push_back("Há um momento sobre a rótula em " + name(node) + ".");
    }
    for (const auto& [id, load] : loads_) {
        if (!loadInside(id)) out.push_back("A carga C" + std::to_string(id) + " ficou fora do elemento.");
        if (load.node && elementsOf(load.node).empty())
            out.push_back("A carga C" + std::to_string(id) + " está em um nó sem elemento.");
    }
    return out;
}

void StructuralModel::scaleLoads(const std::array<double, kActions>& factors) {
    for (auto& [id, load] : loads_) {
        const double k = factors[static_cast<std::size_t>(load.action)];
        load.value *= k;
        if (load.valueEnd) *load.valueEnd *= k;
    }
}

void StructuralModel::splitLoads(ElementId left, ElementId right, NodeId node, double at) {
    for (auto& [id, load] : loads_) {
        std::vector<Segment> result;
        for (const Segment& s : load.segments) {
            if (s.element != left) {
                result.push_back(s);
            } else if (load.type != LoadType::Distributed && std::abs(s.a - at) <= kCoincidence &&
                       load.direction != LoadDirection::Local && load.offset == 0) {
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
    index_.drop();
    // Sem uma das barras, o detalhamento daquela viga deixa de valer.
    std::erase_if(details_, [&](const auto& item) {
        return std::any_of(item.second.elements.begin(), item.second.elements.end(),
                           [&](int id) { return gone.count(id) > 0; });
    });
    // Laje sem um nó de canto deixa de existir.
    std::erase_if(slabs_, [&](const auto& item) {
        return std::any_of(item.second.corners.begin(), item.second.corners.end(), [&](NodeId id) {
            return id && std::count(nodes.begin(), nodes.end(), id) > 0;
        });
    });
    std::erase_if(elevators_, [&](const auto& item) {
        return std::any_of(item.second.corners.begin(), item.second.corners.end(),
                           [&](NodeId id) { return std::count(nodes.begin(), nodes.end(), id) > 0; });
    });
    std::erase_if(stairs_, [&](const auto& item) { return std::count(nodes.begin(), nodes.end(), item.second.node) > 0; });
    std::erase_if(joints_, [&](const auto& item) { return gone.count(item.second.bar) > 0 || std::count(nodes.begin(), nodes.end(), item.second.node) > 0; });
    std::erase_if(works_, [&](const auto& item) { return item.second.node && std::count(nodes.begin(), nodes.end(), item.second.node) > 0; });
    for (NodeId id : nodes) {
        nodes_.erase(id);
        index_.drop();
        supports_.erase(id);
        std::erase_if(footings_, [&](const auto& item) { return item.second.node == id; });
        facings_.erase(id);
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
bool StructuralModel::insertFacing(NodeId node, Facing facing) {
    if (!supports_.count(node)) return false;
    const Support s = supports_.at(node);
    // Com uma só translação travada, o desenho tem de concordar com ela.
    const bool sideways = facing == Facing::Left || facing == Facing::Right;
    if (s.ux != s.uy && sideways != s.ux) return false;
    return facings_.emplace(node, facing).second;
}
bool StructuralModel::insertHinge(NodeId node) { return nodes_.count(node) && hinges_.insert(node).second; }
bool StructuralModel::insertLoad(const Load& l) { return l.id > 0 && loads_.emplace(l.id, l).second; }
}
