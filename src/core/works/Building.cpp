#include "core/works/Building.h"

#include "core/works/Earth.h"
#include "core/works/TankAnalysis.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace viga::works {
namespace {
constexpr int kCos[] = {1, 0, -1, 0}, kSin[] = {0, 1, 0, -1};
constexpr double kNear = 0.30;  // m: pilar fora do eixo da parede

std::string metres(double v) {
    char text[32];
    std::snprintf(text, sizeof text, "%.2f", v);
    std::string out = text;
    std::replace(out.begin(), out.end(), '.', ',');
    return out;
}
}

std::vector<Delivery> deliveries(const model::StructuralModel& m, const model::Work& w) {
    std::vector<Delivery> out;
    if (!w.toBuilding) return out;
    const auto material = m.materials().find(w.material);
    const double gamma = material == m.materials().end() ? 25e3 : material->second.unitWeight;
    const model::Point3 origin = m.workOrigin(w);
    if (const auto* c = std::get_if<model::Corbel>(&w.data)) {
        const double own = gamma * c->width * c->reach * (c->height + c->edge) / 2;
        Delivery d;
        d.at = origin, d.dead = c->dead + own, d.live = c->live, d.own = own, d.arm = c->column / 2 + c->distance;
        out.push_back(d);
        return out;
    }
    const auto* t = std::get_if<model::Tank>(&w.data);
    if (!t || t->place != 0) return out;
    const double a = t->lx + t->wall, b = t->ly + t->wall, across = t->cells * a;
    const bool middle = t->cells == 2 && t->middlePillars;
    // As paredes por comprimento; fundo, tampa, revestimento, água e sobrecarga por área.
    const double all = tankWeight(*t, gamma), walls = gamma * t->wall * t->height * (2 * across + (t->cells + 1) * b);
    const double wide = t->cells * t->lx + (t->cells + 1) * t->wall, deep = t->ly + 2 * t->wall, inside = t->cells * t->lx * t->ly;
    const double finishes = t->finishes * (inside + (t->covered ? wide * deep : 0));
    const double live = (t->covered ? t->live * wide * deep : 0) + kWater * t->water * inside;
    const double line = walls / (2 * across + (t->cells + 1) * b);
    for (int i = 0; i < (middle ? 3 : 2); ++i)
        for (int j = 0; j < 2; ++j) {
            const double x = middle ? i * a : i * across, y = j * b;
            const bool inner = middle && i == 1;
            const double area = middle ? (inner ? 0.25 : 0.125) : 0.25;
            // Sem pilares no meio, a parede do meio descarrega nas compridas e daí nos cantos.
            const double length = middle ? (inner ? a + b / 2 : a / 2 + b / 2) : (2 * across + (t->cells + 1) * b) / 4;
            Delivery d;
            d.at = {origin.x + kCos[w.direction] * x - kSin[w.direction] * y, origin.y + kSin[w.direction] * x + kCos[w.direction] * y, origin.z};
            d.own = area * (all - walls) + line * length, d.dead = d.own + area * finishes, d.live = area * live;
            // Vento: a força inteira no meio da altura, dividida entre os pilares, e o par dela nas pontas.
            const double tall = t->height + t->bottom + (t->covered ? t->lid : 0), pillars = middle ? 6 : 4;
            for (std::size_t global = 0; global < 2; ++global) {
                const bool lengthwise = (w.direction % 2 == 0) == (global == 0);  // o vento sopra ao longo de X do reservatório
                const double force = t->wind * tall * (lengthwise ? deep : wide), span = lengthwise ? across : b;
                d.push[global] = force / pillars;
                // A distância, no sentido do vento, até o meio.
                const double ahead = global == 0 ? d.at.x - origin.x : d.at.y - origin.y;
                const double middleX = kCos[w.direction] * across / 2 - kSin[w.direction] * b / 2, middleY = kSin[w.direction] * across / 2 + kCos[w.direction] * b / 2;
                const double offset = ahead - (global == 0 ? middleX : middleY);
                if (std::abs(offset) > 1e-6) d.press[global] = force * tall / 2 / span / (lengthwise ? 2 : pillars / 2) * (offset > 0 ? 1 : -1);
            }
            out.push_back(d);
        }
    return out;
}

std::optional<Landing> landingOf(const model::StructuralModel& m, const model::Work& w, const Delivery& d) {
    if (w.kind() == model::WorkKind::Corbel) {
        for (const auto& [id, e] : m.elements()) {
            if (!m.vertical(id)) continue;
            const auto p = m.point3d(e.start), q = m.point3d(e.end);
            if (std::hypot(p.x - d.at.x, p.y - d.at.y) > 1e-3) continue;
            if (d.at.z < std::min(p.z, q.z) - 1e-3 || d.at.z > std::max(p.z, q.z) + 1e-3) continue;
            const double length = std::abs(q.z - p.z), along = std::clamp(std::abs(d.at.z - p.z), 0.0, length);
            if (along < 1e-3) return Landing{e.start, 0, 0};
            if (along > length - 1e-3) return Landing{e.end, 0, 0};
            return Landing{0, id, along};
        }
        return std::nullopt;
    }
    std::optional<Landing> best;
    double nearest = kNear + 1e-6;
    for (const auto& [id, node] : m.nodes()) {
        const auto p = m.point3d(id);
        const double away = std::hypot(p.x - d.at.x, p.y - d.at.y);
        if (std::abs(p.z - d.at.z) < kNear && away < nearest && !m.elementsOf(id).empty()) nearest = away, best = Landing{id, 0, 0};
    }
    return best;
}

std::string landingError(const model::StructuralModel& m, const model::Work& w) {
    for (const auto& d : deliveries(m, w))
        if (!landingOf(m, w, d))
            return (w.kind() == model::WorkKind::Corbel ? "não há pilar em X = " : "não há nó de pilar em X = ") + metres(d.at.x) + ", Y = " + metres(d.at.y) + ", Z = " + metres(d.at.z) +
                   " m para receber a carga. Acerte a posição ou desmarque \"A carga vai para o prédio\"";
    return {};
}

bool loadsBuilding(const model::StructuralModel& m) {
    return std::any_of(m.works().begin(), m.works().end(), [&](const auto& item) { return !deliveries(m, item.second).empty(); });
}

Poured pour(model::StructuralModel& target, const model::StructuralModel& m, bool selfWeight) {
    Poured out;
    int next = target.loads().empty() ? 1 : target.loads().rbegin()->first + 1;
    for (const auto& [id, w] : m.works()) {
        target.removeWork(id);
        if (const auto why = landingError(m, w); !why.empty()) {
            out.errors.push_back(model::workName(w) + ": " + why + ".");
            continue;
        }
        for (const auto& d : deliveries(m, w)) {
            const auto spot = *landingOf(m, w, d);
            const auto place = [&](model::Load load) {
                load.id = next++;
                if (spot.node) load.node = spot.node;
                else load.segments = {{spot.element, spot.along, spot.along}};
                target.insertLoad(load);
            };
            for (const auto& [value, action] : {std::pair{selfWeight ? d.dead : d.dead - d.own, model::Action::Permanent}, std::pair{d.live, model::Action::Live}}) {
                if (!(value > 0)) continue;
                model::Load force{0, model::LoadType::PointForce, -value};
                force.action = action;
                place(force);
                out.force += value;
                if (!(d.arm > 0)) continue;
                // r × F: em X, o giro é em torno de Y; em Y, em torno de X.
                model::Load turn{0, model::LoadType::PointMoment, 0};
                turn.action = action;
                turn.axis = w.direction % 2 ? model::MomentAxis::X : model::MomentAxis::Front;
                turn.value = -value * d.arm * (w.direction < 2 ? 1 : -1);
                place(turn);
            }
            for (std::size_t global = 0; global < (m.planar() ? 1u : 2u); ++global) {
                if (!(d.push[global] > 0)) continue;
                for (const int sign : {1, -1}) {
                    model::Load push{0, model::LoadType::PointForce, sign * d.push[global]};
                    push.direction = global ? model::LoadDirection::Depth : model::LoadDirection::X;
                    push.action = global ? (sign > 0 ? model::Action::WindYPlus : model::Action::WindYMinus) : (sign > 0 ? model::Action::WindXPlus : model::Action::WindXMinus);
                    place(push);
                    if (d.press[global] == 0) continue;
                    model::Load down = push;
                    down.direction = model::LoadDirection::Y, down.value = -sign * d.press[global];
                    place(down);
                }
            }
            if (selfWeight) out.weight += d.own;
        }
    }
    return out;
}
}
