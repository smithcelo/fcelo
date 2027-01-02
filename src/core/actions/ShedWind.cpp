#include "core/actions/ShedWind.h"

#include "core/joints/JointDesign.h"
#include "core/materials/Material.h"
#include "core/sections/Folded.h"
#include "core/solver/Spatial.h"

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
// Telhado com uma água, h/b < 2. H é a metade alta e L, a baixa. Vento de frente para a parede alta, a 45° dela, paralelo às terças
// (até b/2 da entrada e daí ao meio), a 45° da parede baixa e de frente para ela. O pior cpe médio é −2,0 em toda a tabela.
struct Lean {
    double degrees, high0, low0, high45, low45, near, far, high135, low135, high180, low180;
};
const std::vector<Lean> kLean = {{5, -1.0, -0.5, -1.0, -0.9, -1.0, -0.5, -0.9, -1.0, -0.5, -1.0},  {10, -1.0, -0.5, -1.0, -0.8, -1.0, -0.5, -0.8, -1.0, -0.4, -1.0},
                                 {15, -0.9, -0.5, -1.0, -0.7, -1.0, -0.5, -0.6, -1.0, -0.3, -1.0}, {20, -0.8, -0.5, -1.0, -0.6, -0.9, -0.5, -0.5, -1.0, -0.2, -1.0},
                                 {25, -0.7, -0.5, -1.0, -0.6, -0.8, -0.5, -0.3, -0.9, -0.1, -0.9}, {30, -0.5, -0.5, -1.0, -0.6, -0.8, -0.5, -0.1, -0.6, 0.0, -0.6}};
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
        std::vector<std::pair<double, NodeId>> rests = {};  // terça: onde ela pousa numa viga do telhado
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
double ShedShape::roofAt(double c) const { return ridge - slope() * (single ? (rising ? roofC1 - c : c - roofC0) : std::abs(c - (roofC0 + roofC1) / 2)); }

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
    best.reason = "O telhado não é plano, nem de uma água, nem de duas águas iguais com os beirais na mesma cota.";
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
            if (!(top < -1e29 && std::abs(edge[0] - edge[1]) <= kNear && ceiling - edge[0] < kNear)) {
                // Uma água: da borda baixa à alta, com alguma barra inclinada na reta entre elas e nada acima.
                if (best && best.slope() >= 1e-3) continue;
                if (std::min(edge[0], edge[1]) < -1e29 || std::abs(edge[0] - edge[1]) <= kNear || std::max(edge[0], edge[1]) < ceiling - kNear) continue;
                ShedShape s;
                s.ridgeAlongX = ridgeAlongX, s.plane = plane, s.ground = ground, s.single = true, s.rising = edge[1] > edge[0];
                s.u0 = wallLow[u], s.u1 = wallHigh[u], s.c0 = wallLow[c], s.c1 = wallHigh[c];
                s.roofU0 = low[u], s.roofU1 = high[u], s.roofC0 = low[c], s.roofC1 = high[c];
                const double fall = std::abs(edge[1] - edge[0]) / (high[c] - low[c]);
                s.ridge = std::max(edge[0], edge[1]), s.eaves = s.ridge - fall * (s.rising ? s.roofC1 - s.c0 : s.c1 - s.roofC0);
                const auto on = [&](NodeId id) { return std::abs(m.point3d(id).z - s.roofAt(along(m.point3d(id), !ridgeAlongX))) < kNear; };
                const bool under = std::all_of(used.begin(), used.end(), [&](NodeId id) { return m.point3d(id).z <= s.roofAt(along(m.point3d(id), !ridgeAlongX)) + kNear; });
                const bool rafter = std::any_of(m.elements().begin(), m.elements().end(), [&](const auto& item) {
                    const auto& e = item.second;
                    return on(e.start) && on(e.end) && std::abs(along(m.point3d(e.start), !ridgeAlongX) - along(m.point3d(e.end), !ridgeAlongX)) > 0.3;
                });
                if (under && rafter) best = s;
                continue;
            }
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
    for (const auto& [id, e] : m.elements()) {
        const auto material = m.materials().find(e.material);
        if (material == m.materials().end() || !model::looksSteel(material->second) || !m.level(id)) continue;
        const auto p = m.point3d(e.start), q = m.point3d(e.end);
        const double c = along(p, !g.ridgeAlongX);
        if (std::abs(c - along(q, !g.ridgeAlongX)) > kNear || std::abs(p.z - g.roofAt(c)) > kNear) continue;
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

RoofCoefficients monoslopeCoefficients(double span, double length, double h, double degrees, bool fromHigh) {
    RoofCoefficients out;
    const double b = std::min(span, length);
    if (!(b > 0) || !(h > 0)) return out;
    const double at = std::clamp(degrees, 5.0, 30.0);  // abaixo de 5°, a primeira linha
    std::size_t i = 1;
    while (i + 1 < kLean.size() && kLean[i].degrees < at) ++i;
    const Lean &p = kLean[i - 1], &q = kLean[i];
    const double t = std::clamp((at - p.degrees) / (q.degrees - p.degrees), 0.0, 1.0);
    const auto of = [&](double Lean::* cell) { return mix(p.*cell, q.*cell, t); };
    out.windward = of(fromHigh ? &Lean::high0 : &Lean::low180), out.leeward = of(fromHigh ? &Lean::low0 : &Lean::high180);
    out.skewWindward = of(fromHigh ? &Lean::high45 : &Lean::low135), out.skewLeeward = of(fromHigh ? &Lean::low45 : &Lean::high135);
    out.part1 = of(&Lean::near), out.part2 = of(&Lean::far);
    out.part3 = mix(out.part2, -0.2, std::clamp(length / span - 1, 0.0, 1.0));
    out.length1 = std::min(b / 2, length), out.length2 = std::max(length / 2 - out.length1, 0.0);
    out.peak = -2.0, out.strip = std::min(0.15 * b, h);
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
    if (!(s.shed.below >= -10 && s.shed.below <= 60)) return out.errors.push_back("A altura do chão até o apoio deve estar entre 0 e 60 m; enterrado, até 10 m."), out;
    const double bottom = out.shape.ground;  // onde o modelo começa
    out.shape.ground -= s.shed.below;  // negativo: o modelo começa no topo da sapata, abaixo do chão
    if (out.shape.ground > out.shape.eaves - 0.5) return out.errors.push_back("O trecho enterrado chega ao telhado: confira a altura do chão."), out;
    const auto& g = out.shape;
    const double h = g.height();
    // Um pórtico só: o comprimento do galpão é informado.
    const double length = g.plane ? std::max(s.facade, s.influence) : g.length();
    if (g.plane && !(s.influence > 0)) return out.errors.push_back("Informe a faixa de fachada que descarrega no pórtico."), out;
    const double small = std::min(g.span(), length), large = std::max(g.span(), length);
    if (h < 0.5) out.errors.push_back("O telhado encosta no chão: não há parede para o vento.");
    else if (h / small > 6 + 1e-9) out.errors.push_back("O galpão é alto demais para as tabelas da norma (altura até 6 vezes o menor lado).");
    if (g.single && h / small >= 2) out.errors.push_back("Numa água só, a tabela da norma vai até a altura de 2 vezes o menor lado.");
    if (g.single && g.degrees() > 30 + 1e-9) out.errors.push_back("Numa água só, a tabela da norma vai até 30° de inclinação.");
    if (g.degrees() > 60 + 1e-9) out.errors.push_back("As tabelas da norma vão até 60° de inclinação.");
    if (!out.errors.empty()) return out;

    // ---- quem recebe a carga
    const bool cx = !g.ridgeAlongX;  // a direção perpendicular à cumeeira é X
    const double tangent = g.slope(), hypot = std::hypot(1.0, tangent), sine = tangent / hypot, cosine = 1 / hypot;
    const double mid = (g.roofC0 + g.roofC1) / 2, rise = hypot * (g.roofC1 - g.roofC0) / (g.single ? 1 : 2);  // rise: comprimento da água
    const auto roofAt = [&](double c) { return g.roofAt(c); };
    // Uma água ou duas: de onde a onde vai, a borda baixa, e para que lado a normal se inclina.
    struct Water {
        double c0, c1, low, lean;
        double s(double c, double hypot) const { return std::max(std::abs(c - low) * hypot, 0.0); }
        double c(double s, double hypot) const { return low - lean * s / hypot; }
    };
    std::vector<Water> waters;
    if (g.single) waters.push_back({g.roofC0, g.roofC1, g.rising ? g.roofC0 : g.roofC1, g.rising ? -1.0 : 1.0});
    else waters = {{g.roofC0, mid, g.roofC0, -1}, {mid, g.roofC1, g.roofC1, 1}};
    struct Roof {
        std::vector<Bars::Beam> purlins, rafters;  // s sobe da borda para a cumeeira
        bool byPurlins = false;
    };
    std::vector<Roof> roofs(waters.size());
    struct Wall {
        std::vector<Bars::Post> posts;
        std::vector<Bars::Beam> girts;  // at: cota
        bool byGirts = false;
        double top = 0;  // até onde vão as longarinas; acima, no oitão, a parede é dos montantes
        std::vector<ShedSettings::Gate> gates;
        // Parte do retângulo ocupada por portão.
        double open(double a, double b, double z0, double z1, double floor) const {
            double out = 0;
            for (const auto& q : gates) out += std::max(0.0, std::min(b, q.to) - std::max(a, q.from)) * std::max(0.0, std::min(z1, floor + q.height) - z0);
            return out;
        }
    } walls[4];  // c0, c1, u0, u1
    if (!g.plane)
        for (const auto& q : s.shed.gates) {
            const int w = (q.wall < 2) == cx ? q.wall % 2 : 2 + q.wall % 2;
            if (q.to > q.from && q.height > 0) walls[w].gates.push_back(q);
        }
    for (const auto& [id, e] : m.elements()) {
        const auto p = m.point3d(e.start), q = m.point3d(e.end);
        const double pc = along(p, cx), qc = along(q, cx), pu = along(p, !cx), qu = along(q, !cx), size = m.length(id);
        if (m.vertical(id)) {
            if (e.steel.tie) continue;  // corrente entre longarinas: não é pilar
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
            for (std::size_t k = 0; k < waters.size(); ++k)
                if (pc > waters[k].c0 - kNear && pc < waters[k].c1 + kNear)
                    roofs[k].purlins.push_back({id, std::min(pu, qu), std::max(pu, qu), waters[k].s(pc, hypot), pu < qu, size});
        } else if (onRoof && std::abs(pu - qu) < kNear) {
            for (std::size_t k = 0; k < waters.size(); ++k)
                if (std::min(pc, qc) > waters[k].c0 - kNear && std::max(pc, qc) < waters[k].c1 + kNear) {
                    const double sp = waters[k].s(pc, hypot), sq = waters[k].s(qc, hypot);
                    roofs[k].rafters.push_back({id, std::min(sp, sq), std::max(sp, sq), pu, sp < sq, size});
                }
        }
        if (level && !g.plane) {
            if (p.z < std::max(bottom, g.ground) + kNear) continue;
            // Escora entre pilares: a alma em pé não enfrenta o vento, e a telha não se prende nela.
            if (const auto s = m.sections().find(e.section); s != m.sections().end() && sections::isFolded(s->second.shape) && !e.steel.sheeted && std::abs(solver::localAxes(m, id).y.z) > 0.9) continue;
            for (int w = 0; w < 2; ++w)
                if (const double at = w ? g.c1 : g.c0; std::abs(pc - at) < kNear && std::abs(qc - at) < kNear)
                    walls[w].girts.push_back({id, std::min(pu, qu), std::max(pu, qu), p.z, pu < qu, size});
            // No oitão, o banzo da tesoura não é longarina.
            for (int w = 2; w < 4; ++w)
                if (const double at = w == 3 ? g.u1 : g.u0; std::abs(pu - at) < kNear && std::abs(qu - at) < kNear && joints::trussRole(m, {id}) != 1)
                    walls[w].girts.push_back({id, std::min(pc, qc), std::max(pc, qc), p.z, pc < qc, size});
        }
    }
    // A terça pode estar cortada entre as vigas (mão-francesa, contravento): quem a segura são só as vigas.
    if (!g.plane)
        for (std::size_t k = 0; k < waters.size(); ++k) {
            std::map<std::pair<double, NodeId>, double> on;  // posição e nó de viga, com a distância à borda baixa
            for (const auto& b : roofs[k].rafters)
                for (NodeId n : {m.elements().at(b.id).start, m.elements().at(b.id).end}) on[{along(m.point3d(n), !cx), n}] = waters[k].s(along(m.point3d(n), cx), hypot);
            for (auto& b : roofs[k].purlins)
                for (const auto& [place, s] : on)
                    if (std::abs(s - b.at) < kNear) b.rests.push_back(place);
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
    const auto purlined = [](const Roof& r) { return r.byPurlins; };
    out.roofBars = std::all_of(roofs.begin(), roofs.end(), purlined) ? "terças" : std::any_of(roofs.begin(), roofs.end(), purlined) ? "terças e vigas do telhado" : "vigas do telhado";
    bool girts = false;
    for (int w = 0; w < (g.plane ? 2 : 4); ++w) {
        auto& wall = walls[w];
        if (wall.posts.empty()) return out.errors.push_back("Falta pilar numa das quatro paredes do galpão."), out;
        // Longarinas: pelo menos uma abaixo do beiral, cobrindo a parede toda, do chão ao beiral. No oitão, até a tesoura da ponta,
        // se há uma, ou até o beiral: o triângulo é dos montantes ou do topo dos pilares.
        double top = w < 2 ? roofAt(w ? g.c1 : g.c0) : std::min(roofAt(g.c0), roofAt(g.c1));
        if (w > 1) {
            std::map<long, double> feet;
            for (const auto& p : wall.posts) {
                const auto [foot, fresh] = feet.try_emplace(std::lround(p.at / kNear), p.low);
                if (!fresh) foot->second = std::min(foot->second, p.low);
            }
            for (const auto& [at, low] : feet)
                if (low > bottom + kNear) top = std::min(top, low);
        }
        wall.top = top;
        const double from = w < 2 ? g.u0 : g.c0, to = w < 2 ? g.u1 : g.c1, whole = (top - g.ground) * (to - from) - wall.open(from, to, g.ground, top, g.ground);
        const bool any = std::any_of(wall.girts.begin(), wall.girts.end(), [&](const auto& b) { return b.at < top - 0.3; });
        if (!any) continue;
        double area = 0;
        for (const auto& b : wall.girts) {
            const auto [z0, z1] = tributary(wall.girts, b, g.ground, top);
            const double x0 = std::max(b.from, from), x1 = std::min(b.to, to);  // a terça da linha dos pilares pode seguir pelo beiral
            if (x1 > x0) area += (z1 - z0) * (x1 - x0) - wall.open(x0, x1, z0, z1, g.ground);
        }
        wall.byGirts = std::abs(area - whole) < 0.02 * whole, girts = girts || wall.byGirts;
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
        c.roof = g.single ? monoslopeCoefficients(g.span(), length, h, g.degrees(), positive != g.rising) : roofCoefficients(g.span(), length, h, g.degrees());
        c.internal = internalCoefficients(s.shed, g, d);
        c.skew.assign(c.internal.size(), false);
        if (g.single && !c.alongRidge) {
            // O vento a 45° suga mais: vai com a maior pressão interna. O de frente vai com a menor.
            if (c.internal.size() == 1) c.internal.push_back(c.internal.front());
            c.skew = {true, false};
        }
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
        // Coeficiente externo da parede w ao longo dela.
        const auto wallZones = [&](int w) -> std::vector<Zone> {
            const bool sideWall = w < 2;  // parede da linha dos beirais
            const double low = g.plane ? -s.influence / 2 : sideWall ? g.u0 : g.c0, high = g.plane ? s.influence / 2 : sideWall ? g.u1 : g.c1;
            if (sideWall ? !c.alongRidge : c.alongRidge) return {{low, high, (w % 2 == 0) == positive ? c.walls.front : c.walls.back}};  // perpendicular ao vento
            if (g.plane) return {{low, high, c.walls.side1}};
            return zones(low, high, low, high, c.walls.length1, c.walls.length2, c.walls.side1, c.walls.side2, c.walls.side3);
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
                const double top = sideWall ? roofAt(w ? g.c1 : g.c0) : 0;
                const std::vector<Zone> ce = wallZones(w);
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
                    if (p.high < g.ground + 1e-6) continue;  // trecho enterrado
                    std::vector<double> cuts{std::max(p.low, g.ground), p.high};
                    if (wall.byGirts) {
                        for (double z : {wall.top})
                            if (z > p.low + kNear && z < p.high - kNear) cuts.push_back(z);
                        for (const auto& gate : wall.gates)
                            if (const double z = g.ground + gate.height; z > p.low + 1e-6 && z < p.high - 1e-6) cuts.push_back(z);
                    }
                    if (!g.plane)
                        for (const auto& [key, line] : lines)
                            if (line.second > p.low + kNear && line.second < p.high - kNear) cuts.push_back(line.second);
                    std::sort(cuts.begin(), cuts.end());
                    std::array<double, 2> strip{low, high};
                    for (std::size_t i = 1; i < cuts.size(); ++i) {
                        if (cuts[i] - cuts[i - 1] < 1e-6) continue;
                        strip = g.plane ? std::array{low, high} : share(standing((cuts[i - 1] + cuts[i]) / 2), p.at, low, high);
                        double line = 0;
                        const double z = (cuts[i - 1] + cuts[i]) / 2;
                        if (wall.byGirts && z < wall.top) {  // só o portão, fechado
                            for (const auto& gate : wall.gates) {
                                const double x0 = std::max(strip[0], gate.from), x1 = std::min(strip[1], gate.to);
                                if (x1 > x0 && z < g.ground + gate.height) line += -(integral(ce, x0, x1) - ci * (x1 - x0)) * q * outward;
                            }
                        } else line = -(integral(ce, strip[0], strip[1]) - ci * (strip[1] - strip[0])) * q * outward;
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
                        force += -(integral(ce, x - strip / 2, x + strip / 2) - ci * strip) * q * outward * std::max((sideWall ? top : roofAt(x)) - p.high, 0.0);
                    }
                    const auto& e = m.elements().at(p.id);
                    loads.push(action, p.upward ? e.end : e.start, push, force);
                    add(push, force);
                }
                if (!wall.byGirts) continue;
                for (const auto& b : wall.girts) {
                    const auto [z0, z1] = tributary(wall.girts, b, g.ground, wall.top);
                    std::vector<double> cuts{b.from, b.to};
                    const auto cut = [&](double x) {
                        if (x > b.from + 1e-6 && x < b.to - 1e-6) cuts.push_back(x);
                    };
                    for (const auto& z : ce) cut(z.from), cut(z.to);
                    cut(low), cut(high);
                    for (const auto& gate : wall.gates) cut(gate.from), cut(gate.to);
                    std::sort(cuts.begin(), cuts.end());
                    for (std::size_t i = 1; i < cuts.size(); ++i) {
                        const double x0 = cuts[i - 1], x1 = cuts[i];
                        if (x1 - x0 < 1e-6 || x1 < low + 1e-6 || x0 > high - 1e-6) continue;
                        const double line = -(integral(ce, x0, x1) / (x1 - x0) - ci) * q * outward * (z1 - z0 - wall.open(x0, x1, z0, z1, g.ground) / (x1 - x0));
                        loads.spread(w, action, b.id, x0 - b.from, x1 - b.from, b.length, b.forward, push, line);
                        add(push, line * (x1 - x0));
                    }
                }
            }
            // Telhado. A normal para fora aponta para cima e para o lado da borda baixa.
            for (std::size_t k = 0; k < waters.size(); ++k) {
                const auto& roof = roofs[k];
                const auto& water = waters[k];
                const double lean = water.lean * sine;
                const int surface = 4 + static_cast<int>(k);
                // Por fora, o telhado; por baixo, a pressão interna ou, no beiral, a mesma da parede ao lado dele.
                std::vector<Zone> ce;
                const double half = (g.c0 + g.c1) / 2;
                const bool halves = g.single && !c.alongRidge;
                if (halves) ce = {{roofLow, roofHigh, 0}};
                else if (!c.alongRidge) ce = {{roofLow, roofHigh, (k == 0) == positive ? c.roof.windward : c.roof.leeward}};
                else if (g.plane) ce = {{roofLow, roofHigh, std::min(c.roof.part1, c.roof.part2)}};
                else ce = zones(roofLow, roofHigh, g.u0, g.u1, c.roof.length1, c.roof.length2, c.roof.part1, c.roof.part2, c.roof.part3);
                const auto at = [](const std::vector<Zone>& list, double x) {  // os trechos vêm na ordem do vento, não na da coordenada
                    for (const auto& z : list)
                        if (x >= z.from && x < z.to) return z.ce;
                    const auto near = std::min_element(list.begin(), list.end(), [x](const Zone& a, const Zone& b) { return std::min(std::abs(a.from - x), std::abs(a.to - x)) < std::min(std::abs(b.from - x), std::abs(b.to - x)); });
                    return near->ce;  // no beiral, o trecho da ponta
                };
                const auto outside = [&](double u, double cc) { return halves ? ((cc < half) == positive ? (c.skew[v] ? c.roof.skewWindward : c.roof.windward) : (c.skew[v] ? c.roof.skewLeeward : c.roof.leeward)) : at(ce, u); };
                const auto beneath = [&](double u, double cc) {
                    double most = -1e30;
                    if (cc < g.c0 || cc > g.c1) most = at(wallZones(cc < g.c0 ? 0 : 1), u);
                    if (!g.plane && (u < g.u0 || u > g.u1)) most = std::max(most, at(wallZones(u < g.u0 ? 2 : 3), cc));
                    return most < -1e29 ? ci : most;
                };
                // Onde algum dos dois muda.
                const bool eaves = water.c0 < g.c0 - kNear || water.c1 > g.c1 + kNear, verges = !g.plane && (roofLow < g.u0 - kNear || roofHigh > g.u1 + kNear);
                std::vector<double> uCuts{roofLow, roofHigh}, cCuts{water.c0, water.c1};
                const auto mark = [](std::vector<double>& list, double x) {
                    if (x > list[0] + 1e-6 && x < list[1] - 1e-6) list.push_back(x);
                };
                for (const auto& z : ce) mark(uCuts, z.from), mark(uCuts, z.to);
                if (halves) mark(cCuts, half);
                if (eaves) {
                    mark(cCuts, g.c0), mark(cCuts, g.c1);
                    for (int w : {0, 1})
                        for (const auto& z : wallZones(w)) mark(uCuts, z.from), mark(uCuts, z.to);
                }
                if (verges) {
                    mark(uCuts, g.u0), mark(uCuts, g.u1);
                    for (int w : {2, 3})
                        for (const auto& z : wallZones(w)) mark(cCuts, z.from), mark(cCuts, z.to);
                }
                std::sort(uCuts.begin(), uCuts.end()), std::sort(cCuts.begin(), cCuts.end());
                // Médias num retângulo do telhado, em planta: coeficiente de fora e o de baixo.
                const auto average = [&](double u0, double u1, double low, double high) {
                    double above = 0, below = 0, area = 0;
                    for (std::size_t i = 1; i < uCuts.size(); ++i)
                        for (std::size_t n = 1; n < cCuts.size(); ++n) {
                            const double wide = std::min(u1, uCuts[i]) - std::max(u0, uCuts[i - 1]), tall = std::min(high, cCuts[n]) - std::max(low, cCuts[n - 1]);
                            if (wide <= 1e-9 || tall <= 1e-9) continue;
                            const double u = (uCuts[i] + uCuts[i - 1]) / 2, cc = (cCuts[n] + cCuts[n - 1]) / 2;
                            above += outside(u, cc) * wide * tall, below += beneath(u, cc) * wide * tall, area += wide * tall;
                        }
                    return area > 0 ? std::array{above / area, below / area} : std::array{0.0, 0.0};
                };
                const double q = c.roofPressure;
                const auto put = [&](const Bars::Beam& b, double a0, double a1, double outwards) {  // N/m para fora
                    loads.spread(surface, action, b.id, a0 - b.from, a1 - b.from, b.length, b.forward, crossDirection, outwards * lean);
                    loads.spread(surface, action, b.id, a0 - b.from, a1 - b.from, b.length, b.forward, LoadDirection::Y, outwards * cosine);
                };
                const auto strip = [&](double s0, double s1) {
                    const double a = water.c(s0, hypot), b = water.c(s1, hypot);
                    return std::array{std::min(a, b), std::max(a, b)};
                };
                if (!roof.byPurlins) {
                    for (const auto& b : roof.rafters) {
                        const auto [a, e] = g.plane ? std::array{roofLow, roofHigh} : tributary(roof.rafters, b, roofLow, roofHigh);
                        std::vector<double> cuts{b.from, b.to};
                        for (double cc : cCuts)
                            if (const double at = water.s(cc, hypot); at > b.from + 1e-6 && at < b.to - 1e-6) cuts.push_back(at);
                        std::sort(cuts.begin(), cuts.end());
                        for (std::size_t i = 1; i < cuts.size(); ++i) {
                            if (cuts[i] - cuts[i - 1] < 1e-6) continue;
                            const auto [low, high] = strip(cuts[i - 1], cuts[i]);
                            const auto [above, below] = average(a, e, low, high);
                            const double line = -(above - below) * (e - a) * q, size = cuts[i] - cuts[i - 1];
                            put(b, cuts[i - 1], cuts[i], line);
                            add(crossDirection, line * lean * size), add(LoadDirection::Y, line * cosine * size);
                        }
                    }
                    continue;
                }
                for (const auto& b : roof.purlins) {
                    const auto [s0, s1] = tributary(roof.purlins, b, 0, rise);
                    const auto [low, high] = strip(s0, s1);
                    std::vector<double> cuts{b.from, b.to};
                    const auto cut = [&](double x) {
                        if (x > b.from + 1e-6 && x < b.to - 1e-6) cuts.push_back(x);
                    };
                    for (double x : uCuts) cut(x);
                    const double edge = c.roof.strip;
                    if (peaks && v == 0) cut(roofLow + edge), cut(roofHigh - edge);
                    std::sort(cuts.begin(), cuts.end());
                    const auto& e = m.elements().at(b.id);
                    for (std::size_t i = 1; i < cuts.size(); ++i) {
                        const double x0 = cuts[i - 1], x1 = cuts[i], size = x1 - x0;
                        if (size < 1e-6) continue;
                        const auto [here, below] = average(x0, x1, low, high);
                        const double line = -(here - below) * q * (s1 - s0);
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
                        std::pair<double, NodeId> before{b.from, b.forward ? e.start : e.end}, after{b.to, b.forward ? e.end : e.start};
                        if (b.rests.size() > 1) {  // as duas vigas vizinhas; além da última, a conta segue com o sinal da alavanca
                            std::size_t n = 1;
                            while (n + 1 < b.rests.size() && b.rests[n].first < centre) ++n;
                            before = b.rests[n - 1], after = b.rests[n];
                        }
                        const double far = extra * size * (centre - before.first) / (after.first - before.first), near = extra * size - far;
                        for (const auto& [node, force] : {std::pair{before.second, near}, std::pair{after.second, far}})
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
    if (g.roofC0 < g.c0 - 0.05 || g.roofC1 > g.c1 + 0.05 || g.roofU0 < g.u0 - 0.05 || g.roofU1 > g.u1 + 0.05) out.notes.push_back("Nos beirais, por baixo age o mesmo vento da parede ao lado, somado ao de cima.");
    if (g.single) out.notes.push_back("Uma água: no vento atravessado, o primeiro caso de cada sentido usa os coeficientes do vento a 45°, que sugam mais, com a maior pressão interna; o segundo, os do vento de frente, com a menor.");
    if (g.single && g.degrees() < 5 - 1e-9) out.notes.push_back("A tabela de uma água começa em 5°: valeram os coeficientes dessa linha.");
    if (s.shed.peaks && !g.plane)
        out.notes.push_back(roofs.front().byPurlins ? "Terças nas faixas de borda com o pior cpe médio da tabela; ele não passa para os pórticos." : "Sem terças no modelo, o cpe médio das bordas não foi usado: confira com ele as terças e as telhas.");
    if (std::any_of(std::begin(walls), std::end(walls), [](const Wall& w) { return !w.gates.empty(); })) out.notes.push_back("Portão: fechado, o vento nele vai para os pilares dos dois lados, meio a meio, e nada para a verga. Aberto, conta pela pressão interna (abertura dominante).");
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
