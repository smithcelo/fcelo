#pragma once
#include "core/model/StructuralModel.h"

#include <array>
#include <optional>
#include <string>
#include <vector>

// O pilar inteiro, do apoio ao topo: trechos por pavimento, seção que acompanha o trecho de baixo e
// um alinhamento só. Unidades SI.
namespace viga::building {

// Entre dois pisos. Um nó no meio da altura, sem viga nem laje, não separa trechos.
struct Stretch {
    double z0 = 0, z1 = 0;
    std::vector<model::ElementId> bars;  // de baixo para cima
};
struct ColumnLine {
    double x = 0, y = 0;
    std::vector<model::ElementId> bars;  // de baixo para cima
    std::vector<Stretch> stretches;
    const Stretch* at(double z) const;   // o trecho que passa nesta cota
};
// Um por prumada contínua, na ordem da barra mais baixa.
std::vector<ColumnLine> columnLines(const model::StructuralModel& m);

// Largura (b) e altura (h) da seção nos eixos locais da barra mais baixa; vazio se a forma não é um
// retângulo, um quadrado ou um círculo, ou está girada em relação a ela.
std::optional<std::array<double, 2>> sidesOf(const model::StructuralModel& m, const ColumnLine& line, model::ElementId bar);

// Depois de uma mudança: o trecho vinculado que não foi mexido fica com a seção do de baixo; o que
// foi mexido solta-se dali para cima, e os de cima passam a segui-lo. propagate = false só confere
// os vínculos, sem trocar seção nenhuma (soluções prontas, como a do estudo de custo).
struct Settled {
    int changed = 0;   // trechos que ganharam a seção do de baixo
    int released = 0;  // que deixaram de seguir
};
Settled settleColumns(const model::StructuralModel& before, model::StructuralModel& next, bool propagate = true);

// Liga ao de baixo as barras que já têm a mesma seção, a partir de uma delas: nada muda na estrutura.
int linkEqual(model::StructuralModel& m, const ColumnLine& line, std::size_t first = 1);
void unlink(model::StructuralModel& m, const ColumnLine& line);

// Alinhamento do pilar inteiro onde a seção muda. b e h: −1, 0 ou 1 nos eixos locais, como em
// BeamDetail. Fica no detalhamento do pilar, que é criado (ou juntado num só) se for preciso.
std::array<int, 2> alignment(const model::StructuralModel& m, const ColumnLine& line);
std::optional<std::string> align(model::StructuralModel& m, const ColumnLine& line, std::array<int, 2> faces);

// Do lado em planta (x para a direita, y para cima, −1 a 1) para as faces da seção, e de volta.
std::array<int, 2> facesFromPlan(const model::StructuralModel& m, const ColumnLine& line, std::array<int, 2> plan);
std::array<int, 2> planFromFaces(const model::StructuralModel& m, const ColumnLine& line, std::array<int, 2> faces);
}
