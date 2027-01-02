// A montagem rápida: as ligações em vários núcleos, sem textos nas tentativas e com o último cálculo guardado, tem que dar o mesmo de antes.
#include "core/joints/JointDesign.h"
#include "ui/Document.h"

#include <QApplication>
#include <gtest/gtest.h>

#include <atomic>
#include <future>
#include <set>
#include <string>
#include <vector>

using namespace viga::ui;
namespace model = viga::model;
namespace joints = viga::joints;

namespace {
void openShed(Document& doc, const char* name) {
    doc.confirm = [](const QString&) { return true; };
    ASSERT_TRUE(doc.open(QString(VIGA_TESTS_DIR "/integration/%1.viga").arg(name)));
    ASSERT_TRUE(doc.analyze());
}
// As palavras próprias da escora só entram no texto da conta completa.
std::string plain(std::string name) {
    for (const auto& [from, to] : {std::pair<std::string, std::string>{"terça", "escora"}, {"Terça", "Escora"}})
        for (auto at = name.find(from); at != std::string::npos; at = name.find(from)) name.replace(at, from.size(), to);
    return name;
}
joints::Ends endsOf(const model::StructuralModel& m, const viga::solver::Options& options) {
    const auto all = viga::solver::analyzeCombinations(m, options);
    std::vector<viga::concrete::LoadCase<viga::solver::Results3d>> cases;
    for (std::size_t i = 0; i < all.analyses.size(); ++i)
        if (all.analyses[i].spatial) cases.push_back({&*all.analyses[i].spatial, 1, std::to_string(i)});
    return joints::Ends(m, cases);
}
}

// A conta sem textos é a mesma conta: mesmas verificações, folga, massa e número de problemas, em todo tipo de ligação dos galpões.
TEST(Speed, TrialWithoutTextsIsTheSameDesign) {
    std::set<model::JointKind> kinds;
    for (const char* name : {"exemplo_galpao_aco", "exemplo_galpao_fechado", "exemplo_galpao_beiral"}) {
        Document doc;
        openShed(doc, name);
        const auto& m = doc.model();
        const auto ends = endsOf(m, doc.project().analysis);
        for (const auto& [id, j] : m.joints()) {
            kinds.insert(j.kind);
            // Como está e com uma chapa fraca demais, para haver o que reprovar.
            for (const bool thin : {false, true}) {
                auto k = j;
                if (thin) k.plate = 0.002, k.webPlate = 0.002, k.edge = 0.005;
                const auto full = joints::designJoint(m, k, ends), quick = joints::designJoint(m, k, ends, true);
                ASSERT_EQ(full.checks.size(), quick.checks.size()) << full.name;
                for (std::size_t i = 0; i < full.checks.size(); ++i) {
                    EXPECT_EQ(plain(full.checks[i].name), plain(quick.checks[i].name));
                    EXPECT_EQ(full.checks[i].demand, quick.checks[i].demand);
                    EXPECT_EQ(full.checks[i].capacity, quick.checks[i].capacity);
                    EXPECT_EQ(full.checks[i].where, quick.checks[i].where);
                    EXPECT_EQ(full.checks[i].ratio, quick.checks[i].ratio);
                }
                EXPECT_EQ(full.ratio, quick.ratio) << full.name;
                EXPECT_EQ(full.mass, quick.mass) << full.name;
                EXPECT_EQ(full.bolts, quick.bolts) << full.name;
                EXPECT_EQ(full.ok(), quick.ok()) << full.name;
                EXPECT_EQ(full.failures.empty(), quick.failures.empty()) << full.name;
                // A conta completa continua com os textos depois de uma rápida.
                EXPECT_EQ(joints::designJoint(m, k, ends).failures, full.failures) << full.name;
            }
        }
    }
    EXPECT_GE(kinds.size(), 6u);
}

// Várias ao mesmo tempo escolhem o que cada uma escolheria sozinha.
TEST(Speed, SuggestingTogetherIsTheSameAsOneByOne) {
    Document doc;
    openShed(doc, "exemplo_galpao_aco");
    const auto& m = doc.model();
    const auto ends = endsOf(m, doc.project().analysis);
    std::vector<model::Joint> alone, together;
    for (const auto& [id, j] : m.joints())
        if (alone.size() < 60) alone.push_back(j);
    together = alone;
    std::vector<char> fits(alone.size()), fitted(alone.size());
    for (std::size_t i = 0; i < alone.size(); ++i) fits[i] = joints::suggestJoint(m, alone[i], ends);
    std::atomic<std::size_t> next{0};
    std::vector<std::future<void>> running;
    for (int w = 0; w < 6; ++w)
        running.push_back(std::async(std::launch::async, [&] {
            for (std::size_t i = next++; i < together.size(); i = next++) fitted[i] = joints::suggestJoint(m, together[i], ends);
        }));
    for (auto& r : running) r.get();
    EXPECT_EQ(fits, fitted);
    for (std::size_t i = 0; i < alone.size(); ++i) EXPECT_TRUE(alone[i] == together[i]) << i;
}

// "Parar" no meio das ligações para logo e não muda nada.
TEST(Speed, StoppingLeavesTheModelAlone) {
    Document doc;
    openShed(doc, "exemplo_galpao_aco");
    QSet<int> all;
    for (const auto& [id, j] : doc.model().joints()) all.insert(id);
    ASSERT_TRUE(doc.removeJoints(all));
    ASSERT_TRUE(doc.analyze());
    const auto before = doc.model();
    QSet<int> bars;
    for (const auto& [id, e] : before.elements()) bars.insert(id);
    int asked = 0, last = -1;
    EXPECT_EQ(doc.createJoints(bars, [&](int done, int total) {
        EXPECT_LE(done, total);
        EXPECT_GE(done, last);
        last = done;
        return ++asked < 3;
    }), 0);
    EXPECT_EQ(asked, 3);
    EXPECT_TRUE(doc.model() == before);
    // E sem parar, cria todas de novo.
    EXPECT_GT(doc.createJoints(bars), 0);
    EXPECT_FALSE(doc.model().joints().empty());
}

// Com a memória ligada, o resultado é o do modelo de agora, nunca o de um parecido.
TEST(Speed, RememberedAnalysisIsNeverStale) {
    Document fresh, keeps;
    openShed(fresh, "exemplo_galpao");
    keeps.rememberAnalyses(true);
    openShed(keeps, "exemplo_galpao");
    const auto same = [&](const char* when) {
        ASSERT_TRUE(fresh.combined() && keeps.combined()) << when;
        const auto &a = *fresh.combined(), &b = *keeps.combined();
        ASSERT_EQ(a.analyses.size(), b.analyses.size()) << when;
        for (std::size_t i = 0; i < a.analyses.size(); ++i) {
            ASSERT_EQ(a.analyses[i].spatial.has_value(), b.analyses[i].spatial.has_value());
            if (!a.analyses[i].spatial) continue;
            const auto &x = a.analyses[i].spatial->pieces, &y = b.analyses[i].spatial->pieces;
            ASSERT_EQ(x.size(), y.size()) << when;
            for (std::size_t k = 0; k < x.size(); ++k) {
                ASSERT_EQ(x[k].element, y[k].element);
                ASSERT_TRUE(x[k].effort == y[k].effort && x[k].displacement == y[k].displacement) << when;
            }
        }
        ASSERT_EQ(fresh.steelDesigns().size(), keeps.steelDesigns().size()) << when;
        for (std::size_t i = 0; i < fresh.steelDesigns().size(); ++i) EXPECT_EQ(fresh.steelDesigns()[i].ratio, keeps.steelDesigns()[i].ratio) << when;
    };
    same("ao abrir");
    // Troca de perfil: esforços e peso mudam.
    const auto& m = fresh.model();
    const int bar = m.elements().begin()->first, was = m.elements().at(bar).section;
    int other = 0;
    for (const auto& [id, e] : m.elements())
        if (e.section != was) other = e.section;
    ASSERT_GT(other, 0);
    for (Document* d : {&fresh, &keeps}) ASSERT_TRUE(d->setSteelSection({bar}, other));
    same("outro perfil");
    for (Document* d : {&fresh, &keeps}) ASSERT_TRUE(d->setSteelSection({bar}, was));
    same("de volta ao primeiro");
    for (Document* d : {&fresh, &keeps}) ASSERT_TRUE(d->analyze());
    same("outra vez, sem mudar nada");
}
