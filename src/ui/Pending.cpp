#include "ui/Pending.h"

#include "core/sections/Folded.h"
#include "core/actions/ShedWind.h"
#include "ui/WrapRows.h"

#include "core/concrete/Node.h"
#include "core/materials/Material.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QRegularExpression>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <set>
#include <cmath>

namespace viga::ui {
namespace {
using Level = Pending::Level;
using Target = Pending::Target;

QString text(const std::string& s) { return QString::fromStdString(s); }
QString number(double v, int digits) { return QString::number(v, 'f', digits).replace('.', ','); }

// Quando a mensagem só diz o que houve.
QString usualAdvice(const QString& problem, Target target) {
    const auto has = [&](const char* piece) { return problem.contains(QString::fromUtf8(piece), Qt::CaseInsensitive); };
    if (target == Target::Footings) {
        if (has("Sobrepõe")) return "Troque as duas por uma sapata associada (Sapatas, campo Tipo).";
        if (has("desliza")) return "Crie vigas baldrame ligando as fundações (Analisar > Vigas baldrame).";
        if (has("Viga de ")) return "Aumente a altura ou a largura da viga (Sapatas > Redimensionar).";
        if (has("estaca") || has("biela") || has("tirante")) return "Redimensione o bloco, com mais estacas ou outra distância entre elas.";
        if (has("flexível") || has("ancorar")) return "Aumente a altura da sapata.";
        if (has("tomba") || has("arranc")) return "Aumente a sapata ou o peso sobre ela, e confira as cargas horizontais.";
        return "Aumente os lados da sapata (Sapatas > Redimensionar).";
    }
    if (target == Target::Slabs || target == Target::Stairs) return "Aumente a espessura.";
    if (has("pilar-parede")) return "Deixe cada aba do L em até 5 vezes a espessura, ou lance paredes separadas.";
    if (has("360 cm")) return "Aumente a seção do pilar.";
    if (has("torção")) return "Se a torção for só de compatibilidade, reduza-a (botão no detalhamento); senão, aumente a largura.";
    if (has("cortante") || has("estribo")) return "Use estribos de bitola maior ou aumente a largura.";
    if (has("esbelta")) return "Aumente a seção ou diminua o vão livre.";
    if (has("mesa")) return "Aumente a altura da mesa.";
    return "Aumente a altura da seção, o fck ou a bitola.";
}
}

std::pair<QString, QString> splitAdvice(const QString& failure) {
    static const QRegularExpression verb(
        QString::fromUtf8("(?:[:;,.] |\\)[.:] )(?=(?:aumente|use|trave|mude|troque|exclua|ligue|escolha|informe|defina|apoie|crie)\\b)"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    const auto found = verb.match(failure);
    if (!found.hasMatch()) return {failure, {}};
    QString problem = failure.left(found.capturedStart()), advice = failure.mid(found.capturedEnd());
    if (found.captured().startsWith(')')) problem += ")";
    if (!problem.endsWith('.')) problem += ".";
    if (!advice.isEmpty()) advice[0] = advice[0].toUpper();
    return {problem, advice};
}

std::vector<Pending> pendingItems(const Document& document) {
    const auto& m = document.model();
    std::vector<Pending> out;
    if (m.elements().empty() && m.works().empty()) return out;
    const auto add = [&](Level level, const QString& piece, const QString& problem, const QString& advice,
                         Target target = Target::None, QSet<int> ids = {}) {
        out.push_back({level, piece, problem, advice, target, std::move(ids)});
    };
    const auto failed = [&](const QString& piece, const std::vector<std::string>& errors,
                            const std::vector<std::string>& failures, Target target, const QSet<int>& ids) {
        for (const auto* list : {&errors, &failures})
            for (const auto& message : *list) {
                auto [problem, advice] = splitAdvice(text(message));
                add(Level::Fails, piece, problem, advice.isEmpty() ? usualAdvice(problem, target) : advice, target, ids);
            }
    };
    const auto barNames = [&](const QSet<int>& ids) {
        std::vector<int> sorted(ids.begin(), ids.end());
        std::sort(sorted.begin(), sorted.end());
        const std::size_t many = sorted.size();
        if (many > 6) sorted.resize(6);
        return text(m.elementNames(sorted)) + (many > 6 ? QString(" e mais %1").arg(many - 6) : QString());
    };

    // Não dependem do cálculo da estrutura.
    for (const auto& d : document.workDesigns()) failed(text(d.name), d.errors, d.failures, Target::Works, {d.id});
    if (m.elements().empty()) return out;

    // Antes de calcular.
    QSet<int> undefined;
    for (const auto& [id, e] : m.elements())
        if (!m.materials().count(e.material) || !m.sections().count(e.section)) undefined.insert(id);
    if (!undefined.isEmpty())
        add(Level::Todo, barNames(undefined), "Sem material ou sem seção.", "Selecione e defina no painel Propriedades.",
            Target::Bars, undefined);
    if (m.supports().empty()) add(Level::Todo, "Estrutura", "Sem nenhum apoio.", "Lance os apoios (A).");
    if (!document.solved()) {
        add(Level::Todo, "Estrutura", "Ainda não calculada: nada foi verificado.", "Calcule (F5).");
        return out;
    }

    // Prédio inteiro.
    if (const auto& overload = document.overload()) {
        QSet<int> bars;
        for (const auto& bar : overload->bars) bars.insert(bar.element);
        add(Level::Fails, bars.isEmpty() ? "Estrutura" : barNames(bars),
            "As cargas passam da carga crítica de flambagem (fator " + number(overload->factor, 2) + ").",
            (actions::looksShed(m) ? QString("Num galpão, confira se há contravento em X também no telhado, de um beiral ao outro: sem ele, os pórticos tombam juntos de lado. ") : QString()) + "Aumente a seção ou trave as barras comprimidas.", bars.isEmpty() ? Target::None : Target::Bars, bars);
    }
    const auto& gamma = document.spatialResults() ? document.spatialResults()->gammaZ
                        : document.results()      ? document.results()->gammaZ
                                                  : std::array<std::optional<solver::GammaZ>, 2>{};
    for (std::size_t axis = 0; axis < 2; ++axis) {
        if (!gamma[axis]) continue;
        const double value = gamma[axis]->value;
        const QString what = QString::fromUtf8("γz = %1 na direção %2").arg(number(value, 2), axis ? "Y" : "X");
        if (value > 1.3 || value < 1)
            add(Level::Fails, "Estrutura", what + ": acima de 1,3 o método aproximado não vale.",
                "Enrijeça os pórticos dessa direção: pilares maiores ou mais vigas ligadas a eles.");
        else if (value > 1.1 && document.analysisOptions().type == solver::AnalysisType::Linear)
            add(Level::Attention, "Estrutura", what + ": acima de 1,1 os efeitos de 2ª ordem contam.",
                "Calcule com a análise P-Delta.");
    }
    if (const auto& all = document.combined()) {
        // Deslocamento do vento: o pior sentido.
        const auto worst = std::max_element(all->drift.begin(), all->drift.end(), [](const auto& x, const auto& y) { return x.ratio() < y.ratio(); });
        if (worst != all->drift.end() && worst->ratio() > 1 + 1e-6 && (worst->steel || worst->storeyLimit > 0))  // H/1700 protege paredes: não vale de alerta num galpão de concreto fechado com telha
            add(Level::Attention, "Estrutura", QString("O vento desloca a estrutura %1% do que a norma aceita em serviço.").arg(number(100 * worst->ratio(), 0)),
                worst->steel ? "Pilares com mais inércia no vão, pé engastado ou contraventos. A tabela está em Resultados." : "Enrijeça os pórticos dessa direção ou crie paredes de concreto. A tabela está em Resultados.");
        for (const auto& failure : all->failures)
            add(Level::Fails, "Combinação", text(failure), "Veja a combinação em Mensagens e corrija a estrutura.");
    } else {
        add(Level::Attention, "Cargas", "Combinações de ações desligadas: todas as cargas atuam juntas.",
            "Ligue em Combinações (F7).");
    }

    // Peças.
    QSet<int> detailed;
    for (const auto& [id, detail] : m.details())
        for (int element : detail.elements) detailed.insert(element);
    const auto barsOf = [&](int id) {
        const auto found = m.details().find(id);
        return found == m.details().end() ? QSet<int>{} : QSet<int>(found->second.elements.begin(), found->second.elements.end());
    };
    for (const auto& [id, d] : document.columnDesigns()) failed(barNames(barsOf(id)), d.errors, d.failures, Target::Bars, barsOf(id));
    for (const auto& [id, d] : document.designs()) failed(barNames(barsOf(id)), d.errors, d.failures, Target::Bars, barsOf(id));
    for (const auto& node : concrete::checkNodes(m, document.designs(), document.columnDesigns()))
        if (!node.passes) {
            const auto [problem, advice] = splitAdvice(text(node.problem));
            add(Level::Attention, barNames(barsOf(node.beam)), problem, advice, Target::Bars, barsOf(node.beam));
        }
    // Laje como mesa: a armadura dela precisa costurar a ligação com a alma.
    for (const auto& [id, d] : document.designs()) {
        if (!(d.slabSewing > 0) || !m.details().count(id)) continue;
        const auto a = m.point3d(m.elements().at(d.elements.front()).start), b = m.point3d(m.elements().at(d.elements.front()).end);
        const bool alongX = std::abs(b.y - a.y) < 1e-6, alongY = std::abs(b.x - a.x) < 1e-6;
        if (!alongX && !alongY) continue;
        double least = 1e9;
        for (const auto& slab : document.slabDesigns()) {
            const auto& box = slab.meshed ? slab.region.box() : slab.rect;
            if (!slab.errors.empty() || std::abs(box.z - a.z) > 1e-3) continue;
            const double at = alongX ? a.y : a.x, from = std::min(alongX ? a.x : a.y, alongX ? b.x : b.y), to = std::max(alongX ? a.x : a.y, alongX ? b.x : b.y);
            const double low = alongX ? box.y0 : box.x0, high = alongX ? box.y1 : box.x1, start = alongX ? box.x0 : box.y0, end = alongX ? box.x1 : box.y1;
            if (at < low - 0.05 || at > high + 0.05 || std::min(to, end) - std::max(from, start) < 0.1) continue;
            least = std::min(least, slabs::steelAcross(slab, alongX, at));
        }
        if (least < 1e8 && least < d.slabSewing * (1 - 1e-6))
            add(Level::Fails, barNames(barsOf(id)),
                QString("A laje trabalha como mesa desta viga, mas só tem %1 cm²/m de armadura cruzando a viga; a ligação pede %2 cm²/m (NBR 6118, 18.3.7).")
                    .arg(number(least * 1e4, 2), number(d.slabSewing * 1e4, 2)),
                "Aumente a armadura da laje, ligue a armadura nas bordas das lajes ou desligue a mesa nesta viga.", Target::Bars, barsOf(id));
    }
    for (const auto& stack : concrete::nodeStacks(m, document.designs()))
        for (const auto& s : stack.settles) {
            if (s.ok()) continue;
            const bool top = s.face == concrete::Face::Top;
            add(Level::Fails, barNames(barsOf(s.beam)),
                QString("No cruzamento com a %1, as barras %2 não cabem na altura do cálculo: afastam-se mais %3 mm da face, e o momento vai a %4% do resistente.")
                    .arg(text(m.elementNames({s.against})), top ? "de cima" : "de baixo", number(s.extra * 1000, 0), number(s.after * 100, 0)),
                "Use menos camadas nessa viga ou na outra (bitola maior), ou aumente a altura.", Target::Bars, barsOf(s.beam));
        }
    for (const auto& [id, d] : document.designs()) {
        if (!m.details().count(id)) continue;
        for (const auto& j : concrete::jointShears(m, m.details().at(id), d))
            if (!j.ok())
                add(Level::Attention, barNames(barsOf(id)),
                    QString("Cortante no nó com o pilar %1: %2 kN, acima de %3 kN (critério do ACI 318; a NBR 6118 não traz um).")
                        .arg(text(m.elementNames({j.column})), number(j.force / 1000, 0), number(j.resistance / 1000, 0)),
                    "Aumente o pilar ou a altura da viga, ou use concreto mais resistente.", Target::Bars, barsOf(id));
    }
    const auto isConcrete = [&](int element) {
        const auto material = m.materials().find(m.elements().at(element).material);
        return material != m.materials().end() && model::looksConcrete(material->second);
    };
    // Chapa dobrada: a ligação dela não é calculada, e isso é um aviso só.
    QSet<int> folded;
    const auto foldedBar = [&](int id) {
        const auto joint = m.joints().find(id);
        if (joint == m.joints().end() || joint->second.kind == model::JointKind::Purlin || joint->second.kind == model::JointKind::Girt || joint->second.kind == model::JointKind::Fin || joint->second.kind == model::JointKind::Portal || !m.elements().count(joint->second.bar)) return false;
        const auto section = m.sections().find(m.elements().at(joint->second.bar).section);
        return section != m.sections().end() && viga::sections::isFolded(section->second.shape);
    };
    for (const auto& d : document.jointDesigns())
        if (foldedBar(d.id)) folded.insert(d.id);
    // Terças sem suporte calculado, e as outras barras de chapa dobrada, que o programa não sabe ligar.
    QSet<int> thin, loose, untied;  // untied: barras de nó de tesoura sem ligação
    for (const auto& d : document.steelDesigns())
        if (const auto section = m.sections().find(d.sectionId); section != m.sections().end() && viga::sections::isFolded(section->second.shape))
            for (int bar : d.elements) thin.insert(bar);
    if (!thin.isEmpty()) {
        const auto covers = [](model::JointKind k) { return k == model::JointKind::Purlin || k == model::JointKind::Girt || k == model::JointKind::Truss || k == model::JointKind::Gusset || k == model::JointKind::Portal || k == model::JointKind::Fin; };
        std::set<int> ready;
        for (const auto& [id, j] : m.joints())
            if (covers(j.kind)) ready.insert(j.node);
        for (const auto& j : joints::proposeJoints(m)) {
            if (!covers(j.kind)) continue;
            ready.insert(j.node);
            if (j.kind == model::JointKind::Purlin || j.kind == model::JointKind::Girt || j.kind == model::JointKind::Fin) loose.insert(j.bar);
            else if (!m.joints().empty() && (j.kind == model::JointKind::Truss || j.kind == model::JointKind::Portal))
                for (int bar : m.elementsOf(j.node))
                    if (thin.contains(bar) && (!j.bar || bar == j.bar)) untied.insert(bar);
        }
        std::set<int> seated;
        for (const auto& [id, j] : m.joints())
            if (j.kind == model::JointKind::Seat) seated.insert(j.node);
        // Onde a barra segue reta e sem rótula não há ligação; no apoio, falta a chapa com chumbadores.
        std::map<int, std::vector<int>> meeting;
        for (int bar : thin) {
            const auto& e = m.elements().at(bar);
            meeting[e.start].push_back(bar), meeting[e.end].push_back(bar);
        }
        const auto runs = [&](int bar, int node) {
            const auto& e = m.elements().at(bar);
            if (m.elementsOf(node).size() == 1 && !m.supports().count(node)) return true;  // ponta livre, como a da terça no beiral
            if ((e.start == node ? e.releaseStart : e.releaseEnd) != 0) return false;
            const auto here = m.point3d(node), far = m.point3d(e.start == node ? e.end : e.start);
            for (int other : meeting[node]) {
                const auto& o = m.elements().at(other);
                if (other == bar || o.section != e.section || (o.start == node ? o.releaseStart : o.releaseEnd) != 0) continue;
                const auto next = m.point3d(o.start == node ? o.end : o.start);
                const double ax = far.x - here.x, ay = far.y - here.y, az = far.z - here.z, bx = next.x - here.x, by = next.y - here.y, bz = next.z - here.z;
                if (ax * bx + ay * by + az * bz < -0.999 * std::sqrt((ax * ax + ay * ay + az * az) * (bx * bx + by * by + bz * bz))) return true;
            }
            return false;
        };
        for (int bar : QSet<int>(thin)) {
            const auto& e = m.elements().at(bar);
            const auto solved = [&](int node) { return (!m.supports().count(node) || seated.count(node)) && (ready.count(node) || runs(bar, node)); };
            if (solved(e.start) && solved(e.end)) thin.remove(bar);
        }
    }
    if (!loose.isEmpty())
        add(Level::Todo, barNames(loose), "Terça ou longarina de chapa dobrada sem o suporte calculado.",
            "Ligações metálicas > Criar as que faltam.", Target::Bars, loose);
    if (!untied.isEmpty())
        add(Level::Todo, barNames(untied), "Nó de tesoura sem a ligação calculada.", "Ligações metálicas > Criar as que faltam.", Target::Bars, untied);
    if (!folded.isEmpty())
        add(Level::Todo, folded.size() == 1 ? QString("1 ligação") : QString("%1 ligações").arg(folded.size()), "Feitas para outro perfil: a barra agora é de chapa dobrada, e esse tipo não serve para ela.",
            "Apague-as em Ligações metálicas e clique em Criar as que faltam.", Target::Joints, folded);
    if (!thin.isEmpty())
        add(Level::Attention, barNames(thin), QString("Chapa dobrada (%1): a ligação das pontas não é calculada pelo programa.").arg(thin.size() == 1 ? QString("1 barra") : QString("%1 barras").arg(thin.size())),
            "O programa calcula o suporte de terça, o de longarina, a chapa gusset, o nó de treliça soldado, o apoio de tesoura e a tesoura em pilar de aço. As outras, calcule à parte.", Target::Bars, thin);
    // Mão-francesa e contravento de cantoneira num projeto que já tem ligações: as pontas que ficaram sem.
    if (!m.joints().empty()) {
        std::map<int, std::set<int>> tied;  // nó e barras que as ligações dele juntam
        for (const auto& d : document.jointDesigns())
            if (const auto joint = m.joints().find(d.id); joint != m.joints().end() && !model::wholeNode(d.kind) && d.kind != model::JointKind::Base) tied[joint->second.node].insert(d.bars.begin(), d.bars.end());
        QSet<int> open;
        for (const auto& [id, e] : m.elements()) {
            const auto section = m.sections().find(e.section);
            if (section == m.sections().end() || section->second.shape != "l" || !metal::isSteel(m, id) || joints::hungBy(m, id)) continue;
            for (int node : {e.start, e.end})
                if ((node == e.start ? e.releaseStart : e.releaseEnd) != 0 && !tied[node].count(id)) open.insert(id);  // sem rótula, ela segue pelo cruzamento
        }
        if (!open.isEmpty())
            add(Level::Attention, barNames(open), QString("Cantoneira (%1): falta a ligação de uma das pontas.").arg(open.size() == 1 ? QString("1 barra") : QString("%1 barras").arg(open.size())),
                "Ligações metálicas > Criar as que faltam.", Target::Bars, open);
    }
    for (const auto& d : document.jointDesigns())
        if (folded.contains(d.id)) continue;
        else for (const auto* list : {&d.errors, &d.failures})
            for (const auto& f : *list) {
                const auto [problem, advice] = splitAdvice(text(f));
                add(Level::Fails, text(d.name) + (d.place.empty() ? QString() : " (" + text(d.place) + ")"), problem, advice.isEmpty() ? "Use Analisar > Refazer ligações que não atendem, ou troque o tipo ou as medidas em Ligações metálicas." : advice, Target::Joints, {d.id});
            }
    const auto& steel = document.steelDesigns();
    if (const auto& c = document.analysisOptions().combinations; !steel.empty() && c.enabled && c.gammaQ < 1.5 - 1e-9)
        add(Level::Attention, "Barras de aço", QString("As combinações multiplicam as cargas acidentais por %1; para barras de aço, a NBR 8800 usa 1,5.").arg(number(c.gammaQ, 2)),
            "Mude o fator das acidentais em Combinações (F7).");
    // Galpão: a sucção no telhado costuma mandar nas bases e nas terças.
    if (!steel.empty()) {
        const auto& m = document.model();
        if (document.windSettings().shed.on) {
            if (!actions::shedWindIsCurrent(m, document.windSettings()))
                add(Level::Attention, "Vento no galpão", "As cargas de vento não são as que o cálculo dá hoje: a estrutura mudou depois delas, ou vieram de uma versão anterior do programa.", "Abra Cargas > Vento e aplique de novo.");
        } else if (actions::looksShed(m) && std::none_of(m.loads().begin(), m.loads().end(), [](const auto& item) {
                       return model::isWind(item.second.action) && !item.second.node && item.second.direction != model::LoadDirection::X && item.second.direction != model::LoadDirection::Depth;
                   }))
            add(Level::Attention, "Vento no galpão", "Não há vento no telhado. A sucção pode levantar o galpão e inverter o esforço nas terças e nos chumbadores.", "Abra Cargas > Vento, no modo galpão.");
    }
    for (const auto& d : steel) {
        const QSet<int> bars(d.elements.begin(), d.elements.end());
        if (!d.verified()) add(Level::Attention, barNames(bars), "Barra de aço sem verificação pela NBR 8800: " + text(d.skipped) + ".", "Escolha um perfil da lista de seções.", Target::Bars, bars);
        for (const auto& f : d.failures) {
            if (f.starts_with("Flecha")) continue;  // já está entre as flechas
            const auto [problem, advice] = splitAdvice(text(f));
            add(Level::Fails, barNames(bars), problem, f.starts_with("Viga mista: ") ? "Corrija a viga mista ou desligue-a (Barras de aço)." : advice.isEmpty() ? "Use um perfil maior (Barras de aço > Sugerir)." : advice, Target::Bars, bars);
        }
    }
    for (const auto& w : document.stressWarnings())
        if (document.steelAt(w.element) && document.steelAt(w.element)->verified()) continue;  // a verificação já cobre
        else if (!isConcrete(w.element) && !detailed.contains(w.element))
            add(Level::Fails, barNames({w.element}),
                QString("Tensão de %1 de %2 MPa, acima da permitida (%3 MPa).")
                    .arg(w.tension ? "tração" : "compressão", number(w.stress / 1e6, 1), number(w.limit / 1e6, 1)),
                "Aumente a seção ou use um material mais resistente.", Target::Bars, {w.element});
    for (const auto& w : document.deflectionWarnings()) {
        const QSet<int> bars(w.elements.begin(), w.elements.end());
        if (detailed.intersects(bars)) continue;  // a do detalhamento já está na lista
        add(Level::Fails, barNames(bars),
            QString("Flecha de %1 mm no vão de %2 m (limite %3 mm).")
                .arg(number(w.deflection * 1000, 1), number(w.length, 2), number(w.limit * 1000, 1)),
            "Aumente a altura da viga.", Target::Bars, bars);
    }
    for (const auto& d : document.slabDesigns()) failed(QString("L%1").arg(d.id), d.errors, d.failures, Target::Slabs, {d.id});
    for (const auto& d : document.stairDesigns()) failed(QString("ESC%1").arg(d.id), d.errors, d.failures, Target::Stairs, {d.id});
    for (const auto& c : document.elevatorChecks()) failed(QString("EL%1").arg(c.id), c.errors, {}, Target::Stairs, {-c.id});
    QSet<int> founded, bare;
    for (const auto& [id, d] : document.footingDesigns()) failed(QString::fromStdString(foundations::nameOf(m.footings().at(id))), d.errors, d.failures, Target::Footings, {id});
    for (const auto& [id, f] : m.footings()) {
        founded.insert(f.node);
        if (f.kind == model::FootingKind::Combined) founded.insert(f.partner);
        for (int other : f.others) founded.insert(other);
    }

    if (const auto gap = document.buriedGap(); !gap.footings.empty()) {
        const QSet<int> ids(gap.footings.begin(), gap.footings.end());
        add(Level::Fails, QString("%1 sapata(s)").arg(ids.size()),
            QString("Falta um trecho de pilar: o apoio está no nível do chão, e o topo da sapata, %1 cm abaixo. O momento da força horizontal nesse trecho não chega à sapata nem ao pilar.").arg(std::lround(gap.height * 100)),
            "Use Analisar > Descer os apoios até as sapatas.", Target::Footings, ids);
    }

    // O que ainda não foi feito.
    QSet<int> beams, columns;
    for (const auto& [id, e] : m.elements())
        if (isConcrete(id) && !detailed.contains(id) && !undefined.contains(id)) (m.level(id) ? beams : columns).insert(id);
    if (!beams.isEmpty())
        add(Level::Todo, barNames(beams), QString("%1 barra(s) de viga sem detalhamento: a resistência não foi verificada.").arg(beams.size()),
            "Detalhe uma a uma (D) ou todas em Analisar > Sugerir seções.", Target::Bars, beams);
    if (!columns.isEmpty())
        add(Level::Todo, barNames(columns), QString("%1 barra(s) de pilar sem detalhamento: a resistência não foi verificada.").arg(columns.size()),
            "Detalhe um a um (D) ou todos em Analisar > Sugerir seções.", Target::Bars, columns);
    if (!founded.isEmpty()) {
        for (const auto& [node, support] : m.supports())
            if (!founded.contains(node)) bare.insert(node);
        if (!bare.isEmpty())
            add(Level::Todo, QString("%1 apoio(s)").arg(bare.size()), "Sem sapata, embora outros apoios tenham.",
                "Crie em Sapatas (B), se for o caso.", Target::Nodes, bare);
    }
    std::stable_sort(out.begin(), out.end(), [](const Pending& a, const Pending& b) { return a.level < b.level; });
    return out;
}

PendingPanel::PendingPanel(Document* document, QWidget* parent) : QWidget(parent), document_(document) {
    list_ = new QTreeWidget;
    list_->setObjectName("pendingList");
    list_->setHeaderLabels({tr("Situação"), tr("Peça"), tr("O que houve"), tr("O que fazer")});
    list_->setRootIsDecorated(false);
    list_->setAlternatingRowColors(true);
    list_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    list_->header()->setSectionResizeMode(1, QHeaderView::Interactive);
    list_->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    list_->header()->setSectionResizeMode(3, QHeaderView::Stretch);
    list_->setColumnWidth(1, 150);
    wrapRows(list_);
    summary_ = new QLabel;
    summary_->setObjectName("pendingSummary");
    summary_->setWordWrap(true);
    go_ = new QPushButton(tr("Ir até a peça"));
    go_->setObjectName("pendingGo");
    open_ = new QPushButton(tr("Abrir a janela dela"));
    open_->setObjectName("pendingOpen");
    auto* bar = new QHBoxLayout;
    bar->addWidget(summary_, 1);
    bar->addWidget(go_);
    bar->addWidget(open_);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->addLayout(bar);
    layout->addWidget(list_, 1);
    const auto enable = [this] {
        const auto* item = current();
        go_->setEnabled(item && item->target != Target::None);
        open_->setEnabled(item && item->target != Target::None && item->target != Target::Nodes);
    };
    connect(list_, &QTreeWidget::currentItemChanged, this, enable);
    connect(list_, &QTreeWidget::itemDoubleClicked, this, [this] { go_->click(); });
    connect(go_, &QPushButton::clicked, this, [this] {
        if (const auto* item = current()) emit goTo(Pending(*item));
    });
    connect(open_, &QPushButton::clicked, this, [this] {
        if (const auto* item = current()) emit open(Pending(*item));
    });
    enable();
}

const Pending* PendingPanel::current() const {
    auto* row = list_->currentItem();
    const int index = row ? list_->indexOfTopLevelItem(row) : -1;
    return index >= 0 && index < count() ? &items_[static_cast<std::size_t>(index)] : nullptr;
}

void PendingPanel::refresh() {
    // Quem está corrigindo a lista de cima a baixo não perde o lugar.
    const int kept = list_->currentItem() ? list_->indexOfTopLevelItem(list_->currentItem()) : -1;
    items_ = pendingItems(*document_);
    list_->clear();
    int fails = 0;
    for (const auto& item : items_) {
        fails += item.level == Level::Fails;
        const QString level = item.level == Level::Fails  ? tr("Não passa")
                              : item.level == Level::Todo ? tr("Falta fazer")
                                                          : tr("Atenção");
        auto* row = new QTreeWidgetItem(list_, {level, item.piece, item.problem, item.advice});
        row->setForeground(0, item.level == Level::Fails  ? QColor(200, 30, 30)
                              : item.level == Level::Todo ? QColor(170, 105, 0)
                                                          : QColor(30, 95, 200));
        for (int c = 0; c < 4; ++c) row->setTextAlignment(c, Qt::AlignLeft | Qt::AlignTop), row->setToolTip(c, row->text(c));
    }
    fitRows(list_);
    const int others = count() - fails;
    if (document_->model().elements().empty() && document_->model().works().empty()) summary_->setText(tr("Ainda não há estrutura."));
    else if (items_.empty())
        summary_->setText(tr("<b>Nada pendente no que o programa verifica.</b> Isso não aprova o projeto: veja no manual o que ele "
                             "não verifica. A conferência é do engenheiro responsável."));
    else
        summary_->setText(tr("<b>%1 item(ns) não passam</b> e %2 falta(m) fazer ou conferir. Dois cliques levam até a peça.")
                              .arg(fails).arg(others));
    if (kept >= 0 && count()) list_->setCurrentItem(list_->topLevelItem(std::min(kept, count() - 1)));
    emit countChanged(fails, others);
}
}
