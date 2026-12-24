#pragma once
#include "core/concrete/Params.h"
#include "core/materials/Material.h"
#include "core/slabs/Plate.h"
#include "core/slabs/Slabs.h"

#include <array>
#include <string>
#include <vector>

// Lajes treliçadas e nervuradas (NBR 6118, 13.2.4.2 e 14.7.7): seção T, rigidez, peso e
// dimensionamento das nervuras. A rigidez à torção das nervuras é desprezada, a favor da
// segurança. Unidades SI.
namespace viga::slabs {

struct RibSection {
    double h = 0, hf = 0, bw = 0, s = 0;  // s: distância entre eixos, a largura da mesa
    double area = 0, inertia = 0;         // por nervura
    double down = 0;                      // do centro de gravidade à face de baixo
};
RibSection ribSection(const model::Slab& slab);

// Nome do enchimento pelo peso (N/m³).
std::string fillerName(double weight);

struct RibWays {
    bool x = true, y = true;  // há nervuras paralelas a este eixo; nas maciças, nas duas
    bool one() const { return x != y; }
};
RibWays ribWays(const model::Slab& slab, const Rect& box);

// Treliças de catálogo (ArcelorMittal, CA-60): alturas e fios em m, massa em kg/m.
struct Truss {
    std::string name;
    double height = 0, upper = 0, diagonal = 0, lower = 0, mass = 0;
    double area() const;  // dos dois fios de baixo
};
const std::vector<Truss>& trusses();
// A escolhida ou, sem nome, a mais alta que fica sob a capa.
const Truss& trussFor(const model::Slab& slab);

// Volumes da laje inteira (m³), com as faixas maciças e as nervuras de travamento.
struct SlabVolumes {
    double concrete = 0, filler = 0;
    double trusses = 0;  // m de treliça
    int ribs = 0;        // nervuras, somando as direções
    int bracing = 0;     // nervuras de travamento em cada vão: uma a cada 2 m, a partir de 4 m
};
SlabVolumes slabVolumes(const model::Slab& slab, const Region& region);
inline constexpr double kBracingWidth = 0.10;

PlateStiffness slabStiffness(const model::Material& material, const model::Slab& slab, const Region& region);

// Ic / Ieq de Branson para a seção T, com o momento de serviço e o aço de uma nervura.
double ribCracking(const RibSection& r, double d, double fck, double modulus, double moment, double area);

// O mesmo com a mesa tracionada, nos balanços.
double ribCrackingTop(const RibSection& r, double d, double fck, double modulus, double moment, double area);

// Aço em cima (m²/m) sobre um apoio que as nervuras cruzam. Até slab.ribs.solid a laje é maciça.
// md, vd e q são de cálculo, por metro e por m².
struct RibTop {
    double area = 0;
    double wanted = 0;    // faixa maciça que a compressão embaixo pede; 0 se a atual basta
    bool crushed = false; // nem maciça resiste
};
RibTop ribTop(const concrete::Params& p, const model::Slab& slab, double d, double md, double vd, double q);
// Aço mínimo em cima (m²/m).
double ribTopMinimum(const model::Slab& slab, double fck);

struct SlabDesign;
// O que o dimensionamento das nervuras precisa saber do cálculo da laje.
struct RibEfforts {
    std::array<double, 2> moment{};   // embaixo, de cálculo (N·m/m), nas nervuras paralelas a X e a Y
    std::array<double, 2> service{};  // embaixo, quase permanente
    std::array<double, 2> span{};     // vão das nervuras
    double shear = 0;                 // maior reação de cálculo num apoio que elas cruzam (N/m)
    double relief = 0;                // quanto o cortante cai por metro a partir do apoio (N/m²)
    double topField = 0;              // maior momento de cálculo em cima, fora dos apoios
    double elastic = 0;               // flecha quase permanente, seção bruta
    double limitSpan = 0;             // vão para a flecha limite
};
// Nas duas direções: junto do apoio a carga vai quase toda às nervuras que o cruzam (as outras mal
// se curvam ali) e, mais para dentro, se divide. Até um quarto do vão, a média passa de 0,75.
inline constexpr double kTwoWayRelief = 0.75;
// Armadura das nervuras, capa, cortante, faixa maciça e flecha. As barras sobre os apoios são de
// quem chama.
void designRibs(const model::Slab& slab, const model::Material& material, SlabDesign& out, const RibEfforts& e);
}
