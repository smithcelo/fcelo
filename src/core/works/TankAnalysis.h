#pragma once
#include "core/works/Box.h"
#include "core/works/WorkDesign.h"

#include <string>
#include <vector>

// Esforços do reservatório: a caixa de placas nos carregamentos cheio, com uma célula cheia e vazio com
// a terra em volta. Valores característicos.
namespace viga::works {

struct TankCase {
    std::string name;
    bool first = false, second = false;  // células com água
    bool earth = false, uplift = false;
};
enum class Part { Bottom, Lid, Long, End, Middle };  // Long: paredes ao longo de X; End: as de ponta
struct TankPanel {
    Part part = Part::Bottom;
    int cell = 0;
    int outward = 1;       // sentido da normal em relação ao lado de fora (0 na parede do meio)
};
struct TankResults {
    std::vector<TankCase> cases;
    std::vector<TankPanel> panels;
    box::Model model;
    std::vector<std::vector<box::Field>> fields;  // por caso e por painel
    // Tração (+) no plano de cada painel, N/m: ao longo de u, por linha de v, e ao longo de v, por coluna de u.
    struct Pull {
        std::vector<double> alongU, alongV;
    };
    std::vector<std::vector<Pull>> pulls;
    double a = 0, b = 0, h = 0;          // entre eixos: célula em X, largura em Y e altura
    double concrete = 0, finishes = 0, live = 0, water = 0;  // N, no total
    double lidLoad = 0, bottomLoad = 0;  // N/m², permanentes
    bool lidHeld = true;
};
double tankWeight(const model::Tank& t, double concreteWeight);  // N, só o concreto
TankResults analyzeTank(const model::Tank& t, const Concrete& c);
}
