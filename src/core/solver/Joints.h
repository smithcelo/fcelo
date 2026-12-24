#pragma once
#include "core/solver/Options.h"

#include <string>
#include <vector>

namespace viga::model {
class StructuralModel;
}

// Hipóteses de rigidez que mudam a repartição dos momentos no prédio todo.
namespace viga::solver {

// Ligações viga-pilar flexibilizadas: na ponta em que uma linha de vigas termina num
// pilar, o giro relativo passa por uma mola k = 4 E I / ℓ do pilar, dividida por
// options.jointReduction. O I do pilar é o do plano da viga, com a largura limitada a 1,5
// vez a da viga. Vigas que continuam do outro lado do pilar seguem contínuas entre si.
// Ligação já definida na barra (mola, rótula) não muda. Devolve quantas pontas receberam
// mola. Quem chama passa uma cópia: o modelo do usuário não é alterado.
int softenJoints(model::StructuralModel& m, const Options& options);

// Rigidez à torção das vigas fissuradas em grelhas e pórticos espaciais (NBR 6118, 14.6.6.2).
inline constexpr double kReducedTorsion = 0.15;
// Torção de compatibilidade desprezada no ELU (17.5.1.2): rigidez quase nula.
inline constexpr double kNeglectedTorsion = 0.01;

// Ensaio com a rigidez à torção quase nula, para separar a torção de compatibilidade (cai
// com a rigidez) da de equilíbrio (não cai: a estrutura depende dela).
struct TorsionTrial {
    std::vector<std::string> errors;
    std::vector<int> needed;  // vigas em que mais da metade da torção permanece
    double sway = 1;          // maior deslocamento, sem torção / com torção
    bool ok() const { return errors.empty(); }
    bool compatible() const { return ok() && needed.empty(); }
};
TorsionTrial tryWithoutTorsion(const model::StructuralModel& m, const Options& options);
}
