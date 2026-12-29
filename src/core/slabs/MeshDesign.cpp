#include "core/slabs/MeshDesign.h"

#include "core/concrete/Formulas.h"
#include "core/concrete/Supports.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>

namespace viga::slabs {
namespace {
using model::StructuralModel;
constexpr double kGammaF = 1.4, kCreep = 1.32;

std::string fixed(double value, int places) {
    char text[64];
    std::snprintf(text, sizeof text, "%.*f", places, value);
    std::string out = text;
    std::replace(out.begin(), out.end(), '.', ',');
    return out;
}

// O campo de uma laje, com a posição dela na malha do piso.
struct Sheet {
    PlateField field;
    int i0 = 0, j0 = 0;
    const PlatePoint* at(int i, int j) const {
        i -= i0, j -= j0;
        return i < 0 || j < 0 || i > field.nx || j > field.ny ? nullptr : &field.at(i, j);
    }
    bool cell(int i, int j) const {
        i -= i0, j -= j0;
        return i >= 0 && j >= 0 && i < field.nx && j < field.ny && field.covers(i, j);
    }
};

// Trechos da malha com viga.
struct Beams {
    std::set<std::pair<int, int>> x, y;  // começo do trecho, por direção
};

// Polígono convexo em volta do pilar, a partir do centro dele, no sentido anti-horário.
std::vector<Point2> convexHull(std::vector<std::array<double, 2>> points, double cx, double cy) {
    for (auto& p : points) p[0] -= cx, p[1] -= cy;
    std::sort(points.begin(), points.end());
    const auto turns = [](const Point2& a, const Point2& b, const Point2& c) {
        return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]) > 1e-12;
    };
    std::vector<Point2> out;
    for (int pass = 0; pass < 2; ++pass) {
        const std::size_t base = out.size();
        for (const auto& p : points) {
            while (out.size() >= base + 2 && !turns(out[out.size() - 2], out.back(), p)) out.pop_back();
            out.push_back(p);
        }
        out.pop_back();
        std::reverse(points.begin(), points.end());
    }
    return out;
}

double normalMoment(const PlatePoint& p, bool alongX, std::size_t l) { return alongX ? p.my[l] : p.mx[l]; }

// Maior média de um valor ao longo de uma linha, numa janela: os picos sobre pilares e cantos
// são da malha, e as barras vizinhas dividem o esforço.
double windowed(const std::vector<double>& s, const std::vector<double>& v, double window) {
    if (s.size() < 2) return v.empty() ? 0 : v.front();
    std::vector<double> sum(s.size(), 0);
    for (std::size_t i = 1; i < s.size(); ++i) sum[i] = sum[i - 1] + (v[i] + v[i - 1]) / 2 * (s[i] - s[i - 1]);
    const double whole = s.back() - s.front();
    if (whole <= window) return sum.back() / whole;
    double best = 0;
    for (std::size_t a = 0, b = 0; a < s.size(); ++a) {
        while (b < s.size() && s[b] - s[a] < window - 1e-9) ++b;
        if (b == s.size()) break;
        best = std::max(best, (sum[b] - sum[a]) / (s[b] - s[a]));
    }
    // A última janela.
    std::size_t a = s.size() - 1;
    while (a > 0 && s.back() - s[a] < window - 1e-9) --a;
    return std::max(best, (sum.back() - sum[a]) / (s.back() - s[a]));
}
}

void designMeshed(const StructuralModel& m, const FloorSolution& floor, const std::vector<SlabDesign*>& slabs, double gammaG,
                  double gammaQ, const std::vector<Swing>& swings) {
    if (!floor.error.empty()) {
        for (SlabDesign* d : slabs) d->errors.push_back(floor.error + ".");
        return;
    }
    const int nx = floor.nx(), ny = floor.ny();
    const auto X = [&](int i) { return floor.xs[static_cast<std::size_t>(i)]; };
    const auto Y = [&](int j) { return floor.ys[static_cast<std::size_t>(j)]; };
    // O que o vento soma em cada nó da malha, por metro, já dividido por γf: barras em X e em Y.
    std::vector<const Swing*> cases;
    for (const auto& s : swings)
        if (std::abs(s.z - floor.z) < 1e-3) cases.push_back(&s);
    const SwingField wind = swingField(m, floor.z, cases);
    std::vector<std::array<double, 2>> swaying(floor.xs.size() * floor.ys.size());
    if (!wind.peak.empty())
        for (int j = 0; j <= ny; ++j)
            for (int i = 0; i <= nx; ++i) {
                const auto peak = wind.at(X(i), Y(j));
                swaying[static_cast<std::size_t>(j * (nx + 1) + i)] = {peak[0] / kGammaF, peak[1] / kGammaF};
            }
    const auto swayAt = [&](int i, int j, bool alongX) { return swaying[static_cast<std::size_t>(j * (nx + 1) + i)][alongX ? 0 : 1]; };
    const auto indexOf = [](const std::vector<double>& v, double at) {
        return static_cast<int>(std::lower_bound(v.begin(), v.end(), at - 1e-6) - v.begin());
    };
    Beams beams;
    for (const auto& s : floor.supports)
        for (int k = indexOf(s.alongX ? floor.xs : floor.ys, s.from); k < indexOf(s.alongX ? floor.xs : floor.ys, s.to); ++k) {
            const int lane = indexOf(s.alongX ? floor.ys : floor.xs, s.at);
            s.alongX ? beams.x.insert({k, lane}) : beams.y.insert({lane, k});
        }
    // Pilares e encontros de vigas: junto deles a placa elástica tem picos, que o concreto real,
    // fissurado, espalha. Os momentos valem pela média da faixa, e o cortante, no contorno a 2d.
    struct Stiff {
        double x = 0, y = 0, side = 0.2;
    };
    std::vector<Stiff> stiff;
    for (const auto& [id, _] : m.nodes()) {
        const auto at = m.point3d(id);
        if (std::abs(at.z - floor.z) > 1e-4) continue;
        bool alongX = false, alongY = false, pillar = false;
        Stiff s{at.x, at.y};
        for (const auto& [bar, e] : m.elements()) {
            if (e.start != id && e.end != id) continue;
            const auto a = m.point3d(e.start), b = m.point3d(e.end);
            if (std::abs(a.z - b.z) > 1e-6) {
                pillar = true;
                const auto section = m.sections().find(e.section);
                if (section != m.sections().end() && section->second.shape == "circle" && !section->second.dimensions.empty())
                    s.side = std::max(s.side, section->second.dimensions[0]);
                else if (section != m.sections().end() && section->second.dimensions.size() >= 2 && section->second.shape == "rectangle")
                    s.side = std::max(s.side, std::min(section->second.dimensions[0], section->second.dimensions[1]));
            } else {
                (std::abs(a.y - b.y) < 1e-6 ? alongX : alongY) = true;
            }
        }
        if (pillar || (alongX && alongY)) stiff.push_back(s);
    }
    const auto nearStiff = [&](double x, double y, double depth) {
        return std::any_of(stiff.begin(), stiff.end(), [&](const Stiff& s) { return std::hypot(x - s.x, y - s.y) < 2 * depth + s.side / 2; });
    };
    std::map<int, Sheet> sheets;
    std::map<int, SlabDesign*> designOf;
    for (SlabDesign* d : slabs) {
        Sheet s;
        s.field = fieldOf(floor, d->id, gammaG / kGammaF, gammaQ / kGammaF, true);
        s.i0 = indexOf(floor.xs, s.field.points.front().x), s.j0 = indexOf(floor.ys, s.field.points.front().y);
        d->field = s.field;
        sheets.emplace(d->id, std::move(s));
        designOf[d->id] = d;
    }

    // Pilares sem viga: a laje de menor número entre as que encostam neles responde pelo conjunto.
    const auto ownerAt = [&](int i, int j) { return i < 0 || j < 0 || i >= nx || j >= ny ? 0 : floor.owner[static_cast<std::size_t>(j * nx + i)]; };
    const auto touching = [&](int grid) {
        std::set<int> out;
        const int i = grid % (nx + 1), j = grid / (nx + 1);
        for (int k = 0; k < 4; ++k)
            if (const int id = ownerAt(i - k % 2, j - k / 2)) out.insert(id);
        return out;
    };
    std::map<int, std::vector<const FloorSolution::Pillar*>> pillarsOf;
    for (const auto& p : floor.columns)
        for (int id : touching(p.grid)) pillarsOf[id].push_back(&p);

    // Vão de referência, balanços e momentos da laje; as barras vêm depois, com tudo à mão.
    for (SlabDesign* d : slabs) {
        const Sheet& own = sheets.at(d->id);
        const model::Slab& slab = m.slabs().at(d->id);
        const double h = slab.thickness, window = std::max(3 * h, 0.6);
        const auto near = [&](double x, double y) {
            double best = 1e30;
            for (const auto& s : floor.supports) {
                if (s.before != d->id && s.after != d->id) continue;
                const double along = s.alongX ? x : y, across = s.alongX ? y : x;
                const double off = std::max({s.from - along, along - s.to, 0.0});
                best = std::min(best, std::hypot(off, across - s.at));
            }
            for (int n : floor.pillars) best = std::min(best, std::hypot(x - X(n % (nx + 1)), y - Y(n / (nx + 1))));
            return best;
        };
        std::set<std::pair<int, int>> points;  // nós da laje
        for (int j = own.j0; j < own.j0 + own.field.ny; ++j)
            for (int i = own.i0; i < own.i0 + own.field.nx; ++i)
                if (own.cell(i, j))
                    for (int k = 0; k < 4; ++k) points.insert({i + k % 2, j + k / 2});
        for (const auto& [i, j] : points) d->span = std::max(d->span, 2 * near(X(i), Y(j)));
        if (d->span > 1e29) {
            // Só se apoia nas lajes vizinhas.
            const Rect r = d->rect;
            d->span = std::min(r.lx(), r.ly());
            d->notes.push_back("Sem viga nem pilar nesta laje: ela se apoia nas vizinhas.");
        }
        // Em balanço: junto da borda livre, a laje não alcança viga dos dois lados.
        const auto anySlab = [&](int i, int j) { return i >= 0 && j >= 0 && i < nx && j < ny && floor.owner[static_cast<std::size_t>(j * nx + i)]; };
        const auto reaches = [&](int i, int j, bool alongX, int step) {
            while (true) {
                const bool beam = alongX ? beams.y.count({step > 0 ? i + 1 : i, j}) > 0 : beams.x.count({i, step > 0 ? j + 1 : j}) > 0;
                if (beam) return true;
                (alongX ? i : j) += step;
                if (!anySlab(i, j)) return false;
            }
        };
        const auto& pillars = pillarsOf[d->id];
        // Sobre pilares, a borda livre só é balanço se passa do último pilar por mais de 3h.
        const auto beyondPillars = [&](double edge, bool alongX) {
            double off = 1e30;
            for (const auto* p : pillars) off = std::min(off, std::abs(edge - (alongX ? Y(p->grid / (nx + 1)) : X(p->grid % (nx + 1)))));
            for (const auto& s : floor.supports)
                if ((s.before == d->id || s.after == d->id) && s.alongX == alongX) off = std::min(off, std::abs(edge - s.at));
            return off > std::max(3 * h, 0.5);
        };
        for (int j = own.j0; j < own.j0 + own.field.ny && !d->cantilever; ++j)
            for (int i = own.i0; i < own.i0 + own.field.nx && !d->cantilever; ++i) {
                if (!own.cell(i, j)) continue;
                if (!pillars.empty()) {
                    d->cantilever = (!anySlab(i, j - 1) && !beams.x.count({i, j}) && beyondPillars(Y(j), true)) ||
                                    (!anySlab(i, j + 1) && !beams.x.count({i, j + 1}) && beyondPillars(Y(j + 1), true)) ||
                                    (!anySlab(i - 1, j) && !beams.y.count({i, j}) && beyondPillars(X(i), false)) ||
                                    (!anySlab(i + 1, j) && !beams.y.count({i + 1, j}) && beyondPillars(X(i + 1), false));
                    continue;
                }
                const bool freeX = (!anySlab(i, j - 1) && !beams.x.count({i, j})) || (!anySlab(i, j + 1) && !beams.x.count({i, j + 1}));
                const bool freeY = (!anySlab(i - 1, j) && !beams.y.count({i, j})) || (!anySlab(i + 1, j) && !beams.y.count({i + 1, j}));
                if (!freeX && !freeY) continue;
                const bool spansX = reaches(i, j, true, 1) && reaches(i, j, true, -1), spansY = reaches(i, j, false, 1) && reaches(i, j, false, -1);
                if (!spansX && !spansY) d->cantilever = true;
            }
        if (d->cantilever && h < 0.19 - 1e-9) d->gammaN = 1.95 - 5 * std::max(h, 0.10);

        for (const auto& s : floor.supports) {
            if (s.before != d->id && s.after != d->id) continue;
            SlabDesign::Line line;
            line.support = s;
            const auto& along = s.alongX ? floor.xs : floor.ys;
            const int lane = indexOf(s.alongX ? floor.ys : floor.xs, s.at), k0 = indexOf(along, s.from), k1 = indexOf(along, s.to);
            std::vector<double> where, value;
            for (int k = k0; k <= k1; ++k) {
                double worst = 0;
                for (const int id : {s.before, s.after}) {
                    if (!id) continue;
                    const auto* p = s.alongX ? sheets.at(id).at(k, lane) : sheets.at(id).at(lane, k);
                    if (!p) continue;
                    const double top = -normalMoment(*p, s.alongX, 0) + (s.alongX ? swayAt(k, lane, false) : swayAt(lane, k, true));
                    if (top > 0) worst = std::max(worst, top + std::abs(p->mxy[0]));
                }
                where.push_back(along[static_cast<std::size_t>(k)]), value.push_back(worst);
            }
            // As barras são iguais em todo o apoio. Vale o maior entre a média em meio vão da viga,
            // como na faixa dos pilares das lajes lisas, e o pico longe dos pontos rígidos.
            std::vector<double> stops{s.from, s.to};
            for (const Stiff& p : stiff) {
                const double t = s.alongX ? p.x : p.y;
                if (std::abs((s.alongX ? p.y : p.x) - s.at) < 1e-4 && t > s.from + 1e-6 && t < s.to - 1e-6) stops.push_back(t);
            }
            std::sort(stops.begin(), stops.end());
            double bay = 0;
            for (std::size_t k = 1; k < stops.size(); ++k) bay = std::max(bay, stops[k] - stops[k - 1]);
            line.moment = windowed(where, value, std::max(window, bay / 2));
            std::vector<double> clearAt, clear;
            for (std::size_t k = 0; k <= where.size(); ++k) {
                if (k < where.size() && !nearStiff(s.alongX ? where[k] : s.at, s.alongX ? s.at : where[k], h)) {
                    clearAt.push_back(where[k]), clear.push_back(value[k]);
                    continue;
                }
                if (clearAt.size() > 1) line.moment = std::max(line.moment, windowed(clearAt, clear, window));
                clearAt.clear(), clear.clear();
            }
            // Até onde a face de cima fica tracionada, para dentro desta laje.
            for (const bool forward : {false, true}) {
                if ((forward ? s.after : s.before) != d->id) continue;
                for (int k = k0; k <= k1; ++k) {
                    if (value[static_cast<std::size_t>(k - k0)] < 0.2 * line.moment || !(line.moment > 0)) continue;
                    int n = lane;
                    const auto inside = [&](int step) {  // há laje entre a linha n e a seguinte
                        const int cell = forward ? step : step - 1;
                        return s.alongX ? own.cell(k, cell) || own.cell(k - 1, cell) : own.cell(cell, k) || own.cell(cell, k - 1);
                    };
                    while (inside(n)) {
                        n += forward ? 1 : -1;
                        const auto* p = s.alongX ? own.at(k, n) : own.at(n, k);
                        if (!p || -normalMoment(*p, s.alongX, 0) <= 0.02 * line.moment) break;
                    }
                    line.reach = std::max(line.reach, std::abs((s.alongX ? Y(n) : X(n)) - s.at));
                }
            }
            // Cortante desta laje em cada lado do apoio.
            for (const bool forward : {false, true}) {
                if ((forward ? s.after : s.before) != d->id) continue;
                std::vector<double> given(static_cast<std::size_t>(k1 - k0 + 1), 0);
                const auto found = floor.given.find(d->id);
                if (found == floor.given.end()) continue;
                for (const auto& g : found->second) {
                    const int i = g.node % (nx + 1), j = g.node / (nx + 1);
                    if ((s.alongX ? j : i) != lane) continue;
                    // Lado do elemento em relação à linha, e de que lado do nó ele fica ao longo dela.
                    const bool low = s.alongX ? g.corner < 2 : g.corner == 0 || g.corner == 3;
                    const bool starts = s.alongX ? g.corner == 0 || g.corner == 3 : g.corner < 2;
                    if (low != forward) continue;
                    const int k = s.alongX ? i : j;
                    if (k < k0 || k > k1 || (k == k0 && !starts) || (k == k1 && starts)) continue;
                    given[static_cast<std::size_t>(k - k0)] += gammaG * g.force[kDead] + gammaQ * g.force[kLive];
                }
                std::vector<double> at, per;
                for (int k = k0 + 1; k <= k1; ++k) {
                    if (k == k1 || nearStiff(s.alongX ? along[static_cast<std::size_t>(k)] : s.at, s.alongX ? s.at : along[static_cast<std::size_t>(k)], h)) {
                        if (!at.empty()) line.shear = std::max(line.shear, windowed(at, per, window));
                        at.clear(), per.clear();
                        continue;
                    }
                    const double width = (along[static_cast<std::size_t>(k + 1)] - along[static_cast<std::size_t>(k - 1)]) / 2;
                    at.push_back(along[static_cast<std::size_t>(k)]), per.push_back(std::max(0.0, given[static_cast<std::size_t>(k - k0)] / width));
                }
            }
            // Junto de um ponto rígido: tudo o que a laje entrega ali, repartido no contorno a 2d
            // que passa por dentro dela.
            const double depth = d->d > 0 ? d->d : h - slab.cover - 0.005;
            for (const Stiff& p : stiff) {
                const double t = s.alongX ? p.x : p.y, reach = 2 * depth + p.side / 2;
                if (std::abs((s.alongX ? p.y : p.x) - s.at) > 1e-4 || t < s.from - 1e-6 || t > s.to + 1e-6) continue;
                const auto found = floor.given.find(d->id);
                if (found == floor.given.end()) continue;
                double force = 0;
                for (const auto& g : found->second)
                    if (std::hypot(X(g.node % (nx + 1)) - p.x, Y(g.node / (nx + 1)) - p.y) < reach)
                        force += gammaG * g.force[kDead] + gammaQ * g.force[kLive];
                int inside = 0;
                constexpr int kSamples = 72;
                for (int k = 0; k < kSamples; ++k) {
                    const double angle = 2 * std::numbers::pi * (k + 0.5) / kSamples;
                    inside += d->region.contains(p.x + reach * std::cos(angle), p.y + reach * std::sin(angle));
                }
                const double contour = (2 * std::numbers::pi * 2 * depth + 4 * p.side) * inside / kSamples;
                if (contour > 0) line.shear = std::max(line.shear, force / contour);
            }
            d->lines.push_back(line);
        }
    }

    std::vector<std::pair<Rect, bool>> patches;  // barras de cima sobre os pilares, e a direção delas
    for (SlabDesign* d : slabs) {
        const Sheet& own = sheets.at(d->id);
        const model::Slab& slab = m.slabs().at(d->id);
        const auto& material = m.materials().at(slab.material);
        const double h = slab.thickness;
        concrete::Params p;
        p.fck = d->fck, p.cover = slab.cover;
        const double phiGuess = slab.phi > 0 ? slab.phi : 0.008;
        const double dx = h - slab.cover - phiGuess / 2, dy = h - slab.cover - 1.5 * phiGuess;
        d->d = dx;
        if (!(dy > 0.02)) {
            d->errors.push_back("Laje fina demais para o cobrimento escolhido.");
            continue;
        }
        std::array<double, 2> reversal{};  // sobre os pilares, o vento tracionando embaixo
        const double rho = concrete::minimumRatio(d->fck), hook = std::max(0.0, h - 2 * slab.cover);
        const auto steel = [&](SlabFace face, double design, double depth, double least) {
            SlabSteel s;
            s.face = face, s.placed = true;
            s.md = design;
            double area = concrete::requiredSteel(p, 1.0, depth, s.md);
            if (area < 0) {
                d->failures.push_back("Momento alto demais para a espessura (x/d > 0,45): aumente h ou o fck.");
                area = concrete::requiredSteel(p, 1.0, depth, s.md * 0.5);
                if (area < 0) area = 0.02 * depth;
            }
            s.required = std::max(area, least * h);
            s = face == SlabFace::Column ? chooseColumnBars(s, slab.phi, h) : chooseBars(s, slab.phi, h);
            if (!s.enough())
                d->failures.push_back(face == SlabFace::Column ? "Armadura sobre o pilar não cabe (bitola até h/8 e 20 mm, a cada 8 cm no mínimo): aumente a espessura." : "Armadura não cabe (bitola até h/8 e 12,5 mm, espaçamento de 8 cm no mínimo): "
                                      "aumente a espessura ou troque a bitola.");
            return s;
        };
        const auto put = [&](SlabSteel s, bool alongX, const Rect& band, double length) {
            s.alongX = alongX, s.band = band;
            if (s.enough()) {
                const double across = alongX ? band.ly() : band.lx();
                s.bars = std::max(1, static_cast<int>(std::ceil(across / s.spacing - 1e-6)));
                s.length = length;
                s.mass = s.bars * s.length * concrete::barMass(s.diameter);
            }
            d->steel.push_back(s);
        };
        const auto onPillar = [&](const FloorSolution::Pillar& pillar) {
            const int i0 = pillar.grid % (nx + 1), j0 = pillar.grid / (nx + 1);
            const double x0 = X(i0), y0 = Y(j0);
            SlabColumn c;
            c.node = pillar.node;
            for (const model::ElementId id : m.elementsOf(pillar.node)) {
                if (!m.vertical(id)) continue;
                const auto& e = m.elements().at(id);
                const auto far = m.point3d(e.start == pillar.node ? e.end : e.start);
                if (!c.element || far.z < floor.z) c.element = id;
            }
            const std::string name = c.element ? m.elementName(c.element) : "apoio";
            const auto outline = c.element ? concrete::columnPlan(m, c.element) : std::vector<std::array<double, 2>>{};
            if (outline.empty()) {
                d->failures.push_back("Apoiada direto em " + name + ", sem seção: dê uma seção ao pilar para calcular a punção.");
                return;
            }
            // Contorno do pilar a partir do centro dele, que pode não estar no prumo do nó.
            Rect box{1e30, -1e30, 1e30, -1e30};
            for (const auto& q : outline) box = {std::min(box.x0, q[0]), std::max(box.x1, q[0]), std::min(box.y0, q[1]), std::max(box.y1, q[1])};
            const double sx = (box.x0 + box.x1) / 2, sy = (box.y0 + box.y1) / 2;
            c.x = x0 + sx, c.y = y0 + sy;
            auto& in = c.input;
            if (m.sections().at(m.elements().at(c.element).section).shape == "circle") in.column = {{{0, 0}}, box.lx() / 2};
            else in.column.hull = convexHull(outline, sx, sy);
            in.h = h, in.fck = d->fck, in.cover = slab.cover;
            in.inside = [&floor, x = c.x, y = c.y](double dx_, double dy_) { return floor.slabAt(x + dx_, y + dy_) != 0; };
            for (const auto& [id, other] : designOf)
                for (const auto& hole : other->region.holes) {
                    auto& near = in.openings.emplace_back();
                    for (const auto& q : hole) near.push_back({q[0] - c.x, q[1] - c.y});
                }

            // Momento que traciona em cima, num nó da malha, para barras paralelas a X ou a Y.
            const auto hogging = [&](int i, int j, bool alongX) {
                double worst = 0;
                for (int id : touching(j * (nx + 1) + i))
                    if (const auto* q = sheets.at(id).at(i, j)) worst = std::max(worst, std::abs(q->mxy[0]) - (alongX ? q->mx[0] : q->my[0]) + swayAt(i, j, alongX));
                return worst;
            };
            // E o que o vento traciona embaixo, contra metade do momento das cargas verticais.
            const auto sagging = [&](int i, int j, bool alongX) {
                double least = 1e30;
                for (int id : touching(j * (nx + 1) + i))
                    if (const auto* q = sheets.at(id).at(i, j)) least = std::min(least, -(alongX ? q->mx[0] : q->my[0]));
                return least > 1e29 ? 0.0 : std::max(0.0, swayAt(i, j, alongX) - 0.5 * std::max(least, 0.0));
            };
            // Até a borda da laje, a partir do pilar, em X ou em Y; e até o próximo pilar ou viga.
            struct Side { double edge = 0, bay = 0; bool open = true; };
            const auto sideOf = [&](bool alongX, int step) {
                Side out;
                int i = i0, j = j0;
                while (true) {
                    const bool slabAhead = alongX ? ownerAt(step > 0 ? i : i - 1, j) || ownerAt(step > 0 ? i : i - 1, j - 1)
                                                  : ownerAt(i, step > 0 ? j : j - 1) || ownerAt(i - 1, step > 0 ? j : j - 1);
                    if (!slabAhead) break;
                    (alongX ? i : j) += step;
                }
                out.edge = alongX ? std::abs(X(i) - x0) : std::abs(Y(j) - y0);
                double next = 1e30;
                for (const auto& other : floor.columns) {
                    const double ox = X(other.grid % (nx + 1)) - x0, oy = Y(other.grid / (nx + 1)) - y0;
                    const double ahead = (alongX ? ox : oy) * step, off = std::abs(alongX ? oy : ox);
                    if (ahead > 0.3 && off <= 0.35 * ahead) next = std::min(next, ahead);
                }
                for (const auto& s : floor.supports) {
                    if (s.alongX == alongX) continue;
                    const double ahead = (s.at - (alongX ? x0 : y0)) * step, t = alongX ? y0 : x0;
                    if (ahead > 0.3 && t > s.from - 1e-6 && t < s.to + 1e-6) next = std::min(next, ahead);
                }
                out.open = next > out.edge + 1e-6;
                out.bay = out.open ? out.edge : next;
                return out;
            };
            const std::array<Side, 2> alongXSides{sideOf(true, -1), sideOf(true, 1)}, alongYSides{sideOf(false, -1), sideOf(false, 1)};
            double phi = slab.phi > 0 ? std::max(slab.phi, 0.008) : 0.0125;
            std::array<double, 2> depth{}, ratio{};
            std::vector<SlabSteel> bars;
            for (int pass = 0; pass < 2; ++pass) {
                depth = {h - slab.cover - phi / 2, h - slab.cover - 1.5 * phi};
                bars.clear();
                const double mean = (depth[0] + depth[1]) / 2;
                double thickest = 0;
                for (const bool alongX : {true, false}) {
                    const auto& across = alongX ? alongYSides : alongXSides;  // perpendicular às barras
                    const auto& along = alongX ? alongXSides : alongYSides;
                    // Momento ao longo da linha que passa pelo pilar.
                    std::vector<double> at, value, below;
                    for (int k = 0; k <= (alongX ? ny : nx); ++k) {
                        const double t = alongX ? Y(k) - y0 : X(k) - x0;
                        if (t < -across[0].edge - 1e-6 || t > across[1].edge + 1e-6) continue;
                        at.push_back(t), value.push_back(alongX ? hogging(i0, k, true) : hogging(k, j0, false));
                        below.push_back(alongX ? sagging(i0, k, true) : sagging(k, j0, false));
                    }
                    const auto average = [&](double a, double b) {
                        if (b - a < 1e-6 || at.size() < 2) return 0.0;
                        double sum = 0;
                        for (std::size_t k = 1; k < at.size(); ++k) {
                            const double u = std::max(a, at[k - 1]), v = std::min(b, at[k]);
                            if (v <= u) continue;
                            const double slope = (value[k] - value[k - 1]) / (at[k] - at[k - 1]);
                            sum += (value[k - 1] + slope * ((u + v) / 2 - at[k - 1])) * (v - u);
                        }
                        return sum / (b - a);
                    };
                    // Quanto as barras da faixa de a até b andam para cada lado do pilar: até onde o
                    // concreto sozinho aguenta com folga.
                    const double quiet = 0.45 * 0.7 * concrete::fctm(d->fck) * h * h / 6 / kGammaF;
                    const auto reach = [&](std::size_t side, double fraction, double a, double b) {
                        const int step = side ? 1 : -1;
                        const auto worstIn = [&](int along_) {
                            double worst = 0;
                            for (int k = 0; k <= (alongX ? ny : nx); ++k) {
                                const double t = alongX ? Y(k) - y0 : X(k) - x0;
                                if (t > a - 1e-6 && t < b + 1e-6) worst = std::max(worst, alongX ? hogging(along_, k, true) : hogging(k, along_, false));
                            }
                            return worst;
                        };
                        int n = alongX ? i0 : j0;
                        double far = 0;
                        while (far < along[side].edge - 1e-6) {
                            n += step;
                            far = std::abs(alongX ? X(n) - x0 : Y(n) - y0);
                            if (worstIn(n) <= quiet) break;
                        }
                        const double wanted = std::max(far + h + 10 * phi, fraction * along[side].bay);
                        return std::min(along[side].open ? 1e30 : 0.5 * along[side].bay, std::min(wanted, along[side].edge - slab.cover));
                    };
                    const auto half = [&](std::size_t side) { return (side ? 1 : -1) * (alongX ? (side ? box.y1 : box.y0) : (side ? box.x1 : box.x0)); };
                    std::array<std::array<double, 3>, 2> limit{};  // fim de cada faixa, dos dois lados
                    for (std::size_t side = 0; side < 2; ++side) {
                        const Side &own_ = across[side], &other = across[1 - side];
                        const double inner = std::min(std::max(half(side), 0.0) + 3 * mean, own_.edge);
                        const double reference = own_.open ? (other.open ? 4 * own_.edge : other.bay) : own_.bay;
                        const double strip = std::clamp(0.25 * reference, inner, std::max(inner, own_.edge));
                        limit[side] = {inner, strip, std::max(strip, own_.open ? own_.edge : own_.bay / 2)};
                    }
                    const auto lay = [&](double a, double b, double fraction, double least, double design) {
                        if (b - a < 0.05) return SlabSteel{};
                        SlabSteel s = steel(SlabFace::Column, design, depth[alongX ? 0 : 1], least);
                        const double low = reach(0, fraction, a, b), high = reach(1, fraction, a, b);
                        const Rect band = alongX ? Rect{x0 - low, x0 + high, y0 + a, y0 + b, floor.z} : Rect{x0 + a, x0 + b, y0 - low, y0 + high, floor.z};
                        s.alongX = alongX, s.band = band, s.at = alongX ? x0 : y0, s.placed = true;
                        if (s.enough()) {
                            s.bars = std::max(1, static_cast<int>(std::ceil((b - a) / s.spacing - 1e-6)));
                            s.length = low + high + 2 * hook;
                            s.mass = s.bars * s.length * concrete::barMass(s.diameter);
                        }
                        bars.push_back(s);
                        return s;
                    };
                    if (!cases.empty()) reversal[alongX ? 0 : 1] = std::max(reversal[alongX ? 0 : 1], windowed(at, below, limit[0][0] + limit[1][0]));
                    const double factor = kGammaF * d->gammaN;
                    // Se a faixa junto do pilar passa de x/d = 0,45, o que sobra vai para o resto da faixa
                    // dos pilares, que a norma arma por igual (14.7.8).
                    double central = factor * average(-limit[0][0], limit[1][0]), moved = 0;
                    if (concrete::requiredSteel(p, 1.0, depth[alongX ? 0 : 1], central) < 0) {
                        double low = 0, high = central;
                        for (int k = 0; k < 40; ++k) {
                            const double middle = (low + high) / 2;
                            (concrete::requiredSteel(p, 1.0, depth[alongX ? 0 : 1], middle) < 0 ? high : low) = middle;
                        }
                        const double beside = limit[0][1] - limit[0][0] + limit[1][1] - limit[1][0];
                        if (beside > 0.2) moved = (central - 0.98 * low) * (limit[0][0] + limit[1][0]) / beside, central = 0.98 * low;
                    }
                    const SlabSteel main = lay(-limit[0][0], limit[1][0], 0.30, rho, central);
                    thickest = std::max(thickest, main.diameter);
                    ratio[alongX ? 0 : 1] = main.provided / depth[alongX ? 0 : 1];
                    for (std::size_t side = 0; side < 2; ++side) {
                        const auto part = [&](double a, double b, double fraction, double least, double extra) {
                            const double from = side ? a : -b, to = side ? b : -a;
                            lay(from, to, fraction, least, factor * average(from, to) + extra);
                        };
                        part(limit[side][0], limit[side][1], 0.30, rho, moved);
                        part(limit[side][1], limit[side][2], 0.25, 0.67 * rho, 0);
                    }
                }
                if (std::abs(thickest - phi) < 1e-6 || !(thickest > 0)) break;
                phi = thickest;
            }
            for (auto& s : bars) {
                // Na borda livre a barra só para no cobrimento: o que fica além dela conta como coberto.
                const double end = slab.cover + 0.005;
                patches.push_back({{s.band.x0 - (s.alongX ? end : 0), s.band.x1 + (s.alongX ? end : 0), s.band.y0 - (s.alongX ? 0 : end), s.band.y1 + (s.alongX ? 0 : end), s.band.z}, s.alongX});
                d->steel.push_back(s);
            }
            in.d = (depth[0] + depth[1]) / 2, in.rho = std::sqrt(ratio[0] * ratio[1]);

            // Forças que a laje passa ao pilar, com a sobrecarga inteira e alternada.
            const auto combine = [&](const std::string& title, const std::array<double, 3>& live) {
                PunchingCase load{title};
                std::array<double, 3> v{};
                for (std::size_t k = 0; k < 3; ++k) v[k] = gammaG * pillar.given[kDead][k] + gammaQ * live[k];
                load.force = v[0], load.moment = {v[1] - v[0] * sx, v[2] - v[0] * sy};
                in.cases.push_back(load);
            };
            combine("Carga total", pillar.given[kLive]);
            for (std::size_t axis = 0; axis < 2 && pillar.live.size() > 1; ++axis)
                for (const double sign : {1.0, -1.0}) {
                    std::array<double, 3> live{};
                    for (const auto& one : pillar.live)
                        if (sign * one[axis + 1] > 0)
                            for (std::size_t k = 0; k < 3; ++k) live[k] += one[k];
                    combine(std::string("Sobrecarga alternada em ") + (axis ? "Y" : "X"), live);
                }
            for (std::size_t p = 0; p < wind.nodes.size(); ++p) {
                if (wind.nodes[p] != pillar.node) continue;
                for (std::size_t k = 0; k < cases.size(); ++k) {
                    PunchingCase load{cases[k]->title};
                    std::array<double, 3> v{};
                    for (std::size_t q = 0; q < 3; ++q)
                        v[q] = cases[k]->dead * pillar.given[kDead][q] + cases[k]->live * pillar.given[kLive][q] + wind.given[k][p][q];
                    load.force = v[0], load.moment = {v[1] - v[0] * sx, v[2] - v[0] * sy};
                    in.cases.push_back(load);
                }
            }
            c.result = checkPunching(in);
            c.studs = studPlaces(in, c.result);
            c.critical = contourPath(in, 2 * in.d, c.result.open);
            if (c.result.studs.layers) c.outer = contourPath(in, c.result.studs.reach() + 2 * in.d);
            in.inside = {};  // aponta para a malha, que não dura tanto quanto o projeto
            d->studMass += c.result.studs.mass();
            for (const auto& why : c.result.failures) d->failures.push_back("Punção no " + name + ": " + why + ".");

            // Contra o colapso progressivo (19.5.4): barras de baixo cruzando as faces do pilar.
            double most = 0;
            for (const auto& load : in.cases) most = std::max(most, load.force);
            c.integrity = 1.5 * most * 1.2 / kGammaF / concrete::fyd(p);
            const auto& free = c.result.freeSides;
            const std::array<int, 2> faces{2 - free[0] - free[1], 2 - free[2] - free[3]};
            const std::array<int, 2> room{static_cast<int>(std::floor((box.ly() - 2 * 0.04) / 0.05 + 1e-6)) + 1, static_cast<int>(std::floor((box.lx() - 2 * 0.04) / 0.05 + 1e-6)) + 1};
            bool fits = false;
            for (double thick : {0.010, 0.0125, 0.016, 0.020, 0.025}) {
                const double area = concrete::barArea(thick);
                std::array<int, 2> n{2, 2};
                while (area * (n[0] * faces[0] + n[1] * faces[1]) < c.integrity * (1 - 1e-9) && (n[0] < room[0] || n[1] < room[1])) {
                    const std::size_t k = n[0] < room[0] && (n[0] <= n[1] || n[1] >= room[1]) ? 0 : 1;
                    ++n[k];
                }
                if (area * (n[0] * faces[0] + n[1] * faces[1]) < c.integrity * (1 - 1e-9)) continue;
                fits = true;
                c.crossing = area * (n[0] * faces[0] + n[1] * faces[1]);
                const double anchored = 2 * in.d + concrete::anchorageLength(p, thick, true);
                for (const bool alongX : {true, false}) {
                    SlabSteel s;
                    s.face = SlabFace::Integrity, s.placed = true, s.alongX = alongX;
                    s.diameter = thick, s.bars = n[alongX ? 0 : 1], s.spacing = (alongX ? box.ly() : box.lx()) / s.bars;
                    s.provided = s.required = area / s.spacing;
                    double low = 0, high = 0, bends = 0;
                    for (std::size_t side = 0; side < 2; ++side) {
                        const auto& to = (alongX ? alongXSides : alongYSides)[side];
                        const double face = std::abs(alongX ? (side ? box.x1 : box.x0) : (side ? box.y1 : box.y0));
                        const double wanted = face + anchored;
                        double& length = side ? high : low;
                        length = std::min(wanted, std::max(to.edge, face) - slab.cover);
                        if (length < wanted - 1e-6) bends += hook;
                    }
                    s.band = alongX ? Rect{x0 - low, x0 + high, y0 + box.y0, y0 + box.y1, floor.z} : Rect{x0 + box.x0, x0 + box.x1, y0 - low, y0 + high, floor.z};
                    s.length = low + high + bends;
                    s.at = alongX ? x0 : y0;
                    s.mass = s.bars * s.length * concrete::barMass(s.diameter);
                    d->steel.push_back(s);
                }
                break;
            }
            if (!fits) d->failures.push_back("Colapso progressivo no " + name + ": as barras de baixo que deveriam cruzar o pilar não cabem nele. Aumente o pilar.");
            d->columns.push_back(std::move(c));
        };

        // Há viga neste ponto da borda? A barra entra nela; senão, para no cobrimento.
        const auto beamAt = [&](bool alongX, double at, double middle) {
            return std::any_of(floor.supports.begin(), floor.supports.end(), [&](const SlabSupport& s) {
                return s.alongX == alongX && std::abs(s.at - at) < 1e-6 && middle > s.from && middle < s.to;
            });
        };

        // Sobre os pilares sem viga: faixa junto do pilar (com 3d de cada lado), o resto da faixa dos
        // pilares (um quarto do vão) e a faixa do meio, cada uma com a média do momento nela.
        if (d->ribbed() && !pillarsOf[d->id].empty())
            d->failures.push_back("Laje nervurada apoiada direto em pilar: a região maciça em volta dele não é calculada. Use laje maciça ou vigas.");
        if (!d->ribbed())
            for (const auto* pillar : pillarsOf[d->id]) {
                if (*touching(pillar->grid).begin() != d->id) continue;
                onPillar(*pillar);
            }
        // Faixas iguais lado a lado, de pilares vizinhos, viram uma só.
        for (std::size_t i = 0; i < d->steel.size(); ++i)
            for (std::size_t j = i + 1; j < d->steel.size();) {
                SlabSteel &a = d->steel[i], &b = d->steel[j];
                const auto ends = [](const SlabSteel& s, bool across) {
                    return s.alongX == across ? std::array{s.band.y0, s.band.y1} : std::array{s.band.x0, s.band.x1};
                };
                const auto same = [](double u, double v) { return std::abs(u - v) < 0.011; };
                const auto ta = ends(a, false), tb = ends(b, false), wa = ends(a, true), wb = ends(b, true);
                const bool joins = a.face == SlabFace::Column && b.face == SlabFace::Column && a.alongX == b.alongX && a.enough() && b.enough() &&
                                   std::abs(a.diameter - b.diameter) < 1e-9 && std::abs(a.spacing - b.spacing) < 1e-9 && same(ta[0], tb[0]) && same(ta[1], tb[1]) &&
                                   (same(wa[1], wb[0]) || same(wb[1], wa[0]));
                if (!joins) {
                    ++j;
                    continue;
                }
                a.band = {std::min(a.band.x0, b.band.x0), std::max(a.band.x1, b.band.x1), std::min(a.band.y0, b.band.y0), std::max(a.band.y1, b.band.y1), a.band.z};
                a.md = std::max(a.md, b.md), a.required = std::max(a.required, b.required), a.length = std::max(a.length, b.length);
                a.bars = static_cast<int>(std::ceil((a.alongX ? a.band.ly() : a.band.lx()) / a.spacing - 1e-6));
                a.mass = a.bars * a.length * concrete::barMass(a.diameter);
                d->steel.erase(d->steel.begin() + static_cast<std::ptrdiff_t>(j));
                j = i + 1;
            }

        // Momentos embaixo e, fora dos apoios, em cima.
        std::array<double, 2> bottom{}, top{};
        const auto onSupport = [&](int i, int j) {
            return beams.x.count({i, j}) || beams.x.count({i - 1, j}) || beams.y.count({i, j}) || beams.y.count({i, j - 1});
        };
        std::vector<std::pair<double, double>> corners;  // cantos só apoiados
        for (std::size_t k = 0; k < d->region.outline.size(); ++k) {
            const auto &before = d->region.outline[(k + d->region.outline.size() - 1) % d->region.outline.size()], &here = d->region.outline[k],
                       &after = d->region.outline[(k + 1) % d->region.outline.size()];
            // Canto saliente: o ponto logo dentro das duas direções dos lados é laje, e o oposto não.
            const double ux = (before[0] - here[0]) + (after[0] - here[0]), uy = (before[1] - here[1]) + (after[1] - here[1]);
            const double sx = ux > 0 ? 1e-3 : -1e-3, sy = uy > 0 ? 1e-3 : -1e-3;
            const Region solid{d->region.z, d->region.outline, {}};
            if (!solid.contains(here[0] + sx, here[1] + sy)) continue;
            bool simple = true;
            for (const auto& other : {before, after}) {
                const bool alongX = std::abs(other[1] - here[1]) < 1e-6;
                const double middle = alongX ? here[0] + std::copysign(0.05, other[0] - here[0]) : here[1] + std::copysign(0.05, other[1] - here[1]);
                const double at = alongX ? here[1] : here[0];
                simple = simple && std::any_of(d->lines.begin(), d->lines.end(), [&](const SlabDesign::Line& l) {
                    return l.support.alongX == alongX && std::abs(l.support.at - at) < 1e-6 && middle > l.support.from && middle < l.support.to &&
                           !l.support.continuous();
                });
            }
            if (!simple) continue;
            corners.push_back({here[0], here[1]});
            if (const auto* q = own.at(indexOf(floor.xs, here[0]), indexOf(floor.ys, here[1]))) d->corner = std::max(d->corner, std::abs(q->mxy[0]));
        }
        // Onde a viga acaba dentro da laje (canto reentrante), as barras de cima passam da ponta dela.
        const auto beyond = [&](const SlabSupport& s, bool atEnd) {
            const double wanted = std::max(0.15 * d->span, 3 * h), step = 0.05;
            double out = 0;
            while (out < wanted - 1e-9) {
                const double along = atEnd ? s.to + out + step : s.from - out - step;
                const auto inside = [&](double off) {
                    return s.alongX ? d->region.contains(along, s.at + off) : d->region.contains(s.at + off, along);
                };
                if (!inside(0.01) && !inside(-0.01)) break;
                out += step;
            }
            return std::max(0.0, std::min(out, wanted));
        };
        const double cornerSide = 0.2 * d->span;
        double service = 0, deepest = 0;
        bool serviceX = true;
        for (int j = own.j0; j <= own.j0 + own.field.ny; ++j)
            for (int i = own.i0; i <= own.i0 + own.field.nx; ++i) {
                if (!own.cell(i, j) && !own.cell(i - 1, j) && !own.cell(i, j - 1) && !own.cell(i - 1, j - 1)) continue;
                const PlatePoint& q = *own.at(i, j);
                deepest = std::max(deepest, q.w[1]);
                if (onSupport(i, j) || nearStiff(q.x, q.y, h)) continue;
                const double twist = std::abs(q.mxy[0]);
                const std::array<double, 2> moment{q.mx[0], q.my[0]};
                if (q.mx[1] > service) service = q.mx[1], serviceX = true;
                if (q.my[1] > service) service = q.my[1], serviceX = false;
                const bool atCorner = std::any_of(corners.begin(), corners.end(), [&](const auto& c) {
                    return std::abs(q.x - c.first) < cornerSide + 0.05 && std::abs(q.y - c.second) < cornerSide + 0.05;
                });
                for (std::size_t k = 0; k < 2; ++k) {
                    bottom[k] = std::max(bottom[k], moment[k] + twist + swayAt(i, j, k == 0));
                    if (atCorner) continue;
                    // As barras de cima dos apoios já cobrem este ponto?
                    const bool covered = std::any_of(d->lines.begin(), d->lines.end(), [&](const SlabDesign::Line& l) {
                        const auto& s = l.support;
                        if (s.alongX != (k == 1)) return false;
                        const double along = s.alongX ? q.x : q.y, off = (s.alongX ? q.y : q.x) - s.at;
                        return along > s.from - beyond(s, false) - 1e-6 && along < s.to + beyond(s, true) + 1e-6 && std::abs(off) <= std::max(l.reach, 0.15 * d->span) + 1e-6 &&
                               (off > 0 ? s.after == d->id : s.before == d->id);
                    });
                    if (!covered && std::any_of(patches.begin(), patches.end(), [&](const auto& patch) {
                            const Rect& r = patch.first;
                            return patch.second == (k == 0) && q.x > r.x0 - 1e-6 && q.x < r.x1 + 1e-6 && q.y > r.y0 - 1e-6 && q.y < r.y1 + 1e-6;
                        }))
                        continue;
                    if (!covered) top[k] = std::max(top[k], twist - moment[k] + swayAt(i, j, k == 0));
                }
            }
        for (std::size_t k = 0; k < 2; ++k) bottom[k] = std::max(bottom[k], reversal[k]);
        d->mxBottom = bottom[0], d->myBottom = bottom[1];
        d->topField = std::max(top[0], top[1]);

        const bool ribbed = d->ribbed();
        const RibWays ways = ribWays(slab, d->rect);
        // O maior trecho entre apoios que o vão cruza nesta direção.
        const auto spanOf = [&](bool alongX) {
            double out = 0;
            for (const Rect& band : d->region.parts(alongX)) {
                const double middle = alongX ? (band.y0 + band.y1) / 2 : (band.x0 + band.x1) / 2;
                std::vector<double> stops{alongX ? band.x0 : band.y0, alongX ? band.x1 : band.y1};
                for (const auto& l : d->lines)
                    if (l.support.alongX != alongX && middle > l.support.from && middle < l.support.to) stops.push_back(l.support.at);
                std::sort(stops.begin(), stops.end());
                for (std::size_t n = 1; n < stops.size(); ++n) out = std::max(out, stops[n] - stops[n - 1]);
            }
            return out;
        };
        const bool one = !ribbed && ways.one();  // maciça biapoiada
        if (one) {
            // O vão se resolve sozinho, mesmo com lajes vizinhas.
            const double span = spanOf(ways.x), simple = span * span / 8;
            auto& main = bottom[ways.x ? 0 : 1];
            main = std::max(main, d->design / kGammaF * simple), bottom[ways.x ? 1 : 0] = 0;
            service = std::max(service, d->quasi * simple), serviceX = ways.x;
            deepest = std::max(deepest, 5 * d->quasi * std::pow(span, 4) / (384 * material.e * h * h * h / 12));
            if (!d->cantilever) d->span = span;
            d->mxBottom = bottom[0], d->myBottom = bottom[1];
            d->notes.push_back(std::string("Biapoiada: vence o vão em ") + (ways.x ? "X" : "Y") + " e descarrega nas vigas dos lados que as setas indicam.");
            if (d->cantilever) d->failures.push_back("Laje biapoiada não pode ter balanço: use a laje apoiada em todos os lados.");
        }
        if (ribbed) {
            RibEfforts e;
            e.elastic = deepest, e.limitSpan = d->span;
            for (std::size_t k = 0; k < 2; ++k) {
                const bool alongX = k == 0;
                e.span[k] = spanOf(alongX);
                for (int j = own.j0; j <= own.j0 + own.field.ny; ++j)
                    for (int i = own.i0; i <= own.i0 + own.field.nx; ++i)
                        if (const auto* q = own.at(i, j); q && !onSupport(i, j) && !nearStiff(q->x, q->y, h))
                            e.service[k] = std::max(e.service[k], alongX ? q->mx[1] : q->my[1]);
            }
            const std::size_t main = ways.x ? 0 : 1;
            e.relief = d->design * (ways.one() ? 1 : kTwoWayRelief);
            const double simple = d->design * e.span[main] * e.span[main] / 8;
            if (ways.one()) {
                bottom[1 - main] = 0;
                if (!d->cantilever) e.limitSpan = e.span[main];
                if (!slab.ribs.continuous) {
                    const RibSection t = ribSection(slab);
                    bottom[main] = std::max(bottom[main], simple / kGammaF);
                    e.service[main] = std::max(e.service[main], d->quasi * e.span[main] * e.span[main] / 8);
                    e.elastic = std::max(e.elastic, 5 * d->quasi * std::pow(e.span[main], 4) / (384 * material.e * t.inertia / t.s));
                    if (d->cantilever) d->failures.push_back("Em balanço, a laje depende da continuidade sobre a viga: marque \"Contar com a continuidade\".");
                }
            }
            d->mxBottom = bottom[0], d->myBottom = bottom[1];
            e.moment = {kGammaF * bottom[0], kGammaF * bottom[1]};
            e.topField = kGammaF * d->gammaN * (ways.x && ways.y ? std::max(top[0], top[1]) : top[main]);
            d->topField = e.topField / kGammaF / d->gammaN;
            for (const auto& l : d->lines) {
                if (!(l.support.alongX ? ways.y : ways.x)) continue;
                e.shear = std::max(e.shear, l.shear);
                if (!slab.ribs.continuous) continue;
                const RibTop need = ribTop(p, slab, dx, kGammaF * d->gammaN * l.moment, l.shear * d->gammaN, d->design);
                d->ribs.wanted = std::max(d->ribs.wanted, need.wanted);
                if (need.crushed) d->failures.push_back("Momento sobre o apoio alto demais até para a faixa maciça: aumente a altura da laje.");
            }
            designRibs(slab, material, *d, e);
        }
        // Embaixo, em faixas que seguem o contorno.
        double mainSteel = 0;  // da biapoiada, a primeira a ser calculada
        for (const bool alongX : {!one || ways.x, one && !ways.x}) {
            if (ribbed) break;
            const bool crossing = one && alongX != ways.x;
            // Na biapoiada, a outra direção leva 20% da principal, 0,9 cm²/m e metade do ρmin (tabela 19.1).
            SlabSteel main = steel(alongX ? SlabFace::BottomX : SlabFace::BottomY, kGammaF * bottom[alongX ? 0 : 1], alongX ? dx : dy,
                                   !one ? 0.67 * rho : crossing ? std::max({0.5 * rho, 0.9e-4 / h, 0.2 * mainSteel / h}) : rho);
            if (!crossing) mainSteel = main.provided;
            for (const Rect& band : d->region.parts(alongX)) {
                double length = alongX ? band.lx() : band.ly();
                const double middle = alongX ? (band.y0 + band.y1) / 2 : (band.x0 + band.x1) / 2;
                for (const double end : {alongX ? band.x0 : band.y0, alongX ? band.x1 : band.y1}) length += beamAt(!alongX, end, middle) ? 0.05 : -slab.cover;
                put(main, alongX, band, std::max(length, 0.1));
            }
        }
        // Em cima, sobre cada apoio. A barra que passa para a laje vizinha entra só na de menor número.
        for (std::size_t n = 0; n < d->lines.size(); ++n) {
            const auto& line = d->lines[n];
            const auto& s = line.support;
            const int other = s.before == d->id ? s.after : s.before;
            const bool crosses = s.continuous();
            if (crosses && other != d->id && other < d->id) continue;
            double gammaN = d->gammaN;
            const auto extent = [&](int id, bool forward) {
                if (!id) return 0.0;
                const SlabDesign& o = *designOf.at(id);
                gammaN = std::max(gammaN, o.gammaN);
                double reach = 0;
                for (const auto& l : o.lines)
                    if (l.support.alongX == s.alongX && std::abs(l.support.at - s.at) < 1e-6 && l.support.from == s.from) reach = l.reach;
                // Decalagem e ancoragem além do ponto de momento nulo; no mínimo, a fração usual do vão.
                const double wanted = std::max(reach > 0 ? reach + o.h + 10 * phiGuess : 0, (crosses ? 0.25 : 0.15) * o.span);
                // Sem passar da borda da laje.
                double room = 0;
                const double middle = (s.from + s.to) / 2;
                for (const Rect& part : o.region.parts(!s.alongX)) {
                    const double low = s.alongX ? part.x0 : part.y0, high = s.alongX ? part.x1 : part.y1;
                    const double begin = s.alongX ? part.y0 : part.x0, finish = s.alongX ? part.y1 : part.x1;
                    if (middle < low || middle > high) continue;
                    if (s.at > begin - 1e-6 && s.at < finish + 1e-6) room = std::max(room, forward ? finish - s.at : s.at - begin);
                }
                return std::min(wanted, std::max(room - m.slabs().at(id).cover, 0.0));
            };
            const double behind = extent(s.before, false), ahead = extent(s.after, true);
            SlabSteel bars;
            const bool ribs = (s.before && designOf.at(s.before)->ribbed()) || (s.after && designOf.at(s.after)->ribbed());
            double bend = hook;
            if (!ribs) {
                bars = steel(SlabFace::Top, kGammaF * gammaN * line.moment, s.alongX ? dy : dx, crosses ? rho : 0.67 * rho);
            } else {
                // Vale a laje que pede mais aço; se as nervuras são paralelas ao apoio, basta a tela da capa.
                bars.face = SlabFace::Top, bars.placed = true, bars.md = kGammaF * gammaN * line.moment;
                for (const int id : {s.before, s.after}) {
                    if (!id) continue;
                    const SlabDesign& o = *designOf.at(id);
                    const model::Slab& side = m.slabs().at(id);
                    concrete::Params q = p;
                    q.fck = o.fck, q.cover = side.cover;
                    const double depth = side.thickness - side.cover - (s.alongX ? 1.5 : 0.5) * phiGuess;
                    if (!o.ribbed()) {
                        const double area = concrete::requiredSteel(q, 1, depth, bars.md);
                        if (area < 0) d->failures.push_back("Momento alto demais para a espessura (x/d > 0,45): aumente h ou o fck.");
                        bars.required = std::max({bars.required, area, (crosses ? 1 : 0.67) * concrete::minimumRatio(o.fck) * side.thickness});
                        continue;
                    }
                    bend = 0;
                    const RibWays ways = ribWays(side, o.rect);
                    if (!(s.alongX ? ways.y : ways.x)) continue;
                    double shear = 0;
                    for (const auto& l : o.lines)
                        if (l.support.alongX == s.alongX && std::abs(l.support.at - s.at) < 1e-6 && l.support.from == s.from) shear = l.shear * o.gammaN;
                    const double area = side.ribs.continuous ? ribTop(q, side, depth, bars.md, shear, o.design).area
                                                             : ribTop(q, side, depth, 0.15 * o.design * o.span * o.span / 8, 0, 0).area;
                    bars.required = std::max({bars.required, area, ribTopMinimum(side, o.fck)});
                }
                if (!(bars.required > 0)) continue;
                bars = chooseBars(bars, 0, h);
                if (!bars.enough())
                    d->failures.push_back("Armadura de cima não cabe (bitola até h/8 e 12,5 mm, espaçamento de 8 cm no mínimo): aumente a altura da laje.");
            }
            bars.support = static_cast<int>(n), bars.at = s.at;
            const double first = s.from - beyond(s, false), last = s.to + beyond(s, true);
            const Rect band = s.alongX ? Rect{first, last, s.at - behind, s.at + ahead, d->rect.z} : Rect{s.at - behind, s.at + ahead, first, last, d->rect.z};
            put(bars, !s.alongX, band, behind + ahead + 2 * bend);
            if (ribbed) continue;  // a tela da capa distribui
            // Distribuição (20.1).
            if (!bars.enough()) continue;
            SlabSteel spread;
            spread.face = SlabFace::Distribution, spread.placed = true, spread.support = bars.support, spread.at = s.at;
            spread.required = std::max(0.2 * bars.provided, 0.9e-4);
            spread.diameter = concrete::barArea(0.005) / spread.required >= 0.15 ? 0.005 : 0.0063;
            spread.spacing = std::floor(std::min(0.33, concrete::barArea(spread.diameter) / spread.required) * 200 + 1e-6) / 200;
            spread.provided = concrete::barArea(spread.diameter) / spread.spacing;
            put(spread, s.alongX, band, last - first);
        }
        // Em cima fora dos apoios: malha geral, se o concreto não segura com folga.
        const double cracking = 0.7 * concrete::fctm(d->fck) * h * h / 6;
        for (const bool alongX : {true, false}) {
            if (ribbed) break;  // vai para a tela da capa
            const double moment = kGammaF * d->gammaN * top[alongX ? 0 : 1];
            if (moment <= 0.5 * cracking) continue;
            const SlabSteel main = steel(SlabFace::Top, moment, alongX ? dx : dy, 0.67 * rho);
            for (const Rect& band : d->region.parts(alongX)) put(main, alongX, band, (alongX ? band.lx() : band.ly()) - 2 * slab.cover + 2 * hook);
        }
        if (!corners.empty() && !ribbed) {
            const SlabSteel mesh = steel(SlabFace::Corner, kGammaF * d->corner, dy, 0.67 * rho);
            for (const auto& [x, y] : corners) {
                // Para dentro da laje, a partir do canto.
                const double x1 = d->region.contains(x + 0.01, y + 0.01) || d->region.contains(x + 0.01, y - 0.01) ? x + cornerSide : x - cornerSide;
                const double y1 = d->region.contains(x + 0.01, y + 0.01) || d->region.contains(x - 0.01, y + 0.01) ? y + cornerSide : y - cornerSide;
                const Rect band{std::min(x, x1), std::max(x, x1), std::min(y, y1), std::max(y, y1), d->rect.z};
                for (const bool alongX : {true, false}) put(mesh, alongX, band, cornerSide + hook);
            }
        }
        // Aberturas: de cada lado, a metade do aço que elas cortam, no mínimo 2 φ 10.
        for (const auto& hole : d->region.holes) {
            Region cut{d->region.z, hole, {}};
            const Rect r = cut.box();
            for (const bool alongX : {true, false}) {
                double provided = 0;
                for (const auto& s : d->steel)
                    if (s.face == (alongX ? SlabFace::BottomX : SlabFace::BottomY)) provided = s.provided;
                SlabSteel s;
                s.face = SlabFace::Opening, s.placed = true, s.alongX = alongX;
                s.diameter = std::min(0.010, std::floor(h / 8 * 1000) / 1000);
                const double needed = provided * (alongX ? r.ly() : r.lx()) / 2;
                const int each = std::max(2, static_cast<int>(std::ceil(needed / concrete::barArea(s.diameter) - 1e-6)));
                s.spacing = 0.05, s.provided = s.required = 2 * each * concrete::barArea(s.diameter);
                s.bars = 2 * each;
                s.length = (alongX ? r.lx() : r.ly()) + 2 * concrete::anchorageLength(p, s.diameter, true);
                s.mass = s.bars * s.length * concrete::barMass(s.diameter);
                s.band = r;
                d->steel.push_back(s);
            }
        }
        if (ribbed && d->cantilever) {
            double worst = 0, area = 0;
            for (const auto& l : d->lines) worst = std::max(worst, l.moment);
            for (const auto& o : slabs)
                for (const auto& s : o->steel)
                    if (s.face == SlabFace::Top && s.support >= 0) area = std::max(area, s.provided);
            const RibSection t = ribSection(slab);
            d->cracking = std::max(d->cracking, ribCrackingTop(t, dx, d->fck, material.e, worst * d->quasi / std::max(d->design / kGammaF, 1.0) * t.s, area * t.s));
            d->deflection = d->elastic * d->cracking * (1 + kCreep);
            if (d->deflection - slab.ribs.camber > d->limit * (1 + 1e-6))
                d->failures.push_back("Flecha " + fixed((d->deflection - slab.ribs.camber) * 1000, 1) + " mm acima do limite l/250 = " + fixed(d->limit * 1000, 1) + " mm: aumente a altura.");
        }
        if (!d->columns.empty())
            d->notes.push_back(cases.empty()
                                   ? "Laje lisa: no cálculo ela não trava o prédio contra o vento. Quem resiste são os pilares, os pilares-parede e as "
                                     "vigas que houver; confira o γz e o deslocamento do topo. Para contar com ela, ligue a opção em Considerações."
                                   : "Laje lisa no pórtico: armadura e punção já somam os momentos do vento, com a carga vertical inteira ao mesmo tempo."),
                d->swayed = !cases.empty();
        if (!d->region.holes.empty())
            d->notes.push_back("Abertura: a malha já conta a laje furada, e as barras cortadas são repostas em volta do vão. Confira os cantos.");
        for (const auto& s : d->steel) d->steelMass += s.mass;

        // Cortante sem estribos. O das nervuras já foi visto.
        if (!ribbed) {
        for (const auto& line : d->lines) d->vd = std::max(d->vd, line.shear * d->gammaN);
        double area = 1e30;
        for (const auto& s : d->steel)
            if (s.face == SlabFace::BottomX || s.face == SlabFace::BottomY) area = std::min(area, s.provided);
        d->vrd = plainShear(p, dy, area / dy);
        if (d->vd > d->vrd)
            d->failures.push_back("Cortante acima de VRd1 (" + fixed(d->vd / 1000, 1) + " > " + fixed(d->vrd / 1000, 1) +
                                  " kN/m): aumente a espessura (laje sem estribos).");
        }
        // Flecha da laje sobre vigas que não descem (mas giram com ela).
        double provided = 0, negative = 0, topSteel = 0;
        for (const auto& s : d->steel) {
            if (s.face == (serviceX ? SlabFace::BottomX : SlabFace::BottomY)) provided = s.provided;
            if (s.face == SlabFace::Top && s.support >= 0 && s.provided > 0) topSteel = topSteel > 0 ? std::min(topSteel, s.provided) : s.provided;
        }
        if (!ribbed) {
        d->elastic = deepest;
        d->cracking = crackingFactor(h, serviceX ? dx : dy, d->fck, material.e, service, provided);
        if (d->cantilever) {
            for (int j = own.j0; j <= own.j0 + own.field.ny; ++j)
                for (int i = own.i0; i <= own.i0 + own.field.nx; ++i)
                    if (const auto* q = own.at(i, j)) negative = std::max({negative, -q->mx[1], -q->my[1]});
            // O pico fica sobre a viga; vale a média usada no dimensionamento.
            double design = 0, quasi = 0;
            for (const auto& l : d->lines) design = std::max(design, l.moment);
            quasi = std::min(negative, design * d->quasi / std::max(d->design / kGammaF, 1.0));
            for (const auto& o : slabs)
                for (const auto& s : o->steel)
                    if (s.face == SlabFace::Top && s.support >= 0) topSteel = std::max(topSteel, s.provided);
            d->cracking = std::max(d->cracking, crackingFactor(h, dy, d->fck, material.e, quasi, topSteel));
        }
        // Laje lisa: média entre o meio do vão e a faixa dos pilares, como nas vigas contínuas.
        double overPillars = 0;
        for (const auto& s : d->steel)
            if (s.face == SlabFace::Column && s.enough())
                overPillars = std::max(overPillars, crackingFactor(h, dy, d->fck, material.e, s.md * d->quasi / std::max(d->design, 1.0), s.provided));
        d->cracking = std::max(d->cracking, (d->cracking + overPillars) / 2);
        d->creep = kCreep;
        d->deflection = deepest * d->cracking * (1 + kCreep);
        d->limit = d->span / 250;
        if (d->deflection > d->limit * (1 + 1e-6))
            d->failures.push_back("Flecha " + fixed(d->deflection * 1000, 1) + " mm acima do limite l/250 = " + fixed(d->limit * 1000, 1) +
                                  " mm: aumente a espessura.");
        }
        std::sort(d->failures.begin(), d->failures.end());
        d->failures.erase(std::unique(d->failures.begin(), d->failures.end()), d->failures.end());
        if (d->cantilever) {
            d->notes.push_back(d->gammaN > 1 ? "Balanço com menos de 19 cm: momentos e cortante multiplicados por γn = " + fixed(d->gammaN, 2) +
                                                   " (NBR 6118, 13.2.4.1)."
                                             : "Tem trecho em balanço: as barras de cima são as principais.");
            if (!(slab.edgeLoad > 0)) d->notes.push_back("Balanço sem carga na borda: informe a do guarda-corpo ou da mureta, se houver.");
        }
        if (!ribbed && p.fck != material.strengthCompression)
            d->notes.push_back("fck de 25 MPa adotado: o material não informa a resistência entre 20 e 50 MPa.");
    }
}
}
