#pragma once
#include "core/concrete/Column.h"
#include "core/concrete/Design.h"
#include "core/drawing/Drawing.h"

#include <map>
#include <string>

// Desenho das ligações, em 1:25 numa prancha 1:50: o nó da viga com o que a segura, em corte e em
// planta, e a passagem de um lance de pilar ao de cima. Unidades das pranchas.
namespace viga::drawing {

struct NodeData {
    const model::StructuralModel* model = nullptr;
    const std::map<int, concrete::Design>* beams = nullptr;
    const std::map<int, concrete::ColumnDesign>* columns = nullptr;
};

// O nó no apoio "support" (índice em Design::holders) da viga detalhada em "beam". Vazio se o apoio
// não tem peça.
Drawing nodeDrawing(const NodeData& data, int beam, std::size_t support);
// "V1 no P3" ou "V5 na V2".
std::string nodeName(const NodeData& data, int beam, std::size_t support);
// A passagem: elevação nas duas direções, as seções sobrepostas e o que cada barra faz.
Drawing transitionDrawing(const concrete::ColumnDesign& column, const concrete::Transition& transition);
}
