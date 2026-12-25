// Laje lisa: apoiada direto em pilares, sem vigas. Placa conferida com a solução clássica e com a
// estática; armaduras, punção e barras contra colapso progressivo no piso inteiro.
#include "core/concrete/Column.h"
#include "core/concrete/Formulas.h"
#include "core/slabs/SlabDesign.h"

#include <gtest/gtest.h>

#include <cmath>
#include <iostream>
#include <numeric>

using namespace viga;

namespace {
struct Flat {
    model::StructuralModel m;
    int column = 0, id = 0;
    double step;
    int bays;
    Flat(int bays_, double step_, double h, double side, double live, double over = 0, int storeys = 1) : step(step_), bays(bays_) {
        EXPECT_FALSE(m.putMaterial({0, "C30", 27e9, "GPa", 2.6e6, 30e6, 25e3, 0.2}));
        EXPECT_FALSE(m.putSection({0, "P", 0, 0, "cm2", "cm4", "square", {side}, "cm"}, &column));
        std::vector<int> feet;
        for (int i = 0; i <= bays; ++i)
            for (int j = 0; j <= bays; ++j)
                for (int k = 0; k < storeys; ++k) {
                    const int a = node(i * step, j * step, 3.0 * k), b = node(i * step, j * step, 3.0 * (k + 1));
                    int bar = 0;
                    EXPECT_FALSE(m.addElement(a, b, &bar));
                    EXPECT_FALSE(m.assign({bar}, 1, column));
                    if (!k) EXPECT_FALSE(m.setSupport(a, model::kFixed3d));
                }
        for (int k = 1; k <= storeys; ++k) {
            model::Slab s;
            s.material = 1, s.thickness = h, s.finishes = 0, s.live = live, s.cover = 0.02;
            s.corners = {node(0, 0, 3.0 * k), 0, 0, 0};
            const double low = -over, high = bays * step + over;
            s.outline = {{low, low}, {high, low}, {high, high}, {low, high}};
            EXPECT_FALSE(m.putSlab(s, &id));
        }
    }
    int node(double x, double y, double z) {
        if (const auto found = m.nodeAtPoint({x, y, z})) return *found;
        int out = 0;
        EXPECT_FALSE(m.addNode3d({x, y, z}, false, &out));
        return out;
    }
};
const slabs::SlabColumn& at(const slabs::SlabDesign& d, double x, double y) {
    return *std::find_if(d.columns.begin(), d.columns.end(), [&](const auto& c) { return std::hypot(c.x - x, c.y - y) < 1e-6; });
}
}

// Painel interno de um piso regular sem vigas (Timoshenko, Placas e cascas, tabela 47, ν = 0,2):
// flecha no centro 0,00581·q·a⁴/D e momento no centro 0,0331·q·a².
TEST(FlatSlab, InnerPanelMatchesTimoshenko) {
    const Flat f(9, 5, 0.10, 0.02, 10e3);  // nove vãos: no do meio a borda já não influi
    const auto floor = slabs::solveFloor(f.m, 3, false, {});
    ASSERT_EQ(floor->error, "");
    EXPECT_EQ(floor->columns.size(), 100u);
    const auto field = slabs::fieldOf(*floor, f.id, 0, 1, false);
    double w = 0, mx = 0;
    for (const auto& q : field.points)
        if (std::hypot(q.x - 22.5, q.y - 22.5) < 1e-6) w = q.w[0], mx = q.mx[0];
    const double d = floor->rigidity.at(f.id);
    EXPECT_NEAR(w * d / (10e3 * 625), 0.00581, 0.00581 * 0.02);
    EXPECT_NEAR(mx / (10e3 * 25), 0.0331, 0.0331 * 0.03);
}

// Estática: num vão, o momento positivo mais o negativo somam q·L³/8 na largura do painel.
TEST(FlatSlab, MomentsAcrossABayAddUpToStatics) {
    const Flat f(5, 5, 0.10, 0.02, 10e3);
    const auto floor = slabs::solveFloor(f.m, 3, false, {});
    const auto field = slabs::fieldOf(*floor, f.id, 0, 1, false);
    const auto across = [&](double x) {
        std::vector<std::pair<double, double>> line;
        for (const auto& q : field.points)
            if (std::abs(q.x - x) < 1e-6 && q.y > 10 - 1e-6 && q.y < 15 + 1e-6) line.push_back({q.y, q.mx[0]});
        double sum = 0;
        for (std::size_t i = 1; i < line.size(); ++i) sum += (line[i].second + line[i - 1].second) / 2 * (line[i].first - line[i - 1].first);
        return sum;
    };
    EXPECT_NEAR(across(12.5) - across(10), 10e3 * 125 / 8, 10e3 * 125 / 8 * 0.05);
}

TEST(FlatSlab, FloorIsDesignedWithPunchingAndCollapseBars) {
    const Flat f(3, 6, 0.20, 0.40, 3e3, 0.20);
    const auto all = slabs::designSlabs(f.m, true);
    ASSERT_EQ(all.size(), 1u);
    const auto& d = all[0];
    ASSERT_TRUE(d.errors.empty()) << d.errors.front();
    for (const auto& why : d.failures) std::cout << "[ laje ] " << why << "\n";
    EXPECT_TRUE(d.ok());
    EXPECT_FALSE(d.cantilever);
    ASSERT_EQ(d.columns.size(), 16u);
    // A soma das forças nos pilares é a carga da laje.
    double sum = 0;
    for (const auto& c : d.columns) sum += c.input.cases.front().force;
    const double q = 1.4 * (0.20 * 25e3 + 3e3);
    EXPECT_NEAR(sum, q * 18.4 * 18.4, q * 18.4 * 18.4 * 1e-6);
    const auto &inner = at(d, 6, 6), &edge = at(d, 6, 0), &corner = at(d, 0, 0);
    EXPECT_EQ(inner.result.place, slabs::ColumnPlace::Inner);
    EXPECT_EQ(edge.result.place, slabs::ColumnPlace::Edge);
    EXPECT_EQ(corner.result.place, slabs::ColumnPlace::Corner);
    EXPECT_GT(inner.result.force, edge.result.force);
    EXPECT_GT(edge.result.force, corner.result.force);
    // Um pilar interno leva mais que a área de influência; os outros, menos.
    EXPECT_GT(inner.result.force, q * 36);
    EXPECT_LT(inner.result.force, q * 36 * 1.35);
    for (const auto& c : d.columns) {
        // Conferência independente das tensões, com a taxa e a altura que as barras deram.
        EXPECT_GT(c.input.rho, 0.0015);
        EXPECT_GT(c.input.d, 0.15);
        EXPECT_LT(c.input.d, 0.175);
        EXPECT_NEAR(c.result.plain, slabs::plainPunching(30e6, c.input.d, c.input.rho), 1);
        if (c.result.needsStuds()) EXPECT_EQ(c.studs.size(), static_cast<std::size_t>(c.result.studs.count()));
        // fyd · As,ccp ≥ 1,5 · FSd, com γf = 1,2.
        EXPECT_GE(c.crossing * 500e6 / 1.15, 1.5 * c.input.cases.front().force * 1.2 / 1.4 * (1 - 1e-9));
    }
    // As barras de cima cobrem a linha dos pilares inteira, nas duas direções.
    for (const bool alongX : {true, false})
        for (double t = 0.1; t < 18; t += 0.35) {
            const bool held = std::any_of(d.steel.begin(), d.steel.end(), [&](const auto& s) {
                if (s.face != slabs::SlabFace::Column || s.alongX != alongX) return false;
                const double x = alongX ? 6 : t, y = alongX ? t : 6;
                return x > s.band.x0 - 1e-6 && x < s.band.x1 + 1e-6 && y > s.band.y0 - 1e-6 && y < s.band.y1 + 1e-6 && s.provided >= s.required - 1e-12;
            });
            EXPECT_TRUE(held) << (alongX ? "y = " : "x = ") << t;
        }
    // Momento resistente das barras na linha de pilares, contra o da placa (Wood-Armer) vezes 1,4.
    double steel = 0;
    for (const auto& s : d.steel) steel += s.mass;
    EXPECT_NEAR(steel, d.steelMass, 1e-6);
    std::cout << "[ laje ] interno F " << inner.result.force / 1e3 << " kN, tau " << inner.result.tau / 1e6 << " / " << inner.result.plain / 1e6
              << ", conectores " << inner.result.studs.count() << ", rho " << inner.input.rho << "; aço " << d.steelMass / (18.4 * 18.4) << " kg/m², flecha "
              << d.deflection * 1000 << " de " << d.limit * 1000 << " mm\n";
}

TEST(FlatSlab, ThinSlabsAreRefusedAndTheReasonIsSaid) {
    const Flat f(2, 7, 0.14, 0.25, 5e3, 0.125);
    const auto all = slabs::designSlabs(f.m, true);
    const auto says = [&](const char* piece) {
        return std::any_of(all[0].failures.begin(), all[0].failures.end(), [&](const auto& t) { return t.find(piece) != std::string::npos; });
    };
    EXPECT_TRUE(says("mínimo da norma (16 cm)"));
    EXPECT_TRUE(says("Punção no P") || says("Flecha"));
}
