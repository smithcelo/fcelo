#include "core/steel/Member.h"

#include "core/materials/Material.h"
#include "core/slabs/Slabs.h"
#include "core/solver/Spatial.h"
#include "core/steel/Bracing.h"
#include "core/steel/ColdFormed.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

namespace viga::metal {
namespace {
using model::ElementId;
using model::NodeId;
using model::Point3;
using model::StructuralModel;

constexpr double kDensity = 7850;
double dot(const Point3& a, const Point3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

std::string decimal(double v, int places) {
    char text[64];
    std::snprintf(text, sizeof text, "%.*f", places, v);
    std::string out = text;
    std::replace(out.begin(), out.end(), '.', ',');
    return out;
}

NodeId other(const model::Element& e, NodeId node) { return e.start == node ? e.end : e.start; }

Point3 towards(const StructuralModel& m, ElementId id, NodeId from) {
    const auto& e = m.elements().at(id);
    const auto a = m.point3d(from), b = m.point3d(other(e, from));
    const double l = std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y) + (b.z - a.z) * (b.z - a.z));
    return {(b.x - a.x) / l, (b.y - a.y) / l, (b.z - a.z) / l};
}

// Barras em cada nó: procurar no modelo a cada pergunta seria lento num prédio.
using Joints = std::map<NodeId, std::vector<ElementId>>;
Joints jointsOf(const StructuralModel& m) {
    Joints out;
    for (const auto& [id, e] : m.elements()) out[e.start].push_back(id), out[e.end].push_back(id);
    return out;
}

bool sameBar(const StructuralModel& m, ElementId a, ElementId b, NodeId node) {
    const auto &p = m.elements().at(a), &q = m.elements().at(b);
    if (p.section != q.section || p.material != q.material || std::abs(p.roll - q.roll) > 1e-9 || !(p.steel == q.steel)) return false;
    if ((p.start == node ? p.releaseStart : p.releaseEnd) || (q.start == node ? q.releaseStart : q.releaseEnd)) return false;
    return !m.hinges().count(node) && dot(towards(m, a, node), towards(m, b, node)) < -1 + 1e-6;
}

std::vector<std::vector<int>> membersOf(const StructuralModel& m, const Joints& joints) {
    std::vector<std::vector<int>> out;
    std::set<ElementId> used;
    for (const auto& [id, e] : m.elements()) {
        if (used.count(id) || !isSteel(m, id)) continue;
        used.insert(id);
        std::vector<int> line{id};
        for (bool forward : {false, true}) {
            NodeId at = forward ? e.end : e.start;
            for (ElementId from = id;;) {
                ElementId next = 0;
                for (ElementId candidate : joints.at(at))
                    if (candidate != from && !used.count(candidate) && sameBar(m, from, candidate, at)) next = candidate;
                if (!next) break;
                used.insert(next);
                line.insert(forward ? line.end() : line.begin(), next);
                at = other(m.elements().at(next), at), from = next;
            }
        }
        out.push_back(std::move(line));
    }
    return out;
}

// Um esforço ao longo da barra inteira, seja a análise plana ou espacial.
struct Forces {
    double n = 0, vy = 0, vz = 0, t = 0, my = 0, mx = 0;
};
Forces read(const solver::Piece& p, double s) { return {p.axial(s), p.shear(s), 0, 0, 0, p.moment(s)}; }
Forces read(const solver::Piece3d& p, double s) {
    using solver::Effort;
    return {p.at(Effort::Axial, s), p.at(Effort::ShearY, s), p.at(Effort::ShearZ, s), p.at(Effort::Torsion, s), p.at(Effort::MomentY, s), p.at(Effort::MomentZ, s)};
}

struct Station {
    double at = 0;  // do começo da linha
    Forces f;
};

struct Line {
    std::vector<int> elements;
    std::vector<double> offset;     // onde cada elemento começa
    std::vector<char> reversed;
    std::vector<NodeId> nodes;
    std::vector<double> places;     // dos nós
    double length = 0;
    std::vector<double> strong, weak;  // nós que travam contra a flambagem em torno de x e de y
    bool freeStart = false, freeEnd = false;
    bool slab = false;
    bool beside = false;        // no quadro de um X só à tração
    bool holds = false;         // escora que segura pilares
    bool girts = false;         // pilar com longarinas, que não contam como travamento
    SlabOver over;              // só se a viga é mista
    std::vector<Stage> stages;  // idem, ao longo da linha
};

Line lineOf(const StructuralModel& m, const Joints& joints, const std::vector<int>& elements, const std::vector<slabs::Region>& regions, const std::vector<double>& levels,
            const Stages* stages) {
    Line out;
    out.elements = elements;
    const auto& first = m.elements().at(elements.front());
    NodeId at = first.start;
    if (elements.size() > 1) {
        const auto& second = m.elements().at(elements[1]);
        if (first.start == second.start || first.start == second.end) at = first.end;
    }
    out.nodes.push_back(at), out.places.push_back(0);
    for (int id : elements) {
        const auto& e = m.elements().at(id);
        out.offset.push_back(out.length), out.reversed.push_back(e.start != at);
        out.length += m.length(id), at = other(e, at);
        out.nodes.push_back(at), out.places.push_back(out.length);
    }
    const auto axes = solver::localAxes(m, elements.front());
    const std::set<int> own(elements.begin(), elements.end());
    const bool planar = !m.spatial();
    const auto leads = [](const Point3& axis, const Point3& u) { return std::abs(dot(axis, u)) > 0.3; };
    const auto loose = [&](NodeId node) { return !m.supports().count(node) && joints.at(node).size() == 1; };
    std::set<NodeId> underSlab;
    for (std::size_t i = 0; i < out.nodes.size(); ++i) {
        const NodeId node = out.nodes[i];
        const bool end = i == 0 || i + 1 == out.nodes.size();
        bool strong = false, weak = false;
        if (end) {
            const bool free = loose(node);
            (i == 0 ? out.freeStart : out.freeEnd) = free;
            strong = weak = !free;
        } else {
            if (const auto s = m.supports().find(node); s != m.supports().end()) {
                const bool held[] = {s->second.ux, planar || s->second.ud, s->second.uy};
                const auto holds = [&](const Point3& axis) {
                    const double c[] = {axis.x, axis.y, axis.z};
                    for (int k = 0; k < 3; ++k)
                        if (std::abs(c[k]) > 0.3 && !held[k]) return false;
                    return true;
                };
                strong = holds(axes.y), weak = holds(axes.z);
            }
            for (ElementId id : joints.at(node)) {
                if (own.count(id) || loose(other(m.elements().at(id), node))) continue;
                // Longarina presa na mesa de fora não segura o pilar: nada impede todos eles de irem juntos, nem a mesa de dentro de girar.
                if (std::abs(axes.x.z) > 0.7 && m.elements().at(id).steel.sheeted) {
                    out.girts = true;
                    continue;
                }
                const auto u = towards(m, id, node);
                strong = strong || leads(axes.y, u), weak = weak || leads(axes.z, u);
            }
            // Piso de laje no nó: segura na horizontal.
            const auto p = m.point3d(node);
            for (std::size_t k = 0; k < regions.size(); ++k) {
                if (std::abs(levels[k] - p.z) > 1e-3) continue;
                const auto b = regions[k].box();
                if (p.x < b.x0 - 1e-6 || p.x > b.x1 + 1e-6 || p.y < b.y0 - 1e-6 || p.y > b.y1 + 1e-6) continue;
                strong = strong || std::abs(axes.y.z) < 0.7, weak = weak || std::abs(axes.z.z) < 0.7;
            }
        }
        if (strong) out.strong.push_back(out.places[i]);
        if (weak) out.weak.push_back(out.places[i]);
    }
    // Laje em cima de todos os trechos: a mesa de cima não tomba.
    if (std::abs(axes.x.z) < 1e-6 && axes.y.z > 0.99) {
        out.slab = true;
        for (int id : elements) {
            const auto p = m.pointOn3d(id, m.length(id) / 2);
            bool covered = false;
            for (std::size_t k = 0; k < regions.size() && !covered; ++k)
                if (std::abs(levels[k] - p.z) < 1e-3)
                    for (double side : {-0.02, 0.02}) covered = covered || regions[k].contains(p.x - axes.x.y * side, p.y + axes.x.x * side);
            out.slab = out.slab && covered;
        }
    }
    if (first.steel.composite.on) {
        if (std::abs(axes.x.z) > 1e-6 || axes.y.z < 0.99) out.over.error = "a viga precisa estar deitada e de pé, sem giro";
        else out.over = slabOver(m, elements, out.length);
        if (stages && !stages->error.empty()) out.over.error = stages->error;
        for (std::size_t i = 0; stages && i < elements.size(); ++i) {
            const auto found = stages->bars.find(elements[i]);
            if (found == stages->bars.end()) continue;
            const double size = m.length(elements[i]);
            auto own = found->second;
            for (auto& s : own) s.at = out.offset[i] + (out.reversed[i] ? size - s.at : s.at);
            if (out.reversed[i]) std::reverse(own.begin(), own.end());
            out.stages.insert(out.stages.end(), own.begin(), own.end());
        }
    }
    return out;
}

// Trecho sem travamento em que está uma posição.
struct Segment {
    double from = 0, to = 0;
    bool free = false;  // uma ponta solta
    double length() const { return to - from; }
};
std::vector<Segment> segmentsOf(const std::vector<double>& braces, double length) {
    std::vector<double> cuts = braces;
    if (cuts.empty() || cuts.front() > 1e-9) cuts.insert(cuts.begin(), 0);
    if (cuts.back() < length - 1e-9) cuts.push_back(length);
    std::vector<Segment> out;
    const auto braced = [&](double at) { return std::any_of(braces.begin(), braces.end(), [at](double b) { return std::abs(b - at) < 1e-9; }); };
    for (std::size_t i = 0; i + 1 < cuts.size(); ++i) out.push_back({cuts[i], cuts[i + 1], !braced(cuts[i]) || !braced(cuts[i + 1])});
    return out;
}
const Segment& segmentAt(const std::vector<Segment>& all, double at) {
    for (const auto& s : all)
        if (at <= s.to + 1e-9) return s;
    return all.back();
}

// Resistência à torção: tubos; nos abertos, só a parcela de Saint-Venant.
double torsionCapacity(const Profile& p, const Steel& s) {
    const double stress = 0.60 * s.fy / kGammaYield;
    if (p.family == Family::Box) {
        const double slender = (std::max(p.d, p.bf) - 3 * p.tw) / p.tw, compact = 2.45 * std::sqrt(kModulus / s.fy), elastic = 3.07 * std::sqrt(kModulus / s.fy);
        const double share = slender <= compact ? 1 : slender <= elastic ? compact / slender : compact * elastic / (slender * slender);
        return stress * share * 2 * p.tw * (p.d - p.tw) * (p.bf - p.tw);
    }
    if (p.tube) return stress * 2 * p.tw * (p.d - p.tw) * (p.bf - p.tw) * std::min(1.0, 80 * p.tw / std::max(p.d, p.bf));  // parede fina: reduzida acima de 80 t
    if (p.family == Family::Pipe) return stress * std::acos(-1.0) * (p.d - p.tw) * (p.d - p.tw) * p.tw / 2;
    return stress * p.j / std::max(p.tf, p.tw);
}

template <class R>
MemberDesign verify(const StructuralModel& m, const Line& line, const model::Section& section, const std::vector<concrete::LoadCase<R>>& cases,
                    const std::vector<std::vector<Station>>& loads, const Settings& settings, double stretch) {
    MemberDesign out;
    const auto& bar = m.elements().at(line.elements.front());
    const auto& material = m.materials().at(bar.material);
    out.elements = line.elements, out.length = line.length;
    out.name = m.elementNames(line.elements), out.section = section.name, out.sectionId = section.id, out.material = material.name;
    out.slab = line.slab;
    Steel steel = steelOf(material.strengthTension);
    if (sections::isFolded(section.shape)) steel.fu = std::min(steel.fu, 430e6);  // as chapas finas de fy 345 têm fu menor que o laminado
    out.fy = steel.fy, out.fu = steel.fu;
    const auto profile = profileOf(section);
    if (!profile) {
        out.skipped = "a seção não é um perfil que o programa verifica (I, H, U, W, tubo, cantoneira ou chapa dobrada): só a tensão é comparada";
        return out;
    }
    const Rules rules = bar.steel;
    // Z sem telha nem laje que o segure: a flexão sai inclinada, e o módulo cai.
    Profile own = *profile;
    const bool drifts = own.zed && !rules.sheeted && !line.slab && rules.lb >= 0;
    if (drifts) own.wx = own.zx = own.wxFree;
    const Profile& p = own;
    out.mass = p.area * kDensity * line.length;
    const auto strong = rules.lx > 0 ? std::vector<Segment>{{0, line.length, false}} : segmentsOf(line.strong, line.length);
    const auto weak = segmentsOf(line.weak, line.length);
    const auto lxAt = [&](double at) { return rules.lx > 0 ? rules.lx : segmentAt(strong, at).length() * (segmentAt(strong, at).free ? 2 : 1); };
    const auto lyAt = [&](double at) { return rules.ly > 0 ? rules.ly : segmentAt(weak, at).length() * (segmentAt(weak, at).free ? 2 : 1); };
    const auto lbAt = [&](double at) { return rules.lb > 0 ? rules.lb : rules.lb < 0 ? 0 : segmentAt(weak, at).length(); };

    Check pull{"Tração", 0, 0, Check::Unit::Force, 0, {}, {}, {}}, push{"Compressão", 0, 0, Check::Unit::Force, 0, {}, {}, {}};
    Check bendX{"Flexão em torno de x", 0, 0, Check::Unit::Moment, 0, {}, {}, {}}, bendY{"Flexão em torno de y", 0, 0, Check::Unit::Moment, 0, {}, {}, {}};
    Check cutY{"Cortante na alma", 0, 0, Check::Unit::Force, 0, {}, {}, {}}, cutX{"Cortante nas mesas", 0, 0, Check::Unit::Force, 0, {}, {}, {}};
    Check twist{"Torção", 0, 0, Check::Unit::Moment, 0, {}, {}, {}}, both{"Esforços combinados", 0, 1, Check::Unit::Plain, 0, {}, {}, {}};
    Check cutBent{"Momento com cortante", 0, 1, Check::Unit::Plain, 0, {}, "alma com as duas tensões juntas", {}};
    const bool folded = p.family == Family::Folded, closed = p.family == Family::Box || p.family == Family::Pipe || p.tube;
    if (closed) cutX.name = "Cortante na largura", cutY.name = "Cortante na altura";
    if (p.family == Family::Angle) cutX.name = "Cortante na aba horizontal", cutY.name = "Cortante na aba vertical";
    std::set<std::string> errors;
    // Viga mista: os conectores e a resistência saem do maior momento positivo em cada ponto.
    std::string refused;
    if (rules.composite.on) {
        std::map<long, Demand> most;
        double ends = 0, inside = 0;
        for (const auto& stations : loads)
            for (const auto& s : stations) {
                auto& at = most[std::lround(s.at * 1e4)];
                at.at = s.at, at.moment = std::max(at.moment, s.f.mx);
                inside = std::max(inside, std::abs(s.f.mx));
                if (s.at < 1e-6 || s.at > line.length - 1e-6) ends = std::max(ends, std::abs(s.f.mx));
            }
        std::vector<Demand> demands;
        for (const auto& [key, d] : most) demands.push_back(d);
        if (!line.over.error.empty()) refused = line.over.error;
        else if (sections::isFolded(section.shape)) refused = "a conta não vale para perfil de chapa dobrada";
        else if (ends > 0.02 * inside + 1) refused = "a conta vale para viga biapoiada: libere o momento nas duas pontas";
        else {
            auto choice = designComposite(p, steel, rules.composite, line.over, line.length, demands, line.stages, settings.stages ? settings.stages->psi2 : 0.3, settings.sagRatio);
            if (choice.error.empty()) out.composite = std::move(choice.design);
            else refused = choice.error;
            for (auto& f : choice.failures) out.failures.push_back(std::move(f));
        }
        if (!refused.empty()) out.failures.push_back("Viga mista: " + refused + ". Foi verificada sem a laje.");
    }
    std::map<double, Capacity> joined;  // resistência mista em cada ponto
    const auto withSlab = [&](double at) -> const Capacity& {
        auto found = joined.find(at);
        if (found == joined.end()) {
            const auto r = momentAt(*out.composite, at);
            Capacity c;
            c.value = r.value, c.mode = r.elastic ? "viga mista, tensões elásticas" : r.neutral > 0 ? "viga mista, linha neutra no aço" : "viga mista, linha neutra na laje";
            c.steps = {{"Largura efetiva (m)", out.composite->section.width}, {"Força no concreto (N)", r.force}, {"Altura comprimida da laje (m)", r.depth}, {"Momento só do aço (N·m)", p.zx * steel.fy / kGammaYield}};
            found = joined.emplace(at, std::move(c)).first;
        }
        return found->second;
    };
    double foldedLb = 0, peak = 0;  // chapa dobrada: o tombamento em torno de y e o maior momento, para a flecha
    if (folded)
        for (const auto& s : weak) foldedLb = std::max(foldedLb, lbAt((s.from + s.to) / 2));
    const double wholeM = folded ? cold::sectionMoment(p, steel) : 0;
    // Vento para cima com a telha segurando a mesa de cima.
    const bool sheeted = folded && rules.sheeted;
    const Capacity lifted = sheeted ? cold::uplift(p, steel, false) : Capacity{}, liftedOn = sheeted ? cold::uplift(p, steel, true) : Capacity{};
    const auto pulled = tension(p, steel, rules.net), weakM = bendingWeak(p, steel, foldedLb), webV = shearStrong(p, steel), flangeV = shearWeak(p, steel);
    const double torque = torsionCapacity(p, steel);
    std::map<std::pair<double, double>, Capacity> pushed;
    double worstSlender = 0, amplified = 1;

    const auto place = [&](std::size_t c, double at) { return cases[c].name + ", a " + decimal(at, 2) + " m"; };
    const auto take = [](Check& check, double demand, const Capacity& capacity, const auto& where) {
        const double ratio = capacity.value > 0 ? demand / capacity.value : 1e9;
        if (ratio <= check.ratio) return;
        check.demand = demand, check.capacity = capacity.value, check.ratio = ratio, check.mode = capacity.mode, check.steps = capacity.steps, check.where = where();
    };
    for (std::size_t c = 0; c < loads.size(); ++c) {
        const auto& stations = loads[c];
        // Cb e resistência à flexão de cada trecho sem travamento lateral, para cada sinal do momento.
        struct Bent {
            Capacity up, down;  // mesa de cima comprimida; de baixo
        };
        std::map<double, Bent> bent;
        // Terça contínua só com apoio no meio que de fato inverte o momento: um tirante que chega não basta.
        double lowest = 0, highest = 0;
        for (const auto& s : stations) lowest = std::min(lowest, s.f.mx), highest = std::max(highest, s.f.mx);
        const auto& held = line.strong.size() > 2 && std::min(-lowest, highest) > 0.3 * std::max(-lowest, highest) ? liftedOn : lifted;
        const auto capacityAt = [&](double at, double moment) -> const Capacity& {
            const auto& segment = segmentAt(weak, at);
            auto found = bent.find(segment.from);
            if (found == bent.end()) {
                double most = 0;
                std::array<double, 3> quarter{};
                std::array<double, 3> nearest{1e30, 1e30, 1e30};
                for (const auto& s : stations) {
                    if (s.at < segment.from - 1e-9 || s.at > segment.to + 1e-9) continue;
                    most = std::max(most, std::abs(s.f.mx));
                    for (int k = 0; k < 3; ++k) {
                        const double off = std::abs(s.at - (segment.from + segment.length() * (k + 1) / 4));
                        if (off < nearest[k] - 1e-9) nearest[k] = off, quarter[k] = std::abs(s.f.mx);
                    }
                }
                // Com a distância digitada, o diagrama do trecho não é conhecido: Cb = 1. Balanço também.
                const double lb = lbAt(at), cb = segment.free || rules.lb > 0 ? 1 : momentFactor(most, quarter[0], quarter[1], quarter[2]);
                Bent both{bendingStrong(p, steel, line.slab || rules.sheeted ? 0 : lb, cb), bendingStrong(p, steel, lb, cb)};
                if (held.value > both.down.value) both.down = held;
                found = bent.emplace(segment.from, std::move(both)).first;
            }
            return moment >= 0 ? found->second.up : found->second.down;
        };
        // Efeito de segunda ordem dentro da barra (B1), quando a análise é linear.
        std::map<double, std::pair<double, double>> shape;  // Cm em torno de x e de y, por trecho
        const auto cmOf = [&](const std::vector<Segment>& segments, double at, bool x) {
            const auto& segment = segmentAt(segments, at);
            double first = 0, last = 0, lowest = 1e30, highest = -1e30, begin = 1e30, finish = -1e30;
            for (const auto& s : stations) {
                if (s.at < segment.from - 1e-9 || s.at > segment.to + 1e-9) continue;
                const double moment = x ? s.f.mx : s.f.my, shear = x ? s.f.vy : s.f.vz;
                if (s.at < begin) begin = s.at, first = moment;
                if (s.at >= finish) finish = s.at, last = moment;
                lowest = std::min(lowest, shear), highest = std::max(highest, shear);
            }
            const double large = std::max(std::abs(first), std::abs(last));
            if (segment.free || !(large > 0) || highest - lowest > 0.01 * std::max(std::abs(highest), std::abs(lowest))) return 1.0;
            return 0.6 + 0.4 * (std::abs(first) < std::abs(last) ? first / last : last / first);
        };
        for (const auto& s : stations) {
            const double lx = lxAt(s.at), ly = lyAt(s.at);
            const auto where = [&] { return place(c, s.at); };
            if (rules.tie) {
                // As duas diagonais dividiram a força no cálculo; com a comprimida fora, a outra leva tudo.
                take(pull, 2 * std::abs(s.f.n), pulled, where);
                worstSlender = std::max({worstSlender, lx / p.rx(), ly / (p.family == Family::Angle || p.zed ? std::sqrt(p.imin / p.area) : p.ry())});
                continue;
            }
            double mx = std::abs(s.f.mx), my = std::abs(s.f.my);
            const Capacity* axial = &pulled;
            if (s.f.n < -1e-6) {
                auto found = pushed.find({lx, ly});
                if (found == pushed.end()) found = pushed.emplace(std::pair{lx, ly}, compression(p, steel, lx, ly, ly, p.family == Family::Angle && !rules.centred)).first;
                axial = &found->second;
                if (!axial->error.empty()) errors.insert(axial->error);
                if (-s.f.n > 0.001 * p.area * steel.fy) {
                    const double r = p.family == Family::Angle || p.zed ? std::sqrt(p.imin / p.area) : p.ry();
                    worstSlender = std::max({worstSlender, lx / p.rx(), ly / r});
                }
                if (!settings.secondOrder && (mx > 0 || my > 0)) {
                    const double pi = std::acos(-1.0), nx = pi * pi * kModulus * p.ix / (lx * lx), ny = pi * pi * kModulus * (p.zed ? p.imin : p.iy) / (ly * ly);
                    const auto grow = [&](double cm, double critical) { return -s.f.n >= critical ? 1e3 : std::max(1.0, cm / (1 + s.f.n / critical)); };
                    // Só vale a pena olhar o diagrama quando o fator passaria de 1.
                    if (mx > 0 && -s.f.n > 0.002 * nx) {
                        const double b = grow(cmOf(strong, s.at, true), nx);
                        mx *= b, amplified = std::max(amplified, b);
                    }
                    if (my > 0 && -s.f.n > 0.002 * ny) {
                        const double b = grow(cmOf(weak, s.at, false), ny);
                        my *= b, amplified = std::max(amplified, b);
                    }
                }
                take(push, -s.f.n, *axial, where);
            } else if (s.f.n > 1e-6) take(pull, s.f.n, pulled, where);
            const auto& strongM = out.composite && s.f.mx > 0 ? withSlab(s.at) : capacityAt(s.at, s.f.mx);
            if (mx > 1e-6) {
                if (!strongM.error.empty()) errors.insert(strongM.error);
                take(bendX, mx, strongM, where);
            }
            if (my > 1e-6) {
                if (!weakM.error.empty()) errors.insert(weakM.error);
                take(bendY, my, weakM, where);
            }
            take(cutY, std::abs(s.f.vy), webV, where), take(cutX, std::abs(s.f.vz), flangeV, where);
            const double t = std::abs(s.f.t);
            if (t > 1e-6) take(twist, t, Capacity{torque, closed ? "escoamento por cisalhamento" : "tensão de torção uniforme (Saint-Venant)", {}, {}}, where);
            peak = std::max(peak, mx);
            if (folded && s.f.vy != 0 && mx > 0)
                if (const double r = std::hypot(mx / wholeM, s.f.vy / webV.value); r > cutBent.ratio) cutBent.demand = cutBent.ratio = r, cutBent.where = where();
            double joined = folded ? std::abs(s.f.n) / axial->value + mx / strongM.value + my / weakM.value : interaction(std::abs(s.f.n), axial->value, mx, strongM.value, my, weakM.value);
            if (closed && t > 0.2 * torque) {
                const double cut = std::hypot(s.f.vy / webV.value, s.f.vz / flangeV.value) + t / torque;
                joined += cut * cut;
            }
            if (joined > both.ratio) both.demand = both.ratio = joined, both.where = where();
        }
    }
    // Flambagem do conjunto: se a estrutura inteira flamba antes do que os comprimentos supõem, vale a carga crítica dela,
    // como se a barra tivesse o comprimento solto equivalente.
    Check whole{"Flambagem do conjunto", 0, 0, Check::Unit::Force, 0, {}, {}, {}};
    if constexpr (std::is_same_v<R, solver::Results3d>)
        for (const auto& c : cases) {
            if (!c.results->lean || rules.tie || c.factor != 1) continue;
            for (const auto& b : c.results->lean->bars) {
                if (std::find(line.elements.begin(), line.elements.end(), b.element) == line.elements.end() || b.axial < 0.02 * p.area * steel.fy) continue;
                const double critical = b.critical / stretch, inertia = p.family == Family::Angle || p.zed ? p.imin : std::min(p.ix, p.iy);
                const double loose = std::acos(-1.0) * std::sqrt(kModulus * inertia / critical), at = loose < line.length ? loose : line.length;
                const bool flat = inertia == p.iy || p.family == Family::Angle || p.zed;
                const auto r = compression(p, steel, flat ? std::min(at, lxAt(0)) : loose, flat ? loose : std::min(at, lyAt(0)), std::min(at, lyAt(0)), p.family == Family::Angle && !rules.centred);
                take(whole, b.axial, r, [&] { return c.name; });
                if (whole.demand == b.axial && whole.where == c.name) whole.mode = "fator " + decimal(b.critical / b.axial, 2) + (loose < line.length ? ": como se o comprimento solto fosse " + decimal(loose, 1) + " m" : " da estrutura inteira");
            }
        }
    // Só interessa quando há mesmo mais de um esforço.
    const double alone = std::max({pull.ratio, push.ratio, bendX.ratio, bendY.ratio});
    if (both.ratio > alone * 1.001 && both.ratio > 1e-6) both.mode = "normal com flexão";
    else both.ratio = 0;
    const double tau = torque > 0 ? twist.ratio : 0;
    if (!closed && tau <= 0.05) twist.ratio = 0;  // o giro que a laje ou a ligação já segura
    if (cutBent.ratio <= std::max(cutY.ratio, wholeM > 0 ? peak / wholeM : 0) * 1.001) cutBent.ratio = 0;
    for (auto* check : {&pull, &push, &whole, &bendX, &bendY, &cutY, &cutX, &cutBent, &twist, &both})
        if (check->ratio > 5e-4) out.checks.push_back(std::move(*check));
    if (worstSlender > 0) {
        const double most = rules.tie ? 300 : 200;
        Check slender{"Esbeltez L/r", worstSlender, most, Check::Unit::Plain, worstSlender / most, {}, {}, {}};
        slender.mode = rules.tie ? "recomendação para barras tracionadas" : "limite das barras comprimidas";
        out.checks.push_back(std::move(slender));
    }
    if (out.composite) {
        const auto& d = *out.composite;
        if (d.wetMoment > 0) {
            // Com a fôrma de aço atravessada, ela já prende a mesa de cima; senão, só os nós.
            double lb = 0;
            if (!(rules.composite.deck > 0 && !rules.composite.alongDeck))
                for (const auto& s : weak) lb = std::max(lb, lbAt((s.from + s.to) / 2));
            const auto bare = bendingStrong(p, steel, lb, 1);
            out.composite->wetCapacity = bare.value;
            out.checks.push_back({"Fase de obra, só o aço", d.wetMoment, bare.value, Check::Unit::Moment, bare.value > 0 ? d.wetMoment / bare.value : 1e9, "1,3 × (peso próprio + 1 kN/m² de obra)", bare.mode, bare.steps});
        }
        if (d.limit > 0 && !line.stages.empty()) {
            out.checks.push_back({"Flecha", std::max(d.sag, 0.0), d.limit, Check::Unit::Length, std::max(d.sag, 0.0) / d.limit, "vão de " + decimal(line.length, 2) + " m", "vão/" + decimal(line.length / d.limit, 0) + ", com a laje, a fluência e a contraflecha", {}});
            const double wetLimit = steel.fy;
            out.checks.push_back({"Tensão em serviço na mesa de baixo", d.stress / 1e6, wetLimit / 1e6, Check::Unit::Plain, d.stress / wetLimit, "carga característica (MPa)", "escoamento em serviço", {}});
        }
        out.checks.push_back({"Laje, corte ao longo da viga", d.sew.demand, d.sew.most, Check::Unit::Force, d.sew.demand / d.sew.most, "por metro", "esmagamento do concreto", {}});
        if (p.area > 0 && pull.ratio + push.ratio > 0.05) out.notes.push_back("Viga mista com força normal: a combinação foi feita como na barra de aço, com o momento resistente misto.");
        out.notes.push_back("Laje com " + decimal(d.section.width, 2) + " m trabalhando com a viga. O momento negativo, se houver, conta só com o aço.");
        if (d.hairpin) out.notes.push_back("Laje que acaba junto à viga: a costura vai em grampos, em volta dos conectores. Deixe pelo menos " + decimal(6 * d.stud * 1000, 0) + " mm do eixo do conector à borda do concreto.");
        if (d.frequency > 0 && d.frequency < 4) out.notes.push_back("Frequência do piso de " + decimal(d.frequency, 1) + " Hz, pela flecha: abaixo de 4 Hz, o andar das pessoas pode incomodar. Use viga mais alta.");
    }
    // A chapa fina que ondula em serviço perde rigidez; com o momento de cálculo, a favor da segurança.
    double softer = folded ? cold::stiffnessShare(p, peak) : 1;
    if (drifts) softer *= 1 - p.ixy * p.ixy / (p.ix * p.iy);
    for (const auto& span : settings.spans) {
        if (out.composite) break;  // a flecha do cálculo não conta com a laje
        if (rules.tie || std::none_of(span.elements.begin(), span.elements.end(), [&](int id) { return std::find(line.elements.begin(), line.elements.end(), id) != line.elements.end(); }) || !(span.limit > 0)) continue;
        const double moved = span.deflection * stretch / softer;
        const auto found = std::find_if(out.checks.begin(), out.checks.end(), [](const Check& c) { return c.name == "Flecha"; });
        if (found != out.checks.end() && found->ratio >= moved / span.limit) continue;
        Check sag{"Flecha", moved, span.limit, Check::Unit::Length, moved / span.limit, "vão de " + decimal(span.length, 2) + " m", "limite do projeto (vão/" + decimal(span.length / span.limit, 0) + ")", {}};
        if (found != out.checks.end()) *found = std::move(sag);
        else out.checks.push_back(std::move(sag));
    }
    std::stable_sort(out.checks.begin(), out.checks.end(), [](const Check& a, const Check& b) { return a.ratio > b.ratio; });
    if (!out.checks.empty()) out.ratio = out.checks.front().ratio;
    for (const auto& s : strong) out.lx = std::max(out.lx, lxAt((s.from + s.to) / 2));
    for (const auto& s : weak) out.ly = std::max(out.ly, lyAt((s.from + s.to) / 2)), out.lb = std::max(out.lb, lbAt((s.from + s.to) / 2));
    for (const auto& e : errors) out.failures.push_back(e);
    for (const auto& check : out.checks) {
        if (check.ratio <= 1 + 1e-6) continue;
        const std::string over = check.name == "Esbeltez L/r" ? decimal(check.demand, 0) + ", acima de " + decimal(check.capacity, 0) : check.name == "Flecha" ? decimal(check.demand * 1000, 1) + " mm, acima de " + decimal(check.capacity * 1000, 1) + " mm" : check.ratio > 100 ? "muito acima do limite" : "usa " + decimal(check.ratio * 100, 0) + "% do que resiste";
        const char* advice = check.name == "Fase de obra, só o aço" ? "Escore a viga até o concreto curar, trave a mesa de cima durante a obra ou use um perfil maior."
                             : check.name == "Laje, corte ao longo da viga" ? "Aumente a espessura da laje ou o fck."
                             : check.name == "Flambagem do conjunto" ? "Os nós não estão tão travados quanto a conta da barra supõe: ligue-os a um contravento em X (no telhado, em todas as terças) ou aumente o perfil."
                             : check.name == "Tensão em serviço na mesa de baixo" ? "Escore a viga ou use um perfil maior."
                             : check.name == "Flecha" && out.composite ? "Peça contraflecha, escore ou use um perfil mais alto."
                             : check.name == "Flecha" ? "Use um perfil mais alto." : check.name == "Esbeltez L/r" || check.name == "Compressão" ? "Trave a barra em mais pontos ou use um perfil mais largo."
                             : check.mode.find("tombamento") != std::string::npos ? "Trave a mesa comprimida em mais pontos ou use um perfil mais largo."
                             : check.name == "Torção" && !closed ? "Perfil aberto resiste pouco à torção: use tubo ou evite a excentricidade." : "Use um perfil maior.";
        out.failures.push_back(check.name + ": " + over + (check.mode.empty() ? "" : " (" + check.mode + ")") + ". " + advice);
    }
    if (!closed && tau > 0.05) out.notes.push_back("Há torção num perfil aberto: a parcela de empenamento não é calculada. Prefira tubo, ou evite a torção.");
    if (amplified > 1.001 && amplified < 900) out.notes.push_back("Momentos multiplicados por até " + decimal(amplified, 2) + " pelo efeito da normal na barra curvada (B1), porque a análise é linear.");
    if (p.family == Family::Channel && bendX.capacity > 0) out.notes.push_back("Perfil U: a conta supõe que a carga não o torce, por estar presa à laje, às telhas ou passar pelo centro de cisalhamento.");
    if (folded) {
        if (bendX.capacity > 0) out.notes.push_back("Chapa dobrada (NBR 14762, resistência direta): a conta supõe a barra presa pela alma nos apoios (suporte parafusado) e a carga sem torcê-la, por passar pela telha ou pelo centro de cisalhamento. Sentada direto na mesa da viga, marque isso no suporte de terça (Ligações): ele verifica o esmagamento da alma.");
        if (rules.sheeted) {
            if (lifted.error.empty()) out.notes.push_back("Telha aparafusada na mesa de cima: vale para telha de aço presa com parafusos até 30 cm um do outro, em terça sem linha de corrente. Com linhas de corrente, vale o tombamento entre elas, se for melhor.");
            else out.notes.push_back("No vento para cima, a telha não foi contada: " + lifted.error + ". Valeu o tombamento entre os pontos travados.");
        }
        if (p.zed) out.notes.push_back(drifts ? "Perfil Z sem telha nem laje que o segure de lado: ele flexiona inclinado, e a conta usa o módulo menor (" + decimal(100 * p.wxFree / profile->wx, 0) + "% do cheio). Se a telha for aparafusada, marque a caixa da terça." : "Perfil Z: a conta supõe que a telha ou a laje não deixa a barra andar de lado.");
        if (softer < 0.999) out.notes.push_back("Flecha com " + decimal(softer * 100, 0) + "% da inércia" + (drifts ? ", porque o Z livre flexiona inclinado." : ", porque a chapa fina ondula."));
    }
    if (rules.sheeted && !folded) out.notes.push_back("Telha aparafusada: só trava a mesa de cima. No vento para cima, vale o tombamento entre os pontos travados.");
    if (line.beside) out.notes.push_back("Faz parte do quadro de um contravento em X que só puxa: leva a compressão que a diagonal frouxa deixa de levar.");
    if (line.holds) out.notes.push_back("Escora: soma à força calculada 1% da compressão de cada pilar que ela segura, daqui até o contravento mais próximo.");
    if (line.girts) out.notes.push_back("As longarinas não contam como travamento deste pilar: ficam na mesa de fora e sozinhas não impedem os pilares de ir juntos. Se elas forem ligadas a um contravento e a mesa de dentro tiver mão-francesa, informe os comprimentos sem travamento da barra.");
    if (rules.tie) out.notes.push_back("Contravento em X que só trabalha à tração: a força é o dobro da calculada, porque a diagonal comprimida não conta. Os deslocamentos da estrutura foram calculados com as duas.");
    if (pull.capacity > 0 && rules.net == Rules{}.net) out.notes.push_back("Tração: área líquida efetiva de 75% da bruta, enquanto a ligação não está definida.");
    if (!settings.secondOrder && !rules.tie && push.capacity > 0 && rules.lx <= 0) out.notes.push_back("Flambagem com K = 1 entre os nós travados: vale com γz até 1,1 ou com a análise P-Delta. Se a barra depender de um pórtico muito deslocável, use a P-Delta ou digite os comprimentos.");
    if (!m.spatial() && rules.ly <= 0 && rules.lb == 0) out.notes.push_back("Modelo plano: fora do plano, a barra foi considerada travada só nas pontas e nos apoios. Se houver outros travamentos, informe a distância.");
    return out;
}

struct Prepared {
    Joints joints;
    std::vector<slabs::Region> regions;
    std::vector<double> levels;
    Bracing bracing;
};
Prepared prepare(const StructuralModel& m) {
    Prepared out{jointsOf(m), {}, {}, bracingOf(m)};
    for (const auto& [id, slab] : m.slabs())
        if (auto r = slabs::region(m, slab)) out.levels.push_back(m.point3d(slab.corners[0]).z), out.regions.push_back(std::move(*r));
    return out;
}

// Os trechos de cada barra, por combinação.
template <class R>
using Piles = std::vector<std::map<int, std::vector<const typename decltype(R::pieces)::value_type*>>>;
template <class R>
Piles<R> pilesOf(const std::vector<concrete::LoadCase<R>>& cases) {
    Piles<R> out;
    for (const auto& c : cases) {
        auto& own = out.emplace_back();
        for (const auto& p : c.results->pieces) own[p.element].push_back(&p);
    }
    return out;
}

template <class R>
std::vector<std::vector<Station>> stationsOf(const Line& line, const std::vector<concrete::LoadCase<R>>& cases, const Piles<R>& piles, const Bracing& bracing) {
    std::vector<std::vector<Station>> out;
    for (std::size_t k = 0; k < cases.size(); ++k) {
        const auto& c = cases[k];
        auto& all = out.emplace_back();
        for (std::size_t i = 0; i < line.elements.size(); ++i) {
            const int id = line.elements[i];
            const double begin = line.offset[i], size = (i + 1 < line.offset.size() ? line.offset[i + 1] : line.length) - begin;
            std::vector<Station> own;
            const auto pile = piles[k].find(id);
            if (pile == piles[k].end()) continue;
            const double added = addedPush(bracing, id, [&](int tie) {
                const auto found = piles[k].find(tie);
                return found == piles[k].end() ? 0.0 : c.factor * read(*found->second.front(), found->second.front()->s0).n;
            });
            for (const auto* from : pile->second) {
                const auto& p = *from;
                const int steps = std::clamp(static_cast<int>(std::ceil((p.s1 - p.s0) / size * 16)), 1, 16);
                for (int step = 0; step <= steps; ++step) {
                    const double s = p.s0 + (p.s1 - p.s0) * step / steps;
                    Station at{begin + (line.reversed[i] ? size - s : s), read(p, s)};
                    at.f.n *= c.factor, at.f.vy *= c.factor, at.f.vz *= c.factor, at.f.t *= c.factor, at.f.my *= c.factor, at.f.mx *= c.factor;
                    at.f.n -= added;
                    own.push_back(at);
                }
            }
            if (line.reversed[i]) std::reverse(own.begin(), own.end());
            all.insert(all.end(), own.begin(), own.end());
        }
    }
    return out;
}
}

bool isSteel(const StructuralModel& m, ElementId element) {
    const auto& e = m.elements().at(element);
    const auto found = m.materials().find(e.material);
    return found != m.materials().end() && m.sections().count(e.section) && model::looksSteel(found->second);
}

model::NodeId pedestalHead(const StructuralModel& m, model::NodeId support) {
    if (!m.supports().count(support)) return 0;
    double height = 0;
    for (model::NodeId node = support;;) {
        model::ElementId next = 0;
        bool post = false, beams = false;
        for (model::ElementId id : m.elementsOf(node)) {
            const auto& e = m.elements().at(id);
            const model::NodeId far = e.start == node ? e.end : e.start;
            if (m.vertical(id) && m.point3d(far).z > m.point3d(node).z) {
                if (isSteel(m, id)) post = true;
                else next = id;
            } else if (!isSteel(m, id) && m.level(id)) beams = true;
        }
        if (post) return height > 0 && !beams ? node : 0;
        if (!next || (height += m.length(next)) > kPedestal + 1e-6) return 0;
        const auto& e = m.elements().at(next);
        node = e.start == node ? e.end : e.start;
    }
}

std::vector<std::vector<int>> steelMembers(const StructuralModel& m) { return membersOf(m, jointsOf(m)); }

Rules rulesOf(const StructuralModel& m, const std::vector<int>& elements) {
    const auto found = elements.empty() ? m.elements().end() : m.elements().find(elements.front());
    return found == m.elements().end() ? Rules{} : found->second.steel;
}

double massPerMetre(const model::Section& section) {
    const auto p = profileOf(section);
    return p ? p->area * kDensity : 0;
}

template <class R>
std::vector<MemberDesign> designMembers(const StructuralModel& m, const std::vector<concrete::LoadCase<R>>& cases, const Settings& settings) {
    std::vector<MemberDesign> out;
    const auto ready = prepare(m);
    const auto piles = pilesOf(cases);
    for (const auto& elements : membersOf(m, ready.joints)) {
        auto line = lineOf(m, ready.joints, elements, ready.regions, ready.levels, settings.stages.get());
        line.beside = std::any_of(elements.begin(), elements.end(), [&](int id) { return ready.bracing.count(id) > 0; });
        line.holds = std::any_of(elements.begin(), elements.end(), [&](int id) { return ready.bracing.held.count(id) > 0; });
        out.push_back(verify(m, line, m.sections().at(m.elements().at(elements.front()).section), cases, stationsOf<R>(line, cases, piles, ready.bracing), settings, 1));
    }
    return out;
}

template <class R>
const model::Section* lightest(const StructuralModel& m, const std::vector<concrete::LoadCase<R>>& cases, const Settings& settings, const std::vector<std::vector<int>>& members,
                               const std::vector<model::Section>& list) {
    const auto ready = prepare(m);
    struct Job {
        Line line;
        std::vector<std::vector<Station>> loads;
        double inertia;
    };
    std::vector<Job> jobs;
    const auto piles = pilesOf(cases);
    for (const auto& elements : members) {
        auto line = lineOf(m, ready.joints, elements, ready.regions, ready.levels, settings.stages.get());
        auto loads = stationsOf<R>(line, cases, piles, ready.bracing);
        const auto now = profileOf(m.sections().at(m.elements().at(elements.front()).section));
        jobs.push_back({std::move(line), std::move(loads), now ? now->ix : 0});
    }
    std::vector<std::pair<double, const model::Section*>> order;
    for (const auto& s : list) order.emplace_back(massPerMetre(s), &s);
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [mass, section] : order) {
        const auto p = profileOf(*section);
        if (p && std::all_of(jobs.begin(), jobs.end(), [&](const Job& job) {
                return verify(m, job.line, *section, cases, job.loads, settings, job.inertia > 0 ? job.inertia / p->ix : 1).ok();
            }))
            return section;
    }
    return nullptr;
}

template std::vector<MemberDesign> designMembers<solver::Results>(const StructuralModel&, const std::vector<concrete::LoadCase<solver::Results>>&, const Settings&);
template std::vector<MemberDesign> designMembers<solver::Results3d>(const StructuralModel&, const std::vector<concrete::LoadCase<solver::Results3d>>&, const Settings&);
template const model::Section* lightest<solver::Results>(const StructuralModel&, const std::vector<concrete::LoadCase<solver::Results>>&, const Settings&, const std::vector<std::vector<int>>&, const std::vector<model::Section>&);
template const model::Section* lightest<solver::Results3d>(const StructuralModel&, const std::vector<concrete::LoadCase<solver::Results3d>>&, const Settings&, const std::vector<std::vector<int>>&, const std::vector<model::Section>&);
}
