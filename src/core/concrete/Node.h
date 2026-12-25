#pragma once
#include "core/concrete/Column.h"
#include "core/concrete/Design.h"

#include <map>
#include <string>
#include <vector>

// Encontro das barras no nó: as da viga precisam passar entre as do pilar que a segura.
// Unidades SI.
namespace viga::concrete {

struct NodeCheck {
    int beam = 0;             // detalhamento da viga
    std::size_t support = 0;  // índice em Design::holders
    int column = 0;           // detalhamento do pilar; 0: não detalhado
    bool passes = true;
    std::string problem;      // com o que fazer; vazio se passam
};

// Uma barra do pilar no nó, em planta, a partir do prumo dos nós.
struct ColumnBar {
    double x = 0, y = 0, diameter = 0;
    BarFate fate = BarFate::Straight;
    bool starter = false;     // arranque
};
// As barras do pilar na altura da viga: as do lance que chega por baixo (ou do de cima, se não há
// outro) e os arranques. Vazio se o pilar não atende ou não passa ali.
std::vector<ColumnBar> columnBarsAt(const model::StructuralModel& m, const ColumnDesign& column, model::ElementId element);

std::vector<NodeCheck> checkNodes(const model::StructuralModel& m, const std::map<int, Design>& beams,
                                  const std::map<int, ColumnDesign>& columns);
}
