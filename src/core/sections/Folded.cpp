#include "core/sections/Folded.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>

namespace viga::sections {
namespace {
using Point = std::array<double, 2>;

struct Corner {
    Point at;
    double round = 0;
};
void rounded(std::vector<Point>& out, const Point& a, const Corner& corner, const Point& b, int arc) {
    const Point& c = corner.at;
    const double round = corner.round, la = std::hypot(a[0] - c[0], a[1] - c[1]), lb = std::hypot(b[0] - c[0], b[1] - c[1]);
    const Point u{(a[0] - c[0]) / la, (a[1] - c[1]) / la}, v{(b[0] - c[0]) / lb, (b[1] - c[1]) / lb};
    const Point middle{c[0] + (u[0] + v[0]) * round, c[1] + (u[1] + v[1]) * round};
    for (int k = 0; k <= arc; ++k) {
        const double turn = std::numbers::pi / 2 * k / arc;
        out.push_back({middle[0] - v[0] * round * std::cos(turn) - u[0] * round * std::sin(turn), middle[1] - v[1] * round * std::cos(turn) - u[1] * round * std::sin(turn)});
    }
}

// Os vértices de uma linha paralela às faces, a off da face de fora da alma, com os cantos em arco. Onde a chapa dobra para o
// outro lado (as dobras de cima do Z e as das abas da cartola), essa face passa a ser a de dentro.
std::vector<Point> path(const Folded& f, double off, int arc) {
    const double top = f.h / 2, right = f.b - off, tip = f.h / 2 - f.lip, outer = f.radius() + f.t - off, inner = f.radius() + off;
    std::vector<Point> out;
    if (f.tube) {
        const std::vector<Corner> all{{{right, -top + off}, outer}, {{off, -top + off}, outer}, {{off, top - off}, outer}, {{right, top - off}, outer}};
        for (std::size_t i = 0; i < 4; ++i) rounded(out, all[(i + 3) % 4].at, all[i], all[(i + 1) % 4].at, arc);
        out.push_back(out.front());
        return out;
    }
    std::vector<Corner> corners;
    const double brim = f.b - f.t + off, far = top - f.t + f.lip;  // aba da cartola
    if (f.hat) corners.push_back({{brim, -far}}), corners.push_back({{brim, -top + off}, inner});
    else if (f.lip > 0) corners.push_back({{right, -tip}}), corners.push_back({{right, -top + off}, outer});
    else corners.push_back({{f.b, -top + off}});
    corners.push_back({{off, -top + off}, outer});
    if (f.zed) {
        const double level = top - f.t + off, left = f.t - f.b + f.t - off;
        corners.push_back({{off, level}, inner});
        if (f.lip > 0) corners.push_back({{left, level}, inner}), corners.push_back({{left, tip}});
        else corners.push_back({{f.t - f.b, level}});
    } else {
        corners.push_back({{off, top - off}, outer});
        if (f.hat) corners.push_back({{brim, top - off}, inner}), corners.push_back({{brim, far}});
        else if (f.lip > 0) corners.push_back({{right, top - off}, outer}), corners.push_back({{right, tip}});
        else corners.push_back({{f.b, top - off}});
    }
    out.push_back(corners.front().at);
    for (std::size_t i = 1; i + 1 < corners.size(); ++i) rounded(out, corners[i - 1].at, corners[i], corners[i + 1].at, arc);
    out.push_back(corners.back().at);
    return out;
}
}

Folded foldedOf(const std::string& shape, const std::vector<double>& d) {
    if (shape == "ud") return {d[0], d[1], 0, d[2]};
    if (shape == "tf") return {d[0], d[1], 0, d[2], false, false, true};
    if (shape == "cr") return {d[1], d[0], d[2], d[3], false, true};
    return {d[0], d[1], d[2], d[3], shape == "ze"};
}

bool isFolded(const std::string& shape) { return shape == "ue" || shape == "ud" || shape == "ze" || shape == "cr" || shape == "tf"; }

bool possible(const Folded& f, const char** problem) {
    const char* why = nullptr;
    const double corner = f.t + f.radius();
    const bool inward = f.lip > 0 && !f.hat;
    if (!(f.h > 0) || !(f.b > 0) || !(f.t > 0) || !(f.lip >= 0)) why = "Todas as medidas devem ser maiores que zero.";
    else if (f.hat && f.h <= 2 * corner) why = "A mesa é estreita demais para as dobras desta chapa.";
    else if (f.hat && f.b <= 2 * corner) why = "A cartola é baixa demais para as dobras desta chapa.";
    else if (f.h <= 2 * corner + (inward ? 2 * std::max(0.0, f.lip - corner) : 0)) why = "As mesas e os enrijecedores não cabem na altura.";
    else if (f.b <= (f.lip > 0 || f.tube ? 2 : 1) * corner) why = "A mesa é estreita demais para as dobras desta chapa.";
    else if (f.lip > 0 && f.lip <= corner) why = f.hat ? "A aba é curta demais para a dobra desta chapa." : "O enrijecedor é curto demais para a dobra desta chapa.";
    if (problem) *problem = why;
    return !why;
}

std::vector<Point> middleLine(const Folded& f, int arc) { return path(f, f.t / 2, arc); }

std::vector<Point> outline(const Folded& f, int arc) {
    auto out = path(f, 0, arc), inner = path(f, f.t, arc);
    out.insert(out.end(), inner.rbegin(), inner.rend());
    return out;
}

std::vector<std::vector<Point>> drawn(const Folded& f, int arc) {
    std::vector<std::vector<Point>> out;
    if (f.tube) {
        out = {path(f, 0, arc), path(f, f.t, arc)};
        for (auto& loop : out) loop.pop_back();
    } else out = {outline(f, arc)};
    const double centre = propertiesOf(f).centre;
    for (auto& loop : out)
        for (auto& q : loop) q = f.hat ? Point{q[1], centre - q[0]} : Point{q[0] - centre, q[1]};
    return out;
}

static FoldedProperties integrate(const Folded& f) {
    FoldedProperties out;
    if (!possible(f)) return out;
    const auto line = middleLine(f, 24);
    const double t = f.t;
    double first = 0, length = 0;
    // Corda e arco diferem pouco com 24 pedaços, e o comprimento se corrige sozinho na soma.
    for (std::size_t i = 1; i < line.size(); ++i) {
        const double l = std::hypot(line[i][0] - line[i - 1][0], line[i][1] - line[i - 1][1]);
        length += l, first += l * (line[i][0] + line[i - 1][0]) / 2;
    }
    out.area = length * t, out.centre = first / length, out.j = length * t * t * t / 3;
    // ∫ g dA de uma função que varia em cada pedaço: Simpson, exata até o terceiro grau.
    const auto integral = [&](auto g) {
        double sum = 0;
        for (std::size_t i = 1; i < line.size(); ++i) {
            const Point a{line[i - 1][0] - out.centre, line[i - 1][1]}, b{line[i][0] - out.centre, line[i][1]}, m{(a[0] + b[0]) / 2, (a[1] + b[1]) / 2};
            sum += std::hypot(b[0] - a[0], b[1] - a[1]) * t / 6 * (g(a, i, 0.0) + 4 * g(m, i, 0.5) + g(b, i, 1.0));
        }
        return sum;
    };
    out.ix = integral([](const Point& q, std::size_t, double) { return q[1] * q[1]; });
    out.iy = integral([](const Point& q, std::size_t, double) { return q[0] * q[0]; });
    // A espessura de cada pedaço em torno da linha média.
    for (std::size_t i = 1; i < line.size(); ++i) {
        const double dx = line[i][0] - line[i - 1][0], dy = line[i][1] - line[i - 1][1], l = std::hypot(dx, dy);
        out.ix += l * t * t * t / 12 * (dx / l) * (dx / l), out.iy += l * t * t * t / 12 * (dy / l) * (dy / l);
    }
    out.ixy = integral([](const Point& q, std::size_t, double) { return q[0] * q[1]; });
    if (f.tube) {
        // Parede fina fechada (Bredt); o empenamento é desprezado.
        double inside = 0;
        for (std::size_t i = 1; i < line.size(); ++i) inside += (line[i - 1][0] * line[i][1] - line[i][0] * line[i - 1][1]) / 2;
        out.j = 4 * inside * inside * t / length;
        out.least = std::min(out.ix, out.iy);
        out.wx = out.wxFree = out.ix / (f.h / 2), out.wyWeb = out.wyLip = out.iy / (f.b / 2);
        return out;
    }
    // Coordenada setorial com o polo em (px, 0), a partir do centro de gravidade.
    const auto sectorial = [&](double px) {
        std::vector<double> w(line.size(), 0);
        for (std::size_t i = 1; i < line.size(); ++i) {
            const double x0 = line[i - 1][0] - out.centre - px, y0 = line[i - 1][1], x1 = line[i][0] - out.centre - px, y1 = line[i][1];
            w[i] = w[i - 1] + x0 * y1 - x1 * y0;
        }
        const double mean = integral([&](const Point&, std::size_t i, double s) { return w[i - 1] + (w[i] - w[i - 1]) * s; }) / out.area;
        for (double& v : w) v -= mean;
        return w;
    };
    const auto about = sectorial(0);
    const double coupling = integral([&](const Point& q, std::size_t i, double s) { return q[1] * (about[i - 1] + (about[i] - about[i - 1]) * s); });
    // Posição do centro de cisalhamento, sempre para o lado da alma; no Z, coincide com o de gravidade.
    out.shear = f.zed ? 0 : -coupling / out.ix;
    const double sc = -out.shear;
    const auto w = sectorial(sc);
    out.cw = integral([&](const Point&, std::size_t i, double s) { const double v = w[i - 1] + (w[i] - w[i - 1]) * s; return v * v; });
    out.skew = integral([](const Point& q, std::size_t, double) { return q[0] * (q[0] * q[0] + q[1] * q[1]); }) / (2 * out.iy) - sc;
    out.least = (out.ix + out.iy) / 2 - std::hypot((out.ix - out.iy) / 2, out.ixy);
    out.wx = out.wxFree = out.ix / f.half();
    if (f.zed) {
        out.skew = 0;
        out.wyWeb = out.wyLip = out.iy / (f.b - f.t / 2);
        double worst = 0;  // tensão para o momento unitário, com os dois eixos juntos
        for (const auto& q : outline(f, 8)) worst = std::max(worst, std::abs(out.iy * q[1] - out.ixy * (q[0] - out.centre)));
        out.wxFree = std::min(out.wx, (out.ix * out.iy - out.ixy * out.ixy) / worst);
        return out;
    }
    out.wyWeb = out.iy / out.centre, out.wyLip = out.iy / (f.b - out.centre);
    return out;
}
// As ligações perguntam milhares de vezes pelo mesmo perfil: a conta sai uma vez por medida.
FoldedProperties propertiesOf(const Folded& f) {
    thread_local std::map<std::array<double, 5>, FoldedProperties> known;
    const std::array<double, 5> key{f.h, f.b, f.lip, f.t, double(f.zed) + 2 * f.hat + 4 * f.tube};
    if (const auto found = known.find(key); found != known.end()) return found->second;
    if (known.size() > 2000) known.clear();
    return known.emplace(key, integrate(f)).first->second;
}
}
