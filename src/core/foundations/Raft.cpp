#include "core/foundations/Raft.h"

#include "core/concrete/Formulas.h"
#include "core/concrete/Schedule.h"
#include "core/foundations/Elastic.h"
#include "core/foundations/Parts.h"
#include "core/slabs/SlabDesign.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <set>

namespace viga::foundations {
namespace {
using namespace parts;
using model::Footing;
using model::StructuralModel;

// Os casos de um pilar da fundação, na ordem de Layout::pillars.
const std::vector<Case>& casesOf(const Loads& loads, std::size_t pillar, bool ultimate) {
    if (!pillar) return ultimate ? loads.ultimate : loads.soil;
    return ultimate ? loads.others[pillar - 1].ultimate : loads.others[pillar - 1].soil;
}

// O que o pilar aplica na base, com a força horizontal no braço da altura.
elastic::Force forceOf(const Case& c, double h) {
    return {c.reaction[2], c.reaction[4] - h * c.reaction[0], c.reaction[3] - h * c.reaction[1]};
}

// Os nós da malha e o quanto cada um representa.
struct Grid {
    std::vector<double> xs, ys;
    std::size_t nx() const { return xs.size(); }
    std::size_t ny() const { return ys.size(); }
    std::size_t at(std::size_t i, std::size_t j) const { return j * xs.size() + i; }
    std::size_t size() const { return xs.size() * ys.size(); }
};

elastic::Plate plateOf(const Footing& f, const Layout& plan, const model::Material& material, const std::vector<elastic::Column>& columns,
                       bool soilOnly, double subgrade) {
    std::vector<double> marksX, marksY;
    for (const auto& c : columns) marksX.push_back(c.x), marksY.push_back(c.y);
    const double size = std::max(std::clamp(f.h, 0.25, soilOnly ? 0.60 : 0.50), std::max(f.a, f.b) / 90);
    const double poisson = material.poisson > 0 ? material.poisson : 0.2;
    const double e = material.e > 0 ? material.e : 25e9;
    const double rigidity = e * f.h * f.h * f.h / 12 / (1 - poisson * poisson);
    return {elastic::grid(plan.cx - f.a / 2, plan.cx + f.a / 2, marksX, size), elastic::grid(plan.cy - f.b / 2, plan.cy + f.b / 2, marksY, size),
            slabs::PlateStiffness::isotropic(rigidity, poisson), subgrade};
}

// Pesos dos nós de uma linha na média sobre uma janela centrada em cada um.
std::vector<std::vector<std::pair<std::size_t, double>>> windows(const std::vector<double>& s, double width) {
    std::vector<std::vector<std::pair<std::size_t, double>>> out(s.size());
    const auto low = [&](std::size_t k) { return k ? (s[k - 1] + s[k]) / 2 : s[k]; };
    const auto high = [&](std::size_t k) { return k + 1 < s.size() ? (s[k] + s[k + 1]) / 2 : s[k]; };
    for (std::size_t c = 0; c < s.size(); ++c) {
        double sum = 0;
        for (std::size_t k = 0; k < s.size(); ++k) {
            const double over = std::min(high(k), s[c] + width / 2) - std::max(low(k), s[c] - width / 2);
            if (over > 1e-9) out[c].emplace_back(k, over), sum += over;
        }
        for (auto& q : out[c]) q.second /= sum;
    }
    return out;
}

struct Chosen {
    RaftMesh mesh;
    std::vector<RaftPatch> patches;
    double mass = 0;
    bool found = false;
};

// Malha e reforços de menor peso para uma face e uma direção. need: área por metro em cada nó.
Chosen arrange(const Footing& f, const Layout& plan, const Grid& grid, const std::vector<double>& need, const concrete::Params& p,
               int face, int way, double d, double least) {
    Chosen best;
    double cheapest = std::numeric_limits<double>::max();
    const double inner = f.h - 2 * f.cover, x0 = plan.cx - f.a / 2, x1 = plan.cx + f.a / 2, y0 = plan.cy - f.b / 2, y1 = plan.cy + f.b / 2;
    const double along = way ? f.b : f.a, across = way ? f.a : f.b;
    // As barras de cima ficam mal aderidas acima de 30 cm do fundo (NBR 6118, 9.3.1).
    const bool good = !face || f.h <= 0.30 + 1e-9;
    // Pernas das duas faces se traspassam e fecham a borda livre.
    const double leg = std::min(inner, inner / 2 + 0.15);
    for (double phi : concrete::barDiameters()) {
        if (f.phi > 0 ? std::abs(phi - f.phi) > 1e-6 : phi < 0.0079 || phi > 0.0251) continue;
        if (phi > f.h / 8 + 1e-9) continue;
        for (double wanted : {0.20, 0.175, 0.15, 0.125, 0.10}) {
            RaftMesh mesh;
            const double room = across - 2 * f.cover - phi;
            mesh.bars = static_cast<int>(std::ceil(room / wanted - 1e-9)) + 1;
            mesh.diameter = phi, mesh.spacing = room / (mesh.bars - 1);
            mesh.provided = concrete::barArea(phi) / mesh.spacing;
            if (mesh.provided < least * (1 - 1e-6)) continue;
            mesh.straight = along - 2 * f.cover, mesh.hook = leg;
            mesh.lap = concrete::lapLength(p, phi, good);
            const auto weigh = [&](int bars, double length, double diameter) {
                return bars * (length + concrete::splicesOf(length, concrete::lapLength(p, diameter, good), concrete::kStockLength) *
                                            concrete::lapLength(p, diameter, good)) * concrete::barMass(diameter);
            };
            mesh.mass = weigh(mesh.bars, mesh.length(), phi);
            // Onde a malha não basta: caixas em volta dos nós vizinhos.
            struct Box {
                std::size_t i0, i1, j0, j1;
            };
            std::vector<char> seen(grid.size(), 0);
            std::vector<Box> boxes;
            for (std::size_t start = 0; start < grid.size(); ++start) {
                if (seen[start] || need[start] <= mesh.provided * (1 + 1e-6)) continue;
                Box box{grid.nx(), 0, grid.ny(), 0};
                std::vector<std::size_t> open{start};
                seen[start] = 1;
                while (!open.empty()) {
                    const std::size_t n = open.back(), i = n % grid.nx(), j = n / grid.nx();
                    open.pop_back();
                    box = {std::min(box.i0, i), std::max(box.i1, i), std::min(box.j0, j), std::max(box.j1, j)};
                    const auto visit = [&](std::size_t to) {
                        if (!seen[to] && need[to] > mesh.provided * (1 + 1e-6)) seen[to] = 1, open.push_back(to);
                    };
                    if (i) visit(n - 1);
                    if (i + 1 < grid.nx()) visit(n + 1);
                    if (j) visit(n - grid.nx());
                    if (j + 1 < grid.ny()) visit(n + grid.nx());
                }
                boxes.push_back(box);
            }
            // Entre as barras da malha ainda precisa sobrar espaço.
            if (!boxes.empty() && mesh.spacing < 0.12) continue;
            const auto patchOf = [&](const Box& box, double thinnest) -> std::optional<RaftPatch> {
                RaftPatch out;
                out.face = face, out.way = way, out.spacing = mesh.spacing;
                for (std::size_t j = box.j0; j <= box.j1; ++j)
                    for (std::size_t i = box.i0; i <= box.i1; ++i) out.required = std::max(out.required, need[grid.at(i, j)]);
                for (double extra : concrete::barDiameters()) {
                    if (extra < thinnest - 1e-6 || extra > 0.0251 || extra > f.h / 8 + 1e-9) continue;
                    if (mesh.provided + concrete::barArea(extra) / mesh.spacing < out.required * (1 - 1e-6)) continue;
                    out.diameter = extra;
                    break;
                }
                if (!(out.diameter > 0)) return std::nullopt;
                out.provided = mesh.provided + concrete::barArea(out.diameter) / mesh.spacing;
                // Até o nó vizinho, onde a malha já basta, mais a decalagem e a ancoragem.
                const auto step = [](std::size_t k, bool up, std::size_t n) { return up ? std::min(k + 1, n - 1) : k ? k - 1 : 0; };
                double lowX = grid.xs[step(box.i0, false, grid.nx())], highX = grid.xs[step(box.i1, true, grid.nx())];
                double lowY = grid.ys[step(box.j0, false, grid.ny())], highY = grid.ys[step(box.j1, true, grid.ny())];
                const double reach = 1.5 * d + concrete::anchorageLength(p, out.diameter, good);
                double &from = way ? lowY : lowX, &to = way ? highY : highX;
                const double begin = (way ? y0 : x0) + f.cover, end = (way ? y1 : x1) - f.cover;
                from -= reach, to += reach;
                if (from < begin) from = begin, out.hooks[0] = leg;
                if (to > end) to = end, out.hooks[1] = leg;
                const double whole = std::min(end - begin, upTo(to - from));
                const double middle = std::clamp((from + to) / 2, begin + whole / 2, end - whole / 2);
                from = middle - whole / 2, to = middle + whole / 2, out.straight = whole;
                lowX = std::max(lowX, x0 + f.cover), highX = std::min(highX, x1 - f.cover);
                lowY = std::max(lowY, y0 + f.cover), highY = std::min(highY, y1 - f.cover);
                out.x0 = lowX, out.x1 = highX, out.y0 = lowY, out.y1 = highY;
                const double width = way ? highX - lowX : highY - lowY;
                out.bars = std::max(2, static_cast<int>(std::ceil(width / mesh.spacing - 1e-6)));
                out.mass = weigh(out.bars, out.length(), out.diameter);
                return out;
            };
            // Engrossar os reforços mais finos pode sair melhor que ter mais uma bitola.
            for (const double thinnest : concrete::barDiameters()) {
                if (thinnest < 0.0079 || thinnest > (boxes.empty() ? 0.0081 : 0.0251)) continue;
                std::vector<std::pair<Box, RaftPatch>> made;
                bool possible = true;
                for (const auto& box : boxes) {
                    const auto patch = patchOf(box, thinnest);
                    if (!patch) {
                        possible = false;
                        break;
                    }
                    made.emplace_back(box, *patch);
                }
                // Reforços que se cruzam viram um só.
                for (bool again = possible; again;) {
                    again = false;
                    for (std::size_t a = 0; a < made.size() && !again; ++a)
                        for (std::size_t b = a + 1; b < made.size() && !again; ++b) {
                            const auto &q = made[a].second, &r = made[b].second;
                            if (q.x1 <= r.x0 + 1e-6 || r.x1 <= q.x0 + 1e-6 || q.y1 <= r.y0 + 1e-6 || r.y1 <= q.y0 + 1e-6) continue;
                            const Box both{std::min(made[a].first.i0, made[b].first.i0), std::max(made[a].first.i1, made[b].first.i1),
                                           std::min(made[a].first.j0, made[b].first.j0), std::max(made[a].first.j1, made[b].first.j1)};
                            const auto patch = patchOf(both, thinnest);
                            if (!patch) {
                                possible = false;
                                break;
                            }
                            made[a] = {both, *patch};
                            made.erase(made.begin() + static_cast<std::ptrdiff_t>(b));
                            again = true;
                        }
                }
                if (!possible) continue;
                // Cada reforço diferente é mais uma posição para conferir na obra: pesa como 2 kg; cada bitola a
                // mais, como 25 kg.
                double mass = mesh.mass;
                std::set<std::pair<int, int>> kinds;
                std::set<int> diameters;
                for (const auto& [box, patch] : made) mass += patch.mass, kinds.insert({static_cast<int>(patch.diameter * 1e4), static_cast<int>(patch.straight * 100)}), diameters.insert(static_cast<int>(patch.diameter * 1e4));
                const double judged = mass + 2.0 * static_cast<double>(kinds.size()) + 25.0 * static_cast<double>(diameters.size());
                if (judged >= cheapest) continue;
                cheapest = judged;
                best.mesh = mesh, best.mass = mass, best.found = true;
                best.patches.clear();
                for (auto& [box, patch] : made) best.patches.push_back(patch);
            }
        }
    }
    return best;
}

// soilOnly: para no solo, para achar as medidas depressa.
FootingDesign design(const StructuralModel& m, const Footing& f, const Loads& loads, bool soilOnly) {
    FootingDesign out;
    out.id = f.id, out.node = f.node, out.kind = f.kind;
    const Layout plan = layoutOf(m, f);
    out.column = plan.column, out.ap = plan.ap, out.bp = plan.bp;
    const auto refuse = [&](std::string why) {
        out.errors.push_back(std::move(why));
        return out;
    };
    if (!plan.error.empty()) return refuse(plan.error);
    const auto material = m.materials().find(f.material);
    if (material == m.materials().end() || material->second.strengthCompression < 20e6 - 1 ||
        material->second.strengthCompression > concrete::kMaxFck + 1)
        return refuse("Escolha um concreto de C20 a C50 para o radier.");
    const std::size_t count = plan.pillars.size();
    bool ready = loads.others.size() + 1 == count && !loads.soil.empty() && !loads.ultimate.empty();
    for (const auto& other : loads.others) ready = ready && other.soil.size() == loads.soil.size() && other.ultimate.size() == loads.ultimate.size();
    if (!ready) return refuse("Sem resultados: calcule a estrutura (F5).");
    if (f.depth < f.h - 1e-9)
        return refuse("A profundidade da base (" + cm(f.depth) + ") é menor que a espessura do radier (" + cm(f.h) + ").");
    concrete::Params p;
    p.fck = out.fck = material->second.strengthCompression;
    p.cover = f.cover;
    RaftDesign raft;
    raft.d = {f.h - f.cover - 0.008, f.h - f.cover - 0.024};
    if (!(raft.d[1] > 0.05)) return refuse("Espessura pequena demais para o cobrimento.");

    const double area = f.a * f.b, unit = material->second.unitWeight > 0 ? material->second.unitWeight : 25e3;
    out.volume = area * f.h, out.self = out.volume * unit;
    out.backfill = area * (f.depth - f.h) * f.soilWeight;
    out.guessed = !(f.subgrade > 0);
    out.subgrade = out.guessed ? estimatedSubgrade(f.soil) : f.subgrade;

    Grid grid;
    std::vector<elastic::Column> columns;
    for (const auto& q : plan.pillars) {
        columns.push_back({q.x, q.y, q.ap, q.bp});
        if (std::abs(q.x - plan.cx) + q.ap / 2 > f.a / 2 + 1e-6 || std::abs(q.y - plan.cy) + q.bp / 2 > f.b / 2 + 1e-6)
            out.failures.push_back("O radier não cobre o pilar " + m.elementName(q.column) + ": aumente os lados.");
        if (q.round && !soilOnly && out.notes.empty()) out.notes.push_back("Pilar circular: a flexão usa o quadrado de mesma área.");
    }
    if (!out.failures.empty()) return out;
    const elastic::Plate plate = plateOf(f, plan, material->second, columns, soilOnly, out.subgrade);
    grid.xs = plate.xs(), grid.ys = plate.ys();
    const auto loadOf = [&](std::size_t i, bool ultimate, double weight, double* n, double* fx, double* fy) {
        elastic::LoadCase load;
        load.weight = weight;
        for (std::size_t q = 0; q < count; ++q) {
            const Case& c = casesOf(loads, q, ultimate)[i];
            load.forces.push_back(forceOf(c, f.h));
            if (n) *n += c.reaction[2];
            if (fx) *fx += c.reaction[0], *fy += c.reaction[1];
        }
        return load;
    };
    const auto nearest = [](const std::vector<double>& s, double at) {
        std::size_t k = 0;
        for (std::size_t i = 1; i < s.size(); ++i)
            if (std::abs(s[i] - at) < std::abs(s[k] - at)) k = i;
        return k;
    };
    std::vector<std::size_t> under;  // nó da malha de cada pilar
    for (const auto& q : plan.pillars) under.push_back(grid.at(nearest(grid.xs, q.x), nearest(grid.ys, q.y)));

    // Solo.
    const double own = (out.self + out.backfill) / area, weight = own + f.added;
    raft.xs = grid.xs, raft.ys = grid.ys;
    raft.pressure.assign(grid.size(), 0), raft.sunk.assign(grid.size(), 0);
    out.sunk.assign(count, 0);
    double least = 1e300;
    bool tipped = false;
    for (std::size_t i = 0; i < loads.soil.size(); ++i) {
        double n = 0, fx = 0, fy = 0;
        const auto load = loadOf(i, false, weight, &n, &fx, &fy);
        const double total = n + weight * area;
        out.sliders.push_back({total, fx, fy});
        const auto field = plate.solve(columns, load);
        if (!field) {
            if (!tipped) out.failures.push_back("O radier tomba ou é arrancado em \"" + loads.soil[i].name + "\".");
            tipped = true;
            continue;
        }
        const double more = std::max(0.0, 0.05 * std::max(n, 0.0) / area - own);  // NBR 6122: peso de pelo menos 5% da carga
        double peak = 0, low = 1e300;
        for (std::size_t k = 0; k < grid.size(); ++k) {
            const double pressed = out.subgrade * std::max(field->w[k], 0.0) + more;
            peak = std::max(peak, pressed), low = std::min(low, field->w[k] > 0 ? pressed : 0);
            raft.pressure[k] = std::max(raft.pressure[k], pressed);
            raft.sunk[k] = std::max(raft.sunk[k], field->w[k] - weight / out.subgrade);
        }
        if (peak > out.peak * (1 + 1e-9)) {
            out.peak = peak, out.lowest = low, out.soilCase = loads.soil[i].name, out.n = total + more * area;
            double mx = 0, my = 0;
            for (std::size_t q = 0; q < count; ++q)
                mx += load.forces[q].mx + load.forces[q].n * (columns[q].x - plan.cx), my += load.forces[q].my + load.forces[q].n * (columns[q].y - plan.cy);
            out.ex = mx / out.n, out.ey = my / out.n;
        }
        out.share = std::min(out.share, field->share);
        const double horizontal = std::hypot(fx, fy);
        if (f.friction > 0 && horizontal > 1) least = std::min(least, f.friction * total / horizontal);
        // Recalque só das cargas: o peso próprio troca com o do solo escavado.
        std::vector<double> down;
        for (std::size_t q = 0; q < count; ++q) {
            down.push_back(field->w[under[q]] - weight / out.subgrade);
            out.sunk[q] = std::max(out.sunk[q], down[q]);
            if (down[q] > out.settlement) out.settlement = down[q], out.settlementCase = loads.soil[i].name;
        }
        for (std::size_t q = 0; q < count; ++q)
            for (std::size_t r = q + 1; r < count; ++r) {
                const double apart = std::hypot(columns[q].x - columns[r].x, columns[q].y - columns[r].y), step = std::abs(down[q] - down[r]);
                if (apart > 0.1 && (!(out.apart > 0) || step / apart > out.difference / out.apart))
                    out.difference = step, out.apart = apart, out.pair = {plan.pillars[q].column, plan.pillars[r].column};
            }
    }
    if (least < 1e299) out.sliding = least;
    if (out.peak > f.soil * (1 + 1e-6))
        out.failures.push_back("Tensão no solo de " + fixed(out.peak / 1000, 0) + " kPa, acima da admissível (" + fixed(f.soil / 1000, 0) + " kPa).");
    if (out.share < 2.0 / 3 - 1e-6 && !tipped)
        out.failures.push_back("Só " + fixed(out.share * 100, 0) + "% da base fica comprimida; a NBR 6122 pede 2/3 com as cargas de serviço.");
    if (out.sliding > 0 && out.sliding < 1.5 - 1e-6) {
        out.slidingFailure = "Segurança ao deslizamento de " + fixed(out.sliding, 2) + ", menor que 1,5: aprofunde a base ou reveja o atrito.";
        out.failures.push_back(out.slidingFailure);
    }
    if (soilOnly) {
        out.raft = std::move(raft);
        return out;
    }

    // Concreto, com as cargas de cálculo: momentos de Wood e Armer na média de uma faixa de 3h, que é
    // como as barras vizinhas dividem os picos sob os pilares.
    const auto overX = windows(grid.xs, 3 * f.h), overY = windows(grid.ys, 3 * f.h);
    std::array<std::array<std::string, 2>, 2> worst;
    for (auto& face : raft.moments)
        for (auto& way : face) way.assign(grid.size(), 0);
    std::vector<slabs::PunchingInput> punching(count);
    const double mean = (raft.d[0] + raft.d[1]) / 2;
    const double heavier = own + 1.4 * f.added;
    bool lifted = false;
    raft.shearLimit = 0;
    std::vector<double> value(grid.size());
    for (std::size_t i = 0; i < loads.ultimate.size(); ++i) {
        const std::string& name = loads.ultimate[i].name;
        const auto load = loadOf(i, true, heavier, nullptr, nullptr, nullptr);
        const auto field = plate.solve(columns, load);
        if (!field) {
            if (!lifted && !tipped) out.failures.push_back("Com as cargas de cálculo de \"" + name + "\", o radier tomba ou é arrancado.");
            lifted = true;
            continue;
        }
        out.shareUltimate = std::min(out.shareUltimate, field->share);
        for (int face = 0; face < 2; ++face)
            for (int way = 0; way < 2; ++way) {
                const double sign = face ? -1 : 1;
                for (std::size_t k = 0; k < grid.size(); ++k) {
                    const double x = sign * field->mx[k], y = sign * field->my[k], t = std::abs(field->mxy[k]);
                    double mine = way ? y : x, other = way ? x : y;
                    // Se a outra direção já está comprimida, ela ajuda.
                    value[k] = other + t < 0 ? std::max(0.0, mine + (other < 0 ? t * t / -other : t)) : std::max(0.0, mine + t);
                }
                auto& kept = raft.moments[static_cast<std::size_t>(face)][static_cast<std::size_t>(way)];
                auto& mesh = raft.mesh[static_cast<std::size_t>(face)][static_cast<std::size_t>(way)];
                for (std::size_t j = 0; j < grid.ny(); ++j)
                    for (std::size_t c = 0; c < grid.nx(); ++c) {
                        double sum = 0;
                        if (way)
                            for (const auto& [k, w] : overX[c]) sum += w * value[grid.at(k, j)];
                        else
                            for (const auto& [k, w] : overY[j]) sum += w * value[grid.at(c, k)];
                        kept[grid.at(c, j)] = std::max(kept[grid.at(c, j)], sum);
                        if (sum > mesh.md) mesh.md = sum, mesh.worst = name;
                    }
            }
        for (std::size_t q = 0; q < count; ++q) {
            const auto& force = load.forces[q];
            if (force.n <= 0) continue;
            // Pressão média em volta do pilar, menos o peso, que não passa pela punção.
            const double rx = columns[q].ap / 2 + 2 * mean, ry = columns[q].bp / 2 + 2 * mean;
            double sum = 0, over = 0;
            for (std::size_t j = 0; j < grid.ny(); ++j)
                for (std::size_t c = 0; c < grid.nx(); ++c)
                    if (std::abs(grid.xs[c] - columns[q].x) <= rx + 1e-6 && std::abs(grid.ys[j] - columns[q].y) <= ry + 1e-6) {
                        const double t = plate.tributary(c, j);
                        sum += t * out.subgrade * std::max(field->w[grid.at(c, j)], 0.0), over += t;
                    }
            punching[q].cases.push_back({name, force.n, {force.mx, force.my}, std::max(0.0, sum / over - heavier)});
        }
        // Cortante de lado a lado, a d da face de cada pilar.
        for (int way = 0; way < 2; ++way) {
            const auto& s = way ? grid.ys : grid.xs;
            std::vector<double> line(s.size(), 0);
            for (std::size_t j = 0; j < grid.ny(); ++j)
                for (std::size_t c = 0; c < grid.nx(); ++c)
                    line[way ? j : c] += plate.tributary(c, j) * (out.subgrade * std::max(field->w[grid.at(c, j)], 0.0) - heavier);
            for (const auto& q : columns)
                for (int side : {-1, 1}) {
                    const double at = (way ? q.y : q.x) + side * ((way ? q.bp : q.ap) / 2 + mean);
                    if (at <= s.front() || at >= s.back()) continue;
                    double v = 0;
                    for (std::size_t k = 0; k < s.size(); ++k) {
                        const double low = k ? (s[k - 1] + s[k]) / 2 : s[k], high = k + 1 < s.size() ? (s[k] + s[k + 1]) / 2 : s[k];
                        v += line[k] * std::clamp((at - low) / (high - low), 0.0, 1.0);
                    }
                    for (std::size_t r = 0; r < count; ++r)
                        if ((way ? columns[r].y : columns[r].x) < at) v -= load.forces[r].n;
                    v = std::abs(v) / (way ? f.a : f.b);
                    if (v > raft.shear) raft.shear = v, raft.shearCase = name;
                }
        }
    }
    if (out.shareUltimate < 0.5 - 1e-6 && !lifted)
        out.failures.push_back("Com as cargas de cálculo, só " + fixed(out.shareUltimate * 100, 0) + "% da base fica comprimida; a NBR 6122 pede metade.");

    // Armadura: malhas nas duas faces, com pelo menos 0,67 ρmin (armada nas duas direções), e reforços
    // onde a envoltória passa delas. Sob os pilares, ρmin inteiro, como nos apoios das lajes.
    const double ratio = concrete::minimumRatio(out.fck);
    bool bent = true;
    std::vector<double> dense(count, 0);  // taxa pedida pela punção na faixa de cada pilar
    std::array<std::array<Chosen, 2>, 2> laid;
    const auto lay = [&](std::size_t face, std::size_t way) {
        std::vector<double> need(grid.size());
        for (std::size_t j = 0; j < grid.ny(); ++j)
            for (std::size_t c = 0; c < grid.nx(); ++c) {
                const std::size_t k = grid.at(c, j);
                const double as = concrete::requiredSteel(p, 1, raft.d[way], raft.moments[face][way][k]);
                bent = bent && as >= 0, need[k] = std::max(as, 0.0);
                for (std::size_t q = 0; q < count && !face; ++q) {
                    const double x = std::abs(grid.xs[c] - columns[q].x) - columns[q].ap / 2, y = std::abs(grid.ys[j] - columns[q].y) - columns[q].bp / 2;
                    if (x <= f.h && y <= f.h) need[k] = std::max(need[k], ratio * f.h);
                    if (dense[q] > 0 && x <= 3 * mean && y <= 3 * mean) need[k] = std::max(need[k], dense[q] * raft.d[way]);
                }
            }
        if (!bent) return;
        auto& chosen = laid[face][way] = arrange(f, plan, grid, need, p, static_cast<int>(face), static_cast<int>(way), raft.d[way], 0.67 * ratio * f.h);
        chosen.mesh.md = raft.mesh[face][way].md, chosen.mesh.worst = raft.mesh[face][way].worst;
        chosen.mesh.minimum = 0.67 * ratio * f.h, chosen.mesh.required = *std::max_element(need.begin(), need.end());
    };
    for (std::size_t q = 0; q < count; ++q) {
        auto& in = punching[q];
        const auto& at = plan.pillars[q];
        if (at.round) in.column = {{{0, 0}}, at.ap / std::sqrt(std::numbers::pi)};
        else in.column.hull = {{-at.ap / 2, -at.bp / 2}, {at.ap / 2, -at.bp / 2}, {at.ap / 2, at.bp / 2}, {-at.ap / 2, at.bp / 2}};
        in.h = f.h, in.d = mean, in.fck = out.fck, in.cover = f.cover;
        const double lowX = plan.cx - f.a / 2 - at.x, highX = lowX + f.a, lowY = plan.cy - f.b / 2 - at.y, highY = lowY + f.b;
        in.inside = [=](double x, double y) { return x >= lowX - 1e-9 && x <= highX + 1e-9 && y >= lowY - 1e-9 && y <= highY + 1e-9; };
        if (in.cases.empty()) in.cases.push_back({loads.ultimate.front().name, 0, {}, 0});
    }
    // Taxa de armadura na faixa do pilar mais 3d de cada lado.
    const auto rhoAt = [&](std::size_t q) {
        const auto& at = plan.pillars[q];
        std::array<double, 2> steel{};
        for (std::size_t way = 0; way < 2; ++way) {
            const double half = (way ? at.ap : at.bp) / 2 + 3 * mean, centre = way ? at.x : at.y;
            const double from = std::max(centre - half, way ? plan.cx - f.a / 2 : plan.cy - f.b / 2), to = std::min(centre + half, way ? plan.cx + f.a / 2 : plan.cy + f.b / 2);
            steel[way] = laid[0][way].mesh.provided;
            for (const auto& patch : laid[0][way].patches) {
                const double along = way ? at.y : at.x;
                if (along < (way ? patch.y0 : patch.x0) || along > (way ? patch.y1 : patch.x1)) continue;
                const double over = std::min(to, way ? patch.x1 : patch.y1) - std::max(from, way ? patch.x0 : patch.y0);
                if (over > 0) steel[way] += concrete::barArea(patch.diameter) / patch.spacing * over / (to - from);
            }
        }
        return std::sqrt(steel[0] / raft.d[0] * steel[1] / raft.d[1]);
    };
    for (std::size_t way = 0; way < 2; ++way)
        if (bent) lay(1, way);
    std::vector<slabs::PunchingResult> checked(count);
    std::vector<char> hopeless(count, 0);
    constexpr double kDense = 0.008;
    for (int pass = 0; pass < 5 && bent; ++pass) {
        for (std::size_t way = 0; way < 2; ++way)
            if (bent) lay(0, way);
        if (!bent || !laid[0][0].found || !laid[0][1].found) break;
        // Mais barras sob o pilar aumentam a resistência à punção (com a raiz cúbica da taxa): se
        // bastarem, dispensam os conectores.
        bool again = false;
        for (std::size_t q = 0; q < count; ++q) {
            punching[q].rho = rhoAt(q);
            checked[q] = slabs::checkPunching(punching[q]);
            const auto& r = checked[q];
            if (hopeless[q] || !r.needsStuds()) continue;
            const double wanted = std::max(punching[q].rho, dense[q]) * std::pow(r.bare / r.plain, 3) * 1.02;
            again = true;
            if (wanted > kDense || pass == 3) hopeless[q] = 1, dense[q] = 0;
            else dense[q] = wanted;
        }
        if (!again) break;
    }
    if (!bent) out.failures.push_back("Espessura insuficiente para a flexão (x/d acima de 0,45): aumente a espessura.");
    for (std::size_t face = 0; face < 2 && bent; ++face)
        for (std::size_t way = 0; way < 2; ++way) {
            const auto& chosen = laid[face][way];
            raft.mesh[face][way] = chosen.mesh;
            raft.patches.insert(raft.patches.end(), chosen.patches.begin(), chosen.patches.end());
            out.steelMass += chosen.mass;
            if (!chosen.found) {
                bent = false;
                out.failures.push_back(std::string("A armadura de ") + (face ? "cima" : "baixo") + " paralela a " + (way ? "Y" : "X") +
                                       " não cabe: aumente a espessura ou mude a bitola.");
            }
        }
    for (std::size_t q = 0; q < count && bent; ++q) {
        RaftPunching own_;
        own_.input = std::move(punching[q]), own_.result = std::move(checked[q]);
        const auto& in = own_.input;
        const auto& r = own_.result;
        for (const auto& text : r.failures)
            out.failures.push_back("Punção no pilar " + m.elementName(plan.pillars[q].column) + ": " + text + ".");
        if (r.tauFace > out.tau) out.tau = out.tauAxial = r.tauFace, out.tauCase = r.worst;
        out.tauLimit = r.limitFace;
        own_.critical = slabs::contourPath(in, r.nearer > 0 ? r.nearer : 2 * mean, r.open);
        if (r.studs.layers) {
            own_.studs = slabs::studPlaces(in, r);
            own_.outer = slabs::contourPath(in, r.studs.reach() + 2 * mean);
            raft.studMass += r.studs.mass();
        }
        raft.columns.push_back(std::move(own_));
    }

    // Cortante sem estribos, com a armadura de baixo da malha.
    raft.shearLimit = bent ? std::min(slabs::plainShear(p, mean, raft.mesh[0][0].provided / mean), slabs::plainShear(p, mean, raft.mesh[0][1].provided / mean)) : 0;
    if (bent && raft.shear > raft.shearLimit * (1 + 1e-6))
        out.failures.push_back("Cortante de lado a lado de " + fixed(raft.shear / 1000, 0) + " kN/m, acima de VRd1 (" + fixed(raft.shearLimit / 1000, 0) +
                               " kN/m): aumente a espessura.");

    bool waiting = false;
    out.anchorage = startersNeed(m, plan, loads, p, &out.starter, &waiting);
    if (waiting) out.notes.push_back("Há pilar ainda não detalhado: a espessura foi conferida para arranques de 12,5 mm.");
    out.reach = raft.d[1] - 0.008;
    if (out.reach < out.anchorage - 1e-6)
        out.failures.push_back("Espessura insuficiente para ancorar os arranques de " + fixed(out.starter * 1000, 1) + " mm: a altura útil precisa de " +
                               cm(out.anchorage) + ".");
    else if (out.reach < out.anchorage + kStep)
        out.notes.push_back("A espessura está no limite da ancoragem dos arranques de " + fixed(out.starter * 1000, 1) +
                            " mm: com barras mais finas nos pilares, ela pode ser menor.");
    std::string near;
    for (int id : overlapping(m, f)) near += (near.empty() ? "" : ", ") + nameOf(m.footings().at(id));
    if (!near.empty()) out.failures.push_back("Sobrepõe " + near + ": exclua essas fundações ou mude as medidas.");
    if (out.guessed)
        out.notes.push_back("Coeficiente de reação não informado: usado o estimado, " + fixed(out.subgrade / 1000, 0) +
                            " kN/m³ (120 × tensão admissível). Os momentos e os recalques dependem dele: peça o valor ao geotécnico.");
    if (out.share < 1 - 1e-6 && out.share >= 2.0 / 3 - 1e-6)
        out.notes.push_back("Parte da base descola em alguma combinação; ali o solo não puxa.");
    if (raft.studs()) out.notes.push_back("Há conectores de punção: com mais espessura, eles deixam de ser necessários.");
    out.notes.push_back("O recalque do radier só volta para os esforços do prédio com \"Prédio e fundação juntos\" ligado em Considerações.");
    out.raft = std::move(raft);
    return out;
}
}

FootingDesign designRaft(const StructuralModel& m, const Footing& f, const Loads& loads) { return design(m, f, loads, false); }

std::vector<double> raftFlexibility(const StructuralModel& m, const Footing& f, const Layout& plan) {
    std::vector<elastic::Column> columns;
    for (const auto& q : plan.pillars) columns.push_back({q.x, q.y, q.ap, q.bp});
    return plateOf(f, plan, m.materials().at(f.material), columns, false, f.subgrade > 0 ? f.subgrade : estimatedSubgrade(f.soil)).flexibility(columns);
}

std::optional<Footing> sizeRaft(const StructuralModel& m, Footing f, const Loads& loads, std::string* error) {
    const auto fail = [&](const std::string& why) -> std::optional<Footing> {
        if (error) *error = why;
        return std::nullopt;
    };
    const Layout plan = layoutOf(m, f);
    if (!plan.error.empty()) return fail(plan.error);
    const auto material = m.materials().find(f.material);
    if (material == m.materials().end()) return fail("Escolha o concreto do radier.");
    concrete::Params p;
    p.fck = material->second.strengthCompression;
    if (p.fck < 20e6 - 1 || p.fck > concrete::kMaxFck + 1) return fail("Escolha um concreto de C20 a C50 para o radier.");
    if (!(f.soil > 0)) return fail("Informe a tensão admissível do solo.");
    if (loads.soil.empty() || loads.others.size() + 1 != plan.pillars.size()) return fail("Sem resultados: calcule a estrutura (F5).");
    const double depth = f.depth;
    // Borda além da face dos pilares: esquerda, direita, frente e fundos.
    std::array<double, 4> margin;
    margin.fill(f.gap);
    double low[2] = {1e300, 1e300}, high[2] = {-1e300, -1e300};
    for (const auto& q : plan.pillars) {
        low[0] = std::min(low[0], q.x - q.ap / 2), high[0] = std::max(high[0], q.x + q.ap / 2);
        low[1] = std::min(low[1], q.y - q.bp / 2), high[1] = std::max(high[1], q.y + q.bp / 2);
    }
    const auto place = [&] {
        const auto side = [&](int axis, double& length, double& centre) {
            const double from = low[axis] - margin[static_cast<std::size_t>(2 * axis)], to = high[axis] + margin[static_cast<std::size_t>(2 * axis + 1)];
            length = std::max(0.60, upTo(to - from)), centre = std::round((from + to) / 2 * 1000) / 1000;
        };
        side(0, f.a, f.shift), side(1, f.b, f.shiftY);
        f.depth = std::max(depth, f.h);
    };
    f.h = std::max(0.20, upTo(startersNeed(m, plan, loads, p, nullptr, nullptr) + f.cover + 0.032));
    const auto grown = [&](const FootingDesign& d) {
        // Cresce para o lado mais comprimido; com a tensão média já alta, para todos.
        const auto& raft = *d.raft;
        const double mean = d.n / (f.a * f.b);
        const std::size_t top = static_cast<std::size_t>(std::max_element(raft.pressure.begin(), raft.pressure.end()) - raft.pressure.begin());
        const double x = raft.xs[top % raft.xs.size()] - f.shift, y = raft.ys[top / raft.xs.size()] - f.shiftY;
        std::array<bool, 4> sides{x < -0.3 * f.a, x > 0.3 * f.a, y < -0.3 * f.b, y > 0.3 * f.b};
        const bool all = mean > 0.8 * f.soil;
        // Longe da admissível, cresce mais de uma vez.
        const double wider = std::clamp(std::round((d.peak / f.soil - 1) * std::min(f.a, f.b) / 8 / kStep) * kStep, 0.10, 0.60);
        bool any = false;
        for (std::size_t k = 0; k < 4; ++k)
            if ((all || sides[k]) && margin[k] < 6) margin[k] += wider, any = true;
        return any;
    };
    // Quanto falta de espessura: a maior relação entre solicitação e resistência.
    const auto shortage = [&](const FootingDesign& d) {
        if (!d.raft || d.raft->columns.size() != plan.pillars.size()) return 1.5;
        double ratio = d.raft->shear / d.raft->shearLimit;
        for (const auto& c : d.raft->columns) ratio = std::max({ratio, c.result.tauFace / c.result.limitFace, c.result.bare / c.result.plain});
        return ratio;
    };
    // Menor espessura que atende com estas bordas, sem conectores; vazio se nem 3 m bastam.
    const auto settle = [&](double from) -> std::optional<FootingDesign> {
        f.h = from;
        for (int pass = 0; pass < 200 && f.h <= 3; ++pass) {
            place();
            const auto soil = design(m, f, loads, true);
            if (!soil.errors.empty()) {
                if (error) *error = soil.errors.front();
                return std::nullopt;
            }
            if (!soil.raft || !(soil.peak > 0) || soil.share < 2.0 / 3 - 1e-6 || soil.peak > f.soil * (1 + 1e-6)) {
                bool room = false;
                if (!f.atLimit) {
                    if (soil.raft && soil.peak > 0) room = grown(soil);
                    else
                        for (double& side : margin)
                            if (side < 6) side += 0.20, room = true;
                }
                if (!room) f.h += kStep;  // a tensão se concentra sob os pilares: mais rígido
                continue;
            }
            auto whole = design(m, f, loads, false);
            if (whole.peak > f.soil * (1 + 1e-6)) {  // malha mais fina: a tensão subiu um pouco
                if (f.atLimit || !grown(whole)) f.h += kStep;
                continue;
            }
            const double ratio = shortage(whole);
            if (ratio <= 1 + 1e-9 && whole.reach >= whole.anchorage - 1e-6) return whole;
            // A resistência cresce mais que d.
            f.h += std::max(kStep, std::floor((ratio - 1) * f.h / 3 / kStep) * kStep);
        }
        return std::nullopt;
    };
    // Um metro cúbico de concreto, com a forma e o lançamento, custa mais ou menos como 60 kg de aço.
    const auto cost = [](const FootingDesign& d) { return 60 * d.volume + d.steelMass; };
    const double thinnest = f.h;
    std::optional<Footing> best;
    double cheapest = std::numeric_limits<double>::max(), start = thinnest;
    // Bordas maiores dão mais contorno aos pilares de borda e de canto, e mais espessura troca por aço.
    for (double wider = 0; wider <= (f.atLimit ? 0.0 : 1.5); wider += 0.25) {
        margin.fill(f.gap + wider);
        f.h = thinnest, place();
        if (60 * f.a * f.b * thinnest >= cheapest) break;  // já custa mais só de concreto
        auto found = settle(start);
        if (!found) {
            if (error && !error->empty()) return std::nullopt;
            continue;
        }
        if (cost(*found) < cheapest) cheapest = cost(*found), best = f;
        start = std::max(thinnest, f.h - 0.15);  // com mais borda, a espessura cai pouco
        for (int more = 0; more < 4; ++more) {
            f.h += kStep, place();
            found = design(m, f, loads, false);
            if (shortage(*found) > 1 + 1e-9 || found->peak > f.soil * (1 + 1e-6) || cost(*found) >= cheapest) break;
            cheapest = cost(*found), best = f;
        }
    }
    if (!best) return fail("Nenhum radier de até 3 m de espessura atende: reveja a tensão admissível, os pilares ou o fck.");
    return best;
}
}
