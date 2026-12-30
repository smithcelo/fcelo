#pragma once
#include "core/concrete/Params.h"
#include "core/concrete/Service.h"
#include "core/concrete/Supports.h"
#include "core/model/StructuralModel.h"
#include "core/results/Results.h"
#include "core/results/Results3d.h"

#include <array>
#include <string>
#include <vector>

// Detalhamento de vigas de concreto armado (seção retangular, T e T invertido):
// armadura longitudinal escalonada, estribos, torção, e momento, cortante e
// torção resistentes em cada ponto. Cada barra tem posição na seção; across é
// medido da face esquerda do retângulo que envolve a seção (bf nas seções T).
// x é a distância (m) desde a primeira extremidade da viga. Unidades SI.
namespace viga::concrete {

// Skin: nas laterais da alma (pele e torção). Flange: construtivas nas pontas da mesa.
enum class Face { Bottom = 0, Top = 1, Skin = 2, Flange = 3 };

struct Bar {
    Face face = Face::Bottom;
    double diameter = 0;
    // Extremidades da barra; fora de 0 a length quando ela entra no apoio extremo.
    double x0 = 0, x1 = 0;
    double effective0 = 0, effective1 = 0;  // trecho em que está ancorada
    double across = 0;                  // centro, medido da face esquerda da seção
    double height = 0;                  // centro, medido do fundo
    int layer = 1;
    bool hook0 = false, hook1 = false;
    double leg0 = 0, leg1 = 0;          // comprimento dobrado em cada gancho
    int position = 0;                   // N1, N2... na relação de barras
    bool hanger = false;                // porta-estribo
    double length() const;              // comprimento de corte, com os ganchos
};

// Linha da relação de aço.
struct Position {
    int number = 0;
    Face face = Face::Bottom;
    double diameter = 0;
    int quantity = 0;
    double x0 = 0, x1 = 0, length = 0;  // comprimento de cada barra, com ganchos
    double mass = 0;                    // kg, todas as barras
    bool hanger = false;                // porta-estribos
    double leg0 = 0, leg1 = 0;          // ganchos
};

struct StirrupZone {
    double x0 = 0, x1 = 0, spacing = 0;
};

// Esforços e resistências em um ponto. md e vd são os de cálculo (γf aplicado).
struct Station {
    double x = 0;
    // Com o sinal do diagrama. Com várias combinações, md e vd são os que mais
    // solicitam a armadura do ponto; Max e Min, a envoltória.
    double md = 0, vd = 0, nd = 0;
    double mdMax = 0, mdMin = 0, vdMax = 0, vdMin = 0;
    int momentCase = 0, shearCase = 0;  // índices em Design::cases
    double requiredBottom = 0, requiredTop = 0;  // m², já com a decalagem
    double steelBottom = 0, steelTop = 0;        // m² ancorados
    double mrdPositive = 0, mrdNegative = 0;     // N·m
    double vrd = 0;
    double spacing = 0;                          // estribos
    double td = 0, trd = 0;                      // torção (0 = não dimensionada aqui)
    // Flexão composta (normal alta ou momento lateral): atuante/resistente para
    // (nd, md, myd) juntos; -1 quando vale a flexão simples.
    double myd = 0, combined = -1;
    double torsionBottom = 0, torsionTop = 0;    // m² das faces reservados à torção
    double pressedBottom = 0, pressedTop = 0;    // m² pedidos como armadura comprimida
    double torsionRatio() const { return trd > 0 ? (td < 0 ? -td : td) / trd : 0; }
    bool torsionUnresisted() const { return trd <= 0 && (td > 500 || td < -500); }
    double momentRatio() const;
    // Há esforço e nenhuma armadura que o resista: a razão não existe e o ponto
    // nunca pode aparecer como seguro.
    bool momentUnresisted() const;
    bool shearUnresisted() const { return vrd <= 0 && (vd > 500 || vd < -500); }
    double shearRatio() const { return vrd > 0 ? (vd < 0 ? -vd : vd) / vrd : 0; }
};

// Uma bitola possível para uma das armaduras.
struct Option {
    double diameter = 0;
    double thin = 0;            // segunda bitola, mais fina; 0 = uma só
    int bars = 0, layers = 0;   // no ponto mais armado
    double area = 0;            // m² no ponto mais armado
    double mass = 0;            // kg de aço com o escalonamento
    double spacing = 0;         // estribos: menor espaçamento (m)
    bool feasible = false;
    std::string reason;         // por que não serve
};

// Armadura de ligação entre a mesa e a alma (NBR 6118, 18.3.7): barras retas
// transversais, com ganchos, atravessando a mesa.
struct FlangeSteel {
    double diameter = 0, spacing = 0, length = 0, mass = 0;
    int count = 0;
    double required = 0;  // m²/m por lado, no ponto mais solicitado
};

// Armadura de suspensão (NBR 6118, 18.3.6): estribos a mais no cruzamento, que levam ao
// topo desta viga a carga das vigas que se apoiam nela.
struct Hanging {
    double x = 0;
    std::vector<model::ElementId> carried;  // as que chegam ao nó
    double force = 0;       // N, de cálculo
    std::string name;       // combinação
    double ratio = 1;       // altura da apoiada / desta, até 1 (topos no mesmo nível)
    double below = 0;       // quanto o fundo da apoiada passa do fundo desta (m)
    double area = 0;        // m²
    double x0 = 0, x1 = 0;  // onde ficam: h/2 para cada lado
    int count = 0;          // estribos a mais, da mesma bitola e ramos
};

// Ancoragem das barras na ponta da viga, dentro do apoio extremo (NBR 6118, 18.3.2.4 e 9.4.2).
struct EndAnchor {
    double x = 0;
    bool top = false;
    SupportKind support = SupportKind::Point;
    model::ElementId element = 0;
    double available = 0;     // da face do apoio até a ponta do gancho
    double needed = 0;        // o que a armadura pede, com gancho
    double steel = 0;         // m² a ancorar
    double reaching = 0;      // m² que chegam ao apoio
    double diameter = 0;      // a barra mais grossa que chega
    bool sheltered = false;   // 7 cm ou mais de concreto ao lado do gancho: basta o mínimo
    bool longBend = false;    // em cima: dobra comprida, com 35φ para baixo
    bool ok = true;
    // Grampos: barras em U, deitadas, emendadas com as de baixo.
    int hairpins = 0;
    double hairpinDiameter = 0, hairpinLeg = 0, hairpinLength = 0;
};

// Cruzamento com outra viga no mesmo nível: as barras de cima desta passam por baixo das da outra, ou
// as de baixo passam por cima das de baixo da outra, e perdem altura útil.
struct Crossing {
    double x = 0;
    model::ElementId over = 0;  // a barra da outra viga, a que fica na posição dela
    double loss = 0;            // quanto as desta se afastam da face (m)
    bool bottom = false;        // falso: as de cima
};

struct Design {
    std::vector<std::string> errors;    // impedem o detalhamento
    std::vector<std::string> failures;  // detalhado, mas não passa
    std::vector<std::string> notes;
    double length = 0, width = 0, height = 0;    // width: alma
    double flangeWidth = 0, flangeThickness = 0;  // 0 em seção retangular
    bool flangeTop = true;                        // falso: T invertido
    double effectiveWidth = 0;                    // largura colaborante usada no cálculo
    FlangeSteel flange;
    double torsionRatio = 0;
    bool torsionUnresisted = false;
    bool torsionCrushes = false;                  // a biela não aguenta cortante e torção juntos
    // Reprovada por causa da torção.
    bool torsionFails() const { return torsionCrushes || torsionUnresisted || torsionRatio > 1 + 1e-6; }
    double torsionSteel = 0;                      // maior Asl de torção (m²)
    double boxWidth() const { return flangeWidth > width ? flangeWidth : width; }
    double d = 0, dTop = 0, shift = 0;  // alturas úteis e decalagem al
    double phiBottom = 0, phiTop = 0, phiStirrup = 0, phiHanger = 0;
    double phiBottom2 = 0, phiTop2 = 0;  // segunda bitola da face; 0 = uma só
    int legs = 2;
    std::vector<double> supports;       // x de cada apoio
    std::vector<BeamSupport> holders;   // o que segura a viga em cada um deles
    std::vector<EndAnchor> anchors;
    std::vector<Crossing> crossings;
    double slabSink = 0;  // altura útil que as barras de cima perdem para as da laje, na viga toda (m)
    // Altura útil perdida em x. Em cima vale do cruzamento até o meio de cada vão; embaixo, só junto dele:
    // no vão as barras voltam ao cobrimento.
    double sinkAt(double x, Face face = Face::Top) const;
    // Laje trabalhando como mesa da viga retangular: larguras e espessura; 0 = não.
    double slabFlange = 0, slabFlangeThickness = 0;
    double slabSewing = 0;   // m²/m de armadura da laje que precisa atravessar a ligação com a alma, de cada lado
    double slabHung = 0;     // viga invertida: N/m de cálculo da laje pendurada nos estribos
    std::array<int, 2> most{};          // limite de barras por camada usado; 0 = livre
    double hairpinMass = 0;             // kg, já em steelMass
    // Onde a armadura começa e termina: passa do eixo do apoio extremo de largura conhecida.
    double first() const;
    double last() const;
    std::vector<double> joints;         // x das divisões entre elementos
    std::vector<model::ElementId> elements;  // da esquerda para a direita
    std::vector<Bar> bars;
    std::vector<Position> positions;
    std::vector<StirrupZone> zones;
    std::vector<Station> stations;      // a cada 2 cm, no máximo
    std::vector<std::string> cases;     // combinações usadas; um nome vazio sem elas
    std::vector<Option> bottomOptions, topOptions, stirrupOptions;
    double steelMass = 0, stirrupMass = 0;  // kg, sem as emendas
    double lapMass = 0;                     // kg de traspasse nas barras com mais de 12 m
    int splices = 0;                        // emendas na viga
    int stirrupCount = 0;                   // sem os de suspensão
    double stirrupLength = 0;               // corte de cada um, com ganchos; legs/2 por seção
    std::vector<Hanging> hangings;
    // Maior armadura comprimida pedida embaixo e em cima (armadura dupla); 0 = simples.
    double pressedBottom = 0, pressedTop = 0;
    bool doubled() const { return pressedBottom > 0 || pressedTop > 0; }
    // Serviço; vazios se não foi verificado.
    std::vector<ServiceSpan> spans;
    std::array<Crack, 2> cracks;         // a pior embaixo e em cima
    double crackLimit = 0;
    bool crackSteel = false;             // aço aumentado para limitar as fissuras
    double momentRatio = 0, shearRatio = 0;
    bool momentUnresisted = false, shearUnresisted = false;

    bool ok() const { return errors.empty() && failures.empty(); }
    const Station& at(double x) const;  // a estação mais próxima
    // Barras que atravessam a seção em x (inclusive em trecho de ancoragem).
    std::vector<const Bar*> barsAt(double x) const;
};

// Ordena os elementos do começo ao fim; recusa o que não forma uma viga reta,
// horizontal, contínua e de seção retangular ou T única.
std::string checkBeam(const model::StructuralModel& m, std::vector<model::ElementId>& elements);

// Com várias combinações, cada ponto é dimensionado para a pior delas.
// Sem service, a flecha e as fissuras não são verificadas. most: barras por camada, no máximo,
// embaixo e em cima (0 = quantas couberem), para passarem entre as do pilar. pushed: cruzamentos já
// conhecidos, com as barras escolhidas de verdade na outra viga; valem se afastam mais que a estimativa.
Design design(const model::StructuralModel& m, const std::vector<LoadCase<solver::Results>>& cases,
              const BeamDetail& detail, const ServiceLoads<solver::Results>& service = {},
              std::array<int, 2> most = {}, const std::vector<Crossing>& pushed = {});
Design design(const model::StructuralModel& m, const std::vector<LoadCase<solver::Results3d>>& cases,
              const BeamDetail& detail, const ServiceLoads<solver::Results3d>& service = {},
              std::array<int, 2> most = {}, const std::vector<Crossing>& pushed = {});
// Um só conjunto de esforços característicos, multiplicado pelo γf do detalhamento.
Design design(const model::StructuralModel& m, const solver::Results& results, const BeamDetail& detail);
Design design(const model::StructuralModel& m, const solver::Results3d& results, const BeamDetail& detail);
}
