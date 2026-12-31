// Perfis de chapa dobrada: geometria, flambagem por faixas finitas, resistências e verificação dentro do modelo.
#include "core/joints/JointDesign.h"
#include "core/materials/Presets.h"
#include "core/sections/Shapes.h"
#include "core/solver/Solver.h"
#include "core/steel/Catalog.h"
#include "core/steel/ColdFormed.h"
#include "core/steel/FiniteStrip.h"
#include "core/steel/Member.h"
#include "persistence/ProjectSerializer.h"
#include "helpers/Shed.h"

#include <gtest/gtest.h>

#include <cmath>
#include <future>
#include <numbers>

using namespace viga;
using namespace viga::metal;
using sections::Folded;

namespace {
constexpr double kPi = std::numbers::pi;
Folded millimetres(double h, double b, double lip, double t) { return {h / 1000, b / 1000, lip / 1000, t / 1000}; }
Profile profile(double h, double b, double lip, double t, bool zed = false) {
    model::Section s;
    s.shape = zed ? "ze" : lip > 0 ? "ue" : "ud";
    s.dimensions = lip > 0 ? std::vector<double>{h / 1000, b / 1000, lip / 1000, t / 1000} : std::vector<double>{h / 1000, b / 1000, t / 1000};
    const auto p = profileOf(s);
    EXPECT_TRUE(p);
    return p ? *p : Profile{};
}
double step(const Capacity& c, const std::string& name) {
    for (const auto& [what, value] : c.steps)
        if (what.find(name) != std::string::npos) return value;
    ADD_FAILURE() << name;
    return 0;
}
const Check* find(const MemberDesign& d, const std::string& name) {
    for (const auto& c : d.checks)
        if (c.name == name) return &c;
    return nullptr;
}
}

// Tabelas de propriedades em trabalhos da UFMG (docs/referencias.md).
TEST(ColdFormed, GeometryMatchesPublishedTables) {
    struct Row {
        double h, b, lip, t, area, ix, iy;  // cm², cm⁴
    };
    for (const Row& r : {Row{50, 25, 10, 1.2, 1.35, 5.24, 1.23}, Row{300, 85, 25, 2, 10.14, 1339.09, 93.89}, Row{300, 85, 25, 6.3, 30.15, 3762.03, 235.82},
                         Row{250, 85, 25, 2.25, 10.2422, 973.594, 98.867}, Row{300, 85, 20, 3, 14.7083, 1908.66, 122.362}, Row{375, 100, 38, 3.75, 23.488, 4735.708, 308.095}}) {
        const auto q = sections::propertiesOf(millimetres(r.h, r.b, r.lip, r.t));
        EXPECT_NEAR(q.area * 1e4, r.area, 0.005 * r.area) << r.h;
        EXPECT_NEAR(q.ix * 1e8, r.ix, 0.005 * r.ix) << r.h;
        EXPECT_NEAR(q.iy * 1e8, r.iy, 0.005 * r.iy) << r.h;
    }
    // Centro de gravidade e de cisalhamento (cm).
    const auto a = sections::propertiesOf(millimetres(250, 85, 25, 2.25)), b = sections::propertiesOf(millimetres(375, 100, 38, 3.75));
    EXPECT_NEAR(a.centre * 100, 2.432, 0.01);
    EXPECT_NEAR(a.shear * 100, 6.062, 0.03);
    EXPECT_NEAR(b.centre * 100, 2.703, 0.01);
    EXPECT_NEAR(b.shear * 100, 6.813, 0.04);
    // U simples de chapa muito fina: expressões fechadas da linha média.
    const auto thin = sections::propertiesOf(millimetres(200.2, 80.1, 0, 0.2));
    const double B = 0.08, H = 0.2, t = 0.0002, e = 3 * B * B / (6 * B + H), xc = B * B / (2 * B + H);
    EXPECT_NEAR(thin.shear, e + xc, 0.01 * (e + xc));
    EXPECT_NEAR(thin.cw, t * B * B * B * H * H / 12 * (3 * B + 2 * H) / (6 * B + H), 0.01 * thin.cw);
}

TEST(ColdFormed, ImpossibleSizesAreRefusedWithAReason) {
    std::string why;
    for (const auto& d : {std::vector<double>{0.1, 0.05, 0.004, 0.003}, std::vector<double>{0.1, 0.01, 0.017, 0.003}, std::vector<double>{0.03, 0.05, 0.02, 0.002}, std::vector<double>{0.1, 0.05, 0.017, -1}}) {
        why.clear();
        EXPECT_FALSE(sections::compute("ue", d, &why));
        EXPECT_FALSE(why.empty());
    }
    EXPECT_FALSE(sections::compute("ud", {0.01, 0.05, 0.003}, &why));
    EXPECT_TRUE(sections::compute("ud", {0.1, 0.05, 0.003}));
}

// Placa apoiada nos quatro lados: k = 4 na compressão uniforme e 23,9 na flexão pura (Timoshenko).
TEST(FiniteStrip, SimplySupportedPlates) {
    const double b = 0.2, t = 0.002, unit = kPi * kPi * kModulus / (12 * (1 - 0.09)) * t * t / (b * b);
    const auto lowest = [&](bool bending, bool freeEdge) {
        Strips s;
        s.thickness = t;
        constexpr int n = 12;
        for (int i = 0; i <= n; ++i) {
            s.nodes.push_back({b * i / n, 0}), s.stress.push_back(bending ? 1 - 2.0 * i / n : 1);
            s.fixedX.push_back(i == 0), s.fixedY.push_back(i == 0 || (i == n && !freeEdge));
        }
        double least = 1e13;
        for (double l = 0.3 * b; l < (freeEdge ? 20 : 3) * b; l *= 1.02) least = std::min(least, bucklingFactor(s, l, least));
        return least / unit;
    };
    EXPECT_NEAR(lowest(false, false), 4.0, 0.04);
    EXPECT_NEAR(lowest(true, false), 23.9, 0.25);
    EXPECT_NEAR(lowest(false, true), 0.425, 0.01);
}

// Forças e momentos críticos publicados (faixas finitas, UFMG). A distorção de lá é a de modos separados, que dá
// mais do que a curva completa: a daqui fica do lado seguro, e mais longe nas chapas grossas.
TEST(ColdFormed, BucklingMatchesPublishedValues) {
    struct Row {
        double h, b, lip, t, localN, distN, localX, distX, localWeb;  // kN e kN·m
    };
    for (const Row& r : {Row{50, 25, 10, 1.2, 82.59, 106.37, 4.71, 3.08, 0.89}, Row{50, 25, 10, 3, 1309.94, 848.09, 76.89, 22.33, 13.27}, Row{300, 85, 25, 2, 48.12, 140.44, 23.13, 29.84, 2.14},
                         Row{300, 85, 25, 6.3, 1501.23, 1846.65, 707.61, 370.74, 63.94}, Row{300, 100, 25, 2.65, 116.67, 263.86, 56.52, 48.92, 5.82}, Row{300, 100, 25, 4.75, 671.65, 964.58, 323.10, 172.72, 32.87}}) {
        const auto p = profile(r.h, r.b, r.lip, r.t);
        const auto& e = cold::elasticOf(cold::foldedOf(p));
        const double thick = r.t / r.b > 0.07 ? 0.13 : 0.05;  // nas chapas grossas pesa o canto arredondado
        const auto near = [&](double value, double published, double low, const char* what) {
            EXPECT_LT(value, published * 1.02) << what << " " << r.h << "x" << r.b << "x" << r.t;
            EXPECT_GT(value, published * (1 - low)) << what << " " << r.h << "x" << r.b << "x" << r.t;
        };
        near(e.push.local * p.area / 1e3, r.localN, thick, "local, compressão");
        near(e.strong.local * p.wx / 1e3, r.localX, thick, "local, flexão");
        near(e.web.local * p.wyWeb / 1e3, r.localWeb, thick, "local, alma");
        near(e.push.distortional * p.area / 1e3, r.distN, 0.30, "distorção, compressão");
        near(e.strong.distortional * p.wx / 1e3, r.distX, 0.33, "distorção, flexão");
    }
}

// Exemplo 4.12 de Silva et al. (2014), refeito pela UFMG com o método da resistência direta.
TEST(ColdFormed, ColumnAndBeamMatchThePublishedExample) {
    const auto p = profile(300, 85, 25, 3);
    const Steel s{240e6, 400e6};
    const auto n = compression(p, s, 10.29, 2.5725, 2.5725);
    EXPECT_NEAR(step(n, "Nex (N)") / 1e3, 364.02, 1.0);
    EXPECT_NEAR(step(n, "Ney (N)") / 1e3, 399.95, 1.0);
    EXPECT_NEAR(step(n, "Nexz (N)") / 1e3, 276.48, 1.0);
    EXPECT_NEAR(n.value / 1e3, 136.59, 0.02 * 136.59);  // 137,89 pelas faixas finitas da referência
    const auto x = bendingStrong(p, s, 2.5725, 1.45);
    EXPECT_NEAR(step(x, "escoamento") / 1.1 / 1e3, 28.50, 0.02 * 28.50);
    EXPECT_NEAR(step(x, "Momento com a distorção") / 1.1 / 1e3, 28.28, 0.05 * 28.28);
    EXPECT_LT(x.value / 1e3, 28.50);
    EXPECT_GT(x.value / 1e3, 25.23);  // entre os dois valores publicados
    EXPECT_LE(bendingWeak(p, s, 2.5725).value / 1e3, 4.7256 * 1.01);
    EXPECT_GT(bendingWeak(p, s, 2.5725).value / 1e3, 0.92 * 4.6445);
    // UFPR: Ue 90x40x9x0,80, fy 250; a distorção manda, com 0,770 kN·m.
    const auto small = bendingStrong(profile(90, 40, 9, 0.8), {250e6, 400e6}, 0, 1);
    EXPECT_NEAR(small.value / 1e3, 0.770, 0.03 * 0.770);
    EXPECT_NE(small.mode.find("distorção"), std::string::npos);
}

TEST(ColdFormed, ResistancesAreContinuousAndMonotonic) {
    const Steel s{250e6, 400e6};
    for (const auto& section : catalog()) {
        if (!sections::isFolded(section.shape)) continue;
        const auto p = profileOf(section);
        ASSERT_TRUE(p) << section.name;
        double push = 1e30, bend = 1e30;
        for (double l = 0; l < 8; l += 0.1) {
            const auto n = compression(*p, s, l, l, l), m = bendingStrong(*p, s, l, 1);
            ASSERT_TRUE(std::isfinite(n.value) && n.value > 0) << section.name << " " << l;
            ASSERT_LE(n.value, push * (1 + 1e-9)) << section.name << " " << l;
            ASSERT_LE(m.value, bend * (1 + 1e-9)) << section.name << " " << l;
            if (l > 0.05) ASSERT_GT(n.value, 0.6 * push) << section.name << " " << l;
            push = n.value, bend = m.value;
        }
        EXPECT_LE(bendingStrong(*p, s, 0, 1).value, p->wx * s.fy / 1.1 * (1 + 1e-9));
        EXPECT_LE(bendingWeak(*p, s).value, p->wy * s.fy / 1.1 * (1 + 1e-9));
        EXPECT_LE(tension(*p, s, 0.75).value, p->area * s.fy / 1.1 * (1 + 1e-9));
        EXPECT_GT(shearStrong(*p, s).value, 0);
        EXPECT_GT(shearWeak(*p, s).value, 0);
        if (!p->zed && !p->tube) EXPECT_GT(p->x0, 0);
        if (!p->tube) EXPECT_GT(p->cw, 0);  // o tubo é simétrico e quase não empena
        EXPECT_TRUE(cold::outOfRange(*p).empty()) << section.name;
    }
    // Chapa mais grossa na mesma medida resiste mais por quilo de esbeltez.
    double last = 0;
    for (double t : {1.5, 2.0, 2.25, 2.65, 3.0, 3.35, 3.75, 4.25, 4.75}) {
        const double value = bendingStrong(profile(200, 75, 20, t), s, 2, 1).value;
        EXPECT_GT(value, last) << t;
        last = value;
    }
    EXPECT_FALSE(compression(profile(300, 85, 25, 1.2), s, 2, 2, 2).error.empty());
}

// Alma ao cortante, com kv = 5: escoamento, faixa inelástica e elástica, à mão.
TEST(ColdFormed, WebShearByHand) {
    const Steel s{250e6, 400e6};
    const auto by = [&](double t) { return shearStrong(profile(200, 75, 20, t), s).value; };
    const auto flat = [](double t) { return 0.2 - 4 * t; };
    EXPECT_NEAR(by(4.75), 0.6 * 250e6 * flat(0.00475) * 0.00475 / 1.1, 1);
    EXPECT_NEAR(by(2.65), 0.65 * 0.00265 * 0.00265 * std::sqrt(5 * 250e6 * 200e9) / 1.1, 1);
    EXPECT_NEAR(by(1.5), 0.905 * 200e9 * 5 * std::pow(0.0015, 3) / flat(0.0015) / 1.1, 1);
}

// O fator da telha no vento para cima: valores e limites dos ensaios de LaBoube.
TEST(ColdFormed, SheetingFactorAndItsLimits) {
    const Steel s{250e6, 400e6};
    const auto p = profile(200, 75, 20, 2);
    const double whole = cold::sectionMoment(p, s);
    EXPECT_NEAR(cold::uplift(p, s, false).value, 0.40 * whole, 1e-6);
    EXPECT_NEAR(cold::uplift(p, s, true).value, 0.60 * whole, 1e-6);
    for (const auto& out : {profile(300, 85, 25, 3), profile(200, 75, 20, 4.75), profile(200, 75, 0, 2.65), profile(50, 25, 10, 1.5)}) {
        const auto r = cold::uplift(out, s, false);
        EXPECT_FALSE(r.error.empty());
        EXPECT_EQ(r.value, 0);
    }
}

TEST(ColdFormed, SameAnswerFromManyThreads) {
    std::vector<std::future<double>> all;
    for (int i = 0; i < 8; ++i) all.push_back(std::async(std::launch::async, [] { return cold::elasticOf(millimetres(187, 71, 19, 2.1)).strong.distortional; }));
    const double first = all[0].get();
    for (std::size_t i = 1; i < all.size(); ++i) EXPECT_EQ(all[i].get(), first);
}

namespace {
// Terça de 5 m biapoiada, com nós de 2,5 em 2,5 m se rods; carga por metro para baixo positiva.
struct Purlin {
    model::StructuralModel m;
    MemberDesign design;
    Purlin(const std::string& name, double load, bool sheeted, bool rods = false, double span = 5, bool middle = false) {
        model::Section section;
        for (const auto& s : catalog())
            if (s.name == name) section = s;
        int steel = 0, own = 0, ids[3];
        for (const auto& item : model::presetMaterials())
            if (item.name.find("A36") != std::string::npos) EXPECT_FALSE(m.putMaterial(item, &steel));
        EXPECT_FALSE(m.putSection(section, &own));
        int k = 0;
        for (double x : {0.0, span / 2, span}) EXPECT_FALSE(m.addNode3d({x, 1, 3}, false, &ids[k++]));
        for (int i = 0; i < 2; ++i) {
            int id = 0;
            EXPECT_FALSE(m.addElement(ids[i], ids[i + 1], &id));
            EXPECT_FALSE(m.assign({id}, steel, own));
            Rules r;
            r.sheeted = sheeted;
            m.setSteelRules(id, r);
            model::Load l;
            l.type = model::LoadType::Distributed, l.value = -load;
            EXPECT_FALSE(m.addLoadOnElement(l, id, 0, span / 2));
        }
        auto held = model::kFixed3d;
        held.rz = false;
        EXPECT_FALSE(m.setSupport(ids[0], held));
        held.ux = false;
        EXPECT_FALSE(m.setSupport(ids[2], held));
        if (middle) EXPECT_FALSE(m.setSupport(ids[1], held));
        if (rods) {
            int out = 0, id = 0;
            EXPECT_FALSE(m.addNode3d({span / 2, 2.5, 3}, false, &out));
            EXPECT_FALSE(m.addElement(ids[1], out, &id));
            EXPECT_FALSE(m.assign({id}, steel, own));
            EXPECT_FALSE(m.setReleases(id, model::kReleaseMoment, 0));
            auto rail = model::kFixed3d;
            rail.uy = false;
            EXPECT_FALSE(m.setSupport(out, rail));
        }
        const auto r = solver::analyze(m, {});
        EXPECT_TRUE(r.spatial) << (r.errors.empty() ? "" : r.errors.front());
        if (!r.spatial) return;
        const auto all = designMembers<solver::Results3d>(m, {{&*r.spatial, 1, "cargas"}}, {r.spatial->spans, false});
        for (const auto& d : all)
            if (d.elements.front() == 1 || d.elements.back() == 1) design = d;
    }
};
}

TEST(ColdFormed, PurlinWithSheetingByHand) {
    const Steel s{250e6, 400e6};
    const auto p = profile(200, 75, 20, 2);
    const double moment = 1500 * 25.0 / 8;
    // Para baixo, a telha segura a mesa comprimida: vale a seção (local e distorção). Sem ela, tomba.
    const Purlin down("Ue 200 x 75 x 20 x 2,00", 1500, true), bare("Ue 200 x 75 x 20 x 2,00", 1500, false);
    ASSERT_TRUE(find(down.design, "Flexão em torno de x"));
    EXPECT_NEAR(find(down.design, "Flexão em torno de x")->demand, moment, 1);
    EXPECT_NEAR(find(down.design, "Flexão em torno de x")->capacity, bendingStrong(p, s, 0, 1).value, 1);
    EXPECT_LT(find(bare.design, "Flexão em torno de x")->capacity, 0.5 * find(down.design, "Flexão em torno de x")->capacity);
    EXPECT_NEAR(find(bare.design, "Flexão em torno de x")->capacity, bendingStrong(p, s, 5, 1.136).value, 0.005 * bendingStrong(p, s, 5, 1.136).value);
    // Para cima, 0,40 do momento da seção, se for melhor que o tombamento em todo o vão.
    const double free = bendingStrong(p, s, 5, 1.136).value, held = cold::uplift(p, s, false).value;
    const Purlin up("Ue 200 x 75 x 20 x 2,00", -1500, true), wide("Ue 200 x 75 x 20 x 2,00", -800, true, false, 7);
    EXPECT_GT(free, held);
    EXPECT_NEAR(find(up.design, "Flexão em torno de x")->capacity, free, 0.005 * free) << "em 5 m, o perfil sozinho já dá mais";
    EXPECT_NEAR(find(wide.design, "Flexão em torno de x")->capacity, held, 1e-6 * held) << "em 7 m, a telha ajuda";
    // Contínua em dois vãos de 7 m: 0,60, porque o apoio do meio inverte o momento.
    const Purlin twice("Ue 200 x 75 x 20 x 2,00", -1500, true, false, 14, true);
    const auto* bent = find(twice.design, "Flexão em torno de x");
    ASSERT_TRUE(bent);
    // Com 0,40, o meio do vão mandaria; com 0,60, manda o apoio, em que a mesa comprimida é a da telha.
    const double onSupport = 1500 * 49.0 / 8, inSpan = 0.0703 * 1500 * 49;
    EXPECT_GT(inSpan / held, onSupport / bendingStrong(p, s, 0, 1).value);
    EXPECT_LT(inSpan / cold::uplift(p, s, true).value, onSupport / bendingStrong(p, s, 0, 1).value);
    EXPECT_NEAR(bent->demand, onSupport, 0.01 * onSupport) << bent->mode;
    // Fora dos limites da regra, o texto diz por quê.
    const Purlin out("Ue 200 x 75 x 20 x 4,75", -1500, true);
    EXPECT_TRUE(std::any_of(out.design.notes.begin(), out.design.notes.end(), [](const auto& n) { return n.find("a telha não foi contada") != std::string::npos; }));
    // Uma linha de corrente no meio corta o comprimento livre pela metade.
    const Purlin rods("Ue 200 x 75 x 20 x 2,00", -1500, false, true);
    EXPECT_NEAR(rods.design.lb, 2.5, 1e-9);
    EXPECT_GT(find(rods.design, "Flexão em torno de x")->capacity, 1.5 * free);
    // Momento e cortante juntos entram quando mandam; numa viga curta e carregada, sim.
    EXPECT_FALSE(find(down.design, "Momento com cortante") && find(down.design, "Momento com cortante")->ratio < 1e-3);
}

// Seção que ondula em serviço tem flecha maior que a da inércia cheia.
TEST(ColdFormed, DeflectionUsesTheReducedInertia) {
    const auto p = profile(300, 85, 25, 2);
    EXPECT_EQ(cold::stiffnessShare(p, 0), 1);
    EXPECT_EQ(cold::stiffnessShare(p, 5e3), 1);
    const double some = cold::stiffnessShare(p, 20e3);
    EXPECT_LT(some, 1);
    EXPECT_GT(some, 0.7);
    EXPECT_LT(cold::stiffnessShare(p, 30e3), some);
}

TEST(ColdFormed, FilesKeepTheProfileAndTheSheeting) {
    Purlin beam("Ue 150 x 60 x 20 x 2,25", 800, true);
    persistence::Project p;
    p.model = beam.m;
    const auto json = persistence::toJson(p);
    EXPECT_NE(json.find("\"24.0\""), std::string::npos) << "sem Z nem suporte de terça, continua no 24.0";
    const auto back = persistence::fromJson(json);
    EXPECT_TRUE(back.model == p.model);
    EXPECT_TRUE(back.model.elements().begin()->second.steel.sheeted);
    // Sem nada disso, o arquivo continua no formato de antes.
    tests::Shed shed;
    EXPECT_EQ(persistence::toJson(shed.build()).find("\"24.0\""), std::string::npos);
}

// Z: ponto de simetria no meio da alma. Fórmulas fechadas da linha média numa chapa muito fina.
TEST(ColdFormed, ZedGeometryAndPrincipalAxes) {
    const double B = 0.08, H = 0.2, t = 0.0002;
    const auto q = sections::propertiesOf({0.2002, 0.0801, 0, t, true});
    EXPECT_NEAR(q.shear, 0, 1e-12);
    EXPECT_NEAR(q.cw, t * H * H * B * B * B / 12 * (B + 2 * H) / (2 * B + H), 0.01 * q.cw);
    EXPECT_NEAR(std::abs(q.ixy), t * B * B * H / 2, 0.01 * std::abs(q.ixy));
    const auto z = sections::propertiesOf({0.2, 0.075, 0.02, 0.002, true}), u = sections::propertiesOf({0.2, 0.075, 0.02, 0.002});
    EXPECT_NEAR(z.area, u.area, 1e-12);
    EXPECT_NEAR(z.ix, u.ix, 1e-9 * u.ix) << "virar uma mesa não muda a inércia forte";
    EXPECT_LT(z.least, z.iy);
    EXPECT_NEAR(z.least * (z.ix + z.iy - z.least), z.ix * z.iy - z.ixy * z.ixy, 1e-6 * z.ix * z.iy) << "produto das inércias principais";
    EXPECT_LT(z.wxFree, 0.6 * z.wx) << "solto de lado, o Z flexiona inclinado";
    EXPECT_EQ(u.wxFree, u.wx);
}

TEST(ColdFormed, ZedStrengthByHand) {
    const Steel s{250e6, 400e6};
    const auto z = profile(200, 75, 20, 2, true), u = profile(200, 75, 20, 2);
    // Chapas iguais ondulam na mesma tensão.
    const auto &ez = cold::elasticOf(cold::foldedOf(z)), &eu = cold::elasticOf(cold::foldedOf(u));
    EXPECT_NEAR(ez.push.local, eu.push.local, 0.01 * eu.push.local);
    EXPECT_NEAR(ez.strong.local, eu.strong.local, 0.01 * eu.strong.local);
    EXPECT_NEAR(ez.strong.distortional, eu.strong.distortional, 0.15 * eu.strong.distortional);
    // Tombamento: metade de r0 √(Ney Nez).
    const double L = 3, r0 = std::sqrt((z.ix + z.iy) / z.area), ney = kPi * kPi * kModulus * z.iy / (L * L), nez = (kPi * kPi * kModulus * z.cw / (L * L) + kShearModulus * z.j) / (r0 * r0);
    EXPECT_NEAR(step(bendingStrong(z, s, L, 1), "crítico do tombamento"), 0.5 * r0 * std::sqrt(ney * nez), 1);
    // Compressão com o mesmo comprimento nas duas direções: a menor inércia principal manda.
    EXPECT_NEAR(step(compression(z, s, L, L, L), "eixo inclinado"), kPi * kPi * kModulus * z.imin / (L * L), 1);
    // Telha: 0,50 e 0,70.
    const double whole = cold::sectionMoment(z, s);
    EXPECT_NEAR(cold::uplift(z, s, false).value, 0.50 * whole, 1e-6);
    EXPECT_NEAR(cold::uplift(z, s, true).value, 0.70 * whole, 1e-6);
    // Na barra: sem telha, o módulo é o da flexão inclinada.
    const Purlin bare("Ze 200 x 75 x 20 x 2,00", 700, false), held("Ze 200 x 75 x 20 x 2,00", 700, true);
    auto drift = z;
    drift.wx = z.wxFree;
    EXPECT_NEAR(find(bare.design, "Flexão em torno de x")->capacity, bendingStrong(drift, s, 5, 1.136).value, 0.005 * find(bare.design, "Flexão em torno de x")->capacity);
    EXPECT_NEAR(find(held.design, "Flexão em torno de x")->capacity, bendingStrong(z, s, 0, 1).value, 1);
    EXPECT_GT(find(bare.design, "Flecha")->demand, 1.5 * find(held.design, "Flecha")->demand);
}

// Esmagamento da alma (NBR 14762, anexo D), à mão.
TEST(ColdFormed, WebCrushingByHand) {
    const Steel s{250e6, 400e6};
    const auto by = [&](double whole, double r, double c, double h, double length, double t, double flat) {
        return whole * t * t * 250e6 * (1 - r) * (1 + c * std::sqrt(length / t)) * (1 - h * std::sqrt(flat / t)) / 1.35;  // raio interno = t
    };
    const double t = 0.002, flat = 0.2 - 4 * t;
    EXPECT_NEAR(cold::webCrushing(profile(200, 75, 20, 2), s, 0.05, true).value, by(4.3, 0.14, 0.35, 0.02, 0.05, t, flat), 1e-6);
    EXPECT_NEAR(cold::webCrushing(profile(200, 75, 20, 2), s, 0.10, false).value, by(15.8, 0.23, 0.14, 0.01, 0.10, t, flat), 1e-6);
    EXPECT_NEAR(cold::webCrushing(profile(200, 75, 20, 2, true), s, 0.05, true).value, by(5.7, 0.09, 0.02, 0.001, 0.05, t, flat), 1e-6);
    EXPECT_NEAR(cold::webCrushing(profile(200, 75, 0, 2), s, 0.05, true).value, by(4.6, 0.40, 0.60, 0.03, 0.05, t, flat), 1e-6);
    EXPECT_FALSE(cold::webCrushing(profile(200, 75, 20, 2), s, 0.01, true).error.empty());
    EXPECT_FALSE(cold::webCrushing(profile(200, 75, 20, 2), s, 0.45, false).error.empty());
}

TEST(ColdFormed, ConnectionsSayTheyAreNotCalculated) {
    Purlin beam("Ue 150 x 60 x 20 x 2,25", 800, true);
    EXPECT_TRUE(joints::proposeJoints(beam.m).empty());
    model::Joint j;
    j.kind = model::JointKind::Tab, j.node = beam.m.elements().begin()->second.start, j.bar = beam.m.elements().begin()->first;
    const auto d = joints::designJoint(beam.m, j, joints::Ends(beam.m, std::vector<concrete::LoadCase<solver::Results>>{}));
    ASSERT_FALSE(d.errors.empty());
    EXPECT_NE(d.errors.front().find("suporte de terça"), std::string::npos);
}

// Cartola e tubo: propriedades contra fórmulas fechadas da linha média, numa chapa muito fina.
TEST(ColdFormed, HatAndTubeGeometry) {
    const double t = 0.0002, H = 0.10, B = 0.08, C = 0.03;  // alma (a mesa da cartola), mesas e abas, na linha média
    Folded f{H + t, B + t, C + t / 2, t};
    f.hat = true;
    const auto q = sections::propertiesOf(f);
    EXPECT_NEAR(q.area, t * (H + 2 * B + 2 * C), 0.01 * q.area);
    const double e = B * (3 * H * H * B + 6 * H * H * C - 8 * C * C * C) / (H * H * H + 6 * H * H * B + 6 * H * H * C + 8 * C * C * C + 12 * H * C * C);
    EXPECT_NEAR(q.shear - (q.centre - t / 2), e, 0.02 * e) << "do meio da alma ao centro de cisalhamento";
    // O mesmo desenvolvimento com as bordas para dentro: mesma área e mesmo centro, menos inércia no plano da alma.
    auto u = f;
    u.hat = false;
    EXPECT_NEAR(sections::propertiesOf(u).area, q.area, 0.01 * q.area);
    EXPECT_LT(sections::propertiesOf(u).ix, q.ix);
    Folded k{0.1002, 0.0502, 0, t};
    k.tube = true;
    const auto w = sections::propertiesOf(k);
    EXPECT_NEAR(w.area, t * 0.30, 0.01 * w.area);
    EXPECT_NEAR(w.ix, t * (0.1 * 0.1 * 0.1 / 6 + 2 * 0.05 * 0.05 * 0.05), 0.01 * w.ix);
    EXPECT_NEAR(w.j, 4 * std::pow(0.1 * 0.05, 2) * t / 0.30, 0.02 * w.j) << "Bredt";
    EXPECT_NEAR(w.shear, 0, 1e-9);
    // No desenho, o tubo tem dois contornos e a cartola fica de pé.
    EXPECT_EQ(sections::drawn(k).size(), 2u);
    model::Section s;
    s.shape = "cr", s.dimensions = {0.1, 0.05, 0.02, 0.002};
    const auto p = profileOf(s);
    ASSERT_TRUE(p && p->hat);
    EXPECT_NEAR(p->d, 0.1, 1e-12);
    double wide = 0, high = 0;
    for (const auto& loop : sections::drawn(sections::foldedOf(s.shape, s.dimensions)))
        for (const auto& c : loop) wide = std::max(wide, 2 * std::abs(c[0])), high = std::max(high, std::abs(c[1]));
    EXPECT_GT(high, 0.05);
    EXPECT_NEAR(wide, 0.05 - 2 * 0.002 + 2 * 0.02, 1e-6) << "mesa por fora, abas para os dois lados";
}

// Tensões de flambagem publicadas (AISI RP21-01, mesmo método), em kip e kip·pol.
TEST(ColdFormed, BucklingMatchesTheAisiTables) {
    constexpr double kInch = 0.0254, kKip = 4448.222, kKipInch = 112.9848, kStiff = 29500.0 / 29007.5;  // E dos dois
    const auto of = [&](const char* shape, std::vector<double> d) {
        model::Section s;
        for (double& v : d) v *= kInch;
        s.shape = shape, s.dimensions = d;
        return *profileOf(s);
    };
    const auto near = [](const char* what, double mine, double theirs, double tolerance) {
        std::cout << "[AISI] " << what << ": " << mine << " contra " << theirs << "\n";
        EXPECT_NEAR(mine, theirs, tolerance * theirs) << what;
    };
    const auto c = of("ue", {9, 2.5, 0.773, 0.059});
    const auto e = cold::elasticOf(cold::foldedOf(c));
    near("9CS2.5x059, compressão, local", e.push.local * c.area * kStiff / kKip, 6.05, 0.03);
    near("9CS2.5x059, compressão, distorcional", e.push.distortional * c.area * kStiff / kKip, 13.39, 0.03);
    near("9CS2.5x059, flexão, local", e.strong.local * c.wx * kStiff / kKipInch, 84.55, 0.03);
    near("9CS2.5x059, flexão, distorcional", e.strong.distortional * c.wx * kStiff / kKipInch, 107.56, 0.13);
    const auto h = of("cr", {3, 4.5, 1.67, 0.135});
    near("3HU4.5x135, área", h.area / kInch / kInch, 1.74, 0.01);
    const auto k = cold::elasticOf(cold::foldedOf(h));
    near("3HU4.5x135, compressão, local", k.push.local * h.area * kStiff / kKip, 229.88, 0.03);
}

TEST(ColdFormed, HatAndTubeStrength) {
    const Steel s{250e6, 400e6};
    const auto of = [](const char* shape, std::vector<double> d) {
        model::Section q;
        q.shape = shape, q.dimensions = std::move(d);
        return *profileOf(q);
    };
    const double L = 3;
    // Tubo: esbeltez pela menor inércia, sem tombamento (torção enorme) e sem distorção.
    const auto tube = of("tf", {0.1, 0.05, 0.003});
    const auto e = cold::elasticOf(cold::foldedOf(tube));
    EXPECT_EQ(e.push.distortional, 0);
    const double ne = kPi * kPi * kModulus * tube.iy / (L * L), plain = tube.area * s.fy, slender = std::sqrt(plain / ne), chi = slender <= 1.5 ? std::pow(0.658, slender * slender) : 0.877 / (slender * slender);
    EXPECT_NEAR(compression(tube, s, L, L, L).value, chi * plain / 1.2, 0.01 * chi * plain) << "chapa grossa: a ondulação não manda";
    EXPECT_NEAR(bendingStrong(tube, s, L, 1).value, tube.wx * s.fy / 1.1, 0.02 * tube.wx * s.fy);
    // Cartola: a menor das três combinações de eixos e, curta, o escoamento.
    const auto hat = of("cr", {0.1, 0.05, 0.02, 0.002});
    EXPECT_GT(hat.iy, 0);
    const double push = compression(hat, s, L, L, L).value;
    EXPECT_LE(push, kPi * kPi * kModulus * std::min(hat.ix, hat.iy) / (L * L) / 1.2);
    EXPECT_GT(push, 0);
    const auto stout = of("cr", {0.075, 0.04, 0.025, 0.00475});
    EXPECT_NEAR(compression(stout, s, 0.01, 0.01, 0.01).value, stout.area * s.fy / 1.2, 0.03 * stout.area * s.fy);
    // Na fina, a aba curta gira antes: a distorção (NBR 14762, 9.7.3) manda, à mão com a força crítica das faixas.
    const double fdist = cold::elasticOf(cold::foldedOf(hat)).push.distortional * hat.area, y = hat.area * s.fy, l = std::sqrt(y / fdist);
    ASSERT_GT(l, 0.561);
    EXPECT_NEAR(compression(hat, s, 0.01, 0.01, 0.01).value, (1 - 0.25 / std::pow(l, 1.2)) * y / std::pow(l, 1.2) / 1.2, 0.01 * y);
    EXPECT_TRUE(cold::webCrushing(hat, s, 0.05, true).error.empty());
    // Mais comprida, nunca mais forte.
    for (const auto& p : {tube, hat}) {
        double before = 1e30, bent = 1e30;
        for (double l = 0.25; l < 8; l += 0.25) {
            const double now = compression(p, s, l, l, l).value, m = bendingStrong(p, s, l, 1).value;
            EXPECT_LE(now, before + 1e-6);
            EXPECT_LE(m, bent + 1e-6);
            before = now, bent = m;
        }
    }
    // Todas as do catálogo têm resistência ou dizem por que não.
    int count = 0;
    for (const auto& item : catalog())
        if (item.shape == "cr" || item.shape == "tf") {
            const auto p = *profileOf(item);
            ++count;
            EXPECT_TRUE(cold::outOfRange(p).empty()) << item.name << " " << cold::outOfRange(p);
            EXPECT_GT(compression(p, s, 2, 2, 2).value, 0) << item.name;
            EXPECT_GT(bendingStrong(p, s, 2, 1).value, 0) << item.name;
        }
    EXPECT_GE(count, 20);
}
