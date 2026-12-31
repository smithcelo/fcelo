#include "core/actions/ShedWind.h"

#include "core/materials/Material.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <set>
#include <tuple>

namespace viga::actions {
namespace {
using model::Action;
using model::ElementId;
using model::Load;
using model::LoadDirection;
using model::NodeId;
using model::Point3;
using model::StructuralModel;

constexpr double kNear = 0.03;  // m: folga para dizer que um nó está no plano do telhado ou da parede

// Telhado com duas águas, simétrico: h/b até 1/2, até 3/2 e até 6. Vento perpendicular à cumeeira
// (barlavento, sotavento), paralelo (primeiro e segundo trechos) e o pior cpe médio da linha.
struct Row {
    double degrees, windward, leeward, part1, part2, peak;
};
const std::vector<Row> kRoof[3] = {
    {{0, -0.8, -0.4, -0.8, -0.4, -2.0}, {5, -0.9, -0.4, -0.8, -0.4, -1.4}, {10, -1.2, -0.4, -0.8, -0.6, -1.4}, {15, -1.0, -0.4, -0.8, -0.6, -1.4},
     {20, -0.4, -0.4, -0.7, -0.6, -1.2}, {30, 0.0, -0.4, -0.7, -0.6, -1.1}, {45, 0.3, -0.5, -0.7, -0.6, -1.1}, {60, 0.7, -0.6, -0.7, -0.6, -1.1}},
    {{0, -0.8, -0.6, -1.0, -0.6, -2.0}, {5, -0.9, -0.6, -0.9, -0.6, -2.0}, {10, -1.1, -0.6, -0.8, -0.6, -2.0}, {15, -1.0, -0.6, -0.8, -0.6, -1.8},
     {20, -0.7, -0.5, -0.8, -0.6, -1.5}, {30, -0.2, -0.5, -0.8, -0.8, -1.0}, {45, 0.2, -0.5, -0.8, -0.8, -1.0}, {60, 0.6, -0.5, -0.8, -0.8, -1.0}},
    {{0, -0.8, -0.6, -0.9, -0.7, -2.0}, {5, -0.8, -0.6, -0.8, -0.8, -2.0}, {10, -0.8, -0.6, -0.8, -0.8, -2.0}, {15, -0.8, -0.6, -0.8, -0.8, -1.8},
     {20, -0.8, -0.6, -0.8, -0.8, -1.5}, {30, -1.0, -0.5, -0.8, -0.7, -1.5}, {40, -0.2, -0.5, -0.8, -0.7, -1.0}, {50, 0.2, -0.5, -0.8, -0.7, -1.0}, {60, 0.5, -0.5, -0.8, -0.7, -1.0}}};
int bandOf(double ratio) { return ratio <= 0.5 + 1e-9 ? 0 : ratio <= 1.5 + 1e-9 ? 1 : 2; }

double mix(double a, double b, double t) { return a + (b - a) * t; }
// Primeiro trecho de quem é paralelo ao vento que entra pela face menor: b/3 ou a/4, o maior, até 2h.
double firstPart(double a, double b, double h) { return std::min(std::max(b / 3, a / 4), 2 * h); }

struct Bars {
    // Barra de pé numa parede: posição ao longo dela e cotas.
    struct Post {
        ElementId id;
        double at, low, high;
        bool upward;  // o nó inicial é o de baixo
    };
    // Barra deitada (terça, longarina, viga) ou inclinada no telhado.
    struct Beam {
        ElementId id;
        double from, to;  // no eixo dela: u para as terças e longarinas, s para as vigas do telhado
        double at;        // a outra coordenada
        bool forward;     // o nó inicial é o de from
        double length;
    };
};

struct Zone {
    double from, to, ce;
};

double along(const Point3& p, bool x) { return x ? p.x : p.y; }

// Divide a largura entre posições vizinhas: de quem está em at[i] até o meio do caminho.
std::array<double, 2> share(const std::vector<double>& at, double here, double low, double high) {
    double a = low, b = high;
    for (double other : at) {
        if (other < here - 1e-6) a = std::max(a, (other + here) / 2);
        if (other > here + 1e-6) b = std::min(b, (other + here) / 2);
    }
    return {a, b};
}

double integral(const std::vector<Zone>& zones, double a, double b) {
    double out = 0;
    for (const auto& z : zones) out += z.ce * std::max(0.0, std::min(b, z.to) - std::max(a, z.from));
    return out;
}

// Junta trechos com a mesma carga, para o desenho e a lista ficarem legíveis.
class Collector {
public:
    explicit Collector(ShedWind& to) : to_(to) {}
    void spread(int surface, Action action, ElementId bar, double a, double b, double length, bool forward, LoadDirection direction, double value) {
        if (b - a < 1e-6 || std::abs(value) < 0.05) return;
        if (!forward) std::tie(a, b) = std::pair{length - b, length - a};
        auto& list = lines_[{static_cast<int>(action), surface, static_cast<int>(direction), std::lround(value * 10)}];
        if (list.empty()) {
            Load load;
            load.type = model::LoadType::Distributed, load.value = value, load.direction = direction;
            load.action = action, load.origin = model::LoadOrigin::Wind;
            list.push_back(load);
        }
        list.front().segments.push_back({bar, std::max(a, 0.0), std::min(b, length)});
    }
    void push(Action action, NodeId node, LoadDirection direction, double value, bool balance = false) { points_[{static_cast<int>(action), node, static_cast<int>(direction), balance}] += value; }
    void finish() {
        for (auto& [key, list] : lines_) to_.loads.push_back(list.front());
        for (const auto& [key, value] : points_) {
            if (std::abs(value) < 1) continue;
            Load load;
            load.type = model::LoadType::PointForce, load.value = value, load.node = std::get<1>(key);
            load.action = static_cast<Action>(std::get<0>(key)), load.direction = static_cast<LoadDirection>(std::get<2>(key)), load.origin = std::get<3>(key) ? model::LoadOrigin::WindBalance : model::LoadOrigin::Wind;
            to_.loads.push_back(load);
        }
    }

private:
    ShedWind& to_;
    std::map<std::tuple<int, int, int, long>, std::vector<Load>> lines_;
    std::map<std::tuple<int, NodeId, int, bool>, double> points_;
};
}

double ShedShape::degrees() const { return std::atan(slope()) * 180 / std::numbers::pi; }

ShedShape shedOf(const StructuralModel& m) {
    ShedShape best;
    best.reason = "Desenhe a estrutura antes de calcular o vento.";
    if (m.elements().empty()) return best;
    std::set<NodeId> used;
    for (const auto& [id, e] : m.elements()) used.insert({e.start, e.end});
    double ground = 1e30, ceiling = -1e30;
    double low[2] = {1e30, 1e30}, high[2] = {-1e30, -1e30}, wallLow[2] = {1e30, 1e30}, wallHigh[2] = {-1e30, -1e30};
    for (NodeId id : used) {
        const auto p = m.point3d(id);
        ground = std::min(ground, p.z), ceiling = std::max(ceiling, p.z);
        for (int k = 0; k < 2; ++k) low[k] = std::min(low[k], along(p, k == 0)), high[k] = std::max(high[k], along(p, k == 0));
    }
    bool posts = false;
    for (const auto& [id, e] : m.elements()) {
        if (!m.vertical(id)) continue;
        const auto p = m.point3d(e.start);
        posts = true;
        for (int k = 0; k < 2; ++k) wallLow[k] = std::min(wallLow[k], along(p, k == 0)), wallHigh[k] = std::max(wallHigh[k], along(p, k == 0));
    }
    if (!posts || ceiling - ground < 0.5) return best.reason = "Não achei pilares: o galpão precisa de pilares e telhado.", best;
    if (!m.slabs().empty()) return best.reason = "Há lajes no projeto: use o vento de prédio, com as forças nos pisos.", best;

    const bool plane = high[1] - low[1] < kNear;
    best.reason = "O telhado não é plano nem de duas águas iguais, com os beirais na mesma cota.";
    for (const bool ridgeAlongX : {false, true}) {
        const int c = ridgeAlongX ? 1 : 0, u = 1 - c;
        if (plane && ridgeAlongX) continue;
        if (!plane && (wallHigh[u] - wallLow[u] < 0.5 || wallHigh[c] - wallLow[c] < 0.5)) continue;
        if (wallHigh[c] - wallLow[c] < 0.5) continue;
        const double mid = (low[c] + high[c]) / 2;
        double edge[2] = {-1e30, -1e30}, top = -1e30;
        for (NodeId id : used) {
            const auto p = m.point3d(id);
            const double at = along(p, ridgeAlongX ? false : true);
            if (at < low[c] + kNear) edge[0] = std::max(edge[0], p.z);
            if (at > high[c] - kNear) edge[1] = std::max(edge[1], p.z);
            if (std::abs(at - mid) < kNear) top = std::max(top, p.z);
        }
        if (std::abs(edge[0] - edge[1]) > kNear || top < ceiling - kNear || std::abs(mid - (wallLow[c] + wallHigh[c]) / 2) > kNear) {
            // Sem nó no meio, só o telhado plano serve.
            if (!(top < -1e29 && std::abs(edge[0] - edge[1]) <= kNear && ceiling - edge[0] < kNear)) continue;
            top = edge[0];
        }
        const double slope = (top - edge[0]) / ((high[c] - low[c]) / 2);
        const bool under = std::all_of(used.begin(), used.end(), [&](NodeId id) {
            const auto p = m.point3d(id);
            return p.z <= top - slope * std::abs(along(p, !ridgeAlongX) - mid) + kNear;
        });
        if (!under) continue;
        ShedShape s;
        s.ridgeAlongX = ridgeAlongX, s.plane = plane, s.ground = ground, s.ridge = top;
        s.u0 = wallLow[u], s.u1 = wallHigh[u], s.c0 = wallLow[c], s.c1 = wallHigh[c];
        s.roofU0 = low[u], s.roofU1 = high[u], s.roofC0 = low[c], s.roofC1 = high[c];
        s.eaves = top - slope * (s.c1 - s.c0) / 2;
        // Telhado plano serve nas duas direções: a cumeeira fica no lado maior. O de duas águas, visto de lado, parece plano:
        // com inclinação numa das direções, vale ela.
        if (best && (best.slope() >= 1e-3 ? true : slope < 1e-3 && !(s.length() > best.length()))) continue;
        best = s;
    }
    return best;
}

std::set<ElementId> purlinsOf(const StructuralModel& m) {
    std::set<ElementId> out;
    const bool steel = std::any_of(m.materials().begin(), m.materials().end(), [](const auto& item) { return model::looksSteel(item.second); });
    if (!steel) return out;
    const auto g = shedOf(m);
    if (!g || g.plane) return out;
    const double mid = (g.roofC0 + g.roofC1) / 2;
    for (const auto& [id, e] : m.elements()) {
        const auto material = m.materials().find(e.material);
        if (material == m.materials().end() || !model::looksSteel(material->second) || !m.level(id)) continue;
        const auto p = m.point3d(e.start), q = m.point3d(e.end);
        const double c = along(p, !g.ridgeAlongX);
        if (std::abs(c - along(q, !g.ridgeAlongX)) > kNear || std::abs(p.z - (g.ridge - g.slope() * std::abs(c - mid))) > kNear) continue;
        // A viga de beiral, na linha dos pilares, não é terça.
        if (std::abs(c - g.c0) > kNear && std::abs(c - g.c1) > kNear) out.insert(id);
    }
    return out;
}

bool looksShed(const StructuralModel& m) {
    const auto s = shedOf(m);
    return s && s.degrees() > 0.5;
}

WallCoefficients wallCoefficients(double across, double alongWind, double h) {
    WallCoefficients out;
    const double a = std::max(across, alongWind), b = std::min(across, alongWind);
    if (!(b > 0) || !(h > 0)) return out;
    const int band = bandOf(h / b);
    const double t = std::clamp((a / b - 1.5) / 0.5, 0.0, 1.0);
    const auto of = [&](const double (&table)[3][2]) { return mix(table[band][0], table[band][1], t); };
    out.front = band == 2 ? 0.8 : 0.7;
    constexpr double mean[3][2] = {{-0.9, -1.0}, {-1.1, -1.1}, {-1.2, -1.2}};
    out.peak = of(mean), out.strip = std::min(0.2 * b, h);
    if (across > alongWind + 1e-9) {  // entra pela face maior
        constexpr double back[3][2] = {{-0.4, -0.5}, {-0.5, -0.6}, {-0.6, -0.6}}, near[3][2] = {{-0.8, -0.9}, {-0.9, -0.9}, {-1.0, -1.0}},
                         rest[3][2] = {{-0.4, -0.5}, {-0.5, -0.5}, {-0.6, -0.6}};
        out.back = of(back), out.side1 = of(near), out.side2 = out.side3 = of(rest);
        out.length1 = std::min({2 * h, b / 2, alongWind}), out.length2 = alongWind - out.length1;
        return out;
    }
    constexpr double back[3][2] = {{-0.4, -0.3}, {-0.5, -0.3}, {-0.6, -0.3}}, first[3][2] = {{-0.8, -0.8}, {-0.9, -0.9}, {-1.0, -1.0}},
                     second[3][2] = {{-0.5, -0.4}, {-0.5, -0.4}, {-0.6, -0.5}};
    out.back = of(back), out.side1 = of(first), out.side2 = of(second);
    // A terceira parte vai do valor da segunda, na planta quadrada, a −0,2, na de 2 para 1 em diante.
    out.side3 = mix(out.side2, -0.2, std::clamp(a / b - 1, 0.0, 1.0));
    out.length1 = std::min(firstPart(a, b, h), alongWind), out.length2 = std::max(alongWind / 2 - out.length1, 0.0);
    return out;
}

RoofCoefficients roofCoefficients(double span, double length, double h, double degrees) {
    RoofCoefficients out;
    const double b = std::min(span, length);
    if (!(b > 0) || !(h > 0)) return out;
    const auto& rows = kRoof[bandOf(h / b)];
    const double at = std::clamp(degrees, 0.0, 60.0);
    std::size_t i = 1;
    while (i + 1 < rows.size() && rows[i].degrees < at) ++i;
    const Row &p = rows[i - 1], &q = rows[i];
    const double t = std::clamp((at - p.degrees) / (q.degrees - p.degrees), 0.0, 1.0);
    out.windward = mix(p.windward, q.windward, t), out.leeward = mix(p.leeward, q.leeward, t);
    out.part1 = mix(p.part1, q.part1, t), out.part2 = mix(p.part2, q.part2, t);
    out.part3 = mix(out.part2, -0.2, std::clamp(length / span - 1, 0.0, 1.0));
    out.length1 = std::min(firstPart(std::max(span, length), b, h), length), out.length2 = std::max(length / 2 - out.length1, 0.0);
    out.peak = mix(p.peak, q.peak, t), out.strip = std::min(0.15 * b, h);
    return out;
}

std::vector<double> internalCoefficients(const ShedSettings& s, const ShedShape& shape, std::size_t direction) {
    using Openings = ShedSettings::Openings;
    const bool alongX = direction < 2;
    switch (s.openings) {
    case Openings::AllFaces: return {0, -0.3};
    case Openings::TwoFacesX: return {alongX ? 0.2 : -0.3};
    case Openings::TwoFacesY: return {alongX ? -0.3 : 0.2};
    case Openings::Sealed: return {0, -0.2};
    case Openings::Given: return s.given[0] == s.given[1] ? std::vector<double>{s.given[0]} : std::vector<double>{std::max(s.given[0], s.given[1]), std::min(s.given[0], s.given[1])};
    case Openings::Dominant: break;
    }
    // O vento +X entra pela face −X: a numeração das faces (−X, +X, −Y, +Y) já é a dos sentidos.
    const int windward = static_cast<int>(direction);
    double value = 0;
    if (s.face == windward) {
        constexpr double at[] = {1, 1.5, 2, 3, 6}, ce[] = {0.1, 0.3, 0.5, 0.6, 0.8};
        value = ce[0];
        for (int i = 1; i < 5; ++i)
            if (s.ratio > at[i - 1]) value = mix(ce[i - 1], ce[i], std::min((s.ratio - at[i - 1]) / (at[i] - at[i - 1]), 1.0));
    } else {
        const bool alongRidge = alongX == shape.ridgeAlongX;
        const auto walls = wallCoefficients(alongRidge ? shape.span() : shape.length(), alongRidge ? shape.length() : shape.span(), shape.height());
        value = s.face == (windward ^ 1) ? walls.back : walls.side1;
    }
    // A porta também pode estar fechada: entra o valor oposto das quatro faces permeáveis.
    return value > -1e-9 ? std::vector<double>{value, -0.3} : std::vector<double>{0, value};
}

ShedWind computeShedWind(const StructuralModel& m, const WindSettings& s) {
    ShedWind out;
    if (!(s.v0 >= 20 && s.v0 <= 60)) out.errors.push_back("V0 deve estar entre 20 e 60 m/s (mapa da NBR 6123: 30 a 50).");
    if (!(s.s1 >= 0.5 && s.s1 <= 3)) out.errors.push_back("S1 deve estar entre 0,5 e 3.");
    if (!(s.s3 >= 0.8 && s.s3 <= 1.2)) out.errors.push_back("S3 deve estar entre 0,8 e 1,2.");
    if (s.category < 1 || s.category > 5) out.errors.push_back("Categoria de terreno inválida.");
    if (s.shed.openings == ShedSettings::Openings::Dominant && !(s.shed.ratio >= 0.25)) out.errors.push_back("A relação da abertura dominante deve ser de 0,25 ou mais.");
    for (double v : s.shed.given)
        if (s.shed.openings == ShedSettings::Openings::Given && !(std::abs(v) <= 1)) out.errors.push_back("A pressão interna deve estar entre −1 e 1.");
    out.shape = shedOf(m);
    if (!out.shape) out.errors.push_back(out.shape.reason);
    if (!out.errors.empty()) return out;
    if (!(s.shed.below >= 0 && s.shed.below <= 60)) return out.errors.push_back("A altura do chão até o apoio deve estar entre 0 e 60 m."), out;
    const double bottom = out.shape.ground;  // onde o modelo começa
    out.shape.ground -= s.shed.below;
    const auto& g = out.shape;
    const double h = g.height();
    // Um pórtico só: o comprimento do galpão é informado.
    const double length = g.plane ? std::max(s.facade, s.influence) : g.length();
    if (g.plane && !(s.influence > 0)) return out.errors.push_back("Informe a faixa de fachada que descarrega no pórtico."), out;
    const double small = std::min(g.span(), length), large = std::max(g.span(), length);
    if (h < 0.5) out.errors.push_back("O telhado encosta no chão: não há parede para o vento.");
    else if (h / small > 6 + 1e-9) out.errors.push_back("O galpão é alto demais para as tabelas da norma (altura até 6 vezes o menor lado).");
    if (g.degrees() > 60 + 1e-9) out.errors.push_back("As tabelas da norma vão até 60° de inclinação.");
    if (!out.errors.empty()) return out;

    // ---- quem recebe a carga
    const bool cx = !g.ridgeAlongX;  // a direção perpendicular à cumeeira é X
    const double tangent = g.slope(), hypot = std::hypot(1.0, tangent), sine = tangent / hypot, cosine = 1 / hypot;
    const double mid = (g.roofC0 + g.roofC1) / 2, rise = hypot * (g.roofC1 - g.roofC0) / 2;  // rise: comprimento da água
    const auto roofAt = [&](double c) { return g.ridge - tangent * std::abs(c - mid); };
    struct Roof {
        std::vector<Bars::Beam> purlins, rafters;  // s sobe da borda para a cumeeira
        bool byPurlins = false;
    } roofs[2];
    struct Wall {
        std::vector<Bars::Post> posts;
        std::vector<Bars::Beam> girts;  // at: cota
        bool byGirts = false;
    } walls[4];  // c0, c1, u0, u1
    for (const auto& [id, e] : m.elements()) {
        const auto p = m.point3d(e.start), q = m.point3d(e.end);
        const double pc = along(p, cx), qc = along(q, cx), pu = along(p, !cx), qu = along(q, !cx), size = m.length(id);
        if (m.vertical(id)) {
            const Bars::Post post{id, 0, std::min(p.z, q.z), std::max(p.z, q.z), p.z < q.z};
            const double limits[4] = {g.c0, g.c1, g.u0, g.u1};
            for (int w = 0; w < (g.plane ? 2 : 4); ++w)
                if (std::abs((w < 2 ? pc : pu) - limits[w]) < kNear) {
                    walls[w].posts.push_back(post);
                    walls[w].posts.back().at = w < 2 ? pu : pc;
                }
            continue;
        }
        const bool onRoof = std::abs(p.z - roofAt(pc)) < kNear && std::abs(q.z - roofAt(qc)) < kNear;
        const bool level = m.level(id);
        if (onRoof && std::abs(pc - qc) < kNear && !g.plane) {
            for (int k = 0; k < 2; ++k)
                if (k ? pc > mid - kNear : pc < mid + kNear)
                    roofs[k].purlins.push_back({id, std::min(pu, qu), std::max(pu, qu), std::max(rise - std::abs(pc - mid) * hypot, 0.0), pu < qu, size});
        } else if (onRoof && std::abs(pu - qu) < kNear) {
            for (int k = 0; k < 2; ++k)
                if (k ? std::min(pc, qc) > mid - kNear : std::max(pc, qc) < mid + kNear) {
                    const double sp = rise - std::abs(pc - mid) * hypot, sq = rise - std::abs(qc - mid) * hypot;
                    roofs[k].rafters.push_back({id, std::min(sp, sq), std::max(sp, sq), pu, sp < sq, size});
                }
        }
        if (level && !g.plane) {
            if (p.z < bottom + kNear) continue;
            for (int w = 0; w < 2; ++w)
                if (const double at = w ? g.c1 : g.c0; std::abs(pc - at) < kNear && std::abs(qc - at) < kNear)
                    walls[w].girts.push_back({id, std::min(pu, qu), std::max(pu, qu), p.z, pu < qu, size});
        }
    }
    // Terças: valem se cobrem a água inteira; se não, as vigas do telhado.
    const auto tributary = [](const std::vector<Bars::Beam>& all, const Bars::Beam& one, double low, double high) {
        std::vector<double> at;
        const double middle = (one.from + one.to) / 2;
        for (const auto& other : all)
            if (other.from < middle + 1e-6 && other.to > middle - 1e-6) at.push_back(other.at);  // o corte da vizinha pode cair bem no meio desta
        return share(at, one.at, low, high);
    };
    const auto covered = [&](const std::vector<Bars::Beam>& all, double low, double high) {
        double area = 0;
        for (const auto& b : all) {
            const auto [a, c] = tributary(all, b, low, high);
            area += (c - a) * (b.to - b.from);
        }
        return area;
    };
    const double roofLow = g.plane ? -s.influence / 2 : g.roofU0, roofHigh = g.plane ? s.influence / 2 : g.roofU1;
    if (g.plane)
        for (auto& r : roofs)
            for (auto& b : r.rafters) b.at = 0;
    for (auto& r : roofs) {
        const double area = rise * (roofHigh - roofLow);
        // Terça só vale como terça se há mais de uma linha na água.
        const bool several = std::any_of(r.purlins.begin(), r.purlins.end(), [&](const auto& b) { return std::abs(b.at - r.purlins.front().at) > kNear; });
        if (!g.plane && several && std::abs(covered(r.purlins, 0, rise) - area) < 0.02 * area) r.byPurlins = true;
        else if (std::abs(covered(r.rafters, roofLow, roofHigh) - area) > 0.02 * area)
            return out.errors.push_back("Não achei terças nem vigas que cubram o telhado inteiro: confira se elas estão no plano do telhado, de ponta a ponta."), out;
    }
    out.roofBars = roofs[0].byPurlins && roofs[1].byPurlins ? "terças" : roofs[0].byPurlins || roofs[1].byPurlins ? "terças e vigas do telhado" : "vigas do telhado";
    bool girts = false;
    for (int w = 0; w < (g.plane ? 2 : 4); ++w) {
        auto& wall = walls[w];
        if (wall.posts.empty()) return out.errors.push_back("Falta pilar numa das quatro paredes do galpão."), out;
        if (w > 1) continue;
        // Longarinas: pelo menos uma abaixo do beiral, cobrindo a parede toda, menos o trecho junto ao chão.
        const bool any = std::any_of(wall.girts.begin(), wall.girts.end(), [&](const auto& b) { return b.at < g.eaves - 0.3; });
        if (!any) continue;
        double area = covered(wall.girts, g.ground, g.eaves);
        wall.byGirts = std::abs(area - h * g.length()) < 0.02 * h * g.length(), girts = girts || wall.byGirts;
    }
    out.wallBars = girts ? "longarinas e pilares" : "pilares";

    // ---- as cargas de cada sentido
    Collector loads(out);
    const LoadDirection crossDirection = cx ? LoadDirection::X : LoadDirection::Depth, alongDirection = cx ? LoadDirection::Depth : LoadDirection::X;
    bool peaked = false;
    for (std::size_t d = 0; d < 4; ++d) {
        const bool alongX = d < 2, positive = d % 2 == 0;
        ShedCase c;
        c.direction = d, c.alongRidge = alongX == g.ridgeAlongX;
        // Num pórtico só, o vento paralelo à cumeeira tem um caso: os dois sentidos dariam o mesmo.
        if (!s.directions[d] || (g.plane && d == 3)) continue;
        const double across = c.alongRidge ? g.span() : length, deep = c.alongRidge ? length : g.span();
        const double largest = std::max(across, g.ridge - g.ground);
        c.buildingClass = largest <= 20 + 1e-9 ? 'A' : largest <= 50 + 1e-9 ? 'B' : 'C';
        const auto pressure = [&](double s2) { return 0.613 * std::pow(s.v0 * s.s1 * s2 * s.s3, 2); };
        c.s2Wall = s2Factor(s.category, c.buildingClass, h), c.s2Roof = s2Factor(s.category, c.buildingClass, g.ridge - g.ground);
        c.wallPressure = pressure(c.s2Wall), c.roofPressure = pressure(c.s2Roof);
        c.localPressure = pressure(s2Factor(s.category, 'A', g.ridge - g.ground));
        c.walls = wallCoefficients(across, deep, h);
        c.roof = roofCoefficients(g.span(), length, h, g.degrees());
        c.internal = internalCoefficients(s.shed, g, d);
        c.total.assign(c.internal.size(), {});
        // Trechos ao longo do vento, medidos da face que o recebe, na coordenada do prédio.
        const auto zones = [&](double low, double high, double wallLow, double wallHigh, double l1, double l2, double z1, double z2, double z3) {
            std::vector<Zone> list;
            const double start = positive ? wallLow : wallHigh, sign = positive ? 1 : -1;
            const double cut1 = start + sign * l1, cut2 = start + sign * (l1 + l2);
            if (positive) list = {{low, cut1, z1}, {cut1, cut2, z2}, {cut2, high, z3}};
            else list = {{cut1, high, z1}, {cut2, cut1, z2}, {low, cut2, z3}};
            return list;
        };
        const auto actionOf = [&](std::size_t variant) { return static_cast<Action>(static_cast<std::size_t>(Action::WindXPlus) + d + 4 * variant); };
        // As faixas de pico entram uma vez só: o total na terça não depende do sentido.
        const bool peaks = s.shed.peaks && !peaked && !g.plane;
        peaked = true;

        // Força por área para fora da parede ou da água: −(ce·q − ci·q).
        for (std::size_t v = 0; v < c.internal.size(); ++v) {
            const double ci = c.internal[v];
            const Action action = actionOf(v);
            auto& total = c.total[v];
            const auto add = [&](LoadDirection direction, double force) { total[direction == LoadDirection::X ? 0 : direction == LoadDirection::Depth ? 1 : 2] += force; };
            // Paredes.
            for (int w = 0; w < (g.plane ? 2 : 4); ++w) {
                const auto& wall = walls[w];
                const bool sideWall = w < 2;  // parede da linha dos beirais
                const double outward = w % 2 ? 1 : -1;
                const double low = g.plane ? -s.influence / 2 : sideWall ? g.u0 : g.c0, high = g.plane ? s.influence / 2 : sideWall ? g.u1 : g.c1;
                const LoadDirection push = sideWall ? crossDirection : alongDirection;
                const bool facing = sideWall ? !c.alongRidge : c.alongRidge;  // perpendicular ao vento
                std::vector<Zone> ce;
                if (facing) ce = {{low, high, (w % 2 == 0) == positive ? c.walls.front : c.walls.back}};
                else if (g.plane) ce = {{low, high, c.walls.side1}};
                else ce = zones(low, high, low, high, c.walls.length1, c.walls.length2, c.walls.side1, c.walls.side2, c.walls.side3);
                // Uma linha de pilares por posição, desde a cota em que ela começa: o montante de uma tesoura só recebe a
                // parede ao lado dele, e o que fica abaixo é dos pilares que descem até o chão.
                std::map<long, std::pair<double, double>> lines;  // posição e cota de baixo
                for (const auto& p : wall.posts) {
                    const auto [line, fresh] = lines.try_emplace(std::lround(p.at / kNear), p.at, p.low);
                    if (!fresh) line->second.second = std::min(line->second.second, p.low);
                }
                const auto standing = [&](double z) {
                    std::vector<double> at;
                    for (const auto& [key, line] : lines)
                        if (line.second < z + kNear) at.push_back(line.first);
                    return at;
                };
                const double q = c.wallPressure;
                std::map<long, double> tops;  // o topo de cada linha de pilares
                for (const auto& p : wall.posts) tops[std::lround(p.at * 100)] = std::max(tops[std::lround(p.at * 100)], p.high);
                for (const auto& p : wall.posts) {
                    // Força para fora, por metro de altura. Com longarinas, a parede inteira descarrega nelas.
                    std::vector<double> cuts{p.low, p.high};
                    if (!wall.byGirts && !g.plane)
                        for (const auto& [key, line] : lines)
                            if (line.second > p.low + kNear && line.second < p.high - kNear) cuts.push_back(line.second);
                    std::sort(cuts.begin(), cuts.end());
                    std::array<double, 2> strip{low, high};
                    for (std::size_t i = 1; i < cuts.size(); ++i) {
                        if (cuts[i] - cuts[i - 1] < 1e-6) continue;
                        strip = g.plane ? std::array{low, high} : share(standing((cuts[i - 1] + cuts[i]) / 2), p.at, low, high);
                        if (wall.byGirts) continue;
                        const double line = -(integral(ce, strip[0], strip[1]) - ci * (strip[1] - strip[0])) * q * outward;
                        loads.spread(w, action, p.id, cuts[i - 1] - p.low, cuts[i] - p.low, p.high - p.low, p.upward, push, line);
                        add(push, line * (cuts[i] - cuts[i - 1]));
                    }
                    const auto [a, b] = strip;  // no topo
                    // O que sobra acima do pilar (o triângulo do oitão) vai para o topo dele.
                    if ((sideWall && wall.byGirts) || p.high < tops.at(std::lround(p.at * 100)) - 1e-6) continue;
                    const int steps = 40;
                    double force = 0;
                    for (int i = 0; i < steps; ++i) {
                        const double x = a + (b - a) * (i + 0.5) / steps, strip = (b - a) / steps;
                        force += -(integral(ce, x - strip / 2, x + strip / 2) - ci * strip) * q * outward * std::max((sideWall ? g.eaves : roofAt(x)) - p.high, 0.0);
                    }
                    const auto& e = m.elements().at(p.id);
                    loads.push(action, p.upward ? e.end : e.start, push, force);
                    add(push, force);
                }
                if (!wall.byGirts) continue;
                for (const auto& b : wall.girts) {
                    const auto [z0, z1] = tributary(wall.girts, b, g.ground, g.eaves);
                    std::vector<double> cuts{b.from, b.to};
                    for (const auto& z : ce)
                        for (double x : {z.from, z.to})
                            if (x > b.from + 1e-6 && x < b.to - 1e-6) cuts.push_back(x);
                    std::sort(cuts.begin(), cuts.end());
                    for (std::size_t i = 1; i < cuts.size(); ++i) {
                        const double x0 = cuts[i - 1], x1 = cuts[i];
                        if (x1 - x0 < 1e-6) continue;
                        const double line = -(integral(ce, x0, x1) / (x1 - x0) - ci) * q * outward * (z1 - z0);
                        loads.spread(w, action, b.id, x0 - b.from, x1 - b.from, b.length, b.forward, push, line);
                        add(push, line * (x1 - x0));
                    }
                }
            }
            // Telhado. A água 0 é a do lado c0; a normal para fora aponta para esse lado e para cima.
            for (int k = 0; k < 2; ++k) {
                const auto& roof = roofs[k];
                const double lean = (k ? 1 : -1) * sine;
                std::vector<Zone> ce;
                if (!c.alongRidge) ce = {{roofLow, roofHigh, (k == 0) == positive ? c.roof.windward : c.roof.leeward}};
                else if (g.plane) ce = {{roofLow, roofHigh, std::min(c.roof.part1, c.roof.part2)}};
                else ce = zones(roofLow, roofHigh, g.u0, g.u1, c.roof.length1, c.roof.length2, c.roof.part1, c.roof.part2, c.roof.part3);
                const double q = c.roofPressure;
                const auto put = [&](const Bars::Beam& b, double a0, double a1, double outwards) {  // N/m para fora
                    loads.spread(4 + k, action, b.id, a0 - b.from, a1 - b.from, b.length, b.forward, crossDirection, outwards * lean);
                    loads.spread(4 + k, action, b.id, a0 - b.from, a1 - b.from, b.length, b.forward, LoadDirection::Y, outwards * cosine);
                };
                if (!roof.byPurlins) {
                    for (const auto& b : roof.rafters) {
                        const auto [a, e] = g.plane ? std::array{roofLow, roofHigh} : tributary(roof.rafters, b, roofLow, roofHigh);
                        const double line = -(integral(ce, a, e) - ci * (e - a)) * q;
                        put(b, b.from, b.to, line);
                        add(crossDirection, line * lean * b.length), add(LoadDirection::Y, line * cosine * b.length);
                    }
                    continue;
                }
                for (const auto& b : roof.purlins) {
                    const auto [s0, s1] = tributary(roof.purlins, b, 0, rise);
                    std::vector<double> cuts{b.from, b.to};
                    const auto cut = [&](double x) {
                        if (x > b.from + 1e-6 && x < b.to - 1e-6) cuts.push_back(x);
                    };
                    for (const auto& z : ce) cut(z.from), cut(z.to);
                    const double edge = c.roof.strip;
                    if (peaks && v == 0) cut(roofLow + edge), cut(roofHigh - edge);
                    std::sort(cuts.begin(), cuts.end());
                    const auto& e = m.elements().at(b.id);
                    for (std::size_t i = 1; i < cuts.size(); ++i) {
                        const double x0 = cuts[i - 1], x1 = cuts[i], size = x1 - x0;
                        if (size < 1e-6) continue;
                        const double here = integral(ce, x0, x1) / size, line = -(here - ci) * q * (s1 - s0);
                        add(crossDirection, line * lean * size), add(LoadDirection::Y, line * cosine * size);
                        if (!peaks || v) {
                            put(b, x0, x1, line);
                            continue;
                        }
                        // Faixas junto aos oitões, aos beirais e à cumeeira: a terça leva o pico, e a viga em que ela
                        // apoia não (a diferença volta nos nós, com o sinal trocado).
                        const double centre = (x0 + x1) / 2;
                        const bool gable = centre < roofLow + edge || centre > roofHigh - edge;
                        const double part = gable ? s1 - s0 : std::min(s1 - s0, std::max(0.0, edge - s0) + std::max(0.0, s1 - (rise - edge)));
                        const double extra = std::max(-c.roof.peak * c.localPressure + here * q, 0.0) * part;
                        put(b, x0, x1, line + extra);
                        if (extra < 0.5) continue;
                        const double far = extra * size * (centre - b.from) / b.length, near = extra * size - far;
                        for (const auto& [node, force] : {std::pair{b.forward ? e.start : e.end, near}, std::pair{b.forward ? e.end : e.start, far}})
                            loads.push(action, node, crossDirection, -force * lean, true), loads.push(action, node, LoadDirection::Y, -force * cosine, true);
                    }
                }
            }
        }
        out.cases.push_back(std::move(c));
    }
    loads.finish();
    if (length < g.span() - 1e-6) out.notes.push_back("A cumeeira está no lado menor da planta. A tabela do telhado supõe o contrário; foram usados os valores dela com o menor lado em h/b.");
    if (large / small > 4 + 1e-9) out.notes.push_back("O galpão tem mais de 4 vezes a largura em comprimento: a tabela das paredes vai até 4, e valem os valores dessa faixa.");
    if (g.roofC0 < g.c0 - 0.05 || g.roofU0 < g.u0 - 0.05) out.notes.push_back("Nos beirais entrou só o vento de cima; o de baixo, igual ao da parede, não.");
    if (s.shed.peaks && !g.plane)
        out.notes.push_back(roofs[0].byPurlins ? "Terças nas faixas de borda com o pior cpe médio da tabela; ele não passa para os pórticos." : "Sem terças no modelo, o cpe médio das bordas não foi usado: confira com ele as terças e as telhas.");
    if (g.plane) out.notes.push_back("Pórtico isolado: no vento paralelo à cumeeira entrou o trecho de maior sucção. A soma no comprimento do galpão não é feita.");
    out.notes.push_back("O texto da norma não foi consultado: as tabelas vieram de trabalhos que as reproduzem. Não entram: atrito do vento ao longo do galpão, lanternim, platibanda, marquise, galpões geminados e efeito de vizinhança.");
    return out;
}

int applyShedWind(StructuralModel& m, const ShedWind& wind) {
    std::vector<int> old;
    for (const auto& [id, load] : m.loads())
        if (model::madeByWind(load.origin)) old.push_back(id);
    m.remove({}, {}, old);
    if (!wind.errors.empty()) return 0;
    int next = m.loads().empty() ? 1 : m.loads().rbegin()->first + 1, created = 0;
    for (auto load : wind.loads) {
        load.id = next++;
        created += m.insertLoad(load);
    }
    return created;
}

bool shedWindIsCurrent(const StructuralModel& m, const WindSettings& settings) {
    auto fresh = m;
    applyShedWind(fresh, computeShedWind(m, settings));
    const auto listOf = [](const StructuralModel& from) {
        std::vector<Load> out;
        for (const auto& [id, load] : from.loads())
            if (model::madeByWind(load.origin)) out.push_back(load), out.back().id = 0;
        return out;
    };
    // Os valores gravados no arquivo voltam iguais; a folga é só para a conta refeita.
    const auto a = listOf(m), b = listOf(fresh);
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const Load& x, const Load& y) {
        return x.action == y.action && x.direction == y.direction && x.node == y.node && std::abs(x.value - y.value) <= 1e-6 * std::max(1.0, std::abs(x.value)) && x.segments.size() == y.segments.size() &&
               std::equal(x.segments.begin(), x.segments.end(), y.segments.begin(), [](const auto& p, const auto& q) { return p.element == q.element && std::abs(p.a - q.a) < 1e-6 && std::abs(p.b - q.b) < 1e-6; });
    });
}
}
