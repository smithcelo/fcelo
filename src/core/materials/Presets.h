#pragma once
#include "core/materials/Material.h"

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
}
