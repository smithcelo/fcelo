// Exemplos resolvidos publicados, lado a lado com o programa. Fontes e diferenças em docs/conferencia.md.
#include "core/concrete/Formulas.h"
#include "core/concrete/Section.h"
#include "core/concrete/Service.h"
#include "core/slabs/Plate.h"
#include "core/slabs/SlabDesign.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <numbers>

using namespace viga;
using namespace viga::concrete;

namespace {
Params grade(double fck) {
    Params p;
    p.fck = fck * 1e6;
    return p;
}
// Medidas em cm, momentos em kN·m e áreas em cm².
double steel(double fck, double b, double d, double md, Flange flange = {}) { return 1e4 * requiredSteel(grade(fck), b / 100, d / 100, md * 1e3, flange); }
void within(double value, double published, double percent, const char* what) {
    std::cout << "[publicado] " << what << ": " << published << " · SIGMA " << value << "\n";
    EXPECT_NEAR(value, published, percent / 100 * published) << what;
}
}

// Bastos, UNESP, Flexão normal simples: seções retangulares com armadura simples.
TEST(Published, RectangularBeams) {
    within(steel(20, 20, 47, 140), 8.10, 0.5, "20 x 50, C20, 140 kN.m");
    within(steel(25, 20, 55.5, 175.98), 8.24, 1.5, "20 x 60, C25, 176 kN.m");
    within(steel(25, 22, 55, 210), 9.95, 0.5, "22 x 60, C25, 210 kN.m");
    within(resistingMoment(grade(20), 0.20, 0.46, 8e-4) / 1.4e3, 96.50, 0.5, "momento resistente, 20 x 50 com 8 cm²");
    // Da apostila de torção, com as tabelas K: arredondam até 2%.
    within(steel(25, 20, 46, 68.08), 3.55, 2, "balanço 20 x 50");
    within(steel(25, 35, 46, 129.39), 7.03, 2.5, "viga 35 x 50");
    within(steel(30, 19, 36, 43.41), 2.89, 2, "viga 19 x 40, apoio");
    within(steel(35, 19, 56, 148.40), 6.63, 2.5, "viga 19 x 60, apoio P2");
    within(steel(35, 19, 56, 133.29), 5.71, 2, "viga 19 x 60, vão");
    within(steel(35, 19, 55, 172.20), 7.83, 1, "viga 19 x 60, apoio P6");
}

TEST(Published, DoubleSteelAndTeeBeams) {
    const auto a = requiredDouble(grade(25), 0.20, 0.45, 0.03, 219.8e3);
    within(a.tension * 1e4, 13.41, 0.5, "dupla 20 x 50, tração");
    within(a.compression * 1e4, 2.10, 0.5, "dupla 20 x 50, compressão");
    // O segundo só tem a conta pelas tabelas K, com Kc = 1,9 no lugar de 1,86: sobra mais para o aço comprimido.
    const auto b = requiredDouble(grade(30), 0.14, 0.54, 0.04, 259e3);
    within(b.tension * 1e4, 13.17, 1, "dupla 14 x 60, tração");
    within(b.compression * 1e4, 2.03, 12, "dupla 14 x 60, compressão");
    within(steel(20, 20, 45, 210, {1.00, 0.08}), 11.23, 0.5, "T com a linha neutra na mesa");
    within(steel(25, 18, 25, 112, {0.45, 0.07}), 12.20, 0.5, "T com a linha neutra na alma");
    within(steel(30, 10, 26.5, 18.9, {0.60, 0.04}), 1.64, 2, "nervura 10 x 29");
    within(resistingMoment(grade(20), 0.20, 0.80, 25.2e-4, {2.00, 0.08}) / 1.4e3, 604.31, 1, "T de 2,00 m, momento resistente");
    within(resistingMoment(grade(30), 0.20, 0.45, 20.8e-4, {1.20, 0.08}) / 1.4e3, 278.75, 1, "T de 1,20 m, momento resistente");
}

// Bastos, UNESP, Torção em vigas: cortante pelo modelo I e torção.
TEST(Published, ShearAndTorsion) {
    const auto p30 = grade(30), p35 = grade(35);
    within(shearCrushing(p30, 0.19, 0.36) / 1e3, 348.8, 0.5, "VRd2, 19 x 40");
    within(shearConcrete(p30, 0.19, 0.36) / 1e3, 59.5, 0.5, "Vc, 19 x 40");
    within(shearCrushing(p35, 0.19, 0.56) / 1e3, 617.1, 0.5, "VRd2, 19 x 60");
    within(shearConcrete(p35, 0.19, 0.56) / 1e3, 102.1, 0.5, "Vc, 19 x 60");
    within(minimumStirrups(p35, 0.19) * 1e4, 2.44, 0.5, "estribo mínimo, 19 x 60");
    // Força que o estribo mínimo resiste. No 19 x 40 a fonte escreve 1,95 cm²/m de mínimo, que é o do C25;
    // os 90,3 kN dela só saem com os 2,20 do C30.
    const auto least = [](const Params& p, double b, double d) { return (shearConcrete(p, b, d) + 0.9 * d * minimumStirrups(p, b) * fywd(p)) / 1e3; };
    within(least(p30, 0.19, 0.36), 90.3, 0.5, "VSd,mín, 19 x 40");
    within(least(p35, 0.19, 0.56), 156.4, 0.5, "VSd,mín, 19 x 60");
    // Eixo das barras de canto a 3,95 cm da face, como lá.
    const Tube tube = torsionTube(0.19, 0.40, 0.0395);
    within(tube.he * 100, 6.4, 1, "parede da seção vazada");
    within(tube.area * 1e4, 356.3, 0.5, "Ae, 19 x 40");
    within(torsionCrushing(p30, tube) / 10, 2150, 1, "TRd2, 19 x 40 (kN.cm)");
    within(14.36e3 / (2 * tube.area * fywd(p30)) * 1e4, 4.63, 0.5, "estribo de torção, 19 x 40");
    within(anchorageLength(grade(25), 0.0125, false) * 100, 67, 1, "ancoragem básica do φ12,5 em cima");
}

// Bastos, UNESP, Pilares: três intermediários de 50 x 20, C30, pela curvatura aproximada e pela rigidez.
// O aço de lá é lido em ábaco (ω com duas casas: 0,01 vale 0,5 cm²).
TEST(Published, ColumnsAgreeWithTheAbacus) {
    const auto need = [](double n, double m) {
        double low = 0, high = 0.02;
        for (int k = 0; k < 40; ++k) {
            const double area = (low + high) / 2;
            auto section = rectangleSection(0.50, 0.20);
            for (int i = 0; i < 5; ++i)
                for (int face : {-1, 1}) section.bars.push_back({-0.21 + 0.105 * i, 0.06 * face, area / 10});
            (capacityRatio(grade(30), section, n * 1e3, m * 1e3, 0) > 1 ? low : high) = area;
        }
        return high * 1e4;
    };
    // Diferença em ω, a grandeza que se lê: As = ω Ac fcd / fyd.
    const double unit = 1000 * (30 / 1.4) / (500 / 1.15);
    for (const auto& [n, m, area] : {std::array{1400.0, 53.20, 10.84}, std::array{1400.0, 44.53, 6.40}, std::array{1400.0, 99.40, 31.03},
                                     std::array{1400.0, 91.80, 27.09}, std::array{1960.0, 68.41, 29.56}, std::array{1960.0, 62.35, 27.09}}) {
        const double mine = need(n, m);
        std::cout << "[publicado] pilar " << n << " kN e " << m << " kN.m: " << area << " · SIGMA " << mine << "\n";
        EXPECT_NEAR(mine / unit, area / unit, 0.03) << n << ", " << m;
    }
    // E o equilíbrio à mão no primeiro: x = 16,2 cm, aço comprimido escoado, o outro quase sem tensão.
    const double y = 0.8 * 0.1624, sigma = 0.85 * 30e3 / 1.4, half = need(1400, 53.2) / 2e4, far = 210e6 * 0.0035 * (0.1624 - 0.16) / 0.1624;
    EXPECT_NEAR(sigma * 0.5 * y + half * (434783 + far), 1400, 0.01 * 1400);
    EXPECT_NEAR(sigma * 0.5 * y * (0.10 - y / 2) + half * (434783 - far) * 0.06, 53.2, 0.015 * 53.2);
}

namespace {
// Laje isolada com lados engastados: cópias iguais em volta fazem o engaste por simetria.
struct Isolated {
    double mx = 0, my = 0, topX = 0, topY = 0, w = 0;  // coeficientes: M / p lx² (%) e w · 12 EI / p lx⁴ (%)
};
Isolated isolated(double ratio, bool bothX, bool bothY) {
    const int nx = bothX ? 7 : 2, ny = bothY ? 7 : 2;
    std::vector<slabs::PlatePanel> panels;
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            slabs::PlatePanel q;
            q.x0 = i, q.x1 = i + 1, q.y0 = j * ratio, q.y1 = (j + 1) * ratio;
            q.rigidity = 1 / 0.96, q.load = {1, 1};
            panels.push_back(q);
        }
    const auto f = slabs::solvePlates(panels, 1.0 / 14)[static_cast<std::size_t>((bothY ? 3 : 0) * nx + (bothX ? 3 : 0))];
    Isolated out;
    for (const auto& q : f.points)
        out.mx = std::max(out.mx, 100 * q.mx[0]), out.my = std::max(out.my, 100 * q.my[0]), out.topX = std::max(out.topX, -100 * q.mx[0]),
        out.topY = std::max(out.topY, -100 * q.my[0]), out.w = std::max(out.w, 1200 * q.w[0]);
    return out;
}
}

// Bastos, UNESP, Lajes de concreto (2015): pavimento de dez lajes, momentos e flechas por coeficientes de tabela. As tabelas
// dão o momento no centro; o maior fica fora dele. A terceira coluna é uma solução por diferenças finitas feita
// à parte (malhas de 24 e 48, extrapoladas): é com ela que o programa tem de concordar.
TEST(Published, SlabMomentsAndDeflections) {
    struct Case {
        const char* name;
        double ratio;
        bool bothX, bothY;
        std::array<double, 5> table, exact;
    };
    for (const auto& c : {Case{"L2", 1.034, false, false, {2.94, 2.68, 7.43, 7.18, 2.72}, {3.24, 3.06, 7.26, 7.09, 2.71}},
                          Case{"L3", 1.119, false, false, {3.19, 2.67, 7.87, 7.36, 2.96}, {3.70, 3.05, 8.00, 7.39, 3.13}},
                          Case{"L5", 1.0, true, true, {2.02, 2.02, 5.15, 5.15, 1.49}, {2.11, 2.11, 5.13, 5.13, 1.46}},
                          Case{"L7", 1.259, false, true, {3.23, 2.64, 8.81, 7.36, 3.00}, {3.61, 2.86, 7.79, 7.30, 3.07}},
                          Case{"L8", 1.699, false, true, {4.84, 2.22, 10.34, 8.10, 4.59}, {5.38, 2.53, 10.48, 8.01, 4.68}},
                          Case{"L10", 1.35, false, false, {4.24, 2.45, 9.65, 7.88, 3.99}, {4.76, 2.87, 9.62, 7.87, 4.10}}}) {
        const auto r = isolated(c.ratio, c.bothX, c.bothY);
        const std::array<double, 5> mine{r.mx, r.my, r.topX, r.topY, r.w};
        static constexpr const char* names[] = {"Mx", "My", "M'x", "M'y", "flecha"};
        for (std::size_t k = 0; k < 5; ++k) {
            std::cout << "[publicado] " << c.name << " " << names[k] << ": " << c.table[k] << " · SIGMA " << mine[k] << " · diferenças finitas " << c.exact[k] << "\n";
            EXPECT_NEAR(mine[k], c.exact[k], 0.025 * c.exact[k]) << c.name << " " << names[k];
            // Contra a tabela: nunca bem menos, a não ser no M'x da L7, que lá foge das outras duas soluções.
            if (!(c.ratio == 1.259 && k == 2)) EXPECT_GT(mine[k], 0.96 * c.table[k]) << c.name << " " << names[k];
        }
    }
}

TEST(Published, SlabSteelShearAndCracking) {
    within(steel(25, 100, 10, 1.4 * 14.47), 5.07, 2, "L2, sobre o apoio");
    within(steel(25, 100, 11, 1.4 * 16.63), 5.30, 2, "L3, sobre o apoio");
    within(steel(25, 100, 9.5, 1.4 * 5.93), 2.10, 2, "L2, no vão");
    within(steel(30, 100, 7.7, 1.4 * 5.36), 2.34, 1, "marquise em balanço");
    within(steel(20, 8, 20.5, 9.03, {0.44, 0.04}), 1.06, 3, "laje nervurada, em X");
    within(steel(20, 8, 20, 7.21, {0.46, 0.04}), 0.83, 2, "laje nervurada, em Y");
    within(slabs::plainShear(grade(25), 0.08, 0.0078) / 1e3, 58.9, 0.5, "cortante sem estribos, L1");
    within(slabs::plainShear(grade(25), 0.065, 0.0034) / 1e3, 42.7, 0.5, "cortante sem estribos, L4");
    // L1, balanço de 10 cm fissurado: φ8 c/8, d = 8 cm, αe = 8,72.
    const auto cracked = crackedSection(1, {}, 0.08, 6.25e-4, 0, 0, 8.72);
    within(cracked.x * 100, 2.46, 0.5, "linha neutra no estádio II");
    within(cracked.inertia * 1e8, 2169, 0.5, "inércia no estádio II");
    const double equivalent = equivalentInertia(8333e-8, cracked.inertia, 8.18e3, 6.41e3);
    within(2408 * equivalent * 1e8, 12365173, 0.5, "rigidez equivalente de Branson (kN.cm²)");
    within(1 + kCreepGrowth, 0.82 / 0.35, 1.5, "flecha final / imediata");
}
