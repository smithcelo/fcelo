#pragma once
#include "core/solver/Solver.h"

#include <array>
#include <optional>
#include <set>
#include <string>
#include <vector>

// Combinações de ações (NBR 8681:2003 e NBR 6118:2023, item 11.8) e envoltória
// dos esforços. Cada combinação é calculada inteira, com as cargas já
// multiplicadas: assim a 2ª ordem também sai certa. Unidades SI.
namespace viga::solver {

// Characteristic: a soma permanente + acidental, sem coeficientes nem vento, que
// a tela mostra primeiro.
enum class LimitState { Characteristic, Ultimate, QuasiPermanent, Frequent, Rare };

using ActionFactors = std::array<double, model::kActions>;

struct Combination {
    LimitState state = LimitState::Ultimate;
    int number = 0;        // dentro do seu estado limite, a partir de 1
    ActionFactors factors{};
    double temperature = 0;  // fator do aquecimento (+) ou do resfriamento (−)
    double shrinkage = 0;    // fator da retração
    int pattern = 0;       // 0 = sobrecarga em tudo; senão, Combined::patterns[pattern − 1]
    std::string arrangement;  // o nome do arranjo
    bool imposed() const { return temperature != 0 || shrinkage != 0; }
    Strain strain(const StrainOptions& o) const;  // o alongamento que ela impõe
    std::string name() const;     // "ELU 3", "ELS-QP 1"...
    std::string formula() const;  // "1,4 G + 1,4 Q + 0,84 W+X"
};

// "G", "Q", "W+X"... e o nome por extenso.
const char* actionSymbol(model::Action action);
const char* actionName(model::Action action);

// Quais ações têm alguma carga diferente de zero.
std::array<bool, model::kActions> actionsIn(const model::StructuralModel& m);

// Arranjo da sobrecarga: as cargas acidentais que ficam de fora.
struct Pattern {
    std::string name;
    std::set<int> unloaded;  // números das cargas
};

struct Expanded;  // core/solver/Expanded.h
// Vãos alternados e vãos vizinhos, em cada direção, pelos eixos dos pilares.
std::vector<Pattern> patternsFor(const model::StructuralModel& original, const Expanded& expanded);

// As combinações que essas ações pedem, sem repetição. Os arranjos entram nas
// últimas sem vento. Com temperatura e retração, cada última se repete com o piso encurtando
// (retração e resfriamento) e alongando (aquecimento), depois de todas as outras.
std::vector<Combination> combinationsFor(const std::array<bool, model::kActions>& present,
                                         const CombinationOptions& options,
                                         const std::vector<Pattern>& patterns = {},
                                         const StrainOptions& strain = {});
// Lajes em que a NBR 6118 (14.6.6.3) não dispensa a alternância: sobrecarga acima de
// 5 kN/m² ou de metade da carga total.
std::vector<int> needAlternation(const model::StructuralModel& m, bool selfWeight);

// Deslocamento horizontal só do vento, na combinação frequente (NBR 6118, tabela
// 13.3): H/1700 no topo e Hi/850 entre pavimentos.
struct WindDrift {
    model::Action action = model::Action::WindXPlus;
    bool steel = false;     // pilares de aço: vento característico, H/300 em um pavimento, H/400 e Hi/500 em mais (NBR 8800)
    double height = 0, top = 0, topLimit = 0;       // m
    double storey = 0, storeyLimit = 0, z = 0;      // o pavimento mais crítico e sua cota
    double ratio() const;                           // maior das duas razões
};

// Envoltória das combinações últimas. Os índices apontam para Combined::list.
inline constexpr int kEnvelopeSamples = 17;
struct Envelope {
    struct Limit {
        double value = 0, at = 0;  // at: m a partir do nó inicial da barra
        int combination = 0;
    };
    struct Bar {
        model::ElementId element = 0;
        std::array<Limit, kEfforts> max, min;  // na ordem de Effort
    };
    struct Support {
        model::NodeId node = 0;
        std::array<bool, 6> restrained{};
        std::array<Limit, 6> max, min;         // na ordem de kForceNames
    };
    std::vector<Bar> bars;                     // em ordem de elemento
    std::vector<Support> supports;             // em ordem de nó
    // Valores ao longo de cada trecho dos resultados característicos (mesma
    // ordem de pieces), em pontos igualmente espaçados. Vazio se não houver.
    using Samples = std::array<std::array<double, kEnvelopeSamples>, kEfforts>;
    std::vector<Samples> high, low;
};

struct Combined {
    Combination base;            // o que "characteristic" soma
    Analysis characteristic;     // também guarda os avisos de tensão e flecha de todas
    std::vector<Combination> list;
    std::vector<Pattern> patterns;
    std::vector<Analysis> analyses;        // uma por combinação
    std::vector<std::string> failures;     // combinações sem resultado, com o motivo
    Envelope envelope;
    std::vector<WindDrift> drift;
    bool solved() const { return characteristic.results || characteristic.spatial; }
    std::vector<int> ultimate() const;     // índices das combinações últimas
};

// Só o deslocamento do vento, sem as combinações últimas: para escolher perfis pelo limite de serviço.
std::vector<WindDrift> windDrift(const model::StructuralModel& model, const Options& options);
Combined analyzeCombinations(const model::StructuralModel& model, const Options& options);
}
