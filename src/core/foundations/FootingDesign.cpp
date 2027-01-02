#include "core/foundations/FootingDesign.h"

#include "core/concrete/Formulas.h"
#include "core/foundations/Linked.h"
#include "core/foundations/Parts.h"
#include "core/foundations/PileCap.h"
#include "core/foundations/Raft.h"
#include "core/foundations/Strip.h"
#include "core/materials/Material.h"
#include "core/solver/Spatial.h"
#include "core/units/Number.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>

namespace viga::foundations {
using namespace parts;
using model::ElementId;
using model::Footing;
using model::FootingKind;
using model::NodeId;
using model::StructuralModel;

std::optional<Contact> contact(double a, double b, double n, double ex, double ey) {
    if (!(n > 0) || !(a > 0) || !(b > 0)) return std::nullopt;
    if (std::abs(ex) >= 0.495 * a || std::abs(ey) >= 0.495 * b) return std::nullopt;
    // Em coordenadas de -1 a 1 e tensões relativas à média: mínimo da energia
    // ½∫σ² − N·(c + kx·ex + ky·ey), convexa, pelo método de Newton.
    const Polygon whole = rectangle(2, 2);
    const double u = 2 * ex / a, v = 2 * ey / b;
    const double load[3] = {4, 4 * u, 4 * v};
    double k[3] = {1, 3 * u, 3 * v};  // a solução sem descolamento
    const auto energy = [&](const double* q) {
        const Polygon zone = clip(whole, q[0], q[1], q[2]);
        return integrate(zone, [&](double x, double y) {
                   const double s = q[0] + q[1] * x + q[2] * y;
                   return s * s / 2;
               }) - load[0] * q[0] - load[1] * q[1] - load[2] * q[2];
    };
    bool done = false;
    for (int step = 0; step < 200 && !done; ++step) {
        const Polygon zone = clip(whole, k[0], k[1], k[2]);
        double g[3], j[3][3];
        const auto shape = [](int i, double x, double y) { return i == 0 ? 1.0 : i == 1 ? x : y; };
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c)
                j[r][c] = integrate(zone, [&](double x, double y) { return shape(r, x, y) * shape(c, x, y); });
            g[r] = j[r][0] * k[0] + j[r][1] * k[1] + j[r][2] * k[2] - load[r];
        }
        if (std::hypot(g[0], g[1], g[2]) < 1e-9) {
            done = true;
            break;
        }
        const double det = j[0][0] * (j[1][1] * j[2][2] - j[1][2] * j[2][1]) -
                           j[0][1] * (j[1][0] * j[2][2] - j[1][2] * j[2][0]) +
                           j[0][2] * (j[1][0] * j[2][1] - j[1][1] * j[2][0]);
        if (!(std::abs(det) > 1e-14)) return std::nullopt;
        double move[3];
        for (int c = 0; c < 3; ++c) {
            double t[3][3];
            for (int r = 0; r < 3; ++r)
                for (int q = 0; q < 3; ++q) t[r][q] = q == c ? -g[r] : j[r][q];
            move[c] = (t[0][0] * (t[1][1] * t[2][2] - t[1][2] * t[2][1]) -
                       t[0][1] * (t[1][0] * t[2][2] - t[1][2] * t[2][0]) +
                       t[0][2] * (t[1][0] * t[2][1] - t[1][1] * t[2][0])) / det;
        }
        const double before = energy(k), slope = g[0] * move[0] + g[1] * move[1] + g[2] * move[2];
        double t = 1;
        for (int cut = 0; cut < 40; ++cut, t /= 2) {
            const double q[3] = {k[0] + t * move[0], k[1] + t * move[1], k[2] + t * move[2]};
            if (energy(q) <= before + 1e-4 * t * slope + 1e-14) break;
        }
        for (int i = 0; i < 3; ++i) k[i] += t * move[i];
    }
    if (!done) return std::nullopt;
    const double mean = n / (a * b);
    Contact out;
    out.plane = {k[0] * mean, k[1] * mean * 2 / a, k[2] * mean * 2 / b};
    out.share = integrate(clip(whole, k[0], k[1], k[2]), [](double, double) { return 1.0; }) / 4;
    const double low = k[0] - std::abs(k[1]) - std::abs(k[2]);
    out.peak = (k[0] + std::abs(k[1]) + std::abs(k[2])) * mean;
    out.lowest = std::max(low, 0.0) * mean;
    if (low >= -1e-9) out.share = 1;
    return out;
}

std::array<double, 6> reactionAt(const solver::Results& r, NodeId node) {
    for (const auto& q : r.reactions)
        if (q.node == node) return {q.forceX, 0, q.force, 0, q.moment, 0};
    return {};
}
std::array<double, 6> reactionAt(const solver::Results3d& r, NodeId node) {
    for (const auto& q : r.reactions)
        if (q.node == node) return {q.value[0], q.value[1], q.value[2], q.value[3], q.value[4], q.value[5]};
    return {};
}

std::string nameOf(const Footing& f) {
    return (f.kind == FootingKind::PileCap ? "B" : f.kind == FootingKind::Raft ? "R" : "S") + std::to_string(f.id);
}

NodeId alignedColumn(const StructuralModel& m, NodeId node, bool alongX, int sign) {
    if (!m.nodes().count(node)) return 0;
    const auto p = m.point3d(node);
    NodeId out = 0;
    double nearest = 1e300;
    for (const auto& [other, support] : m.supports()) {
        const auto q = m.point3d(other);
        const double ahead = sign * (alongX ? q.x - p.x : q.y - p.y), aside = alongX ? q.y - p.y : q.x - p.x;
        if (other == node || std::abs(q.z - p.z) > 1e-4 || std::abs(aside) > 0.011 || ahead < 0.05 || ahead > nearest) continue;
        if (checkNode(m, other).empty()) nearest = ahead, out = other;
    }
    return out;
}

double FootingDesign::worst(double soilLimit) const {
    // No bloco, soilLimit é a carga admissível da estaca.
    if (kind == FootingKind::PileCap)
        return std::max({soilLimit > 0 ? pilePeak / soilLimit : 0, limitColumn > 0 ? strutColumn / limitColumn : 0,
                         limitPile > 0 ? strutPile / limitPile : 0});
    return std::max(soilLimit > 0 ? peak / soilLimit : 0, tauLimit > 0 ? tau / tauLimit : 0);
}

std::string checkNode(const StructuralModel& m, NodeId node, ElementId* column) {
    Column c;
    const auto reason = columnAt(m, node, c);
    if (column) *column = c.id;
    return reason;
}

std::vector<NodeId> freeNodes(const StructuralModel& m) {
    std::vector<NodeId> out;
    for (const auto& [node, support] : m.supports()) {
        const bool taken = std::any_of(m.footings().begin(), m.footings().end(), [node = node](const auto& f) {
            return f.second.serves(node);
        });
        if (!taken && checkNode(m, node).empty()) out.push_back(node);
    }
    return out;
}

std::vector<int> overlapping(const StructuralModel& m, const Footing& footing) {
    std::vector<int> out;
    if (!m.nodes().count(footing.node)) return out;
    // Caixa em volta do contorno: no bloco de 3 estacas, a favor da segurança.
    const auto boxOf = [&](const Footing& f) {
        const Layout plan = layoutOf(m, f);
        const auto at = m.point3d(f.node);
        std::array<double, 6> box{1e30, -1e30, 1e30, -1e30, at.z - plan.height, at.z};
        for (const auto& q : plan.outline)
            box[0] = std::min(box[0], at.x + q[0]), box[1] = std::max(box[1], at.x + q[0]),
            box[2] = std::min(box[2], at.y + q[1]), box[3] = std::max(box[3], at.y + q[1]);
        return box;
    };
    const auto own = boxOf(footing);
    for (const auto& [id, other] : m.footings()) {
        if (id == footing.id || other.node == footing.node || !m.nodes().count(other.node)) continue;
        const auto box = boxOf(other);
        bool crosses = true;
        for (std::size_t k = 0; k < 6; k += 2) crosses = crosses && own[k] < box[k + 1] - 1e-9 && box[k] < own[k + 1] - 1e-9;
        if (crosses) out.push_back(id);
    }
    return out;
}

namespace {
// Aterro sobre a sapata (m³): o que sobra da caixa até o terreno, sem o pilar.
double backfillOf(const Footing& f, double ap, double bp, const Taper& taper) {
    return std::max(0.0, f.a * f.b - ap * bp) * (f.depth - f.h) + f.a * f.b * f.h - taper.volume;
}
}

FootingDesign designFooting(const StructuralModel& m, const Footing& f, const Loads& loads) {
    if (f.kind == FootingKind::PileCap) return designCap(m, f, loads);
    if (f.kind == FootingKind::Strip) return designStrip(m, f, loads);
    if (f.kind == FootingKind::Raft) return designRaft(m, f, loads);
    if (f.kind != FootingKind::Isolated) return designLinked(m, f, loads);
    FootingDesign out;
    out.id = f.id;
    out.node = f.node;
    Column column;
    if (const auto reason = columnAt(m, f.node, column); !reason.empty()) {
        out.errors.push_back(reason);
        return out;
    }
    out.column = column.id, out.ap = column.ap, out.bp = column.bp;
    if (column.round) out.notes.push_back("Pilar circular: a sapata usa o quadrado de mesma área.");
    const auto material = m.materials().find(f.material);
    if (material == m.materials().end() || material->second.strengthCompression < 20e6 - 1 ||
        material->second.strengthCompression > concrete::kMaxFck + 1) {
        out.errors.push_back("Escolha um concreto de C20 a C50 para a sapata.");
        return out;
    }
    if (loads.soil.empty() || loads.ultimate.empty()) {
        out.errors.push_back("Sem resultados: calcule a estrutura (F5).");
        return out;
    }
    if (f.a < out.ap - 1e-9 || f.b < out.bp - 1e-9) {
        out.errors.push_back("A sapata é menor que o pilar.");
        return out;
    }
    if (f.depth < f.h - 1e-9) {
        out.errors.push_back("A profundidade da base (" + cm(f.depth) + ") é menor que a altura da sapata (" +
                             cm(f.h) + ").");
        return out;
    }
    concrete::Params p;
    p.fck = out.fck = material->second.strengthCompression;
    p.cover = f.cover;
    const double unit = material->second.unitWeight > 0 ? material->second.unitWeight : 25e3;
    const Taper taper = taperOf(f, out.ap, out.bp);
    out.edge = taper.edge;
    out.volume = taper.volume;
    out.self = out.volume * unit;
    out.backfill = backfillOf(f, out.ap, out.bp, taper) * f.soilWeight;
    if (f.sloped && !taper.sloped)
        out.notes.push_back("Sapata pequena demais para inclinar a face de cima: ficou com altura constante.");

    if (std::min(f.a, f.b) < 0.60 - 1e-9)
        out.failures.push_back("Lado menor que 60 cm, o mínimo da NBR 6122.");
    // Rígida nas duas direções (22.6.1).
    out.rigidity = std::max(f.a - out.ap, f.b - out.bp) / 3;
    if (f.h < out.rigidity - 1e-6)
        out.failures.push_back("Sapata flexível: para ser rígida, a altura precisa de " + cm(out.rigidity) +
                               " (NBR 6118, 22.6.1).");

    // Solo: combinações de serviço. O peso da sapata e do aterro conta pelo menos
    // 5% da carga vertical (NBR 6122, 5.6).
    bool tipped = false;
    out.sliding = 0;
    double least = 1e300;
    if (f.subgrade > 0)
        for (const Case& c : loads.soil) {
            const double moved = std::max(c.reaction[2], 0.0) / (f.subgrade * f.a * f.b);
            out.settlements.push_back(moved);
            if (moved > out.settlement) out.settlement = moved, out.settlementCase = c.name;
        }
    std::vector<Case> soil = loads.soil, ultimate = loads.ultimate;
    soil.insert(soil.end(), loads.extraSoil.begin(), loads.extraSoil.end());
    ultimate.insert(ultimate.end(), loads.extraUltimate.begin(), loads.extraUltimate.end());
    for (std::size_t i = 0; i < loads.soil.size(); ++i) {
        const auto& r = loads.soil[i].reaction;
        out.sliders.push_back({r[2] + out.self + out.backfill, r[0], r[1]});
    }
    for (const Case& c : soil) {
        const double weight = std::max(out.self + out.backfill, 0.05 * std::max(c.reaction[2], 0.0));
        // O mínimo de 5% só aumenta a tensão; na estabilidade vale o peso real.
        const Base heavy = atBase(c, f.h, weight), real = atBase(c, f.h, out.self + out.backfill);
        const auto pressed = contact(f.a, f.b, heavy.n, heavy.ex, heavy.ey);
        const auto stable = contact(f.a, f.b, real.n, real.ex, real.ey);
        if (!pressed || !stable) {
            if (!tipped)
                out.failures.push_back(real.n > 0 ? "A resultante cai fora da base em \"" + c.name + "\": a sapata tomba."
                                                  : "O apoio é arrancado em \"" + c.name + "\": a sapata não resiste.");
            tipped = true;
            continue;
        }
        if (pressed->peak > out.peak * (1 + 1e-9)) {
            out.peak = pressed->peak, out.lowest = pressed->lowest, out.soilCase = c.name;
            out.n = heavy.n, out.ex = heavy.ex, out.ey = heavy.ey;
        }
        out.share = std::min(out.share, stable->share);
        if (f.friction > 0 && real.horizontal > 1) least = std::min(least, f.friction * real.n / real.horizontal);
    }
    if (least < 1e299) out.sliding = least;
    if (out.peak > f.soil * (1 + 1e-6))
        out.failures.push_back("Tensão no solo de " + fixed(out.peak / 1000, 0) + " kPa, acima da admissível (" +
                               fixed(f.soil / 1000, 0) + " kPa).");
    if (out.share < 2.0 / 3 - 1e-6)
        out.failures.push_back("Só " + fixed(out.share * 100, 0) +
                               "% da base fica comprimida; a NBR 6122 pede 2/3 com as cargas de serviço.");
    if (out.sliding > 0 && out.sliding < 1.5 - 1e-6) {
        out.slidingFailure = "Segurança ao deslizamento de " + fixed(out.sliding, 2) +
                             ", menor que 1,5: aumente ou aprofunde a base, ligue as sapatas por vigas baldrame ou reveja o atrito.";
        out.failures.push_back(out.slidingFailure);
    }

    // Concreto: combinações últimas. O peso próprio não flete a sapata.
    const bool xOuter = f.a - out.ap >= f.b - out.bp;
    const double guess = f.phi > 0 ? f.phi : 0.0125;
    const double outer = f.h - f.cover - guess / 2, inner = outer - guess;
    out.steel[0].d = xOuter ? outer : inner;
    out.steel[1].d = xOuter ? inner : outer;
    if (!(inner > 0.05)) {
        out.errors.push_back("Altura pequena demais para o cobrimento.");
        return out;
    }
    const double d = (outer + inner) / 2;
    out.steel[0].arm = f.a / 2 - 0.35 * out.ap;
    out.steel[1].arm = f.b / 2 - 0.35 * out.bp;
    const double perimeter = 2 * (out.ap + out.bp);
    out.tauLimit = 0.27 * (1 - out.fck / 250e6) * concrete::fcd(p);
    // K da tabela 19.2 e Wp no contorno do próprio pilar (19.5.2.2 com distância zero).
    const auto momentShare = [](double along, double across) {
        const double r = std::clamp(along / across, 0.5, 3.0);
        return r <= 1 ? 0.45 + (r - 0.5) * 0.30 : r <= 2 ? 0.60 + (r - 1) * 0.10 : 0.70 + (r - 2) * 0.10;
    };
    const double weight = out.self + out.backfill;
    // Na inclinada o concreto se junta no meio: no balanço conta só o peso que há na borda, o menor.
    const double relief = taper.sloped ? std::min(weight, f.a * f.b * (taper.edge * unit + (f.depth - taper.edge) * f.soilWeight)) : weight;
    bool lifted = false;
    for (const Case& c : ultimate) {
        const Base q = atBase(c, f.h, weight);
        const auto pressed = contact(f.a, f.b, q.n, q.ex, q.ey);
        if (!pressed) {
            if (!lifted && !tipped)
                out.failures.push_back("Com as cargas de cálculo de \"" + c.name + "\", a sapata tomba ou é arrancada.");
            lifted = true;
            continue;
        }
        out.shareUltimate = std::min(out.shareUltimate, pressed->share);
        for (int k = 0; k < 2; ++k)
            for (int sign : {-1, 1}) {
                const double from = 0.35 * (k ? out.bp : out.ap);
                const double md = momentAt(*pressed, f.a, f.b, k, sign, from, relief);
                auto& s = out.steel[static_cast<std::size_t>(k)];
                if (md > s.md) s.md = md, s.worst = c.name;
            }
        const double axial = std::max(c.reaction[2], 0.0) / (perimeter * d);
        const double tau = axial +
                           momentShare(out.ap, out.bp) * std::abs(c.reaction[4]) /
                               ((out.ap * out.ap / 2 + out.ap * out.bp) * d) +
                           momentShare(out.bp, out.ap) * std::abs(c.reaction[3]) /
                               ((out.bp * out.bp / 2 + out.ap * out.bp) * d);
        if (tau > out.tau) out.tau = tau, out.tauAxial = axial, out.tauCase = c.name;
    }
    if (out.shareUltimate < 0.5 - 1e-6 && !lifted)
        out.failures.push_back("Com as cargas de cálculo, só " + fixed(out.shareUltimate * 100, 0) +
                               "% da base fica comprimida; a NBR 6122 pede metade.");
    if (out.tau > out.tauLimit * (1 + 1e-6))
        out.failures.push_back("Compressão diagonal junto ao pilar: " + fixed(out.tau / 1e6, 2) + " MPa, acima de " +
                               fixed(out.tauLimit / 1e6, 2) + " MPa. Aumente a altura.");

    // Arranque do pilar: ancoragem reta, em boa aderência, dentro da altura útil.
    out.starter = loads.starter > 0 ? loads.starter : 0.0125;
    out.anchorage = concrete::anchorageLength(p, out.starter, true);
    out.reach = inner;
    if (loads.starter <= 0)
        out.notes.push_back("O pilar ainda não foi detalhado: a altura foi conferida para arranques de 12,5 mm.");
    if (inner < out.anchorage - 1e-6)
        out.failures.push_back("Altura insuficiente para ancorar os arranques de " + fixed(out.starter * 1000, 1) +
                               " mm: a altura útil precisa de " + cm(out.anchorage) + ".");

    for (int k = 0; k < 2; ++k) {
        auto& s = out.steel[static_cast<std::size_t>(k)];
        const double length = k ? f.b : f.a, across = k ? f.a : f.b;
        const double needed = s.md / (0.85 * s.d * concrete::fyd(p));
        // Área da seção junto do pilar: retângulo na borda e trapézio em cima, na inclinada.
        const double section = across * taper.edge + (f.h - taper.edge) * (across + (k ? taper.topA : taper.topB)) / 2;
        s.minimum = 0.67 * concrete::minimumRatio(out.fck) * section;
        s.required = std::max(needed, s.minimum);
        chooseBars(s, f.phi, length, across, f.cover, taper.edge, taper.sloped);
        if (!s.bars)
            out.failures.push_back(std::string("A armadura paralela a ") + (k ? "Y" : "X") +
                                   " não cabe com espaçamento de 10 a 20 cm: mude a bitola ou aumente a altura.");
        out.steelMass += s.mass;
    }
    std::string near;
    for (int id : overlapping(m, f)) near += (near.empty() ? "" : ", ") + nameOf(m.footings().at(id));
    if (!near.empty())
        out.failures.push_back("Sobrepõe " + near + ": use uma sapata associada para os dois pilares.");
    if (out.share < 1 - 1e-6 && out.share >= 2.0 / 3 - 1e-6)
        out.notes.push_back("Parte da base descola em alguma combinação; a tensão considera só a área comprimida.");
    if (!m.spatial())
        out.notes.push_back("Estrutura plana: a sapata não recebe força nem momento fora do plano do desenho.");
    return out;
}

double estimatedSubgrade(double soil) { return 120 * soil; }

std::map<int, Distortion> distortions(const StructuralModel& m, const std::map<int, FootingDesign>& designs) {
    std::map<int, Distortion> out;
    for (auto a = designs.begin(); a != designs.end(); ++a)
        for (auto b = std::next(a); b != designs.end(); ++b) {
            const auto &p = a->second, &q = b->second;
            if (p.settlements.empty() || p.settlements.size() != q.settlements.size()) continue;
            const auto u = m.point3d(p.node), v = m.point3d(q.node);
            Distortion pair{a->first, b->first, 0, std::hypot(u.x - v.x, u.y - v.y)};
            if (!(pair.distance > 0.1)) continue;
            for (std::size_t i = 0; i < p.settlements.size(); ++i)
                pair.difference = std::max(pair.difference, std::abs(p.settlements[i] - q.settlements[i]));
            for (int id : {a->first, b->first})
                if (!out.count(id) || pair.value() > out.at(id).value()) out[id] = pair;
        }
    return out;
}

std::optional<Footing> sizeFooting(const StructuralModel& m, Footing f, const Loads& loads, std::string* error) {
    const auto fail = [&](const std::string& why) -> std::optional<Footing> {
        if (error) *error = why;
        return std::nullopt;
    };
    if (f.kind == FootingKind::PileCap) return sizeCap(m, f, loads, error);
    if (f.kind == FootingKind::Strip) return sizeStrip(m, f, loads, error);
    if (f.kind == FootingKind::Raft) return sizeRaft(m, f, loads, error);
    if (f.kind != FootingKind::Isolated) return sizeLinked(m, f, loads, error);
    Column column;
    if (const auto reason = columnAt(m, f.node, column); !reason.empty()) return fail(reason);
    if (loads.soil.empty() || loads.ultimate.empty()) return fail("Sem resultados: calcule a estrutura (F5).");
    const auto material = m.materials().find(f.material);
    if (material == m.materials().end()) return fail("Escolha o concreto da sapata.");
    concrete::Params p;
    p.fck = material->second.strengthCompression;
    if (p.fck < 20e6 - 1 || p.fck > concrete::kMaxFck + 1) return fail("Escolha um concreto de C20 a C50 para a sapata.");
    if (!(f.soil > 0)) return fail("Informe a tensão admissível do solo.");
    const double guess = f.phi > 0 ? f.phi : 0.0125;
    const double anchored =
        concrete::anchorageLength(p, loads.starter > 0 ? loads.starter : 0.0125, true) + f.cover + 1.5 * guess;
    const double depth = f.depth;
    std::vector<Case> soils = loads.soil, ultimates = loads.ultimate;
    soils.insert(soils.end(), loads.extraSoil.begin(), loads.extraSoil.end());
    ultimates.insert(ultimates.end(), loads.extraUltimate.begin(), loads.extraUltimate.end());
    // Balanços iguais: o lado menor cresce de 5 em 5 cm.
    for (double overhang = 0; overhang < 4.0; overhang += kStep / 2) {
        f.a = std::max(0.60, upTo(column.ap + 2 * overhang));
        f.b = std::max(0.60, upTo(column.bp + 2 * overhang));
        if (std::max(f.a, f.b) > 8) break;
        const double h = std::max({0.30, upTo(anchored), upTo(std::max(f.a - column.ap, f.b - column.bp) / 3)});
        // A profundidade só cresce se a altura não couber nela.
        f.h = h, f.depth = std::max(depth, h);
        bool soil = true;
        const Taper taper = taperOf(f, column.ap, column.bp);
        double weight = taper.volume * (material->second.unitWeight > 0 ? material->second.unitWeight : 25e3) +
                        backfillOf(f, column.ap, column.bp, taper) * f.soilWeight;
        for (const Case& c : soils) {
            const Base real = atBase(c, f.h, weight);
            const Base heavy = atBase(c, f.h, std::max(weight, 0.05 * std::max(c.reaction[2], 0.0)));
            const auto s = contact(f.a, f.b, real.n, real.ex, real.ey);
            const auto t = contact(f.a, f.b, heavy.n, heavy.ex, heavy.ey);
            soil = soil && s && t && s->share >= 2.0 / 3 && t->peak <= f.soil;
            if (!soil) break;
        }
        for (const Case& c : ultimates) {
            if (!soil) break;
            const Base q = atBase(c, f.h, weight);
            const auto s = contact(f.a, f.b, q.n, q.ex, q.ey);
            soil = s && s->share >= 0.5;
        }
        if (!soil) continue;
        // Mais altura só se a diagonal comprimida ou a armadura pedirem.
        for (; f.h <= 3; f.h += kStep) {
            f.depth = std::max(depth, f.h);
            const auto design = designFooting(m, f, loads);
            if (!design.errors.empty()) return fail(design.errors.front());
            if (design.tau <= design.tauLimit && design.steel[0].bars && design.steel[1].bars) break;
        }
        const auto design = designFooting(m, f, loads);
        // O peso da altura a mais pode ter passado a tensão: continua crescendo.
        if (design.peak <= f.soil * (1 + 1e-6) && design.share >= 2.0 / 3 - 1e-6 && design.tau <= design.tauLimit &&
            design.steel[0].bars && design.steel[1].bars)
            return f;
    }
    return fail("Nenhuma sapata isolada de até 8 m atende: reveja a tensão admissível, a profundidade ou o apoio.");
}
}
