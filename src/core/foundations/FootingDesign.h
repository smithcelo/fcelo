#pragma once
#include "core/model/StructuralModel.h"
#include "core/results/Results.h"
#include "core/results/Results3d.h"

#include <array>
#include <map>
#include <optional>
#include <string>
#include <vector>

// Sapatas isoladas rígidas: tensões no solo e área comprimida (NBR 6122:2019) e
// dimensionamento do concreto (NBR 6118:2023, 22.6). Unidades SI.
namespace viga::foundations {

// Solo elástico que não traciona: a tensão varia num plano e é zero onde
// descolaria. ex e ey são a posição da resultante a partir do centro da base.
struct Contact {
    double peak = 0, lowest = 0;  // tensões nos cantos (lowest = 0 se descola)
    double share = 1;             // área comprimida / área total
    std::array<double, 3> plane{};  // σ = c + kx·x + ky·y, onde positivo
};
// Vazio se a resultante cai fora da base: a sapata tomba.
std::optional<Contact> contact(double a, double b, double n, double ex, double ey);

// Reações no apoio (sobre a estrutura), na ordem FX FY FZ MX MY MZ.
struct Case {
    std::string name;
    std::array<double, 6> reaction{};
};
std::array<double, 6> reactionAt(const solver::Results& r, model::NodeId node);
std::array<double, 6> reactionAt(const solver::Results3d& r, model::NodeId node);

struct Loads {
    std::vector<Case> soil;      // de serviço: comparadas com a tensão admissível
    std::vector<Case> ultimate;  // de cálculo: concreto e armadura
    double starter = 0;          // bitola do arranque do pilar; 0 = pilar ainda não detalhado
};

struct Direction {
    double arm = 0;        // balanço até a seção S1, a 0,15 do lado do pilar para dentro da face
    double md = 0;         // momento de cálculo em S1 (N·m, na largura toda)
    std::string worst;     // combinação
    double d = 0;
    double required = 0, minimum = 0, provided = 0;  // m²
    int bars = 0;
    double diameter = 0, spacing = 0, length = 0;    // length com os ganchos
    double mass = 0;       // kg
};

struct FootingDesign {
    int id = 0;
    model::NodeId node = 0;
    std::vector<std::string> errors;    // não foi calculada
    std::vector<std::string> failures;  // calculada, mas não passa
    std::vector<std::string> notes;
    model::ElementId column = 0;
    double ap = 0, bp = 0;              // pilar em X e em Y
    double fck = 0;
    double self = 0, backfill = 0;      // N: concreto e aterro
    // Solo, na pior combinação de serviço.
    double n = 0, ex = 0, ey = 0;       // N na base, com peso próprio e aterro
    double peak = 0, lowest = 0;        // Pa
    std::string soilCase;
    double share = 1;                   // menor área comprimida em serviço
    double sliding = 0;                 // menor segurança ao deslizamento; 0 = sem força horizontal
    double shareUltimate = 1;
    // Concreto.
    double rigidity = 0;                // altura mínima para ser rígida
    double anchorage = 0;               // lb do arranque
    double starter = 0;                 // bitola considerada
    std::array<Direction, 2> steel;     // barras paralelas a X e a Y
    double tau = 0, tauAxial = 0, tauLimit = 0;  // compressão diagonal no contorno do pilar
    std::string tauCase;
    double volume = 0, steelMass = 0;
    // Recalque pelo coeficiente de reação, em cada caso de serviço, na ordem de Loads::soil:
    // só a carga do pilar, que o peso da sapata troca com o do solo escavado.
    std::vector<double> settlements;
    double settlement = 0;              // o maior; 0 = sem coeficiente de reação
    std::string settlementCase;
    bool ok() const { return errors.empty() && failures.empty(); }
    double worst(double soilLimit) const;  // maior aproveitamento (solo e diagonal)
};

// Recalque diferencial entre duas sapatas, dividido pela distância entre elas.
struct Distortion {
    int first = 0, second = 0;
    double difference = 0, distance = 0;
    double value() const { return distance > 0 ? difference / distance : 0; }
};
// Acima de 1/500 há risco de fissura nas paredes, e de 1/150, de dano à estrutura (valores
// clássicos de Skempton e MacDonald e de Bjerrum).
inline constexpr double kCrackingDistortion = 1.0 / 500, kDamageDistortion = 1.0 / 150;
// O pior par de cada sapata com recalque calculado. As sapatas têm os mesmos casos.
std::map<int, Distortion> distortions(const model::StructuralModel& m, const std::map<int, FootingDesign>& designs);
// Estimativa grosseira do coeficiente de reação pela tensão admissível, kv = 120 σadm
// (Bowles: 25 mm na ruptura, com segurança 3). Não substitui o relatório geotécnico.
double estimatedSubgrade(double soil);

// Motivo que impede a sapata no nó; vazio se ela é possível. Devolve o pilar.
std::string checkNode(const model::StructuralModel& m, model::NodeId node, model::ElementId* column = nullptr);
// Nós com apoio em que uma sapata é possível e ainda não existe.
std::vector<model::NodeId> freeNodes(const model::StructuralModel& m);

FootingDesign designFooting(const model::StructuralModel& m, const model::Footing& footing, const Loads& loads);
// Lados (múltiplos de 5 cm, balanços iguais) e altura que atendem. Vazio, com o
// motivo em error, se não houver solução até 8 m.
std::optional<model::Footing> sizeFooting(const model::StructuralModel& m, model::Footing footing,
                                          const Loads& loads, std::string* error = nullptr);
// Sapatas que se sobrepõem a esta, em planta.
std::vector<int> overlapping(const model::StructuralModel& m, const model::Footing& footing);
}
