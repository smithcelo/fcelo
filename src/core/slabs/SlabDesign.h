#pragma once
#include "core/slabs/Plate.h"
#include "core/slabs/Slabs.h"

#include <array>
#include <string>
#include <vector>

// Esforços, armaduras, cortante e flecha das lajes maciças (NBR 6118:2023).
// Momentos pelo cálculo de placa (apoios rígidos nas vigas), armaduras pelos
// momentos de Wood-Armer. Unidades SI; momentos e forças por metro.
namespace viga::slabs {

// Distribution: barras que acompanham as de cima, na direção do apoio.
enum class SlabFace { BottomX, BottomY, Top, Corner, Distribution };

struct SlabSteel {
    SlabFace face = SlabFace::BottomX;
    int edge = -1;            // lado, nas armaduras de cima
    double md = 0;            // momento de cálculo (N·m/m)
    double required = 0;      // m²/m, já com o mínimo
    double diameter = 0, spacing = 0;  // spacing 0: não há solução
    double provided = 0;      // m²/m
    int bars = 0;             // somadas no quantitativo
    double length = 0;        // cada barra
    double mass = 0;          // kg
    bool enough() const { return spacing > 0; }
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
    double corner = 0;                  // torção |Mxy| nos cantos apoiados
    double vd = 0, vrd = 0;             // cortante de cálculo nos apoios e resistente sem estribos
    double elastic = 0;                 // flecha elástica quase permanente, seção bruta
    double cracking = 1;                // Ic / Ieq
    double creep = 1.32;                // αf
    double deflection = 0, limit = 0;   // total e l/250
    double reaction = 0;                // N levados às vigas
    std::vector<SlabSteel> steel;
    double steelMass = 0;
    bool ok() const { return errors.empty() && failures.empty(); }
};

// ELS: Ic / Ieq de Branson numa faixa de 1 m com a armadura area (m²/m).
double crackingFactor(double h, double d, double fck, double modulus, double moment, double area);
// Cortante resistente sem estribos (19.4.1), por metro. ratio = As / d, até 0,02.
double plainShear(const concrete::Params& p, double d, double ratio);

// Bitolas usadas nas lajes (m).
const std::vector<double>& slabDiameters();
// Todas as lajes do modelo, na ordem do número. selfWeight como no cálculo da estrutura.
std::vector<SlabDesign> designSlabs(const model::StructuralModel& m, bool selfWeight, double gammaG = 1.4,
                                    double gammaQ = 1.4);
}
