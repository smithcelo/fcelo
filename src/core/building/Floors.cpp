#include "core/building/Floors.h"
#include "core/model/Fragment.h"
#include "core/slabs/Slabs.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

namespace viga::building {
using model::Element;
using model::ElementId;
using model::Load;
using model::NodeId;
using model::PlanPoint;
using model::Point3;
using model::Slab;
using model::StructuralModel;

namespace {
constexpr double kLevel = 1e-4;  // cotas mais próximas que isto são o mesmo piso
using Spot = std::array<long long, 2>;
using BarKey = std::array<Spot, 2>;
Spot spot(double x, double y) { return {std::llround(x * 1e5), std::llround(y * 1e5)}; }

// O conteúdo de um piso, só com posições em planta: dá para comparar um piso com outro e somar mudanças.
struct Bar {
    PlanPoint a{}, b{};
    Element properties;  // sem número, nós, grupos nem vínculo
    std::vector<int> groups;
    bool operator==(const Bar& o) const { return properties == o.properties; }
};
struct Weight {
    Load spec;
    PlanPoint a{}, b{};
};
struct Plate {
    std::vector<PlanPoint> corners;  // os quatro, ou só o de referência
    Slab properties;
    std::vector<int> groups;
    bool operator==(const Plate& o) const { return properties == o.properties; }
};
struct Detailing {
    std::vector<BarKey> bars;
    concrete::BeamDetail properties;
    bool operator==(const Detailing& o) const { return properties == o.properties; }
};
struct Content {
    std::map<BarKey, Bar> bars;
    std::map<std::string, Plate> plates;
    std::map<std::string, std::pair<int, Weight>> loads;  // quantas iguais
    std::map<std::vector<BarKey>, Detailing> details;
    std::map<Spot, bool> hinges;
    bool nothing() const { return bars.empty() && plates.empty(); }
};

std::string text(double v) {
    char out[40];
    std::snprintf(out, sizeof out, "%.7g;", std::abs(v) < 1e-9 ? 0.0 : v);
    return out;
}
std::string text(const Spot& s) { return std::to_string(s[0]) + "," + std::to_string(s[1]) + ";"; }

std::string keyOf(const Weight& w) {
    const Load& l = w.spec;
    return text(spot(w.a[0], w.a[1])) + text(spot(w.b[0], w.b[1])) + std::to_string(int(l.type)) + ";" + std::to_string(int(l.direction)) + ";" +
           std::to_string(int(l.axis)) + ";" + std::to_string(int(l.action)) + ";" + std::to_string(int(l.origin)) + ";" + text(l.value) + text(l.endValue()) +
           text(l.offset) + l.wall.name + ";" + text(l.wall.height) + text(l.wall.openings);
}

bool at(const StructuralModel& m, NodeId node, double z) { return std::abs(m.point3d(node).z - z) < kLevel; }
bool belongs(const StructuralModel& m, const Element& e, double z) { return at(m, e.start, z) && at(m, e.end, z); }

BarKey keyOf(const StructuralModel& m, const Element& e) {
    const auto a = m.point3d(e.start), b = m.point3d(e.end);
    return {spot(a.x, a.y), spot(b.x, b.y)};
}

std::map<BarKey, ElementId> barsAt(const StructuralModel& m, double z) {
    std::map<BarKey, ElementId> out;
    for (const auto& [id, e] : m.elements())
        if (belongs(m, e, z)) out[keyOf(m, e)] = id;
    return out;
}

std::string plateKey(const StructuralModel& m, const Slab& s, Plate& plate) {
    std::string key;
    std::vector<Spot> spots;
    for (std::size_t i = 0; i < (s.freeform() ? 1u : 4u); ++i) {
        const auto p = m.point3d(s.corners[i]);
        plate.corners.push_back({p.x, p.y});
        spots.push_back(spot(p.x, p.y));
    }
    std::sort(spots.begin(), spots.end());
    for (const auto& p : spots) key += text(p);
    for (const auto& p : s.outline) key += text(spot(p[0], p[1]));
    return key;
}

Content read(const StructuralModel& m, double z, bool details) {
    Content out;
    model::Selection chosen;
    std::map<ElementId, BarKey> keys;
    for (const auto& [id, e] : m.elements()) {
        if (!belongs(m, e, z)) continue;
        Bar bar;
        const auto a = m.point3d(e.start), b = m.point3d(e.end);
        bar.a = {a.x, a.y}, bar.b = {b.x, b.y};
        bar.properties = e;
        bar.properties.id = 0, bar.properties.start = bar.properties.end = 0, bar.properties.follow = false;
        bar.groups = model::groupsOf(e);
        model::clearGroups(bar.properties);
        keys[id] = keyOf(m, e);
        out.bars[keys[id]] = std::move(bar);
        chosen.elements.insert(id);
        for (NodeId node : {e.start, e.end}) {
            if (m.hinges().count(node)) out.hinges[spot(m.point3d(node).x, m.point3d(node).y)] = true;
        }
    }
    for (const auto& [id, s] : m.slabs()) {
        if (!at(m, s.corners[0], z)) continue;
        Plate plate;
        plate.properties = s;
        plate.properties.id = 0, plate.properties.corners = {};
        plate.groups = model::groupsOf(s);
        model::clearGroups(plate.properties);
        const auto key = plateKey(m, s, plate);
        out.plates[key] = std::move(plate);
    }
    // As cargas de barras vizinhas voltam a ser uma só, como ao copiar.
    for (const auto& load : model::copyFragment(m, chosen).loads) {
        if (load.spec.origin == model::LoadOrigin::Wind || model::isWind(load.spec.action)) continue;
        for (const auto& part : load.parts) {
            Weight w{load.spec, {part.a.x, part.a.y}, {part.b.x, part.b.y}};
            w.spec.value = part.first;
            if (w.spec.type == model::LoadType::Distributed && std::abs(part.first - part.last) > 1e-9 * std::max(1.0, std::abs(part.first))) w.spec.valueEnd = part.last;
            else w.spec.valueEnd.reset();
            auto& slot = out.loads[keyOf(w)];
            ++slot.first, slot.second = std::move(w);
        }
    }
    if (details)
        for (const auto& [id, d] : m.details()) {
            if (d.column || !std::all_of(d.elements.begin(), d.elements.end(), [&](int e) { return keys.count(e) > 0; })) continue;
            Detailing item;
            for (int e : d.elements) item.bars.push_back(keys.at(e));
            std::sort(item.bars.begin(), item.bars.end());
            item.properties = d;
            item.properties.id = 0, item.properties.elements.clear();
            out.details[item.bars] = std::move(item);
        }
    return out;
}

FloorChange compare(const Content& have, const Content& want) {
    FloorChange c;
    const auto count = [](const auto& a, const auto& b, int& added, int& removed, int* changed) {
        for (const auto& [key, item] : b)
            if (const auto found = a.find(key); found == a.end()) ++added;
            else if (changed && !(found->second == item)) ++*changed;
        for (const auto& [key, item] : a)
            if (!b.count(key)) ++removed;
    };
    count(have.bars, want.bars, c.beamsAdded, c.beamsRemoved, &c.beamsChanged);
    count(have.plates, want.plates, c.slabsAdded, c.slabsRemoved, &c.slabsChanged);
    for (const auto& [key, item] : want.loads) {
        const auto found = have.loads.find(key);
        c.loadsAdded += std::max(0, item.first - (found == have.loads.end() ? 0 : found->second.first));
    }
    for (const auto& [key, item] : have.loads) {
        const auto found = want.loads.find(key);
        c.loadsRemoved += std::max(0, item.first - (found == want.loads.end() ? 0 : found->second.first));
    }
    int added = 0, removed = 0, changed = 0;
    count(have.details, want.details, added, removed, &changed);
    c.details = added + removed + changed;
    if (have.hinges != want.hinges) ++c.beamsChanged;
    return c;
}

std::string metres(double z) {
    char out[32];
    std::snprintf(out, sizeof out, "%.2f", z);
    std::string s = out;
    std::replace(s.begin(), s.end(), '.', ',');
    return s;
}

// O piso z passa a ter o conteúdo pedido.
void write(StructuralModel& m, double z, const Content& want, bool details, std::vector<std::string>& problems) {
    const auto complain = [&](const std::string& what) {
        const std::string all = "Piso " + metres(z) + ": " + what;
        if (std::find(problems.begin(), problems.end(), all) == problems.end()) problems.push_back(all);
    };
    const auto nodeAt = [&](PlanPoint p) { return m.nodeAtPoint({p[0], p[1], z}).value_or(0); };
    const auto make = [&](PlanPoint p) -> NodeId {
        if (const NodeId node = nodeAt(p)) return node;
        NodeId created = 0;
        if (const auto error = m.addNode3d({p[0], p[1], z}, true, &created)) complain(*error);
        return created;
    };
    // Primeiro os nós: uma viga que ganhou um nó no meio é dividida, e guarda cargas e detalhamento.
    for (const auto& [key, bar] : want.bars) make(bar.a), make(bar.b);
    for (const auto& [key, plate] : want.plates)
        for (const auto& p : plate.corners) make(p);
    std::vector<ElementId> extra;
    std::set<NodeId> loose;
    for (const auto& [key, id] : barsAt(m, z))
        if (!want.bars.count(key)) {
            extra.push_back(id);
            loose.insert(m.elements().at(id).start), loose.insert(m.elements().at(id).end);
        }
    std::vector<int> plates;
    for (const auto& [id, s] : m.slabs()) {
        Plate shape;
        if (at(m, s.corners[0], z) && !want.plates.count(plateKey(m, s, shape))) plates.push_back(id);
    }
    for (int id : plates) m.removeSlab(id);
    if (!extra.empty()) m.remove({}, extra);

    auto have = barsAt(m, z);
    for (const auto& [key, bar] : want.bars) {
        auto found = have.find(key);
        const Element& p = bar.properties;
        if (found == have.end()) {
            ElementId id = 0;
            const NodeId a = nodeAt(bar.a), b = nodeAt(bar.b);
            if (const auto error = a && b ? m.addElement(a, b, &id) : std::optional<std::string>("falta um nó")) {
                complain("uma viga não pôde ser repetida (" + *error + ")");
                continue;
            }
            found = have.emplace(key, id).first;
            for (int group : bar.groups) m.joinGroup({id}, group);
        }
        const ElementId id = found->second;
        const Element own = m.elements().at(id);
        if (own.material != p.material || own.section != p.section)
            m.assign({id}, p.material ? std::optional(p.material) : std::nullopt, p.section ? std::optional(p.section) : std::nullopt);
        if (own.releaseStart != p.releaseStart || own.releaseEnd != p.releaseEnd) m.setReleases(id, p.releaseStart, p.releaseEnd);
        if (own.springStart != p.springStart) m.setSpring(id, true, p.springStart);
        if (own.springEnd != p.springEnd) m.setSpring(id, false, p.springEnd);
        if (own.roll != p.roll) m.setRoll(id, p.roll);
        if (!(own.steel == p.steel)) m.setSteelRules(id, p.steel);
        for (const NodeId node : {own.start, own.end}) {
            const auto at3 = m.point3d(node);
            const bool hinge = want.hinges.count(spot(at3.x, at3.y)) > 0;
            if (hinge != (m.hinges().count(node) > 0))
                if (const auto error = m.setHinge(node, hinge)) complain(*error);
        }
    }

    for (const auto& [key, plate] : want.plates) {
        Slab slab = plate.properties;
        bool found = false;
        for (const auto& [id, s] : m.slabs()) {
            Plate shape;
            if (!at(m, s.corners[0], z) || plateKey(m, s, shape) != key) continue;
            slab.id = id, slab.corners = s.corners, model::copyGroups(slab, s);
            found = true;
            break;
        }
        if (!found) {
            for (int group : plate.groups)
                if (m.groups().count(group)) model::join(slab, group);
            for (std::size_t i = 0; i < plate.corners.size(); ++i) slab.corners[i] = nodeAt(plate.corners[i]);
        }
        if (found && m.slabs().at(slab.id) == slab) continue;
        if (const auto error = m.putSlab(slab)) complain("uma laje não pôde ser repetida (" + *error + ")");
    }

    // Cargas: só mexe se houver diferença.
    if (const auto now = read(m, z, false); !std::equal(now.loads.begin(), now.loads.end(), want.loads.begin(), want.loads.end(),
                                                        [](const auto& a, const auto& b) { return a.first == b.first && a.second.first == b.second.first; })) {
        std::set<ElementId> bars;
        std::set<NodeId> nodes;
        for (const auto& [key, id] : barsAt(m, z)) bars.insert(id), nodes.insert(m.elements().at(id).start), nodes.insert(m.elements().at(id).end);
        std::vector<int> old;
        for (const auto& [id, l] : m.loads()) {
            if (l.origin == model::LoadOrigin::Wind || model::isWind(l.action)) continue;
            if (l.node ? nodes.count(l.node) > 0 : std::any_of(l.segments.begin(), l.segments.end(), [&](const auto& s) { return bars.count(s.element) > 0; })) old.push_back(id);
        }
        m.remove({}, {}, old);
        for (const auto& [key, item] : want.loads)
            for (int k = 0; k < item.first; ++k)
                if (const auto error = m.addLoad3d(item.second.spec, {item.second.a[0], item.second.a[1], z}, {item.second.b[0], item.second.b[1], z}))
                    complain("uma carga não pôde ser repetida (" + *error + ")");
    }

    // Nó que só servia às vigas que saíram.
    std::vector<NodeId> orphans;
    for (NodeId node : loose) {
        if (!m.nodes().count(node) || !m.elementsOf(node).empty() || m.supports().count(node)) continue;
        const bool used = std::any_of(m.slabs().begin(), m.slabs().end(), [&](const auto& s) { return std::count(s.second.corners.begin(), s.second.corners.end(), node) > 0; }) ||
                          std::any_of(m.elevators().begin(), m.elevators().end(), [&](const auto& e) { return std::count(e.second.corners.begin(), e.second.corners.end(), node) > 0; }) ||
                          std::any_of(m.stairs().begin(), m.stairs().end(), [&](const auto& s) { return s.second.node == node; }) ||
                          std::any_of(m.works().begin(), m.works().end(), [&](const auto& w) { return w.second.node == node; });
        if (!used) orphans.push_back(node);
    }
    if (!orphans.empty()) m.remove(orphans, {});

    if (!details) return;
    have = barsAt(m, z);
    const auto now = read(m, z, true);
    for (const auto& [bars, item] : now.details)
        if (!want.details.count(bars)) m.removeDetail(m.detailOf(have.at(bars.front())));
    for (const auto& [bars, item] : want.details) {
        const auto found = now.details.find(bars);
        if (found != now.details.end() && found->second == item) continue;
        concrete::BeamDetail d = item.properties;
        for (const auto& key : bars)
            if (have.count(key)) d.elements.push_back(have.at(key));
        if (d.elements.size() != bars.size()) continue;
        if (found != now.details.end()) d.id = m.detailOf(d.elements.front());
        m.setDetail(d);
    }
}

// O que mudou de "from" para "to" passa a valer também em "sum". Na mesma viga mexida em dois pisos,
// fica a maior seção.
void add(const StructuralModel& m, const Content& from, const Content& to, const Content& start, Content& sum) {
    const auto merge = [](const auto& a, const auto& b, auto& out, const auto& choose) {
        for (const auto& [key, item] : a)
            if (!b.count(key)) out.erase(key);
        for (const auto& [key, item] : b) {
            const auto old = a.find(key);
            if (old != a.end() && old->second == item) continue;
            choose(key, item, out);
        }
    };
    const auto put = [](const auto& key, const auto& item, auto& out) { out.insert_or_assign(key, item); };
    merge(from.bars, to.bars, sum.bars, [&](const BarKey& key, const Bar& bar, auto& out) {
        const auto first = start.bars.find(key);
        const auto now = out.find(key);
        if (now != out.end() && first != start.bars.end() && !(now->second == first->second) && now->second.properties.section != bar.properties.section) {
            const auto size = [&](int section) {
                const auto s = m.sections().find(section);
                return s == m.sections().end() ? std::array{0.0, 0.0} : std::array{s->second.area, s->second.inertia};
            };
            if (size(now->second.properties.section) >= size(bar.properties.section)) return;
        }
        out.insert_or_assign(key, bar);
    });
    merge(from.plates, to.plates, sum.plates, put);
    merge(from.details, to.details, sum.details, put);
    merge(from.hinges, to.hinges, sum.hinges, put);
    std::set<std::string> keys;
    for (const auto& [key, item] : from.loads) keys.insert(key);
    for (const auto& [key, item] : to.loads) keys.insert(key);
    for (const auto& key : keys) {
        const auto a = from.loads.find(key), b = to.loads.find(key);
        const int step = (b == to.loads.end() ? 0 : b->second.first) - (a == from.loads.end() ? 0 : a->second.first);
        if (!step) continue;
        // A mesma mudança feita em vários pisos de uma vez conta uma só.
        const auto s = start.loads.find(key);
        const auto n = sum.loads.find(key);
        const int moved = (n == sum.loads.end() ? 0 : n->second.first) - (s == start.loads.end() ? 0 : s->second.first);
        if (step > 0 ? moved >= step : moved <= step) continue;
        auto& slot = sum.loads[key];
        slot.first += step - moved;
        if (b != to.loads.end()) slot.second = b->second.second;
        if (slot.first <= 0) sum.loads.erase(key);
    }
}

// Nó arrastado num piso: o par dele nos outros vai junto, para as vigas continuarem as mesmas.
void moveTwins(const StructuralModel& before, StructuralModel& next, const model::FloorType& type, std::vector<std::string>& problems) {
    struct Move { Point3 from, by; double level; };
    std::vector<Move> moves;
    for (double z : type.levels)
        for (const auto& [id, n] : before.nodes()) {
            if (!at(before, id, z) || !next.nodes().count(id)) continue;
            const auto a = before.point3d(id), b = next.point3d(id);
            if (std::hypot(b.x - a.x, b.y - a.y, b.z - a.z) > model::kCoincidence) moves.push_back({a, {b.x - a.x, b.y - a.y, b.z - a.z}, z});
        }
    for (const auto& move : moves)
        for (double z : type.levels) {
            if (std::abs(z - move.level) < kLevel) continue;
            const auto twin = before.nodeAtPoint({move.from.x, move.from.y, z});
            if (!twin || !next.nodes().count(*twin) || !(next.point3d(*twin) == before.point3d(*twin))) continue;
            if (const auto error = next.moveNode3d(*twin, {move.from.x + move.by.x, move.from.y + move.by.y, z + move.by.z}))
                problems.push_back("Piso " + metres(z) + ": o nó não pôde ir junto (" + *error + ")");
        }
}
}

std::vector<FloorInfo> floors(const StructuralModel& m) {
    std::map<long long, FloorInfo> all;
    const auto floor = [&](double z) -> FloorInfo& {
        auto& f = all[std::llround(z / kLevel)];
        f.z = z;
        return f;
    };
    for (const auto& [id, e] : m.elements())
        if (m.level(id)) ++floor(m.point3d(e.start).z).beams;
    for (const auto& [id, s] : m.slabs()) ++floor(m.point3d(s.corners[0]).z).slabs;
    std::vector<FloorInfo> out;
    for (auto& [key, f] : all) {
        for (const auto& [id, load] : read(m, f.z, false).loads) f.loads += load.first;
        for (const auto& [id, type] : m.floorTypes())
            for (double z : type.levels)
                if (std::abs(z - f.z) < kLevel) f.type = id;
        out.push_back(f);
    }
    return out;
}

FloorChange difference(const StructuralModel& m, double from, double to) { return compare(read(m, to, true), read(m, from, true)); }

FloorChange copyFloor(StructuralModel& m, double from, double to, std::vector<std::string>& problems) {
    const auto want = read(m, from, true);
    const auto change = compare(read(m, to, true), want);
    if (change.any()) write(m, to, want, true, problems);
    return change;
}

Synced syncFloors(const StructuralModel& before, StructuralModel& next) {
    Synced out;
    const auto types = next.floorTypes();
    for (const auto& [id, given] : types) {
        const auto old = before.floorTypes().find(id);
        if (old == before.floorTypes().end()) continue;  // acabou de ser criado, já com os pisos iguais
        auto type = given;
        // Só os pisos que já eram do tipo têm um "antes" para comparar.
        const auto was = [&](double z) {
            return std::any_of(old->second.levels.begin(), old->second.levels.end(), [&](double o) { return std::abs(o - z) < kLevel; });
        };
        moveTwins(before, next, old->second, out.problems);
        std::vector<double> kept;
        for (double z : type.levels) {
            if (read(next, z, false).nothing()) {
                // Um nó levado para outra cota pode ter levado o piso inteiro.
                out.notes.push_back("O piso " + metres(z) + " ficou vazio e saiu de \"" + type.name + "\".");
                continue;
            }
            kept.push_back(z);
        }
        if (kept.size() != type.levels.size()) {
            type.levels = kept;
            if (type.levels.size() < 2) {
                next.removeFloorType(id);
                out.notes.push_back("\"" + type.name + "\" ficou com um piso só e foi desfeito.");
                continue;
            }
            next.putFloorType(type);
        }
        std::vector<std::pair<Content, Content>> states;
        for (double z : type.levels) states.push_back({was(z) ? read(before, z, type.sameSteel) : read(next, z, type.sameSteel), read(next, z, type.sameSteel)});
        const auto moved = [&](const auto& s) { return compare(s.first, s.second).any(); };
        const auto first = std::find_if(states.begin(), states.end(), moved);
        if (first == states.end()) continue;
        const Content start = first->first;
        Content sum = first->second;
        for (auto it = std::next(first); it != states.end(); ++it)
            if (moved(*it)) add(next, it->first, it->second, start, sum);
        for (std::size_t i = 0; i < states.size(); ++i) {
            if (!compare(states[i].second, sum).any()) continue;
            write(next, type.levels[i], sum, type.sameSteel, out.problems);
            ++out.floors;
        }
    }
    return out;
}

std::vector<Twin> twins(const StructuralModel& m, const std::vector<ElementId>& bars, bool steelOnly) {
    std::vector<Twin> out;
    if (bars.empty() || m.floorTypes().empty()) return out;
    for (ElementId id : bars)
        if (!m.elements().count(id) || !m.level(id)) return out;
    const double z = m.point3d(m.elements().at(bars.front()).start).z;
    for (const auto& [id, type] : m.floorTypes()) {
        if ((steelOnly && !type.sameSteel) || std::none_of(type.levels.begin(), type.levels.end(), [&](double l) { return std::abs(l - z) < kLevel; })) continue;
        for (double level : type.levels) {
            if (std::abs(level - z) < kLevel) continue;
            const auto there = barsAt(m, level);
            Twin twin{level, {}};
            for (ElementId bar : bars)
                if (const auto found = there.find(keyOf(m, m.elements().at(bar))); found != there.end()) twin.bars.push_back(found->second);
            if (twin.bars.size() == bars.size()) out.push_back(std::move(twin));
        }
    }
    return out;
}
}
