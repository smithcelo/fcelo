#pragma once
#include "core/model/StructuralModel.h"

#include <QPointF>
#include <array>
#include <functional>
#include <optional>
#include <vector>

// Encaixe do cursor nos pontos notáveis do desenho. Vale para a vista 2D e para a 3D: cada uma diz como um
// ponto do espaço cai na tela e quais barras estão à vista.
namespace viga::view {

enum class Snap : unsigned {
    None = 0,
    Node = 1, Middle = 2, Crossing = 4, Centre = 8, Perpendicular = 16, Aligned = 32, OnBar = 64, PlanEnd = 128
};
inline constexpr std::array<Snap, 8> kSnaps{Snap::Node, Snap::Middle, Snap::Crossing, Snap::Centre,
                                            Snap::Perpendicular, Snap::Aligned, Snap::OnBar, Snap::PlanEnd};

struct SnapChoice {
    bool on = true;         // F3
    unsigned kinds = 255;   // soma dos Snap ligados
    bool has(Snap kind) const { return on && (kinds & static_cast<unsigned>(kind)); }
    bool operator==(const SnapChoice&) const = default;
};

struct BarSnap {
    Snap kind = Snap::None;
    model::Point3 point;
    int bar = 0, other = 0;  // other: a segunda barra da interseção
};

struct SnapView {
    std::function<QPointF(model::Point3)> screen;
    std::function<bool(int)> bar, node;           // à vista
    std::function<bool(model::Point3)> accepts;   // respeita as coordenadas travadas
};

// Meio, interseção e pé da perpendicular que sai de `from`, o mais perto do cursor dentro do raio.
std::optional<BarSnap> snapOnBars(const model::StructuralModel& m, const SnapView& view, QPointF cursor, double radius,
                                  const SnapChoice& choice, const std::optional<model::Point3>& from);

// Uma coordenada livre que quase coincide com a de um nó passa a ser a dele. `limit` é a folga de cada eixo, em
// metros: a grade, quando está mais perto, vence.
struct Alignment {
    model::Point3 point;
    std::array<std::optional<model::Point3>, 3> with;  // o nó que deu cada coordenada
    bool any() const { return with[0] || with[1] || with[2]; }
};
Alignment aligned(const model::StructuralModel& m, const SnapView& view, model::Point3 at, std::array<double, 3> limit,
                  const std::optional<model::Point3>& from);
}
