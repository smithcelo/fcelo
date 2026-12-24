#include "core/actions/Wind.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace viga::actions {
namespace {
using model::Action;
using model::NodeId;
using model::StructuralModel;

constexpr double kSame = 1e-4;

// NBR 6123, tabela 1: bm e p por categoria (I a V) e classe (A, B, C); o fator de
// rajada Fr é sempre o da categoria II.
constexpr double kB[5][3] = {{1.10, 1.11, 1.12}, {1.00, 1.00, 1.00}, {0.94, 0.94, 0.93}, {0.86, 0.85, 0.84}, {0.74, 0.73, 0.71}};
constexpr double kP[5][3] = {{0.06, 0.065, 0.07}, {0.085, 0.09, 0.10}, {0.10, 0.105, 0.115}, {0.12, 0.125, 0.135}, {0.15, 0.16, 0.175}};
constexpr double kFr[3] = {1.00, 0.98, 0.95};

// Uma fila de nós de um nível, na direção do vento.
struct Line {
    double at = 0;      // posição na direção perpendicular ao vento
    NodeId low = 0, high = 0;  // pontas da fila: menor e maior coordenada
    double share = 0;   // fração da fachada
};

struct Floor {
    double z = 0;
    std::vector<NodeId> nodes;
};

std::vector<Floor> floorsOf(const StructuralModel& m) {
    std::vector<Floor> out;
    std::map<double, std::vector<NodeId>> byHeight;
    std::set<NodeId> used;
    for (const auto& [id, e] : m.elements()) used.insert({e.start, e.end});
    for (NodeId id : used) byHeight[m.point3d(id).z].push_back(id);
    for (const auto& [z, nodes] : byHeight) {
        if (!out.empty() && z - out.back().z < kSame) {
            out.back().nodes.insert(out.back().nodes.end(), nodes.begin(), nodes.end());
            continue;
        }
        out.push_back({z, nodes});
    }
    return out;
}

double along(const StructuralModel& m, NodeId id, bool x) { return x ? m.point3d(id).x : m.point3d(id).y; }

struct Range {
    double low = 1e30, high = -1e30;
    void add(double v) { low = std::min(low, v), high = std::max(high, v); }
    double width() const { return std::max(0.0, high - low); }
};

// Largura do nível na direção perpendicular ao vento.
double extent(const StructuralModel& m, const Floor& floor, bool alongX) {
    Range out;
    for (NodeId id : floor.nodes) out.add(along(m, id, !alongX));
    return out.width();
}

// Largura do prédio entre duas cotas, pelas barras que sobem de uma à outra.
double between(const StructuralModel& m, double z0, double z1, bool alongX) {
    Range out;
    const double z = (z0 + z1) / 2;
    for (const auto& [id, e] : m.elements()) {
        const auto a = m.point3d(e.start), b = m.point3d(e.end);
        if (std::max(a.z, b.z) - std::min(a.z, b.z) < kSame || std::min(a.z, b.z) > z || std::max(a.z, b.z) < z) continue;
        const double t = (z - a.z) / (b.z - a.z);
        out.add(alongX ? a.y + t * (b.y - a.y) : a.x + t * (b.x - a.x));
    }
    return out.width();
}

// Níveis que recebem a fachada. A viga de um patamar ou um nó no meio de um pilar não é um
// piso: contá-los daria a eles uma faixa de fachada com a largura só deles.
std::vector<Floor> facadeFloors(const StructuralModel& m, bool alongX) {
    const auto all = floorsOf(m);
    std::vector<Floor> out;
    for (std::size_t i = 0; i < all.size(); ++i) {
        const double below = i ? between(m, all[i - 1].z, all[i].z, alongX) : 0;
        if (i && i + 1 < all.size() && extent(m, all[i], alongX) < 0.9 * below) continue;
        out.push_back(all[i]);
    }
    return out;
}

std::vector<Line> linesOf(const StructuralModel& m, const Floor& floor, bool alongX) {
    std::vector<NodeId> nodes = floor.nodes;
    std::sort(nodes.begin(), nodes.end(), [&](NodeId a, NodeId b) { return along(m, a, !alongX) < along(m, b, !alongX); });
    std::vector<Line> out;
    for (NodeId id : nodes) {
        const double at = along(m, id, !alongX);
        if (out.empty() || at - out.back().at >= kSame) {
            out.push_back({at, id, id, 0});
            continue;
        }
        Line& line = out.back();
        if (along(m, id, alongX) < along(m, line.low, alongX)) line.low = id;
        if (along(m, id, alongX) > along(m, line.high, alongX)) line.high = id;
    }
    const double width = out.back().at - out.front().at;
    for (std::size_t i = 0; i < out.size(); ++i) {
        const double from = i ? (out[i - 1].at + out[i].at) / 2 : out[i].at;
        const double to = i + 1 < out.size() ? (out[i].at + out[i + 1].at) / 2 : out[i].at;
        out[i].share = width > 0 ? (to - from) / width : 1;
    }
    return out;
}
}

double s2Factor(int category, char buildingClass, double z) {
    const int c = std::clamp(category, 1, 5) - 1, k = std::clamp(buildingClass - 'A', 0, 2);
    const double height = std::max(z, category == 5 ? 10.0 : 5.0);
    return kB[c][k] * kFr[k] * std::pow(height / 10, kP[c][k]);
}

std::vector<double> facadeCoefficients(double across, double alongWind, double height) {
    const double a = std::max(across, alongWind), b = std::min(across, alongWind);
    if (!(b > 0) || !(height > 0) || height / b > 6 + 1e-9 || a / b > 4 + 1e-9) return {};
    const int row = height / b <= 0.5 + 1e-9 ? 0 : height / b <= 1.5 + 1e-9 ? 1 : 2;
    const double windward = row == 2 ? 0.8 : 0.7;
    // Sotavento para a/b até 3/2 e de 2 a 4; entre eles, interpola.
    constexpr double onLong[3][2] = {{0.4, 0.5}, {0.5, 0.6}, {0.6, 0.6}};
    constexpr double onShort[3][2] = {{0.4, 0.3}, {0.5, 0.3}, {0.6, 0.3}};
    const double t = std::clamp((a / b - 1.5) / 0.5, 0.0, 1.0);
    const auto& column = across >= alongWind ? onLong[row] : onShort[row];
    return {windward, column[0] + (column[1] - column[0]) * t};
}

Wind computeWind(const StructuralModel& m, const WindSettings& s) {
    Wind out;
    if (!(s.v0 >= 20 && s.v0 <= 60)) out.errors.push_back("V0 deve estar entre 20 e 60 m/s (mapa da NBR 6123: 30 a 50).");
    if (!(s.s1 >= 0.5 && s.s1 <= 3)) out.errors.push_back("S1 deve estar entre 0,5 e 3.");
    if (!(s.s3 >= 0.8 && s.s3 <= 1.2)) out.errors.push_back("S3 deve estar entre 0,8 e 1,2.");
    if (s.category < 1 || s.category > 5) out.errors.push_back("Categoria de terreno inválida.");
    if (m.elements().empty()) out.errors.push_back("Desenhe a estrutura antes de calcular o vento.");
    if (!out.errors.empty()) return out;
    const auto floors = floorsOf(m);
    out.height = floors.back().z - floors.front().z;
    if (floors.size() < 2 || !(out.height > 0)) {
        out.errors.push_back("A estrutura precisa ter pelo menos um nível acima da base.");
        return out;
    }
    const bool flat = !m.spatial() && m.planar();
    for (const bool alongX : {true, false}) {
        if (!alongX && flat) continue;
        WindCase c;
        c.alongX = alongX;
        double low[2] = {1e30, 1e30}, high[2] = {-1e30, -1e30};
        for (const auto& f : floors)
            for (NodeId id : f.nodes)
                for (int k = 0; k < 2; ++k) {
                    low[k] = std::min(low[k], along(m, id, k == 0));
                    high[k] = std::max(high[k], along(m, id, k == 0));
                }
        const double sides[2] = {high[0] - low[0], high[1] - low[1]};
        c.along = alongX ? sides[0] : sides[1];
        c.across = alongX ? sides[1] : sides[0];
        const bool strip = c.across < kSame;  // um só pórtico: a fachada é informada
        if (strip) {
            if (!(s.influence > 0)) {
                out.errors.push_back("Informe a faixa de fachada que descarrega no pórtico.");
                return out;
            }
            c.across = std::max(s.facade, s.influence);
        }
        const char* const name = alongX ? "X" : "Y";
        const double largest = std::max(c.across, out.height);
        c.buildingClass = largest <= 20 + 1e-9 ? 'A' : largest <= 50 + 1e-9 ? 'B' : 'C';
        const auto table = facadeCoefficients(c.across, c.along, out.height);
        const double given = s.drag[alongX ? 0 : 1];
        if (table.empty() && !(given > 0)) {
            out.errors.push_back(std::string("Vento em ") + name +
                                 ": as proporções do prédio saem da tabela da norma (altura até 6 vezes o menor "
                                 "lado; lados até 4 para 1). Informe o coeficiente de arrasto Ca.");
            continue;
        }
        c.windward = table.empty() ? 0.5 : table[0];
        c.leeward = table.empty() ? 0.5 : table[1];
        c.given = given > 0;
        c.coefficient = c.given ? given : c.windward + c.leeward;
        const auto levels = strip ? floors : facadeFloors(m, alongX);
        for (std::size_t i = 1; i < levels.size(); ++i) {
            WindLevel level;
            level.z = levels[i].z;
            level.above = levels[i].z - floors.front().z;
            level.nodes = levels[i].nodes;
            // Meia altura de cada lado, cada uma com a largura do prédio naquele trecho.
            const double down = (levels[i].z - levels[i - 1].z) / 2, up = i + 1 < levels.size() ? (levels[i + 1].z - levels[i].z) / 2 : 0;
            level.height = down + up;
            if (strip) {
                level.width = s.influence;
            } else {
                const double own = extent(m, levels[i], alongX);
                double area = down * std::max(own, between(m, levels[i - 1].z, levels[i].z, alongX));
                if (up > 0)
                    area += up * std::min(own, std::max(extent(m, levels[i + 1], alongX), between(m, levels[i].z, levels[i + 1].z, alongX)));
                level.width = area / level.height;
            }
            level.s2 = s2Factor(s.category, c.buildingClass, level.above);
            level.speed = s.v0 * s.s1 * level.s2 * s.s3;
            level.pressure = 0.613 * level.speed * level.speed;
            level.force = c.coefficient * level.pressure * level.width * level.height;
            c.total += level.force;
            c.moment += level.force * level.above;
            c.levels.push_back(std::move(level));
        }
        out.cases.push_back(std::move(c));
    }
    if (!out.errors.empty()) return out;
    out.notes.push_back("A metade de baixo do primeiro pavimento descarrega direto na base e não entra nas forças.");
    out.notes.push_back("Não entram: excentricidade da força (torção do prédio, 6.1.4 da norma), efeitos dinâmicos e "
                        "de vizinhança, platibanda e vento na cobertura.");
    return out;
}

int applyWind(StructuralModel& m, const Wind& wind, const WindSettings& s) {
    std::vector<int> old;
    for (const auto& [id, load] : m.loads())
        if (load.origin == model::LoadOrigin::Wind) old.push_back(id);
    m.remove({}, {}, old);
    if (!wind.errors.empty()) return 0;
    int created = 0;
    for (const WindCase& c : wind.cases)
        for (const bool positive : {true, false}) {
            const Action action = c.alongX ? positive ? Action::WindXPlus : Action::WindXMinus
                                           : positive ? Action::WindYPlus : Action::WindYMinus;
            if (!s.directions[static_cast<std::size_t>(action) - static_cast<std::size_t>(Action::WindXPlus)]) continue;
            for (std::size_t i = 0; i < c.levels.size(); ++i)
                for (const Line& line : linesOf(m, Floor{c.levels[i].z, c.levels[i].nodes}, c.alongX)) {
                    const double force = c.levels[i].force * line.share * (positive ? 1 : -1);
                    const double share = c.windward / (c.windward + c.leeward);
                    const NodeId windward = positive ? line.low : line.high, leeward = positive ? line.high : line.low;
                    // A pressão entra pela frente e a sucção puxa por trás.
                    const std::pair<NodeId, double> parts[] = {{windward, share}, {leeward, 1 - share}};
                    for (const auto& [node, part] : parts) {
                        const double value = force * (windward == leeward ? 1 : part);
                        model::Load load;
                        load.type = model::LoadType::PointForce;
                        load.value = value;
                        load.direction = c.alongX ? model::LoadDirection::X : model::LoadDirection::Depth;
                        load.action = action;
                        load.origin = model::LoadOrigin::Wind;
                        if (value != 0 && !m.addLoadOnNode(load, node)) ++created;
                        if (windward == leeward) break;
                    }
                }
        }
    return created;
}
}
