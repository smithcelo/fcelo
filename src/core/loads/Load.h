#pragma once
#include "core/model/Ids.h"

#include <vector>

namespace viga::model {

enum class LoadType { PointForce, PointMoment, Distributed };

// Trecho sobre um elemento: distâncias (m) desde o nó inicial. Carga pontual: a == b.
struct Segment {
    ElementId element = 0;
    double a = 0, b = 0;
    bool operator==(const Segment&) const = default;
};

// Sinais: força e taxa positivas para cima (+Y); momento positivo anti-horário.
// Unidades: N, N·m, N/m.
struct Load {
    int id = 0;
    LoadType type = LoadType::PointForce;
    double value = 0;
    NodeId node = 0;                 // carga pontual aplicada em um nó
    std::vector<Segment> segments;   // caso contrário, um trecho por elemento
    bool operator==(const Load&) const = default;
};
}
