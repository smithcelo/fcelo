#pragma once
#include "core/model/StructuralModel.h"

#include <array>
#include <string>
#include <vector>

// Monta uma cobertura de tesouras de chapa dobrada a partir das medidas gerais: banzos em U, diagonais e montantes em U
// dentro deles, terças nos nós de cima, mãos-francesas, contraventos em X, cargas e apoios. Unidades SI.
namespace viga::building {

struct TrussRoofPlan {
    enum class Shape { Gable, Parallel, Flat, Single };  // duas águas com o banzo de baixo reto; os dois inclinados; plana; uma água
    enum class Web { Pratt, Howe };               // diagonais que descem para o meio; que sobem para o meio
    enum class Under { Supports, Concrete, Steel };  // só os apoios; pilares de concreto engastados no chão; de aço, até o banzo de cima
    enum class Feet { Hinged, Fixed };            // pé do pilar de aço: rotulado ou engastado
    Shape shape = Shape::Gable;
    Web web = Web::Pratt;
    Under under = Under::Supports;
    double x = 0, y = 0;          // canto da planta; as tesouras correm em X e as terças em Y
    double span = 12, bay = 5;    // vão da tesoura e distância entre elas
    int bays = 3;                 // vãos entre tesouras (tesouras: um a mais)
    double slope = 0.10;          // inclinação do telhado (tangente)
    double end = 0.60;            // altura da tesoura no apoio (numa água só, no lado baixo), entre os eixos dos banzos
    int panels = 8;               // divisões do vão, em número par: uma terça em cada
    double level = 4;             // cota do banzo de baixo no apoio
    double columnB = 0.20, columnH = 0.40;  // pilar de concreto: H na direção do vão
    double eave = 0;              // beiral além dos pilares, em planta: o banzo de cima segue, com uma escora até a ponta
    double verge = 0;             // beiral além das tesouras das pontas: as terças seguem em balanço
    int gablePosts = 0;           // pilares de oitão em cada ponta, sob a tesoura; só com pilares de concreto
    // Fechamento com telhas nas quatro paredes, em longarinas por fora dos pilares de concreto.
    bool cladding = false;
    double girtGap = 1.60;        // maior distância entre elas, na altura
    double wall = 100;            // N/m² de parede: telha, longarinas à parte
    std::string girt = "Ue 150 x 60 x 20 x 2,00";
    std::string edge = "Ue 200 x 75 x 25 x 2,00";  // com fechamento, a terça da linha dos pilares, que também leva o vento do alto da parede
    // Portão no meio do oitão: ponta de y = 0, a outra, ou as duas. Os pilares dos dois lados ficam sob nós da tesoura.
    enum class Gates { None, First, Last, Both } gates = Gates::None;
    double gateWidth = 4, gateHeight = 3.5;
    // Pilares de aço: a tesoura entra neles pelos dois banzos, e o conjunto faz pórtico no vão. Ao longo do galpão quem segura são os
    // contraventos em X das paredes. Cada pilar nasce num pedestal de concreto.
    Feet feet = Feet::Hinged;
    double pedestalB = 0.40, pedestalH = 0.50, pedestalUp = 0.20;  // H na direção do vão; altura acima do chão
    double buried = 0;            // do chão ao topo da sapata: o trecho enterrado dos pilares ou dos pedestais
    std::string post = "W 200 x 46,1", gablePost = "W 200 x 26,6";
    // Escora de pilar a pilar no meio da altura, nas paredes dos lados, presa no cruzamento dos contraventos: metade do comprimento de
    // flambagem no eixo fraco. O tombamento continua com a altura toda.
    bool stays = false;
    std::string stay = "Ue 200 x 75 x 20 x 2,00";
    double dead = 150, live = 250;  // N/m² de telhado, em projeção: telhas e forro; sobrecarga
    bool knees = true;            // mãos-francesas do banzo de baixo às terças
    std::string chord = "U dobrado 100 x 50 x 3,00", purlin = "Ue 150 x 60 x 20 x 2,00", knee = "L 38,1 x 3,2", tie = "L 50,8 x 4,8";
    double middle() const { return shape == Shape::Gable || shape == Shape::Single ? end + slope * span / 2 : end; }  // altura da tesoura no meio
    bool stands() const { return under != Under::Supports; }  // com pilares no modelo
    bool gated(int end) const { return stands() && (gates == Gates::Both || gates == (end ? Gates::Last : Gates::First)); }
    std::array<int, 2> gateNodes() const;             // os nós dos pilares do portão; o vão livre é a distância menos um pilar
    std::vector<int> gableNodes(int end = 0) const;   // nós do banzo de baixo com pilar de oitão, na ponta de y = 0 ou na outra
    double stayAt(int side) const;                    // cota da escora: o meio do pilar, onde o X da parede se cruza
    std::vector<double> girtRows() const;             // cotas das longarinas, do chão para cima
    double covered() const { return (span + 2 * eave) * (bays * bay + 2 * verge); }  // área do telhado em projeção
    double panel() const { return panels > 0 ? span / panels : 0; }
    bool operator==(const TrussRoofPlan&) const = default;
};
// Medidas que não servem, com o que fazer. Vazio: dá para montar.
std::vector<std::string> trussRoofProblems(const TrussRoofPlan& p);
// Divisões que deixam as terças a cerca de 1,5 m uma da outra.
int usualPanels(double span);
// Pilares de oitão que deixam a parede com faixas de até 6 m.
int usualGablePosts(double span);

// O que foi criado, por função.
struct TrussRoofBars {
    std::vector<model::ElementId> top, bottom, braces, posts, purlins, knees, ties, columns, struts, gables, girts, hangers, edging, pedestals, stays;
    // columns: no aço, só os de aço; pedestals: os de concreto debaixo de todos eles
    // struts: as escoras do beiral; stays: as do meio dos pilares de aço; gables: os pilares de oitão, fora de columns; hangers: as correntes, que penduram as longarinas pelo meio; edging: das purlins, as da linha dos pilares, com fechamento
};
// Acrescenta a cobertura ao modelo, com as cargas permanente e acidental (o vento é à parte). Devolve o motivo se não der;
// aí o modelo não muda.
// Troca os pedestais de concreto debaixo dos pilares de aço pelos do plano. Falso se não couber.
bool resizePedestals(model::StructuralModel& m, const TrussRoofBars& bars, const TrussRoofPlan& p);
std::string buildTrussRoof(model::StructuralModel& m, const TrussRoofPlan& p, TrussRoofBars* bars = nullptr);

// Linhas para o desenho da prévia: a tesoura vista de frente e o telhado visto de cima, em metros.
struct TrussRoofSketch {
    enum class Ink { Chord, Web, Purlin, Knee, Tie, Column, Gable, Girt, Gate };
    struct Line {
        Ink ink;
        double x0, y0, x1, y1;
    };
    std::vector<Line> truss, plan;  // truss: a tesoura da ponta, com o oitão que tem portão, se houver
};
TrussRoofSketch trussRoofSketch(const TrussRoofPlan& p);
}
