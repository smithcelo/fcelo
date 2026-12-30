// Vigas mistas de aço e concreto: seção com exemplos publicados, conectores, fases e viga no modelo.
#include "core/combinations/Combinations.h"
#include "core/materials/Presets.h"
#include "core/sections/Shapes.h"
#include "core/steel/Member.h"
#include "helpers/SteelFloor.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <cmath>
#include <iostream>

using namespace viga;
using namespace viga::metal;
using model::StructuralModel;

namespace {
Profile plates(double d, double bf, double tw, double tf) {
    const std::vector<double> sizes{d, bf, tw, tf};
    const auto full = sections::compute("i", sizes);
    EXPECT_TRUE(full);
    return *profileOf({0, "teste", full->area, full->inertia, "cm2", "cm4", "i", sizes, "mm"});
}
void within(double got, double published, double percent, const char* what) {
    std::cout << "[publicado] " << what << ": " << published << " · SIGMA " << got << "\n";
    EXPECT_NEAR(got, published, std::abs(published) * percent / 100) << what;
}
CompositeSection section(const Profile& p, double fy, double width, double tc, double hf, double fck) { return {p, fy, width, tc, hf, fck, 0}; }
}

TEST(CompositeSection, FullAndPartialMatchPublishedExamples) {
    // UFMG, VS 400 × 32 em aço de 350 MPa, laje de 75 + 75 mm, C20, 2 m de largura efetiva, vão de 8 m.
    auto a = section(plates(0.400, 0.140, 0.00475, 0.008), 350e6, 2.0, 0.075, 0.075, 20e6);
    a.modulus = 21290e6;  // o Ec do exemplo
    within(a.p.area * 1e4, 40.6, 0.2, "VS 400, área (cm²)");
    within(a.steelForce() / 1e3, 1291.89, 0.2, "VS 400, força no aço (kN)");
    const auto full = compositeMoment(a, 1e9);
    within(full.value / 1e3, 417.86, 0.2, "VS 400, interação completa (kN·m)");
    within(full.depth * 100, 5.31, 0.3, "altura comprimida da laje (cm)");
    EXPECT_EQ(full.neutral, 0);
    const auto half = compositeMoment(a, 0.5 * a.full());
    within(half.value / 1e3, 344.87, 0.3, "VS 400, interação de 50% (kN·m)");
    within(half.neutral * 100, 0.73, 2, "linha neutra na mesa (cm)");
    within(minimumInteraction(350e6, 8), 0.50, 1, "interação mínima, 8 m");
    within(transformed(a, false).inertia * 1e8, 43204, 0.5, "inércia homogeneizada (cm⁴)");
    within(transformed(a, true).inertia * 1e8, 33581, 0.5, "a mesma, longa duração (cm⁴)");
    within(effectiveInertia(a, 0.5, false) * 1e8, 33727, 0.5, "inércia efetiva a 50% (cm⁴)");
    within(effectiveInertia(a, 0.5, true) * 1e8, 26923, 0.5, "a mesma, longa duração (cm⁴)");
    within(effectiveBottom(a, 1, false) * 1e6, 962, 1, "módulo de baixo (cm³)");
    within(effectiveBottom(a, 1, true) * 1e6, 890, 1, "o mesmo, longa duração (cm³)");
    within(effectiveBottom(a, 0.5, false) * 1e6, 839, 1, "o mesmo a 50% (cm³)");
    // UFMG, PS 350 e PS 600, laje de 85 + 75 mm, C30.
    const auto b = section(plates(0.350, 0.150, 0.00635, 0.008), 350e6, 2.0, 0.085, 0.075, 30e6);
    within(b.full() / 1e3, 1438.47, 0.1, "PS 350, força (kN)");
    within(compositeMoment(b, 1e9).value / 1e3, 453.49, 0.2, "PS 350, interação completa (kN·m)");
    within(compositeMoment(b, minimumInteraction(350e6, 8) * b.full()).value / 1e3, 357.0, 0.5, "PS 350, interação mínima (kN·m)");
    const auto c = section(plates(0.600, 0.200, 0.008, 0.0095), 350e6, 2.25, 0.085, 0.075, 30e6);
    within(c.full() / 1e3, 2688, 0.1, "PS 600, força (kN)");
    within(compositeMoment(c, 1e9).value / 1e3, 1148.33, 0.2, "PS 600, interação completa (kN·m)");
    within(minimumInteraction(350e6, 9), 0.53, 1, "interação mínima, 9 m");
    within(compositeMoment(c, minimumInteraction(350e6, 9) * c.full()).value / 1e3, 1002.99, 0.5, "PS 600, interação mínima (kN·m)");
}

TEST(CompositeSection, StudsMatchPublishedExamples) {
    const double ec = 4760e6 * std::sqrt(30.0);
    within(studCapacity(0.01905, 415e6, 30e6, ec, {1, 0.75}) / 1e3, 70.97, 0.1, "pino de 19 mm, Rp 0,75 (kN)");
    within(studCapacity(0.01905, 415e6, 30e6, ec, {1, 1}) / 1e3, 94.63, 0.1, "pino de 19 mm, laje maciça (kN)");
    // Concreto fraco manda; mais pinos por nervura valem menos cada um.
    EXPECT_LT(studCapacity(0.019, 415e6, 15e6, 4760e6 * std::sqrt(15.0), {1, 1}), studCapacity(0.019, 415e6, 40e6, 4760e6 * std::sqrt(40.0), {1, 1}));
    EXPECT_GT(studFactors(0.075, false, 1).group, studFactors(0.075, false, 2).group);
    EXPECT_GT(studFactors(0.075, false, 2).group, studFactors(0.075, false, 3).group);
    EXPECT_EQ(studFactors(0, false, 2).group, 1);
}

TEST(CompositeSection, GrowsFromBareSteelToFullInteraction) {
    for (const auto& p : {plates(0.400, 0.140, 0.00475, 0.008), plates(0.303, 0.203, 0.0075, 0.0131), plates(0.150, 0.100, 0.0043, 0.0049)})
        for (double tc : {0.05, 0.08, 0.15})
            for (double width : {0.3, 1.0, 3.0}) {
                const auto s = section(p, 345e6, width, tc, 0, 25e6);
                // Sem conector, é o momento plástico do aço; com ele, só cresce.
                EXPECT_NEAR(compositeMoment(s, 0).value, p.zx * 345e6 / 1.10, 0.004 * p.zx * 345e6);
                double before = 0;
                for (int i = 0; i <= 20; ++i) {
                    const auto r = compositeMoment(s, s.full() * i / 20);
                    EXPECT_GE(r.value, before - 1e-6);
                    before = r.value;
                }
                EXPECT_NEAR(compositeMoment(s, 5 * s.full()).value, before, 1e-6) << "mais conector que o necessário não soma";
                // Equilíbrio: nunca mais que a força vezes o braço possível, mais o plástico do aço.
                EXPECT_LT(before, s.full() * (p.d / 2 + tc) + p.zx * 345e6 / 1.10);
                // A inércia mista fica entre a do aço e a do conjunto rígido, e a lenta é menor.
                EXPECT_GT(transformed(s, true).inertia, p.ix);
                EXPECT_GT(transformed(s, false).inertia, transformed(s, true).inertia);
                EXPECT_NEAR(effectiveInertia(s, 0, false), p.ix, 1e-12);
            }
    EXPECT_FALSE(compositeMoment(section(plates(1.2, 0.3, 0.005, 0.0125), 345e6, 2, 0.1, 0, 25e6), 1e6).error.empty()) << "alma esbelta";
}

namespace {
struct Floor : tests::SteelFloor {
    using SteelFloor::SteelFloor;
    std::vector<MemberDesign> design() const {
        const auto all = solver::analyzeCombinations(p.model, p.analysis);
        EXPECT_TRUE(all.solved());
        std::vector<concrete::LoadCase<solver::Results3d>> cases;
        for (int i : all.ultimate()) cases.push_back({&*all.analyses[static_cast<std::size_t>(i)].spatial, 1, all.list[static_cast<std::size_t>(i)].name()});
        Settings settings;
        settings.spans = all.characteristic.spatial->spans;
        if (anyComposite(p.model)) settings.stages = std::make_shared<const Stages>(stagesOf(p.model, p.analysis));
        return designMembers(p.model, cases, settings);
    }
};
const MemberDesign& of(const std::vector<MemberDesign>& all, int bar) {
    for (const auto& d : all)
        if (std::find(d.elements.begin(), d.elements.end(), bar) != d.elements.end()) return d;
    throw std::runtime_error("barra");
}
const Check* find(const MemberDesign& d, const std::string& name) {
    for (const auto& c : d.checks)
        if (c.name == name) return &c;
    return nullptr;
}
std::string words(const MemberDesign& d) {
    std::string out = d.name + " " + d.section + ": ";
    for (const auto& f : d.failures) out += f + " ";
    return out;
}
}

TEST(CompositeBeam, StagesAndDeflectionByHand) {
    Floor f;
    const int inner = f.beams[1];
    Composite c;
    c.deck = 0;
    f.compose(inner, c);
    const auto stages = stagesOf(f.p.model, f.p.analysis);
    ASSERT_TRUE(stages.error.empty()) << stages.error;
    const auto& list = stages.bars.at(inner);
    const auto& mid = list[list.size() / 2];
    // Faixa de 2,5 m: laje de 12 cm (25 kN/m³) e o perfil; depois 1,5 e 3 kN/m².
    const double own = f.p.model.sections().at(f.p.model.elements().at(inner).section).area * f.p.model.materials().at(f.steel).unitWeight, l2 = 8.0 * 8.0 / 8;
    EXPECT_NEAR(mid.wet, (0.12 * 25e3 * 2.5 + own) * l2, 0.01 * mid.wet);
    EXPECT_NEAR(mid.workers, 1000 * 2.5 * l2, 60);
    EXPECT_NEAR(mid.permanent - mid.wet, 1500 * 2.5 * l2, 60);
    EXPECT_NEAR(mid.live, 3000 * 2.5 * l2, 100);
    const auto all = f.design();
    const auto& d = of(all, inner);
    ASSERT_TRUE(d.composite) << words(d);
    const auto& k = *d.composite;
    EXPECT_NEAR(k.section.width, 2.0, 1e-9) << "vão/8 de cada lado";
    // Flecha: 5 q l⁴ / 384 EI, com a inércia de cada fase.
    const auto sag = [&](double q, double inertia) { return 5 * q * std::pow(8.0, 4) / (384 * kModulus * inertia); };
    EXPECT_NEAR(k.wetSag, sag(0.12 * 25e3 * 2.5 + own, k.section.p.ix), 0.02 * k.wetSag);
    EXPECT_NEAR(k.permanentSag, sag(1500 * 2.5, effectiveInertia(k.section, k.interaction, true)), 0.02 * k.permanentSag);
    EXPECT_NEAR(k.liveSag, sag(3000 * 2.5, effectiveInertia(k.section, k.interaction, false)), 0.02 * k.liveSag);
    EXPECT_GT(k.creepSag, 0);
    EXPECT_NEAR(k.wetMoment, 1.3 * (mid.wet + mid.workers), 1);
    EXPECT_NEAR(k.limit, 8.0 / 350, 1e-9);
    // A viga de borda tem laje de um lado só.
    Floor edge;
    edge.compose(edge.beams[0], c);
    const auto borders = edge.design();
    const auto& e = of(borders, edge.beams[0]);
    ASSERT_TRUE(e.composite) << words(e);
    EXPECT_NEAR(e.composite->section.width, 1.0, 1e-9);
    EXPECT_TRUE(e.composite->slab.freeLeft || e.composite->slab.freeRight);
    // Sem espaço para ancorar na borda, a costura vai em grampos, com duas pernas; na viga interna, em barras retas.
    EXPECT_TRUE(e.composite->hairpin);
    EXPECT_FALSE(k.hairpin);
    const double legs = 2 * std::acos(-1.0) * e.composite->bar * e.composite->bar / 4 / e.composite->barSpacing;
    EXPECT_GE(legs, e.composite->sew.steel * (1 - 1e-9));
    EXPECT_GE(e.composite->barLength, 2 * (1.0 + 44 * e.composite->bar));
    EXPECT_GE(std::acos(-1.0) * k.bar * k.bar / 4 / k.barSpacing, k.sew.steel * (1 - 1e-9));
    EXPECT_GE(k.barLength, 2 * (1.0 + 44 * k.bar) - 1e-9);
}

TEST(CompositeBeam, StudsAreTheFewestThatHold) {
    Floor f;
    f.compose(f.beams[1]);
    const auto all = f.design();
    const auto& d = of(all, f.beams[1]);
    ASSERT_TRUE(d.composite) << words(d);
    const auto& k = *d.composite;
    std::cout << "[viga mista] " << d.section << ": " << k.studs << " conectores a cada " << k.spacing * 100 << " cm, interação " << k.interaction * 100 << "% (mínimo " << k.least * 100 << "%), MRd " << k.moment.value / 1e3
              << " kN·m, flecha " << k.sag * 1e3 << " mm de " << k.limit * 1e3 << ", uso " << d.ratio << "\n";
    EXPECT_GE(k.interaction, k.least - 1e-9);
    EXPECT_GE(k.spacing, 6 * 0.019 - 1e-9);
    EXPECT_LE(k.spacing, std::min(8 * 0.12, 0.915) + 1e-9);
    // Com dois a menos, falta conector ou falta momento: a fase de obra e a flecha não entram nesta conta.
    Floor fewer;
    Composite typed;
    typed.studs = k.studs - 2;
    fewer.compose(fewer.beams[1], typed);
    const auto poor = fewer.design();
    const auto& less = of(poor, fewer.beams[1]);
    ASSERT_TRUE(less.composite) << words(less);
    EXPECT_EQ(less.composite->studs, typed.studs);
    EXPECT_TRUE(less.composite->interaction < less.composite->least - 1e-6 || find(less, "Flexão em torno de x")->ratio > 1) << words(less);
    EXPECT_GE(k.interaction, k.least);
    EXPECT_LE(find(d, "Flexão em torno de x")->ratio, 1);
    // O aço sozinho resiste bem menos.
    const auto alone = Floor{}.design();
    EXPECT_GT(find(of(alone, f.beams[1]), "Flexão em torno de x")->ratio, 1.3 * find(d, "Flexão em torno de x")->ratio);
    // Escorada: a obra não pesa no aço, e a flecha muda.
    Floor propped;
    Composite c;
    c.shored = true;
    propped.compose(propped.beams[1], c);
    const auto held = propped.design();
    const auto& s = *of(held, propped.beams[1]).composite;
    EXPECT_EQ(s.wetSag, 0);
    EXPECT_FALSE(find(of(held, propped.beams[1]), "Fase de obra, só o aço"));
    EXPECT_LT(s.sag, k.sag);
    // Contraflecha desconta.
    Floor arched;
    c = {}, c.camber = 0.01;
    arched.compose(arched.beams[1], c);
    const auto bent = arched.design();
    EXPECT_NEAR(of(bent, arched.beams[1]).composite->sag, k.sag - 0.01, 1e-6);
}

TEST(CompositeBeam, DeckAndRefusals) {
    Floor f;
    Composite c;
    c.deck = 0.050;
    f.compose(f.beams[1], c);
    // 12 cm com nervura de 5: 7 cm de concreto. O pino passa 4 cm da fôrma.
    const auto all = f.design();
    const auto& d = of(all, f.beams[1]);
    ASSERT_TRUE(d.composite) << words(d);
    EXPECT_NEAR(d.composite->section.tc, 0.07, 1e-12);
    EXPECT_GE(d.composite->height, 0.090 - 1e-9);
    EXPECT_NEAR(std::fmod(d.composite->spacing + 1e-9, 0.274), 0, 1e-6) << "só cabe pino nas nervuras";
    const auto says = [](const MemberDesign& d2, const char* what) {
        return !d2.composite && std::any_of(d2.failures.begin(), d2.failures.end(), [&](const auto& t) { return t.find(what) != std::string::npos; });
    };
    c.deck = 0.09;
    f.compose(f.beams[1], c);
    EXPECT_TRUE(says(of(f.design(), f.beams[1]), "75 mm"));
    c.deck = 0.075;
    f.compose(f.beams[1], c);
    EXPECT_TRUE(says(of(f.design(), f.beams[1]), "5 cm"));
    // Ponta engastada, sem laje e pilar: recusa e verifica como aço comum.
    Floor g;
    g.compose(g.girders[1]);
    for (int id : g.girders) g.compose(id);
    EXPECT_TRUE(says(of(g.design(), g.girders[1]), "biapoiada"));
    Floor h;
    for (int id : {1, 2, 3}) h.p.model.removeSlab(id);
    h.compose(h.beams[1]);
    EXPECT_TRUE(says(of(h.design(), h.beams[1]), "não há laje"));
}

TEST(CompositeBeam, SavedInTheProject) {
    Floor f;
    Composite c;
    c.deck = 0.05, c.studs = 30, c.camber = 0.015, c.shored = true, c.stud = 0.016, c.pitch = 0.2, c.alongDeck = true;
    f.compose(f.beams[2], c);
    const auto text = persistence::toJson(f.p);
    EXPECT_NE(text.find("\"22.0\""), std::string::npos);
    const auto back = persistence::fromJson(text);
    EXPECT_EQ(back.model.elements().at(f.beams[2]).steel, f.p.model.elements().at(f.beams[2]).steel);
    EXPECT_EQ(persistence::toJson(Floor{}.p).find("\"22.0\""), std::string::npos);
}
