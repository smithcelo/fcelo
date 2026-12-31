// Fabricação das tesouras: posições, comprimentos de corte, emendas e plano de corte dos perfis.
#include "core/building/Carry.h"
#include "core/building/TrussRoof.h"
#include "core/drawing/ShopSheet.h"
#include "core/joints/JointDesign.h"
#include "core/sections/Folded.h"
#include "core/steel/Fabrication.h"
#include "helpers/TrussRoof.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>

using namespace viga;
using building::TrussRoofPlan;
using metal::Shop;

namespace {
model::StructuralModel roofOf(const TrussRoofPlan& p) {
    model::StructuralModel m;
    EXPECT_EQ(building::buildTrussRoof(m, p), "");
    return m;
}
int summed(const std::vector<int>& list) {
    int out = 0;
    for (int v : list) out += v;
    return out;
}
// O plano de corte entrega exatamente as peças pedidas, e nenhuma barra passa do comprimento dela.
void expectCuts(const Shop& s) {
    std::map<std::tuple<std::string, int, int>, int> asked, cut;
    for (const auto& c : s.cuts) {
        for (const auto& l : c.lines) asked[{c.profile, c.stock, l.length}] += l.quantity;
        int bars = 0;
        for (const auto& p : c.plan.patterns) {
            int used = 0;
            for (const auto& q : p.cuts) used += q.quantity * (q.length + metal::kSaw), cut[{c.profile, c.stock, q.length}] += p.times * q.quantity;
            EXPECT_LE(used, c.stock + metal::kSaw) << c.profile;
            EXPECT_EQ(p.left, c.stock + metal::kSaw - used);
            bars += p.times;
        }
        EXPECT_EQ(bars, c.plan.bars);
        EXPECT_GE(c.bought, c.net);
    }
    EXPECT_EQ(asked, cut);
    int pieces = 0, lines = 0;
    for (const auto& t : s.trusses)
        for (const auto& p : t.pieces) pieces += p.total * static_cast<int>(std::max<std::size_t>(1, p.segments.size()));
    for (const auto& p : s.loose) pieces += p.total;
    for (const auto& c : s.cuts)
        for (const auto& l : c.lines) lines += l.quantity;
    EXPECT_EQ(pieces, lines);
}
}

TEST(Fabrication, TwelveMetreTrussByHand) {
    TrussRoofPlan p;  // 12 m, 8 divisões, 0,60 m no apoio e 1,20 m no meio
    const auto m = roofOf(p);
    const auto s = metal::shopOf(m, 6);
    ASSERT_EQ(s.trusses.size(), 1u) << "as quatro são iguais";
    const auto& t = s.trusses.front();
    EXPECT_EQ(t.mark, "TS1");
    EXPECT_EQ(t.count, 4);
    EXPECT_NEAR(t.span, 12, 1e-9);
    EXPECT_NEAR(t.height, 1.2, 1e-9);
    // Banzos de cima: duas águas de 6,030 m, em bissetriz na cumeeira e passando do montante no apoio.
    const auto& top = t.pieces.at(0);
    EXPECT_EQ(top.each, 2);
    EXPECT_NEAR(top.length, 1000 * std::hypot(6, 0.6), 45);
    EXPECT_GT(top.length, 1000 * std::hypot(6, 0.6) + 10);
    EXPECT_EQ(top.ends, "uma ponta a 84,3°");  // 90° menos metade da quebra: atan(0,10) = 5,71°
    const auto& bottom = t.pieces.at(1);
    EXPECT_EQ(bottom.each, 1);
    EXPECT_GT(bottom.length, 12020);
    EXPECT_LT(bottom.length, 12080);
    EXPECT_EQ(bottom.length % 5, 0);
    // Montante do meio, entre os eixos dos banzos.
    const auto post = std::find_if(t.pieces.begin(), t.pieces.end(), [](const auto& q) { return std::abs(q.length - 1200) <= 1; });
    ASSERT_NE(post, t.pieces.end());
    EXPECT_EQ(post->each, 1);
    int members = 0;
    double mass = 0;
    for (const auto& q : t.pieces) {
        members += q.each, mass += q.each * q.mass;
        EXPECT_EQ(q.total, 4 * q.each);
    }
    EXPECT_EQ(members, 3 + 9 + 8);
    EXPECT_NEAR(mass, t.mass, 1e-6);
    // Terças: 9 linhas e 3 vãos de 5 m, com 10 mm entre as pontas, inteiras apesar das mãos-francesas.
    const auto purlin = std::find_if(s.loose.begin(), s.loose.end(), [](const auto& q) { return q.mark == "TE1"; });
    ASSERT_NE(purlin, s.loose.end());
    EXPECT_EQ(purlin->length, 4990);
    EXPECT_EQ(purlin->total, 27);
    expectCuts(s);
}

TEST(Fabrication, SplicesStayAwayFromNodesAndApart) {
    for (const double stock : {6.0, 9.0, 12.0})
        for (const double span : {10.0, 14.0, 21.0, 25.0}) {
            SCOPED_TRACE(std::to_string(stock) + " " + std::to_string(span));
            TrussRoofPlan p;
            p.span = span, p.panels = building::usualPanels(span), p.end = span / 18;
            const auto s = metal::shopOf(roofOf(p), stock);
            ASSERT_EQ(s.trusses.size(), 1u);
            const auto& t = s.trusses.front();
            std::map<int, std::set<bool>> panels;  // divisão -> banzos com emenda nela
            for (const auto& l : t.lines) {
                const auto& piece = t.pieces.at(static_cast<std::size_t>(l.piece));
                if (l.joints.empty()) {
                    EXPECT_LE(piece.length, stock * 1000);
                    continue;
                }
                EXPECT_TRUE(l.chord);
                EXPECT_EQ(summed(piece.segments), piece.length);
                for (int v : piece.segments) {
                    EXPECT_LE(v, stock * 1000);
                    EXPECT_GE(v, 499);
                }
                const double length = std::hypot(l.b.x - l.a.x, l.b.y - l.a.y), step = span / p.panels;
                for (double at : l.joints) {
                    const double x = l.a.x + (l.b.x - l.a.x) * at / length, off = x / step - std::floor(x / step);
                    EXPECT_GT(std::min(off, 1 - off) * step, 0.15);
                    panels[static_cast<int>(x / step)].insert((l.a.y + l.b.y) / 2 > t.height / 2);
                }
            }
            for (const auto& [k, chords] : panels) EXPECT_EQ(chords.size(), 1u) << "os dois banzos com emenda na divisão " << k;
            expectCuts(s);
        }
}

TEST(Fabrication, BracesFitInsideTheChordsInEveryShape) {
    for (const auto shape : {TrussRoofPlan::Shape::Gable, TrussRoofPlan::Shape::Parallel, TrussRoofPlan::Shape::Flat})
        for (const auto web : {TrussRoofPlan::Web::Pratt, TrussRoofPlan::Web::Howe}) {
            TrussRoofPlan p;
            p.shape = shape, p.web = web, p.end = 0.9;
            auto m = roofOf(p);
            for (const auto& j : joints::proposeJoints(m)) (void)m.putJoint(j);
            const auto s = metal::shopOf(m, 12);
            ASSERT_FALSE(s.trusses.empty());
            for (const auto& t : s.trusses) {
                SCOPED_TRACE(t.mark + " forma " + std::to_string(static_cast<int>(shape)) + " alma " + std::to_string(static_cast<int>(web)));
                std::vector<const metal::ShopLine*> chords;
                for (const auto& l : t.lines)
                    if (l.chord) chords.push_back(&l);
                for (const auto& l : t.lines) {
                    if (l.chord) continue;
                    const double length = std::hypot(l.b.x - l.a.x, l.b.y - l.a.y);
                    EXPECT_NEAR(length * 1000, t.pieces.at(static_cast<std::size_t>(l.piece)).length, 1.01);
                    for (const auto& tip : {l.a, l.b}) {
                        // O banzo em que a ponta entra: o mais perto dela.
                        const metal::ShopLine* chord = nullptr;
                        double near = 1e9, depth = 0;
                        for (const auto* c : chords) {
                            const double long_ = std::hypot(c->b.x - c->a.x, c->b.y - c->a.y);
                            const double s0 = ((tip.x - c->a.x) * (c->b.x - c->a.x) + (tip.y - c->a.y) * (c->b.y - c->a.y)) / long_;
                            if (s0 < 0 || s0 > long_) continue;
                            const double off = (tip.x - c->a.x) * c->open.x + (tip.y - c->a.y) * c->open.y;
                            if (std::abs(off) < near) near = std::abs(off), chord = c, depth = off;
                        }
                        ASSERT_TRUE(chord) << "a ponta não tem banzo que a cubra";
                        // Os dois cantos da ponta: além da alma do banzo não passam, e a barra entra nele.
                        for (const double side : {-l.back, l.front}) {
                            const double corner = depth + side * (l.open.x * chord->open.x + l.open.y * chord->open.y);
                            EXPECT_GT(corner, -chord->back + chord->sheet) << "fura a alma do banzo";
                        }
                        EXPECT_LT(depth, chord->front - 0.015) << "não chega a entrar no banzo";
                    }
                }
            }
            expectCuts(s);
        }
}

TEST(Fabrication, SameMarkOnlyWhenEverythingMatches) {
    TrussRoofPlan p;
    p.bays = 2;
    auto m = roofOf(p);
    ASSERT_EQ(metal::shopOf(m, 6).trusses.size(), 1u);
    // A cópia espelhada é a mesma tesoura.
    model::Selection all;
    for (const auto& [id, e] : m.elements()) all.elements.insert(id);
    auto twin = m;
    building::paste(twin, model::copyFragment(m, all), model::Motion::mirror({15, 0, 0}, {1, 0, 0}));
    const auto doubled = metal::shopOf(twin, 6);
    ASSERT_EQ(doubled.trusses.size(), 1u);
    EXPECT_EQ(doubled.trusses.front().count, 6);
    // Uma solda diferente num nó já é outra marca.
    int apex = 0;
    for (const auto& [id, n] : m.nodes())
        if (std::abs(n.x - 6) < 1e-9 && std::abs(n.depth) < 1e-9 && (!apex || n.y > m.nodes().at(apex).y)) apex = id;
    model::Joint j;
    j.kind = model::JointKind::Truss, j.node = apex, j.weld = 0.004;
    ASSERT_FALSE(m.putJoint(j));
    const auto two = metal::shopOf(m, 6);
    ASSERT_EQ(two.trusses.size(), 2u);
    EXPECT_EQ(two.trusses[0].count + two.trusses[1].count, 3);
    expectCuts(two);
    // A que tem barra que não passa não vai para a serralheria.
    const int weak = two.trusses[0].bars.front().front();
    const auto less = metal::shopOf(m, 6, {weak});
    int left = 0;
    for (const auto& t : less.trusses) left += t.count;
    EXPECT_EQ(left, 2);
    EXPECT_TRUE(std::any_of(less.notes.begin(), less.notes.end(), [](const std::string& n) { return n.find("não passa") != std::string::npos; }));
}

TEST(Fabrication, SheetShowsEveryPositionAndLength) {
    const auto s = metal::shopOf(roofOf({}), 6);
    ASSERT_FALSE(s.trusses.empty());
    const auto& t = s.trusses.front();
    const auto drawing = drawing::trussDrawing(t), table = drawing::trussTable(t);
    std::map<std::string, int> tags;
    for (const auto& text : drawing.texts) ++tags[text.text];
    for (const auto& p : t.pieces) EXPECT_GE(tags[p.mark], p.each) << p.mark;
    EXPECT_GE(tags["12000"], 1);
    EXPECT_GE(tags["1500"], 8);
    EXPECT_GE(tags["emenda"], 4);
    std::string all;
    for (const auto& text : table.texts) all += text.text + "\n";
    for (const auto& p : t.pieces) EXPECT_NE(all.find(std::to_string(p.length)), std::string::npos);
    std::string lists;
    for (const auto& d : drawing::shopTables(s))
        for (const auto& text : d.texts) lists += text.text + "\n";
    for (const char* word : {"PEÇAS SOLTAS", "PERFIS A COMPRAR", "PLANO DE CORTE", "TE1", "CV1", "4990", "OBSERVAÇÕES"}) EXPECT_NE(lists.find(word), std::string::npos) << word;
    EXPECT_TRUE(metal::shopOf({}, 6).empty());
}
