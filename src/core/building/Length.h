#pragma once
#include "core/model/StructuralModel.h"

// Comprimento do prédio sem junta. Acima de 30 m, a temperatura e a retração não podem ser esquecidas:
// a NBR 6118 de 1980 dispensava a conta só até aí (3.1.1.4), e as edições novas não dispensam.
namespace viga::building {

inline constexpr double kJointFree = 30.0;  // m

struct LongFloor {
    double length = 0;  // m
    int axis = 0;       // 0 = X, 1 = Y
    double z = 0;       // cota do piso
};
// O maior comprimento de um piso ligado por vigas ou lajes de concreto.
LongFloor longestFloor(const model::StructuralModel& m);
}
