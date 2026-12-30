// Sapatas isoladas: solo sem tração, exemplos publicados e escolha das medidas.
#include "core/foundations/FootingDesign.h"
#include "core/materials/Presets.h"
#include "core/solver/Solver.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <cmath>

using namespace viga;
using foundations::Case;
using foundations::Loads;

namespace {
// Um pilar b x h (h em X) de 3 m sobre um engaste na origem, em concreto C25.
model::StructuralModel column(double b, double h, double roll = 0) {
    model::StructuralModel m;
    for (const auto& preset : model::presetMaterials())
        if (preset.name.find("C25") != std::string::npos) EXPECT_FALSE(m.putMaterial(preset));
    EXPECT_FALSE(m.putSection({0, "P", 0, 0, "cm2", "cm4", "rectangle", {b, h}, "cm"}));
    EXPECT_FALSE(m.addNode3d({0, 0, 0}, false));
    EXPECT_FALSE(m.addNode3d({0, 0, 3}, false));
    EXPECT_FALSE(m.addElement(1, 2));
    EXPECT_FALSE(m.assign({1}, 1, 1));
    EXPECT_FALSE(m.setSupport(1, model::kFixed3d));
    if (roll != 0) EXPECT_FALSE(m.setRoll(1, roll));
    return m;
}
// Reação de serviço e a mesma vezes 1,4.
Loads loads(double fx, double fy, double fz, double mx, double my, double starter) {
    Loads out;
    out.soil.push_back({"serviço", {fx, fy, fz, mx, my, 0}});
    out.ultimate.push_back({"cálculo", {1.4 * fx, 1.4 * fy, 1.4 * fz, 1.4 * mx, 1.4 * my, 0}});
    out.starter = starter;
    return out;
}
bool mentions(const std::vector<std::string>& list, const char* piece) {
    for (const auto& text : list)
        if (text.find(piece) != std::string::npos) return true;
    return false;
}
}

TEST(Footing, SoilPressureMatchesClosedFormsWithAndWithoutUplift) {
    // Dentro do núcleo: N/A ± 6M/(b·a²).
    auto c = foundations::contact(3.0, 2.2, 2240e3, 0.0625, 0);
    ASSERT_TRUE(c);
    EXPECT_NEAR(c->peak, 381.8e3, 0.1e3);
    EXPECT_NEAR(c->lowest, 297.0e3, 0.1e3);
    EXPECT_DOUBLE_EQ(c->share, 1);
    // Excêntrica numa direção, fora do núcleo: σ = 2N / [3b(a/2 − e)].
    const double e = 0.8;
    c = foundations::contact(3.0, 2.0, 600e3, e, 0);
    ASSERT_TRUE(c);
    EXPECT_NEAR(c->peak, 2 * 600e3 / (3 * 2.0 * (1.5 - e)), 1);
    EXPECT_NEAR(c->share, 3 * (1.5 - e) / 3.0, 1e-6);
    EXPECT_DOUBLE_EQ(c->lowest, 0);
    // Só um canto apoiado: pirâmide de catetos 4(a/2 − ex) e 4(b/2 − ey), σ = 6N/(u·v).
    const double ex = 1.0, ey = 0.6, u = 4 * (1.5 - ex), v = 4 * (1.0 - ey);
    c = foundations::contact(3.0, 2.0, 100e3, ex, ey);
    ASSERT_TRUE(c);
    EXPECT_NEAR(c->peak, 6 * 100e3 / (u * v), 1);
    EXPECT_NEAR(c->share, u * v / 2 / 6.0, 1e-6);
    // Mudar o sentido não muda o valor; fora da base não há equilíbrio.
    EXPECT_NEAR(foundations::contact(3.0, 2.0, 100e3, -ex, ey)->peak, c->peak, 1e-3);
    EXPECT_FALSE(foundations::contact(3.0, 2.0, 100e3, 1.6, 0));
    EXPECT_FALSE(foundations::contact(3.0, 2.0, -1, 0, 0));
    // Equilíbrio com as duas excentricidades, base parcialmente comprimida: a tensão
    // integrada por pontos devolve a carga e a posição.
    for (const auto& [p, q] : {std::pair{0.7, 0.2}, std::pair{0.3, 0.55}, std::pair{0.55, 0.45}}) {
        c = foundations::contact(3.0, 2.0, 500e3, p, q);
        ASSERT_TRUE(c);
        double n = 0, mx = 0, my = 0;
        const int cells = 600;
        for (int i = 0; i < cells; ++i)
            for (int j = 0; j < cells; ++j) {
                const double x = (i + 0.5) / cells * 3 - 1.5, y = (j + 0.5) / cells * 2 - 1;
                const double s = std::max(0.0, c->plane[0] + c->plane[1] * x + c->plane[2] * y) * 6.0 / cells / cells;
                n += s, mx += s * x, my += s * y;
            }
        EXPECT_NEAR(n, 500e3, 500);
        EXPECT_NEAR(mx / n, p, 1e-3);
        EXPECT_NEAR(my / n, q, 1e-3);
    }
}

// Notas de aula de P. S. Bastos (UNESP), "Sapatas de Fundação", exemplo 1.
TEST(Footing, PublishedExampleWithCentredLoad) {
    auto m = column(0.20, 0.80);
    model::Footing f{0, 1, 1, 2.65, 2.05, 0.70, 0.70, 260e3};
    f.cover = 0.04, f.phi = 0.0125;
    const auto d = foundations::designFooting(m, f, loads(0, 0, 1250e3, 0, 0, 0.016));
    ASSERT_TRUE(d.errors.empty()) << d.errors.front();
    EXPECT_NEAR(d.steel[0].arm, 1.045, 1.1e-2);  // o exemplo usa 0,925 + 0,12
    EXPECT_NEAR(d.steel[0].md, 360.53e3, 0.005 * 360e3);
    EXPECT_NEAR(d.steel[1].md, 389.24e3, 0.005 * 389e3);
    EXPECT_NEAR(d.tauAxial, 1.35e6, 0.02e6);
    EXPECT_NEAR(d.tau, d.tauAxial, 1) << "sem momento";
    EXPECT_NEAR(d.tauLimit, 4.34e6, 0.01e6);
    // Md / (0,85·d·fyd), com a altura útil real das duas camadas no lugar dos 65 cm do exemplo.
    EXPECT_NEAR(d.steel[0].md / (0.85 * 0.65 * 434.8e6), 15.01e-4, 0.1e-4);
    EXPECT_NEAR(d.rigidity, 0.6167, 1e-3);
    EXPECT_TRUE(d.ok()) << (d.failures.empty() ? "" : d.failures.front());
}

// O mesmo texto, exemplo 3: momento em torno do eixo paralelo ao lado menor.
TEST(Footing, PublishedExampleWithMoment) {
    auto m = column(0.20, 1.00);
    model::Footing f{0, 1, 1, 3.0, 2.2, 0.80, 0.80, 300e3};
    const auto d = foundations::designFooting(m, f, loads(0, 0, 1600e3, 0, 100e3, 0.020));
    ASSERT_TRUE(d.errors.empty());
    EXPECT_NEAR(d.steel[0].md, 540.6e3, 0.01 * 540e3);
    EXPECT_NEAR(d.steel[1].md, 540.1e3, 0.01 * 540e3);
    EXPECT_NEAR(d.tauAxial, 1.24e6, 0.02e6);
    EXPECT_GT(d.tau, d.tauAxial) << "o momento do pilar também comprime a diagonal";
}

TEST(Footing, HorizontalForceAddsMomentAtTheBaseInTheRightSense) {
    auto m = column(0.30, 0.30);
    model::Footing f{0, 1, 1, 2.0, 2.0, 0.60, 0.60, 300e3};
    f.soilWeight = 0;
    const double weight = 2 * 2 * 0.6 * 25e3;
    // Carga para +X: a reação FX é negativa e o momento MY, positivo (como no 2D).
    const auto d = foundations::designFooting(m, f, loads(-20e3, 0, 400e3, 0, 40e3, 0.0125));
    EXPECT_NEAR(d.ex, (40e3 + 0.6 * 20e3) / (400e3 + weight), 1e-9);
    EXPECT_NEAR(d.sliding, 0.36 * (400e3 + weight) / 20e3, 1e-6);
    // Em Y, com o momento MX positivo resistindo a uma carga para +Y.
    const auto e = foundations::designFooting(m, f, loads(0, -20e3, 400e3, 40e3, 0, 0.0125));
    EXPECT_NEAR(e.ey, d.ex, 1e-12);
    EXPECT_NEAR(e.steel[1].md, d.steel[0].md, 1e-3 * d.steel[0].md);
}

// O sentido dos momentos conferido com o cálculo da estrutura, e não só com a convenção.
TEST(Footing, LeewardEdgeIsTheMostCompressedWithRealReactions) {
    auto m = column(0.30, 0.30);
    model::Load push{0, model::LoadType::PointForce, 10e3};
    push.direction = model::LoadDirection::Depth;
    ASSERT_FALSE(m.addLoadOnNode(push, 2));
    model::Load down{0, model::LoadType::PointForce, -500e3};
    ASSERT_FALSE(m.addLoadOnNode(down, 2));
    const auto r = solver::analyze(m, {});
    ASSERT_TRUE(r.spatial);
    const auto q = foundations::reactionAt(*r.spatial, 1);
    EXPECT_NEAR(q[1], -10e3, 1);
    EXPECT_NEAR(q[3], 30e3, 10);
    model::Footing f{0, 1, 1, 2.0, 2.0, 0.60, 0.60, 300e3};
    Loads all;
    all.soil.push_back({"s", q});
    all.ultimate.push_back({"u", q});
    EXPECT_GT(foundations::designFooting(m, f, all).ey, 0) << "carga para +Y comprime o lado +Y";
}

TEST(Footing, ReportsEveryReasonToFail) {
    auto m = column(0.20, 0.40);
    model::Footing f{0, 1, 1, 1.0, 0.8, 0.35, 1.0, 150e3};
    auto d = foundations::designFooting(m, f, loads(0, 0, 400e3, 0, 0, 0.016));
    EXPECT_TRUE(mentions(d.failures, "Tensão no solo"));
    EXPECT_TRUE(mentions(d.failures, "ancorar os arranques"));
    f.a = f.b = 2.5;
    d = foundations::designFooting(m, f, loads(0, 0, 400e3, 0, 0, 0.010));
    EXPECT_TRUE(mentions(d.failures, "flexível"));
    f.h = 0.8;
    d = foundations::designFooting(m, f, loads(-90e3, 0, 60e3, 0, 0, 0.010));
    EXPECT_TRUE(mentions(d.failures, "deslizamento"));
    d = foundations::designFooting(m, f, loads(0, 0, 60e3, 0, 300e3, 0.010));
    EXPECT_TRUE(mentions(d.failures, "tomba"));
    d = foundations::designFooting(m, f, loads(0, 0, -400e3, 0, 0, 0.010));
    EXPECT_TRUE(mentions(d.failures, "arrancado"));
    d = foundations::designFooting(m, f, loads(0, 0, 60e3, 0, 150e3, 0.010));
    EXPECT_TRUE(mentions(d.failures, "comprimida"));
    // Diagonal comprimida: pilar pequeno e muita carga.
    f = {0, 1, 1, 6, 6, 2.0, 2.0, 1000e3};
    f.h = 2.0;
    d = foundations::designFooting(m, f, loads(0, 0, 9000e3, 0, 0, 0.010));
    EXPECT_TRUE(mentions(d.failures, "Compressão diagonal"));
    f.material = 9;
    EXPECT_FALSE(foundations::designFooting(m, f, loads(0, 0, 1e3, 0, 0, 0)).errors.empty());
}

TEST(Footing, SizingFindsTheSmallestThatPasses) {
    for (const double n : {80e3, 400e3, 1250e3, 3000e3})
        for (const double moment : {0.0, 60e3}) {
            auto m = column(0.20, 0.50);
            const auto all = loads(-moment / 6, moment / 10, n, moment / 3, moment, 0.016);
            std::string why;
            model::Footing start{0, 1, 1};
            start.friction = 0;
            const auto f = foundations::sizeFooting(m, start, all, &why);
            ASSERT_TRUE(f) << n << " " << why;
            const auto d = foundations::designFooting(m, *f, all);
            EXPECT_TRUE(d.ok()) << n << " " << moment << " " << (d.failures.empty() ? "" : d.failures.front());
            for (const double v : {f->a, f->b, f->h})
                EXPECT_NEAR(v / 0.05, std::round(v / 0.05), 1e-6) << "múltiplos de 5 cm";
            // Um passo a menos já não atende (salvo no mínimo de 60 cm).
            if (f->a > 0.95 && f->b > 0.65) {
                auto smaller = *f;
                smaller.a -= 0.05, smaller.b -= 0.05;
                EXPECT_FALSE(foundations::designFooting(m, smaller, all).ok()) << n << " " << moment;
            }
        }
    // Sem solução: diz o motivo, não inventa medidas.
    auto m = column(0.20, 0.50);
    std::string why;
    EXPECT_FALSE(foundations::sizeFooting(m, {0, 1, 1}, loads(0, 0, -9000e3, 0, 0, 0.016), &why));
    EXPECT_FALSE(why.empty());
}

TEST(Footing, ColumnOrientationAndRefusals) {
    auto m = column(0.20, 0.50);
    auto d = foundations::designFooting(m, {0, 1, 1, 2, 2, 0.6, 1}, loads(0, 0, 1e5, 0, 0, 0.01));
    EXPECT_NEAR(d.ap, 0.50, 1e-12);
    EXPECT_NEAR(d.bp, 0.20, 1e-12);
    m = column(0.20, 0.50, std::acos(-1.0) / 2);
    d = foundations::designFooting(m, {0, 1, 1, 2, 2, 0.6, 1}, loads(0, 0, 1e5, 0, 0, 0.01));
    EXPECT_NEAR(d.ap, 0.20, 1e-12);
    EXPECT_NEAR(d.bp, 0.50, 1e-12);
    m = column(0.20, 0.50, 0.3);
    EXPECT_FALSE(foundations::checkNode(m, 1).empty());
    EXPECT_FALSE(foundations::checkNode(m, 2).empty()) << "sem apoio";
    m = column(0.20, 0.50);
    ASSERT_EQ(foundations::freeNodes(m).size(), 1u);
    ASSERT_FALSE(m.putFooting({0, 1, 1}));
    EXPECT_TRUE(foundations::freeNodes(m).empty());
}

TEST(Footing, ModelKeepsOnePerSupportAndTheFile) {
    persistence::Project p;
    p.model = column(0.20, 0.50);
    auto& m = p.model;
    EXPECT_TRUE(m.putFooting({0, 2, 1})) << "sem apoio";
    int id = 0;
    ASSERT_FALSE(m.putFooting({0, 1, 1, 1.5, 1.2, 0.5, 1.2, 250e3}, &id));
    ASSERT_FALSE(m.putFooting({0, 1, 1, 1.6, 1.3, 0.5, 1.2, 250e3}));
    EXPECT_EQ(m.footings().size(), 1u) << "outra no mesmo nó substitui";
    EXPECT_TRUE(m.removeMaterial(1)) << "concreto em uso";
    const auto back = persistence::fromJson(persistence::toJson(p));
    EXPECT_TRUE(back.model == m);
    // Sapata não entra na análise.
    auto other = m;
    other.removeFooting(id);
    EXPECT_TRUE(other.sameAnalysis(m));
    // Sem o apoio, sem sapata.
    ASSERT_FALSE(m.setSupport(1, {}));
    EXPECT_TRUE(m.footings().empty());
}

TEST(Footing, OverlapIsReported) {
    auto m = column(0.20, 0.20);
    ASSERT_FALSE(m.addNode3d({1.0, 0, 0}, false));
    ASSERT_FALSE(m.addNode3d({1.0, 0, 3}, false));
    ASSERT_FALSE(m.addElement(3, 4));
    ASSERT_FALSE(m.assign({2}, 1, 1));
    ASSERT_FALSE(m.setSupport(3, model::kFixed3d));
    ASSERT_FALSE(m.putFooting({0, 1, 1, 1.0, 1.0, 0.5, 1, 300e3}));
    ASSERT_FALSE(m.putFooting({0, 3, 1, 1.0, 1.0, 0.5, 1, 300e3}));
    EXPECT_TRUE(foundations::overlapping(m, m.footings().at(1)).empty()) << "encostadas não se sobrepõem";
    ASSERT_FALSE(m.putFooting({2, 3, 1, 1.2, 1.0, 0.5, 1, 300e3}));
    EXPECT_EQ(foundations::overlapping(m, m.footings().at(1)), std::vector<int>{2});
    EXPECT_TRUE(mentions(foundations::designFooting(m, m.footings().at(1), loads(0, 0, 1e5, 0, 0, 0.01)).failures,
                         "Sobrepõe S2"));
}

TEST(Presets, UsualConcretesAndSectionsAreValid) {
    model::StructuralModel m;
    int concretes = 0;
    for (const auto& item : model::presetMaterials()) {
        EXPECT_FALSE(m.putMaterial(item)) << item.name;
        concretes += model::looksConcrete(item);
    }
    EXPECT_EQ(concretes, 7);  // C20 a C50
    int squares = 0;
    for (const auto& item : model::presetSections()) {
        EXPECT_FALSE(m.putSection(item)) << item.name;
        squares += item.shape == "square";
        if (item.dimensionUnit != "cm") continue;  // as de concreto; os perfis de aço estão em mm
        EXPECT_GE(item.dimensions.front(), 0.14 - 1e-12);
    }
    EXPECT_GE(squares, 6);
    EXPECT_GE(m.sections().size(), 25u);
    const auto& first = m.sections().begin()->second;
    EXPECT_NEAR(first.area, 0.14 * 0.30, 1e-12);
}

// Exemplo 1 de Bastos outra vez, agora com a face inclinada.
TEST(Footing, SlopedTopFollowsThePublishedRules) {
    auto m = column(0.20, 0.80);
    model::Footing f{0, 1, 1, 2.65, 2.05, 0.70, 0.70, 260e3};
    f.cover = 0.04, f.phi = 0.0125;
    const auto force = loads(0, 0, 1250e3, 0, 0, 0.016);
    const auto flat = foundations::designFooting(m, f, force);
    f.sloped = true;
    const auto t = foundations::taperOf(f, 0.80, 0.20);
    ASSERT_TRUE(t.sloped);
    EXPECT_NEAR(t.edge, 0.25, 1e-9);  // h/3 = 23,3 cm, em múltiplos de 5
    EXPECT_LE((0.70 - t.edge) / ((2.05 - t.topB) / 2), std::tan(std::acos(-1.0) / 6) + 1e-9);
    // Volume por fatias horizontais.
    double volume = 2.65 * 2.05 * t.edge;
    const int slices = 2000;
    for (int i = 0; i < slices; ++i) {
        const double u = (i + 0.5) / slices;
        volume += (2.65 + (t.topA - 2.65) * u) * (2.05 + (t.topB - 2.05) * u) * (0.70 - t.edge) / slices;
    }
    EXPECT_NEAR(t.volume, volume, 1e-5);
    EXPECT_NEAR(foundations::layoutOf(m, f).volume, t.volume, 1e-12);
    const auto d = foundations::designFooting(m, f, force);
    ASSERT_TRUE(d.ok()) << (d.failures.empty() ? "" : d.failures.front());
    EXPECT_LT(d.volume, 0.75 * flat.volume);
    // O solo troca concreto por aterro; o esforço do pilar é o mesmo.
    EXPECT_NEAR(d.self + d.backfill, 25e3 * d.volume + 18e3 * (2.65 * 2.05 * 0.70 - d.volume), 1);
    EXPECT_DOUBLE_EQ(d.tau, flat.tau);
    EXPECT_NEAR(d.steel[0].md, flat.steel[0].md, 0.02 * flat.steel[0].md);
    EXPECT_GE(d.steel[0].md, flat.steel[0].md - 1);  // o alívio do peso não aumenta
    EXPECT_LT(d.steel[1].minimum, flat.steel[1].minimum);
    for (const auto& s : d.steel) EXPECT_LE((s.length - (&s == &d.steel[0] ? 2.65 : 2.05) + 0.08) / 2, t.edge - 0.08 + 1e-9) << "o gancho cabe na borda";
}

TEST(Footing, SlopeIsAnOptionAndSmallOnesStayFlat) {
    auto m = column(0.20, 0.40);
    model::Footing f{0, 1, 1, 1, 1, 0.40, 1.0, 200e3};
    EXPECT_FALSE(f.sloped);
    const auto force = loads(5e3, 0, 900e3, 0, 20e3, 0.0125);
    const auto flat = foundations::sizeFooting(m, f, force);
    f.sloped = true;
    std::string why;
    const auto sized = foundations::sizeFooting(m, f, force, &why);
    ASSERT_TRUE(flat && sized) << why;
    EXPECT_TRUE(sized->sloped);
    const auto a = foundations::designFooting(m, *flat, force), b = foundations::designFooting(m, *sized, force);
    EXPECT_TRUE(b.ok()) << (b.failures.empty() ? "" : b.failures.front());
    EXPECT_LT(b.volume, a.volume);
    EXPECT_LT(b.edge, sized->h);
    // Pequena: sem espaço para a rampa.
    model::Footing small{0, 1, 1, 0.60, 0.60, 0.40, 1.0, 200e3};
    small.sloped = true;
    EXPECT_FALSE(foundations::taperOf(small, 0.40, 0.40).sloped);
    EXPECT_NEAR(foundations::taperOf(small, 0.40, 0.40).volume, 0.6 * 0.6 * 0.4, 1e-12);
    // O arquivo guarda, e só quem usa passa ao formato novo.
    ASSERT_FALSE(m.putFooting(*flat));
    persistence::Project project;
    project.model = m;
    EXPECT_EQ(persistence::toJson(project).find("sloped"), std::string::npos);
    auto own = m.footings().begin()->second;
    own.sloped = true;
    ASSERT_FALSE(m.putFooting(own));
    project.model = m;
    const auto text = persistence::toJson(project);
    EXPECT_NE(text.find("\"formatVersion\": \"15.0\""), std::string::npos);
    EXPECT_EQ(persistence::fromJson(text).model.footings(), m.footings());
}
