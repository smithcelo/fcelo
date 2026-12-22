#pragma once
#include "core/model/Ids.h"

#include <optional>
#include <vector>

namespace viga::model {

enum class LoadType { PointForce, PointMoment, Distributed };

// Direção de forças e cargas distribuídas. Y e X são globais; Local é
// perpendicular à barra; ProjectedY é vertical por metro de projeção horizontal.
enum class LoadDirection { Y, X, Local, ProjectedY };

// Trecho sobre um elemento: distâncias (m) desde o nó inicial. Carga pontual: a == b.
struct Segment {
    ElementId element = 0;
    double a = 0, b = 0;
    bool operator==(const Segment&) const = default;
};

// Sinais: positivo no sentido do eixo escolhido; momento positivo anti-horário.
// Unidades: N, N·m, N/m.
struct Load {
    int id = 0;
    LoadType type = LoadType::PointForce;
    double value = 0;                // intensidade no início, se distribuída
    NodeId node = 0;                 // carga pontual aplicada em um nó
    std::vector<Segment> segments;   // caso contrário, um trecho por elemento
    LoadDirection direction = LoadDirection::Y;
    std::optional<double> valueEnd;  // intensidade no fim; vazio: uniforme
    double offset = 0;               // excentricidade da força (m), para +y local
    double endValue() const { return valueEnd.value_or(value); }
    bool operator==(const Load&) const = default;
};
}
