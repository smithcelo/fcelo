#pragma once
#include "core/stairs/Stairs.h"

#include <array>
#include <string>
#include <vector>

// Esforços, armaduras, cortante e flecha das escadas (NBR 6118:2023): lajes armadas numa
// direção. Unidades SI; momentos e forças por metro de largura.
namespace viga::stairs {

// Main: embaixo, na direção do vão. Crossing: a que recomeça embaixo do patamar quando o
// lance chega nele, para a dobra não empurrar o cobrimento. Top: em cima, nos apoios.
enum class StairBarUse { Main, Crossing, Top, Distribution };

struct Point2 {
    double x = 0, z = 0;
};

struct StairBar {
    StairBarUse use = StairBarUse::Main;
    int strip = 0;
    double diameter = 0, spacing = 0;
    int count = 0;
    double length = 0;              // corte de cada uma, com ganchos
    std::vector<Point2> path;       // no corte da faixa: x a partir do primeiro apoio, z = cota
    double mass = 0;                // kg, todas
};

struct StripDesign {
    double span = 0, d = 0;
    double dead = 0, live = 0;      // momentos máximos característicos de cada carga, no ponto crítico
    double md = 0, at = 0;          // momento de cálculo e onde
    double required = 0, provided = 0;  // m²/m
    double diameter = 0, spacing = 0;   // spacing 0: não há solução
    double minimum = 0, distribution = 0;
    double vd = 0, vrd = 0;
    double elastic = 0, cracking = 1, deflection = 0, limit = 0;
    std::pair<Pressure, Pressure> reactions;  // N/m
    bool stiffened = false;         // aço aumentado por causa da flecha
};

struct StairDesign {
    int id = 0;
    std::vector<std::string> errors, failures, notes;
    Layout plan;
    double h = 0, fck = 0, creep = 1.32;
    std::vector<StripDesign> strips;  // na ordem de plan.strips
    std::vector<StairBar> bars;
    double steelMass = 0, volume = 0;  // kg e m³ (com os degraus)
    bool ok() const { return errors.empty() && failures.empty(); }
};

StairDesign designStair(const model::StructuralModel& m, const model::Stair& stair, bool selfWeight,
                        double gammaG = 1.4, double gammaQ = 1.4);
std::vector<StairDesign> designStairs(const model::StructuralModel& m, bool selfWeight, double gammaG = 1.4,
                                      double gammaQ = 1.4);
// A menor espessura, de centímetro em centímetro, que atende sem aço a mais por causa da
// flecha; vazio se nem 30 cm bastam.
std::optional<double> leastThickness(const model::StructuralModel& m, model::Stair stair, bool selfWeight,
                                     double gammaG = 1.4, double gammaQ = 1.4);

// Contorno do concreto no corte de uma faixa (piso com degraus e fundo), para os desenhos.
struct Outline {
    std::vector<Point2> top, bottom;
};
Outline outline(const Layout& plan, const Strip& strip, double thickness);

struct ElevatorCheck {
    int id = 0;
    std::vector<std::string> errors, notes;
    slabs::Rect rect;
    double bottom = 0;              // cota do fundo do poço
    double dead = 0, live = 0;      // N levados às vigas, com o impacto
    bool ok() const { return errors.empty(); }
};
std::vector<ElevatorCheck> checkElevators(const model::StructuralModel& m);
}
