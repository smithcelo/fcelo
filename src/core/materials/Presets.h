#pragma once
#include "core/materials/Material.h"
#include "core/sections/Section.h"
#include "core/steel/Catalog.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

// Materiais prontos para copiar ao projeto. O usuário deve conferir se valem
// para o seu caso.
namespace viga::model {

// Módulo secante do concreto pela NBR 6118 (C20 a C50, sem ensaio):
// Ecs = (0,8 + 0,2·fck/80) · αE · 5600·√fck (MPa); αE = 1,0 (granito e gnaisse).
inline double concreteSecantModulus(double fckMPa) {
    const double initial = 5600 * std::sqrt(fckMPa);
    return std::min(0.8 + 0.2 * fckMPa / 80, 1.0) * initial * 1e6;
}

// Resistências características, sem coeficientes de segurança: aço, fy; concreto,
// fck à compressão e fct,m = 0,3·fck^(2/3) à tração (NBR 6118). O alumínio varia
// muito com a liga e fica sem resistência.
inline std::vector<Material> presetMaterials() {
    std::vector<Material> out = {{0, "Aço ASTM A36 (fy 250 MPa)", 200e9, "GPa", 250e6, 250e6, 78.5e3, 0.3},
                                 {0, "Aço ASTM A572 grau 50 (fy 345 MPa)", 200e9, "GPa", 345e6, 345e6, 78.5e3, 0.3},
                                 {0, "Alumínio", 70e9, "GPa", 0, 0, 27e3, 0.33}};
    for (int fck : {20, 25, 30, 35, 40, 45, 50})
        out.push_back({0, "Concreto C" + std::to_string(fck) + " (Ecs, granito)", concreteSecantModulus(fck), "GPa",
                       0.3 * std::cbrt(double(fck) * fck) * 1e6, fck * 1e6, 25e3, 0.2});
    return out;
}

// Seções usuais de concreto e os perfis de aço (core/steel/Catalog). Nas de concreto, com o lado menor a partir de 14 cm (o mínimo dos
// pilares na NBR 6118); medidas em metros.
inline std::vector<Section> presetSections() {
    std::vector<Section> out;
    for (const auto& [b, h] : std::vector<std::pair<int, int>>{
             {14, 30}, {14, 40}, {14, 50}, {15, 30}, {15, 40}, {15, 50}, {15, 60}, {20, 30}, {20, 40}, {20, 50},
             {20, 60}, {25, 40}, {25, 50}, {25, 60}, {30, 40}, {30, 50}, {30, 60}, {30, 70}, {40, 60}, {40, 80}})
        out.push_back({0, "Retangular " + std::to_string(b) + "x" + std::to_string(h) + " cm", 0, 0, "cm2", "cm4",
                       "rectangle", {b / 100.0, h / 100.0}, "cm"});
    for (int side : {20, 25, 30, 35, 40, 45, 50, 60})
        out.push_back({0, "Quadrada " + std::to_string(side) + "x" + std::to_string(side) + " cm", 0, 0, "cm2", "cm4",
                       "square", {side / 100.0}, "cm"});
    for (int d : {25, 30, 35, 40, 50, 60})
        out.push_back({0, "Circular D " + std::to_string(d) + " cm", 0, 0, "cm2", "cm4", "circle", {d / 100.0}, "cm"});
    for (const auto& [leg, t] : std::vector<std::pair<int, int>>{{40, 15}, {50, 20}, {60, 20}})
        out.push_back({0, "Pilar em L " + std::to_string(leg) + "x" + std::to_string(leg) + "x" + std::to_string(t) + " cm", 0,
                       0, "cm2", "cm4", "l", {leg / 100.0, leg / 100.0, t / 100.0}, "cm"});
    for (const auto& [b, h] : std::vector<std::pair<int, int>>{{20, 120}, {20, 150}, {25, 180}, {20, 200}})
        out.push_back({0, "Parede " + std::to_string(b) + "x" + std::to_string(h) + " cm", 0, 0, "cm2", "cm4", "rectangle",
                       {b / 100.0, h / 100.0}, "cm"});
    out.insert(out.end(), metal::catalog().begin(), metal::catalog().end());
    return out;
}
}
