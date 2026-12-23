#pragma once
#include "core/model/StructuralModel.h"

#include <map>
#include <utility>
#include <vector>

// Quanto cada barra é solicitada, para a escala de cores mostrada antes do
// detalhamento: a tensão elástica que o esforço causa na seção. Serve para
// comparar as barras entre si; não é verificação de resistência.
namespace viga::solver {

enum class Stressor { Axial, Shear, Moment, Torsion };

class Intensity {
public:
    Intensity(const model::StructuralModel& m, Stressor what);
    // Verdadeiro: of() devolve tensão (Pa). Falso: alguma seção não tem as
    // medidas necessárias, e of() devolve o próprio esforço (N ou N·m).
    bool isStress() const { return stress_; }
    // a e b: Vy e Vz, ou Mz e My; na normal e na torção só a conta.
    double of(model::ElementId element, double a, double b = 0) const;

private:
    struct Factor {
        double a = 1, b = 1;  // multiplicam os valores absolutos dos esforços
        // Na flexão: um par por canto da seção; vazio em seções circulares.
        std::vector<std::pair<double, double>> corners;
        bool round = false;
    };
    Stressor what_;
    bool stress_ = true;
    std::map<model::ElementId, Factor> factors_;
};

}
