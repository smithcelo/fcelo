// Vento em galpões: coeficientes, pressão interna, distribuição às barras, combinações e deslocamento.
#include "core/actions/ShedWind.h"
#include "core/combinations/Combinations.h"
#include "helpers/Shed.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <cmath>
#include <iostream>
#include <numbers>

using namespace viga;
using namespace viga::actions;
using model::Action;
using model::StructuralModel;
using tests::Shed;

namespace {
using Openings = ShedSettings::Openings;

WindSettings shedSettings(Openings openings = Openings::AllFaces) {
    WindSettings s;
    s.v0 = 40, s.category = 3, s.s3 = 0.95;
    s.shed.on = true, s.shed.openings = openings;
    return s;
}
// Soma das cargas de uma ação no modelo: força em X, em Y e para cima, e o momento em torno da origem.
struct Sum {
    double x = 0, y = 0, z = 0, mx = 0, my = 0;
};
Sum sumOf(const StructuralModel& m, Action action) {
    Sum out;
    const auto add = [&](const model::Load& l, double force, model::Point3 at) {
        const double fx = l.direction == model::LoadDirection::X ? force : 0, fy = l.direction == model::LoadDirection::Depth ? force : 0,
                     fz = l.direction == model::LoadDirection::Y ? force : 0;
        out.x += fx, out.y += fy, out.z += fz;
        out.mx += at.y * fz - at.z * fy, out.my += at.z * fx - at.x * fz;
    };
    for (const auto& [id, l] : m.loads()) {
        if (l.action != action || !model::madeByWind(l.origin)) continue;
        if (l.node) add(l, l.value, m.point3d(l.node));
        for (const auto& s : l.segments) add(l, l.value * (s.b - s.a), m.pointOn3d(s.element, (s.a + s.b) / 2));
    }
    return out;
}
const ShedCase& caseOf(const ShedWind& w, std::size_t direction) {
    for (const auto& c : w.cases)
        if (c.direction == direction) return c;
    throw std::runtime_error("sentido");
}
}

TEST(ShedWind, RoofCoefficientsFollowTheTable) {
    // Linhas da tabela, reproduzida em trabalho da UNESP; e os três exemplos publicados abaixo.
    const auto low = roofCoefficients(15, 54, 6, 10);  // UFMG, galpão de 15 × 54 × 6 m, 10°: −1,2 e −0,4
    EXPECT_NEAR(low.windward, -1.2, 1e-12);
    EXPECT_NEAR(low.leeward, -0.4, 1e-12);
    EXPECT_NEAR(low.part1, -0.8, 1e-12);
    EXPECT_NEAR(low.part2, -0.6, 1e-12);
    EXPECT_NEAR(low.part3, -0.2, 1e-12);
    EXPECT_NEAR(low.length1, 12, 1e-12) << "a/4 = 13,5, limitado a 2h = 12";
    EXPECT_NEAR(low.strip, 2.25, 1e-12) << "0,15 b";
    EXPECT_NEAR(low.peak, -1.4, 1e-12);
    const auto office = roofCoefficients(12, 42, 6.5, 20);  // UFMG, 12 × 42 × 6,5 m, 20°: −0,7 e −0,5
    EXPECT_NEAR(office.windward, -0.7, 1e-12);
    EXPECT_NEAR(office.leeward, -0.5, 1e-12);
    // Entre duas linhas, interpola; h/b troca de faixa em 1/2 e 3/2.
    EXPECT_NEAR(roofCoefficients(20, 40, 6, 12.5).windward, -1.1, 1e-12);
    EXPECT_NEAR(roofCoefficients(20, 40, 10, 5).leeward, -0.4, 1e-12);
    EXPECT_NEAR(roofCoefficients(20, 40, 10.1, 5).leeward, -0.6, 1e-12);
    EXPECT_NEAR(roofCoefficients(10, 10, 5, 10).part3, -0.6, 1e-12) << "planta quadrada: igual ao segundo trecho";
    EXPECT_NEAR(roofCoefficients(10, 15, 5, 10).part3, -0.4, 1e-12);
    // Contínuo na inclinação, em toda faixa.
    for (double h : {4.0, 10.0, 20.0})
        for (double at = 0; at < 60; at += 0.25) {
            const auto a = roofCoefficients(10, 20, h, at), b = roofCoefficients(10, 20, h, at + 0.25);
            EXPECT_LT(std::abs(a.windward - b.windward), 0.04) << h << " " << at;
            EXPECT_LE(a.peak, std::min({a.windward, a.part1, 0.0}) + 0.21) << h << " " << at;
        }
}

TEST(ShedWind, WallCoefficientsAgreeWithTheBuildingOnes) {
    // As fachadas de frente e de trás têm de dar o mesmo que o vento de prédio, em qualquer proporção.
    for (double across : {8.0, 12.0, 17.0, 20.0, 30.0})
        for (double deep : {8.0, 12.0, 17.0, 20.0, 30.0})
            for (double h : {3.0, 7.0, 14.0, 30.0}) {
                const auto known = facadeCoefficients(across, deep, h);
                if (known.empty()) continue;
                const auto w = wallCoefficients(across, deep, h);
                EXPECT_NEAR(w.front, known[0], 1e-12);
                EXPECT_NEAR(-w.back, known[1], 1e-12) << across << " " << deep << " " << h;
                EXPECT_LE(w.side1, w.side2 + 1e-12);
                EXPECT_LE(w.length1 + w.length2, deep + 1e-9);
            }
    // 32 × 15 × 5 m, vento no menor lado (aula publicada): terceira parte −0,2.
    const auto w = wallCoefficients(15, 32, 5);
    EXPECT_NEAR(w.side3, -0.2, 1e-12);
    EXPECT_NEAR(w.length1, 8, 1e-12);
    EXPECT_NEAR(w.side1, -0.8, 1e-12);
    EXPECT_NEAR(w.side2, -0.4, 1e-12);
}

TEST(ShedWind, InternalPressure) {
    ShedShape g;
    g.u1 = 30, g.c1 = 15, g.eaves = g.ridge = 6, g.reason.clear();
    using V = std::vector<double>;
    ShedSettings s;
    EXPECT_EQ(internalCoefficients(s, g, 0), (V{0, -0.3}));
    s.openings = Openings::TwoFacesX;
    EXPECT_EQ(internalCoefficients(s, g, 0), (V{0.2}));
    EXPECT_EQ(internalCoefficients(s, g, 2), (V{-0.3}));
    s.openings = Openings::Sealed;
    EXPECT_EQ(internalCoefficients(s, g, 3), (V{0, -0.2}));
    s.openings = Openings::Given, s.given = {-0.1, 0.4};
    EXPECT_EQ(internalCoefficients(s, g, 1), (V{0.4, -0.1}));
    // Porta grande no lado −X: com vento +X, até +0,8; com −X, a sucção de trás.
    s.openings = Openings::Dominant, s.face = 0;
    for (const auto& [ratio, value] : {std::pair{1.0, 0.1}, std::pair{1.5, 0.3}, std::pair{1.75, 0.4}, std::pair{2.0, 0.5}, std::pair{3.0, 0.6}, std::pair{6.0, 0.8}, std::pair{20.0, 0.8}}) {
        s.ratio = ratio;
        const auto got = internalCoefficients(s, g, 0);
        ASSERT_EQ(got.size(), 2u);
        EXPECT_NEAR(got[0], value, 1e-12) << ratio;
        EXPECT_NEAR(got[1], -0.3, 1e-12) << "porta fechada";
    }
    EXPECT_NEAR(internalCoefficients(s, g, 1)[1], -0.5, 1e-12);
    EXPECT_NEAR(internalCoefficients(s, g, 2)[1], -0.8, 1e-12);
}

TEST(ShedWind, TheShedIsRecognised) {
    Shed shed;
    const auto m = shed.build().model;
    const auto g = shedOf(m);
    ASSERT_TRUE(g) << g.reason;
    EXPECT_FALSE(g.ridgeAlongX);
    EXPECT_NEAR(g.span(), 15, 1e-9);
    EXPECT_NEAR(g.length(), 15, 1e-9);
    EXPECT_NEAR(g.height(), 6, 1e-9);
    EXPECT_NEAR(g.slope(), 0.10, 1e-9);
    EXPECT_TRUE(looksShed(m));
    // Terças: duas por água e a da cumeeira, em cada um dos três vãos, sem as vigas de beiral.
    EXPECT_EQ(purlinsOf(m).size(), 15u);
    EXPECT_FALSE(purlinsOf(m).count(shed.roof[0]));
    EXPECT_TRUE(purlinsOf(m).count(shed.roof[1]));
    // Um telhado torto, ou sem pilares, não é.
    auto other = m;
    const auto top = other.point3d(other.elements().at(shed.rafters[0]).end);
    ASSERT_FALSE(other.addNode3d({top.x, top.y, top.z + 1}, false));
    int id = 0;
    ASSERT_FALSE(other.addElement(*other.nodeAtPoint(top), *other.nodeAtPoint({top.x, top.y, top.z + 1}), &id));
    EXPECT_FALSE(shedOf(other));
    EXPECT_FALSE(shedOf(StructuralModel{}));
}

TEST(ShedWind, ForcesMatchTheHandCalculation) {
    Shed shed;
    auto m = shed.build().model;
    auto s = shedSettings();
    s.shed.peaks = false;
    const auto wind = computeShedWind(m, s);
    ASSERT_TRUE(wind.errors.empty()) << wind.errors.front();
    EXPECT_EQ(wind.roofBars, "terças");
    ASSERT_EQ(wind.cases.size(), 4u);
    EXPECT_GT(applyShedWind(m, wind), 0);
    // Vento em +X, perpendicular à cumeeira. h/b = 0,4 e 5,71°: telhado −0,943 e −0,4; paredes +0,7 e −0,4.
    const auto& c = caseOf(wind, 0);
    const double q = 0.613 * std::pow(40 * 0.95 * c.s2Wall, 2), qr = 0.613 * std::pow(40 * 0.95 * c.s2Roof, 2);
    EXPECT_NEAR(c.s2Wall, 0.94 * std::pow(0.6, 0.10), 1e-12);
    EXPECT_NEAR(c.s2Roof, 0.94 * std::pow(0.675, 0.10), 1e-12);
    const double degrees = std::atan(0.10) * 180 / std::numbers::pi, cw = -0.9 - 0.3 * (degrees - 5) / 5;
    EXPECT_NEAR(c.roof.windward, cw, 1e-12);
    // A água tem 7,5 m em planta: para cima, ce·q·7,5·15; de lado, vezes a inclinação.
    const double plan = 7.5 * 15 * qr;
    for (std::size_t v = 0; v < 2; ++v) {
        const double ci = v ? -0.3 : 0;
        const auto got = sumOf(m, v ? Action::WindXPlus2 : Action::WindXPlus);
        EXPECT_NEAR(got.z, -(cw - ci - 0.4 - ci) * plan, 5) << v;
        EXPECT_NEAR(got.x, (0.7 + 0.4) * q * 6 * 15 + ((cw - ci) - (-0.4 - ci)) * plan * 0.10, 5) << "a pressão interna não empurra o galpão de lado";
        EXPECT_NEAR(got.y, 0, 1);
        EXPECT_NEAR(got.x, c.total[v][0], 5);
        EXPECT_NEAR(got.z, c.total[v][2], 5);
    }
    // Vento contrário: espelhado.
    const auto plus = sumOf(m, Action::WindXPlus), minus = sumOf(m, Action::WindXMinus);
    EXPECT_NEAR(plus.x, -minus.x, 1);
    EXPECT_NEAR(plus.z, minus.z, 1);
    // Vento em Y, no oitão: a parede tem 15 × 6 m mais o triângulo de 0,75 m.
    const auto y = sumOf(m, Action::WindYPlus);
    EXPECT_NEAR(y.y, (0.7 + 0.4) * q * (15 * 6 + 15 * 0.75 / 2), 20);
    EXPECT_NEAR(y.x, 0, 1) << "as duas paredes laterais se equilibram";
    // Telhado: 5 m com −0,8, 2,5 m com o segundo trecho e, na planta quadrada, o resto igual.
    const double second = -0.4 - 0.2 * (degrees - 5) / 5;
    EXPECT_NEAR(caseOf(wind, 2).roof.length1, 5, 1e-12);
    EXPECT_NEAR(y.z, (0.8 * 5 + -second * 10) * 15 * qr, 20);
    // Aplicar de novo troca, não soma; o vento desenhado pelo usuário fica.
    const auto count = m.loads().size();
    applyShedWind(m, wind);
    EXPECT_EQ(m.loads().size(), count);
}

TEST(ShedWind, EveryPathCarriesTheSameWind) {
    // Com terças, só com vigas, com longarinas, com a cumeeira em X e com as barras desenhadas ao contrário: a soma não muda.
    const auto totals = [](const StructuralModel& original, bool turned) {
        auto m = original;
        auto s = shedSettings(Openings::Dominant);
        s.shed.peaks = false, s.shed.face = turned ? 2 : 0;
        const auto wind = computeShedWind(m, s);
        EXPECT_TRUE(wind.errors.empty()) << (wind.errors.empty() ? "" : wind.errors.front());
        applyShedWind(m, wind);
        std::vector<Sum> out;
        for (int a = static_cast<int>(Action::WindXPlus); a < model::kActions; ++a) out.push_back(sumOf(m, static_cast<Action>(a)));
        return std::pair{out, wind};
    };
    Shed shed;
    const auto base = shed.build().model;
    const auto [first, wind] = totals(base, false);
    // Sem as terças: as vigas dos pórticos recebem.
    auto bare = base;
    bare.remove({}, {shed.roof.begin(), shed.roof.end()}, {});
    const auto [second, on] = totals(bare, false);
    EXPECT_EQ(on.roofBars, "vigas do telhado");
    // Com longarinas nas laterais.
    auto walled = base;
    for (double x : {0.0, 15.0})
        for (int k = 0; k < 3; ++k)
            for (double z : {2.0, 4.0}) {
                std::array<int, 2> ends{};
                for (int e = 0; e < 2; ++e) {
                    const model::Point3 at{x, 5.0 * (k + e), z};
                    if (const auto known = walled.nodeAtPoint(at)) ends[static_cast<std::size_t>(e)] = *known;
                    else ASSERT_FALSE(walled.addNode3d(at, true, &ends[static_cast<std::size_t>(e)]));
                }
                ASSERT_FALSE(walled.addElement(ends[1], ends[0]));  // desenhada ao contrário
            }
    const auto [third, with] = totals(walled, false);
    EXPECT_EQ(with.wallBars, "longarinas e pilares");
    for (std::size_t i = 0; i < first.size(); ++i)
        for (const auto& [one, name] : {std::pair{&second[i], "vigas"}, std::pair{&third[i], "longarinas"}}) {
            EXPECT_NEAR(first[i].x, one->x, 30) << i << name;
            EXPECT_NEAR(first[i].y, one->y, 30) << i << name;
            EXPECT_NEAR(first[i].z, one->z, 30) << i << name;
        }
}

TEST(ShedWind, PeaksStayInThePurlins) {
    Shed shed;
    const auto base = shed.build();
    const auto solve = [&](bool peaks) {
        auto p = base;
        auto s = shedSettings();
        s.shed.peaks = peaks;
        const auto wind = computeShedWind(p.model, s);
        applyShedWind(p.model, wind);
        return std::pair{solver::analyzeCombinations(p.model, p.analysis), p.model};
    };
    const auto [with, a] = solve(true);
    const auto [without, b] = solve(false);
    const auto up = sumOf(a, Action::WindXPlus), plain = sumOf(b, Action::WindXPlus);
    EXPECT_NEAR(up.z, plain.z, 2) << "a soma é a mesma: o pico volta nos nós";
    EXPECT_NEAR(up.mx, plain.mx, 20);
    EXPECT_NEAR(up.my, plain.my, 20);
    ASSERT_TRUE(with.characteristic.spatial && without.characteristic.spatial);
    // Terça de borda leva mais; as reações não mudam.
    const auto worst = [&](const solver::Combined& all, int bar) {
        for (const auto& e : all.envelope.bars)
            if (e.element == bar) return std::max(std::abs(e.max[static_cast<std::size_t>(solver::Effort::MomentZ)].value), std::abs(e.min[static_cast<std::size_t>(solver::Effort::MomentZ)].value));
        return 0.0;
    };
    EXPECT_GT(worst(with, shed.roof[1]), 1.05 * worst(without, shed.roof[1]));
    for (std::size_t i = 0; i < with.envelope.supports.size(); ++i)
        EXPECT_NEAR(with.envelope.supports[i].min[2].value, without.envelope.supports[i].min[2].value, 60);
}

TEST(ShedWind, UpliftReachesTheBases) {
    Shed shed;
    auto p = shed.build();
    auto s = shedSettings(Openings::Dominant);
    s.shed.ratio = 6;
    const auto wind = computeShedWind(p.model, s);
    applyShedWind(p.model, wind);
    const auto all = solver::analyzeCombinations(p.model, p.analysis);
    ASSERT_TRUE(all.solved());
    EXPECT_TRUE(all.failures.empty());
    double least = 0;
    for (const auto& e : all.envelope.supports) least = std::min(least, e.min[2].value);
    std::cout << "[vento] maior arrancamento na base: " << -least / 1e3 << " kN em " << all.list.size() << " combinações\n";
    EXPECT_LT(least, -5e3) << "com a porta aberta, o telhado leve levanta";
    // Cada combinação tem no máximo um vento.
    for (const auto& c : all.list) {
        int winds = 0;
        for (int a = static_cast<int>(Action::WindXPlus); a < model::kActions; ++a) winds += c.factors[static_cast<std::size_t>(a)] != 0;
        EXPECT_LE(winds, 1) << c.formula();
    }
    // Pilares de aço, um pavimento: H/300 com o vento inteiro.
    ASSERT_FALSE(all.drift.empty());
    for (const auto& d : all.drift) {
        EXPECT_TRUE(d.steel);
        EXPECT_NEAR(d.height, 6, 1e-6);
        EXPECT_NEAR(d.topLimit, 0.020, 1e-9);
    }
}

TEST(ShedWind, FlatFrameInThePlane) {
    StructuralModel m;
    const auto node = [&](double x, double z) {
        int id = 0;
        EXPECT_FALSE(m.addNodeAt(x, z, false, &id));
        return id;
    };
    const int a = node(0, 0), b = node(0, 5), c = node(8, 6), d = node(16, 5), e = node(16, 0);
    for (const auto& [i, j] : {std::pair{a, b}, std::pair{b, c}, std::pair{c, d}, std::pair{d, e}}) ASSERT_FALSE(m.addElement(i, j));
    auto s = shedSettings();
    s.influence = 6, s.facade = 36;
    const auto wind = computeShedWind(m, s);
    ASSERT_TRUE(wind.errors.empty()) << wind.errors.front();
    ASSERT_EQ(wind.cases.size(), 3u) << "±X e um caso com o vento no oitão";
    applyShedWind(m, wind);
    const auto& k = caseOf(wind, 0);
    const auto up = sumOf(m, Action::WindXPlus);
    EXPECT_NEAR(up.z, -(k.roof.windward + k.roof.leeward) * k.roofPressure * 8 * 6, 5);
    EXPECT_NEAR(up.x, (k.walls.front - k.walls.back) * k.wallPressure * 5 * 6 + (k.roof.windward - k.roof.leeward) * k.roofPressure * 1 * 6, 5);
    const auto side = sumOf(m, Action::WindYPlus);
    EXPECT_NEAR(side.x, 0, 1);
    EXPECT_GT(side.z, 0);
}

TEST(ShedWind, SavedAndRefusedWhenItDoesNotApply) {
    Shed shed;
    auto p = shed.build();
    p.wind = shedSettings(Openings::Dominant);
    p.wind.shed.face = 3, p.wind.shed.ratio = 2.5, p.wind.shed.peaks = false;
    applyShedWind(p.model, computeShedWind(p.model, p.wind));
    const auto text = persistence::toJson(p);
    EXPECT_NE(text.find("\"21.0\""), std::string::npos);
    const auto back = persistence::fromJson(text);
    EXPECT_EQ(back.wind, p.wind);
    EXPECT_EQ(back.model.loads(), p.model.loads());
    // Projeto sem isso continua na versão dele.
    EXPECT_EQ(persistence::toJson(Shed{}.build()).find("\"21.0\""), std::string::npos);
    auto s = shedSettings();
    s.v0 = 5;
    EXPECT_FALSE(computeShedWind(p.model, s).errors.empty());
    s = shedSettings(Openings::Given), s.shed.given = {3, 0};
    EXPECT_FALSE(computeShedWind(p.model, s).errors.empty());
    // Telhado com falha nas terças e sem vigas não aceita meia carga.
    auto broken = p.model;
    broken.remove({}, {shed.roof[0], shed.roof[1], shed.roof[2], shed.roof[3], shed.roof[4], shed.roof[5], shed.roof[6], shed.rafters[1], shed.rafters[7], shed.rafters[13], shed.rafters[19]}, {});
    const auto wrong = computeShedWind(broken, shedSettings());
    EXPECT_FALSE(wrong.errors.empty());
}
