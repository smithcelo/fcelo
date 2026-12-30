#pragma once
#include "core/concrete/Params.h"
#include "core/slabs/Floor.h"
#include "core/slabs/FlatFrame.h"
#include "core/slabs/Plate.h"
#include "core/slabs/Punching.h"
#include "core/slabs/Ribs.h"
#include "core/slabs/Slabs.h"

#include <array>
#include <string>
#include <vector>

// Esforços, armaduras, cortante e flecha das lajes maciças (NBR 6118:2023).
// Momentos pelo cálculo de placa (apoios rígidos nas vigas), armaduras pelos
// momentos de Wood-Armer. Unidades SI; momentos e forças por metro.
namespace viga::slabs {

// Distribution: barras que acompanham as de cima, na direção do apoio.
// Opening: reforço em volta de uma abertura. Topping e Bracing só nas treliçadas e nervuradas: a
// tela da capa e as nervuras de travamento.
// Column: em cima, sobre um pilar sem viga. Integrity: embaixo, de um lado a outro do pilar, contra o
// colapso progressivo.
// Tension: corridas contra a tração da retração e do frio, em cima ou, se for muita, metade em cada face (layers).
enum class SlabFace { BottomX, BottomY, Top, Corner, Distribution, Opening, Topping, Bracing, Column, Integrity, Tension };

// Laje apoiada direto num pilar.
struct SlabColumn {
    model::NodeId node = 0;
    model::ElementId element = 0;     // o pilar que chega por baixo
    double x = 0, y = 0;              // centro do pilar, em planta
    PunchingInput input;
    PunchingResult result;
    std::vector<Point2> studs;        // em planta, a partir do centro
    std::vector<std::vector<Point2>> critical, outer;  // C' e C'', para desenhar
    double integrity = 0, crossing = 0;  // As,ccp exigida e a que cruza as faces (m²)
};

struct SlabSteel {
    SlabFace face = SlabFace::BottomX;
    int edge = -1;            // lado, nas armaduras de cima
    // Nas lajes por malha: a faixa em planta que as barras ocupam e a direção delas.
    bool placed = false, alongX = true;
    Rect band;
    int support = -1;         // apoio que a barra de cima cruza, em SlabDesign::lines
    double at = 0;            // coordenada desse apoio
    // Nas nervuras: perRib barras em cada uma, e spacing é a distância entre elas. Sem barras, bastam
    // os fios da treliça.
    bool ribs = false;
    int layers = 1;           // Tension: 2 = metade em cima e metade embaixo; spacing é o de cada face
    int perRib = 0;
    double md = 0;            // momento de cálculo (N·m/m)
    double required = 0;      // m²/m, já com o mínimo
    double diameter = 0, spacing = 0;  // spacing 0: não há solução
    double provided = 0;      // m²/m
    int bars = 0;             // somadas no quantitativo
    double length = 0;        // cada barra
    double mass = 0;          // kg
    bool enough() const { return spacing > 0; }
};

// Treliçadas e nervuradas.
struct RibDesign {
    RibSection section;
    RibWays ways;
    Truss truss;               // só nas treliçadas
    int count = 0, bracing = 0;  // nervuras; de travamento em cada vão
    double trussLength = 0, trussMass = 0;  // m e kg na laje toda, fora de SlabDesign::steelMass
    double concrete = 0, filler = 0;        // m³
    double vd = 0, vrd = 0;    // cortante por nervura (N), onde acaba a faixa maciça
    double wanted = 0;         // faixa maciça que falta (m); 0 se a atual basta
};

struct SlabDesign {
    int id = 0;
    std::vector<std::string> errors;    // não entra no cálculo
    std::vector<std::string> failures;  // calculada, mas não passa
    std::vector<std::string> notes;
    Rect rect;
    double h = 0, fck = 0, d = 0;       // d da armadura x (a de fora)
    std::array<bool, 4> continuous{};
    double self = 0, load = 0, quasi = 0;  // N/m²: peso próprio, total e quase permanente
    double design = 0;                     // N/m²: última, γg·permanente + γq·acidental
    PlateField field;                   // carga total (índice 0) e quase permanente (1)
    double mxBottom = 0, myBottom = 0;  // momentos característicos de Wood-Armer
    std::array<double, 4> top{};        // momento negativo de cada lado (positivo = traciona em cima)
    // Lados em que outra viga termina no meio (ou na ponta) do apoio: ali o momento elástico cresce
    // sem limite quando a malha afina, e vale a média numa faixa. 0 = vale o maior valor.
    std::array<double, 4> averaged{};   // largura da faixa (m)
    double corner = 0;                  // torção |Mxy| nos cantos apoiados
    double vd = 0, vrd = 0;             // cortante de cálculo nos apoios e resistente sem estribos
    double elastic = 0;                 // flecha elástica quase permanente, seção bruta
    double cracking = 1;                // Ic / Ieq
    double creep = 1.32;                // αf
    double deflection = 0, limit = 0;   // total e l/250
    bool swayed = false;                // já soma os momentos do vento, com a laje no pórtico
    double camber = 0;                  // contraflecha que conta, até l/350
    double net() const { return deflection - camber; }
    double reaction = 0;                // N levados às vigas
    // Calculada por malha: contorno real, apoios sobre vigas que cedem. continuous, top e
    // corner não valem; os momentos negativos estão em lines.
    bool meshed = false;
    Region region;
    struct Line {
        SlabSupport support;
        double moment = 0;              // característico, o maior sobre o apoio (N·m/m)
        double shear = 0;               // de cálculo, a maior reação desta laje no apoio (N/m)
        double reach = 0;               // até onde vão as barras de cima, dentro desta laje (m)
    };
    std::vector<Line> lines;
    double topField = 0;                // maior momento de cima fora dos apoios
    bool cantilever = false;            // tem trecho em balanço
    double gammaN = 1;                  // coeficiente adicional dos balanços finos
    double span = 0;                    // vão de referência da flecha (o dobro da maior distância a um apoio)
    model::SlabKind kind = model::SlabKind::Solid;
    RibDesign ribs;
    bool ribbed() const { return kind != model::SlabKind::Solid; }
    std::vector<SlabColumn> columns;   // cada pilar fica com uma laje só, a de menor número
    double studMass = 0;               // conectores de punção, fora de steelMass (kg)
    std::vector<SlabSteel> steel;
    double steelMass = 0;
    bool ok() const { return errors.empty() && failures.empty(); }
};

// ELS: Ic / Ieq de Branson numa faixa de 1 m com a armadura area (m²/m).
double crackingFactor(double h, double d, double fck, double modulus, double moment, double area);
// Cortante resistente sem estribos (19.4.1), por metro. ratio = As / d, até 0,02.
double plainShear(const concrete::Params& p, double d, double ratio);

// Momento negativo ao longo de um apoio (at e value, em ordem), com pontos em que outra viga termina
// nele. Junto deles vale a média numa faixa, e fora dela, o maior valor. A largura segue Pacoste,
// Plos e Johansson (KTH, 2012, 4.2.1): de 3h ou ℓ/10 com x/d = 0,45 a ℓ/4 com x/d até 0,25, nunca
// menos de 2h; e a média, nunca menos de 60% da média em 2h. d <= 0: a mais estreita.
struct SupportMoment {
    double moment = 0;
    double width = 0;  // da faixa; 0 = não há ponto assim
};
SupportMoment supportMoment(const std::vector<double>& at, const std::vector<double>& value, const std::vector<double>& ends,
                            double h, double span, const concrete::Params& p, double d);

// Bitola e espaçamento que dão s.required; spacing 0 se não houver.
SlabSteel chooseBars(SlabSteel s, double forced, double h);
// Dobra das barras de cima; nas nervuradas elas ficam retas na capa.
double topHook(const model::Slab& slab);
double slabConcrete(const model::StructuralModel& m, const model::Slab& slab);  // fck usado no cálculo

// Sobre os pilares: até φ 20, a cada 8 a 20 cm.
SlabSteel chooseColumnBars(SlabSteel s, double forced, double h);

// Bitolas usadas nas lajes (m).
const std::vector<double>& slabDiameters();
// Todas as lajes do modelo, na ordem do número. selfWeight como no cálculo da estrutura.
std::vector<SlabDesign> designSlabs(const model::StructuralModel& m, bool selfWeight, double gammaG = 1.4,
                                    double gammaQ = 1.4, const MeshOptions& mesh = {},
                                    const std::vector<Swing>& swings = {});
// Piso tracionado porque os pilares não o deixam encurtar: força de cálculo por metro de largura (N/m)
// na cota z, na direção axis (0 = X, 1 = Y).
struct FloorTension {
    double z = 0;
    int axis = 0;
    double force = 0;
    std::array<double, 4> box{-1e30, 1e30, -1e30, 1e30};  // x0, x1, y0, y1 do piso
};
// Abaixo desta fração do que o concreto da laje resiste à tração (fctd · h), sem barras próprias.
inline constexpr double kLeastTension = 0.05;
// Armadura da laje que atravessa uma viga que corre em X (ou em Y): a de cima sobre ela e a de baixo, em
// m²/m. As duas contam na ligação da mesa com a alma (NBR 6118, 18.3.7).
double steelAcross(const SlabDesign& design, bool beamAlongX, double beamAt);
// Acrescenta às lajes as barras corridas que resistem a ela, além das que já têm.
void addTension(const model::StructuralModel& m, std::vector<SlabDesign>& all, const std::vector<FloorTension>& tensions);
}
