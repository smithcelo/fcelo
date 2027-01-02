#pragma once
#include "core/concrete/Params.h"
#include "core/concrete/Section.h"
#include "core/model/StructuralModel.h"
#include "core/results/Results.h"
#include "core/results/Results3d.h"

#include <array>
#include <string>
#include <vector>

// Detalhamento de pilares de seção retangular, quadrada, circular ou em L pela NBR 6118:2023:
// flexo-compressão reta e oblíqua, momentos mínimos e efeito de 2ª ordem local
// pelo pilar-padrão com curvatura aproximada (15.8.3.3.2). Cada lance (entre
// pavimentos) tem a sua armadura, distribuída no contorno. Com um lado maior que 5 vezes o
// outro é pilar-parede: além do pilar inteiro, cada faixa vertical é verificada como um
// pilar isolado (15.9.3). Unidades SI; força
// normal positiva é compressão. Os momentos "H" são os que usam a altura h da
// seção (Mz local) e os "B", a base b (My local).
namespace viga::concrete {

enum class ColumnShape { Rectangle, Circle, Angle };

struct ColumnCase {
    // "base", "topo", "meio", "mínimo" (envoltória mínima, 11.3.3.4.3) ou "faixa" (pilar-parede)
    std::string name;
    double n = 0, mh = 0, mb = 0;  // de cálculo
    double ratio = 0;           // atuante / resistente
    int combination = 0;        // índice em ColumnDesign::combinations
    double strip = 0;           // largura da faixa de pilar-parede; 0 = a seção inteira
};

struct ColumnDirection {
    double side = 0;            // dimensão da seção no plano do momento
    double slender = 0;         // i·√12: o lado do retângulo de mesma esbeltez
    double lambda = 0, lambda1 = 0, alphaB = 1;
    double base = 0, top = 0;   // momentos de 1ª ordem de cálculo, em módulo
    double minimum = 0;         // M1d,mín
    double second = 0;          // M2d local (0 se λ <= λ1)
};

// Esforços de um lance em uma combinação, de cálculo.
struct LanceEfforts {
    double nBase = 0, nTop = 0, nMax = 0;
    std::array<ColumnDirection, 2> direction;  // H e B
};

// Estribo fechado: lados por fora; no circular, a é o diâmetro e b = 0.
struct StirrupLoop {
    double a = 0, b = 0, length = 0;  // length: corte, com ganchos
};

// O que cada barra longitudinal faz no topo do seu lance.
enum class BarFate {
    Straight,  // segue reta e emenda com a do lance de cima
    Crank,     // desvia para dentro, inclinada no máximo 1:6, e emenda
    Stop,      // para no piso, com gancho
    End        // topo do pilar: dobra de 12φ
};
struct BarGroup {
    BarFate fate = BarFate::Straight;
    int count = 0;
    double offset = 0;        // desvio, nas que dobram (m)
    double straight = 0, hook = 0;
    double length() const { return straight + hook; }
};

struct Lance {
    std::vector<model::ElementId> elements;  // de baixo para cima
    double z0 = 0, z1 = 0;                   // cotas
    ColumnShape shape = ColumnShape::Rectangle;
    double b = 0, h = 0;                     // as medidas de fora; no circular, o diâmetro
    double t = 0;                            // espessura das abas do L
    double area = 0;
    double le = 0;                           // do pavimento, mesmo que a seção mude no meio dele
    int storey = 0;                          // lances do mesmo pavimento têm o mesmo número
    bool wall = false;                       // pilar-parede
    int strips = 0;                          // faixas verificadas; 0 = dispensadas (λi < 35)
    bool cantilever = false;
    // De cálculo, da combinação que manda; nMax é o maior de todas.
    double nBase = 0, nTop = 0, nMax = 0;
    int combination = 0;
    std::vector<LanceEfforts> efforts;       // um por combinação
    double gammaN = 1;                       // seção com menor lado abaixo de 19 cm
    std::array<ColumnDirection, 2> direction;  // H e B
    std::vector<ColumnCase> cases;
    // Armadura escolhida.
    // Barras em cada face, contando os cantos. No L, nas faces de fora das abas; no
    // circular, barsB é o total e barsH = 0.
    int barsB = 0, barsH = 0;
    double phi = 0, phiStirrup = 0, spacing = 0;
    int stirrups = 0, crossties = 0;         // estribos no lance e ganchos por estribo
    double steelArea = 0, minimumArea = 0, rho = 0;
    double lap = 0, barLength = 0;           // das que seguem; no topo, com a dobra
    std::vector<BarGroup> groups;            // as barras, pelo que fazem no topo do lance
    // Estribos mais juntos perto da mudança de seção: trechos no pé e no topo, e o espaçamento.
    double closeBase = 0, closeTop = 0, closeSpacing = 0;
    std::vector<StirrupLoop> loops;          // um; no L, um por aba
    // Ganchos por estribo: os que cruzam h (barras das faces b) e os que cruzam b.
    std::array<int, 2> tieCount{};
    std::array<double, 2> tieLength{};
    double mass = 0, stirrupMass = 0;        // kg
    double worst = 0;                        // maior razão entre os casos
    double length() const { return z1 - z0; }
    double smallest() const { return shape == ColumnShape::Angle ? t : b < h ? b : h; }
    int bars() const {
        if (shape == ColumnShape::Circle) return barsB;
        return barsB > 1 && barsH > 1 ? 2 * barsB + 2 * (barsH - 2) : 0;
    }
};

// Uma barra na passagem de um lance para o de cima, nas posições de barsOf; −1: não há.
struct BarLink {
    int lower = -1, upper = -1;
    BarFate fate = BarFate::Stop;
    double offset = 0;
};

// Mudança de seção ou de armadura entre dois lances.
struct Transition {
    std::size_t lower = 0;          // lance de baixo; o de cima é o seguinte
    double z = 0;
    bool resized = false;           // a seção muda
    bool floor = false;             // há viga ou apoio no nível
    double depth = 0;               // altura da viga mais alta que chega ali
    std::array<double, 2> shift{};  // do centro de baixo ao de cima, em b e em h
    std::vector<BarLink> links;     // todas as de baixo e, depois, as de cima sem par
    double lap = 0;                 // traspasse, já com o afastamento entre as barras
    // Arranques: barras a mais, da bitola de cima, para as que não têm par embaixo.
    int starters = 0;
    double starterDiameter = 0, starterDown = 0, starterUp = 0;
    int crankStirrups = 0;          // junto da dobra, para o empuxo dela
    int count(BarFate fate) const;
    double starterLength() const { return starterDown + starterUp; }
};

// Uma bitola para o pilar todo.
struct ColumnOption {
    double diameter = 0;
    double mass = 0;   // longitudinal e estribos, kg
    double worst = 0;
    bool feasible = false;
    std::string reason;
};

// As barras do último lance dentro da viga ou da laje de cima.
struct TopAnchor {
    bool checked = false;     // falso: topo solto
    double depth = 0;         // altura da peça que recebe
    double available = 0;     // do fundo dela até a dobra
    double needed = 0;        // com a dobra de 12φ
    double share = 0;         // aço que o topo pede sobre o que chega
    bool longBend = false;    // não cabe: dobra de 35φ, deitada na peça de cima
    bool ok = true;
};

struct ColumnDesign {
    std::vector<std::string> combinations;  // um nome vazio sem elas
    std::vector<std::string> errors;    // impedem o detalhamento
    std::vector<std::string> failures;  // detalhado, mas não passa
    std::vector<std::string> notes;
    double cover = 0;
    double base = 0;                    // cota do pé do pilar
    std::vector<model::ElementId> elements;
    std::vector<Lance> lances;          // de baixo para cima
    std::vector<Transition> transitions;
    TopAnchor top;
    int alignB = 0, alignH = 0;
    std::vector<ColumnOption> options;
    double steelMass = 0, stirrupMass = 0;
    double worst = 0;
    bool ok() const { return errors.empty() && failures.empty(); }
    const Lance* lanceAt(double z) const;
    const Lance* lanceOf(model::ElementId element) const;
    const Transition* transitionAbove(std::size_t lance) const;
};

// Posições das barras da seção (z pela largura, y pela altura, do centro).
std::vector<SteelBar> columnBars(double b, double h, double cover, double phiStirrup, double phi, int barsB,
                                 int barsH);
// As barras do lance, em qualquer seção; no L, a origem é o centro de gravidade.
std::vector<SteelBar> barsOf(const Lance& lance, double cover);
// Seção de um lance com a armadura escolhida; strip > 0: só a faixa de um pilar-parede.
Section2d sectionOf(const Lance& lance, double cover, double strip = 0);
// Ganchos suplementares, de ponta a ponta (z, y).
std::vector<std::array<std::array<double, 2>, 2>> tiesOf(const Lance& lance, double cover);
// "30 × 60", "D 40" ou "L 60 × 60 × 20" (b × h × t), em cm.
std::string sizeText(const Lance& lance);
// A seção serve para detalhar pilar?
bool columnShape(const std::string& shape);

// As barras verticais ligadas a esta, no mesmo prumo, com seção e ainda sem
// detalhamento: o pilar inteiro.
std::vector<model::ElementId> columnThrough(const model::StructuralModel& m, model::ElementId element);
// Ordena de baixo para cima; recusa o que não forma um pilar contínuo de seção
// retangular, quadrada, circular ou em L.
std::string checkColumn(const model::StructuralModel& m, std::vector<model::ElementId>& elements);

// Aperta os estribos do topo para eles segurarem a borda do concreto contra a força horizontal da base ou do apoio de aço que assenta ali.
// area: m² pedidos nos ramos que correm com a força. Devolve a bitola que falta, se a de agora não basta (−1: nenhuma basta), e então nada muda.
double tieTop(ColumnDesign& design, double area);
ColumnDesign designColumn(const model::StructuralModel& m, const std::vector<LoadCase<solver::Results>>& cases,
                          const BeamDetail& detail);
ColumnDesign designColumn(const model::StructuralModel& m, const std::vector<LoadCase<solver::Results3d>>& cases,
                          const BeamDetail& detail);
// Um só conjunto de esforços característicos, multiplicado pelo γf do detalhamento.
ColumnDesign designColumn(const model::StructuralModel& m, const solver::Results& results, const BeamDetail& detail);
ColumnDesign designColumn(const model::StructuralModel& m, const solver::Results3d& results, const BeamDetail& detail);
}
