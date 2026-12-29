#pragma once
#include "core/concrete/Column.h"
#include "core/concrete/Design.h"
#include "core/foundations/RaftDesign.h"
#include "core/model/StructuralModel.h"
#include "core/results/Results.h"
#include "core/results/Results3d.h"

#include <array>
#include <map>
#include <optional>
#include <string>
#include <vector>

// Fundações: sapatas isoladas, de divisa e associadas (tensões no solo e área comprimida pela
// NBR 6122:2019, concreto pela NBR 6118:2023, 22.6), blocos sobre estacas (bielas de Blévot), e
// sapatas corridas e radiers sobre base elástica (Elastic.h).
// Unidades SI.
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
    // O outro pilar da sapata associada ou o interno da viga de equilíbrio, nos mesmos casos.
    std::vector<Case> partnerSoil, partnerUltimate;
    double partnerStarter = 0;
    // Os outros pilares da sapata corrida ou do radier, na ordem de Footing::others.
    struct Other {
        std::vector<Case> soil, ultimate;
        double starter = 0;
    };
    std::vector<Other> others;
    // Casos a mais, com o alívio ou o acréscimo de uma viga de equilíbrio que chega aqui.
    std::vector<Case> extraSoil, extraUltimate;
};

// Barra de um bloco sobre estacas. side0 e side1: lados de um estribo fechado.
enum class CapUse { Tie, Top, Mesh, Skin, Stirrup };
struct CapBar {
    CapUse use = CapUse::Tie;
    int quantity = 0;
    double diameter = 0, spacing = 0, length = 0;  // length com os ganchos
    double straight = 0, hook = 0, side0 = 0, side1 = 0;
    std::string place;  // onde vai: "sobre as estacas, paralelas a X"
    double mass() const;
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

// As barras de espera de um pilar.
struct ColumnStarter {
    model::NodeId node = 0;
    model::ElementId column = 0;
    int bars = 0;
    double diameter = 0;
    double down = 0, leg = 0, up = 0;   // do topo da fundação ao pé; o pé; o traspasse
    bool pulled = false;                // há combinação que traciona o pé do pilar
    int stirrups = 0;                   // dentro da fundação, iguais aos do pilar
    double phiStirrup = 0, spacing = 0;
    std::vector<concrete::StirrupLoop> loops;
    std::vector<std::array<double, 2>> places;  // das barras, em planta, a partir do nó da fundação
    double length() const { return down + leg + up; }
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
    double reach = 0;                   // altura em que os arranques ancoram
    std::vector<ColumnStarter> starters;  // só com o pilar detalhado (Starters.h)
    double starterMass = 0;             // kg, com os estribos de dentro da fundação; fora de steelMass
    std::array<Direction, 2> steel;     // barras paralelas a X e a Y
    double tau = 0, tauAxial = 0, tauLimit = 0;  // compressão diagonal no contorno do pilar
    std::string tauCase;
    double volume = 0, steelMass = 0;
    double edge = 0;                    // altura na borda; menor que h na sapata inclinada
    // Recalque pelo coeficiente de reação, em cada caso de serviço, na ordem de Loads::soil:
    // só a carga do pilar, que o peso da sapata troca com o do solo escavado.
    std::vector<double> settlements;
    double settlement = 0;              // o maior; 0 = sem coeficiente de reação
    std::string settlementCase;
    bool ok() const { return errors.empty() && failures.empty(); }
    double worst(double soilLimit) const;  // maior aproveitamento (solo e diagonal)

    model::FootingKind kind = model::FootingKind::Isolated;
    // Deslizamento em cada caso de Loads::soil: peso total e força horizontal, para somar as
    // fundações ligadas por vigas baldrame.
    std::vector<std::array<double, 3>> sliders;
    std::string slidingFailure;         // o texto que está em failures, se escorrega sozinha
    // Divisa e associada.
    model::ElementId partner = 0;       // o outro pilar
    double ap2 = 0, bp2 = 0;
    std::vector<double> lifts;          // R1 − N1 em cada caso de serviço: alivia o pilar interno
    std::vector<double> liftsUltimate;
    double reaction = 0, lift = 0;      // R1 e R1 − N1 do caso que manda no solo
    concrete::Params beamParams;
    std::optional<concrete::Design> beam;
    double beamStart = 0;               // do nó ao começo da viga, no sentido do outro pilar
    // Bloco sobre estacas.
    double pilePeak = 0, pileLowest = 0;           // serviço, com o peso do bloco
    double pileUltimate = 0;                       // de cálculo, sem o peso
    double depth = 0, leastDepth = 0, mostDepth = 0;  // d e os limites pelas bielas de 45° a 55°
    double strutColumn = 0, strutPile = 0, limitColumn = 0, limitPile = 0;  // Pa
    double tie = 0, tieSteel = 0;                  // força e As por lado (ou na faixa)
    // Sapata corrida e radier: coeficiente de reação usado (estimado, se não foi informado) e o pior
    // par de pilares: diferença de recalque e distância.
    double subgrade = 0;
    bool guessed = false;
    std::array<model::ElementId, 2> pair{};
    double difference = 0, apart = 0;
    std::vector<double> sunk;                      // o maior recalque em cada pilar, na ordem de Layout
    std::vector<std::array<double, 3>> profile;    // corrida: posição a partir do nó, maior tensão e recalque
    std::optional<RaftDesign> raft;
    std::vector<CapBar> bars;
};

// Geometria em planta, com a origem no nó: vale com ou sem cálculo.
struct Layout {
    std::string error;
    model::ElementId column = 0, partner = 0;
    double ap = 0, bp = 0, ap2 = 0, bp2 = 0;       // pilares, em X e Y
    double cx = 0, cy = 0;                         // centro
    std::vector<std::array<double, 2>> outline;    // contorno, anti-horário
    std::vector<std::array<double, 2>> piles;
    double area = 0, volume = 0;
    double height = 0;                             // do topo à base
    double edge = 0;                               // altura na borda; menor que height só na inclinada
    double topA = 0, topB = 0;                     // na inclinada, a mesa plana em volta do pilar
    // Viga de equilíbrio ou de rigidez: do começo ao fim, no sentido do outro pilar.
    bool beam = false, alongX = true;
    double sign = 1, distance = 0, from = 0, to = 0;
    // Sapata corrida e radier: todos os pilares, com o do nó primeiro.
    struct Pillar {
        model::NodeId node = 0;
        model::ElementId column = 0;
        double x = 0, y = 0, ap = 0, bp = 0;
        bool round = false;
    };
    std::vector<Pillar> pillars;
};
Layout layoutOf(const model::StructuralModel& m, const model::Footing& f);
// Sapata isolada inclinada: altura na borda, mesa e volume. Borda de pelo menos h/3, 15 cm e o que os
// ganchos de φ 10 pedem; rampa de até 30°, para dispensar fôrma em cima; mesa 5 cm além do pilar
// (Bastos, UNESP: 3 cm no mínimo). Sem espaço para a rampa, a altura fica constante.
struct Taper {
    double edge = 0, topA = 0, topB = 0, volume = 0;
    bool sloped = false;
};
Taper taperOf(const model::Footing& f, double ap, double bp);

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
// "S3" nas sapatas, "B3" nos blocos sobre estacas, "R3" nos radiers.
std::string nameOf(const model::Footing& f);
// O apoio de pilar mais próximo, alinhado com o nó, andando em X (alongX) ou Y no sentido sign.
model::NodeId alignedColumn(const model::StructuralModel& m, model::NodeId node, bool alongX, int sign);
// O que cada sapata de divisa tira do pilar interno, nos casos de serviço e nos últimos.
std::array<std::vector<double>, 2> strapLifts(const model::StructuralModel& m, const model::Footing& f, const Loads& loads);
// Uma viga baldrame liga os nós: o deslizamento passa a ser verificado no conjunto.
void shareSliding(const model::StructuralModel& m, std::map<int, FootingDesign>& designs);

// Vigas baldrame: os vãos entre fundações vizinhas, alinhadas em X ou em Y, que ainda não têm
// viga. nodes vazio: todas.
std::vector<std::array<model::NodeId, 2>> groundSpans(const model::StructuralModel& m, const std::vector<model::NodeId>& nodes);
}
