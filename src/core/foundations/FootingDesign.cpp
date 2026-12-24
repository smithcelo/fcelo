#include "core/foundations/FootingDesign.h"

#include "core/concrete/Formulas.h"
#include "core/materials/Material.h"
#include "core/solver/Spatial.h"
#include "core/units/Number.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>

namespace viga::foundations {
namespace {
using model::ElementId;
using model::Footing;
using model::NodeId;
using model::StructuralModel;

struct P2 {
    double x = 0, y = 0;
};
using Polygon = std::vector<P2>;

// Parte do polígono em que k0 + kx·x + ky·y >= 0.
Polygon clip(const Polygon& in, double k0, double kx, double ky) {
    Polygon out;
    for (std::size_t i = 0; i < in.size(); ++i) {
        const P2 &p = in[i], &q = in[(i + 1) % in.size()];
        const double u = k0 + kx * p.x + ky * p.y, v = k0 + kx * q.x + ky * q.y;
        if (u >= 0) out.push_back(p);
        if ((u >= 0) != (v >= 0)) {
            const double t = u / (u - v);
            out.push_back({p.x + t * (q.x - p.x), p.y + t * (q.y - p.y)});
        }
    }
    return out;
}

// Integral exata de funções até o 2º grau: pontos médios dos lados de cada triângulo.
double integrate(const Polygon& p, const std::function<double(double, double)>& f) {
    double sum = 0;
    for (std::size_t i = 2; i < p.size(); ++i) {
        const P2 &a = p[0], &b = p[i - 1], &c = p[i];
        const double area = std::abs((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y)) / 2;
        sum += area / 3 * (f((a.x + b.x) / 2, (a.y + b.y) / 2) + f((b.x + c.x) / 2, (b.y + c.y) / 2) +
                           f((c.x + a.x) / 2, (c.y + a.y) / 2));
    }
    return sum;
}

Polygon rectangle(double a, double b) { return {{-a / 2, -b / 2}, {a / 2, -b / 2}, {a / 2, b / 2}, {-a / 2, b / 2}}; }

std::string fixed(double v, int places) {
    const double k = std::pow(10.0, places);
    return units::formatDecimal(std::round(v * k) / k);
}
std::string cm(double v) { return fixed(v * 100, 1) + " cm"; }

constexpr double kStep = 0.05;
double upTo(double v, double step = kStep) { return std::ceil(v / step - 1e-6) * step; }

// Resultante na base: peso próprio e aterro centrados, e a força horizontal com
// o braço da altura da sapata.
struct Base {
    double n = 0, ex = 0, ey = 0, horizontal = 0;
};
Base atBase(const Case& c, double h, double weight) {
    const auto& r = c.reaction;
    Base out;
    out.n = r[2] + weight;
    out.horizontal = std::hypot(r[0], r[1]);
    if (out.n > 0) {
        out.ex = (r[4] - h * r[0]) / out.n;
        out.ey = (r[3] - h * r[1]) / out.n;
    }
    return out;
}

// Momento na seção à distância `from` do centro, do lado `sign` da direção x
// (along = 0) ou y (along = 1): solo para cima menos o peso, para baixo.
double momentAt(const Contact& c, double a, double b, int along, int sign, double from, double weight) {
    const auto& k = c.plane;
    Polygon zone = clip(rectangle(a, b), k[0], k[1], k[2]);
    zone = along ? clip(zone, -from, 0, sign) : clip(zone, -from, sign, 0);
    const double up = integrate(zone, [&](double x, double y) {
        return (k[0] + k[1] * x + k[2] * y) * (sign * (along ? y : x) - from);
    });
    const double side = along ? b : a, across = along ? a : b, arm = side / 2 - from;
    return up - weight / (a * b) * across * arm * arm / 2;
}

void chooseBars(Direction& s, double phi, double length, double across, double cover, double h) {
    double best = 1e300;
    for (double d : concrete::barDiameters()) {
        if (phi > 0 ? std::abs(d - phi) > 1e-6 : d < 0.0099 || d > 0.0251) continue;
        // De 10 a 20 cm entre barras; a bitola escolhida pelo usuário pode ir a 7 cm.
        const double room = across - 2 * cover - d;
        if (room <= 0) continue;
        const int least = static_cast<int>(std::ceil(room / 0.20 - 1e-9)) + 1;
        const int count = std::max({2, least, static_cast<int>(std::ceil(s.required / concrete::barArea(d) - 1e-9))});
        const double spacing = room / (count - 1);
        if (spacing < (phi > 0 ? 0.07 : 0.10) - 1e-9) continue;
        // Ganchos de 90° nas duas pontas, limitados à altura da sapata.
        const double hook = std::min(std::max(12 * d, 0.10), h - 2 * cover);
        const double bar = length - 2 * cover + 2 * hook;
        const double mass = count * bar * concrete::barMass(d);
        if (mass < best) {
            best = mass;
            s.bars = count, s.diameter = d, s.spacing = spacing, s.length = bar, s.mass = mass;
            s.provided = count * concrete::barArea(d);
        }
    }
}

struct Column {
    ElementId id = 0;
    double ap = 0, bp = 0;
    bool round = false;
};

std::string columnAt(const StructuralModel& m, NodeId node, Column& out) {
    if (!m.nodes().count(node)) return "O nó da sapata não existe mais.";
    if (!m.supports().count(node)) return "A sapata precisa de um apoio no nó.";
    if (!m.supports().at(node).uy) return "O apoio não trava a vertical.";
    for (ElementId id : m.elementsOf(node)) {
        if (!m.vertical(id)) continue;
        const auto& e = m.elements().at(id);
        if (m.point3d(e.start == node ? e.end : e.start).z < m.point3d(node).z) continue;
        out.id = id;
    }
    if (!out.id) return "Não há pilar vertical subindo deste apoio.";
    const auto& e = m.elements().at(out.id);
    const auto section = m.sections().find(e.section);
    if (section == m.sections().end()) return "Defina a seção do pilar.";
    const auto& s = section->second;
    if (s.shape == "circle" && !s.dimensions.empty()) {
        // O quadrado de mesma área, em qualquer giro do pilar.
        out.ap = out.bp = s.dimensions[0] * std::sqrt(std::numbers::pi) / 2, out.round = true;
        return {};
    }
    if ((s.shape != "rectangle" && s.shape != "square") || s.dimensions.empty())
        return "A sapata exige pilar de seção Retangular, Quadrada ou Circular, com as medidas (sob pilar em L ainda não "
               "é calculada).";
    const double b = s.dimensions[0], h = s.shape == "square" ? b : s.dimensions.at(1);
    const auto axis = solver::localAxes(m, out.id).y;  // direção da altura da seção
    if (std::abs(axis.x) > 1 - 1e-6) out.ap = h, out.bp = b;
    else if (std::abs(axis.y) > 1 - 1e-6) out.ap = b, out.bp = h;
    else return "O pilar está girado fora dos eixos X e Y: a sapata alinhada aos eixos não se aplica.";
    return {};
}
}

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

double FootingDesign::worst(double soilLimit) const {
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
        const bool taken = std::any_of(m.footings().begin(), m.footings().end(),
                                       [node = node](const auto& f) { return f.second.node == node; });
        if (!taken && checkNode(m, node).empty()) out.push_back(node);
    }
    return out;
}

std::vector<int> overlapping(const StructuralModel& m, const Footing& footing) {
    std::vector<int> out;
    if (!m.nodes().count(footing.node)) return out;
    const auto p = m.point3d(footing.node);
    for (const auto& [id, other] : m.footings()) {
        if (id == footing.id || other.node == footing.node || !m.nodes().count(other.node)) continue;
        const auto q = m.point3d(other.node);
        const bool levels = p.z - footing.h < q.z - 1e-9 && q.z - other.h < p.z - 1e-9;
        if (levels && std::abs(p.x - q.x) < (footing.a + other.a) / 2 - 1e-9 &&
            std::abs(p.y - q.y) < (footing.b + other.b) / 2 - 1e-9)
            out.push_back(id);
    }
    return out;
}

FootingDesign designFooting(const StructuralModel& m, const Footing& f, const Loads& loads) {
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
    out.volume = f.a * f.b * f.h;
    out.self = out.volume * unit;
    out.backfill = std::max(0.0, f.a * f.b - out.ap * out.bp) * (f.depth - f.h) * f.soilWeight;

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
    for (const Case& c : loads.soil) {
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
    if (out.sliding > 0 && out.sliding < 1.5 - 1e-6)
        out.failures.push_back("Segurança ao deslizamento de " + fixed(out.sliding, 2) +
                               ", menor que 1,5: ligue as sapatas por vigas baldrames, aprofunde a base ou reveja o atrito.");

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
    bool lifted = false;
    for (const Case& c : loads.ultimate) {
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
                const double md = momentAt(*pressed, f.a, f.b, k, sign, from, weight);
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
    if (loads.starter <= 0)
        out.notes.push_back("O pilar ainda não foi detalhado: a altura foi conferida para arranques de 12,5 mm.");
    if (inner < out.anchorage - 1e-6)
        out.failures.push_back("Altura insuficiente para ancorar os arranques de " + fixed(out.starter * 1000, 1) +
                               " mm: a altura útil precisa de " + cm(out.anchorage) + ".");

    for (int k = 0; k < 2; ++k) {
        auto& s = out.steel[static_cast<std::size_t>(k)];
        const double length = k ? f.b : f.a, across = k ? f.a : f.b;
        const double needed = s.md / (0.85 * s.d * concrete::fyd(p));
        s.minimum = 0.67 * concrete::minimumRatio(out.fck) * across * f.h;
        s.required = std::max(needed, s.minimum);
        chooseBars(s, f.phi, length, across, f.cover, f.h);
        if (!s.bars)
            out.failures.push_back(std::string("A armadura paralela a ") + (k ? "Y" : "X") +
                                   " não cabe com espaçamento de 10 a 20 cm: mude a bitola ou aumente a altura.");
        out.steelMass += s.mass;
    }
    std::string near;
    for (int id : overlapping(m, f)) near += (near.empty() ? "S" : ", S") + std::to_string(id);
    if (!near.empty())
        out.failures.push_back("Sobrepõe " + near + ": é caso de sapata associada, que o programa não calcula.");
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
    // Balanços iguais: o lado menor cresce de 5 em 5 cm.
    for (double overhang = 0; overhang < 4.0; overhang += kStep / 2) {
        f.a = std::max(0.60, upTo(column.ap + 2 * overhang));
        f.b = std::max(0.60, upTo(column.bp + 2 * overhang));
        if (std::max(f.a, f.b) > 8) break;
        const double h = std::max({0.30, upTo(anchored), upTo(std::max(f.a - column.ap, f.b - column.bp) / 3)});
        // A profundidade só cresce se a altura não couber nela.
        f.h = h, f.depth = std::max(depth, h);
        bool soil = true;
        double weight = f.a * f.b * f.h * (material->second.unitWeight > 0 ? material->second.unitWeight : 25e3) +
                        std::max(0.0, f.a * f.b - column.ap * column.bp) * (f.depth - f.h) * f.soilWeight;
        for (const Case& c : loads.soil) {
            const Base real = atBase(c, f.h, weight);
            const Base heavy = atBase(c, f.h, std::max(weight, 0.05 * std::max(c.reaction[2], 0.0)));
            const auto s = contact(f.a, f.b, real.n, real.ex, real.ey);
            const auto t = contact(f.a, f.b, heavy.n, heavy.ex, heavy.ey);
            soil = soil && s && t && s->share >= 2.0 / 3 && t->peak <= f.soil;
            if (!soil) break;
        }
        for (const Case& c : loads.ultimate) {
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
