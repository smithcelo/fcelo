#include "core/slabs/Plate.h"

#include <Eigen/Dense>
#include <Eigen/SparseCholesky>

#include <algorithm>
#include <cmath>
#include <map>

namespace viga::slabs {
namespace {
constexpr int kTerms = 12;
using Row = Eigen::Matrix<double, 1, kTerms>;
using Square = Eigen::Matrix<double, kTerms, kTerms>;
// Expoentes (x, y) dos 12 termos do polinômio.
constexpr int kPowers[kTerms][2] = {{0, 0}, {1, 0}, {0, 1}, {2, 0}, {1, 1}, {0, 2},
                                    {3, 0}, {2, 1}, {1, 2}, {0, 3}, {3, 1}, {1, 3}};

double power(double v, int n) { return n <= 0 ? 1.0 : n == 1 ? v : n == 2 ? v * v : v * v * v; }

// Derivada de ordem (dx, dy) dos termos no ponto (x, y).
Row terms(double x, double y, int dx, int dy) {
    Row out;
    for (int i = 0; i < kTerms; ++i) {
        const int a = kPowers[i][0], b = kPowers[i][1];
        double c = 1;
        for (int k = 0; k < dx; ++k) c *= a - k;
        for (int k = 0; k < dy; ++k) c *= b - k;
        out(i) = c == 0 ? 0 : c * power(x, a - dx) * power(y, b - dy);
    }
    return out;
}

// Elemento de lados 2a × 2b. Cantos na ordem (-,-), (+,-), (+,+), (-,+) e, em
// cada um, w, dw/dx e dw/dy.
struct Element {
    Square inverse;    // coeficientes = inverse · deslocamentos
    Square stiffness;
    Eigen::Matrix<double, kTerms, 1> load;  // carga unitária
};
constexpr int kCorners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};

Element element(double a, double b, const PlateStiffness& own) {
    Square c;
    for (int k = 0; k < 4; ++k) {
        const double x = kCorners[k][0] * a, y = kCorners[k][1] * b;
        c.row(3 * k) = terms(x, y, 0, 0);
        c.row(3 * k + 1) = terms(x, y, 1, 0);
        c.row(3 * k + 2) = terms(x, y, 0, 1);
    }
    Element out;
    out.inverse = c.inverse();
    Eigen::Matrix3d d;
    d << own.dx, own.dc, 0, own.dc, own.dy, 0, 0, 0, own.g;
    const double gauss[4] = {-0.8611363115940526, -0.3399810435848563, 0.3399810435848563, 0.8611363115940526};
    const double share[4] = {0.3478548451374538, 0.6521451548625461, 0.6521451548625461, 0.3478548451374538};
    Square k = Square::Zero();
    Eigen::Matrix<double, kTerms, 1> f = Eigen::Matrix<double, kTerms, 1>::Zero();
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            const double x = gauss[i] * a, y = gauss[j] * b, w = share[i] * share[j] * a * b;
            Eigen::Matrix<double, 3, kTerms> q;
            q.row(0) = terms(x, y, 2, 0);
            q.row(1) = terms(x, y, 0, 2);
            q.row(2) = 2 * terms(x, y, 1, 1);
            k += w * q.transpose() * d * q;
            f += w * terms(x, y, 0, 0).transpose();
        }
    out.stiffness = out.inverse.transpose() * k * out.inverse;
    out.load = out.inverse.transpose() * f;
    return out;
}

// Linhas da malha: os lados dos painéis, subdivididos.
std::vector<double> lines(std::vector<double> edges, double size) {
    std::sort(edges.begin(), edges.end());
    edges.erase(std::unique(edges.begin(), edges.end(), [](double a, double b) { return std::abs(a - b) < 1e-6; }),
                edges.end());
    std::vector<double> out;
    for (std::size_t i = 0; i + 1 < edges.size(); ++i) {
        const double length = edges[i + 1] - edges[i];
        const int n = std::clamp(static_cast<int>(std::ceil(length / size - 1e-9)), 8, 32);
        for (int k = 0; k < n; ++k) out.push_back(edges[i] + length * k / n);
    }
    if (!edges.empty()) out.push_back(edges.back());
    return out;
}

int indexOf(const std::vector<double>& values, double v) {
    return static_cast<int>(std::lower_bound(values.begin(), values.end(), v - 1e-6) - values.begin());
}
}

PlateElement plateElement(double lx, double ly, const PlateStiffness& d) {
    const double a = lx / 2, b = ly / 2;
    const Element e = element(a, b, d);
    PlateElement out;
    for (int r = 0; r < kTerms; ++r) {
        out.load[static_cast<std::size_t>(r)] = e.load(r);
        for (int c = 0; c < kTerms; ++c) out.stiffness[static_cast<std::size_t>(r * kTerms + c)] = e.stiffness(r, c);
    }
    for (int k = 0; k < 4; ++k) {
        const double x = kCorners[k][0] * a, y = kCorners[k][1] * b;
        const Row xx = terms(x, y, 2, 0) * e.inverse, yy = terms(x, y, 0, 2) * e.inverse, xy = terms(x, y, 1, 1) * e.inverse;
        for (int c = 0; c < kTerms; ++c) {
            auto& at = out.moments[static_cast<std::size_t>(k)];
            const auto n = static_cast<std::size_t>(c);
            at[0][n] = -(d.dx * xx(c) + d.dc * yy(c));
            at[1][n] = -(d.dy * yy(c) + d.dc * xx(c));
            at[2][n] = -2 * d.g * xy(c);
        }
    }
    return out;
}

std::vector<PlateField> solvePlates(const std::vector<PlatePanel>& panels, double size) {
    std::vector<PlateField> out(panels.size());
    if (panels.empty()) return out;
    std::vector<double> ex, ey;
    for (const auto& p : panels) ex.insert(ex.end(), {p.x0, p.x1}), ey.insert(ey.end(), {p.y0, p.y1});
    const std::vector<double> xs = lines(ex, size), ys = lines(ey, size);
    const int nx = static_cast<int>(xs.size()), ny = static_cast<int>(ys.size());
    const auto node = [&](int i, int j) { return j * nx + i; };

    // Graus de liberdade: -2 sem uso, -1 preso.
    std::vector<int> dof(static_cast<std::size_t>(nx) * ny * 3, -2);
    for (const auto& p : panels)
        for (int j = indexOf(ys, p.y0); j <= indexOf(ys, p.y1); ++j)
            for (int i = indexOf(xs, p.x0); i <= indexOf(xs, p.x1); ++i)
                for (int k = 0; k < 3; ++k)
                    if (dof[static_cast<std::size_t>(3 * node(i, j) + k)] == -2)
                        dof[static_cast<std::size_t>(3 * node(i, j) + k)] = 0;
    // Sobre as vigas: w = 0 e a inclinação ao longo do apoio também.
    for (const auto& p : panels) {
        const int i0 = indexOf(xs, p.x0), i1 = indexOf(xs, p.x1), j0 = indexOf(ys, p.y0), j1 = indexOf(ys, p.y1);
        for (int i = i0; i <= i1; ++i)
            for (int j : {j0, j1}) {
                if (!p.held[j == j0 ? 0 : 2]) continue;
                dof[static_cast<std::size_t>(3 * node(i, j))] = dof[static_cast<std::size_t>(3 * node(i, j) + 1)] = -1;
            }
        for (int j = j0; j <= j1; ++j)
            for (int i : {i0, i1}) {
                if (!p.held[i == i0 ? 3 : 1]) continue;
                dof[static_cast<std::size_t>(3 * node(i, j))] = dof[static_cast<std::size_t>(3 * node(i, j) + 2)] = -1;
            }
    }
    int count = 0;
    for (int& d : dof)
        if (d == 0) d = count++;
    // Num lado que não gira junto com a vizinha, o giro é só deste painel.
    std::map<std::array<int, 2>, int> own;  // (painel, grau) -> grau próprio
    std::map<std::array<int, 3>, int> ends;  // pontas dos lados soltos: (grau, lado, painel ou -1)
    for (std::size_t n = 0; n < panels.size(); ++n) {
        const auto& p = panels[n];
        const int i0 = indexOf(xs, p.x0), i1 = indexOf(xs, p.x1), j0 = indexOf(ys, p.y0), j1 = indexOf(ys, p.y1);
        for (std::size_t edge = 0; edge < 4; ++edge) {
            const bool alongX = edge % 2 == 0;
            if (!p.held[edge]) {
                // Solto: tudo livre e só dele; nas pontas, sobre os apoios, gira no sentido do vão.
                const int fixed = edge == 0 ? j0 : edge == 2 ? j1 : edge == 1 ? i1 : i0, first = alongX ? i0 : j0, last = alongX ? i1 : j1;
                for (int k = first + 1; k < last; ++k)
                    for (int d = 0; d < 3; ++d) own[{static_cast<int>(n), 3 * (alongX ? node(k, fixed) : node(fixed, k)) + d}] = count++;
                for (const int k : {first, last}) {
                    const std::size_t support = alongX ? (k == first ? 3 : 1) : (k == first ? 0 : 2);
                    const int at = 3 * (alongX ? node(k, fixed) : node(fixed, k)) + (alongX ? 1 : 2);
                    // A vizinha do outro lado do apoio, se contínua, divide este giro.
                    const std::array<int, 3> key{at, static_cast<int>(edge), p.joined[support] ? -1 : static_cast<int>(n)};
                    const auto found = ends.find(key);
                    own[{static_cast<int>(n), at}] = found != ends.end() ? found->second : ends.emplace(key, count++).first->second;
                }
                continue;
            }
            if (p.joined[edge]) continue;
            for (int k = (alongX ? i0 : j0) + 1; k < (alongX ? i1 : j1); ++k) {
                const int at = alongX ? node(k, edge == 0 ? j0 : j1) : node(edge == 1 ? i1 : i0, k);
                own[{static_cast<int>(n), 3 * at + (alongX ? 2 : 1)}] = count++;
            }
        }
    }

    std::map<std::array<long long, 6>, Element> cache;
    const auto elementOf = [&](const PlatePanel& p, double a, double b) -> const Element& {
        const PlateStiffness d = p.stiffness();
        const std::array<long long, 6> key{std::llround(a * 1e6), std::llround(b * 1e6), std::llround(d.dx * 1e3), std::llround(d.dy * 1e3),
                                           std::llround(d.dc * 1e3), std::llround(d.g * 1e3)};
        const auto found = cache.find(key);
        return found != cache.end() ? found->second : cache.emplace(key, element(a, b, d)).first->second;
    };
    struct Cell {
        std::size_t panel;
        int i, j;
    };
    std::vector<Cell> cells;
    for (std::size_t n = 0; n < panels.size(); ++n) {
        const auto& p = panels[n];
        for (int j = indexOf(ys, p.y0); j < indexOf(ys, p.y1); ++j)
            for (int i = indexOf(xs, p.x0); i < indexOf(xs, p.x1); ++i) cells.push_back({n, i, j});
    }
    const auto globals = [&](const Cell& c) {
        std::array<int, kTerms> g{};
        for (int k = 0; k < 4; ++k) {
            const int n = node(c.i + (kCorners[k][0] > 0), c.j + (kCorners[k][1] > 0));
            for (int d = 0; d < 3; ++d) {
                const auto found = own.find({static_cast<int>(c.panel), 3 * n + d});
                g[static_cast<std::size_t>(3 * k + d)] = found != own.end() ? found->second : dof[static_cast<std::size_t>(3 * n + d)];
            }
        }
        return g;
    };
    std::vector<Eigen::Triplet<double>> entries;
    Eigen::MatrixXd force = Eigen::MatrixXd::Zero(count, 2);
    for (const auto& c : cells) {
        const auto& p = panels[c.panel];
        const Element& e = elementOf(p, (xs[static_cast<std::size_t>(c.i + 1)] - xs[static_cast<std::size_t>(c.i)]) / 2,
                                     (ys[static_cast<std::size_t>(c.j + 1)] - ys[static_cast<std::size_t>(c.j)]) / 2);
        const auto g = globals(c);
        for (int r = 0; r < kTerms; ++r) {
            if (g[static_cast<std::size_t>(r)] < 0) continue;
            for (int l = 0; l < 2; ++l) force(g[static_cast<std::size_t>(r)], l) += p.load[static_cast<std::size_t>(l)] * e.load(r);
            for (int s = 0; s < kTerms; ++s)
                if (g[static_cast<std::size_t>(s)] >= 0)
                    entries.emplace_back(g[static_cast<std::size_t>(r)], g[static_cast<std::size_t>(s)], e.stiffness(r, s));
        }
    }
    Eigen::MatrixXd u = Eigen::MatrixXd::Zero(count, 2);
    if (count > 0) {
        // Um giro que ninguém mais usa fica sem rigidez: todos os painéis daquele lado têm o seu.
        std::vector<bool> touched(static_cast<std::size_t>(count), false);
        for (const auto& t : entries) touched[static_cast<std::size_t>(t.row())] = true;
        for (int i = 0; i < count; ++i)
            if (!touched[static_cast<std::size_t>(i)]) entries.emplace_back(i, i, 1.0);
        Eigen::SparseMatrix<double> k(count, count);
        k.setFromTriplets(entries.begin(), entries.end());
        Eigen::SimplicialLDLT<Eigen::SparseMatrix<double>> solver(k);
        u = solver.solve(force);
    }

    // Resultados nos nós de cada painel: os momentos são a média dos elementos.
    std::vector<std::vector<int>> used(panels.size());
    for (std::size_t n = 0; n < panels.size(); ++n) {
        const auto& p = panels[n];
        const int i0 = indexOf(xs, p.x0), i1 = indexOf(xs, p.x1), j0 = indexOf(ys, p.y0), j1 = indexOf(ys, p.y1);
        out[n].nx = i1 - i0, out[n].ny = j1 - j0;
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i)
                out[n].points.push_back({xs[static_cast<std::size_t>(i)], ys[static_cast<std::size_t>(j)]});
        used[n].assign(out[n].points.size(), 0);
    }
    for (const auto& c : cells) {
        const auto& p = panels[c.panel];
        const double a = (xs[static_cast<std::size_t>(c.i + 1)] - xs[static_cast<std::size_t>(c.i)]) / 2;
        const double b = (ys[static_cast<std::size_t>(c.j + 1)] - ys[static_cast<std::size_t>(c.j)]) / 2;
        const Element& e = elementOf(p, a, b);
        const auto g = globals(c);
        PlateField& field = out[c.panel];
        const int i0 = indexOf(xs, p.x0), j0 = indexOf(ys, p.y0);
        for (int l = 0; l < 2; ++l) {
            Eigen::Matrix<double, kTerms, 1> local;
            for (int r = 0; r < kTerms; ++r)
                local(r) = g[static_cast<std::size_t>(r)] >= 0 ? u(g[static_cast<std::size_t>(r)], l) : 0;
            const Eigen::Matrix<double, kTerms, 1> coefficients = e.inverse * local;
            const PlateStiffness d = p.stiffness();
            for (int k = 0; k < 4; ++k) {
                const double x = kCorners[k][0] * a, y = kCorners[k][1] * b;
                const std::size_t at = static_cast<std::size_t>((c.j - j0 + (kCorners[k][1] > 0)) * (field.nx + 1) +
                                                                c.i - i0 + (kCorners[k][0] > 0));
                PlatePoint& point = field.points[at];
                const double xx = terms(x, y, 2, 0).dot(coefficients), yy = terms(x, y, 0, 2).dot(coefficients),
                             xy = terms(x, y, 1, 1).dot(coefficients);
                point.w[static_cast<std::size_t>(l)] = local(3 * k);
                point.mx[static_cast<std::size_t>(l)] += -(d.dx * xx + d.dc * yy);
                point.my[static_cast<std::size_t>(l)] += -(d.dy * yy + d.dc * xx);
                point.mxy[static_cast<std::size_t>(l)] += -2 * d.g * xy;
                if (l == 0) ++used[c.panel][at];
            }
        }
    }
    for (std::size_t n = 0; n < out.size(); ++n)
        for (std::size_t i = 0; i < out[n].points.size(); ++i)
            for (int l = 0; l < 2; ++l)
                if (used[n][i] > 1) {
                    out[n].points[i].mx[static_cast<std::size_t>(l)] /= used[n][i];
                    out[n].points[i].my[static_cast<std::size_t>(l)] /= used[n][i];
                    out[n].points[i].mxy[static_cast<std::size_t>(l)] /= used[n][i];
                }
    return out;
}
}
