#pragma once
#include "core/concrete/Column.h"
#include "core/concrete/Design.h"
#include "core/foundations/FootingDesign.h"
#include "core/slabs/SlabDesign.h"
#include "core/steel/Member.h"
#include "core/stairs/StairDesign.h"
#include "core/works/WorkDesign.h"

#include <map>
#include <string>
#include <vector>

// Relação de aço da estrutura: cada posição (N1, N2...) de cada peça que atende, com o
// comprimento de corte. É a base do quantitativo, do plano de corte e das pranchas.
// Unidades SI.
namespace viga::concrete {

enum class Owner { Beam, Column, Slab, Footing, Stair, Work, Mixed };  // Mixed: armadura de costura da viga mista
enum class BarUse { Bottom, Top, Skin, Flange, FlangeTie, Stirrup, Tie, Main, Hairpin, Starter, SlabBottomX, SlabBottomY, SlabTop,
                    SlabCorner, SlabDistribution, SlabOpening, SlabTopping, SlabBracing, SlabColumn, SlabIntegrity, SlabTension, FootingX, FootingY, RaftBottom, RaftTop, RaftBottomExtra, RaftTopExtra, CapTie, CapTop, CapMesh, CapSkin, CapStirrup, StairMain, StairCrossing,
                    StairTop, StairDistribution, Work, Sewing };

struct Piece {
    Owner owner = Owner::Beam;
    int id = 0;             // detalhamento, laje, sapata ou escada
    std::string place;      // "V1, V2", "P3", "L2", "S4" ou "ESC1"
    std::string label;      // muros, reservatórios e consolos: onde a barra vai
    int part = 0;           // pilares e escadas: lance, a partir de 0
    int number = 0;         // N1, N2... dentro da peça; iguais repetem o número
    BarUse use = BarUse::Bottom;
    double diameter = 0;
    int grade = 500;        // MPa: CA-50, CA-60
    int quantity = 0;
    double length = 0;      // corte de cada uma, com dobras
    // Forma: trecho reto e ganchos nas pontas; nos estribos, os lados por fora.
    double straight = 0, hook0 = 0, hook1 = 0;
    double offset = 0;      // pilares: desvio da barra dobrada na passagem de um lance a outro
    double side0 = 0, side1 = 0;  // estribo circular: diâmetro e zero
    double lap = 0;         // traspasse, se a barra for maior que a comercial
    int splices = 0;        // emendas em cada barra
    int other = 0;          // laje do outro lado, nas barras de cima sobre o apoio
    int edge = -1;          // lado da laje, nas barras de cima
    double spacing = 0;     // lajes e sapatas
    int layers = 1;         // barras corridas contra a retração: 2 = metade em cada face
    int perRib = 0;         // lajes treliçadas e nervuradas: barras em cada nervura; spacing é entre elas
    // Lajes por malha e radiers: a faixa em planta que as barras ocupam (m, no radier a partir do nó) e a
    // direção delas.
    bool placed = false, alongX = true;
    double x0 = 0, x1 = 0, y0 = 0, y1 = 0;
    bool stirrup() const { return use == BarUse::Stirrup || use == BarUse::Tie; }
    double mass() const;    // com os traspasses das emendas
    double lapMass() const;
};

// Categoria comercial: até 5 mm só existe CA-60.
int steelGrade(double diameter, double yield);
// Traspasse com todas as barras emendadas na mesma seção, α0t = 2 (NBR 6118, 9.5.2.2).
double lapLength(Params p, double diameter, bool good);

std::vector<Piece> schedule(const model::StructuralModel& m, const std::map<int, Design>& designs,
                            const std::map<int, ColumnDesign>& columns, const std::vector<slabs::SlabDesign>& floors,
                            const std::map<int, foundations::FootingDesign>& footings,
                            const std::vector<stairs::StairDesign>& stairs = {}, double stock = kStockLength,
                            const std::vector<works::WorkDesign>& works = {},
                            const std::vector<metal::MemberDesign>& steel = {});
// Emendas de uma barra maior que a comercial (stock, em m).
int splicesOf(double length, double lap, double stock);
// Só as de uma escada.
std::vector<Piece> stairPieces(const stairs::StairDesign& design);
// Só as de um muro, reservatório ou consolo, na ordem das barras dele.
std::vector<Piece> workPieces(const works::WorkDesign& design);
// Só as de uma fundação.
std::vector<Piece> footingPieces(const model::StructuralModel& m, const foundations::FootingDesign& design);
}
