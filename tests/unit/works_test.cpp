// Muro de arrimo, consolo e reservatório: esforços contra soluções fechadas e exemplos publicados, e
// armaduras contra o equilíbrio.
#include "core/concrete/Formulas.h"
#include "core/works/Box.h"
#include "core/works/Common.h"
#include "core/works/Earth.h"
#include "core/works/Fields.h"
#include "core/works/Retaining.h"
#include "core/works/TankAnalysis.h"
#include "core/works/WorkDesign.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

using namespace viga;
using namespace viga::works;
using model::Corbel;
using model::RetainingWall;
using model::Tank;

namespace {
const Check* find(const WorkDesign& d, const std::string& start) {
    for (const auto& c : d.checks)
        if (c.name.starts_with(start)) return &c;
    return nullptr;
}
double areaIn(const WorkDesign& d, const std::string& label) {
    double out = 0;
    for (const auto& b : d.bars)
        if (b.label.starts_with(label)) out += concrete::barArea(b.diameter) / b.spacing;
    return out;
}
std::string all(const WorkDesign& d) {
    std::string out;
    for (const auto& e : d.errors) out += e + "\n";
    for (const auto& e : d.failures) out += e + "\n";
    return out;
}
}

TEST(Earth, CoefficientsMatchTheClassicFormulas) {
    EXPECT_NEAR(rankineActive(30), 1.0 / 3, 1e-12);
    EXPECT_NEAR(rankinePassive(30), 3, 1e-12);
    EXPECT_NEAR(coulombActive(30, 0, 0), 1.0 / 3, 1e-12) << "sem atrito na parede, Coulomb é Rankine";
    EXPECT_NEAR(coulombActive(30, 0, 30), 0.297, 5e-4) << "USP, PEF3405, coleção 9";
    EXPECT_NEAR(rankineActive(30, 30), std::cos(std::acos(-1.0) / 6), 1e-9) << "terreno no talude limite: K = cos φ";
    EXPECT_NEAR(rankineActive(27), 0.376, 1e-3);
    EXPECT_NEAR(atRest(30), 0.5, 1e-12);
}

// USP, PEF2405, exercício de classe "Empuxos e muros de arrimo": muro de 6,5 m, aterro de 27°, 5 kPa e
// 19 kN/m³, água a 2 m da base. O gabarito, com as pressões arredondadas, soma 47,3 + 52 + 7 + 20 = 127,3 kN/m.
TEST(Earth, ThrustWithCohesionAndWaterMatchesAPublishedAnswer) {
    RetainingWall w;
    w.friction = 27, w.cohesion = 5e3, w.soil = w.saturated = 19e3, w.surcharge = 0;
    const auto d = pressures(w, 6.5, 2);
    EXPECT_NEAR(thrust(d, 4.5).force, 47.3e3, 0.01 * 47.3e3);
    EXPECT_NEAR(thrust(d, 6.5, Share::Water).force, 20e3, 1);
    EXPECT_NEAR(thrust(d, 6.5).force, 127.3e3, 0.015 * 127.3e3);
    // O trecho tracionado pela coesão não puxa o muro: começa em 2c/(γ√K).
    EXPECT_NEAR(thrust(d, 2 * 5e3 / (19e3 * std::sqrt(rankineActive(27)))).force, 0, 1e-6);
}

TEST(Earth, ThrustMatchesTheTriangleAndTheRectangle) {
    RetainingWall w;
    w.surcharge = 12e3, w.friction = 30, w.soil = 18e3;
    const auto d = pressures(w, 5, 0);
    const double k = 1.0 / 3;
    EXPECT_NEAR(thrust(d, 5, Share::Earth).force, k * 18e3 * 25 / 2, 1e-6);
    EXPECT_NEAR(thrust(d, 5, Share::Earth).moment, k * 18e3 * 125 / 6, 1e-6);
    EXPECT_NEAR(thrust(d, 5, Share::Surcharge).force, k * 12e3 * 5, 1e-6);
    EXPECT_NEAR(thrust(d, 5, Share::Surcharge).moment, k * 12e3 * 12.5, 1e-6);
    // Até o meio.
    EXPECT_NEAR(thrust(d, 2, Share::Earth).moment, k * 18e3 * 8 / 6, 1e-6);
}

// Aveiro, UNESP Ilha Solteira, 2022: N = 155,8 kN/m a 0,996 m da ponta, base de 2,50 m: 100,3 e 24,3 kPa.
TEST(Retaining, SoilContactMatchesAPublishedExample) {
    const double x = (239.3 - 84.1) / 155.8;
    const Contact c = contactOf(155.8e3, x, 2.5);
    EXPECT_NEAR(c.left, 100.3e3, 0.4e3);
    EXPECT_NEAR(c.right, 24.3e3, 0.4e3);
    EXPECT_DOUBLE_EQ(c.length, 2.5);
    // Fora do terço médio, o triângulo tem a resultante no centro dele.
    const Contact part = contactOf(100e3, 0.5, 2.5);
    EXPECT_NEAR(part.length, 1.5, 1e-12);
    EXPECT_NEAR(part.left * part.length / 2, 100e3, 1e-6);
    EXPECT_EQ(contactOf(100e3, -0.1, 2.5).length, 0);
}

TEST(Retaining, StabilityFollowsStatics) {
    // Muro em L invertido, com parede de espessura constante: tudo à mão.
    RetainingWall w;
    w.height = 4, w.top = w.bottom = 0.3, w.base = 0.4, w.toe = 0.8, w.heel = 1.7, w.friction = 30, w.soil = 18e3, w.surcharge = 10e3;
    w.baseFriction = 30, w.interface = 1;
    const auto s = stabilityOf(w, 25e3);
    ASSERT_EQ(s.cases.size(), 2u) << "a sobrecarga com e sem peso sobre o talão";
    const double b = 2.8, k = 1.0 / 3, stem = 25e3 * 0.3 * 3.6, base = 25e3 * 0.4 * b, soil = 18e3 * 1.7 * 3.6;
    const double push = k * (18e3 * 8 + 10e3 * 4), over = k * (18e3 * 64 / 6 + 10e3 * 8), held = stem * 0.95 + base * 1.4 + soil * 1.95;
    const auto& bare = s.cases[0];
    EXPECT_NEAR(bare.normal(), stem + base + soil, 1);
    EXPECT_NEAR(bare.push, push, 1);
    EXPECT_NEAR(bare.over, over, 1);
    EXPECT_NEAR(bare.turn(), held / over, 1e-6);
    EXPECT_NEAR(bare.slide(), (stem + base + soil) * std::tan(std::acos(-1.0) / 6) / push, 1e-6);
    EXPECT_NEAR(s.cases[1].normal() - bare.normal(), 10e3 * 1.7, 1);
    EXPECT_GT(s.cases[1].turn(), bare.turn()) << "o peso da sobrecarga ajuda: por isso o caso sem ele também vale";
    EXPECT_NEAR(s.stem.m, k * (18e3 * std::pow(3.6, 3) / 6 + 10e3 * 3.6 * 3.6 / 2), 1);
    // Equilíbrio do nó: ponta + talão = pé da parede, com o empuxo da altura da base e os pesos da parede.
    const auto q = slabsOf(w, 25e3, false, 1, 1);
    const double middle = 0.95;  // eixo da parede
    double right = 0;
    {
        // Momento de tudo o que está à esquerda e à direita da parede, em torno do eixo dela, no fundo da base.
        const Contact c = bare.contact;
        double soilMoment = 0;
        for (int i = 0; i < 20000; ++i) {
            const double x = (i + 0.5) * b / 20000;
            soilMoment += c.at(x) * b / 20000 * (middle - x);
        }
        right = soilMoment + base * (1.4 - middle) + soil * (1.95 - middle);
    }
    EXPECT_NEAR(right, over, 0.001 * over) << "o solo e os pesos equilibram o tombamento";
    EXPECT_GT(q.toe.m, 0);
    EXPECT_GT(q.heel.m, 0);
    // A ponta: trapézio do solo menos o peso dela.
    const double p0 = bare.contact.left, p1 = bare.contact.at(0.8);
    EXPECT_NEAR(q.toe.m, 0.64 / 6 * (2 * p0 + p1) - 25e3 * 0.4 * 0.32, 1e-3 * q.toe.m);
    EXPECT_NEAR(q.toe.v, (p0 + p1) / 2 * 0.8 - 25e3 * 0.4 * 0.8, 1e-3 * q.toe.v);
}

TEST(Retaining, WaterSlopeAndPassiveAct) {
    RetainingWall w;
    w.height = 4, w.top = w.bottom = 0.3, w.base = 0.4, w.toe = 0.8, w.heel = 1.7, w.surcharge = 0;
    const auto dry = stabilityOf(w, 25e3).cases.front();
    auto wet = w;
    wet.water = 2;
    const auto s = stabilityOf(wet, 25e3).cases.front();
    EXPECT_NEAR(s.lifted, 10e3 * 2 * 2.8 / 2, 1);
    EXPECT_LT(s.turn(), 0.75 * dry.turn());
    EXPECT_LT(s.slide(), 0.75 * dry.slide());
    auto leaning = w;
    leaning.slope = 20;
    const auto t = stabilityOf(leaning, 25e3).cases.front();
    const double high = 4 + 1.7 * std::tan(20 * std::acos(-1.0) / 180);
    EXPECT_NEAR(t.push, rankineActive(30, 20) * std::cos(20 * std::acos(-1.0) / 180) * 18e3 * high * high / 2, 1);
    EXPECT_LT(t.slide(), dry.slide());
    auto keyed = w;
    keyed.keyWidth = 0.3, keyed.keyDepth = 0.4, keyed.front = 0.6, keyed.passive = 0.5;
    const auto k = stabilityOf(keyed, 25e3).cases.front();
    EXPECT_NEAR(k.resisting - dry.resisting, 0.5 * 18e3 * 3 * 1 / 2 + 25e3 * 0.12 * std::tan(20 * std::acos(-1.0) / 180), 1);
}

TEST(Retaining, SteelCarriesTheMomentsAndIsAnchored) {
    RetainingWall w;
    w.height = 4, w.toe = 0.8, w.heel = 1.8, w.bottom = 0.30, w.base = 0.35, w.surcharge = 10e3, w.interface = 1;
    Concrete c;
    c.modulus = 24e9;
    const auto d = designWall(w, c);
    ASSERT_TRUE(d.ok()) << all(d);
    const auto p = paramsOf(c, w.crack);
    const double stem = areaIn(d, "vertical, lado da terra");
    EXPECT_GE(concrete::resistingMoment(p, 1, 0.30 - 0.03 - 0.0125, stem), 1.4 * stabilityOf(w, c.weight).stem.m * 0.98);
    // Cada barra cortada em cima ainda deixa momento bastante para a altura em que para.
    std::vector<const Bar*> uprights;
    for (const auto& b : d.bars)
        if (b.label.starts_with("vertical, lado da terra")) uprights.push_back(&b);
    ASSERT_EQ(uprights.size(), 2u) << "metade para antes do topo";
    const double stop = uprights[1]->shape.back().y - w.base - 1.5 * 0.3;
    EXPECT_GE(concrete::resistingMoment(p, 1, thicknessAt(w, stop) - 0.03 - 0.00625, stem / 2), 1.4 * stemAt(w, stop).m);
    // Ancoragem abaixo do topo da base.
    const auto& path = uprights[0]->shape;
    EXPECT_GE(path[1].y > 0 ? (path[2].y - path[1].y) + std::abs(path[1].x - path[0].x) : 0, concrete::anchorageLength(p, uprights[0]->diameter, true) - 1e-9);
    for (const auto& b : d.bars) {
        EXPECT_GT(b.count, 0) << b.label;
        EXPECT_GT(b.length, 0) << b.label;
        for (const auto& line : b.lines)
            for (const auto& q : line) {
                EXPECT_GE(q.y, 0.03 - 1e-9) << b.label;
                EXPECT_LE(q.y, 4 - 0.03 + 1e-9) << b.label;
            }
    }
    // Muro que não atende diz por quê.
    auto weak = w;
    weak.heel = 0.4;
    const auto bad = designWall(weak, c);
    EXPECT_FALSE(bad.ok());
    EXPECT_NE(all(bad).find("tombamento"), std::string::npos);
    EXPECT_NE(all(bad).find("deslizamento"), std::string::npos);
}

TEST(Retaining, SuggestionPassesAndIsTight) {
    for (double h : {2.0, 3.5, 5.0}) {
        RetainingWall w;
        w.height = h;
        ASSERT_TRUE(suggestWall(w, {})) << h;
        const auto d = designWall(w, {});
        EXPECT_TRUE(d.ok()) << all(d);
        EXPECT_EQ(w.height, h);
        auto less = w;
        less.heel -= 0.25;
        EXPECT_FALSE(designWall(less, {}).ok()) << "base mais curta não atende: " << h;
    }
}

// UNESP, dimensionamento de consolos pela NBR 9062: b = 19, h = 40, a = 13,5 cm, Vd = 107,78 kN, Hd = 22 kN, C25.
// Resultado: consolo muito curto, tirante de 1,92 cm² em φ8 e costura de metade.
TEST(CorbelDesign, MatchesAPublishedExample) {
    Corbel b;
    b.width = 0.19, b.height = 0.40, b.edge = 0.25, b.column = 0.40, b.reach = 0.25, b.distance = 0.135, b.plate = 0.10, b.plateWidth = 0.12;
    b.gammaN = 1, b.dead = 107.78e3 / 1.4, b.live = 0, b.share = false, b.horizontal = 22e3 / 1.4, b.phi = 0.008;
    Concrete c;
    c.weight = 1, c.cover = 0.025;
    const auto d = designCorbel(b, c);
    const auto* tie = find(d, "Tirante, área");
    ASSERT_TRUE(tie) << all(d);
    EXPECT_NEAR(tie->value, 1.92, 0.01);
    EXPECT_NEAR(tie->limit, 2.01, 0.01) << "4 pernas de φ8";
    EXPECT_NEAR(find(d, "a/d")->value, 0.37, 0.01);
    const auto* shear = find(d, "Tensão de cisalhamento");
    ASSERT_TRUE(shear);
    EXPECT_NEAR(shear->value, 1.54, 0.02);
    EXPECT_TRUE(d.ok()) << all(d);
}

TEST(CorbelDesign, ShortCorbelIsATruss) {
    Corbel b;
    b.width = 0.30, b.height = 0.45, b.distance = 0.30, b.reach = 0.50, b.edge = 0.25, b.dead = 150e3, b.live = 50e3, b.share = false, b.horizontal = 0, b.gammaN = 1.1;
    Concrete c;
    c.weight = 0;
    const auto d = designCorbel(b, c);
    const auto* tie = find(d, "Tirante, área");
    ASSERT_TRUE(tie) << all(d);
    const double ratio = find(d, "a/d")->value, vd = 1.1 * 1.4 * 200e3, depth = 0.30 / ratio;
    ASSERT_GT(ratio, 0.5);
    EXPECT_NEAR(tie->value * 1e-4, (0.1 + ratio) * vd / 434.78e6, 1e-7);
    // Treliça de braço 0,9d: o tirante da fórmula cobre a/z, e a biela tem 0,2d.
    EXPECT_GE((0.1 + ratio), ratio / 0.9 - 1e-9);
    const double strut = vd * std::hypot(0.9, ratio) / 0.9 / (0.30 * 0.2 * depth);
    EXPECT_NEAR(find(d, "Tensão na biela")->value * 1e6, strut, 1e-3 * strut);
    // Alto demais para a altura: vira viga em balanço, e o programa recusa.
    b.distance = 0.50, b.reach = 0.65;
    const auto beam = designCorbel(b, c);
    EXPECT_NE(all(beam).find("viga em balanço"), std::string::npos);
    // Junta lisa pede mais tirante que concretar junto.
    Corbel cast;
    auto smooth = cast;
    smooth.joint = 2;
    EXPECT_GT(find(designCorbel(smooth, {}), "Tirante, área")->value, 1.3 * find(designCorbel(cast, {}), "Tirante, área")->value);
    ASSERT_TRUE(suggestCorbel(cast, {}));
    EXPECT_TRUE(designCorbel(cast, {}).ok());
}

namespace {
struct Cube {
    box::Model m;
    std::vector<int> outward{-1, 1, 1, -1, -1, 1};
    Cube(double a, double b, double h, double poisson, int nz) {
        const auto g = [](double l, int n) {
            std::vector<double> v;
            for (int i = 0; i <= n; ++i) v.push_back(l * i / n);
            return v;
        };
        m.grid = {g(a, 20), g(b, 20), g(h, nz)};
        const auto add = [&](int x, int y, int z, int u, int v, int cu, int cv) {
            box::Panel p;
            p.origin[0] = x, p.origin[1] = y, p.origin[2] = z, p.axisU = u, p.axisV = v, p.cellsU = cu, p.cellsV = cv;
            p.stiffness = slabs::PlateStiffness::isotropic(1e6, poisson);
            m.panels.push_back(p);
        };
        add(0, 0, 0, 0, 1, 20, 20), add(0, 0, nz, 0, 1, 20, 20), add(0, 0, 0, 0, 2, 20, nz), add(0, 20, 0, 0, 2, 20, nz), add(0, 0, 0, 1, 2, 20, nz), add(20, 0, 0, 1, 2, 20, nz);
    }
    std::vector<box::Field> press(double p) {
        box::Loading l;
        l.pressure = [this, p](std::size_t i, double, double) { return p * outward[i]; };
        return box::solve(m, {l}).at(0);
    }
};
}

TEST(TankBox, CubeUnderPressureIsAClampedPlate) {
    // Por simetria as arestas não giram: placa quadrada engastada de Timoshenko (ν = 0,3), 0,0513 e 0,0231.
    Cube c(2, 2, 2, 0.3, 20);
    const auto f = c.press(1000);
    for (std::size_t k = 0; k < 6; ++k) {
        const auto& n = f[k].nodes;
        EXPECT_NEAR(c.outward[k] * n[10 * 21].mu, -0.0513 * 4000, 0.01 * 0.0513 * 4000) << k;
        EXPECT_NEAR(c.outward[k] * n[10 * 21 + 10].mu, 0.0231 * 4000, 0.01 * 0.0231 * 4000) << k;
        EXPECT_NEAR(std::abs(f[k].total[0] + f[k].total[1] + f[k].total[2] + f[k].total[3]), 4000, 40) << "a pressão toda chega às arestas";
    }
}

TEST(TankBox, TallBoxIsAClosedFrame) {
    // Longe do fundo e da tampa, a faixa horizontal é um quadro fechado: M no canto = p (a³ + b³) / 12 (a + b).
    Cube c(2, 4, 12, 0.2, 60);
    const auto f = c.press(1000);
    const double corner = 1000.0 * (8 + 64) / 12 / 6, row = 30 * 21;
    const auto at = [&](std::size_t k, int i) { return c.outward[k] * f[k].nodes[static_cast<std::size_t>(row) + static_cast<std::size_t>(i)].mu; };
    EXPECT_NEAR(at(2, 0), -corner, 0.015 * corner);
    EXPECT_NEAR(at(4, 0), -corner, 0.015 * corner) << "o mesmo momento dos dois lados do canto";
    EXPECT_NEAR(at(4, 10), 1000.0 * 16 / 8 - corner, 0.015 * corner);
    EXPECT_NEAR(at(2, 10), 1000.0 * 4 / 8 - corner, 0.03 * corner);
}

TEST(TankAnalysis, PullsBalanceTheWater) {
    // Cortando a caixa cheia ao meio, as trações do fundo, da tampa e das duas paredes seguram o empuxo na ponta.
    Tank t;
    t.lx = 4, t.ly = 3, t.height = 2.5, t.water = 2.5;
    const auto r = analyzeTank(t, {});
    ASSERT_EQ(r.fields.size(), 1u);
    const auto sum = [](const std::vector<double>& v, const std::vector<double>& x) {
        double s = 0;
        for (std::size_t i = 1; i < v.size(); ++i) s += (v[i] + v[i - 1]) / 2 * (x[i] - x[i - 1]);
        return s;
    };
    double whole = 0;
    for (std::size_t i = 0; i < r.panels.size(); ++i) {
        const auto part = r.panels[i].part;
        if (part == Part::Long) whole += sum(r.pulls[0][i].alongU, r.model.grid[2]);
        if (part == Part::Bottom || part == Part::Lid) whole += sum(r.pulls[0][i].alongU, r.model.grid[1]);
    }
    const double level = 2.5 + t.bottom / 2;  // a pressão vai até o eixo do fundo
    const double push = r.b * (10e3 * 2.5 * 2.5 / 2 + 10e3 * 2.5 * t.bottom / 2);
    EXPECT_NEAR(whole, push, 0.04 * push) << level;
    // E as paredes carregam o fundo cheio e a tampa.
    double hung = 0;
    for (std::size_t i = 0; i < r.panels.size(); ++i)
        if (r.panels[i].part == Part::Bottom)
            for (double v : r.fields[0][i].total) hung -= v;
    const double floor = (r.bottomLoad + 10e3 * 2.5) * r.a * r.b;
    EXPECT_NEAR(hung, floor, 0.02 * floor);
}

// Bassanezi, UTFPR Toledo, 2018, Edifício Capanema: duas células de 2,67 × 2,34 m entre eixos de 2,845 e 2,50 m,
// paredes e fundo de 18 cm, C40, água a 3,44 m. Momentos de engaste já compatibilizados por tabelas: 11,9
// (parede × parede), 12,3 e 11,1 (paredes × fundo) kN·m/m. Paredes-viga: 50,9, 37,8 e 62,2 kN·m.
TEST(TankAnalysis, MatchesAPublishedTank) {
    Tank t;
    t.cells = 2, t.lx = 2.665, t.ly = 2.32, t.height = t.water = 3.44, t.wall = t.bottom = 0.18, t.lid = 0.13, t.live = 0.5e3;
    Concrete c;
    c.fck = 40e6, c.modulus = 38.25e9, c.cover = 0.045;
    const auto r = analyzeTank(t, c);
    ASSERT_EQ(r.fields.size(), 2u);
    double longFoot = 0, endFoot = 0, corner = 0;
    for (std::size_t i = 0; i < r.panels.size(); ++i) {
        const auto& p = r.panels[i];
        const auto& shape = r.model.panels[i];
        const auto& nodes = r.fields[0][i].nodes;
        if (p.part != Part::Long && p.part != Part::End) continue;
        double foot = 0, side = 0;
        for (int k = 0; k <= shape.cellsU; ++k) foot = std::max(foot, -p.outward * nodes[static_cast<std::size_t>(k)].mv);
        for (int j = 0; j <= shape.cellsV; ++j)
            for (int k : {0, shape.cellsU}) side = std::max(side, -p.outward * nodes[static_cast<std::size_t>(j * (shape.cellsU + 1) + k)].mu);
        (p.part == Part::Long ? longFoot : endFoot) = std::max(p.part == Part::Long ? longFoot : endFoot, foot);
        corner = std::max(corner, side);
    }
    std::cout << "[Capanema] parede × fundo " << longFoot / 1e3 << " e " << endFoot / 1e3 << " (12,3 e 11,1), parede × parede " << corner / 1e3 << " (11,9)\n";
    EXPECT_NEAR(longFoot, 12.3e3, 0.20 * 12.3e3);
    EXPECT_NEAR(endFoot, 11.1e3, 0.20 * 11.1e3);
    EXPECT_NEAR(corner, 11.9e3, 0.25 * 11.9e3);
}

TEST(TankDesign, SteelCarriesMomentAndPull) {
    const Concrete c;
    const auto p = paramsOf(c, 0);
    // Flexo-tração: o equilíbrio no eixo da peça fecha com o aço dado.
    const double h = 0.20, d = 0.165, arm = d - h / 2, fyd = concrete::fyd(p);
    for (const auto& [m, n] : {std::pair{20e3, 50e3}, std::pair{5e3, 200e3}, std::pair{0.0, 100e3}, std::pair{30e3, 0.0}}) {
        const Pair s = tensionSteel(p, h, d, m, n);
        if (s.far > 0) {
            EXPECT_NEAR((s.near + s.far) * fyd, n, 1e-6 * n);
            EXPECT_NEAR((s.near - s.far) * fyd * arm, m, 1e-6 * n);
        } else {
            const double steel = s.near * fyd, block = steel - n, y = block / (concrete::blockStress(p) * 1);
            EXPECT_NEAR(steel * arm + block * (h / 2 - y / 2), m, 1e-3 * m) << m << ", " << n;
        }
    }
    EXPECT_NEAR(serviceStress(h, d, 5e-4, 0, 100e3, 24e9), 100e3 / 2 / 5e-4, 1) << "tração pura: metade em cada face";
}

TEST(TankDesign, HatchIsFramedByTheSteelItCuts) {
    Concrete c;
    c.modulus = 24e9;
    for (int cells : {1, 2}) {
        Tank t;
        t.cells = cells, t.lid = 0.12;
        const auto framed = designTank(t, c);
        auto closed = t;
        closed.hatch = 0;
        const auto plain = designTank(closed, c);
        ASSERT_TRUE(framed.ok()) << all(framed);
        EXPECT_GT(framed.steelMass, plain.steelMass);
        EXPECT_EQ(framed.bars.size(), plain.bars.size() + 5) << "duas direções, duas faces e os cantos";
        for (const char* way : {"em X", "em Y"})
            for (const char* face : {", embaixo", ", em cima"}) {
                const Bar *mesh = nullptr, *around = nullptr;
                for (const auto& b : framed.bars) {
                    if (b.label == std::string("Tampa, ") + way + face) mesh = &b;
                    if (b.label == std::string("Tampa, reforço da abertura, ") + way + face) around = &b;
                }
                ASSERT_TRUE(mesh && around) << way << face;
                // Tudo o que a abertura corta volta em volta dela, e ancorado além dela.
                EXPECT_GE(around->count / cells * concrete::barArea(around->diameter), t.hatch * concrete::barArea(mesh->diameter) / mesh->spacing - 1e-12);
                EXPECT_GE(around->length, t.hatch + 2 * concrete::anchorageLength(paramsOf(c, 0), around->diameter, true) - 1e-9);
            }
    }
    Tank wide;
    wide.lx = wide.ly = 1.5, wide.hatch = 0.8;
    EXPECT_FALSE(designTank(wide, c).errors.empty()) << "abertura grande demais para a tampa";
}

// Medidas ao acaso: nada de número inválido, e toda barra do desenho fica dentro do concreto.
TEST(WorksStress, RandomPiecesNeverBreakTheRules) {
    unsigned seed = 12345;
    const auto random = [&seed](double low, double high) {
        seed = seed * 1664525u + 1013904223u;
        return low + (high - low) * (seed >> 8) / 16777216.0;
    };
    for (int kind = 0; kind < 3; ++kind) {
        int valid = 0;
        for (int i = 0; i < (kind == 1 ? 150 : 3000); ++i) {
            model::Work w;
            if (kind == 1) w.data = model::Tank{};
            if (kind == 2) w.data = model::Corbel{};
            for (auto& field : fieldsOf(w)) {
                if (random(0, 1) < 0.4 || field.key == "phi") continue;
                if (auto* const* flag = std::get_if<bool*>(&field.at)) **flag = random(0, 1) < 0.5;
                else if (auto* const* choice = std::get_if<int*>(&field.at)) **choice = std::max(field.choices.front().empty() ? 1 : 0, static_cast<int>(random(0, static_cast<double>(field.choices.size()) - 0.001)));
                else if (double& v = **std::get_if<double*>(&field.at); v > 0) v *= std::exp(random(-0.6, 0.6));
                else if (field.unit == "m" || field.unit == "cm") v = random(0, 1.2);
            }
            if (!model::workError(w).empty()) continue;
            ++valid;
            Concrete c;
            c.cover = w.cover, c.modulus = 25e9;
            const auto d = std::visit([&](const auto& data) {
                using T = std::decay_t<decltype(data)>;
                if constexpr (std::is_same_v<T, RetainingWall>) return designWall(data, c);
                else if constexpr (std::is_same_v<T, Tank>) return designTank(data, c);
                else return designCorbel(data, c);
            }, w.data);
            ASSERT_GT(d.volume, 0);
            ASSERT_TRUE(std::isfinite(d.steelMass));
            for (const auto& check : d.checks) ASSERT_TRUE(std::isfinite(check.value) && std::isfinite(check.limit)) << check.name;
            if (!d.ok()) continue;
            for (const auto& bar : d.bars) {
                ASSERT_GT(bar.count, 0) << bar.label;
                ASSERT_GT(bar.length, 0.05) << bar.label;
                if (bar.view < 0) continue;
                const auto inside = [&](const works::Point& p) {
                    bool in = false;
                    for (const auto& line : d.views[static_cast<std::size_t>(bar.view)].outlines)
                        for (std::size_t a = 0, b = line.size() - 1; a < line.size(); b = a++)
                            if ((line[a].y > p.y) != (line[b].y > p.y) && p.x < (line[b].x - line[a].x) * (p.y - line[a].y) / (line[b].y - line[a].y) + line[a].x) in = !in;
                    return in;
                };
                for (const auto& line : bar.lines)
                    for (std::size_t j = 1; j < line.size(); ++j)
                        for (int t = 0; t <= 10; ++t)
                            ASSERT_TRUE(inside({line[j - 1].x + (line[j].x - line[j - 1].x) * t / 10, line[j - 1].y + (line[j].y - line[j - 1].y) * t / 10})) << d.name << " " << bar.label;
                for (const auto& q : bar.dots) ASSERT_TRUE(inside(q)) << bar.label;
            }
        }
        EXPECT_GT(valid, 30) << kind;
    }
}

TEST(TankDesign, CommonTanksCloseAndReportFailures) {
    Concrete c;
    c.modulus = 24e9, c.cover = 0.03;
    for (int place : {0, 1, 2})
        for (int cells : {1, 2}) {
            Tank t;
            t.place = place, t.cells = cells, t.lx = 3, t.ly = 3, t.height = 2.5, t.water = 2.3, t.wall = 0.20, t.bottom = 0.20, t.buried = 2.2, t.lid = 0.10;
            const auto d = designTank(t, c);
            EXPECT_TRUE(d.ok()) << place << cells << "\n" << all(d);
            EXPECT_GT(d.bars.size(), 10u);
            EXPECT_GT(d.steelMass / d.volume, 40) << place;
            EXPECT_LT(d.steelMass / d.volume, 160) << place;
            for (const auto& b : d.bars) EXPECT_GT(b.length * b.count, 0) << b.label;
        }
    // Um lençol alto levanta o reservatório vazio.
    Tank t;
    t.place = 2, t.buried = 2.5, t.groundwater = 2.4;
    const auto lifted = designTank(t, c);
    ASSERT_TRUE(find(lifted, "Segurança à flutuação"));
    EXPECT_FALSE(find(lifted, "Segurança à flutuação")->ok());
    // Alto e fino demais.
    Tank big;
    big.lx = big.ly = 8, big.height = big.water = 6, big.wall = 0.15;
    EXPECT_FALSE(designTank(big, c).ok());
    Tank tuned;
    tuned.lx = 5, tuned.ly = 4, tuned.height = 3, tuned.water = 2.8, tuned.wall = 0.15;
    ASSERT_TRUE(suggestTank(tuned, c));
    EXPECT_TRUE(designTank(tuned, c).ok());
}
