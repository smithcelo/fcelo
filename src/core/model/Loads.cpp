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
    if (s == Support{}) supports_.erase(node);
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

std::optional<std::string> StructuralModel::place(Load& load, Point from, Point to) const {
    load.node = 0;
    load.segments.clear();
    if (!std::isfinite(from.x) || !std::isfinite(from.y) || !std::isfinite(to.x) || !std::isfinite(to.y))
        return "Coordenada inválida.";
    if (load.type != LoadType::Distributed) {
        NodeId node = 0;
        // As cargas do desenho 2D ficam no plano Y = 0.
        for (const auto& [id, n] : nodes_)
            if (std::hypot(n.x - from.x, n.y - from.y) <= kCoincidence && std::abs(n.depth) <= kCoincidence &&
                !elementsOf(id).empty())
                node = id;
        if (node) {
            if (load.type == LoadType::PointMoment && hinges_.count(node))
                return "Momento sobre uma rótula não é permitido; aplique-o ao lado dela.";
            // Direção local ou excentricidade dependem da barra: a carga fica nela.
            const bool needsElement = load.type == LoadType::PointForce &&
                                      (load.direction == LoadDirection::Local || load.offset != 0);
            if (!needsElement) {
                load.node = node;
                return std::nullopt;
            }
            const ElementId host = elementsOf(node).front();
            const double s = elements_.at(host).start == node ? 0 : length(host);
            load.segments.push_back({host, s, s});
            return std::nullopt;
        }
        const auto host = elementContaining(from.x, from.y);
        if (!host) return "Não há viga nesta posição.";
        const Point a = position(elements_.at(*host).start);
        const double s = std::hypot(from.x - a.x, from.y - a.y);
        load.segments.push_back({*host, s, s});
        return std::nullopt;
    }
    // O início é sempre o ponto da esquerda (ou de baixo), como nas barras.
    const bool vertical = std::abs(from.x - to.x) <= kCoincidence;
    if (vertical ? from.y > to.y : from.x > to.x) {
        std::swap(from, to);
        if (load.valueEnd) std::swap(load.value, *load.valueEnd);
    }
    const double total = std::hypot(to.x - from.x, to.y - from.y);
    if (total <= kCoincidence) return "A carga distribuída precisa de um comprimento.";
    const Point d{(to.x - from.x) / total, (to.y - from.y) / total};
    std::vector<std::pair<double, Segment>> found;
    double covered = 0;
    for (const auto& [id, e] : elements_) {
        if (std::abs(nodes_.at(e.start).depth) > kCoincidence || std::abs(nodes_.at(e.end).depth) > kCoincidence)
            continue;
        const Point a = position(e.start), b = position(e.end);
        const auto off = [&](Point p) { return std::abs(-(p.x - from.x) * d.y + (p.y - from.y) * d.x); };
        if (off(a) > 10 * kCoincidence || off(b) > 10 * kCoincidence) continue;
        const double start = (a.x - from.x) * d.x + (a.y - from.y) * d.y;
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
    if (load.type == LoadType::PointMoment) load.direction = LoadDirection::Y;
}
}

std::optional<std::string> StructuralModel::addLoad(const Load& spec, Point a, Point b, int* created) {
    Load load = spec;
    load.id = loads_.empty() ? 1 : loads_.rbegin()->first + 1;
    normalize(load);
    if (const auto error = checkValues(load)) return error;
    if (const auto error = place(load, a, b)) return error;
    loads_[load.id] = load;
    if (created) *created = load.id;
    return std::nullopt;
}

std::optional<std::string> StructuralModel::moveLoad(int id, Point a, Point b) {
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
        const auto [a, b] = loadEnds(load.id);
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
    // Sem uma das barras, o detalhamento daquela viga deixa de valer.
    std::erase_if(details_, [&](const auto& item) {
        return std::any_of(item.second.elements.begin(), item.second.elements.end(),
                           [&](int id) { return gone.count(id) > 0; });
    });
    for (NodeId id : nodes) {
        nodes_.erase(id);
        supports_.erase(id);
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
