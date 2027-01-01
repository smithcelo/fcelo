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
using Bracing = std::map<model::ElementId, std::vector<AroundX>>;
Bracing bracingOf(const model::StructuralModel& m);

// O que a diagonal esticada puxa a mais o pé em que chega, na horizontal (N); na vertical, o pilar equilibra. Conta também a que
// chega ao topo de um pedestal de concreto de até 1 m em cima do nó.
model::Point3 addedPull(const model::StructuralModel& m, model::NodeId node, const std::function<double(model::ElementId)>& axial);

// Compressão a somar na peça (N, ≥ 0), dada a normal de cada trecho das diagonais (> 0 traciona).
double addedPush(const Bracing& bracing, model::ElementId bar, const std::function<double(model::ElementId)>& axial);
}
