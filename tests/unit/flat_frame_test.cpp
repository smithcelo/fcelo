// Laje lisa contra o vento: a rigidez da placa entre os pilares, os esforços do prédio com ela e o que
// volta para a armadura e a punção.
#include "core/combinations/Combinations.h"
#include "core/slabs/FlatFrame.h"
#include "core/slabs/SlabDesign.h"
#include "core/solver/Solver.h"
#include "helpers/Building.h"
#include "helpers/Flat.h"

#include <gtest/gtest.h>

#include <cmath>
#include <numeric>

using namespace viga;
using tests::FlatBuilding;

namespace {
double entry(const slabs::FlatFrame& f, std::size_t r, std::size_t c) { return f.stiffness[r * 3 * f.nodes.size() + c]; }
std::size_t indexOf(const slabs::FlatFrame& f, int node) {
    return static_cast<std::size_t>(std::find(f.nodes.begin(), f.nodes.end(), node) - f.nodes.begin());
}
solver::Options options(bool frames) {
    solver::Options o;
    o.selfWeight = true, o.diaphragm = true, o.combinations.enabled = true, o.slabFrames = frames;
    return o;
}
std::vector<slabs::Swing> swingsOf(const solver::Combined& all) {
    std::vector<slabs::Swing> out;
    for (int i : all.ultimate())
        for (const auto& s : all.analyses[static_cast<std::size_t>(i)].spatial->swings)
            out.push_back({all.list[static_cast<std::size_t>(i)].name(), s.z, all.list[static_cast<std::size_t>(i)].factors[0], all.list[static_cast<std::size_t>(i)].factors[1], 1, s.moved});
    return out;
}
}

// Largura efetiva de um painel interno, com todos os pilares girando igual: M = 12·E·I·Af/L1·θ/(1 − c1/L1)³.
// Valores de uma conta à parte, com outro elemento de placa (o conforme de Bogner-Fox-Schmit, de 16 graus)
// num quarto de painel, ν = 0,15. A fórmula de Hwang e Moehle (ACI, 2000), 2c1 + L1/3, dá 0,413 e 0,493 com
// c1 = 0,04 e 0,08 L1; a tabela de Cotran e Hall (Illinois, 1980), 15 a 20% mais.
TEST(FlatFrame, StiffnessMatchesAnIndependentPlate) {
    struct Case { double lx, ly, c, wide, af; };
    for (const auto& [lx, ly, c, wide, af] : {Case{6, 6, 0.04, 0.06, 0.4201}, Case{6, 6, 0.08, 0.06, 0.4667}, Case{6, 6, 0.12, 0.06, 0.4948}, Case{6, 6, 0.24, 0.06, 0.5220}, Case{6, 6, 0.08, 0.08, 0.493}}) {
        FlatBuilding b(6, 6, lx, ly, 0.20, c * lx, wide * ly, 1, 2e3, 0, 0.15);
        const auto frames = slabs::flatFrames(b.m);
        ASSERT_EQ(frames.size(), 1u);
        const auto& f = frames.front();
        ASSERT_EQ(f.nodes.size(), 49u);
        const std::size_t middle = indexOf(f, b.node(3, 3, 1));
        double moment = 0;
        for (std::size_t p = 0; p < f.nodes.size(); ++p) moment += entry(f, 3 * middle + 1, 3 * p + 1);
        const double expected = slabs::kSlabCracked * 12 * 27e9 * ly * std::pow(0.20, 3) / 12 * af / lx / std::pow(1 - c, 3);
        EXPECT_NEAR(moment, expected, (wide > 0.07 ? 0.06 : 0.015) * expected) << lx << " × " << ly << ", c/L = " << c;
        std::cout << "[largura efetiva] " << lx << "x" << ly << " c1/L1 " << c << ": esperado " << af << ", obtido " << af * moment / expected << "\n";
    }
}

TEST(FlatFrame, RigidMotionCostsNothing) {
    FlatBuilding b(3, 2, 6, 5, 0.18, 0.4, 0.3, 1, 2e3, 0.8);
    const auto f = slabs::flatFrames(b.m).front();
    const std::size_t n = 3 * f.nodes.size();
    double largest = 0;
    for (double k : f.stiffness) largest = std::max(largest, std::abs(k));
    for (int mode = 0; mode < 3; ++mode) {
        std::vector<double> d(n, 0);
        for (std::size_t p = 0; p < f.nodes.size(); ++p) {
            const auto at = b.m.point3d(f.nodes[p]);
            d[3 * p] = mode == 0 ? 1 : mode == 1 ? at.x : at.y;
            if (mode) d[3 * p + static_cast<std::size_t>(mode)] = 1;
        }
        for (std::size_t r = 0; r < n; ++r) {
            double force = 0;
            for (std::size_t c = 0; c < n; ++c) force += entry(f, r, c) * d[c];
            EXPECT_LT(std::abs(force), 1e-6 * largest * 20) << mode << ", " << r;
        }
    }
    for (std::size_t r = 0; r < n; ++r)
        for (std::size_t c = 0; c < r; ++c) ASSERT_DOUBLE_EQ(entry(f, r, c), entry(f, c, r));
    // Com vigas em volta, só contam os pilares de dentro.
    int section = 0;
    ASSERT_FALSE(b.m.putSection({0, "V", 0, 0, "cm2", "cm4", "rectangle", {0.2, 0.5}, "cm"}, &section));
    for (int i = 0; i < 3; ++i) {
        int bar = 0;
        ASSERT_FALSE(b.m.addElement(b.node(i, 0, 1), b.node(i + 1, 0, 1), &bar));
        ASSERT_FALSE(b.m.assign({bar}, 1, section));
    }
    EXPECT_EQ(slabs::flatFrames(b.m).front().nodes.size(), 8u) << "a viga passa sobre quatro pilares";
}

TEST(FlatFrame, GravityStaysAndWindIsShared) {
    FlatBuilding b(3, 3, 6, 6, 0.20, 0.4, 0.4, 4);
    b.wind(12e3);
    const auto off = solver::analyzeCombinations(b.m, options(false)), on = solver::analyzeCombinations(b.m, options(true));
    ASSERT_TRUE(off.solved() && on.solved());
    ASSERT_EQ(off.list.size(), on.list.size());
    for (std::size_t i = 0; i < on.list.size(); ++i) {
        const auto &a = *off.analyses[i].spatial, &c = *on.analyses[i].spatial;
        const bool windy = on.list[i].factors[2] != 0;
        EXPECT_EQ(c.swings.empty(), !windy);
        // Equilíbrio na base: a mesma força, e o tombamento que o binário das normais ajuda a segurar.
        double shear = 0, turning = 0;
        for (const auto& q : c.reactions) shear += q.value[0], turning += q.value[4] * -1 + q.value[2] * -b.m.point3d(q.node).x;
        double before = 0;
        for (const auto& q : a.reactions) before += q.value[4] * -1 + q.value[2] * -b.m.point3d(q.node).x;
        EXPECT_NEAR(shear, -on.list[i].factors[2] * 12e3 * 4 * 4, 1);
        EXPECT_NEAR(turning, before, 1e-6 * std::abs(before) + 1);
        for (std::size_t k = 0; k < c.members.size(); ++k)
            for (std::size_t e = 0; e < solver::kEfforts; ++e) {
                if (windy) continue;
                EXPECT_NEAR(c.members[k].effort[e].max, a.members[k].effort[e].max, 1) << "carga vertical não muda";
                EXPECT_NEAR(c.members[k].effort[e].min, a.members[k].effort[e].min, 1);
            }
        if (windy) EXPECT_LT(std::abs(c.storeys.back().ux), 0.45 * std::abs(a.storeys.back().ux)) << on.list[i].formula();
    }
    ASSERT_TRUE(on.characteristic.spatial);
    ASSERT_EQ(on.drift.size(), off.drift.size());
    EXPECT_LT(on.drift.front().ratio(), 0.5 * off.drift.front().ratio());
    // Em segunda ordem a laje também segura: o acréscimo é menor com ela.
    auto o = options(true);
    o.type = solver::AnalysisType::PDelta;
    const auto second = solver::analyzeCombinations(b.m, o);
    o.slabFrames = false;
    const auto alone = solver::analyzeCombinations(b.m, o);
    ASSERT_TRUE(second.solved() && alone.solved());
    for (std::size_t i = 0; i < on.list.size(); ++i) {
        if (on.list[i].factors[2] == 0 || on.list[i].state != solver::LimitState::Ultimate) continue;
        const auto top = [&](const solver::Combined& all) { return all.analyses[i].spatial->storeys.back().ux; };
        EXPECT_GE(top(second) / top(on), 1.0);
        EXPECT_LT(top(second) / top(on), top(alone) / top(off));
    }
}

TEST(FlatFrame, DriftMatchesAFrameOfEquivalentBeams) {
    // O mesmo prédio com vigas de largura efetiva no lugar da laje (meia faixa nas bordas).
    FlatBuilding b(4, 4, 6, 6, 0.20, 0.48, 0.36, 3);
    b.wind(10e3);
    auto o = options(true);
    o.selfWeight = false, o.combinations.enabled = false;
    const auto plate = solver::analyze(b.m, o).spatial;
    ASSERT_TRUE(plate);
    model::StructuralModel m = b.m;
    for (const auto& [id, s] : b.m.slabs()) m.removeSlab(id);
    const double af = 0.4775, rigid = std::pow(1 - 0.08, -3), whole = slabs::kSlabCracked * af * rigid * 6 * std::pow(0.2, 3) / 12;
    for (int k = 1; k <= 3; ++k)
        for (int j = 0; j <= 4; ++j)
            for (int i = 0; i < 4; ++i) {
                int bar = 0, section = 0;
                const bool edge = j == 0 || j == 4;
                const std::string name = edge ? "borda" : "meio";
                for (const auto& [id, s] : m.sections())
                    if (s.name == name) section = id;
                // Altura que dá a inércia com 10 cm de largura.
                if (!section) ASSERT_FALSE(m.putSection({0, name, 0, 0, "cm2", "cm4", "rectangle", {0.10, std::cbrt(12 * whole * (edge ? 0.5 : 1) / 0.10)}, "cm"}, &section));
                ASSERT_FALSE(m.addElement(b.node(i, j, k), b.node(i + 1, j, k), &bar));
                ASSERT_FALSE(m.assign({bar}, 1, section));
            }
    o.slabFrames = false;
    const auto beams = solver::analyze(m, o).spatial;
    ASSERT_TRUE(beams);
    EXPECT_NEAR(plate->storeys.back().ux, beams->storeys.back().ux, 0.10 * beams->storeys.back().ux);
    std::cout << "[topo] placa " << 1000 * plate->storeys.back().ux << " mm, vigas equivalentes " << 1000 * beams->storeys.back().ux << " mm\n";
}

TEST(FlatFrame, SwayMomentsBalanceTheColumns) {
    // Os pilares de uma fila giram igual: a soma de Mx numa linha rente às faces segura metade do momento.
    FlatBuilding b(4, 4, 6, 6, 0.20, 0.5, 0.5);
    const auto frame = slabs::flatFrames(b.m).front();
    slabs::Swing one{"giro", 3, 1, 1, 1, std::vector<double>(3 * frame.nodes.size(), 0)};
    for (std::size_t p = 0; p < frame.nodes.size(); ++p) one.moved[3 * p + 1] = 1e-3;
    const auto field = slabs::swingField(b.m, 3, {&one});
    ASSERT_EQ(field.given.size(), 1u);
    double sum = 0, turn = 0, all = 0;
    for (std::size_t p = 0; p < field.nodes.size(); ++p) {
        const auto at = b.m.point3d(field.nodes[p]);
        const auto& g = field.given[0][p];
        sum += g[0], all += std::abs(g[0]);
        turn += g[1] + g[0] * at.x;
        double expected = 0;
        for (std::size_t q = 0; q < frame.nodes.size(); ++q) expected -= entry(frame, 3 * p + 1, 3 * q + 1) * 1e-3;
        EXPECT_NEAR(g[1], expected, 1e-6 * std::abs(expected)) << "a mesma força que o prédio recebe";
    }
    EXPECT_NEAR(sum, 0, 1e-6 * all);
    EXPECT_NEAR(turn, 0, 1e-6 * all * 24);
    // Fila do meio, x = 12: de um lado e do outro, meio momento menos a cortante no meio pilar.
    double moment = 0;
    for (std::size_t p = 0; p < field.nodes.size(); ++p)
        if (std::abs(b.m.point3d(field.nodes[p]).x - 12) < 1e-6) moment += std::abs(field.given[0][p][1]);
    double line = 0;
    for (int k = 0; k < 480; ++k) line += field.at(12.25, (k + 0.5) * 0.05)[0] * 0.05;
    const double shear = 2 * moment / 2 / 6;  // cada vão: (M/2 + M/2)/L
    EXPECT_GE(line, 0.97 * (moment / 2 - shear * 0.25)) << "nunca menos do que o equilíbrio pede";
    EXPECT_LE(line, 1.40 * (moment / 2 - shear * 0.25)) << "o que passa é o momento de torção, somado para as barras";
    // Paredes na largura toda: flexão cilíndrica, sem torção, e a conta fecha com a da viga.
    FlatBuilding wall(2, 1, 6, 4, 0.20, 0.4, 3.98, 1, 2e3, 0, 1e-6);
    slabs::Swing same{"giro", 3, 1, 1, 1, std::vector<double>(3 * 6, 0)};
    const auto pair = slabs::flatFrames(wall.m).front();
    ASSERT_EQ(pair.nodes.size(), 6u);
    for (std::size_t p = 0; p < 6; ++p) same.moved[3 * p + 1] = 1e-3;
    const double ei = slabs::kSlabCracked * 27e9 * std::pow(0.2, 3) / 12, free = 5.6;
    // Pontas que giram θ e sobem θ·c/2: M na face = 6EIθ/ℓ + 12EI·(θ·c/2)/ℓ².
    EXPECT_NEAR(slabs::swingField(wall.m, 3, {&same}).at(0.2, 1.0)[0], 6 * ei * 1e-3 / free * (1 + 0.4 / free), 0.02 * 6 * ei * 1e-3 / free);
}

TEST(FlatFrame, SlabIsReinforcedForTheWind) {
    FlatBuilding b(3, 3, 6, 6, 0.20, 0.4, 0.4, 4);
    b.wind(25e3);
    const auto all = solver::analyzeCombinations(b.m, options(true));
    ASSERT_TRUE(all.solved());
    const auto swings = swingsOf(all);
    ASSERT_FALSE(swings.empty());
    const auto still = slabs::designSlabs(b.m, true, 1.4, 1.4), blown = slabs::designSlabs(b.m, true, 1.4, 1.4, {}, swings);
    const auto& a = still.front();
    const auto& c = blown.front();
    ASSERT_TRUE(a.errors.empty() && c.errors.empty());
    EXPECT_FALSE(a.swayed);
    EXPECT_TRUE(c.swayed);
    const auto over = [](const slabs::SlabDesign& d, bool alongX) {
        double most = 0;
        for (const auto& s : d.steel)
            if (s.face == slabs::SlabFace::Column && s.alongX == alongX) most = std::max(most, s.md);
        return most;
    };
    EXPECT_GT(over(c, true), 1.10 * over(a, true)) << "vento em X: barras em X";
    EXPECT_LT(over(c, false), over(c, true));
    const auto windy = std::count_if(all.list.begin(), all.list.end(), [](const auto& q) { return q.state == solver::LimitState::Ultimate && q.factors[2] != 0; });
    int louder = 0;
    for (std::size_t p = 0; p < c.columns.size(); ++p) {
        const auto &before = a.columns[p].input.cases, &now = c.columns[p].input.cases;
        ASSERT_EQ(now.size(), before.size() + static_cast<std::size_t>(windy));
        // Sem o momento do vento, a combinação daria menos: o pior caso agora traz mais momento.
        double most = 0, was = 0;
        for (const auto& q : now) most = std::max(most, std::abs(q.moment[0]));
        for (const auto& q : before) was = std::max(was, std::abs(q.moment[0]));
        EXPECT_GE(most, was - 1e-6);
        louder += most > was + 5e3;
        EXPECT_GE(c.columns[p].integrity, a.columns[p].integrity - 1e-9);
    }
    EXPECT_GE(louder, 8) << "todos os que não estão na borda do lado do vento";
    // Cada pilar: o momento que a laje entrega é o salto do momento do pilar no nó.
    const int middle = b.node(1, 1, 2);
    for (std::size_t i = 0; i < all.list.size(); ++i) {
        if (all.list[i].state != solver::LimitState::Ultimate || all.list[i].factors[2] == 0) continue;
        const auto& r = *all.analyses[i].spatial;
        double jump = 0;
        for (const auto bar : b.m.elementsOf(middle))
            for (const auto& piece : r.pieces)
                if (piece.element == bar) {
                    const bool below = b.m.point3d(b.m.elements().at(bar).start).z < 6 - 1e-6;
                    jump += (below ? 1 : -1) * piece.at(solver::Effort::MomentZ, below ? piece.s1 : piece.s0);
                }
        for (const auto& q : c.columns)
            if (q.node == middle)
                for (const auto& load : q.input.cases)
                    if (load.name == all.list[i].name()) EXPECT_NEAR(std::abs(load.moment[0]), std::abs(jump), 0.02 * std::abs(jump) + 200) << load.name;
    }
}
