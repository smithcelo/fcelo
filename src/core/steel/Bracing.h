#pragma once
#include "core/model/StructuralModel.h"

#include <array>
#include <functional>
#include <map>
#include <vector>

// Contravento em X que só trabalha à tração. A análise divide a força entre as duas diagonais; com a comprimida fora, a outra
// leva o dobro e as peças do quadro em volta (terças, escoras, banzos e pilares) ganham compressão.
namespace viga::metal {

struct AroundX {
    std::array<std::vector<model::ElementId>, 2> ties;  // os trechos de cada diagonal
    double share = 0;                                   // cosseno entre a diagonal e a peça
};
// Por peça em volta de um X; vazio se o modelo não tem nenhum.
struct Bracing : std::map<model::ElementId, std::vector<AroundX>> {
    // Escoras entre pilares: o trecho de pilar debaixo de cada nó que a barra segura, daqui até o contravento mais próximo. Segurar um
    // pilar comprimido custa 1% da força dele (contenção de nó, AISC 360, apêndice 6), e a escora soma a de todos os que dependem dela.
    std::map<model::ElementId, std::vector<model::ElementId>> held;
};
Bracing bracingOf(const model::StructuralModel& m);

// O que a diagonal esticada puxa a mais o pé em que chega, na horizontal (N); na vertical, o pilar equilibra. Conta também a que
// chega ao topo de um pedestal de concreto de até 1 m em cima do nó.
model::Point3 addedPull(const model::StructuralModel& m, model::NodeId node, const std::function<double(model::ElementId)>& axial);

// Compressão a somar na peça (N), dada a normal de cada barra (> 0 traciona). Na escora, a força de segurar os pilares vai para o lado
// que piora: negativa quando a barra está tracionada.
double addedPush(const Bracing& bracing, model::ElementId bar, const std::function<double(model::ElementId)>& axial);
}
