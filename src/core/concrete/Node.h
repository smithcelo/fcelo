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
    Face face = Face::Bottom; // onde não passam, e quantas por camada passariam
    int room = 0;
};

// Cortante horizontal no nó, pelo critério do ACI 318 (15.4) para estruturas sem exigência sísmica: a
// NBR 6118 não traz um. Desprezar o cortante do pilar, que alivia, fica a favor da segurança.
struct JointShear {
    int beam = 0;
    std::size_t support = 0;
    model::ElementId column = 0;
    double force = 0;       // Vj, de cálculo (N)
    double resistance = 0;  // 0,75 · γ · 0,083 √fck · Aj (N)
    double factor = 0;      // γ: 24, 20, 15 ou 12
    double area = 0;        // Aj (m²)
    bool ok() const { return force <= resistance * (1 + 1e-6); }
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

// De uma viga só, que pode ainda não estar gravada.
std::vector<NodeCheck> checkNodes(const model::StructuralModel& m, const BeamDetail& detail, const Design& design,
                                  const std::map<int, ColumnDesign>& columns);
std::vector<JointShear> jointShears(const model::StructuralModel& m, const BeamDetail& detail, const Design& design);
std::vector<NodeCheck> checkNodes(const model::StructuralModel& m, const std::map<int, Design>& beams,
                                  const std::map<int, ColumnDesign>& columns);
}
