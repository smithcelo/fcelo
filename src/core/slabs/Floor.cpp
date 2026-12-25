#include "core/slabs/Floor.h"
#include "core/slabs/Ribs.h"

#include "core/sections/Shapes.h"
#include "core/solver/Spatial.h"

#include <Eigen/Dense>
#include <Eigen/SparseCholesky>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <list>
#include <mutex>
#include <set>

namespace viga::slabs {
namespace {
using model::ElementId;
using model::NodeId;
using model::StructuralModel;

constexpr double kSnap = 0.005;   // linhas mais próximas que isto viram uma
constexpr double kTol = 1e-6;
constexpr int kDivisions = 12;    // elementos no lado de uma laje, no mínimo
constexpr double kLargest = 0.50, kSmallest = 0.10;
constexpr int kCorners[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};

bool same(double a, double b) { return std::abs(a - b) < kTol; }

int nearest(const std::vector<double>& values, double v) {
    const auto up = std::lower_bound(values.begin(), values.end(), v);
    if (up == values.begin()) return 0;
    if (up == values.end()) return static_cast<int>(values.size()) - 1;
    const auto i = static_cast<int>(up - values.begin());
    return v - values[static_cast<std::size_t>(i - 1)] < *up - v ? i - 1 : i;
}

// Linhas da malha numa direção: as obrigatórias, com cada intervalo dividido conforme as lajes
// que passam por ele.
std::vector<double> gridLines(std::vector<double> stops, const std::vector<std::pair<double, double>>& ranges) {
    std::sort(stops.begin(), stops.end());
    std::vector<double> kept;
    for (double v : stops)
        if (kept.empty() || v - kept.back() > kSnap) kept.push_back(v);
    std::vector<double> out;
    for (std::size_t i = 0; i + 1 < kept.size(); ++i) {
        const double a = kept[i], b = kept[i + 1], middle = (a + b) / 2;
        double size = 1e30;
        for (const auto& [from, to] : ranges)
            if (middle > from && middle < to) size = std::min(size, std::clamp((to - from) / kDivisions, kSmallest, kLargest));
        const int n = size > 1e29 ? 1 : std::max(1, static_cast<int>(std::ceil((b - a) / size - 1e-6)));
        for (int k = 0; k < n; ++k) out.push_back(a + (b - a) * k / n);
    }
    if (!kept.empty()) out.push_back(kept.back());
    return out;
}

struct BarStiffness {
    double ei = 0, gj = 0;
};
BarStiffness stiffnessOf(const StructuralModel& m, ElementId id, double torsionShare) {
    const auto& e = m.elements().at(id);
    const auto material = m.materials().find(e.material);
    const auto section = m.sections().find(e.section);
    if (material == m.materials().end() || section == m.sections().end()) return {};
    const double nu = material->second.poisson > 0 ? material->second.poisson : 0.2;
    double inertia = section->second.inertia, torsion = section->second.torsion;
    if (const auto shape = sections::compute(section->second.shape, section->second.dimensions))
        inertia = shape->inertia, torsion = shape->torsion;
    return {material->second.e * inertia, torsionShare * material->second.e / (2 * (1 + nu)) * torsion};
}

// Trecho de viga entre dois nós da malha: graus w, w,s e w,n em cada ponta. Rótula ou mola na
// ponta entram por condensação do giro próprio da viga.
using Six = Eigen::Matrix<double, 6, 6>;
Six barMatrix(double length, const BarStiffness& s, std::optional<double> springA, std::optional<double> springB) {
    Eigen::Matrix4d bend;
    const double l = length;
    bend << 12, 6 * l, -12, 6 * l, 6 * l, 4 * l * l, -6 * l, 2 * l * l, -12, -6 * l, 12, -6 * l, 6 * l, 2 * l * l, -6 * l, 4 * l * l;
    bend *= s.ei / (l * l * l);
    for (const auto& [spring, at] : {std::pair{springA, 1}, std::pair{springB, 3}}) {
        if (!spring) continue;
        // Giro interno r no lugar do giro do nó, ligado a ele pela mola.
        const double pivot = bend(at, at) + *spring;
        if (!(pivot > 0)) continue;
        const Eigen::Vector4d column = bend.col(at);
        Eigen::Vector4d link = column;
        link(at) = -*spring;
        Eigen::Matrix4d rest = bend;
        rest.row(at).setZero(), rest.col(at).setZero();
        rest(at, at) = *spring;
        bend = rest - link * link.transpose() / pivot;
    }
    Six out = Six::Zero();
    const int at[4] = {0, 1, 3, 4};
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) out(at[r], at[c]) = bend(r, c);
    const double t = s.gj / l;
    out(2, 2) += t, out(5, 5) += t, out(2, 5) -= t, out(5, 2) -= t;
    return out;
}

struct Strip {
    double from, to, force;
};

// Faixas uniformes vizinhas viram um trapézio com a mesma resultante no mesmo lugar, enquanto
// a diferença for pequena.
std::vector<std::array<double, 4>> gather(const std::vector<Strip>& strips) {
    std::vector<std::array<double, 4>> out;  // de, até, q no começo, q no fim
    double largest = 0;
    for (const auto& s : strips) largest = std::max(largest, std::abs(s.force / (s.to - s.from)));
    const double slack = 0.04 * largest;
    if (!(largest > 0)) return out;
    const auto fit = [&](std::size_t a, std::size_t b) {
        double force = 0, moment = 0;
        const double from = strips[a].from, length = strips[b].to - from;
        for (std::size_t i = a; i <= b; ++i) force += strips[i].force, moment += strips[i].force * ((strips[i].from + strips[i].to) / 2 - from);
        const double mean = force / length, slope = 12 * (moment - force * length / 2) / (length * length * length);
        return std::array<double, 4>{from, strips[b].to, mean - slope * length / 2, mean + slope * length / 2};
    };
    const auto close = [&](const std::array<double, 4>& t, std::size_t a, std::size_t b) {
        for (std::size_t i = a; i <= b; ++i) {
            const double middle = (strips[i].from + strips[i].to) / 2, k = (middle - t[0]) / (t[1] - t[0]);
            if (std::abs(t[2] + (t[3] - t[2]) * k - strips[i].force / (strips[i].to - strips[i].from)) > slack) return false;
        }
        return true;
    };
    for (std::size_t a = 0; a < strips.size();) {
        std::size_t b = a;
        auto best = fit(a, a);
        while (b + 1 < strips.size()) {
            const auto wider = fit(a, b + 1);
            if (!close(wider, a, b + 1)) break;
            best = wider, ++b;
        }
        out.push_back(best);
        a = b + 1;
    }
    return out;
}

// Tudo o que muda o resultado, para reaproveitar o piso já calculado.
class Key {
public:
    template <class T>
    Key& operator<<(const T& v) {
        static_assert(std::is_trivially_copyable_v<T>);
        text_.append(reinterpret_cast<const char*>(&v), sizeof v);
        return *this;
    }
    std::string take() { return std::move(text_); }

private:
    std::string text_;
};

std::string keyOf(const StructuralModel& m, double z, bool selfWeight, const MeshOptions& mesh) {
    Key k;
    k << z << selfWeight << mesh.torsion << mesh.perSlab;
    std::set<NodeId> level;
    for (const auto& [id, n] : m.nodes())
        if (same(m.point3d(id).z, z)) level.insert(id);
    const auto point = [&](NodeId id) {
        const auto p = m.point3d(id);
        k << id << p.x << p.y << p.z;
    };
    std::set<int> materials, used;
    for (const auto& [id, e] : m.elements()) {
        if (!level.count(e.start) && !level.count(e.end)) continue;
        k << id << e.material << e.section << e.releaseStart << e.releaseEnd << e.springStart << e.springEnd << e.roll;
        point(e.start), point(e.end);
        materials.insert(e.material), used.insert(e.section);
    }
    for (NodeId id : level) {
        k << id << m.hinges().count(id) << m.supports().count(id);
        if (m.supports().count(id)) {
            const auto& s = m.supports().at(id);
            k << s.uy << s.rx << s.rz;
        }
    }
    for (const auto& [id, slab] : m.slabs()) {
        const auto r = region(m, slab);
        if (!r || !same(r->z, z)) continue;
        k << id << slab.material << slab.thickness << slab.finishes << slab.live << slab.psi2 << slab.edgeLoad;
        k << slab.kind << slab.ribs.width << slab.ribs.spacing << slab.ribs.topping << slab.ribs.way << slab.ribs.filler << slab.ribs.solid;
        for (const auto& p : r->outline) k << p;
        for (const auto& hole : r->holes) {
            k << hole.size();
            for (const auto& p : hole) k << p;
        }
        materials.insert(slab.material);
    }
    for (int id : materials)
        if (m.materials().count(id)) {
            const auto& s = m.materials().at(id);
            k << id << s.e << s.poisson << s.unitWeight;
        }
    for (int id : used)
        if (m.sections().count(id)) {
            const auto& s = m.sections().at(id);
            k << id << s.inertia << s.torsion << s.inertiaWeak;
            for (char c : s.shape) k << c;
            for (double d : s.dimensions) k << d;
        }
    return k.take();
}

std::shared_ptr<const FloorSolution> solve(const StructuralModel& m, double z, bool selfWeight, const MeshOptions& mesh) {
    auto result = std::make_shared<FloorSolution>();
    FloorSolution& out = *result;
    out.z = z;
    struct Panel {
        const model::Slab* slab;
        Region region;
    };
    std::map<int, Panel> panels;
    std::vector<double> sx, sy;
    std::vector<std::pair<double, double>> rx, ry;
    for (const auto& [id, slab] : m.slabs()) {
        auto r = region(m, slab);
        if (!r || !same(r->z, z)) continue;
        for (const Rect& part : r->parts()) rx.push_back({part.x0, part.x1});
        for (const Rect& part : r->parts(false)) ry.push_back({part.y0, part.y1});
        const auto collect = [&](const std::vector<model::PlanPoint>& loop) {
            for (const auto& p : loop) sx.push_back(p[0]), sy.push_back(p[1]);
        };
        collect(r->outline);
        for (const auto& hole : r->holes) collect(hole);
        panels.emplace(id, Panel{&slab, std::move(*r)});
    }
    if (panels.empty()) {
        out.error = "não há laje neste piso";
        return result;
    }
    std::vector<ElementId> flat;
    std::set<NodeId> joints;
    for (const auto& [id, e] : m.elements()) {
        const bool a = same(m.point3d(e.start).z, z), b = same(m.point3d(e.end).z, z);
        if (a && b) flat.push_back(id), joints.insert(e.start), joints.insert(e.end);
        else if (a) joints.insert(e.start);
        else if (b) joints.insert(e.end);
    }
    for (NodeId id : joints) sx.push_back(m.point3d(id).x), sy.push_back(m.point3d(id).y);
    out.xs = gridLines(sx, rx), out.ys = gridLines(sy, ry);
    const int nx = out.nx(), ny = out.ny(), across = nx + 1;
    const auto count = static_cast<std::size_t>(across) * static_cast<std::size_t>(ny + 1);
    const auto X = [&](int i) { return out.xs[static_cast<std::size_t>(i)]; };
    const auto Y = [&](int j) { return out.ys[static_cast<std::size_t>(j)]; };
    const auto gridOf = [&](NodeId id) {
        const auto p = m.point3d(id);
        return nearest(out.ys, p.y) * across + nearest(out.xs, p.x);
    };
    if (count > 200000) {
        out.error = "o piso é grande demais para a malha";
        return result;
    }

    // Elementos de placa.
    out.owner.assign(static_cast<std::size_t>(nx) * static_cast<std::size_t>(ny), 0);
    for (const auto& [id, panel] : panels)
        for (const Rect& part : panel.region.parts())
            for (int j = nearest(out.ys, part.y0); j < nearest(out.ys, part.y1); ++j)
                for (int i = nearest(out.xs, part.x0); i < nearest(out.xs, part.x1); ++i)
                    out.owner[static_cast<std::size_t>(j * nx + i)] = id;
    const auto ownerAt = [&](int i, int j) { return i < 0 || j < 0 || i >= nx || j >= ny ? 0 : out.owner[static_cast<std::size_t>(j * nx + i)]; };

    std::vector<char> used(count, 0);
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i)
            if (ownerAt(i, j))
                for (const auto& c : kCorners) used[static_cast<std::size_t>((j + c[1]) * across + i + c[0])] = 1;

    // Vigas: as paralelas aos eixos dividem-se em todas as linhas; as outras ligam só as pontas.
    struct Beam {
        ElementId id;
        bool alongX, straight;
        std::vector<int> nodes;     // da menor para a maior coordenada
        bool forward;               // nodes começa no nó inicial
        BarStiffness stiffness;
    };
    std::vector<Beam> beams;
    std::map<int, NodeId> frameAt;  // nó da malha -> nó da estrutura
    for (NodeId id : joints) frameAt[gridOf(id)] = id;
    for (ElementId id : flat) {
        const auto& e = m.elements().at(id);
        const auto a = m.point3d(e.start), b = m.point3d(e.end);
        Beam beam{id, same(a.y, b.y), same(a.y, b.y) || same(a.x, b.x), {}, true, stiffnessOf(m, id, mesh.torsion)};
        if (!(beam.stiffness.ei > 0)) continue;
        const int from = gridOf(e.start), to = gridOf(e.end);
        if (from == to) continue;
        if (beam.straight) {
            beam.forward = from < to;
            const int step = beam.alongX ? 1 : across;
            for (int n = std::min(from, to); n <= std::max(from, to); n += step) beam.nodes.push_back(n);
        } else {
            beam.nodes = {from, to};
            // Viga inclinada em planta passando por dentro de uma laje: a malha não a segue.
            for (int k = 1; k < 40; ++k) {
                const double x = a.x + (b.x - a.x) * k / 40, y = a.y + (b.y - a.y) * k / 40;
                for (const auto& [slab, panel] : panels)
                    if (panel.region.contains(x, y)) {
                        out.error = "há uma viga inclinada em planta sob a laje L" + std::to_string(slab) + ", que a malha não calcula";
                        return result;
                    }
            }
        }
        for (int n : beam.nodes) used[static_cast<std::size_t>(n)] = 1;
        beams.push_back(std::move(beam));
    }

    // Pilares: seguram na vertical os que descem do piso; todos resistem ao giro.
    std::map<int, std::array<double, 2>> turning;
    std::set<int> fixedW, fixedX, fixedY;
    for (const auto& [id, e] : m.elements()) {
        const bool a = same(m.point3d(e.start).z, z), b = same(m.point3d(e.end).z, z);
        if (a == b) continue;
        const NodeId here = a ? e.start : e.end, far = a ? e.end : e.start;
        const int n = gridOf(here);
        if (m.point3d(far).z < z) fixedW.insert(n);
        if ((a ? e.releaseStart : e.releaseEnd) & model::kReleaseMoment || m.hinges().count(here)) continue;
        const auto material = m.materials().find(e.material);
        const auto section = m.sections().find(e.section);
        if (material == m.materials().end() || section == m.sections().end()) continue;
        double strong = section->second.inertia, weak = section->second.inertiaWeak;
        if (const auto shape = sections::compute(section->second.shape, section->second.dimensions))
            strong = shape->inertia, weak = shape->inertiaWeak;
        if (!(weak > 0)) weak = strong;
        const auto axes = solver::localAxes(m, id);
        const double k = 4 * material->second.e / m.length(id);
        turning[n][0] += k * (strong * axes.y.x * axes.y.x + weak * axes.z.x * axes.z.x);
        turning[n][1] += k * (strong * axes.y.y * axes.y.y + weak * axes.z.y * axes.z.y);
    }
    for (const auto& [id, s] : m.supports()) {
        if (!same(m.point3d(id).z, z) || !joints.count(id)) continue;
        const int n = gridOf(id);
        if (s.uy) fixedW.insert(n);
        if (s.rz) fixedX.insert(n);  // giro no plano da frente
        if (s.rx) fixedY.insert(n);
    }
    std::set<int> onBeam;
    for (const auto& beam : beams)
        if (beam.straight) onBeam.insert(beam.nodes.begin(), beam.nodes.end());
        else onBeam.insert({beam.nodes.front(), beam.nodes.back()});
    for (int n : fixedW)
        if (used[static_cast<std::size_t>(n)] && !onBeam.count(n)) out.pillars.push_back(n);

    // Matriz do piso.
    std::vector<int> dof(3 * count, -1);
    int free = 0;
    for (std::size_t n = 0; n < count; ++n) {
        if (!used[n]) continue;
        const int k = static_cast<int>(n);
        if (!fixedW.count(k)) dof[3 * n] = free++;
        if (!fixedX.count(k)) dof[3 * n + 1] = free++;
        if (!fixedY.count(k)) dof[3 * n + 2] = free++;
    }
    std::vector<Eigen::Triplet<double>> plate, frame;
    std::map<std::array<long long, 3>, PlateElement> cache;
    const auto elementOf = [&](int slab, double lx, double ly) -> const PlateElement& {
        const std::array<long long, 3> key{slab, std::llround(lx * 1e7), std::llround(ly * 1e7)};
        const auto found = cache.find(key);
        if (found != cache.end()) return found->second;
        return cache.emplace(key, plateElement(lx, ly, out.stiffness.at(slab))).first->second;
    };
    // Carregamentos: permanente, acidental, quase permanente e, se pedido, a acidental de cada laje.
    std::vector<int> separate;
    std::map<int, std::array<double, kFloorCases>> pressure;
    for (const auto& [id, panel] : panels) {
        const auto& slab = *panel.slab;
        const auto& material = m.materials().at(slab.material);
        const PlateStiffness own = slabStiffness(material, slab, panel.region);
        out.stiffness[id] = own, out.rigidity[id] = std::max(own.dx, own.dy);
        const double dead = (selfWeight ? selfLoad(m, slab) : 0) + slab.finishes;
        pressure[id] = {dead, slab.live, dead + slab.psi2 * slab.live};
        if (mesh.perSlab && slab.live > 0) separate.push_back(id);
        out.total += (dead + slab.live) * panel.region.area();
    }
    const int cases = kFloorCases + static_cast<int>(separate.size());
    Eigen::MatrixXd force = Eigen::MatrixXd::Zero(free, cases);
    // Cargas de borda direto nos nós sobre vigas ou pilares: vão para eles sem passar pela placa.
    std::map<int, std::vector<double>> total;  // o que chega a cada nó: 3 × casos
    const auto held3 = [&](int node) { return onBeam.count(node) || fixedW.count(node); };
    const auto credit = [&](int node, int d, int c, double value) {
        auto& at = total[node];
        if (at.empty()) at.assign(static_cast<std::size_t>(3 * cases), 0);
        at[static_cast<std::size_t>(3 * c + d)] += value;
    };
    const auto push = [&](int node, int d, int c, double value) {
        if (const int g = dof[static_cast<std::size_t>(3 * node + d)]; g >= 0) force(g, c) += value;
    };
    const auto caseOf = [&](int slab) {
        return kFloorCases + static_cast<int>(std::find(separate.begin(), separate.end(), slab) - separate.begin());
    };
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            const int id = ownerAt(i, j);
            if (!id) continue;
            const auto& e = elementOf(id, X(i + 1) - X(i), Y(j + 1) - Y(j));
            std::array<int, 12> g{};
            for (int k = 0; k < 4; ++k) {
                const int node = (j + kCorners[k][1]) * across + i + kCorners[k][0];
                for (int d = 0; d < 3; ++d) {
                    g[static_cast<std::size_t>(3 * k + d)] = dof[static_cast<std::size_t>(3 * node + d)];
                    const double unit = e.load[static_cast<std::size_t>(3 * k + d)];
                    for (int c = 0; c < kFloorCases; ++c) push(node, d, c, unit * pressure[id][static_cast<std::size_t>(c)]);
                    if (mesh.perSlab && panels.at(id).slab->live > 0) push(node, d, caseOf(id), unit * panels.at(id).slab->live);
                }
            }
            for (std::size_t r = 0; r < 12; ++r)
                for (std::size_t c = 0; c < 12; ++c)
                    if (g[r] >= 0 && g[c] >= 0) plate.emplace_back(g[r], g[c], e.stiffness[r * 12 + c]);
        }

    // Trechos de borda com e sem viga.
    std::set<std::pair<int, int>> beamX, beamY;  // (i, j) do trecho que começa ali
    for (const auto& beam : beams)
        if (beam.straight)
            for (std::size_t k = 0; k + 1 < beam.nodes.size(); ++k)
                (beam.alongX ? beamX : beamY).insert({beam.nodes[k] % across, beam.nodes[k] / across});
    // Carga nas bordas de fora sem viga.
    for (const auto& [id, panel] : panels) {
        const double q = panel.slab->edgeLoad;
        if (!(q > 0)) continue;
        const Region solid{z, panel.region.outline, {}};
        const auto spread = [&](int a, int b, double length) {
            out.total += q * length;
            for (const int c : {static_cast<int>(kDead), static_cast<int>(kQuasi)})
                for (const int n : {a, b}) {
                    push(n, 0, c, q * length / 2);
                    if (held3(n)) credit(n, 0, c, q * length / 2);
                }
        };
        for (int j = 0; j <= ny; ++j)
            for (int i = 0; i < nx; ++i) {
                const bool below = ownerAt(i, j - 1) == id, above = ownerAt(i, j) == id;
                if (below == above || beamX.count({i, j}) || (below ? ownerAt(i, j) : ownerAt(i, j - 1))) continue;
                const double middle = (X(i) + X(i + 1)) / 2;
                if (solid.contains(middle, Y(j) + 1e-4) && solid.contains(middle, Y(j) - 1e-4)) continue;  // abertura
                spread(j * across + i, j * across + i + 1, X(i + 1) - X(i));
            }
        for (int j = 0; j < ny; ++j)
            for (int i = 0; i <= nx; ++i) {
                const bool left = ownerAt(i - 1, j) == id, right = ownerAt(i, j) == id;
                if (left == right || beamY.count({i, j}) || (left ? ownerAt(i, j) : ownerAt(i - 1, j))) continue;
                const double middle = (Y(j) + Y(j + 1)) / 2;
                if (solid.contains(X(i) + 1e-4, middle) && solid.contains(X(i) - 1e-4, middle)) continue;
                spread(j * across + i, (j + 1) * across + i, Y(j + 1) - Y(j));
            }
    }

    // Vigas e pilares.
    const auto addBar = [&](int a, int b, const Six& k, double cs, double sn) {
        // De (w, w,s, w,n) para (w, w,x, w,y); s ao longo da viga, n à esquerda dela.
        Six t = Six::Identity();
        for (int e = 0; e < 2; ++e) t(3 * e + 1, 3 * e + 1) = cs, t(3 * e + 1, 3 * e + 2) = sn, t(3 * e + 2, 3 * e + 1) = -sn, t(3 * e + 2, 3 * e + 2) = cs;
        const Six turned = t.transpose() * k * t;
        for (int r = 0; r < 6; ++r)
            for (int c = 0; c < 6; ++c) {
                const int gr = dof[static_cast<std::size_t>(3 * (r < 3 ? a : b) + r % 3)], gc = dof[static_cast<std::size_t>(3 * (c < 3 ? a : b) + c % 3)];
                if (gr >= 0 && gc >= 0 && turned(r, c) != 0) frame.emplace_back(gr, gc, turned(r, c));
            }
    };
    double stiffest = 0;
    for (const auto& beam : beams) {
        const auto& e = m.elements().at(beam.id);
        const auto spring = [&](bool start) -> std::optional<double> {
            const NodeId node = start ? e.start : e.end;
            if ((start ? e.releaseStart : e.releaseEnd) & model::kReleaseMoment || m.hinges().count(node)) return 0.0;
            const double k = start ? e.springStart : e.springEnd;
            return k > 0 ? std::optional(k) : std::nullopt;
        };
        for (std::size_t k = 0; k + 1 < beam.nodes.size(); ++k) {
            const int a = beam.nodes[k], b = beam.nodes[k + 1];
            const double dx = X(b % across) - X(a % across), dy = Y(b / across) - Y(a / across), length = std::hypot(dx, dy);
            const bool first = k == 0, last = k + 2 == beam.nodes.size();
            const auto sa = first ? spring(beam.forward) : std::nullopt, sb = last ? spring(!beam.forward) : std::nullopt;
            addBar(a, b, barMatrix(length, beam.stiffness, sa, sb), dx / length, dy / length);
            stiffest = std::max(stiffest, beam.stiffness.ei / length);
        }
    }
    for (const auto& [n, k] : turning)
        for (int d = 0; d < 2; ++d)
            if (const int g = dof[static_cast<std::size_t>(3 * n + d + 1)]; g >= 0 && k[static_cast<std::size_t>(d)] > 0) frame.emplace_back(g, g, k[static_cast<std::size_t>(d)]);
    for (const auto& [id, d] : out.rigidity) stiffest = std::max(stiffest, d);

    const auto factorized = [&](const std::vector<char>& held, Eigen::SimplicialLDLT<Eigen::SparseMatrix<double>>& solver) {
        std::vector<Eigen::Triplet<double>> all;
        all.reserve(plate.size() + frame.size() + static_cast<std::size_t>(free));
        for (const auto* list : {&plate, &frame})
            for (const auto& t : *list)
                if (!held[static_cast<std::size_t>(t.row())] && !held[static_cast<std::size_t>(t.col())]) all.push_back(t);
        // Giro sem nenhuma rigidez (viga sem torção, por exemplo) não deixa a matriz singular.
        for (int g = 0; g < free; ++g) all.emplace_back(g, g, held[static_cast<std::size_t>(g)] ? stiffest : 1e-12 * stiffest);
        Eigen::SparseMatrix<double> k(free, free);
        k.setFromTriplets(all.begin(), all.end());
        solver.compute(k);
        return solver.info() == Eigen::Success;
    };
    std::vector<char> held(static_cast<std::size_t>(free), 0);
    Eigen::SimplicialLDLT<Eigen::SparseMatrix<double>> solver;
    const char* const loose = "a laje não tem apoio suficiente: falta viga ou pilar que a segure";
    if (!factorized(held, solver)) {
        out.error = loose;
        return result;
    }
    const Eigen::MatrixXd u = solver.solve(force);
    if (!u.allFinite() || u.cwiseAbs().maxCoeff() > 5) {
        out.error = loose;
        return result;
    }
    // Só a laje: as vigas não descem.
    for (int n : onBeam)
        if (const int g = dof[static_cast<std::size_t>(3 * n)]; g >= 0) held[static_cast<std::size_t>(g)] = 1;
    for (const auto& beam : beams)
        if (beam.straight)
            for (int n : beam.nodes)
                if (const int g = dof[static_cast<std::size_t>(3 * n + (beam.alongX ? 1 : 2))]; g >= 0) held[static_cast<std::size_t>(g)] = 1;
    Eigen::VectorXd service = force.col(kQuasi);
    for (int g = 0; g < free; ++g)
        if (held[static_cast<std::size_t>(g)]) service(g) = 0;
    Eigen::SimplicialLDLT<Eigen::SparseMatrix<double>> stiff;
    Eigen::VectorXd rigid = Eigen::VectorXd::Zero(free);
    if (factorized(held, stiff)) rigid = stiff.solve(service);
    if (!rigid.allFinite()) rigid.setZero();

    const auto value = [&](int node, int d, int c) {
        const int g = dof[static_cast<std::size_t>(3 * node + d)];
        return g >= 0 ? u(g, c) : 0.0;
    };
    out.moved.assign(count, {});
    for (std::size_t n = 0; n < count; ++n) {
        if (!used[n]) continue;
        for (int d = 0; d < 3; ++d) {
            for (int c = 0; c < kFloorCases; ++c) out.moved[n][static_cast<std::size_t>(c)][static_cast<std::size_t>(d)] = value(static_cast<int>(n), d, c);
            const int g = dof[3 * n + static_cast<std::size_t>(d)];
            out.moved[n][kFloorCases][static_cast<std::size_t>(d)] = g >= 0 ? rigid(g) : 0;
        }
    }

    // O que cada elemento entrega às vigas e aos pilares: a carga do nó menos o que a placa segura.
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            const int id = ownerAt(i, j);
            if (!id) continue;
            std::array<int, 4> n{};
            bool any = false;
            for (std::size_t k = 0; k < 4; ++k) n[k] = (j + kCorners[k][1]) * across + i + kCorners[k][0], any = any || held3(n[k]);
            if (!any) continue;
            const auto& e = elementOf(id, X(i + 1) - X(i), Y(j + 1) - Y(j));
            for (std::size_t k = 0; k < 4; ++k) {
                if (!held3(n[k])) continue;
                FloorSolution::Given g;
                g.node = n[k], g.corner = static_cast<int>(k);
                for (std::size_t d = 0; d < 3; ++d)
                    for (int c = 0; c < cases; ++c) {
                        const double q = c < kFloorCases ? pressure[id][static_cast<std::size_t>(c)] : c == caseOf(id) ? panels.at(id).slab->live : 0;
                        double sum = q * e.load[3 * k + d];
                        for (std::size_t s = 0; s < 12; ++s) sum -= e.stiffness[(3 * k + d) * 12 + s] * value(n[s / 3], static_cast<int>(s % 3), c);
                        credit(n[k], static_cast<int>(d), c, sum);
                        if (d == 0 && c < kFloorCases) g.force[static_cast<std::size_t>(c)] = sum;
                    }
                out.given[id].push_back(g);
            }
        }

    for (int n : out.pillars) {
        FloorSolution::Pillar p;
        p.grid = n;
        if (const auto at = frameAt.find(n); at != frameAt.end()) p.node = at->second;
        if (const auto got = total.find(n); got != total.end())
            for (int c = 0; c < cases; ++c) {
                const auto k = static_cast<std::size_t>(3 * c);
                const std::array<double, 3> v{got->second[k], got->second[k + 1], got->second[k + 2]};
                if (c < kFloorCases) p.given[static_cast<std::size_t>(c)] = v;
                else p.live.push_back(v);
            }
        out.columns.push_back(std::move(p));
    }

    // Linhas de apoio das lajes.
    const auto run = [&](bool alongX) {
        const int lanes = alongX ? ny + 1 : nx + 1, steps = alongX ? nx : ny;
        for (int lane = 0; lane < lanes; ++lane) {
            SlabSupport open;
            bool going = false;
            for (int s = 0; s <= steps; ++s) {
                int before = 0, after = 0;
                if (s < steps && (alongX ? beamX.count({s, lane}) : beamY.count({lane, s}))) {
                    before = alongX ? ownerAt(s, lane - 1) : ownerAt(lane - 1, s);
                    after = alongX ? ownerAt(s, lane) : ownerAt(lane, s);
                }
                if (going && (before != open.before || after != open.after)) {
                    open.to = alongX ? X(s) : Y(s);
                    out.supports.push_back(open);
                    going = false;
                }
                if (!going && (before || after)) {
                    open = {alongX, alongX ? Y(lane) : X(lane), alongX ? X(s) : Y(s), 0, before, after};
                    going = true;
                }
            }
        }
    };
    run(true), run(false);

    // Cargas para o pórtico.
    std::vector<std::pair<int, int>> wanted{{static_cast<int>(kDead), 0}};  // caso, laje de origem
    if (separate.empty()) wanted.push_back({static_cast<int>(kLive), 0});
    for (int id : separate) wanted.push_back({caseOf(id), id});
    for (const auto& [c, origin] : wanted) {
        auto left = total;  // o que ainda não foi para uma barra
        const auto take = [&](int n, int d) {
            const auto found = left.find(n);
            return found == left.end() ? 0.0 : std::exchange(found->second[static_cast<std::size_t>(3 * c + d)], 0.0);
        };
        const auto emit = [&](model::Load load) {
            load.action = c == kDead ? model::Action::Permanent : model::Action::Live;
            out.loads.push_back(std::move(load)), out.origin.push_back(origin);
        };
        const auto give = [&](int n, int d, double v) {
            auto& at = left[n];
            if (at.empty()) at.assign(static_cast<std::size_t>(3 * cases), 0);
            at[static_cast<std::size_t>(3 * c + d)] += v;
        };
        double largest = 0;
        for (const auto& [n, v] : total) largest = std::max(largest, std::abs(v[static_cast<std::size_t>(3 * c)]));
        if (!(largest > 0)) continue;
        for (const auto& beam : beams) {
            if (!beam.straight || beam.nodes.size() < 3) continue;
            const std::size_t last = beam.nodes.size() - 1;
            std::vector<double> s(last + 1), f(last + 1, 0), t(last + 1, 0);
            for (std::size_t k = 0; k <= last; ++k)
                s[k] = beam.alongX ? X(beam.nodes[k] % across) - X(beam.nodes[0] % across) : Y(beam.nodes[k] / across) - Y(beam.nodes[0] / across);
            for (std::size_t k = 1; k < last; ++k) {
                if (frameAt.count(beam.nodes[k])) continue;
                f[k] += take(beam.nodes[k], 0);
                t[k] = take(beam.nodes[k], beam.alongX ? 2 : 1);
                // Momento no sentido da viga: um binário nos nós vizinhos.
                const double couple = take(beam.nodes[k], beam.alongX ? 1 : 2) / (s[k + 1] - s[k - 1]);
                f[k + 1] += couple, f[k - 1] -= couple;
            }
            // As pontas ficam com a parte de carga distribuída que é delas; o resto vai ao nó.
            const auto end = [&](std::size_t at, std::size_t next) {
                const double half = std::abs(s[next] - s[at]) / 2;
                const double beyond = at == 0 ? s[2] : s[last - 2], width = std::abs(beyond - s[at]) / 2;
                const double share = f[next] / width * half;
                give(beam.nodes[at], 0, f[at] - share);
                f[at] = share;
            };
            if (last >= 2) end(0, 1), end(last, last - 1);
            std::vector<Strip> strips;
            for (std::size_t k = 0; k <= last; ++k)
                strips.push_back({k ? (s[k - 1] + s[k]) / 2 : 0, k < last ? (s[k] + s[k + 1]) / 2 : s[last], f[k]});
            const double length = m.length(beam.id);
            const auto place = [&](double at) { return std::clamp(beam.forward ? at : s[last] - at, 0.0, length); };
            for (const auto& [from, to, q0, q1] : gather(strips)) {
                if (std::max(std::abs(q0), std::abs(q1)) * (to - from) < 1e-6 * largest) continue;
                model::Load load{0, model::LoadType::Distributed, -(beam.forward ? q0 : q1)};
                load.valueEnd = -(beam.forward ? q1 : q0);
                load.segments = {{beam.id, std::min(place(from), place(to)), std::max(place(from), place(to))}};
                emit(load);
            }
            // Torção: concentrada em até oito pontos.
            double twist = 0;
            for (double v : t) twist += std::abs(v);
            if (twist < 1e-4 * largest) continue;
            // Os pontos são nós da malha, os mesmos em todos os carregamentos: pontos a milímetros um
            // do outro dividiriam a barra em trechos curtos demais para o cálculo.
            const double group = std::max(s[last] / 8, 0.25);
            double sum = 0;
            for (std::size_t k = 1, first = 1; k < last; ++k) {
                sum += t[k];
                if (k + 1 < last && s[k + 1] - (first > 1 ? s[first] : 0) < group) continue;
                if (std::abs(sum) > 1e-9 * largest) {
                    model::Load load{0, model::LoadType::PointMoment, -sum};
                    load.axis = beam.alongX ? model::MomentAxis::X : model::MomentAxis::Front;
                    const double at = place(s[(first + k) / 2]);
                    load.segments = {{beam.id, at, at}};
                    emit(load);
                }
                sum = 0, first = k + 1;
            }
        }
        // Sobra nos nós: pilares, cruzamentos e vigas curtas.
        for (const auto& [n, v] : left) {
            const auto node = frameAt.find(n);
            if (node == frameAt.end()) continue;
            const double down = v[static_cast<std::size_t>(3 * c)], qx = v[static_cast<std::size_t>(3 * c + 1)], qy = v[static_cast<std::size_t>(3 * c + 2)];
            if (std::abs(down) > 1e-6 * largest) {
                model::Load load{0, model::LoadType::PointForce, -down};
                load.node = node->second;
                emit(load);
            }
            for (const auto& [moment, axis] : {std::pair{-qx, model::MomentAxis::Front}, std::pair{-qy, model::MomentAxis::X}}) {
                if (std::abs(moment) < 1e-5 * largest) continue;
                model::Load load{0, model::LoadType::PointMoment, moment};
                load.axis = axis, load.node = node->second;
                emit(load);
            }
        }
    }
    return result;
}
}

int FloorSolution::slabAt(double x, double y) const {
    if (xs.size() < 2 || ys.size() < 2 || x < xs.front() || x > xs.back() || y < ys.front() || y > ys.back()) return 0;
    const auto cell = [](const std::vector<double>& v, double at) {
        const auto i = std::upper_bound(v.begin(), v.end(), at) - v.begin() - 1;
        return static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(i, 0, static_cast<std::ptrdiff_t>(v.size()) - 2));
    };
    return owner[cell(ys, y) * (xs.size() - 1) + cell(xs, x)];
}

std::shared_ptr<const FloorSolution> solveFloor(const StructuralModel& m, double z, bool selfWeight, const MeshOptions& mesh) {
    static std::mutex guard;
    static std::list<std::pair<std::string, std::shared_ptr<const FloorSolution>>> recent;
    const std::string key = keyOf(m, z, selfWeight, mesh);
    {
        const std::lock_guard lock(guard);
        for (auto it = recent.begin(); it != recent.end(); ++it)
            if (it->first == key) {
                recent.splice(recent.begin(), recent, it);
                return recent.front().second;
            }
    }
    auto made = solve(m, z, selfWeight, mesh);
    const std::lock_guard lock(guard);
    recent.emplace_front(key, made);
    while (recent.size() > 64) recent.pop_back();
    return made;
}

PlateField fieldOf(const FloorSolution& floor, int slab, double dead, double live, bool rigid) {
    PlateField out;
    const int nx = floor.nx(), ny = floor.ny();
    int i0 = nx, i1 = -1, j0 = ny, j1 = -1;
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i)
            if (floor.owner[static_cast<std::size_t>(j * nx + i)] == slab)
                i0 = std::min(i0, i), i1 = std::max(i1, i + 1), j0 = std::min(j0, j), j1 = std::max(j1, j + 1);
    if (i1 < 0 || floor.moved.empty()) return out;
    out.nx = i1 - i0, out.ny = j1 - j0;
    out.active.assign(static_cast<std::size_t>(out.nx * out.ny), 0);
    for (int j = j0; j <= j1; ++j)
        for (int i = i0; i <= i1; ++i) out.points.push_back({floor.xs[static_cast<std::size_t>(i)], floor.ys[static_cast<std::size_t>(j)]});
    std::vector<int> used(out.points.size(), 0);
    std::map<std::pair<long long, long long>, PlateElement> cache;
    for (int j = j0; j < j1; ++j)
        for (int i = i0; i < i1; ++i) {
            if (floor.owner[static_cast<std::size_t>(j * nx + i)] != slab) continue;
            out.active[static_cast<std::size_t>((j - j0) * out.nx + i - i0)] = 1;
            const double lx = floor.xs[static_cast<std::size_t>(i + 1)] - floor.xs[static_cast<std::size_t>(i)];
            const double ly = floor.ys[static_cast<std::size_t>(j + 1)] - floor.ys[static_cast<std::size_t>(j)];
            const std::pair key{std::llround(lx * 1e7), std::llround(ly * 1e7)};
            auto found = cache.find(key);
            if (found == cache.end()) found = cache.emplace(key, plateElement(lx, ly, floor.stiffness.at(slab))).first;
            std::array<std::array<double, 12>, 2> local{};
            for (std::size_t k = 0; k < 4; ++k) {
                const auto& moved = floor.moved[static_cast<std::size_t>((j + kCorners[k][1]) * (nx + 1) + i + kCorners[k][0])];
                for (std::size_t d = 0; d < 3; ++d) {
                    local[0][3 * k + d] = dead * moved[kDead][d] + live * moved[kLive][d];
                    local[1][3 * k + d] = moved[rigid ? static_cast<std::size_t>(kFloorCases) : static_cast<std::size_t>(kQuasi)][d];
                }
            }
            for (std::size_t k = 0; k < 4; ++k) {
                const auto at = static_cast<std::size_t>((j - j0 + kCorners[k][1]) * (out.nx + 1) + i - i0 + kCorners[k][0]);
                PlatePoint& p = out.points[at];
                ++used[at];
                for (std::size_t l = 0; l < 2; ++l) {
                    p.w[l] = local[l][3 * k];
                    double* const target[3] = {&p.mx[l], &p.my[l], &p.mxy[l]};
                    for (std::size_t q = 0; q < 3; ++q)
                        for (std::size_t s = 0; s < 12; ++s) *target[q] += found->second.moments[k][q][s] * local[l][s];
                }
            }
        }
    for (std::size_t n = 0; n < used.size(); ++n)
        if (used[n] > 1)
            for (std::size_t l = 0; l < 2; ++l) out.points[n].mx[l] /= used[n], out.points[n].my[l] /= used[n], out.points[n].mxy[l] /= used[n];
    return out;
}
}
