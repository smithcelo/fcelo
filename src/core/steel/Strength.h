#pragma once
#include "core/sections/Section.h"

#include <optional>
#include <string>
#include <vector>

// Resistência de barras de aço pela ABNT NBR 8800:2024 (perfis laminados e soldados, com alma não esbelta na
// flexão). O texto da norma não foi consultado: as expressões vieram de trabalhos que a citam, e onde não havia
// fonte da edição de 2024 vale a de 2008 ou a leitura mais segura (docs/referencias.md). Unidades SI.
// x é o eixo horizontal da seção (o forte, nos perfis I), y o vertical.
namespace viga::metal {

inline constexpr double kModulus = 200e9, kShearModulus = 77e9;
inline constexpr double kGammaYield = 1.10, kGammaRupture = 1.35;

enum class Family { I, Channel, Angle, Box, Pipe, Folded };  // Folded: U e Z de chapa dobrada (core/steel/ColdFormed)

struct Profile {
    Family family = Family::I;
    bool welded = true;             // I e H montados com chapas; os W são laminados
    double d = 0, bf = 0, tw = 0, tf = 0;  // altura, largura da mesa, alma e mesa (m); tubo: t = tw = tf
    double flat = 0;                // altura plana da alma, sem os raios
    double area = 0, ix = 0, iy = 0, j = 0, cw = 0;
    double wx = 0, wy = 0;          // módulos elásticos, da fibra mais distante
    double zx = 0, zy = 0;          // módulos plásticos
    double x0 = 0;                  // do centro de gravidade ao de cisalhamento, no eixo x (U)
    double imin = 0;                // menor inércia principal (cantoneira)
    // Só da chapa dobrada: enrijecedor de borda (0 no U simples), módulos em y e assimetria.
    double lip = 0, wyWeb = 0, wyLip = 0, skew = 0;
    bool zed = false;               // Z: imin é a menor inércia principal; wxFree, o módulo sem nada que a trave de lado
    double ixy = 0, wxFree = 0;
    bool hat = false, tube = false;  // cartola (bf é a mesa) e tubo de chapa dobrada
    double rx() const;
    double ry() const;
};
// Vazio se a seção não é de um perfil de aço que o programa sabe verificar.
std::optional<Profile> profileOf(const model::Section& section);

struct Steel {
    double fy = 250e6, fu = 400e6;
};
// fu pela resistência ao escoamento, nos aços usuais; 1,18 fy nos outros.
Steel steelOf(double fy);

// Resultado com o caminho até ele, para o memorial.
struct Capacity {
    double value = 0;               // de cálculo (N ou N·m)
    std::string mode;               // o estado-limite que manda
    std::string error;              // fora do que o programa verifica
    std::vector<std::pair<std::string, double>> steps;  // esbeltezes, χ, Aef, Mpl... em SI
};

// net: área líquida efetiva sobre a bruta (Ct · An / Ag).
Capacity tension(const Profile& p, const Steel& s, double net);
// Comprimentos de flambagem em torno de x, de y e por torção. oneLeg: cantoneira presa por uma aba só.
Capacity compression(const Profile& p, const Steel& s, double lx, double ly, double lz, bool oneLeg = false);
// Flexão em torno de x, com a mesa comprimida livre no comprimento lb.
Capacity bendingStrong(const Profile& p, const Steel& s, double lb, double cb);
Capacity bendingWeak(const Profile& p, const Steel& s, double lb = 0);  // lb: só na chapa dobrada
Capacity shearStrong(const Profile& p, const Steel& s);  // força na direção da altura
Capacity shearWeak(const Profile& p, const Steel& s);

// Flexão composta (5.5.1.2): solicitação sobre resistência.
double interaction(double n, double nr, double mx, double mrx, double my, double mry);
// Fator do diagrama de momentos (Mmáx e os valores a 1/4, 1/2 e 3/4 do trecho, em módulo), sem o limite de 3 da edição de 2008.
double momentFactor(double most, double a, double b, double c);
}
