#pragma once
#include "core/model/StructuralModel.h"

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

// Geometria das lajes, detecção dos vãos fechados por vigas e a passagem das
// cargas para as vigas pelas charneiras plásticas (NBR 6118, 14.7.6.1).
namespace viga::slabs {

// Quando a malha substitui as charneiras.
struct MeshOptions {
    bool all = false;        // em todos os pisos; senão, só nos que têm laje que precisa dela
    double torsion = 1;      // fração da rigidez à torção das vigas
    bool perSlab = false;    // sobrecarga de cada laje em separado, para a alternância
    // Armadura em cima nas bordas sem laje vizinha, também nas lajes fora da malha.
    bool edgeSteel = false;
    bool operator==(const MeshOptions&) const = default;
};
// Retângulo em planta: x e y são os eixos horizontais da tela; z, a cota.
struct Rect {
    double x0 = 0, x1 = 0, y0 = 0, y1 = 0, z = 0;
    double lx() const { return x1 - x0; }
    double ly() const { return y1 - y0; }
};

// Contorno da laje em planta, com os lados paralelos a X e Y, e as aberturas. Coordenadas da
// estrutura.
struct Region {
    double z = 0;
    std::vector<model::PlanPoint> outline;
    std::vector<std::vector<model::PlanPoint>> holes;
    Rect box() const;
    double area() const;                      // sem as aberturas
    bool contains(double x, double y) const;  // dentro do contorno e fora das aberturas
    // Retângulos que cobrem a laje sem se sobrepor, em faixas paralelas a X (ou a Y).
    std::vector<Rect> parts(bool bandsAlongX = true) const;
};
// Vazio se a forma não serve; o motivo vai em problem.
std::optional<Region> region(const model::StructuralModel& m, const model::Slab& slab, std::string* problem = nullptr);
bool overlap(const Region& a, const Region& b);
bool overlap(const Region& a, double x0, double x1, double y0, double y1);
// Vãos fechados por vigas que não são um retângulo (em L, T, U...) e ainda sem laje.
std::vector<Region> irregularBays(const model::StructuralModel& m);

// O piso desta cota é calculado por malha?
bool meshedFloor(const model::StructuralModel& m, double z, const MeshOptions& mesh);

// Lados: 0 = y menor, 1 = x maior, 2 = y maior, 3 = x menor.
inline constexpr const char* kEdgeNames[] = {"y menor", "x maior", "y maior", "x menor"};

// Retângulo pelos quatro nós; vazio se não forem cantos de um retângulo nivelado
// com os lados paralelos aos eixos.
std::optional<Rect> rectangle(const model::StructuralModel& m, const std::array<model::NodeId, 4>& corners);
// Barras que cobrem um lado; vazio se ele não estiver todo coberto.
std::vector<model::ElementId> edgeBars(const model::StructuralModel& m, const Rect& r, int edge);
// Barra horizontal na cota z, como intervalo ao longo de x ou de y; e uma linha a cobrir.
struct Line {
    model::ElementId id = 0;
    bool alongX = true;
    double at = 0, from = 0, to = 0;  // coordenada fixa e trecho
};
struct Side {
    bool alongX = true;
    double at = 0, from = 0, to = 0;
};
std::vector<Line> linesAt(const model::StructuralModel& m, double z);
Side side(const Rect& r, int edge);
// Motivo que impede a laje de entrar no cálculo; vazio se estiver certa.
std::string check(const model::StructuralModel& m, const model::Slab& slab, const MeshOptions& mesh = {});
// Lado com outra laje do outro lado da viga: tratado como engastado. Nas treliçadas e
// nervuradas, só nos lados que as nervuras cruzam, e se a laje conta com a continuidade.
std::array<bool, 4> continuity(const model::StructuralModel& m, const model::Slab& slab);

// Cantos de cada vão fechado por vigas e ainda sem laje. Com barras ou nós
// escolhidos, só os vãos deles; o térreo (vãos com todos os cantos apoiados)
// fica de fora. Vãos por onde passa uma escada ou um poço de elevador continuam na
// lista: quem cria lajes é que os pula.
std::vector<std::array<model::NodeId, 4>> bays(const model::StructuralModel& m,
                                               const std::set<model::ElementId>& elements = {},
                                               const std::set<model::NodeId>& nodes = {});

// Carga por área (N/m²): peso próprio (se pedido), revestimento e sobrecarga.
// Nas treliçadas e nervuradas, a média do concreto e do enchimento.
double selfLoad(const model::StructuralModel& m, const model::Slab& slab);
double totalLoad(const model::StructuralModel& m, const model::Slab& slab, bool selfWeight);

// Largura da faixa de laje que descarrega no ponto t do lado (charneiras: 45°
// entre apoios iguais, 60° a partir do lado engastado).
double tributary(const Rect& r, const std::array<bool, 4>& continuous, int edge, double t);

// Largura da faixa que vai a cada lado, com as nervuras numa direção só: tudo vai aos dois lados
// que elas cruzam, metade a cada um (5/8 e 3/8 se só um deles é contínuo).
double strip(const model::Slab& slab, const Rect& r, const std::array<bool, 4>& continuous, int edge);
// Lados que recebem a laje, um para cada sentido (y menor, x maior, y maior, x menor): onde há viga e,
// nas que trabalham numa direção só, só os que o vão cruza. Serve para desenhar as setas de apoio.
std::array<bool, 4> supportSides(const model::StructuralModel& m, const model::Slab& slab);
// Há outra laje encostada em mais da metade deste lado?
bool neighbour(const model::StructuralModel& m, const model::Slab& slab, int edge);

// As lajes encostadas numa viga reta, com o topo na cota dos nós dela.
struct Beside {
    std::array<bool, 2> any{};     // à esquerda e à direita de quem vai do começo ao fim, em toda a viga
    bool some = false;             // há laje em algum trecho
    std::array<double, 2> free{};  // laje que é desta viga em cada lado, da face dela até o meio do vão ou à borda livre (m)
    double thickness = 0;          // a menor
    double flange = 0;             // concreto cheio em cima: a espessura ou a capa (a menor)
    double bars = 0;               // do topo da laje ao fundo das barras de cima dela (o maior)
};
// width: largura da viga. reach: calcula também free.
Beside beside(const model::StructuralModel& m, const std::vector<model::ElementId>& beam, double width, bool reach);
// Bitola das barras de cima da laje: a escolhida ou a mais comum.
double topBar(const model::Slab& slab);

// O nó encosta numa laje (dentro dela ou na borda)?
bool touchesSlab(const model::StructuralModel& m, model::NodeId node);

// Nós de cada piso ligados por lajes, para o diafragma rígido. Lajes vizinhas (com
// pelo menos dois nós em comum) formam um só.
std::vector<std::vector<model::NodeId>> diaphragms(const model::StructuralModel& m);

// O modelo com as cargas das lajes aplicadas nas vigas, sem as lajes.
struct Loaded {
    model::StructuralModel model;
    double total = 0;        // N levados às vigas
    double selfWeight = 0;   // dos quais, peso próprio das lajes
    std::vector<std::string> errors;
    std::map<int, int> origin;  // carga acidental criada -> laje
    int meshed = 0;             // lajes calculadas por malha
};
Loaded loaded(const model::StructuralModel& m, bool selfWeight, const MeshOptions& mesh = {});
}
