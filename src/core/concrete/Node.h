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

// ---- o nó inteiro
// Uma camada de barras de uma viga no nó. Alturas do centro, medidas do piso (negativo: abaixo dele).
struct StackLayer {
    int beam = 0;             // detalhamento
    Face face = Face::Top;
    int layer = 1, count = 0;
    double diameter = 0;
    double assumed = 0;       // como o cálculo da viga considerou
    double placed = 0;        // onde ela cabe, com as da outra viga no caminho
};
// Uma face de uma viga cujas barras não couberam onde o cálculo as pôs.
struct Settle {
    int beam = 0;
    Face face = Face::Top;
    double extra = 0;         // quanto o centro das barras se afasta a mais da face (m)
    double x = 0;             // o nó, ao longo da viga
    model::ElementId against = 0;  // barra da outra viga
    double before = 0, after = 0;  // momento atuante / resistente junto do nó
    bool ok() const { return after <= 1 + 1e-6; }
};
struct NodeStack {
    model::NodeId node = 0;
    std::vector<StackLayer> layers;
    std::vector<Settle> settles;
};
// Empilha as barras das vigas que se cruzam no nó, da face para dentro: as de uma direção se apoiam nas da
// outra. Sem duas direções detalhadas, layers fica vazio. draft e own: uma viga que ainda não está em beams,
// ou que vale no lugar da gravada.
NodeStack nodeStack(const model::StructuralModel& m, model::NodeId node, const std::map<int, Design>& beams,
                    const BeamDetail* draft = nullptr, const Design* own = nullptr);
// Todos os nós com vigas detalhadas que se cruzam.
std::vector<NodeStack> nodeStacks(const model::StructuralModel& m, const std::map<int, Design>& beams);

// As barras do nó no espaço, para desenhar. Origem no nó, com z a partir do piso.
struct CageBar {
    enum class Kind { Column, Starter, Tie, Top, Bottom, Stirrup, Hairpin };
    Kind kind = Kind::Column;
    int beam = 0;             // 0: do pilar
    double diameter = 0;
    std::vector<std::array<double, 3>> points;
    bool closed = false;
};
struct NodeCage {
    std::vector<CageBar> bars;
    std::vector<std::vector<std::array<double, 3>>> concrete;  // arestas das peças
};
NodeCage nodeCage(const model::StructuralModel& m, model::NodeId node, const std::map<int, Design>& beams,
                  const std::map<int, ColumnDesign>& columns);

// De uma viga só, que pode ainda não estar gravada.
std::vector<NodeCheck> checkNodes(const model::StructuralModel& m, const BeamDetail& detail, const Design& design,
                                  const std::map<int, ColumnDesign>& columns);
std::vector<JointShear> jointShears(const model::StructuralModel& m, const BeamDetail& detail, const Design& design);
std::vector<NodeCheck> checkNodes(const model::StructuralModel& m, const std::map<int, Design>& beams,
                                  const std::map<int, ColumnDesign>& columns);
}
