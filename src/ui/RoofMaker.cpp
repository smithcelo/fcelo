#include "ui/RoofMaker.h"

#include "core/actions/ShedWind.h"
#include "core/steel/Catalog.h"
#include "core/steel/Member.h"
#include "ui/Document.h"
#include "ui/Pending.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <set>

namespace viga::ui {
namespace {
QSet<int> setOf(std::initializer_list<const std::vector<int>*> lists) {
    QSet<int> out;
    for (const auto* list : lists)
        for (int id : *list) out << id;
    return out;
}
std::string sectionOf(const model::StructuralModel& m, const std::vector<int>& bars) {
    std::set<std::string> names;
    for (int id : bars) names.insert(m.sections().at(m.elements().at(id).section).name);
    std::string out;
    for (const auto& name : names) out += (out.empty() ? "" : "; ") + name;
    return out;
}
// Um caminho inteiro com o banzo de uma altura.
struct Attempt {
    std::unique_ptr<Document> document;
    building::TrussRoofBars bars;
    std::string error;
    bool settled = false;   // as barras passam
    int failing = 0;        // barras e ligações que não passam
    int seats = 0;          // delas, os apoios
    double mass = 0;
};
}

RoofOutcome makeRoof(const persistence::Project& base, const RoofRequest& request, const RoofProgress& progress) {
    RoofOutcome out;
    const auto say = [&](const std::string& text) { return !progress || progress(text); };
    const auto stopped = [&] { return out.error = "Parado.", out; };
    if (const auto wrong = building::trussRoofProblems(request.plan); !wrong.empty()) {
        out.error = wrong.front();
        return out;
    }
    // Alturas de banzo a tentar, da usual para o vão em diante.
    struct Chord {
        double height;
        const char* first;
    };
    static constexpr Chord kChords[] = {{0.075, "U dobrado 75 x 40 x 3,00"}, {0.100, "U dobrado 100 x 50 x 3,00"}, {0.127, "U dobrado 127 x 50 x 3,00"}, {0.150, "U dobrado 150 x 50 x 3,00"}, {0.200, "U dobrado 200 x 75 x 3,00"}, {0.250, "U dobrado 250 x 100 x 3,75"}};
    std::size_t start = 0;
    while (start + 1 < std::size(kChords) && request.plan.span / kChords[start].height > 140) ++start;

    // O que já foi escolhido numa altura é o ponto de partida da seguinte: as terças quase não mudam.
    auto plan = request.plan;
    const auto attempt = [&](const std::string& chord) {
        Attempt a;
        auto project = base;
        plan.chord = chord;
        if (a.error = building::buildTrussRoof(project.model, plan, &a.bars); !a.error.empty()) return a;
        project.analysis.selfWeight = true, project.analysis.combinations.enabled = true;
        if (base.model.elements().empty()) project.analysis.combinations.gammaQ = 1.5;  // NBR 8800
        if (request.wind) {
            auto settings = request.windSettings;
            settings.shed.on = true;
            settings.shed.gates.clear();
            if (const auto jambs = plan.gateNodes(); plan.under == building::TrussRoofPlan::Under::Concrete)
                for (int end : {0, 1})
                    if (plan.gated(end)) settings.shed.gates.push_back({2 + end, plan.x + jambs[0] * plan.panel(), plan.x + jambs[1] * plan.panel(), plan.gateHeight});
            settings.shed.below = plan.under == building::TrussRoofPlan::Under::Supports ? plan.level : 0;
            const auto wind = actions::computeShedWind(project.model, settings);
            if (!wind.errors.empty()) {
                a.error = "Vento: " + wind.errors.front();
                return a;
            }
            actions::applyShedWind(project.model, wind);
            project.wind = settings;
        }
        a.document = std::make_unique<Document>();
        a.document->confirm = [](const QString&) { return true; };
        a.document->adopt(project);
        return a;
    };
    const auto solve = [&](Attempt& a) {
        auto& d = *a.document;
        // Cantoneira estreita não tem borda para o parafuso de 1/2": a menor usada é a de 44,5 mm.
        const auto widen = [&] {
            auto m = d.model();
            QSet<int> narrow;
            for (const auto* list : {&a.bars.knees, &a.bars.ties})
                for (int id : *list)
                    if (const auto& s = m.sections().at(m.elements().at(id).section); s.shape == "l" && s.dimensions[0] < 0.0445 - 1e-6) narrow << id;
            if (narrow.isEmpty()) return;
            for (const auto& s : metal::catalog())
                if (s.name == "L 44,5 x 4,8") {
                    int own = 0;
                    for (const auto& [id, known] : m.sections())
                        if (known.name == s.name) own = id;
                    if (!own && m.putSection(s, &own)) return;
                    for (int id : narrow) m.assign({id}, std::nullopt, own);
                }
            d.restore(m);
        };
        const auto resize = [&](const QSet<int>& bars) {
            const auto sized = d.sizeSteel(bars, Document::Grouping::Alike, [&](int) { return say("Escolhendo os perfis"); });
            if (!sized.error.empty()) return a.error = sized.error, false;
            d.restore(sized.to);
            return sized.settled;
        };
        if (!say("Calculando a estrutura")) return a.error = "Parado.", void();
        if (request.size) {
            // Banzos primeiro: a chapa deles diz a altura que sobra para as diagonais.
            a.settled = resize(setOf({&a.bars.top, &a.bars.bottom}));
            if (!a.error.empty()) return;
            // Montantes e diagonais voltam à altura de dentro do banzo escolhido.
            a.settled = resize(setOf({&a.bars.braces, &a.bars.posts, &a.bars.struts, &a.bars.purlins, &a.bars.girts, &a.bars.hangers, &a.bars.knees, &a.bars.ties})) && a.settled;
            if (!a.error.empty()) return;
            // Diagonais que mudaram muito mudam a força nos banzos: mais uma volta, se algum não passou.
            if (!a.settled) {
                const bool chords = resize(setOf({&a.bars.top, &a.bars.bottom}));
                if (!a.error.empty()) return;
                a.settled = resize(setOf({&a.bars.braces, &a.bars.posts, &a.bars.struts, &a.bars.purlins, &a.bars.girts, &a.bars.hangers, &a.bars.knees, &a.bars.ties})) && chords;
                if (!a.error.empty()) return;
            }
            widen();
        }
        if (!d.analyze()) return a.error = "A estrutura montada não pôde ser calculada. Veja as Mensagens.", void();
        if (request.joints) {
            if (!say("Criando as ligações")) return a.error = "Parado.", void();
            const auto make = [&] { d.createJoints({}, [&](int, int) { return say("Criando as ligações"); }); };
            make();
            // O nó pode pedir mais chapa no banzo do que a barra pede: engrossa o banzo, na mesma altura, até passar.
            const auto chords = setOf({&a.bars.top, &a.bars.bottom});
            for (int round = 0; request.size && round < 4; ++round) {
                const auto& designs = d.jointDesigns();
                if (std::none_of(designs.begin(), designs.end(), [](const auto& j) { return j.kind == model::JointKind::Truss && !j.ok(); })) break;
                const std::vector<int> all(chords.begin(), chords.end());
                const double now = metal::massPerMetre(d.model().sections().at(d.model().elements().at(all.front()).section));
                const model::Section* next = nullptr;
                const auto list = joints::trussSections(d.model(), all);
                for (const auto& s : list)
                    if (const double mass = metal::massPerMetre(s); mass > now + 1e-6 && (!next || mass < metal::massPerMetre(*next))) next = &s;
                if (!next) break;
                auto m = d.model();
                std::vector<int> old;
                for (const auto& [id, j] : m.joints())
                    if (!base.model.joints().count(id)) old.push_back(id);
                for (int id : old) m.removeJoint(id);
                int own = 0;
                for (const auto& [id, s] : m.sections())
                    if (s.name == next->name) own = id;
                if (!own && m.putSection(*next, &own)) break;
                for (int id : all) m.assign({id}, std::nullopt, own);
                d.restore(m);
                if (!d.analyze()) break;
                a.settled = resize(setOf({&a.bars.braces, &a.bars.posts, &a.bars.struts}));
                if (!a.error.empty()) return;
                if (!d.analyze()) break;
                make();
            }
        }
    };
    const auto count = [&](Attempt& a) {
        a.failing = 0, a.seats = 0, a.mass = 0;
        for (const auto& s : a.document->steelDesigns()) a.failing += !s.ok(), a.mass += s.mass;
        for (const auto& j : a.document->jointDesigns()) a.failing += !j.ok(), a.seats += !j.ok() && j.kind == model::JointKind::Seat, a.mass += j.mass;
        a.failing += a.document->overload().has_value();
    };

    std::optional<Attempt> best;
    if (!request.size) {
        best = attempt(request.plan.chord);
        if (!best->error.empty()) return out.error = best->error, out;
        solve(*best);
        if (!best->error.empty()) return out.error = best->error, out;
        count(*best);
    } else
        for (std::size_t i = start; i < std::size(kChords); ++i) {
            // A chapa do apoio precisa caber no pilar.
            if (best && best->failing == 0 && request.plan.under == building::TrussRoofPlan::Under::Concrete && kChords[i].height + 0.02 > request.plan.columnB) break;
            if (!say("Tentando banzo de " + std::to_string(static_cast<int>(kChords[i].height * 1000 + 0.5)) + " mm")) return stopped();
            auto a = attempt(kChords[i].first);
            if (!a.error.empty()) return out.error = a.error, out;
            solve(a);
            if (a.error == "Parado.") return stopped();
            if (!a.error.empty()) return out.error = a.error, out;
            count(a);
            const auto& chosen = a.document->model();
            std::vector<int> common;  // as terças que não são da linha dos pilares
            for (int id : a.bars.purlins)
                if (!std::count(a.bars.edging.begin(), a.bars.edging.end(), id)) common.push_back(id);
            for (const auto& [name, list] : {std::pair{&plan.purlin, &common}, std::pair{&plan.edge, &a.bars.edging}, std::pair{&plan.knee, &a.bars.knees}, std::pair{&plan.tie, &a.bars.ties}, std::pair{&plan.girt, &a.bars.girts}})
                if (!list->empty()) *name = chosen.sections().at(chosen.elements().at(list->front()).section).name;
            const bool better = !best || a.failing < best->failing || (a.failing == best->failing && a.mass < best->mass);
            const bool done = best && best->failing == 0 && !better;
            if (better) best = std::move(a);
            if (best->failing > 0 && best->failing == best->seats) break;  // só o apoio não cabe: banzo maior não ajuda
            if (done) break;  // já passava, e este só pesa mais
        }

    auto& d = *best->document;
    // Num projeto que era vazio, os pilares novos já saem armados. Num que já tinha peças, nada mais é detalhado.
    if (!best->bars.columns.empty() && base.model.elements().empty()) {
        if (!say("Armando os pilares")) return stopped();
        d.detailAll();
    }
    auto standing = best->bars.columns;  // os do beiral e os de oitão
    standing.insert(standing.end(), best->bars.gables.begin(), best->bars.gables.end());
    int wanted = 0;
    if (request.footings && !standing.empty()) {
        if (!say("Dimensionando as sapatas")) return stopped();
        QSet<int> feet;
        const auto& now = d.model();
        for (int id : standing)
            for (int node : {now.elements().at(id).start, now.elements().at(id).end})
                if (now.supports().count(node)) feet << node;
        model::Footing data;
        data.material = now.elements().at(best->bars.columns.front()).material, data.soil = request.soil, data.depth = request.depth;
        wanted = static_cast<int>(feet.size());
        QObject::connect(&d, &Document::message, &d, [&](const QString& text) {
            if (text.startsWith("Fundação não criada") && out.notes.empty()) out.notes.push_back(text.toStdString());
        });
        out.footings = d.createFootings(data, feet);
        double a = 0, b = 0, h = 0;
        for (const auto& [id, f] : d.model().footings())
            if (feet.contains(f.node)) a = std::max(a, f.a), b = std::max(b, f.b), h = std::max(h, f.h);
        const auto metres = [](double v) { return QString::number(v, 'f', 2).replace('.', ',').toStdString(); };
        if (out.footings) out.footingSize = "até " + metres(a) + " x " + metres(b) + " m, com " + metres(h) + " m de altura";
    }
    out.project = d.project(), out.bars = best->bars;
    for (const auto& s : d.steelDesigns()) out.steelMass += s.mass, ++out.steelBars, out.failing += !s.ok(), out.worst = std::max(out.worst, s.ratio);
    for (const auto& j : d.jointDesigns()) out.jointMass += j.mass, ++out.joints, out.failing += !j.ok(), out.worst = std::max(out.worst, j.ratio);
    out.failing += d.overload().has_value();
    const auto& m = out.project.model;
    const auto& b = out.bars;
    auto chords = b.top;
    chords.insert(chords.end(), b.bottom.begin(), b.bottom.end());
    auto webs = b.braces;
    webs.insert(webs.end(), b.posts.begin(), b.posts.end());
    webs.insert(webs.end(), b.struts.begin(), b.struts.end());
    using Named = std::pair<const char*, const std::vector<int>*>;
    for (const auto& [name, list] : {Named{"Banzos", &chords}, Named{b.struts.empty() ? "Diagonais e montantes" : "Diagonais, montantes e escoras do beiral", &webs}, Named{"Terças", &b.purlins}, Named{"Longarinas", &b.girts}, Named{"Mãos-francesas", &b.knees}, Named{"Contraventos", &b.ties}, Named{"Correntes das longarinas", &b.hangers}, Named{"Pilares", &b.columns}, Named{"Pilares de oitão", &b.gables}})
        if (!list->empty()) out.sections.push_back({name, sectionOf(m, *list)});
    if (best->seats && !b.columns.empty()) {
        const auto& chord = m.sections().at(m.elements().at(b.bottom.front()).section);
        const int wide = static_cast<int>(std::ceil((chord.dimensions[0] + 0.15) * 20 - 1e-6) * 5);
        out.notes.push_back("Os chumbadores do apoio não cabem em pilar de " + std::to_string(static_cast<int>(std::lround(request.plan.columnB * 100))) + " cm de largura: use pelo menos " + std::to_string(wide) + " cm" +
                            (request.plan.web == building::TrussRoofPlan::Web::Howe ? ", ou diagonais que descem para o meio, que deixam livre o canto do apoio." : "."));
    }
    int others = 0;
    for (const auto& item : pendingItems(d)) others += item.level == Pending::Level::Fails;
    out.failing = std::max(out.failing, others);
    if (wanted && out.footings == wanted) out.notes.push_back("Sapatas para solo de " + std::to_string(static_cast<int>(std::lround(request.soil / 1000))) + " kPa, o valor que você informou: confirme com a sondagem.");
    else if (wanted) out.notes.push_back("Faltaram " + std::to_string(wanted - out.footings) + " sapata(s): resolva em Dimensionar > Fundações, com solo melhor, base mais funda ou estacas.");
    else if (!b.columns.empty()) out.notes.push_back("Faltam as fundações dos pilares: Dimensionar > Fundações.");
    if (!b.columns.empty() && b.gables.empty()) out.notes.push_back("Sem pilares de oitão, a parede da ponta abaixo da tesoura foi toda para os pilares dos cantos.");
    if (!b.gables.empty()) out.notes.push_back("A tesoura da ponta apoia nos pilares de oitão, e o cálculo já conta com isso. " + (request.plan.gates == building::TrussRoofPlan::Gates::None ? std::string("Se houver portão no lugar de um deles, escolha-o na janela.") : std::string("Os do portão ficam sob os nós da tesoura.")));
    if (!b.girts.empty()) out.notes.push_back("Fechamento: a telha trabalha de longarina a longarina e embaixo se prende ao piso ou a uma mureta. Confira o vão dela no catálogo do fabricante.");
    if (request.wind && request.plan.gates != building::TrussRoofPlan::Gates::None && request.plan.under == building::TrussRoofPlan::Under::Concrete && request.windSettings.shed.openings != actions::ShedSettings::Openings::Dominant)
        out.notes.push_back("O portão pode ficar aberto num vendaval? Então escolha \"Portão grande\" em Aberturas: a pressão por dentro sobe muito.");
    if (out.failing && request.plan.eave > 0 && request.plan.web == building::TrussRoofPlan::Web::Howe) out.notes.push_back("Com beiral, três barras chegam ao nó do apoio quando as diagonais sobem para o meio. Tente as que descem para o meio (Pratt).");
    if (const double high = request.plan.end + request.plan.slope * request.plan.span; out.failing && b.girts.empty() && request.plan.shape == building::TrussRoofPlan::Shape::Single && high > 1.8)
        out.notes.push_back("No lado alto a tesoura tem " + QString::number(high, 'f', 2).replace('.', ',').toStdString() + " m, e o montante da ponta leva sozinho o vento da parede nessa altura. Com o fechamento em longarinas ele fica livre desse vento; ou diminua a inclinação, a altura no apoio ou a distância entre tesouras.");
    if (out.failing) out.notes.push_back("Ainda há " + std::to_string(out.failing) + " item(ns) que não passam: veja \"O que falta\". Tesoura mais alta ou tesouras mais próximas costumam resolver.");
    return out;
}
}
