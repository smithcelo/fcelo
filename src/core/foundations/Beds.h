#pragma once
#include "core/model/StructuralModel.h"

#include <vector>

// Radier e sapata corrida vistos pelo prédio: um corpo elástico sobre o solo que liga os pés dos
// pilares. O recalque de um puxa o dos vizinhos.
namespace viga::foundations {

struct Bed {
    int footing = 0;
    bool guessed = false;                // kv estimado pela tensão admissível
    std::vector<model::NodeId> nodes;    // pés dos pilares
    // Em cada nó, nesta ordem: recalque w (para baixo) e inclinações dw/dX e dw/dY, para a força n
    // (para baixo) e os momentos n·x e n·y. Simétrica, 3 × nós, linha a linha. O solo conta como
    // colado: onde a base descolaria, a conta da fundação avisa.
    std::vector<double> flexibility;
    bool operator==(const Bed&) const = default;
};
// Fundação com erro de geometria fica de fora: os apoios dela continuam sem ceder.
std::vector<Bed> bedsOf(const model::StructuralModel& m);

// Rigidez só dos graus que o apoio trava: use[k] para cada linha de flexibility. Vazio se não inverte.
std::vector<double> bedStiffness(const Bed& bed, const std::vector<bool>& use);
}
