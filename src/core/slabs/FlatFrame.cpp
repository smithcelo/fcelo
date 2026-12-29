#include "core/slabs/FlatFrame.h"

#include "core/concrete/Supports.h"
#include "core/slabs/Plate.h"
#include "core/slabs/Ribs.h"
#include "core/slabs/Slabs.h"

#include <Eigen/Sparse>
#include <Eigen/SparseCholesky>

#include <algorithm>
#include <cmath>
#include <list>
#include <map>
#include <mutex>
#include <set>
#include <string>

namespace viga::slabs {
namespace {
using model::NodeId;
using model::StructuralModel;
constexpr double kTol = 1e-4;
constexpr int kCorners[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
bool same(double a, double b) { return std::abs(a - b) < kTol; }

struct Pillar {
    NodeId node = 0;
    double x = 0, y = 0;
    std::array<double, 4> box{};  // x0, x1, y0, y1
};
struct Panel {
    Region region;
    PlateStiffness stiffness;
};
struct Plan {
    std::vector<Panel> panels;
    std::vector<Pillar> pillars;
};

Plan planOf(const StructuralModel& m, double z) {
    Plan out;
    for (const auto& [id, slab] : m.slabs()) {
        auto r = region(m, slab);
        if (!r || !same(r->z, z) || !m.materials().count(slab.material)) continue;
        auto s = slabStiffness(m.materials().at(slab.material), slab, *r);
        for (double* k : {&s.dx, &s.dy, &s.dc, &s.g}) *k *= kSlabCracked;
        out.panels.push_back({std::move(*r), s});
    }
    if (out.panels.empty()) return out;
    // Pilares que chegam por baixo, sem nenhuma viga no nó nem passando por ele.
    std::vector<std::array<model::Point3, 2>> beams;
    for (const auto& [id, e] : m.elements()) {
        const auto a = m.point3d(e.start), b = m.point3d(e.end);
        if (same(a.z, z) && same(b.z, z)) beams.push_back({a, b});
    }
    const auto onBeam = [&](double x, double y) {
        return std::any_of(beams.begin(), beams.end(), [&](const auto& s) {
            const double dx = s[1].x - s[0].x, dy = s[1].y - s[0].y, l2 = dx * dx + dy * dy;
            const double t = l2 > 0 ? std::clamp(((x - s[0].x) * dx + (y - s[0].y) * dy) / l2, 0.0, 1.0) : 0;
            return std::hypot(s[0].x + t * dx - x, s[0].y + t * dy - y) < 1e-3;
        });
    };
    for (const auto& [id, n] : m.nodes()) {
        const auto p = m.point3d(id);
        if (!same(p.z, z) || m.supports().count(id) || m.hinges().count(id) || onBeam(p.x, p.y)) continue;
        if (std::none_of(out.panels.begin(), out.panels.end(), [&](const Panel& q) {
                for (const double ex : {-1e-3, 1e-3})
                    for (const double ey : {-1e-3, 1e-3})
                        if (q.region.contains(p.x + ex, p.y + ey)) return true;
                return false;
            }))
            continue;
        Pillar pillar{id, p.x, p.y, {p.x - 0.1, p.x + 0.1, p.y - 0.1, p.y + 0.1}};
        bool below = false, free = false;
        for (const auto bar : m.elementsOf(id)) {
            if (!m.vertical(bar)) continue;
            const auto& e = m.elements().at(bar);
            const bool start = e.start == id;
            if (m.point3d(start ? e.end : e.start).z > z) continue;
            below = true;
            free = ((start ? e.releaseStart : e.releaseEnd) & model::kReleaseMoment) != 0;
            const auto outline = concrete::columnPlan(m, bar);
            if (outline.empty()) continue;
            const auto& section = m.sections().at(e.section);
            pillar.box = {1e30, -1e30, 1e30, -1e30};
            for (const auto& q : outline)
                pillar.box = {std::min(pillar.box[0], p.x + q[0]), std::max(pillar.box[1], p.x + q[0]), std::min(pillar.box[2], p.y + q[1]), std::max(pillar.box[3], p.y + q[1])};
            if (section.shape == "circle") {  // o quadrado de mesma área
                const double cx = (pillar.box[0] + pillar.box[1]) / 2, cy = (pillar.box[2] + pillar.box[3]) / 2, r = 0.8862 * (pillar.box[1] - pillar.box[0]) / 2;
                pillar.box = {cx - r, cx + r, cy - r, cy + r};
            }
        }
        if (below && !free) out.pillars.push_back(pillar);
    }
    return out;
}

std::vector<double> lines(std::vector<double> stops) {
    std::sort(stops.begin(), stops.end());
    std::vector<double> kept;
    for (double v : stops)
        if (kept.empty() || v - kept.back() > 0.02) kept.push_back(v);
    const double largest = std::clamp((kept.back() - kept.front()) / 60, 0.35, 0.80);
    std::vector<double> out;
    for (std::size_t i = 0; i + 1 < kept.size(); ++i) {
        const int n = std::max(1, static_cast<int>(std::ceil((kept[i + 1] - kept[i]) / largest - 1e-6)));
        for (int k = 0; k < n; ++k) out.push_back(kept[i] + (kept[i + 1] - kept[i]) * k / n);
    }
    out.push_back(kept.back());
    return out;
}

// A placa montada, com os pilares como blocos rígidos.
struct Mesh {
    std::vector<double> xs, ys;
    std::vector<int> owner;               // painel de cada elemento, −1 = nenhum
    std::vector<int> block;               // pilar de cada nó, −1 = nenhum
    std::vector<std::array<int, 3>> dof;  // grau livre de cada nó, −1 = bloco ou fora
    int free = 0;
    std::map<std::array<long long, 3>, PlateElement> cache;
    Eigen::SimplicialLDLT<Eigen::SparseMatrix<double>> inner;
    Eigen::MatrixXd cross;                // livres × pilares
    Eigen::MatrixXd held;                 // pilares × pilares
    bool ready = false;

    int nx() const { return static_cast<int>(xs.size()) - 1; }
    int ny() const { return static_cast<int>(ys.size()) - 1; }
    std::size_t node(int i, int j) const { return static_cast<std::size_t>(j) * xs.size() + static_cast<std::size_t>(i); }
    const PlateElement& element(const Plan& plan, int i, int j) {
        const int id = owner[static_cast<std::size_t>(j * nx() + i)];
        const double lx = xs[static_cast<std::size_t>(i) + 1] - xs[static_cast<std::size_t>(i)], ly = ys[static_cast<std::size_t>(j) + 1] - ys[static_cast<std::size_t>(j)];
        const std::array<long long, 3> key{id, std::llround(lx * 1e7), std::llround(ly * 1e7)};
        const auto found = cache.find(key);
        return found != cache.end() ? found->second : cache.emplace(key, plateElement(lx, ly, plan.panels[static_cast<std::size_t>(id)].stiffness)).first->second;
    }
    // Um grau do nó em função dos livres e dos pilares: bloco rígido.
    struct Term { bool pillar; int at; double weight; };
    void terms(const Plan& plan, int i, int j, int d, std::vector<Term>& out) const {
        const std::size_t n = node(i, j);
        out.clear();
        if (block[n] < 0) {
            out.push_back({false, dof[n][static_cast<std::size_t>(d)], 1});
            return;
        }
        const auto& p = plan.pillars[static_cast<std::size_t>(block[n])];
        const int base = 3 * block[n];
        out.push_back({true, base + d, 1});
        if (d == 0) {
            out.push_back({true, base + 1, xs[static_cast<std::size_t>(i)] - p.x});
            out.push_back({true, base + 2, ys[static_cast<std::size_t>(j)] - p.y});
        }
    }
};

void build(Mesh& out, const Plan& plan) {
    std::vector<double> sx, sy;
    for (const auto& panel : plan.panels) {
        for (const auto& q : panel.region.outline) sx.push_back(q[0]), sy.push_back(q[1]);
        for (const auto& hole : panel.region.holes)
            for (const auto& q : hole) sx.push_back(q[0]), sy.push_back(q[1]);
    }
    const double x0 = *std::min_element(sx.begin(), sx.end()), x1 = *std::max_element(sx.begin(), sx.end());
    const double y0 = *std::min_element(sy.begin(), sy.end()), y1 = *std::max_element(sy.begin(), sy.end());
    for (const auto& p : plan.pillars) {
        for (double v : {p.box[0], p.box[1]}) sx.push_back(std::clamp(v, x0, x1));
        for (double v : {p.box[2], p.box[3]}) sy.push_back(std::clamp(v, y0, y1));
    }
    out.xs = lines(sx), out.ys = lines(sy);
    const int nx = out.nx(), ny = out.ny();
    out.owner.assign(static_cast<std::size_t>(nx * ny), -1);
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            const double x = (out.xs[static_cast<std::size_t>(i)] + out.xs[static_cast<std::size_t>(i) + 1]) / 2, y = (out.ys[static_cast<std::size_t>(j)] + out.ys[static_cast<std::size_t>(j) + 1]) / 2;
            for (std::size_t k = 0; k < plan.panels.size(); ++k)
                if (plan.panels[k].region.contains(x, y)) out.owner[static_cast<std::size_t>(j * nx + i)] = static_cast<int>(k);
        }
    const std::size_t count = out.xs.size() * out.ys.size();
    out.block.assign(count, -1);
    out.dof.assign(count, {-1, -1, -1});
    std::vector<char> used(count, 0);
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i)
            if (out.owner[static_cast<std::size_t>(j * nx + i)] >= 0)
                for (const auto& c : kCorners) used[out.node(i + c[0], j + c[1])] = 1;
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i) {
            const std::size_t n = out.node(i, j);
            if (!used[n]) continue;
            const double x = out.xs[static_cast<std::size_t>(i)], y = out.ys[static_cast<std::size_t>(j)];
            for (std::size_t k = 0; k < plan.pillars.size(); ++k) {
                const auto& b = plan.pillars[k].box;
                if (x > b[0] - 0.021 && x < b[1] + 0.021 && y > b[2] - 0.021 && y < b[3] + 0.021) out.block[n] = static_cast<int>(k);
            }
            if (out.block[n] < 0)
                for (int& g : out.dof[n]) g = out.free++;
        }
    const int held = 3 * static_cast<int>(plan.pillars.size());
    out.cross = Eigen::MatrixXd::Zero(out.free, held);
    out.held = Eigen::MatrixXd::Zero(held, held);
    std::vector<Eigen::Triplet<double>> entries;
    double largest = 0;
    std::array<std::vector<Mesh::Term>, 12> row;
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            if (out.owner[static_cast<std::size_t>(j * nx + i)] < 0) continue;
            const auto& e = out.element(plan, i, j);
            for (int k = 0; k < 4; ++k)
                for (int d = 0; d < 3; ++d) out.terms(plan, i + kCorners[k][0], j + kCorners[k][1], d, row[static_cast<std::size_t>(3 * k + d)]);
            for (std::size_t r = 0; r < 12; ++r)
                for (std::size_t c = 0; c < 12; ++c)
                    for (const auto& a : row[r])
                        for (const auto& b : row[c]) {
                            const double v = a.weight * b.weight * e.stiffness[12 * r + c];
                            if (!a.pillar && !b.pillar) entries.emplace_back(a.at, b.at, v), largest = std::max(largest, std::abs(v));
                            else if (!a.pillar) out.cross(a.at, b.at) += v;
                            else if (b.pillar) out.held(a.at, b.at) += v;
                        }
        }
    // Laje solta dos pilares (outra parte do piso): a rigidez ínfima só a mantém no lugar.
    for (int g = 0; g < out.free; ++g) entries.emplace_back(g, g, 1e-11 * largest);
    Eigen::SparseMatrix<double> k(out.free, out.free);
    k.setFromTriplets(entries.begin(), entries.end());
    out.inner.compute(k);
    out.ready = out.inner.info() == Eigen::Success;
}

template <class T>
void put(std::string& key, const T& v) { key.append(reinterpret_cast<const char*>(&v), sizeof v); }

// A rigidez só depende da planta: pisos iguais dividem a mesma conta.
std::vector<double> condensed(const Plan& plan) {
    static std::mutex guard;
    static std::list<std::pair<std::string, std::vector<double>>> recent;
    std::string key;
    for (const auto& panel : plan.panels) {
        put(key, panel.stiffness);
        put(key, panel.region.outline.size());
        for (const auto& q : panel.region.outline) put(key, q);
        for (const auto& hole : panel.region.holes) {
            put(key, hole.size());
            for (const auto& q : hole) put(key, q);
        }
    }
    for (const auto& p : plan.pillars) put(key, p.x), put(key, p.y), put(key, p.box);
    const std::lock_guard lock(guard);  // dois pedidos do mesmo piso: o segundo espera e reaproveita
    for (auto it = recent.begin(); it != recent.end(); ++it)
        if (it->first == key) {
            recent.splice(recent.begin(), recent, it);
            return recent.front().second;
        }
    Mesh mesh;
    build(mesh, plan);
    std::vector<double> out;
    if (mesh.ready) {
        Eigen::MatrixXd k = mesh.held;
        if (mesh.free > 0) k -= mesh.cross.transpose() * mesh.inner.solve(mesh.cross);
        k = (k + k.transpose()).eval() / 2;
        if (k.allFinite())
            for (Eigen::Index r = 0; r < k.rows(); ++r)
                for (Eigen::Index c = 0; c < k.cols(); ++c) out.push_back(k(r, c));
    }
    recent.emplace_front(key, out);
    while (recent.size() > 64) recent.pop_back();
    return out;
}
}

std::vector<FlatFrame> flatFrames(const StructuralModel& m) {
    std::set<long long> levels;
    for (const auto& [id, slab] : m.slabs())
        if (const auto r = region(m, slab)) levels.insert(std::llround(r->z * 1e4));
    std::vector<FlatFrame> out;
    for (const long long level : levels) {
        const Plan plan = planOf(m, static_cast<double>(level) / 1e4);
        if (plan.pillars.size() < 2) continue;
        FlatFrame f;
        f.z = static_cast<double>(level) / 1e4;
        for (const auto& p : plan.pillars) f.nodes.push_back(p.node);
        f.stiffness = condensed(plan);
        if (!f.stiffness.empty()) out.push_back(std::move(f));
    }
    return out;
}

std::array<double, 2> SwingField::at(double x, double y) const {
    if (xs.size() < 2 || ys.size() < 2) return {};
    const auto value = [&](double px, double py) -> std::array<double, 2> {
        const auto cell = [](const std::vector<double>& v, double t, double& r) {
            t = std::clamp(t, v.front(), v.back());
            const auto i = std::clamp<std::ptrdiff_t>(std::upper_bound(v.begin(), v.end(), t) - v.begin() - 1, 0, static_cast<std::ptrdiff_t>(v.size()) - 2);
            r = (t - v[static_cast<std::size_t>(i)]) / (v[static_cast<std::size_t>(i) + 1] - v[static_cast<std::size_t>(i)]);
            return static_cast<std::size_t>(i);
        };
        double a = 0, b = 0;
        const std::size_t i = cell(xs, px, a), j = cell(ys, py, b), n = xs.size();
        std::array<double, 2> out{};
        for (std::size_t k = 0; k < 2; ++k)
            out[k] = (1 - b) * ((1 - a) * peak[j * n + i][k] + a * peak[j * n + i + 1][k]) + b * ((1 - a) * peak[(j + 1) * n + i][k] + a * peak[(j + 1) * n + i + 1][k]);
        return out;
    };
    auto out = value(x, y);
    // Entre as faces de um pilar o momento troca de sinal: vale o da face, também ao lado dele.
    for (const auto& p : pillars) {
        const auto& b = p.box;
        if (x > b[0] - 1e-6 && x < b[1] + 1e-6)
            for (double face : {b[0], b[1]}) out[0] = std::max(out[0], value(face, y)[0]);
        if (y > b[2] - 1e-6 && y < b[3] + 1e-6)
            for (double face : {b[2], b[3]}) out[1] = std::max(out[1], value(x, face)[1]);
    }
    return out;
}

SwingField swingField(const StructuralModel& m, double z, const std::vector<const Swing*>& cases) {
    SwingField out;
    const Plan plan = planOf(m, z);
    if (plan.pillars.size() < 2 || cases.empty()) return out;
    Mesh mesh;
    build(mesh, plan);
    if (!mesh.ready) return out;
    const int held = 3 * static_cast<int>(plan.pillars.size());
    Eigen::MatrixXd given = Eigen::MatrixXd::Zero(held, static_cast<Eigen::Index>(cases.size()));
    for (std::size_t c = 0; c < cases.size(); ++c)
        for (std::size_t k = 0; k < static_cast<std::size_t>(held) && k < cases[c]->moved.size(); ++k)
            given(static_cast<Eigen::Index>(k), static_cast<Eigen::Index>(c)) = cases[c]->moved[k] * cases[c]->scale;
    const Eigen::MatrixXd inner = mesh.inner.solve(Eigen::MatrixXd(-mesh.cross * given));
    // A placa puxa o pilar com o contrário do que ele faz nela: para baixo é positivo.
    const Eigen::MatrixXd force = -(mesh.held * given + mesh.cross.transpose() * inner);
    out.xs = mesh.xs, out.ys = mesh.ys;
    for (const auto& p : plan.pillars) out.pillars.push_back({p.box}), out.nodes.push_back(p.node);
    for (std::size_t c = 0; c < cases.size(); ++c) {
        auto& one = out.given.emplace_back();
        for (std::size_t p = 0; p < plan.pillars.size(); ++p) {
            const auto r = static_cast<Eigen::Index>(3 * p);
            one.push_back({force(r, static_cast<Eigen::Index>(c)), force(r + 1, static_cast<Eigen::Index>(c)), force(r + 2, static_cast<Eigen::Index>(c))});
        }
    }
    const std::size_t count = mesh.xs.size() * mesh.ys.size();
    out.peak.assign(count, {});
    std::vector<std::array<double, 3>> sum(count);
    std::vector<int> used(count);
    std::vector<Mesh::Term> terms;
    for (Eigen::Index c = 0; c < given.cols(); ++c) {
        std::fill(sum.begin(), sum.end(), std::array<double, 3>{});
        std::fill(used.begin(), used.end(), 0);
        for (int j = 0; j < mesh.ny(); ++j)
            for (int i = 0; i < mesh.nx(); ++i) {
                if (mesh.owner[static_cast<std::size_t>(j * mesh.nx() + i)] < 0) continue;
                // Dentro do bloco rígido não há momento, e ele não entra na média da face.
                bool rigid = true;
                for (const auto& q : kCorners) rigid = rigid && mesh.block[mesh.node(i + q[0], j + q[1])] >= 0;
                if (rigid) continue;
                const auto& e = mesh.element(plan, i, j);
                std::array<double, 12> d{};
                for (int k = 0; k < 4; ++k)
                    for (int q = 0; q < 3; ++q) {
                        mesh.terms(plan, i + kCorners[k][0], j + kCorners[k][1], q, terms);
                        for (const auto& t : terms) d[static_cast<std::size_t>(3 * k + q)] += t.weight * (t.pillar ? given(t.at, c) : inner(t.at, c));
                    }
                for (std::size_t k = 0; k < 4; ++k) {
                    const std::size_t n = mesh.node(i + kCorners[k][0], j + kCorners[k][1]);
                    ++used[n];
                    for (std::size_t q = 0; q < 3; ++q)
                        for (std::size_t s = 0; s < 12; ++s) sum[n][q] += e.moments[k][q][s] * d[s];
                }
            }
        for (std::size_t n = 0; n < count; ++n) {
            if (!used[n]) continue;
            const double twist = std::abs(sum[n][2]);
            for (std::size_t q = 0; q < 2; ++q) out.peak[n][q] = std::max(out.peak[n][q], (std::abs(sum[n][q]) + twist) / used[n]);
        }
    }
    return out;
}
}
