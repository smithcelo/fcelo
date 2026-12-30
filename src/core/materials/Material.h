#pragma once
#include <string>

namespace viga::model {

// Valores sempre em SI; "unit" é só a unidade escolhida para exibição.
struct Material {
    int id = 0;
    std::string name;
    double e = 0;  // Pa
    std::string unit = "GPa";
    // Resistência usada nos avisos de tensão (Pa); 0 = não informada.
    double strengthTension = 0, strengthCompression = 0;
    double unitWeight = 0;  // peso específico (N/m³); 0 = não informado
    double poisson = 0;     // para o G da torção (3D); 0 = não informado
    bool operator==(const Material&) const = default;
};

// Sem um campo de tipo, o concreto é reconhecido pelas resistências: tração
// muito menor que a compressão, e compressão dentro da faixa dos concretos.
inline bool looksConcrete(const Material& m) {
    return m.strengthCompression >= 8e6 && m.strengthCompression <= 100e6 && m.strengthTension >= 0 &&
           m.strengthTension < 0.2 * m.strengthCompression;
}
// Aço estrutural: módulo em torno de 200 GPa e escoamento dos aços de perfis.
inline bool looksSteel(const Material& m) { return m.e >= 185e9 && m.e <= 215e9 && m.strengthTension >= 200e6 && m.strengthTension <= 700e6; }
// kg/m³. No aço de perfis vale a massa das tabelas, e não o peso específico das cargas, que é arredondado para cima.
inline double massDensity(const Material& m) { return looksSteel(m) && m.unitWeight > 0 ? 7850 : m.unitWeight / 9.81; }
}
