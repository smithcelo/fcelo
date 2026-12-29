#include "core/slabs/Plate.h"
#include "core/slabs/SlabDesign.h"
#include "core/slabs/Slabs.h"
#include "core/solver/Solver.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <cmath>
#include <numeric>

// Lajes: placa conferida com as tabelas de Timoshenko (Theory of Plates and
// Shells, ν = 0,3), cargas nas vigas e armaduras conferidas à mão.
namespace {
using namespace viga;
using model::Load;
using model::LoadType;
using model::NodeId;
using model::Slab;
using model::StructuralModel;

void near(double value, double expected, double tolerance = 1e-3) {
    EXPECT_NEAR(value, expected, std::abs(expected) * tolerance + 1e-12);
}

// Painel unitário a = b = 4 m, D e q arbitrários.
constexpr double a = 4.0, D = 2e6, q = 5e3;
slabs::PlatePanel panel(double x0, double y0, double width = a, double height = a) {
    slabs::PlatePanel p{x0, x0 + width, y0, y0 + height};
    p.rigidity = D;
    p.poisson = 0.3;
    p.load = {q, q};
    return p;
}
const slabs::PlatePoint& middle(const slabs::PlateField& f) { return f.at(f.nx / 2, f.ny / 2); }

// Grade de pilares de 3 m com vigas em um piso; xs e ys são as linhas.
StructuralModel floorFrame(const std::vector<double>& xs, const std::vector<double>& ys) {
    StructuralModel m;
    model::Material concrete{0, "C25", 25e9, "GPa", 2.6e6, 25e6, 25e3, 0.2};
    EXPECT_FALSE(m.putMaterial(concrete));
    model::Section section{0, "20x40", 0.08, 0.2 * 0.4 * 0.4 * 0.4 / 12};
    section.shape = "rectangle";
    section.dimensions = {0.2, 0.4};
    EXPECT_FALSE(m.putSection(section));
    const auto node = [&](double x, double y, double z) {
        if (const auto found = m.nodeAtPoint({x, y, z})) return *found;
        NodeId id = 0;
        const auto refused = m.addNode3d({x, y, z}, false, &id);
        EXPECT_FALSE(refused) << *refused;
        return id;
    };
    const auto bar = [&](NodeId from, NodeId to) {
        model::ElementId id = 0;
        EXPECT_FALSE(m.addElement(from, to, &id));
        EXPECT_FALSE(m.assign({id}, 1, 1));
    };
    for (double x : xs)
        for (double y : ys) {
            bar(node(x, y, 0), node(x, y, 3));
            EXPECT_FALSE(m.setSupport(node(x, y, 0), model::kFixed3d));
        }
    for (double y : ys)
        for (std::size_t i = 1; i < xs.size(); ++i) bar(node(xs[i - 1], y, 3), node(xs[i], y, 3));
    for (double x : xs)
        for (std::size_t j = 1; j < ys.size(); ++j) bar(node(x, ys[j - 1], 3), node(x, ys[j], 3));
    return m;
}

int addSlabs(StructuralModel& m, double thickness = 0.10) {
    int count = 0;
    for (const auto& corners : slabs::bays(m)) {
        Slab slab;
        slab.corners = corners;
        slab.material = 1;
        slab.thickness = thickness;
        const auto refused = m.putSlab(slab);
        EXPECT_FALSE(refused) << *refused;
        ++count;
    }
    return count;
}
}

TEST(Plate, SimplySupportedSquareMatchesTimoshenko) {
    const auto f = slabs::solvePlates({panel(0, 0)}, 0.25).front();
    near(middle(f).w[0], 0.00406 * q * a * a * a * a / D, 5e-3);
    near(middle(f).mx[0], 0.0479 * q * a * a, 1e-2);
    near(middle(f).my[0], 0.0479 * q * a * a, 1e-2);
    // Torção no canto: 0,0325 q a² (Marcus / tabela de Timoshenko).
    near(std::abs(f.at(0, 0).mxy[0]), 0.0325 * q * a * a, 2e-2);
}

TEST(Plate, ContinuityActsAsAClampedEdge) {
    // Dois quadrados iguais lado a lado: no apoio comum o giro é nulo, como num
    // painel com três lados apoiados e um engastado (w = 0,0028 e M = 0,084).
    const auto f = slabs::solvePlates({panel(0, 0), panel(a, 0)}, 0.2);
    near(middle(f[0]).w[0], 0.0028 * q * a * a * a * a / D, 2e-2);
    const auto& edge = f[0].at(f[0].nx, f[0].ny / 2);
    near(edge.mx[0], -0.084 * q * a * a, 2e-2);
    near(f[1].at(0, f[1].ny / 2).mx[0], edge.mx[0], 1e-6);
}

TEST(Slab, YieldLinesShareTheWholeLoad) {
    const slabs::Rect r{0, 5, 0, 3, 0};
    for (const std::array<bool, 4> continuous :
         {std::array<bool, 4>{}, std::array<bool, 4>{true, false, false, true}, std::array<bool, 4>{true, true, true, true}}) {
        double area = 0;
        for (int edge = 0; edge < 4; ++edge) {
            const double length = edge % 2 == 0 ? 5 : 3;
            const int n = 30000;
            for (int i = 0; i < n; ++i)
                area += slabs::tributary(r, continuous, edge, length * (i + 0.5) / n) * length / n;
        }
        near(area, 15, 1e-3);
    }
    // Apoios iguais: 45°; no vão menor, triângulo de altura 1,5 m.
    near(slabs::tributary(r, {}, 1, 1.5), 1.5);
    near(slabs::tributary(r, {}, 0, 2.5), 1.5);
    // Um lado engastado recebe mais: a 60° a partir dele.
    near(slabs::tributary(r, {false, true, false, false}, 1, 1.5), 1.5 * std::sqrt(3.0));
}

TEST(Slab, BaysAreFoundAndBecomeContinuous) {
    auto m = floorFrame({0, 4, 8, 12}, {0, 3});
    const auto found = slabs::bays(m);
    ASSERT_EQ(found.size(), 3u);
    ASSERT_EQ(addSlabs(m), 3);
    EXPECT_TRUE(slabs::bays(m).empty());  // já têm laje
    const auto middleSlab = m.slabs().at(2);
    EXPECT_TRUE(slabs::check(m, middleSlab).empty()) << slabs::check(m, middleSlab);
    const auto continuous = slabs::continuity(m, middleSlab);
    EXPECT_FALSE(continuous[0]);
    EXPECT_TRUE(continuous[1]);
    EXPECT_FALSE(continuous[2]);
    EXPECT_TRUE(continuous[3]);
}

TEST(Slab, LoadsGoToTheBeamsAndTheReactionsBalance) {
    auto m = floorFrame({0, 4, 8}, {0, 3});
    ASSERT_EQ(addSlabs(m), 2);
    const auto floor = slabs::loaded(m, true);
    ASSERT_TRUE(floor.errors.empty());
    const double expected = 2 * (25e3 * 0.10 + 1000 + 1500) * 12;
    near(floor.total, expected);
    near(floor.selfWeight, 2 * 25e3 * 0.10 * 12);
    EXPECT_TRUE(floor.model.slabs().empty());
    solver::Options options;
    options.selfWeight = true;
    const auto analysis = solver::analyze(m, options);
    ASSERT_TRUE(analysis.spatial) << (analysis.errors.empty() ? "" : analysis.errors.front());
    double vertical = 0;
    for (const auto& r : analysis.spatial->reactions) vertical += r.value[2];  // Z global
    // Peso próprio (lajes, vigas e pilares) mais revestimento e sobrecarga das lajes.
    near(vertical, analysis.spatial->selfWeight + expected - floor.selfWeight);
    EXPECT_GT(analysis.spatial->selfWeight, floor.selfWeight);
    EXPECT_TRUE(m.loads().empty());  // o modelo não muda
    // Tirar uma viga do contorno recusa o cálculo, com o motivo.
    for (const auto& [id, e] : m.elements())
        if (m.level(id)) {
            m.remove({}, {id});
            break;
        }
    const auto refused = solver::analyze(m, options);
    ASSERT_FALSE(refused.errors.empty());
    EXPECT_NE(refused.errors.front().find("falta viga"), std::string::npos);
}

TEST(Slab, DesignGivesSteelShearAndDeflection) {
    auto m = floorFrame({0, 4, 8}, {0, 4});
    ASSERT_EQ(addSlabs(m), 2);
    const auto designs = slabs::designSlabs(m, true);
    ASSERT_EQ(designs.size(), 2u);
    const auto& d = designs.front();
    ASSERT_TRUE(d.errors.empty());
    EXPECT_TRUE(d.failures.empty()) << d.failures.front();
    near(d.load, 5000);
    near(d.quasi, 2500 + 1000 + 0.3 * 1500);
    EXPECT_TRUE(d.continuous[1]);
    EXPECT_GT(d.mxBottom, 0);
    // Momento negativo no apoio comum: entre o do engaste (0,070·p·a²) e zero.
    EXPECT_GT(d.top[1], 0.07 * 5000 * 16 * 0.9);
    EXPECT_LT(d.top[1], 0.09 * 5000 * 16);
    bool top = false;
    bool distribution = false;
    for (const auto& s : d.steel) {
        ASSERT_TRUE(s.enough());
        EXPECT_GE(s.provided, s.required - 1e-9);
        if (s.face == slabs::SlabFace::Distribution) {
            // Distribuição: 20% da principal, ao menos 0,9 cm²/m, a cada 33 cm.
            distribution = true;
            EXPECT_GE(s.required, 0.9e-4 - 1e-12);
            EXPECT_LE(s.spacing, 0.33 + 1e-9);
            continue;
        }
        EXPECT_GE(s.required, 0.67 * 0.0015 * 0.10 - 1e-9);
        EXPECT_LE(s.spacing, 0.20 + 1e-9);
        EXPECT_GE(s.spacing, 0.08 - 1e-9);
        top = top || (s.face == slabs::SlabFace::Top && s.edge == 1);
    }
    EXPECT_TRUE(top);
    EXPECT_TRUE(distribution);
    near(d.deflection, d.elastic * d.cracking * 2.32);
    near(d.limit, 4.0 / 250);
    EXPECT_GT(d.vrd, d.vd);
    EXPECT_GT(d.steelMass, 0);
    // Laje fina em vão grande: flecha reprovada.
    auto thin = floorFrame({0, 6}, {0, 6});
    ASSERT_EQ(addSlabs(thin, 0.07), 1);
    const auto bad = slabs::designSlabs(thin, true).front();
    EXPECT_FALSE(bad.failures.empty());
    EXPECT_GT(bad.deflection, bad.limit);
}

TEST(Slab, SavedInTheProjectAndRemovedWithACornerNode) {
    auto m = floorFrame({0, 4}, {0, 3});
    ASSERT_EQ(addSlabs(m, 0.12), 1);
    persistence::Project project;
    project.model = m;
    const std::string text = persistence::toJson(project);
    EXPECT_NE(text.find("\"formatVersion\": \"6.0\""), std::string::npos);
    const auto reopened = persistence::fromJson(text);
    EXPECT_EQ(reopened.model.slabs(), m.slabs());
    m.remove({m.slabs().at(1).corners[0]}, {});
    EXPECT_TRUE(m.slabs().empty());
}

namespace {
// Um painel de 6 × 4 m com dois de 3 × 4 m do outro lado: uma viga termina no meio do lado comum.
struct TeeEdge {
    std::vector<double> at, moment;
    double peak = 0, total = 0;
};
TeeEdge teeEdge(double size) {
    const auto f = slabs::solvePlates({panel(0, 0, 6, 4), panel(0, 4, 3, 4), panel(3, 4, 3, 4)}, size).front();
    TeeEdge out;
    for (int i = 0; i <= f.nx; ++i) {
        out.at.push_back(f.at(i, f.ny).x), out.moment.push_back(std::max(0.0, -f.at(i, f.ny).my[0]));
        out.peak = std::max(out.peak, out.moment.back());
        if (i) out.total += (out.moment[i] + out.moment[i - 1]) / 2 * (out.at[i] - out.at[i - 1]);
    }
    return out;
}
}

TEST(Slab, MomentWhereABeamEndsDoesNotFollowTheMesh) {
    const auto coarse = teeEdge(0.5), usual = teeEdge(0.25), fine = teeEdge(0.125);
    // O pico cresce sem parar com a malha: não é um esforço da laje.
    EXPECT_GT(usual.peak, 1.2 * coarse.peak);
    EXPECT_GT(fine.peak, 1.2 * usual.peak);
    concrete::Params p;
    p.fck = 25e6;
    const auto of = [&](const TeeEdge& e, double d) { return slabs::supportMoment(e.at, e.moment, {3.0}, 0.12, 4.0, p, d); };
    const auto a = of(coarse, 0.085), b = of(usual, 0.085), c = of(fine, 0.085);
    EXPECT_NEAR(b.width, 1.0, 1e-9);  // ℓ/4 com a seção folgada
    near(a.moment, c.moment, 0.05);
    near(b.moment, c.moment, 0.04);
    EXPECT_LT(c.moment, 0.5 * fine.peak);
    // As barras, iguais em todo o apoio, resistem a mais que o momento total dele.
    EXPECT_GT(c.moment * 6, fine.total);
    // Longe do ponto, vale o maior valor.
    double away = 0;
    for (std::size_t i = 0; i < fine.at.size(); ++i)
        if (std::abs(fine.at[i] - 3) >= 0.5) away = std::max(away, fine.moment[i]);
    EXPECT_GE(c.moment, away);
    // Quanto mais a seção trabalha, mais estreita a faixa e maior o momento; sem saber, a mais estreita.
    const auto tight = of(usual, 0.045), blind = of(usual, 0);
    EXPECT_LT(tight.width, b.width);
    EXPECT_GT(tight.moment, b.moment);
    EXPECT_NEAR(blind.width, 0.36, 0.021);  // o menor entre 3h e ℓ/10, com pelo menos 2h
    EXPECT_GE(blind.moment, tight.moment - 1);
    // Sem viga que termine ali, nada muda.
    const auto plain = slabs::supportMoment(usual.at, usual.moment, {}, 0.12, 4.0, p, 0.085);
    EXPECT_DOUBLE_EQ(plain.moment, usual.peak);
    EXPECT_DOUBLE_EQ(plain.width, 0);
}

TEST(Slab, OnlyTheSupportsWhereABeamEndsAreAveraged) {
    // Grade completa: todos os lados com o maior valor da malha.
    auto grid = floorFrame({0, 4, 8}, {0, 3, 7});
    ASSERT_EQ(addSlabs(grid), 4);
    const auto edgePeak = [](const slabs::SlabDesign& d, int e) {
        double out = 0;
        const auto& f = d.field;
        for (int k = 0; k <= (e % 2 ? f.ny : f.nx); ++k) out = std::max(out, e % 2 ? -f.at(e == 1 ? f.nx : 0, k).mx[0] : -f.at(k, e ? f.ny : 0).my[0]);
        return out;
    };
    for (const auto& d : slabs::designSlabs(grid, true))
        for (int e = 0; e < 4; ++e) {
            EXPECT_EQ(d.averaged[e], 0);
            EXPECT_NEAR(d.top[e], edgePeak(d, e), 1e-6);
        }
    // Tirando uma viga, a laje de baixo fica inteira e a viga de cima termina no meio dela.
    for (const auto& [id, e] : grid.elements())
        if (grid.level(id) && std::abs(grid.point3d(e.start).x - 4) < 1e-9 && std::abs(grid.point3d(e.end).x - 4) < 1e-9 &&
            grid.point3d(e.start).y + grid.point3d(e.end).y < 3.1) {
            for (const auto& [slab, s] : std::map(grid.slabs())) grid.removeSlab(slab);
            grid.remove({}, {id});
            break;
        }
    ASSERT_EQ(addSlabs(grid), 3);
    int averaged = 0;
    for (const auto& d : slabs::designSlabs(grid, true)) {
        ASSERT_TRUE(d.errors.empty());
        const bool wide = d.rect.lx() > 7;
        for (int e = 0; e < 4; ++e) {
            averaged += d.averaged[e] > 0;
            if (wide && e == 2) {
                EXPECT_GT(d.averaged[e], 0);
                EXPECT_LT(d.top[e], 0.75 * edgePeak(d, e));
            } else if (d.averaged[e] == 0 && d.continuous[e]) {
                EXPECT_NEAR(d.top[e], edgePeak(d, e), 1e-6);
            }
        }
    }
    EXPECT_EQ(averaged, 3);  // o lado comum, visto das três lajes
}

TEST(Slab, OneWaySpansBetweenTwoBeams) {
    auto m = floorFrame({0, 6}, {0, 3});
    ASSERT_EQ(addSlabs(m, 0.10), 1);
    auto slab = m.slabs().at(1);
    EXPECT_EQ(slab.way, 0);  // só quem escolhe muda
    EXPECT_EQ(slabs::supportSides(m, slab), (std::array<bool, 4>{true, true, true, true}));
    slab.way = 1;
    ASSERT_FALSE(m.putSlab(slab));
    // Vence os 3 m, em Y, e se apoia nas vigas de 6 m.
    EXPECT_EQ(slabs::supportSides(m, slab), (std::array<bool, 4>{true, false, true, false}));
    const auto d = slabs::designSlabs(m, true).front();
    ASSERT_TRUE(d.errors.empty());
    EXPECT_TRUE(d.failures.empty()) << d.failures.front();
    near(d.load, 5000);
    near(d.myBottom, 5000 * 9 / 8.0, 0.01);
    near(d.elastic, 5 * d.quasi * 81 / (384 * 25e9 * std::pow(0.10, 3) / 12), 0.01);
    near(d.limit, 3.0 / 250);
    near(d.vd, 1.4 * 5000 * 1.5);
    EXPECT_EQ(d.corner, 0);
    double main = 0, cross = 0;
    for (const auto& s : d.steel) {
        ASSERT_TRUE(s.enough());
        EXPECT_NE(s.face, slabs::SlabFace::Corner);
        if (s.face == slabs::SlabFace::BottomY) main = s.provided;
        if (s.face == slabs::SlabFace::BottomX) cross = s.provided;
    }
    EXPECT_GE(main, 0.0015 * 0.10 - 1e-9);
    // Conta à mão da principal: Md = 7,875 kN·m/m, d = 10 − 2,5 − 0,4 cm.
    const double fcd = 25e6 / 1.4, dd = 0.071, md = 1.4 * 5000 * 9 / 8.0;
    const double z = dd * (0.5 + std::sqrt(0.25 - md / (2 * 0.85 * fcd * dd * dd)));
    EXPECT_GE(main, md / (z * 500e6 / 1.15) - 1e-9);
    EXPECT_GE(cross, std::max(0.2 * main, 0.9e-4) - 1e-9);
    // Metade da carga em cada viga longa e nada nas curtas.
    const auto floor = slabs::loaded(m, true);
    ASSERT_TRUE(floor.errors.empty());
    near(floor.total, 5000 * 18);
    for (const auto& [id, load] : floor.model.loads()) {
        const auto& e = m.elements().at(load.segments.front().element);
        EXPECT_NEAR(m.point3d(e.start).y, m.point3d(e.end).y, 1e-9);
        EXPECT_NEAR(load.endValue(), load.value, 1e-9);
    }
    // Na outra direção, se for a escolhida.
    slab.way = 2;
    ASSERT_FALSE(m.putSlab(slab));
    near(slabs::designSlabs(m, true).front().mxBottom, 5000 * 36 / 8.0, 0.01);
    slab.way = 4;
    EXPECT_TRUE(m.putSlab(slab));
}

TEST(Slab, OneWayDoesNotCountOnTheNeighbours) {
    auto m = floorFrame({0, 4, 8}, {0, 6});
    ASSERT_EQ(addSlabs(m, 0.12), 2);
    auto first = m.slabs().at(1);
    first.way = 1;
    ASSERT_FALSE(m.putSlab(first));
    const auto designs = slabs::designSlabs(m, true);
    EXPECT_FALSE(designs[0].continuous[1]);
    EXPECT_FALSE(designs[1].continuous[3]);  // nem a vizinha conta com ela
    near(designs[0].mxBottom, designs[0].load * 16 / 8, 0.01);
    // Por cima da viga comum vai pelo menos um quarto do momento do vão, contra fissuras.
    double top = 0;
    for (const auto& s : designs[0].steel)
        if (s.face == slabs::SlabFace::Top && s.edge == 1) top = s.md;
    EXPECT_GE(top, 0.25 * 1.4 * designs[0].mxBottom - 1);
    // Por malha, o vão também se resolve sozinho e as vigas paralelas a ele quase não recebem carga.
    slabs::MeshOptions mesh;
    mesh.all = true;
    const auto meshed = slabs::designSlabs(m, true, 1.4, 1.4, mesh);
    ASSERT_TRUE(meshed[0].errors.empty());
    EXPECT_GE(meshed[0].mxBottom, 0.99 * meshed[0].load * 16 / 8);
    EXPECT_EQ(meshed[0].myBottom, 0);
    const auto floor = slabs::loaded(m, true, mesh);
    ASSERT_TRUE(floor.errors.empty());
    near(floor.total, 2 * 24 * designs[0].load);
}

TEST(Slab, FilesKeepTheBearingAndOldOnesDoNotChange) {
    auto m = floorFrame({0, 4}, {0, 3});
    ASSERT_EQ(addSlabs(m, 0.12), 1);
    persistence::Project project;
    project.model = m;
    EXPECT_EQ(persistence::toJson(project).find("oneWay"), std::string::npos);
    auto slab = m.slabs().at(1);
    slab.way = 3;
    ASSERT_FALSE(m.putSlab(slab));
    project.model = m;
    const std::string text = persistence::toJson(project);
    EXPECT_NE(text.find("\"formatVersion\": \"15.0\""), std::string::npos);  // versões anteriores recusam o arquivo
    EXPECT_EQ(persistence::fromJson(text).model.slabs(), m.slabs());
}
