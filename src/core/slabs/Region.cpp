// Forma das lajes em planta: contorno com lados paralelos a X e Y, aberturas e os vãos que
// não são retângulos.
#include "core/slabs/Slabs.h"

#include <algorithm>
#include <cmath>

namespace viga::slabs {
namespace {
using model::PlanPoint;
constexpr double kTol = 1e-6;
constexpr double kShortest = 0.05;  // menor lado aceito
using Loop = std::vector<PlanPoint>;

bool same(double a, double b) { return std::abs(a - b) < kTol; }

double signedArea(const Loop& loop) {
    double sum = 0;
    for (std::size_t i = 0; i < loop.size(); ++i) {
        const auto &a = loop[i], &b = loop[(i + 1) % loop.size()];
        sum += (a[0] * b[1] - b[0] * a[1]) / 2;
    }
    return sum;
}

bool inside(const Loop& loop, double x, double y) {
    bool in = false;
    for (std::size_t i = 0; i < loop.size(); ++i) {
        const auto &a = loop[i], &b = loop[(i + 1) % loop.size()];
        if ((a[1] > y) != (b[1] > y) && x < a[0] + (b[0] - a[0]) * (y - a[1]) / (b[1] - a[1])) in = !in;
    }
    return in;
}

// Tira pontos repetidos e os que ficam no meio de um lado.
Loop tidy(const Loop& loop) {
    Loop out;
    for (const auto& p : loop)
        if (out.empty() || !same(p[0], out.back()[0]) || !same(p[1], out.back()[1])) out.push_back(p);
    while (out.size() > 1 && same(out.front()[0], out.back()[0]) && same(out.front()[1], out.back()[1])) out.pop_back();
    for (std::size_t i = 0; i < out.size() && out.size() > 2;) {
        const auto &a = out[(i + out.size() - 1) % out.size()], &b = out[i], &c = out[(i + 1) % out.size()];
        const bool straight = (same(a[0], b[0]) && same(b[0], c[0])) || (same(a[1], b[1]) && same(b[1], c[1]));
        if (straight) out.erase(out.begin() + static_cast<std::ptrdiff_t>(i));
        else ++i;
    }
    return out;
}

// Motivo que impede o uso do contorno.
std::string wrong(const Loop& loop) {
    if (loop.size() < 4) return "o contorno precisa de pelo menos quatro cantos";
    const std::size_t n = loop.size();
    for (std::size_t i = 0; i < n; ++i) {
        const auto &a = loop[i], &b = loop[(i + 1) % n];
        const bool alongX = same(a[1], b[1]), alongY = same(a[0], b[0]);
        if (!alongX && !alongY) return "os lados têm de ser paralelos a X ou a Y";
        if (std::abs(a[0] - b[0]) + std::abs(a[1] - b[1]) < kShortest) return "há um lado com menos de 5 cm";
        // Lados que não são vizinhos não podem se tocar.
        for (std::size_t j = i + 2; j < n; ++j) {
            if (i == 0 && j == n - 1) continue;
            const auto &c = loop[j], &d = loop[(j + 1) % n];
            const double x0 = std::max(std::min(a[0], b[0]), std::min(c[0], d[0])), x1 = std::min(std::max(a[0], b[0]), std::max(c[0], d[0]));
            const double y0 = std::max(std::min(a[1], b[1]), std::min(c[1], d[1])), y1 = std::min(std::max(a[1], b[1]), std::max(c[1], d[1]));
            if (x0 <= x1 + kTol && y0 <= y1 + kTol) return "o contorno se cruza ou encosta nele mesmo";
        }
    }
    return {};
}

void sorted(std::vector<double>& v) {
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end(), same), v.end());
}
}

Rect Region::box() const {
    Rect r{1e30, -1e30, 1e30, -1e30, z};
    for (const auto& p : outline) {
        r.x0 = std::min(r.x0, p[0]), r.x1 = std::max(r.x1, p[0]);
        r.y0 = std::min(r.y0, p[1]), r.y1 = std::max(r.y1, p[1]);
    }
    return r;
}

double Region::area() const {
    double sum = std::abs(signedArea(outline));
    for (const auto& hole : holes) sum -= std::abs(signedArea(hole));
    return sum;
}

bool Region::contains(double x, double y) const {
    if (!inside(outline, x, y)) return false;
    return std::none_of(holes.begin(), holes.end(), [&](const Loop& hole) { return inside(hole, x, y); });
}

std::vector<Rect> Region::parts(bool bandsAlongX) const {
    // Faixas entre as cotas dos cantos; em cada uma, os trechos dentro da laje.
    const int across = bandsAlongX ? 1 : 0, along = 1 - across;
    std::vector<double> cuts;
    const auto collect = [&](const Loop& loop) {
        for (const auto& p : loop) cuts.push_back(p[static_cast<std::size_t>(across)]);
    };
    collect(outline);
    for (const auto& hole : holes) collect(hole);
    sorted(cuts);
    std::vector<Rect> out;
    for (std::size_t i = 0; i + 1 < cuts.size(); ++i) {
        const double middle = (cuts[i] + cuts[i + 1]) / 2;
        std::vector<double> stops;
        const auto crossings = [&](const Loop& loop) {
            for (std::size_t k = 0; k < loop.size(); ++k) {
                const auto &a = loop[k], &b = loop[(k + 1) % loop.size()];
                const double u = a[static_cast<std::size_t>(across)], v = b[static_cast<std::size_t>(across)];
                if ((u > middle) != (v > middle)) stops.push_back(a[static_cast<std::size_t>(along)]);
            }
        };
        crossings(outline);
        for (const auto& hole : holes) crossings(hole);
        std::sort(stops.begin(), stops.end());
        for (std::size_t k = 0; k + 1 < stops.size(); k += 2) {
            Rect r;
            r.z = z;
            if (bandsAlongX) r.x0 = stops[k], r.x1 = stops[k + 1], r.y0 = cuts[i], r.y1 = cuts[i + 1];
            else r.y0 = stops[k], r.y1 = stops[k + 1], r.x0 = cuts[i], r.x1 = cuts[i + 1];
            // Continua a faixa anterior, se tiver as mesmas pontas.
            bool joined = false;
            for (auto& before : out) {
                if (bandsAlongX ? same(before.y1, r.y0) && same(before.x0, r.x0) && same(before.x1, r.x1)
                                : same(before.x1, r.x0) && same(before.y0, r.y0) && same(before.y1, r.y1)) {
                    (bandsAlongX ? before.y1 : before.x1) = bandsAlongX ? r.y1 : r.x1;
                    joined = true;
                    break;
                }
            }
            if (!joined) out.push_back(r);
        }
    }
    return out;
}

std::optional<Region> region(const model::StructuralModel& m, const model::Slab& slab, std::string* problem) {
    const auto refuse = [&](const std::string& why) -> std::optional<Region> {
        if (problem) *problem = why;
        return std::nullopt;
    };
    if (!m.nodes().count(slab.corners[0])) return refuse("o nó de referência não existe");
    const auto at = m.point3d(slab.corners[0]);
    Region out;
    out.z = at.z;
    if (slab.freeform()) {
        for (const auto& p : slab.outline) out.outline.push_back({at.x + p[0], at.y + p[1]});
    } else {
        const auto r = rectangle(m, slab.corners);
        if (!r) return refuse("os cantos não formam um retângulo nivelado com os lados paralelos a X e Y");
        out.outline = {{r->x0, r->y0}, {r->x1, r->y0}, {r->x1, r->y1}, {r->x0, r->y1}};
    }
    out.outline = tidy(out.outline);
    if (const auto why = wrong(out.outline); !why.empty()) return refuse(why);
    for (const auto& opening : slab.openings) {
        Loop hole;
        for (const auto& p : opening) hole.push_back({at.x + p[0], at.y + p[1]});
        hole = tidy(hole);
        if (const auto why = wrong(hole); !why.empty()) return refuse("abertura: " + why);
        // Inteira dentro da laje e longe das outras aberturas.
        Region own{at.z, hole, {}};
        double covered = 0;
        for (const Rect& r : own.parts())
            for (const Rect& s : out.parts())
                covered += std::max(0.0, std::min(r.x1, s.x1) - std::max(r.x0, s.x0)) *
                           std::max(0.0, std::min(r.y1, s.y1) - std::max(r.y0, s.y0));
        if (covered < own.area() - 1e-6) return refuse("abertura fora da laje ou sobre outra abertura: ajuste o contorno");
        for (const auto& p : hole)
            for (std::size_t k = 0; k < out.outline.size(); ++k) {
                const auto &a = out.outline[k], &b = out.outline[(k + 1) % out.outline.size()];
                if (p[0] > std::min(a[0], b[0]) - kTol && p[0] < std::max(a[0], b[0]) + kTol && p[1] > std::min(a[1], b[1]) - kTol &&
                    p[1] < std::max(a[1], b[1]) + kTol)
                    return refuse("a abertura encosta na borda: desenhe o contorno já recortado");
            }
        out.holes.push_back(std::move(hole));
    }
    return out;
}

bool overlap(const Region& a, double x0, double x1, double y0, double y1) {
    for (const Rect& r : a.parts())
        if (r.x0 < x1 - kTol && r.x1 > x0 + kTol && r.y0 < y1 - kTol && r.y1 > y0 + kTol) return true;
    return false;
}

bool overlap(const Region& a, const Region& b) {
    if (!same(a.z, b.z)) return false;
    const auto parts = b.parts();
    return std::any_of(parts.begin(), parts.end(), [&](const Rect& r) { return overlap(a, r.x0, r.x1, r.y0, r.y1); });
}

bool meshedFloor(const model::StructuralModel& m, double z, const MeshOptions& mesh) {
    for (const auto& [id, slab] : m.slabs()) {
        if (!m.nodes().count(slab.corners[0]) || !same(m.point3d(slab.corners[0]).z, z)) continue;
        if (mesh.all || slab.needsMesh()) return true;
    }
    return false;
}

std::vector<Region> irregularBays(const model::StructuralModel& m) {
    std::vector<Region> out;
    std::vector<double> levels;
    for (const auto& [id, n] : m.nodes()) levels.push_back(m.point3d(id).z);
    sorted(levels);
    std::vector<Region> taken;
    for (const auto& [id, slab] : m.slabs())
        if (auto r = region(m, slab)) taken.push_back(std::move(*r));
    for (const double z : levels) {
        const auto lines = linesAt(m, z);
        if (lines.size() < 6) continue;  // um L fechado tem pelo menos seis lados
        std::vector<double> xs, ys;
        for (const auto& line : lines) {
            (line.alongX ? ys : xs).push_back(line.at);
            (line.alongX ? xs : ys).insert((line.alongX ? xs : ys).end(), {line.from, line.to});
        }
        sorted(xs), sorted(ys);
        const int nx = static_cast<int>(xs.size()) - 1, ny = static_cast<int>(ys.size()) - 1;
        if (nx < 1 || ny < 1) continue;
        const auto barrier = [&](bool alongX, double at, double middle) {
            return std::any_of(lines.begin(), lines.end(), [&](const Line& l) {
                return l.alongX == alongX && same(l.at, at) && middle > l.from && middle < l.to;
            });
        };
        const auto xm = [&](int i) { return (xs[static_cast<std::size_t>(i)] + xs[static_cast<std::size_t>(i + 1)]) / 2; };
        const auto ym = [&](int j) { return (ys[static_cast<std::size_t>(j)] + ys[static_cast<std::size_t>(j + 1)]) / 2; };
        std::vector<int> mark(static_cast<std::size_t>(nx * ny), 0);
        int next = 0;
        for (int start = 0; start < nx * ny; ++start) {
            if (mark[static_cast<std::size_t>(start)]) continue;
            // Células ligadas sem viga entre elas; se chegar à borda da malha, o vão é aberto.
            std::vector<int> cells{start};
            mark[static_cast<std::size_t>(start)] = ++next;
            bool open = false;
            for (std::size_t k = 0; k < cells.size(); ++k) {
                const int i = cells[k] % nx, j = cells[k] / nx;
                const struct { int di, dj; bool alongX; double at, middle; } ways[] = {
                    {-1, 0, false, xs[static_cast<std::size_t>(i)], ym(j)}, {1, 0, false, xs[static_cast<std::size_t>(i + 1)], ym(j)},
                    {0, -1, true, ys[static_cast<std::size_t>(j)], xm(i)}, {0, 1, true, ys[static_cast<std::size_t>(j + 1)], xm(i)}};
                for (const auto& way : ways) {
                    if (barrier(way.alongX, way.at, way.middle)) continue;
                    const int a = i + way.di, b = j + way.dj;
                    if (a < 0 || b < 0 || a >= nx || b >= ny) {
                        open = true;
                        continue;
                    }
                    auto& other = mark[static_cast<std::size_t>(b * nx + a)];
                    if (!other) other = next, cells.push_back(b * nx + a);
                }
            }
            if (open) continue;
            // Contorno: lados das células que dão para fora, encadeados.
            const auto own = [&](int i, int j) {
                return i >= 0 && j >= 0 && i < nx && j < ny && mark[static_cast<std::size_t>(j * nx + i)] == next;
            };
            std::map<std::pair<int, int>, std::vector<std::pair<int, int>>> after;
            for (const int c : cells) {
                const int i = c % nx, j = c / nx;
                if (!own(i, j - 1)) after[{i, j}].push_back({i + 1, j});
                if (!own(i + 1, j)) after[{i + 1, j}].push_back({i + 1, j + 1});
                if (!own(i, j + 1)) after[{i + 1, j + 1}].push_back({i, j + 1});
                if (!own(i - 1, j)) after[{i, j + 1}].push_back({i, j});
            }
            std::vector<Loop> loops;
            bool simple = true;
            while (!after.empty() && simple) {
                Loop loop;
                auto at = after.begin()->first;
                const auto first = at;
                do {
                    const auto step = after.find(at);
                    if (step == after.end() || step->second.size() != 1) {
                        simple = false;
                        break;
                    }
                    loop.push_back({xs[static_cast<std::size_t>(at.first)], ys[static_cast<std::size_t>(at.second)]});
                    at = step->second.front();
                    after.erase(step);
                } while (at != first);
                loops.push_back(tidy(loop));
            }
            if (!simple || loops.empty()) continue;
            Region r;
            r.z = z;
            for (auto& loop : loops) (signedArea(loop) > 0 ? r.outline : r.holes.emplace_back()) = loop;
            if (r.outline.size() <= 4 && r.holes.empty()) continue;  // retângulo: é um vão comum
            if (!wrong(r.outline).empty()) continue;
            if (std::none_of(taken.begin(), taken.end(), [&](const Region& t) { return overlap(t, r); })) out.push_back(std::move(r));
        }
    }
    return out;
}
}
