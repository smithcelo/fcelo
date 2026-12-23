#pragma once
#include "core/concrete/Params.h"
#include "core/concrete/Section.h"
#include "core/model/StructuralModel.h"
#include "core/results/Results.h"
#include "core/results/Results3d.h"

#include <array>
#include <string>
#include <vector>

// Detalhamento de pilares de seção retangular ou quadrada pela NBR 6118:2023:
// flexo-compressão reta e oblíqua, momentos mínimos e efeito de 2ª ordem local
// pelo pilar-padrão com curvatura aproximada (15.8.3.3.2). Cada lance (entre
// pavimentos) tem a sua armadura, simétrica no contorno. Unidades SI; força
// normal positiva é compressão. Os momentos "H" são os que usam a altura h da
// seção (Mz local) e os "B", a base b (My local).
namespace viga::concrete {

struct ColumnCase {
    std::string name;           // "base", "topo" ou "meio"
    double n = 0, mh = 0, mb = 0;  // de cálculo
    double ratio = 0;           // atuante / resistente
    int combination = 0;        // índice em ColumnDesign::combinations
};

struct ColumnDirection {
    double side = 0;            // dimensão da seção no plano do momento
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

struct Lance {
    std::vector<model::ElementId> elements;  // de baixo para cima
    double z0 = 0, z1 = 0;                   // cotas
    double b = 0, h = 0;
    double le = 0;
    bool cantilever = false;
    // De cálculo, da combinação que manda; nMax é o maior de todas.
    double nBase = 0, nTop = 0, nMax = 0;
    int combination = 0;
    std::vector<LanceEfforts> efforts;       // um por combinação
    double gammaN = 1;                       // seção com menor lado abaixo de 19 cm
    std::array<ColumnDirection, 2> direction;  // H e B
    std::vector<ColumnCase> cases;
    // Armadura escolhida.
    int barsB = 0, barsH = 0;                // barras em cada face, contando os cantos
    double phi = 0, phiStirrup = 0, spacing = 0;
    int stirrups = 0, crossties = 0;         // estribos no lance e ganchos por estribo
    double steelArea = 0, minimumArea = 0, rho = 0;
    double lap = 0, barLength = 0;
    double stirrupLength = 0;                // corte, com ganchos
    // Ganchos por estribo: os que cruzam h (barras das faces b) e os que cruzam b.
    std::array<int, 2> tieCount{};
    std::array<double, 2> tieLength{};
    double mass = 0, stirrupMass = 0;        // kg
    double worst = 0;                        // maior razão entre os casos
    double length() const { return z1 - z0; }
    int bars() const { return barsB > 1 && barsH > 1 ? 2 * barsB + 2 * (barsH - 2) : 0; }
};

// Uma bitola para o pilar todo.
struct ColumnOption {
    double diameter = 0;
    double mass = 0;   // longitudinal e estribos, kg
    double worst = 0;
    bool feasible = false;
    std::string reason;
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
    std::vector<ColumnOption> options;
    double steelMass = 0, stirrupMass = 0;
    double worst = 0;
    bool ok() const { return errors.empty() && failures.empty(); }
    const Lance* lanceAt(double z) const;
    const Lance* lanceOf(model::ElementId element) const;
};

// Posições das barras da seção (z pela largura, y pela altura, do centro).
std::vector<SteelBar> columnBars(double b, double h, double cover, double phiStirrup, double phi, int barsB,
                                 int barsH);
// Seção de um lance com a armadura escolhida.
Section2d sectionOf(const Lance& lance, double cover);

// As barras verticais ligadas a esta, no mesmo prumo, com seção e ainda sem
// detalhamento: o pilar inteiro.
std::vector<model::ElementId> columnThrough(const model::StructuralModel& m, model::ElementId element);
// Ordena de baixo para cima; recusa o que não forma um pilar contínuo de seção
// retangular ou quadrada.
std::string checkColumn(const model::StructuralModel& m, std::vector<model::ElementId>& elements);

ColumnDesign designColumn(const model::StructuralModel& m, const std::vector<LoadCase<solver::Results>>& cases,
                          const BeamDetail& detail);
ColumnDesign designColumn(const model::StructuralModel& m, const std::vector<LoadCase<solver::Results3d>>& cases,
                          const BeamDetail& detail);
// Um só conjunto de esforços característicos, multiplicado pelo γf do detalhamento.
ColumnDesign designColumn(const model::StructuralModel& m, const solver::Results& results, const BeamDetail& detail);
ColumnDesign designColumn(const model::StructuralModel& m, const solver::Results3d& results, const BeamDetail& detail);
}
