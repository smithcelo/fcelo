#pragma once
#include "core/solver/Options.h"

#include <array>
#include <map>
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

// Pilar que muda de seção com uma face alinhada: quanto o eixo de cada barra se afasta, em planta
// (X, Y), do prumo dos nós, que é o do trecho de baixo. Só as que se afastam.
std::map<int, std::array<double, 2>> columnShifts(const model::StructuralModel& m);

// O que muda nas pontas das barras por causa do tamanho dos nós.
struct BarEnds {
    // Trechos rígidos, no começo e no fim (m): do nó até 0,3 h dentro do nó, a partir da face
    // (NBR 6118, 14.6.2.1). h é a altura da própria barra.
    std::array<double, 2> rigid{};
    // Desvio do eixo na ponta de baixo, em planta, em relação à barra que vem de baixo.
    std::array<double, 2> jump{};
    bool jumpAtStart = true;
    bool jumps() const { return jump[0] != 0 || jump[1] != 0; }
};
// rigid: com os trechos rígidos; o desvio vale sempre.
std::map<int, BarEnds> barEnds(const model::StructuralModel& m, bool rigid);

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
