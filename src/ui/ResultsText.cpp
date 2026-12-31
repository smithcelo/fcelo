#include "ui/ResultsText.h"

#include "core/concrete/Node.h"

#include "core/concrete/Formulas.h"
#include "core/units/Number.h"

#include <cmath>
#include <algorithm>
#include <functional>

namespace viga::ui {
namespace {
// Até três casas, vírgula decimal, sem zeros sobrando.
QString number(double v) {
    QString text = QString::number(v, 'f', 3);
    while (text.endsWith('0')) text.chop(1);
    if (text.endsWith('.')) text.chop(1);
    if (text == "-0") text = "0";
    return text.replace('.', ',');
}

QString row(const QStringList& cells, const char* tag = "td") {
    QString out = "<tr>";
    for (const auto& c : cells) out += QString("<%1 style='padding:1px 14px 1px 0' align='left'>%2</%1>").arg(tag, c);
    return out + "</tr>";
}

QString forceSense(double v) { return v > 0 ? "para cima" : v < 0 ? "para baixo" : ""; }
QString sideSense(double v) { return v > 0 ? "para a direita" : v < 0 ? "para a esquerda" : ""; }
QString momentSense(double v) { return v > 0 ? "anti-horário" : v < 0 ? "horário" : ""; }
}

namespace {
QString analysisName(solver::AnalysisType type) {
    switch (type) {
    case solver::AnalysisType::PDelta: return "segunda ordem (P-Delta)";
    case solver::AnalysisType::LargeDisplacement: return "grandes deslocamentos (não linear geométrica)";
    case solver::AnalysisType::Buckling: return "flambagem (autovalores)";
    default: return "linear (1ª ordem)";
    }
}

QString bar(const model::StructuralModel& m, int element) {
    return QString::fromStdString(m.elementName(element));
}

// Cargas críticas e comprimentos de flambagem.
QString bucklingTables(const model::StructuralModel& m, const solver::Results& r) {
    QString html = "<b>Cargas críticas de flambagem</b><table>" +
                   row({"Modo", "Fator λ (carga crítica = λ × cargas atuais)"}, "th");
    for (std::size_t i = 0; i < r.modes.size(); ++i)
        html += row({QString::number(i + 1), number(r.modes[i].factor)});
    html += "</table>";
    if (r.modes.front().factor < 1)
        html += "<p style='color:#b02020'><b>λ menor que 1: as cargas atuais já passam da carga crítica.</b></p>";
    html += "<br><b>Barras comprimidas, no 1º modo</b><table>" +
            row({"Barra", "N atual (kN)", "N crítico (kN)", "Comprimento de flambagem (m)", "K"}, "th");
    for (const auto& c : r.compressed)
        html += row({bar(m, c.element), number(units::toKilo(c.axial)),
                     number(units::toKilo(c.critical)), number(c.effectiveLength), number(c.k)});
    return html + "</table><p>K é o comprimento de flambagem dividido pelo comprimento da barra. Em barras pouco "
                  "comprimidas, que não comandam a flambagem, K sai alto e não serve para dimensionar.</p>";
}

QString storeyTable(const solver::Results& r) {
    QString html = "<b>Deslocamento lateral por pavimento</b><table>" +
                   row({"Nível Z (m)", "Altura h (m)", "Deslocamento (mm)", "Relativo Δ (mm)", "h / Δ"}, "th");
    for (const auto& s : r.storeys)
        html += row({number(s.y), number(s.height), number(units::toMilli(s.displacement)),
                     number(units::toMilli(s.drift)),
                     std::abs(s.drift) > 1e-9 ? number(std::round(s.height / std::abs(s.drift))) : "—"});
    return html + "</table><p>Deslocamento: média dos nós do nível. Nenhum limite de norma é verificado.</p>";
}

// γz: um valor por direção horizontal em que há carga.
QString gammaZTable(const std::array<std::optional<solver::GammaZ>, 2>& gamma, std::size_t storeys, bool spatial) {
    if (!gamma[0] && !gamma[1]) return {};
    QString html = "<b>Coeficiente γz (NBR 6118, 15.5.3)</b><table>" +
                   row({"Direção", "γz", "M1,tot,d (kN·m)", "ΔMtot,d (kN·m)", "Situação"}, "th");
    for (int axis = 0; axis < 2; ++axis) {
        const auto& g = gamma[static_cast<std::size_t>(axis)];
        if (!g) continue;
        const QString state = g->value <= 1.1 ? "nós fixos: a 2ª ordem global pode ser desprezada"
                              : g->value <= 1.3
                                  ? "nós móveis: majore os esforços horizontais por 0,95·γz = " + number(0.95 * g->value)
                                  : "<b style='color:#b02020'>acima de 1,3: o γz não vale; use a análise P-Delta</b>";
        html += row({!spatial || axis == 0 ? "X" : "Y", g->value < 10 ? number(g->value) : QString("10 ou mais"),
                     number(units::toKilo(g->moment)), number(units::toKilo(g->increment)), state});
    }
    html += "</table><p>Com as cargas multiplicadas pelo coeficiente escolhido em Analisar → Imperfeições e opções "
            "e o EI do concreto reduzido (0,8 nos pilares, 0,4 nas demais barras).";
    if (storeys < 4)
        html += QString(" <b>A norma só admite o γz em estruturas de pelo menos quatro andares (aqui: %1): use o "
                        "valor apenas como indicação.</b>").arg(storeys);
    return html + "</p>";
}

QString storeyTable3d(const solver::Results3d& r) {
    QString html = "<b>Deslocamento lateral por pavimento</b><table>" +
                   row({"Nível Z (m)", "h (m)", "UX (mm)", "UY (mm)", "ΔX (mm)", "ΔY (mm)", "h/ΔX", "h/ΔY"}, "th");
    for (const auto& s : r.storeys) {
        const auto ratio = [&](double drift) {
            return std::abs(drift) > 1e-9 ? number(std::round(s.height / std::abs(drift))) : QString("—");
        };
        html += row({number(s.z), number(s.height), number(units::toMilli(s.ux)), number(units::toMilli(s.uy)),
                     number(units::toMilli(s.driftX)), number(units::toMilli(s.driftY)), ratio(s.driftX),
                     ratio(s.driftY)});
    }
    return html + "</table><p>Média dos nós do nível. Nenhum limite de norma é verificado.</p>";
}

QString secondOrderTable(const solver::Results& r) {
    const double moment = std::max(std::abs(r.maxMoment.value), std::abs(r.minMoment.value));
    double sway = 0;
    for (const auto& d : r.displacements) sway = std::max(sway, std::abs(d.u));
    const auto ratio = [](double now, double before) {
        return before > 1e-9 ? number(now / before) : QString("—");
    };
    return "<b>Comparação com a análise linear</b><table>" +
           row({"", "Linear", "Esta análise", "Razão"}, "th") +
           row({"Maior momento, em módulo (kN·m)", number(units::toKilo(r.firstOrder->moment)),
                number(units::toKilo(moment)), ratio(moment, r.firstOrder->moment)}) +
           row({"Maior deslocamento horizontal de nó (mm)", number(units::toMilli(r.firstOrder->sway)),
                number(units::toMilli(sway)), ratio(sway, r.firstOrder->sway)}) +
           "</table><br>";
}
}

QString overloadHtml(const model::StructuralModel& m, const solver::Stability& overload) {
    QString html = "<p style='color:#c81e1e'><b>CARGA ACIMA DA CRÍTICA DE FLAMBAGEM.</b> A estrutura flamba com " +
                   QString::number(overload.factor, 'f', 3).replace('.', ',') +
                   " × as cargas aplicadas; os demais resultados não representam o comportamento real.</p>"
                   "<table>" + row({"Barra", "Compressão aplicada (kN)", "Compressão crítica (kN)"}, "th");
    for (const auto& item : overload.bars)
        html += row({bar(m, item.element), number(units::toKilo(item.axial)),
                     number(units::toKilo(item.critical))});
    return html + "</table><br>";
}

// O que foi verificado e o que passou do limite.
template <class Result>
QString checksHtml(const model::StructuralModel& m, const Result& r) {
    QString html = "<b>Verificações de limite</b>";
    if (!r.stressWarnings.empty()) {
        html += "<table style='color:#8428a5'>" + row({"Barra", "Tensão atuante (MPa)", "Permitida (MPa)", ""}, "th");
        for (const auto& w : r.stressWarnings)
            html += row({bar(m, w.element), number(units::toMega(w.stress)), number(units::toMega(w.limit)),
                         w.tension ? "tração" : "compressão"});
        html += "</table>";
    } else if (r.stressChecked) {
        html += "<p>Tensões normais dentro da resistência nas barras verificadas.</p>";
    } else {
        html += "<p>Tensões não comparadas: falta resistência no material ou seção com medidas.</p>";
    }
    if (!r.deflectionWarnings.empty()) {
        html += "<table style='color:#966400'>" + row({"Vão", "Flecha atuante (mm)", "Permitida (mm)", "Vão (m)"}, "th");
        for (const auto& w : r.deflectionWarnings) {
            QStringList bars;
            for (int id : w.elements) bars << bar(m, id);
            html += row({bars.join("+") + (w.cantilever ? " (balanço)" : ""), number(units::toMilli(w.deflection)),
                         number(units::toMilli(w.limit)), number(w.length)});
        }
        html += "</table>";
    } else if (r.spansChecked) {
        html += "<p>Flechas das vigas dentro do limite.</p>";
    }
    const bool full = std::any_of(r.spans.begin(), r.spans.end(), [](const auto& w) { return w.elastic > 0; });
    const bool rough = std::any_of(r.spans.begin(), r.spans.end(), [&](const auto& w) {
        const auto material = m.materials().find(m.elements().at(w.elements.front()).material);
        return w.elastic <= 0 && material != m.materials().end() && model::looksConcrete(material->second);
    });
    if (full) html += "<p>Nas vigas detalhadas, a flecha inclui fissuração e fluência (NBR 6118, 17.3.2).</p>";
    if (rough)
        html += "<p><b>Vigas de concreto sem detalhamento: a flecha é a da seção bruta, menor que a real.</b> "
                "Detalhe a viga (D) para incluir fissuração e fluência.</p>";
    return html + "<br>";
}

QString combinationsHtml(const model::StructuralModel& m, const solver::Combined& all, int shown) {
    const auto text = [](const std::string& s) { return QString::fromStdString(s).toHtmlEscaped(); };
    const auto brief = [&](int index) {
        return text(all.list[static_cast<std::size_t>(index)].name());
    };
    QString html = "<h3>Combinações de ações (NBR 8681 e NBR 6118)</h3>";
    for (const auto& f : all.failures)
        html += "<p style='color:#c81e1e'><b>Sem resultado — " + text(f) + "</b></p>";
    // Coeficiente γz: o maior das últimas em cada direção.
    double gamma[2] = {0, 0};
    int which[2] = {-1, -1};
    for (int index : all.ultimate()) {
        const auto& a = all.analyses[static_cast<std::size_t>(index)];
        const auto* g = a.spatial ? &a.spatial->gammaZ : a.results ? &a.results->gammaZ : nullptr;
        for (std::size_t k = 0; g && k < 2; ++k)
            if ((*g)[k] && (*g)[k]->value > gamma[k]) gamma[k] = (*g)[k]->value, which[k] = index;
    }
    for (int k = 0; k < 2; ++k)
        if (which[k] >= 0)
            html += QString("<p>Maior γz em %1: <b>%2</b> (%3).%4</p>")
                        .arg(k ? "Y" : "X", gamma[k] < 10 ? number(gamma[k]) : QString("10 ou mais"), brief(which[k]),
                             gamma[k] > 1.3   ? " <b style='color:#b02020'>Acima de 1,3: use a análise P-Delta.</b>"
                             : gamma[k] > 1.1 ? " Nós móveis: calcule em segunda ordem (P-Delta)."
                                              : " Nós fixos.");
    if (!all.drift.empty()) {
        const auto& first = all.drift.front();
        const bool shed = first.steel && first.storeyLimit == 0;
        html += (first.steel ? QString("<b>Deslocamento horizontal do vento, valor característico (NBR 8800, anexo C)</b><table>") : QString("<b>Deslocamento horizontal do vento, combinação frequente (NBR 6118, tabela 13.3)</b><table>")) +
                row({"Sentido", first.steel && shed ? "Topo dos pilares (mm)" : "Topo (mm)", !first.steel ? "Limite H/1700 (mm)" : shed ? "Limite H/300 (mm)" : "Limite H/400 (mm)", "Entre pavimentos (mm)", first.steel ? "Limite Hi/500 (mm)" : "Limite Hi/850 (mm)", ""},
                    "th");
        for (const auto& d : all.drift)
            html += row({QString::fromUtf8(solver::actionSymbol(d.action)).mid(1), number(units::toMilli(d.top)),
                         number(units::toMilli(d.topLimit)),
                         d.storeyLimit > 0 ? number(units::toMilli(d.storey)) + " (cota " + number(d.z) + " m)" : QString("—"),
                         d.storeyLimit > 0 ? number(units::toMilli(d.storeyLimit)) : QString("—"),
                         d.ratio() <= 1 + 1e-9 ? "<span style='color:#288c46'>dentro</span>"
                                               : "<b style='color:#c81e1e'>ACIMA DO LIMITE</b>"});
        html += "</table><br>";
    }
    if (shown == -2 || !all.envelope.bars.empty()) {
        const auto pair = [&](const solver::Envelope::Limit& high, const solver::Envelope::Limit& low) {
            const auto one = [&](const solver::Envelope::Limit& v) {
                return number(std::round(units::toKilo(v.value) * 100) / 100) + " <small>(" +
                       brief(v.combination).remove("ELU ") + ")</small>";
            };
            return one(high) + " / " + one(low);
        };
        const bool spatial = m.spatial();
        html += "<b>Envoltória ELU por barra, valores de cálculo: máximo / mínimo (nº da combinação)</b><table>";
        html += spatial ? row({"Barra", "N (kN)", "Vy (kN)", "Vz (kN)", "Mz (kN·m)", "My (kN·m)"}, "th")
                        : row({"Barra", "N (kN)", "V (kN)", "M (kN·m)"}, "th");
        using solver::Effort;
        for (const auto& b : all.envelope.bars) {
            QStringList cells{bar(m, b.element)};
            const std::vector<Effort> shownEfforts =
                spatial ? std::vector<Effort>{Effort::Axial, Effort::ShearY, Effort::ShearZ, Effort::MomentZ, Effort::MomentY}
                        : std::vector<Effort>{Effort::Axial, Effort::ShearY, Effort::MomentZ};
            for (Effort e : shownEfforts)
                cells << pair(b.max[static_cast<std::size_t>(e)], b.min[static_cast<std::size_t>(e)]);
            html += row(cells);
        }
        html += "</table><br><b>Envoltória ELU das reações: máximo / mínimo</b><table>";
        html += spatial ? row({"Nó", "FX (kN)", "FY (kN)", "FZ (kN)", "MX (kN·m)", "MY (kN·m)"}, "th")
                        : row({"Nó", "Horizontal (kN)", "Vertical (kN)", "Momento (kN·m)"}, "th");
        const std::vector<std::size_t> parts = spatial ? std::vector<std::size_t>{0, 1, 2, 3, 4}
                                                       : std::vector<std::size_t>{0, 2, 4};
        for (const auto& s : all.envelope.supports) {
            QStringList cells{QString("N%1").arg(s.node)};
            for (std::size_t c : parts) cells << (s.restrained[c] ? pair(s.max[c], s.min[c]) : QString("—"));
            html += row(cells);
        }
        html += "</table><br>";
    }
    html += "<b>Combinações calculadas</b><table>" + row({"Nome", "Soma"}, "th");
    for (const auto& c : all.list) html += row({text(c.name()), text(c.formula())});
    html += "</table><p><i>G: permanente; Q: acidental; W: vento. Vigas, pilares e lajes são dimensionados pela pior das "
            "últimas (ELU). Tensão: pior das raras. Flecha: quase permanente nas barras de concreto e pior das raras "
            "nas demais. A sobrecarga atua em todos os vãos ao mesmo tempo (sem alternância).</i></p>";
    const QString what = shown == -2 ? "os valores característicos (a envoltória está nas tabelas acima)"
                         : shown >= 0
                             ? text(all.list[static_cast<std::size_t>(shown)].name() + ": " +
                                    all.list[static_cast<std::size_t>(shown)].formula())
                             : "valores característicos, " + text(all.base.formula());
    return html + "<p><b>Abaixo: " + what + ".</b></p><hr>";
}

QString resultsHtml(const model::StructuralModel& m, const solver::Results& r) {
    QString html = "<p>Análise: <b>" + analysisName(r.type) + "</b></p>";
    if (r.type == solver::AnalysisType::Buckling && !r.modes.empty())
        html += bucklingTables(m, r) + "<br>";
    html += checksHtml(m, r);
    if (r.firstOrder) html += secondOrderTable(r);
    if (!r.storeys.empty()) html += storeyTable(r) + "<br>";
    html += gammaZTable(r.gammaZ, r.storeys.size(), false);
    html += "<b>Reações de apoio</b><table>" +
                   row({"Nó", "Força vertical (kN)", "", "Força horizontal (kN)", "", "Momento (kN·m)", ""}, "th");
    for (const auto& x : r.reactions)
        html += row({QString("N%1").arg(x.node),
                     x.hasForce ? number(units::toKilo(std::abs(x.force))) : "—",
                     x.hasForce ? forceSense(x.force) : "",
                     x.hasForceX ? number(units::toKilo(std::abs(x.forceX))) : "—",
                     x.hasForceX ? sideSense(x.forceX) : "",
                     x.hasMoment ? number(units::toKilo(std::abs(x.moment))) : "—",
                     x.hasMoment ? momentSense(x.moment) : ""});

    const QString place = r.horizontal ? "em X (m)" : "barra, distância do início (m)";
    const auto where = [&](const solver::Extreme& e) {
        return r.horizontal ? number(e.x) : QString("%1, %2").arg(bar(m, e.element), number(e.s));
    };
    const auto line = [&](const QString& name, const solver::Extreme& e, double shown, const QString& unit) {
        return row({name, number(shown) + " " + unit, where(e)});
    };
    const auto force = [&](const QString& name, const solver::Extreme& e, const QString& unit) {
        return line(name, e, units::toKilo(e.value), unit);
    };
    html += "</table><br><b>Esforços extremos</b><table>" + row({"", "Valor", place}, "th") +
            force("Cortante máximo", r.maxShear, "kN") + force("Cortante mínimo", r.minShear, "kN") +
            force("Momento máximo", r.maxMoment, "kN·m") + force("Momento mínimo", r.minMoment, "kN·m");
    const bool axial = !r.horizontal || r.maxAxial.value != 0 || r.minAxial.value != 0;
    if (axial)
        html += force("Normal máximo (tração +)", r.maxAxial, "kN") + force("Normal mínimo", r.minAxial, "kN");
    html += "</table><p>Momento positivo traciona a fibra do lado −y da barra (a de baixo, em uma viga).</p>"
            "<b>Flechas e rotações extremas</b><table>" +
            row({"", "Valor", place}, "th") +
            line("Flecha máxima (para +y)", r.maxDeflection, units::toMilli(r.maxDeflection.value), "mm") +
            line("Flecha mínima (para −y)", r.minDeflection, units::toMilli(r.minDeflection.value), "mm") +
            line("Rotação máxima", r.maxRotation, units::toMilli(r.maxRotation.value), "mrad") +
            line("Rotação mínima", r.minRotation, units::toMilli(r.minRotation.value), "mrad");
    if (r.maxStress)
        html += "</table><br><b>Tensões normais (flexocompressão)</b><table>" + row({"", "Valor", place}, "th") +
                line("Maior tração", *r.maxStress, units::toMega(std::max(r.maxStress->value, 0.0)), "MPa") +
                line("Maior compressão", *r.minStress, units::toMega(std::min(r.minStress->value, 0.0)), "MPa");

    bool sideways = !r.horizontal;
    for (const auto& d : r.displacements) sideways = sideways || d.u != 0;
    QStringList head{"Nó", "Vertical (mm, + para cima)", "Rotação (mrad, + anti-horário)"};
    if (sideways) head.insert(1, "Horizontal (mm, + para a direita)");
    html += "</table><br><b>Deslocamentos nos nós</b><table>" + row(head, "th");
    for (const auto& d : r.displacements) {
        QString rotation = number(units::toMilli(d.rotationLeft));
        if (std::abs(d.rotationLeft - d.rotationRight) > 1e-12)  // ligação liberada
            rotation += " em uma barra; " + number(units::toMilli(d.rotationRight)) + " na outra";
        QStringList cells{QString("N%1").arg(d.node), number(units::toMilli(d.v)), rotation};
        if (sideways) cells.insert(1, number(units::toMilli(d.u)));
        html += row(cells);
    }
    const char* const scope =
        r.type == solver::AnalysisType::PDelta
            ? "Segunda ordem: o equilíbrio considera a posição deformada para o efeito das forças normais."
        : r.type == solver::AnalysisType::LargeDisplacement
            ? "Grandes deslocamentos e giros, com material elástico; as cargas mantêm a direção."
        : r.type == solver::AnalysisType::Buckling
            ? "Os esforços e deslocamentos são os da análise linear; a flambagem é elástica."
            : "O cálculo é linear.";
    const QString weight = r.selfWeight > 0 ? "Inclui o peso próprio das barras (" + number(units::toKilo(r.selfWeight)) +
                                                  " kN no total)."
                                            : QString("Não inclui peso próprio.");
    html += QString("</table><p>%1 %2 Não inclui deformação por cortante.</p>").arg(scope, weight);
    for (const auto& note : r.notes) html += "<p><i>" + QString::fromStdString(note).toHtmlEscaped() + "</i></p>";
    return html;
}

QString vibrationHtml(const solver::Vibration& v) {
    QString html = "<h3>Frequências naturais</h3><p>Massa considerada: " + number(v.totalMass / 1000) +
                   " t (peso das barras e a parcela escolhida das cargas verticais).</p><table>" +
                   row({"Modo", "f (Hz)", "Período T (s)", "Massa em X (%)", "Massa em Y (%)", "Massa em Z (%)"},
                       "th");
    std::array<double, 3> sum{};
    for (std::size_t i = 0; i < v.modes.size(); ++i) {
        const auto& mode = v.modes[i];
        QStringList cells{QString::number(i + 1), number(mode.frequency), number(1 / mode.frequency)};
        for (std::size_t k = 0; k < 3; ++k) {
            cells << number(std::round(1000 * mode.massShare[k]) / 10);
            sum[k] += mode.massShare[k];
        }
        html += row(cells);
    }
    QStringList total{"<b>Soma</b>", "", ""};
    for (double value : sum) total << number(std::round(1000 * value) / 10);
    html += row(total) + "</table><p>Massa: parte da massa total que o modo mobiliza em cada direção (X e Y "
            "horizontais, Z vertical).</p><p>Vibração vertical causada por pessoas (NBR 6118, 23.3): a frequência "
            "deve passar de 1,2 × a crítica do uso: ginásio 8,0 Hz; dança ou concerto sem cadeiras fixas 7,0 Hz; "
            "passarela 4,5 Hz; escritório 4,0 Hz; concerto com cadeiras fixas 3,5 Hz. Compare com o primeiro modo "
            "que mobiliza massa em Z; o programa não faz essa verificação.</p>";
    for (const auto& note : v.notes) html += "<p><i>" + QString::fromStdString(note).toHtmlEscaped() + "</i></p>";
    return html;
}

namespace {
QString short_(double v, int places) { return QString::number(v, 'f', places).replace('.', ','); }
QString worstDeflection(const concrete::Design& d) {
    const concrete::ServiceSpan* worst = nullptr;
    for (const auto& s : d.spans)
        if (!worst || s.net() / s.limit > worst->net() / worst->limit) worst = &s;
    return worst ? short_(worst->net() * 1000, 1) + " / " + short_(worst->limit * 1000, 1) : QString("—");
}
QString crackText(const concrete::Design& d) {
    if (!(d.crackLimit > 0)) return "—";
    return short_(1000 * std::max(d.cracks[0].width, d.cracks[1].width), 2);
}
}

QString hangingsHtml(const model::StructuralModel& m, const concrete::Design& d) {
    if (d.hangings.empty()) return {};
    QString out = "<p><b>Armadura de suspensão</b> (estribos a mais, da mesma bitola)</p><table cellspacing='0' "
                  "cellpadding='3'>" +
                  row({"x (m)", "Viga apoiada", "Rd (kN)", "h1/h2", "As (cm²)", "Estribos", "De–até (m)"}, "th");
    for (const auto& h : d.hangings)
        out += row({short_(h.x, 2), QString::fromStdString(m.elementNames(h.carried)), short_(h.force / 1000, 1),
                    short_(h.ratio, 2), short_(h.area * 1e4, 2),
                    QString::fromUtf8("%1 φ%2").arg(h.count * std::max(1, d.legs / 2)).arg(number(d.phiStirrup * 1000)),
                    short_(h.x0, 2) + "–" + short_(h.x1, 2)});
    return out + "</table>";
}

QString serviceHtml(const model::StructuralModel& m, const concrete::Design& d) {
    QString out;
    if (!d.spans.empty()) {
        out += "<p><b>Flecha</b> (combinação quase permanente)</p><table cellspacing='0'>" +
               row({"Vão", "Elástica, seção bruta (mm)", "Fissuração Ic/Ieq", "Fluência αf", "Total (mm)",
                    "Contraflecha (mm)", "Limite (mm)"}, "th");
        for (const auto& s : d.spans)
            out += row({QString::fromStdString(m.elementNames(s.elements)) + (s.cantilever ? " (balanço)" : ""),
                        short_(s.elastic * 1000, 2), short_(s.inertiaRatio, 2), short_(s.creep, 2),
                        QString(s.ok() ? "<b>%1</b>" : "<b style='color:#c81e1e'>%1</b>").arg(short_(s.total * 1000, 1)),
                        s.camber > 0 ? short_(s.camber * 1000, 0) : QString("—"), short_(s.limit * 1000, 1)});
        out += "</table>";
    }
    if (d.crackLimit > 0) {
        QStringList parts;
        for (int face = 0; face < 2; ++face) {
            const auto& c = d.cracks[static_cast<std::size_t>(face)];
            const QString where = face ? "em cima" : "embaixo";
            parts << (c.width > 0 ? QString("%1 %2 mm (x = %3 m, M = %4 kN·m, σs = %5 MPa)")
                                        .arg(where, short_(c.width * 1000, 2), short_(c.x, 2),
                                             short_(c.moment / 1000, 1), short_(c.stress / 1e6, 0))
                                  : where + " sem fissura prevista");
        }
        out += "<p><b>Fissuras</b> (combinações frequentes): " + parts.join("; ") + ". Limite " +
               short_(d.crackLimit * 1000, 1) + " mm.</p>";
    }
    return out;
}

QString detailsHtml(const model::StructuralModel& model, const std::map<int, concrete::Design>& designs) {
    if (designs.empty()) return {};
    QString out = "<h3>Detalhamento das vigas</h3><table cellspacing='0'>";
    out += row({"Viga (barras)", "Situação", "Momento", "Cortante", "Torção", "Flecha / limite (mm)",
                "Fissura (mm)", "Aço (kg)"}, "th");
    for (const auto& [id, design] : designs) {
        QStringList bars;
        const auto detail = model.details().find(id);
        if (detail != model.details().end())
            for (int element : detail->second.elements) bars << bar(model, element);
        const auto percent = [&](double ratio) { return design.stations.empty() ? QString("—") : number(std::round(100 * ratio)) + "%"; };
        out += row({bars.join(", "),
                    design.ok() ? "<span style='color:#288c46'>atende</span>"
                                : "<b style='color:#c81e1e'>não atende</b>",
                    design.momentUnresisted ? QString("—") : percent(design.momentRatio),
                    design.shearUnresisted ? QString("—") : percent(design.shearRatio),
                    design.torsionRatio > 0 ? percent(design.torsionRatio) : QString("—"),
                    worstDeflection(design), crackText(design),
                    number(std::round(10 * (design.steelMass + design.stirrupMass)) / 10)});
    }
    return out + "</table><p><i>Momento, cortante e torção: atuante / permitido (NBR 6118:2023; Emenda 1:2026 não "
                 "incorporada). Abra a viga com D para ver as barras.</i></p>";
}

QString columnsHtml(const model::StructuralModel& model, const std::map<int, concrete::ColumnDesign>& designs) {
    if (designs.empty()) return {};
    QString out = "<h3>Detalhamento dos pilares</h3><table cellspacing='0'>";
    out += row({"Pilar (barras)", "Situação", "Aproveitamento", "Armadura (de baixo para cima)", "Aço (kg)"}, "th");
    for (const auto& [id, design] : designs) {
        const auto detail = model.details().find(id);
        QStringList bars, steel;
        if (detail != model.details().end())
            for (int element : detail->second.elements) bars << bar(model, element);
        for (const auto& l : design.lances)
            if (l.bars())
                steel << QString::fromUtf8("%1 φ%2").arg(l.bars()).arg(number(std::round(l.phi * 1e4) / 10));
        out += row({bars.join(", "),
                    design.ok() ? "<span style='color:#288c46'>atende</span>"
                                : "<b style='color:#c81e1e'>não atende</b>",
                    design.lances.empty() ? QString("—")
                    : design.worst >= concrete::kBeyond ? QString("&gt; 999%")
                                                        : number(std::round(100 * design.worst)) + "%",
                    steel.isEmpty() ? QString("—") : steel.join(" · "),
                    number(std::round(10 * (design.steelMass + design.stirrupMass)) / 10)});
    }
    return out + "</table><p><i>Aproveitamento: momento de cálculo / resistente na normal de cálculo, o maior entre "
                 "base, topo e meio de cada lance (NBR 6118:2023; Emenda 1:2026 não incorporada). Abra o pilar com D "
                 "para ver a seção.</i></p>";
}

QString slabKindName(model::SlabKind kind) {
    return kind == model::SlabKind::Joist ? "treliçada" : kind == model::SlabKind::Ribbed ? "nervurada" : "maciça";
}

QString slabSteelPlace(const slabs::SlabSteel& s) {
    const QString edge = s.edge >= 0 ? QString::fromUtf8(slabs::kEdgeNames[s.edge]) : QString();
    // Por malha: o apoio é uma linha de vigas, dada pela coordenada dela.
    const auto coordinate = [](double v) { return QString::number(v, 'f', 2).replace('.', ','); };
    const QString line = s.alongX == (s.face == slabs::SlabFace::Distribution)
                             ? "y = " + coordinate(s.at)
                             : "x = " + coordinate(s.at);
    if (s.placed && s.face == slabs::SlabFace::Top && s.support < 0) return s.alongX ? "Em cima, malha geral, direção x" : "Em cima, malha geral, direção y";
    if (s.placed && s.face == slabs::SlabFace::Top) return "Em cima, junto a " + line;
    if (s.placed && s.face == slabs::SlabFace::Distribution) return "Distribuição, junto a " + line;
    if (s.face == slabs::SlabFace::Topping) return s.alongX ? "Tela da capa, direção x" : "Tela da capa, direção y";
    if (s.face == slabs::SlabFace::Column) return QString(s.alongX ? "Em cima, sobre os pilares, direção x (x = " : "Em cima, sobre os pilares, direção y (y = ") + coordinate(s.at) + ")";
    if (s.face == slabs::SlabFace::Integrity) return s.alongX ? "Embaixo, através dos pilares, direção x" : "Embaixo, através dos pilares, direção y";
    if (s.face == slabs::SlabFace::Bracing) return "Nervuras de travamento";
    if (s.face == slabs::SlabFace::Tension) return s.alongX ? "Corridas contra a retração, direção x" : "Corridas contra a retração, direção y";
    if (s.face == slabs::SlabFace::Opening) return s.alongX ? "Reforço da abertura, direção x" : "Reforço da abertura, direção y";
    switch (s.face) {
    case slabs::SlabFace::BottomX: return "Embaixo, direção x";
    case slabs::SlabFace::BottomY: return "Embaixo, direção y";
    case slabs::SlabFace::Top: return "Em cima, apoio " + edge;
    case slabs::SlabFace::Corner: return "Cantos (malha em cima)";
    default: return "Distribuição, apoio " + edge;
    }
}

QString slabSteelChoice(const slabs::SlabSteel& s) {
    if (!s.enough()) return "sem solução";
    if (s.ribs)
        return s.perRib ? QString::fromUtf8("%1 φ%2 por nervura").arg(s.perRib).arg(number(std::round(s.diameter * 1e4) / 10)) : QString("só a treliça");
    if (s.face == slabs::SlabFace::Bracing) return QString::fromUtf8("2 φ%1 em cada").arg(number(std::round(s.diameter * 1e4) / 10));
    return QString::fromUtf8("φ%1 c/ %2").arg(number(std::round(s.diameter * 1e4) / 10),
                                              number(std::round(s.spacing * 1000) / 10));
}

namespace {
QString places(double v, int n) { return QString::number(v, 'f', n).replace('.', ','); }
// Medidas da laje; fora do retângulo, as do retângulo que a envolve e a área.
QString slabSize(const slabs::SlabDesign& d, const QString& unit = {}) {
    const double area = d.region.area();
    return places(d.rect.lx(), 2) + " × " + places(d.rect.ly(), 2) + unit +
           (area < d.rect.lx() * d.rect.ly() - 1e-6 ? QString(" (%1 m²)").arg(places(area, 2)) : QString());
}
// "16 (12+4) treliçada"
QString slabHeight(const slabs::SlabDesign& d) {
    const QString h = number(std::round(d.h * 1000) / 10);
    if (!d.ribbed()) return h;
    const double hf = d.ribs.section.hf;
    return h + (hf > 0 ? " (" + number(std::round((d.h - hf) * 1000) / 10) + "+" + number(std::round(hf * 1000) / 10) + ")" : QString()) + " " + slabKindName(d.kind);
}
const slabs::SlabSteel* steelAt(const slabs::SlabDesign& d, slabs::SlabFace face) {
    for (const auto& s : d.steel)
        if (s.face == face) return &s;
    return nullptr;
}
QString situation(const slabs::SlabDesign& d) {
    if (!d.errors.empty()) return "<b style='color:#c81e1e'>fora do cálculo</b>";
    return d.failures.empty() ? "<span style='color:#288c46'>atende</span>"
                              : "<b style='color:#c81e1e'>não atende</b>";
}
}

QString slabsHtml(const std::vector<slabs::SlabDesign>& floors) {
    if (floors.empty()) return {};
    QString out = "<h3>Lajes</h3><table cellspacing='0'>";
    out += row({"Laje", "Situação", "Vãos (m)", "h (cm)", "Embaixo x / y (cm)", "Flecha / limite (mm)", "Aço (kg)"},
               "th");
    for (const auto& d : floors) {
        const auto* x = steelAt(d, slabs::SlabFace::BottomX);
        const auto* y = steelAt(d, slabs::SlabFace::BottomY);
        const bool solved = d.errors.empty();
        out += row({QString("L%1").arg(d.id), situation(d),
                    solved ? slabSize(d) : QString("—"),
                    slabHeight(d),
                    x && y ? slabSteelChoice(*x) + " / " + slabSteelChoice(*y)
                    : x    ? "x: " + slabSteelChoice(*x)
                    : y    ? "y: " + slabSteelChoice(*y) : QString("—"),
                    solved && d.limit > 0 ? places(d.net() * 1000, 1) + " / " + places(d.limit * 1000, 1)
                                          : QString("—"),
                    solved ? places(d.steelMass, 1) : QString("—")});
    }
    const bool meshed = std::any_of(floors.begin(), floors.end(), [](const auto& d) { return d.meshed; });
    const bool rigid = std::any_of(floors.begin(), floors.end(), [](const auto& d) { return !d.meshed; });
    return out + "</table><p><i>" + (rigid ? "Placa sobre apoios rígidos nas vigas; " : "") +
           (meshed ? QString("%1 por malha: placa contínua sobre vigas que cedem; ").arg(rigid ? "pisos com laje de contorno livre, abertura ou borda sem viga," : "Pisos calculados") : QString()) +
           "flecha quase permanente com fissuração e "
                 "fluência, comparada a l/250 (NBR 6118:2023; Emenda 1:2026 não incorporada). Abra com L para "
                 "ver cada laje.</i></p>";
}

QString punchingHtml(const model::StructuralModel& model, const std::vector<slabs::SlabColumn>& columns) {
    if (columns.empty()) return {};
    const auto mega = [](double v) { return places(v / 1e6, 2); };
    const auto against = [&](double value, double limit) {
        return value <= limit * (1 + 1e-6) ? mega(value) + " ≤ " + mega(limit) : "<b style='color:#c81e1e'>" + mega(value) + " &gt; " + mega(limit) + "</b>";
    };
    QString out = "<p><b>Punção</b> (NBR 6118:2023, 19.5). Tensões em MPa: C na face do pilar, C' a 2d dela e C'' a 2d da última linha de conectores.</p>"
                  "<table cellspacing='0'>" + row({"Pilar", "FSd (kN) e MSd (kN·m)", "C e C': τSd ≤ τRd", "Conectores"}, "th");
    for (const auto& c : columns) {
        const auto& r = c.result;
        const auto& s = r.studs;
        const char* where = r.place == slabs::ColumnPlace::Inner ? "interno" : r.place == slabs::ColumnPlace::Edge ? "de borda" : "de canto";
        out += row({"<b>" + QString::fromStdString(c.element ? model.elementName(c.element) : std::string("apoio")) + "</b>, " + where,
                    places(r.force / 1e3, 0) + "; " + places(r.moment[0] / 1e3, 1) + " em x, " + places(r.moment[1] / 1e3, 1) + " em y",
                    "C: " + against(r.tauFace, r.limitFace) + "<br>C': " + (s.layers ? mega(r.tau) + " &gt; " + mega(r.plain) : against(r.tau, r.plain)),
                    s.layers ? QString("%1 linhas de %2 φ%3, a primeira a %4 cm e as outras a cada %5 cm<br>C': %6; C'': %7")
                                   .arg(s.layers).arg(s.each).arg(number(s.diameter * 1000), places(s.first * 100, 1), places(s.spacing * 100, 1), against(r.tau, r.tauStuds), against(r.tauOuter, r.plain))
                             : QString(r.needsStuds() ? "não resolvem" : "não precisa")});
    }
    out += "</table><p><i>Os momentos já estão sem a parcela que o contorno reduzido das bordas cobre. d e ρ vêm das barras de cima na largura do pilar mais 3d de cada "
           "lado. A sobrecarga é alternada se a alternância estiver ligada nas combinações.</i></p>"
           "<p><b>Contra o colapso progressivo</b> (19.5.4): fyd·As ≥ 1,5·FSd, com γf = 1,2, nas barras de baixo que cruzam as faces do pilar: ";
    QStringList list;
    for (const auto& c : columns)
        list << QString::fromStdString(c.element ? model.elementName(c.element) : std::string("apoio")) + " " + places(c.crossing * 1e4, 1) + " cm² (pede " + places(c.integrity * 1e4, 1) + ")";
    return out + list.join("; ") + ".</p>";
}

QString slabReportHtml(const model::StructuralModel& model, const slabs::SlabDesign& d) {
    QString out = QString("<p><b>L%1</b>").arg(d.id);
    if (!d.errors.empty()) {
        for (const auto& e : d.errors) out += ": <span style='color:#c81e1e'>" + QString::fromStdString(e) + "</span>";
        return out + "</p>";
    }
    const auto found = model.slabs().find(d.id);
    if (found == model.slabs().end()) return out + "</p>";
    const auto& slab = found->second;
    const auto kn = [](double v) { return places(v / 1000, 2); };
    out += QString(" — %1, h = %2, cota %3 m, fck %4 MPa, cobrimento %5 cm</p>")
               .arg(slabSize(d, " m"), d.ribbed() ? slabHeight(d) : places(d.h * 100, 0) + " cm", places(d.rect.z, 2), places(d.fck / 1e6, 0), places(slab.cover * 100, 1));
    for (const auto& f : d.failures)
        out += "<p><b style='color:#c81e1e'>" + QString::fromStdString(f).toHtmlEscaped() + "</b></p>";
    out += QString("<p>Cargas (kN/m²): peso próprio %1 + revestimento %2 + sobrecarga %3 = <b>%4</b> "
                   "(%5 kN na laje). Quase permanente (ψ2 = %6): %7.</p>")
               .arg(kn(d.self), kn(slab.finishes), kn(slab.live), kn(d.load), places(d.reaction / 1000, 1),
                    number(slab.psi2), kn(d.quasi));
    if (slab.edgeLoad > 0) out += "<p>Carga permanente nas bordas livres: " + kn(slab.edgeLoad) + " kN/m.</p>";
    if (d.ribbed()) {
        const auto& r = d.ribs;
        out += QString("<p>Nervuras de %1 cm a cada %2 cm, %3; ").arg(number(std::round(r.section.bw * 1000) / 10), number(std::round(r.section.s * 1000) / 10),
                    r.ways.one() ? (r.ways.x ? "paralelas a x" : "paralelas a y") : "nas duas direções");
        if (r.trussLength > 0) out += QString::fromStdString(r.truss.name) + ", ";
        out += slab.ribs.filler > 0 ? QString::fromStdString(slabs::fillerName(slab.ribs.filler)).toLower().replace("eps", "EPS") : QString("sem enchimento");
        if (slab.ribs.solid > 0) out += "; faixa maciça de " + number(std::round(slab.ribs.solid * 1000) / 10) + " cm nos apoios";
        out += QString(". Na laje toda: %1 m³ de concreto").arg(places(r.concrete, 2));
        if (r.filler > 0 && slab.ribs.filler > 0) out += QString(", %1 m³ de enchimento").arg(places(r.filler, 2));
        if (r.trussLength > 0) out += QString(", %1 m de treliça (%2 kg)").arg(places(r.trussLength, 1), places(r.trussMass, 1));
        out += QString(". Seção T de cada nervura: %1 cm², I = %2 cm⁴.</p>").arg(places(r.section.area * 1e4, 1), places(r.section.inertia * 1e8, 0));
    }
    if (d.meshed) {
        out += !d.columns.empty() && d.lines.empty() ? "<p>Laje lisa, calculada por malha com o piso inteiro, apoiada direto nos pilares, que resistem ao giro dela."
                                                      : "<p>Calculada por malha, com o piso inteiro: a laje é contínua sobre as vigas, e as vigas cedem com a rigidez delas.";
        if (d.gammaN > 1) out += " Momentos de cima e cortante multiplicados por γn = " + places(d.gammaN, 2) + ".";
        out += "</p><p>Momentos característicos embaixo (kN·m/m): x " + kn(d.mxBottom) + ", y " + kn(d.myBottom);
        if (d.corner > 0) out += "; torção no canto " + kn(d.corner);
        out += ".</p>";
        if (!d.lines.empty()) {
            out += "<table cellspacing='0'>" + row({"Apoio na viga", "Trecho (m)", "Negativo (kN·m/m)", "VSd (kN/m)", "Do outro lado"}, "th");
            for (const auto& l : d.lines) {
                const auto& s = l.support;
                const int other = s.before == d.id ? s.after : s.before;
                out += row({(s.alongX ? "y = " : "x = ") + places(s.at, 2), places(s.from, 2) + " a " + places(s.to, 2), kn(l.moment),
                            kn(l.shear * d.gammaN), !other ? QString("—") : other == d.id ? QString("a mesma laje") : QString("L%1").arg(other)});
            }
            out += "</table>";
        }
    } else {
        QStringList sides;
        for (int e = 0; e < 4; ++e)
            sides << QString("%1: %2").arg(QString::fromUtf8(slabs::kEdgeNames[e]),
                                           d.continuous[static_cast<std::size_t>(e)] ? "contínuo" : "apoiado");
        out += "<p>Lados — " + sides.join("; ") + ".</p>";
        const slabs::RibWays ways = slabs::ribWays(slab, d.rect);
        const bool one = ways.one();
        out += "<p>Momentos característicos (kN·m/m): " + (one ? "positivo " + kn(ways.x ? d.mxBottom : d.myBottom) : "positivo x " + kn(d.mxBottom) + ", positivo y " + kn(d.myBottom));
        for (int e = 0; e < 4; ++e)
            if (d.continuous[static_cast<std::size_t>(e)])
                out += QString(", negativo no lado %1 %2").arg(QString::fromUtf8(slabs::kEdgeNames[e]),
                                                                kn(d.top[static_cast<std::size_t>(e)]));
        if (d.corner > 0) out += ", torção no canto " + kn(d.corner);
        out += ".</p>";
        if (!d.ribbed() && one)
            out += QString("<p>Biapoiada: vence %1 m em %2 e entrega metade da carga a cada uma das duas vigas que as setas indicam, sem contar com as lajes "
                           "vizinhas.</p>").arg(places(ways.x ? d.rect.lx() : d.rect.ly(), 2), ways.x ? "x" : "y");
        for (int e = 0; e < 4; ++e)
            if (const double width = d.averaged[static_cast<std::size_t>(e)]; width > 0)
                out += QString("<p>No lado %1 outra viga termina no apoio. Nesse ponto o momento elástico cresce sem limite, e vale a média em %2 m "
                               "(Pacoste, Plos e Johansson, KTH, 2012).</p>").arg(QString::fromUtf8(slabs::kEdgeNames[e]), places(width, 2));
    }
    out += punchingHtml(model, d.columns);
    out += "<table cellspacing='0'>";
    out += row({"Armadura", "Md (kN·m/m)", "As (cm²/m)", "Solução (c/ em cm)", "As adotada", "Barras × comp. (m)",
                "Massa (kg)"},
               "th");
    for (std::size_t i = 0; i < d.steel.size(); ++i) {
        const auto& s = d.steel[i];
        // Por malha, as faixas do mesmo lugar ficam numa linha só.
        QStringList bars{s.bars ? QString("%1 × %2").arg(s.bars).arg(places(s.length, 2)) : QString("—")};
        double mass = s.mass;
        for (; s.placed && s.face != slabs::SlabFace::Column && i + 1 < d.steel.size() && slabSteelPlace(d.steel[i + 1]) == slabSteelPlace(s) && d.steel[i + 1].spacing == s.spacing; ++i) {
            const auto& next = d.steel[i + 1];
            if (next.bars) bars << QString("%1 × %2").arg(next.bars).arg(places(next.length, 2));
            mass += next.mass;
        }
        out += row({slabSteelPlace(s), s.face == slabs::SlabFace::Distribution || s.face == slabs::SlabFace::Topping || s.face == slabs::SlabFace::Bracing || !(s.md > 0) ? QString("—") : kn(s.md),
                    places(s.required * 1e4, 2), slabSteelChoice(s),
                    s.enough() ? places(s.provided * 1e4, 2) : QString("—"),
                    bars.join("; "), places(mass, 1)});
    }
    out += "</table>";
    if (d.ribbed())
        out += "<p>Cortante em cada nervura" + QString(slab.ribs.solid > 0 ? ", no fim da faixa maciça" : ", no apoio") + ": VSd = " + kn(d.ribs.vd) + " kN " +
               (d.ribs.vd <= d.ribs.vrd ? "≤" : ">") + " VRd1 = " + kn(d.ribs.vrd) + " kN (sem estribos).</p>";
    else if (d.vd > 0)
    out += QString(d.meshed ? "<p>Cortante no pior apoio: VSd = " : "<p>Cortante nos apoios (charneiras): VSd = ") + kn(d.vd) + " kN/m " +
           (d.vd <= d.vrd ? "≤" : ">") + " VRd1 = " + kn(d.vrd) + " kN/m (sem estribos).</p>";
    out += "<p>Flecha: elástica " + places(d.elastic * 1000, 2) + " mm × fissuração " + places(d.cracking, 2) +
           " × (1 + " + places(d.creep, 2) + " de fluência) = <b>" + places(d.deflection * 1000, 1) +
           " mm</b>" + (slab.ribbed() && slab.ribs.camber > 0 ? ", menos a contraflecha de " + places(slab.ribs.camber * 1000, 1) + " mm" : QString()) +
           " (limite l/250 = " + places(d.limit * 1000, 1) + " mm" +
           (d.meshed && !d.ribbed() ? ", com l = " + places(d.span, 2) + " m, o dobro da maior distância a um apoio" : QString()) + "). " +
           (!d.columns.empty() && d.lines.empty() ? QString("Os pilares não descem.</p>")
                                                  : QString(d.meshed ? "As vigas giram com a laje, mas aqui não descem: a flecha" : "Vigas consideradas indeformáveis: a flecha") +
           " delas se soma a esta.</p>");
    for (const auto& n : d.notes) out += "<p><i>" + QString::fromStdString(n).toHtmlEscaped() + "</i></p>";
    return out;
}

QStringList stairCells(const model::StructuralModel& model, const stairs::StairDesign& d) {
    const auto& s = model.stairs().at(d.id);
    const QStringList shapes{"Reta", "Em L", "Em U"};
    QStringList steel;
    double worst = -1, deflection = 0, limit = 0;
    if (d.errors.empty())
        for (const auto& strip : d.strips) {
            steel << (strip.spacing > 0 ? QString::fromUtf8("φ%1 c/ %2").arg(number(std::round(strip.diameter * 1e4) / 10),
                                                                             number(std::round(strip.spacing * 1000) / 10))
                                        : QString("sem solução"));
            if (strip.limit > 0 && strip.deflection / strip.limit > worst)
                worst = strip.deflection / strip.limit, deflection = strip.deflection, limit = strip.limit;
        }
    const bool placed = d.errors.empty();
    return {QString("ESC%1").arg(d.id), shapes[static_cast<int>(s.shape)],
            placed || d.plan.z1 > d.plan.z0 ? places(d.plan.z0, 2) + " → " + places(d.plan.z1, 2) : QString("—"),
            d.plan.riser > 0 ? places(d.plan.riser * 100, 1) + " × " + places(s.tread * 100, 0) : QString("—"),
            places(d.h * 100, 0), steel.isEmpty() ? QString("—") : steel.join(" / "),
            worst >= 0 ? places(deflection * 1000, 1) + " / " + places(limit * 1000, 1) : QString("—"),
            placed ? places(d.steelMass, 1) : QString("—"),
            d.ok() ? QString("atende")
                   : placed ? "não atende: " + QString::fromStdString(d.failures.front()) : QString::fromStdString(d.errors.front())};
}

QStringList workCells(const model::StructuralModel& model, const works::WorkDesign& d) {
    const auto cm = [](double v) { return places(v * 100, 0); };
    const auto& w = model.works().at(d.id);
    QString size;
    if (const auto* wall = std::get_if<model::RetainingWall>(&w.data))
        size = QString("altura %1 m, base %2 m, parede %3/%4 cm, base %5 cm")
                   .arg(places(wall->height, 2), places(wall->toe + wall->bottom + wall->heel, 2), cm(wall->top), cm(wall->bottom), cm(wall->base));
    else if (const auto* tank = std::get_if<model::Tank>(&w.data))
        size = QString("%1%2 × %3 × %4 m, paredes %5 cm, fundo %6 cm")
                   .arg(tank->cells == 2 ? "2 células de " : "", places(tank->lx, 2), places(tank->ly, 2), places(tank->height, 2), cm(tank->wall), cm(tank->bottom));
    else if (const auto* corbel = std::get_if<model::Corbel>(&w.data))
        size = QString("%1 × %2 cm, %3 cm para fora, %4 kN").arg(cm(corbel->width), cm(corbel->height), cm(corbel->reach), places((corbel->dead + corbel->live) / 1000, 0));
    return {QString::fromStdString(d.name), size, places(d.volume, 2), d.ok() ? places(d.steelMass, 1) : QString("—"),
            d.ok() ? QString("atende") : "não atende: " + QString::fromStdString(d.errors.empty() ? d.failures.front() : d.errors.front())};
}

QString worksHtml(const model::StructuralModel& model, const std::vector<works::WorkDesign>& designs) {
    if (designs.empty()) return {};
    QString out = "<h3>Muros de arrimo, reservatórios e consolos</h3><table cellspacing='0'>" +
                  row({"Peça", "Medidas", "Concreto (m³)", "Aço (kg)", "Situação"}, "th");
    for (const auto& d : designs) {
        auto cells = workCells(model, d);
        cells.last() = d.ok() ? "<span style='color:#288c46'>atende</span>" : "<b style='color:#c81e1e'>" + cells.last().toHtmlEscaped() + "</b>";
        out += row(cells);
    }
    return out + "</table>";
}

QString workReportHtml(const works::WorkDesign& d) {
    const auto text = [](const std::string& s) { return QString::fromStdString(s).toHtmlEscaped(); };
    QString out = "<p><b>" + text(d.name) + "</b>";
    if (!d.errors.empty()) {
        for (const auto& e : d.errors) out += ": <span style='color:#c81e1e'>" + text(e) + "</span>";
        return out + "</p>";
    }
    out += QString(" — fck %1 MPa, %2 m³ de concreto, %3 m² de fôrma%4.</p>")
               .arg(places(d.fck / 1e6, 0), places(d.volume, 2), places(d.form, 1),
                    d.ok() ? QString(" e %1 kg de aço (%2 kg/m³)").arg(places(d.steelMass, 1), places(d.volume > 0 ? d.steelMass / d.volume : 0, 0)) : QString());
    for (const auto& f : d.failures) out += "<p><b style='color:#c81e1e'>" + text(f) + "</b></p>";
    if (!d.checks.empty()) {
        out += "<table cellspacing='0'>" + row({"Verificação", "Valor", "Limite", ""}, "th");
        for (const auto& c : d.checks) {
            const QString unit = c.unit.empty() ? QString() : " " + text(c.unit);
            out += row({text(c.name), places(c.value, c.places) + unit, QString::fromUtf8(c.atLeast ? "≥ " : "≤ ") + places(c.limit, c.places) + unit,
                        c.ok() ? "<span style='color:#288c46'>atende</span>" : "<b style='color:#c81e1e'>não atende</b>"});
        }
        out += "</table>";
    }
    if (!d.facts.empty()) {
        out += "<table cellspacing='0'>" + row({"Cálculo", "Resultado"}, "th");
        for (const auto& f : d.facts) out += row({text(f.name), text(f.value)});
        out += "</table>";
    }
    if (d.ok() && !d.bars.empty()) {
        out += "<table cellspacing='0'>" + row({"Armadura", "Bitola", "Quantidade", "Espaçamento (cm)", "Comprimento (cm)", "Massa (kg)"}, "th");
        for (const auto& b : d.bars)
            out += row({text(b.label), QString::fromUtf8("φ%1").arg(number(std::round(b.diameter * 1e4) / 10)), QString::number(b.count),
                        b.spacing > 0 ? number(std::round(b.spacing * 1000) / 10) : QString("—"), places(std::ceil(b.length * 100 - 1e-6), 0), places(b.mass(), 1)});
        out += "</table>";
    }
    for (const auto& n : d.notes) out += "<p><i>" + text(n) + "</i></p>";
    return out;
}

QStringList steelCells(const metal::MemberDesign& d) {
    const auto text = [](const std::string& s) { return QString::fromStdString(s); };
    const QString ruling = d.checks.empty() ? QString("—") : text(d.checks.front().name) + (d.checks.front().mode.empty() ? QString() : ": " + text(d.checks.front().mode));
    return {text(d.name), text(d.section), places(d.length, 2), !d.verified() ? QString("—") : d.ratio > 100 ? QString("> 100 vezes") : places(d.ratio * 100, 0) + "%", d.verified() ? ruling : QString("—"), places(d.mass, 1),
            !d.verified() ? "não verificada: " + text(d.skipped) : d.ok() ? QString("atende") : "não atende: " + text(d.failures.front())};
}

QString steelHtml(const std::vector<metal::MemberDesign>& designs) {
    if (designs.empty()) return {};
    QString out = "<h3>Barras de aço (NBR 8800 e, na chapa dobrada, NBR 14762)</h3><table cellspacing='0'>" + row({"Barra", "Perfil", "Comprimento (m)", "Uso", "O que manda", "Massa (kg)", "Situação"}, "th");
    for (const auto& d : designs) {
        auto cells = steelCells(d);
        cells.last() = d.ok() ? "<span style='color:#288c46'>atende</span>" : d.verified() ? "<b style='color:#c81e1e'>" + cells.last().toHtmlEscaped() + "</b>" : "<span style='color:#a05a00'>" + cells.last().toHtmlEscaped() + "</span>";
        out += row(cells);
    }
    return out + "</table>";
}

QString steelReportHtml(const metal::MemberDesign& d) {
    const auto text = [](const std::string& s) { return QString::fromStdString(s).toHtmlEscaped(); };
    QString out = "<p><b>" + text(d.name) + "</b> — " + text(d.section) + ", " + text(d.material) + QString(". fy %1 e fu %2 MPa; %3 m, %4 kg.</p>").arg(places(d.fy / 1e6, 0), places(d.fu / 1e6, 0), places(d.length, 2), places(d.mass, 1));
    if (!d.verified()) return out + "<p><b style='color:#a05a00'>Não verificada: " + text(d.skipped) + ".</b></p>";
    for (const auto& f : d.failures) out += "<p><b style='color:#c81e1e'>" + text(f) + "</b></p>";
    out += QString("<p>Comprimentos usados: flambagem em torno de x %1 m, em torno de y e por torção %2 m, mesa comprimida livre %3%4.</p>")
               .arg(places(d.lx, 2), places(d.ly, 2), d.lb > 0 ? places(d.lb, 2) + " m" : QString("0 (presa em toda a extensão)"), d.slab ? QString("; a laje prende a mesa de cima, e a medida vale onde a de baixo está comprimida") : QString());
    const auto shown = [](const metal::Check& c, double v) {
        switch (c.unit) {
        case metal::Check::Unit::Force: return places(v / 1000, 1) + " kN";
        case metal::Check::Unit::Moment: return places(v / 1000, std::abs(v) < 10e3 ? 2 : 1) + " kN·m";
        case metal::Check::Unit::Length: return places(v * 1000, 1) + " mm";
        case metal::Check::Unit::Plain: break;
        }
        return places(v, 2);
    };
    out += "<table cellspacing='0'>" + row({"Verificação", "Esforço de cálculo", "Resistência ou limite", "Uso", "Onde", "Estado-limite que manda"}, "th");
    for (const auto& c : d.checks)
        out += row({text(c.name), shown(c, c.demand), shown(c, c.capacity), (c.ratio <= 1 + 1e-6 ? "<span style='color:#288c46'>" : "<b style='color:#c81e1e'>") + (c.ratio > 100 ? QString("> 100 vezes") : places(c.ratio * 100, 0) + "%") + (c.ratio <= 1 + 1e-6 ? "</span>" : "</b>"),
                    c.where.empty() ? QString("—") : text(c.where), c.mode.empty() ? QString("—") : text(c.mode)});
    out += "</table>";
    if (d.composite) {
        const auto& c = *d.composite;
        const auto cm = [](double v) { return places(v * 100, 1) + " cm"; };
        const auto milli = [](double v) { return places(v * 1000, 1) + " mm"; };
        out += "<p><b>Viga mista.</b> Laje de " + cm(c.section.hf + c.section.tc) + (c.section.hf > 0 ? ", com nervuras de " + milli(c.section.hf) : QString()) + QString(", fck %1 MPa, com %2 m trabalhando com a viga (%3 e %4 de cada lado).</p>").arg(places(c.section.fck / 1e6, 0), places(c.section.width, 2), places(c.slab.left, 2), places(c.slab.right, 2)) +
               "<table cellspacing='0'>" + row({"Item", "Valor"}, "th") +
               row({"Conectores", QString("%1 pinos de %2 × %3 mm%4, a cada %5").arg(c.studs).arg(places(c.stud * 1000, 0), places(c.height * 1000, 0), c.rows > 1 ? QString(", %1 por linha").arg(c.rows) : QString(), cm(c.spacing))}) +
               row({"Resistência de cada um", places(c.each / 1000, 1) + " kN"}) + row({"Grau de interação (mínimo)", places(c.interaction * 100, 0) + "% (" + places(c.least * 100, 0) + "%)"}) +
               row({"Momento resistente no meio", places(c.moment.value / 1000, 1) + " kN·m, com " + cm(c.moment.depth) + " de laje comprimida"}) +
               row({"Armadura de costura na laje", QString(c.hairpin ? "ø%1 c/ %2, %3 grampos de %4, em U em volta dos conectores, com a volta na borda (%5 cm²/m pedidos)" : "ø%1 c/ %2, %3 barras de %4 (%5 cm²/m pedidos)").arg(places(c.bar * 1000, 1), places(c.barSpacing * 100, 0)).arg(c.bars).arg(cm(c.barLength), places(c.sew.steel * 1e4, 2))}) +
               row({"Flecha: concreto fresco, só o aço", milli(c.wetSag)}) + row({"Flecha: permanente depois da cura, com fluência", milli(c.permanentSag)}) + row({"Flecha: acidental", milli(c.liveSag)}) +
               row({"Flecha: fluência da acidental que dura", milli(c.creepSag)}) + row({"Contraflecha", milli(c.camber)}) + row({"Flecha total (limite)", milli(c.sag) + " (" + milli(c.limit) + ")"}) +
               row({"Frequência estimada do piso", places(c.frequency, 1) + " Hz"}) + "</table>";
    }
    QString steps;
    for (const auto& c : d.checks)
        for (const auto& [label, value] : c.steps) {
            QString name = text(label), number = places(value, 3);
            const auto unit = [&](const char* from, const char* to, double scale, int digits) {
                if (!name.endsWith(QString(" (") + from + ")")) return false;
                name.chop(static_cast<int>(QString(from).size()) + 3);
                number = places(value * scale, digits) + " " + to;
                return true;
            };
            if (!unit("N·m", "kN·m", 1e-3, 1) && !unit("N", "kN", 1e-3, 1) && !unit("m²", "cm²", 1e4, 2)) unit("m", "m", 1, 2);
            steps += row({text(c.name), name, number});
        }
    if (!steps.isEmpty()) out += "<table cellspacing='0'>" + row({"Verificação", "Passo do cálculo", "Valor"}, "th") + steps + "</table>";
    for (const auto& n : d.notes) out += "<p><i>" + text(n) + "</i></p>";
    return out;
}

QStringList jointCells(const joints::JointDesign& d) {
    const auto text = [](const std::string& s) { return QString::fromStdString(s); };
    return {text(d.name), joints::kindName(d.kind), d.place.empty() ? QString("—") : text(d.place), !d.errors.empty() ? QString("—") : d.ratio > 100 ? QString("> 100 vezes") : places(d.ratio * 100, 0) + "%",
            d.errors.empty() ? QString("%1 paraf., %2 kg").arg(d.bolts).arg(places(d.mass, 1)) : QString("—"),
            d.ok() ? QString("atende") : "não atende: " + text(d.errors.empty() ? d.failures.front() : d.errors.front())};
}

QString jointsHtml(const std::vector<joints::JointDesign>& designs) {
    if (designs.empty()) return {};
    QString out = "<h3>Ligações metálicas</h3><table cellspacing='0'>" + row({"Ligação", "Tipo", "Onde", "Uso", "Peças", "Situação"}, "th");
    for (const auto& d : designs) {
        auto cells = jointCells(d);
        cells.last() = d.ok() ? "<span style='color:#288c46'>atende</span>" : "<b style='color:#c81e1e'>" + cells.last().toHtmlEscaped() + "</b>";
        out += row(cells);
    }
    return out + "</table>";
}

QString jointReportHtml(const joints::JointDesign& d) {
    const auto text = [](const std::string& s) { return QString::fromStdString(s).toHtmlEscaped(); };
    QString out = "<p><b>" + text(d.name) + "</b> — " + [&] { QString kind = joints::kindName(d.kind); kind[0] = kind[0].toLower(); return kind; }() + (d.place.empty() ? QString() : ", " + text(d.place)) + ".</p>";
    for (const auto* list : {&d.errors, &d.failures})
        for (const auto& f : *list) out += "<p><b style='color:#c81e1e'>" + text(f) + "</b></p>";
    if (!d.errors.empty()) return out;
    if (!d.facts.empty()) {
        QStringList facts;
        for (const auto& f : d.facts) facts << text(f.name) + ": " + text(f.value);
        out += "<p>" + facts.join("; ") + ".</p>";
    }
    const auto shown = [](const joints::Check& c, double v) {
        switch (c.unit) {
        case joints::Check::Unit::Force: return places(v / 1000, c.name.ends_with("(por mm)") ? 2 : 1) + " kN";
        case joints::Check::Unit::Moment: return places(v / 1000, 1) + " kN·m";
        case joints::Check::Unit::Length: return places(v * 1000, 1) + " mm";
        case joints::Check::Unit::Plain: break;
        }
        return places(v, 2);
    };
    if (!d.checks.empty()) {
        out += "<table cellspacing='0'>" + row({"Verificação", "Esforço de cálculo", "Resistência ou medida", "Uso", "Combinação"}, "th");
        for (const auto& c : d.checks)
            out += row({text(c.name), shown(c, c.demand), shown(c, c.capacity), (c.ok() ? "<span style='color:#288c46'>" : "<b style='color:#c81e1e'>") + (c.ratio > 100 ? QString("> 100 vezes") : places(c.ratio * 100, 0) + "%") + (c.ok() ? "</span>" : "</b>"), c.where.empty() ? QString("—") : text(c.where)});
        out += "</table>";
    }
    if (!d.parts.empty()) {
        out += "<table cellspacing='0'>" + row({"Nº", "Peça", "Material", "Quantidade", "Massa (kg)"}, "th");
        for (const auto& p : d.parts)
            out += row({QString::number(p.position), text(p.name), text(p.material), p.kind == joints::Part::Kind::Weld ? places(p.quantity, 2) + " m" : places(p.quantity, 0), places(p.mass, 1)});
        out += "</table>";
    }
    for (const auto& n : d.notes) out += "<p><i>" + text(n) + "</i></p>";
    return out;
}

QString stairsHtml(const model::StructuralModel& model, const std::vector<stairs::StairDesign>& designs,
                   const std::vector<stairs::ElevatorCheck>& elevators) {
    QString out;
    if (!designs.empty()) {
        out += "<h3>Escadas</h3><table cellspacing='0'>" +
               row({"Escada", "Tipo", "Cotas (m)", "Degrau (cm)", "h (cm)", "Armadura principal (cm)", "Flecha / limite (mm)",
                    "Aço (kg)", "Situação"}, "th");
        for (const auto& d : designs) {
            auto cells = stairCells(model, d);
            cells.last() = d.ok() ? "<span style='color:#288c46'>atende</span>"
                                  : "<b style='color:#c81e1e'>" + cells.last().toHtmlEscaped() + "</b>";
            out += row(cells);
        }
        out += "</table><p><i>Faixas biapoiadas nas vigas; flecha quase permanente com fissuração e fluência, comparada a l/250 "
               "(NBR 6118:2023; Emenda 1:2026 não incorporada). Abra com U para ver cada escada.</i></p>";
    }
    if (!elevators.empty()) out += "<h3>Elevadores</h3>";
    for (const auto& c : elevators) out += elevatorHtml(model, c);
    return out;
}

QString elevatorHtml(const model::StructuralModel& model, const stairs::ElevatorCheck& c) {
    QString out = QString("<p><b>EL%1</b>").arg(c.id);
    const auto& e = model.elevators().at(c.id);
    out += QString(" — poço de %1 × %2 m, da cota %3 à %4 m.</p>")
               .arg(places(c.rect.lx(), 2), places(c.rect.ly(), 2), places(c.bottom, 2), places(c.rect.z, 2));
    for (const auto& why : c.errors) out += "<p><b style='color:#c81e1e'>" + QString::fromStdString(why).toHtmlEscaped() + "</b></p>";
    const auto kn = [](double v) { return places(v / 1000, 1); };
    const QStringList where{"nas quatro vigas", "nas duas vigas paralelas a X", "nas duas vigas paralelas a Y"};
    out += QString("<p>Permanente: %1 (máquina) + %2 × %3 (cabina, contrapeso e cabos) = <b>%4 kN</b>. Acidental: %2 × %5 = <b>%6 kN</b>. "
                   "Em partes iguais, %7.</p>")
               .arg(kn(e.machine), number(e.impact), kn(e.suspended), kn(c.dead), kn(e.capacity), kn(c.live), where[e.bearing]);
    for (const auto& n : c.notes) out += "<p><i>" + QString::fromStdString(n).toHtmlEscaped() + "</i></p>";
    return out;
}

QString stairReportHtml(const model::StructuralModel& model, const stairs::StairDesign& d) {
    QString out = QString("<p><b>ESC%1</b>").arg(d.id);
    if (!d.errors.empty()) {
        for (const auto& e : d.errors) out += ": <span style='color:#c81e1e'>" + QString::fromStdString(e).toHtmlEscaped() + "</span>";
        return out + "</p>";
    }
    const auto& s = model.stairs().at(d.id);
    const auto kn = [](double v) { return places(v / 1000, 2); };
    const auto cm2 = [](double v) { return places(v * 1e4, 2); };
    out += QString(" — da cota %1 à %2 m, %3 espelhos de %4 cm e pisos de %5 cm (inclinação de %6°), h = %7 cm, fck %8 MPa, cobrimento "
                   "%9 cm.")
               .arg(places(d.plan.z0, 2), places(d.plan.z1, 2)).arg(s.risers1 + s.risers2)
               .arg(places(d.plan.riser * 100, 2), places(s.tread * 100, 1), places(d.plan.angle * 180 / 3.14159265358979, 1),
                    places(d.h * 100, 0), places(d.fck / 1e6, 0), places(s.cover * 100, 1));
    if (s.risers2) out += " Patamar na cota " + places(d.plan.zLanding, 2) + " m.";
    out += "</p>";
    for (const auto& f : d.failures) out += "<p><b style='color:#c81e1e'>" + QString::fromStdString(f).toHtmlEscaped() + "</b></p>";
    const double weight = model.materials().at(s.material).unitWeight;
    out += QString("<p>Cargas em planta (kN/m²): revestimento %1, sobrecarga %2. Lance: laje h/cos α %3 + degraus %4; patamar: laje %5 "
                   "(peso próprio %6).</p>")
               .arg(kn(s.finishes), kn(s.live), kn(weight * d.h / std::cos(d.plan.angle)), kn(weight * d.plan.riser / 2),
                    kn(weight * d.h), "se ligado no cálculo");
    for (std::size_t i = 0; i < d.strips.size(); ++i) {
        const auto& strip = d.plan.strips[i];
        const auto& r = d.strips[i];
        QStringList parts;
        for (const auto& p : strip.statical())
            parts << QString("%1 m com %2 + %3").arg(places(p.length, 2), kn(p.load.dead), kn(p.load.live));
        out += "<p><b>" + QString::fromStdString(strip.name) + "</b>, largura " + places(strip.width, 2) + " m, vão " + places(r.span, 2) +
               " m, por metro de largura. Trechos (permanente + acidental, kN/m²): " + parts.join("; ") + ".</p>";
        if (static_cast<int>(i) == d.plan.carrier)
            out += "<p>O patamar já traz a reação do outro lance, espalhada nele (tomada com o vão dele até a borda do patamar). A reação na viga do patamar leva mais 15%, porque a laje torce e puxa carga para lá.</p>";
        else if (d.plan.carrier >= 0)
            out += "<p>Apoia-se no patamar: o vão vai até a borda oposta dele, com metade da carga do patamar (que conta inteira no outro lance). A reação na viga é calculada com o apoio no meio do patamar.</p>";
        out += QString("<p>Reações (kN/m): embaixo %1 + %2, em cima %3 + %4. Momento a %5 m do apoio de baixo: %6 + %7, de cálculo "
                       "<b>Md = %8 kN·m/m</b>.</p>")
                   .arg(kn(r.reactions.first.dead), kn(r.reactions.first.live), kn(r.reactions.second.dead), kn(r.reactions.second.live),
                        places(r.at, 2), kn(r.dead), kn(r.live), kn(r.md));
        if (!(r.spacing > 0)) continue;
        out += QString::fromUtf8("<p>As = %1 cm²/m (mínima %2; d = %3 cm) → <b>φ%4 c/ %5</b> = %6 cm²/m. Distribuição: %7 cm²/m.</p>")
                   .arg(cm2(r.required), cm2(r.minimum), places(r.d * 100, 1), number(std::round(r.diameter * 1e4) / 10),
                        number(std::round(r.spacing * 1000) / 10), cm2(r.provided), cm2(r.distribution));
        out += "<p>Cortante: VSd = " + kn(r.vd) + " kN/m " + (r.vd <= r.vrd ? "≤" : ">") + " VRd1 = " + kn(r.vrd) + " kN/m (sem estribos). ";
        out += "Flecha: elástica " + places(r.elastic * 1000, 2) + " mm × fissuração " + places(r.cracking, 2) + " × (1 + " +
               places(d.creep, 2) + " de fluência) = <b>" + places(r.deflection * 1000, 1) + " mm</b> (limite l/250 = " +
               places(r.limit * 1000, 1) + " mm).</p>";
    }
    out += "<table cellspacing='0'>" + row({"Barra", "Lance", "Bitola e espaçamento (cm)", "Quantidade", "Corte (m)", "Massa (kg)"}, "th");
    for (const auto& b : d.bars) {
        const char* names[] = {"Principal, embaixo", "Principal, recomeço no patamar", "Em cima, no apoio", "Distribuição"};
        out += row({names[static_cast<int>(b.use)], QString::fromStdString(d.plan.strips[static_cast<std::size_t>(b.strip)].name),
                    QString::fromUtf8("φ%1 c/ %2").arg(number(std::round(b.diameter * 1e4) / 10), number(std::round(b.spacing * 1000) / 10)),
                    QString::number(b.count), places(b.length, 2), places(b.mass, 1)});
    }
    out += "</table><p>Concreto " + places(d.volume, 2) + " m³ (com os degraus), aço " + places(d.steelMass, 1) + " kg.</p>";
    for (const auto& n : d.notes) out += "<p><i>" + QString::fromStdString(n).toHtmlEscaped() + "</i></p>";
    return out;
}

QString footingSteelChoice(const foundations::Direction& s) {
    return QString::fromUtf8("%1 φ%2 c/ %3").arg(s.bars).arg(number(std::round(s.diameter * 1e4) / 10),
                                                              places(s.spacing * 100, 0));
}

namespace {
QString distortionText(const foundations::Distortion& pair) {
    const double ratio = pair.value();
    const QString text = ratio > 1e-6 ? "1/" + QString::number(static_cast<int>(std::floor(1 / ratio))) : QString("0");
    return QString("%1 entre S%2 e S%3 (%4 mm em %5 m)")
        .arg(ratio > foundations::kCrackingDistortion ? "<b style='color:#c81e1e'>" + text + "</b>" : text)
        .arg(pair.first).arg(pair.second)
        .arg(places(pair.difference * 1000, 1), places(pair.distance, 2));
}
}

QString foundationColumns(const model::StructuralModel& m, const model::Footing& f) {
    QStringList names;
    for (const auto& q : foundations::layoutOf(m, f).pillars) names << QString::fromStdString(m.elementName(q.column));
    return names.isEmpty() ? QString("—") : names.size() > 6 ? QString("%1 pilares").arg(names.size()) : names.join(", ");
}

static QString meshChoice(const foundations::RaftMesh& mesh) {
    return mesh.bars ? QString::fromUtf8("φ%1 c/ %2").arg(number(std::round(mesh.diameter * 1e4) / 10), places(mesh.spacing * 100, 0)) : QString("—");
}
static QString raftBars(const foundations::FootingDesign& d, std::size_t way) {
    return meshChoice(d.raft->mesh[0][way]) + " embaixo, " + meshChoice(d.raft->mesh[1][way]) + " em cima";
}

QString footingsHtml(const model::StructuralModel& m, const std::map<int, foundations::FootingDesign>& designs) {
    if (designs.empty()) return {};
    const bool settling = std::any_of(designs.begin(), designs.end(),
                                      [](const auto& d) { return !d.second.settlements.empty(); });
    QString out = "<h3>Fundações</h3><table cellspacing='0'>" +
                  row({"Fundação", "Pilar", "Situação", "X × Y × h (cm)", "Solo / admissível (kPa)", "Paralelas a X",
                       "Paralelas a Y", "Aço (kg)", "Recalque (mm)"}, "th");
    for (const auto& [id, d] : designs) {
        const auto& f = m.footings().at(id);
        const bool solved = d.errors.empty();
        const QString name = QString::fromStdString(foundations::nameOf(f));
        QString pillar = d.column ? QString::fromStdString(m.elementName(d.column)) : QString("—");
        if (f.elastic()) pillar = foundationColumns(m, f);
        if (d.partner) pillar += (f.kind == model::FootingKind::Combined ? " e " : " → ") + QString::fromStdString(m.elementName(d.partner));
        if (f.kind == model::FootingKind::PileCap) {
            const auto tie = std::find_if(d.bars.begin(), d.bars.end(), [](const auto& bar) { return bar.use == foundations::CapUse::Tie; });
            out += row({name, pillar,
                        !solved ? "<b style='color:#c81e1e'>fora do cálculo</b>"
                        : d.ok() ? "<span style='color:#288c46'>atende</span>" : "<b style='color:#c81e1e'>não atende</b>",
                        QString("%1 estaca(s) φ%2, h = %3").arg(f.piles).arg(places(f.pileDiameter * 100, 0), places(f.h * 100, 0)),
                        solved ? places(d.pilePeak / 1000, 0) + " / " + places(f.pileLoad / 1000, 0) + " kN" : QString("—"),
                        tie != d.bars.end() ? QString("tirantes %1 φ%2").arg(tie->quantity).arg(number(std::round(tie->diameter * 1e4) / 10)) : QString("—"),
                        "—", solved ? places(d.steelMass, 1) : QString("—"), "—"});
            continue;
        }
        out += row({name, pillar,
                    !solved ? "<b style='color:#c81e1e'>fora do cálculo</b>"
                    : d.ok() ? "<span style='color:#288c46'>atende</span>"
                             : "<b style='color:#c81e1e'>não atende</b>",
                    places(f.a * 100, 0) + " × " + places(f.b * 100, 0) + " × " + places(f.h * 100, 0) +
                        (f.sloped && d.edge > 0 && d.edge < f.h - 1e-6 ? " (borda " + places(d.edge * 100, 0) + ")" : QString()),
                    solved ? places(d.peak / 1000, 0) + " / " + places(f.soil / 1000, 0) : QString("—"),
                    d.raft ? raftBars(d, 0) : d.steel[0].bars ? footingSteelChoice(d.steel[0]) : QString("—"),
                    d.raft ? raftBars(d, 1) : d.steel[1].bars ? footingSteelChoice(d.steel[1]) : QString("—"),
                    solved ? places(d.steelMass, 1) : QString("—"),
                    d.settlements.empty() && !(solved && f.elastic()) ? QString("—") : places(d.settlement * 1000, 1)});
    }
    out += "</table>";
    if (settling) {
        const auto pairs = foundations::distortions(m, designs);
        const foundations::Distortion* worst = nullptr;
        for (const auto& [id, pair] : pairs)
            if (!worst || pair.value() > worst->value()) worst = &pair;
        if (worst)
            out += "<p>Maior recalque diferencial: " + distortionText(*worst) +
                   ". Referência usual: até 1/500 para não fissurar paredes e 1/150 para não danificar a estrutura.</p>";
    }
    return out + "<p><i>Sapatas rígidas (NBR 6118:2023, 22.6, e NBR 6122:2019) e blocos pelo método das bielas; sapatas corridas e "
                 "radiers sobre base elástica. A tensão "
                 "admissível do solo e a carga das estacas são as informadas. Abra com B para ver cada uma.</i></p>";
}

namespace {
QString capReportHtml(const model::StructuralModel& m, const model::Footing& f, const foundations::FootingDesign& d) {
    const auto kn = [](double v, int n = 0) { return places(v / 1000, n); };
    const auto mega = [](double v) { return places(v / 1e6, 1); };
    const auto text = [](const std::string& s) { return QString::fromStdString(s).toHtmlEscaped(); };
    QString out = QString(" — bloco sobre %1 estaca(s) de %2 cm, a %3 cm entre eixos, h = %4 cm, sob %5 (%6 × %7 cm), fck %8 MPa</p>")
                      .arg(f.piles)
                      .arg(places(f.pileDiameter * 100, 0), places(f.pileSpacing * 100, 0), places(f.h * 100, 0),
                           QString::fromStdString(m.elementName(d.column)), places(d.ap * 100, 0), places(d.bp * 100, 0),
                           places(d.fck / 1e6, 0));
    for (const auto& s : d.failures) out += "<p><b style='color:#c81e1e'>" + text(s) + "</b></p>";
    out += "<p><b>Estacas</b> — peso do bloco " + kn(d.self, 1) + " kN e do aterro " + kn(d.backfill, 1) + " kN. A mais carregada leva <b>" +
           kn(d.pilePeak) + " kN</b> (admissível " + kn(f.pileLoad) + "), em " + text(d.soilCase) + "; a menos carregada, " +
           kn(d.pileLowest) + " kN. De cálculo, sem o peso: " + kn(d.pileUltimate) + " kN, em " + text(d.tauCase) + ".</p>";
    out += "<p><b>Altura</b> — útil de " + places(d.depth * 100, 1) + " cm; " +
           (f.piles > 1 ? "bielas entre 45° e 55° pedem de " + places(d.leastDepth * 100, 1) + " a " + places(d.mostDepth * 100, 1) + " cm"
                        : "mínimo de " + places(d.leastDepth * 100, 1) + " cm (1,2 diâmetro)") +
           "; ancoragem dos arranques φ" + number(d.starter * 1000) + ": " + places(d.anchorage * 100, 1) + " cm.</p>";
    if (f.piles > 1)
        out += "<p><b>Bielas</b> — junto ao pilar " + mega(d.strutColumn) + " MPa (limite " + mega(d.limitColumn) + "); junto à estaca " +
               mega(d.strutPile) + " MPa (limite " + mega(d.limitPile) + ").<br><b>Tirante</b> — " + kn(d.tie) + " kN" +
               (f.piles == 2 ? "" : " em cada lado") + ", As = " + places(d.tieSteel * 1e4, 2) + " cm²" + (f.piles == 2 ? " (com os 15% de Blévot)" : "") + ".</p>";
    else
        out += "<p><b>Fendilhamento</b> — 25% da carga: " + kn(d.tie) + " kN, As = " + places(d.tieSteel * 1e4, 2) + " cm² em estribos horizontais.</p>";
    out += "<table cellspacing='0'>" + row({"Armadura", "Barras", "Comprimento (m)", "Massa (kg)"}, "th");
    for (const auto& bar : d.bars)
        out += row({text(bar.place),
                    "<b>" + QString::fromUtf8("%1 φ%2").arg(bar.quantity).arg(number(std::round(bar.diameter * 1e4) / 10)) +
                        (bar.use != foundations::CapUse::Tie && bar.spacing > 0 ? " c/ " + number(std::round(bar.spacing * 1000) / 10) : QString()) + "</b>",
                    places(bar.length, 2), places(bar.mass(), 1)});
    out += "</table>";
    for (const auto& s : d.notes) out += "<p><i>" + text(s) + "</i></p>";
    return out;
}
}

QString jointShearHtml(const model::StructuralModel& m, const concrete::BeamDetail& detail, const concrete::Design& design) {
    QStringList parts;
    for (const auto& j : concrete::jointShears(m, detail, design))
        parts << QString("%1 (x = %2 m): %3 %4 %5 kN, γ = %6")
                     .arg(QString::fromStdString(m.elementName(j.column)), places(design.holders.at(j.support).x, 2), places(j.force / 1e3, 0),
                          j.ok() ? QString::fromUtf8("≤") : QString("<b>&gt;</b>"), places(j.resistance / 1e3, 0), places(j.factor, 0));
    if (parts.isEmpty()) return {};
    return "<p>Cortante nos nós com os pilares: " + parts.join("; ") +
           ". <i>Critério do ACI 318 para estruturas sem exigência sísmica, porque a NBR 6118 não traz um; o cortante do "
           "pilar, que alivia, é desprezado.</i></p>";
}

static QString startersHtml(const model::StructuralModel& m, const foundations::FootingDesign& d) {
    if (d.starters.empty())
        return "<p><b>Arranques</b> — saem na lista de aço e na prancha quando o pilar estiver detalhado.</p>";
    QString out;
    // Pilares com arranques iguais saem numa linha só.
    std::map<QString, QStringList> same;
    std::vector<QString> order;
    for (const auto& s : d.starters) {
        const QString text = QString::number(s.bars) + " φ" + number(s.diameter * 1000) + ", " + places(s.length() * 100, 0) +
               " cm cada: " + places(s.down * 100, 0) + " cm dentro da fundação, pé de " + places(s.leg * 100, 0) + " cm sobre a armadura de baixo e " +
               places(s.up * 100, 0) + " cm de traspasse com o pilar" + (s.pulled ? " (tracionado em alguma combinação)" : "") + "; " +
               QString::number(s.stirrups) + " estribos φ" + number(s.phiStirrup * 1000) + " dentro da fundação.";
        if (!same.count(text)) order.push_back(text);
        same[text] << QString::fromStdString(m.elementName(s.column));
    }
    for (const auto& text : order)
        out += "<p><b>Arranques</b>" + (d.starters.size() > 2 ? " de " + same[text].join(", ") : QString()) + " — " + text + "</p>";
    return out + "<p><i>Uma barra de arranque para cada barra do pilar. O pé só apoia: gancho não conta na ancoragem de barra comprimida.</i></p>";
}

// Recalques da sapata corrida e do radier: o maior, o de cada pilar e o pior par.
static QString sinkingHtml(const model::StructuralModel& m, const foundations::Layout& plan, const foundations::FootingDesign& d) {
    QStringList each;
    for (std::size_t i = 0; i < plan.pillars.size() && i < d.sunk.size(); ++i)
        each << QString::fromStdString(m.elementName(plan.pillars[i].column)) + " " + places(d.sunk[i] * 1000, 1);
    QString out = "<p><b>Recalque</b> — até " + places(d.settlement * 1000, 1) + " mm, com kv = " + number(std::round(d.subgrade / 1000)) + " kN/m³" +
                  (d.guessed ? " (estimado)" : "") + ". Em mm: " + each.join(", ") + ".";
    if (d.apart > 0) {
        const double ratio = d.difference / d.apart;
        const QString text = ratio > 1e-6 ? "1/" + QString::number(static_cast<int>(std::floor(1 / ratio))) : QString("0");
        out += "<br>Diferencial: " + (ratio > foundations::kCrackingDistortion ? "<b style='color:#c81e1e'>" + text + "</b>" : text) + " entre " +
               QString::fromStdString(m.elementName(d.pair[0])) + " e " + QString::fromStdString(m.elementName(d.pair[1])) + " (" + places(d.difference * 1000, 1) +
               " mm em " + places(d.apart, 2) + " m). Referência usual: até 1/500 para não fissurar paredes e 1/150 para não danificar a estrutura.";
    }
    return out + "</p>";
}

static QString soilHtml(const model::Footing& f, const foundations::FootingDesign& d) {
    const auto kn = [](double v, int n = 1) { return places(v / 1000, n); };
    const QString own = f.kind == model::FootingKind::Raft ? "do radier" : "da sapata";
    QString out = "<p><b>Solo</b> — peso " + own + " " + kn(d.self) + " kN e do aterro " + kn(d.backfill) + " kN";
    if (f.added > 0) out += f.kind == model::FootingKind::Raft ? ", mais " + kn(f.added) + " kN/m² na área toda" : ", mais " + kn(f.added) + " kN/m no eixo";
    return out + ". Pior combinação: " + QString::fromStdString(d.soilCase).toHtmlEscaped() + ", N = " + kn(d.n) + " kN na base.<br>Tensão máxima <b>" + kn(d.peak, 0) +
           " kPa</b> (admissível " + kn(f.soil, 0) + "), mínima " + kn(d.lowest, 0) + " kPa. Área comprimida: " + places(100 * d.share, 0) +
           "% em serviço (mínimo 67%) e " + places(100 * d.shareUltimate, 0) + "% com as cargas de cálculo (mínimo 50%).<br>Deslizamento: " +
           (f.friction <= 0  ? QString("não verificado.")
            : d.sliding <= 0 ? QString("sem força horizontal.")
                             : "segurança " + places(std::min(d.sliding, 99.0), 2) + " (mínima 1,5).") + "</p>";
}

static QString raftReportHtml(const model::StructuralModel& m, const model::Footing& f, const foundations::FootingDesign& d) {
    const auto text = [](const std::string& s) { return QString::fromStdString(s).toHtmlEscaped(); };
    const auto& raft = *d.raft;
    const auto plan = foundations::layoutOf(m, f);
    QString out = QString(" — radier de %1 × %2 cm, h = %3 cm, sob %4, fck %5 MPa, cobrimento %6 cm</p>")
                      .arg(places(f.a * 100, 0), places(f.b * 100, 0), places(f.h * 100, 0), foundationColumns(m, f), places(d.fck / 1e6, 0), places(f.cover * 100, 1));
    for (const auto& s : d.failures) out += "<p><b style='color:#c81e1e'>" + text(s) + "</b></p>";
    out += soilHtml(f, d) + sinkingHtml(m, plan, d);
    if (!raft.mesh[0][0].bars) {
        for (const auto& s : d.notes) out += "<p><i>" + text(s) + "</i></p>";
        return out;
    }
    out += "<table cellspacing='0'>" + row({"Barras", "Md (kN·m/m)", "As (cm²/m)", "Solução (c/ em cm)"}, "th");
    for (std::size_t face = 0; face < 2; ++face)
        for (std::size_t way = 0; way < 2; ++way) {
            const auto& mesh = raft.mesh[face][way];
            std::map<double, int> extra;
            double mass = mesh.mass;
            for (const auto& p : raft.patches)
                if (p.face == static_cast<int>(face) && p.way == static_cast<int>(way)) extra[p.diameter] += p.bars, mass += p.mass;
            QStringList more;
            for (const auto& [diameter, count] : extra) more << QString::fromUtf8("%1 φ%2").arg(count).arg(number(std::round(diameter * 1e4) / 10));
            out += row({QString(face ? "Cima" : "Baixo") + (way ? ", Y" : ", X"), places(mesh.md / 1000, 1), places(mesh.required * 1e4, 2),
                        "<b>" + QString::number(mesh.bars) + " " + meshChoice(mesh) + (more.isEmpty() ? QString() : " + " + more.join(" + ")) + "</b><br>" + places(mass, 0) + " kg"});
        }
    out += "</table><p><i>Placa sobre molas (Winkler), sem tração no solo. Momentos de cálculo com a torção (Wood e Armer), na média de uma faixa de "
           "3h. A malha vai de ponta a ponta, com as pontas dobradas fechando a borda; onde ela não basta, entra uma barra a mais em cada vão. Mínimo: "
           "0,67·ρmín nas malhas (" + places(raft.mesh[0][0].minimum * 1e4, 2) + " cm²/m) e ρmín sob os pilares.</i></p>";
    out += "<table cellspacing='0'>" + row({"Punção", "Força (kN)", "Na face (MPa)", "A 2d (MPa)", "Conectores"}, "th");
    for (std::size_t i = 0; i < raft.columns.size(); ++i) {
        const auto& r = raft.columns[i].result;
        const auto pair = [&](double a, double b) {
            const QString t = places(a / 1e6, 2) + " / " + places(b / 1e6, 2);
            return a > b * (1 + 1e-9) ? "<b style='color:#c81e1e'>" + t + "</b>" : t;
        };
        const char* where[] = {"interno", "borda", "canto"};
        out += row({QString::fromStdString(m.elementName(plan.pillars[i].column)) + " (" + where[static_cast<int>(r.place)] + ")", places(r.force / 1000, 0), pair(r.tauFace, r.limitFace),
                    r.studs.layers ? places(r.tau / 1e6, 2) + " &gt; " + places(r.plain / 1e6, 2) + ", com conectores " + pair(r.tau, r.tauStuds) : pair(r.tau, r.plain),
                    r.studs.layers ? QString::fromUtf8("%1 φ%2 em %3 linhas").arg(r.studs.count()).arg(number(r.studs.diameter * 1000)).arg(r.studs.layers) : QString("não precisa")});
    }
    out += "</table><p><i>τSd / τRd, pela NBR 6118:2023, 19.5. A pressão do solo dentro do contorno, menos o peso do radier, alivia a força. Com esse alívio, contornos mais perto "
           "que 2d também são verificados, com a resistência aumentada em 2d/a (Eurocode 2, 6.4.4), e vale o pior; τSd sai no valor equivalente a 2d.</i></p>";
    out += "<p><b>Cortante</b> de lado a lado, a d da face dos pilares: " + places(raft.shear / 1000, 0) + " kN/m (limite sem estribos " + places(raft.shearLimit / 1000, 0) +
           "), em " + text(raft.shearCase) + ".<br><b>Ancoragem</b> dos arranques φ" + number(d.starter * 1000) + ": " + places(d.anchorage * 100, 1) + " cm, na altura de " +
           places(d.reach * 100, 1) + " cm.</p>";
    out += "<p>Concreto " + places(d.volume, 2) + " m³, aço " + places(d.steelMass, 0) + " kg (" + places(d.steelMass / d.volume, 0) + " kg/m³)" +
           (raft.studMass > 0 ? ", conectores " + places(raft.studMass, 1) + " kg" : QString()) + ". Prever apoios (caranguejos) para a armadura de cima.</p>";
    out += startersHtml(m, d);
    for (const auto& s : d.notes) out += "<p><i>" + text(s) + "</i></p>";
    return out;
}

QString footingReportHtml(const model::StructuralModel& m, const model::Footing& f,
                          const foundations::FootingDesign& d, bool soil) {
    const bool linked = f.kind == model::FootingKind::Boundary || f.kind == model::FootingKind::Combined;
    QString out = QString("<p><b>%1</b>").arg(QString::fromStdString(foundations::nameOf(f)));
    if (!d.errors.empty()) {
        for (const auto& e : d.errors) out += ": <span style='color:#c81e1e'>" + QString::fromStdString(e) + "</span>";
        return out + "</p>";
    }
    if (f.kind == model::FootingKind::PileCap) return out + capReportHtml(m, f, d) + startersHtml(m, d);
    if (d.raft) return out + raftReportHtml(m, f, d);
    const bool strip = f.kind == model::FootingKind::Strip;
    const auto kn = [](double v, int n = 1) { return places(v / 1000, n); };
    const auto text = [](const std::string& s) { return QString::fromStdString(s).toHtmlEscaped(); };
    out += QString(" — %1 × %2 cm, h = %3 cm, sob %4 (%5 × %6 cm), fck %7 MPa, cobrimento %8 cm</p>")
               .arg(places(f.a * 100, 0), places(f.b * 100, 0), places(f.h * 100, 0),
                    strip ? foundationColumns(m, f) : QString::fromStdString(m.elementName(d.column)), places(d.ap * 100, 0), places(d.bp * 100, 0),
                    places(d.fck / 1e6, 0), places(f.cover * 100, 1));
    if (f.sloped && d.edge > 0 && d.edge < f.h - 1e-6)
        out += "<p>Face de cima inclinada: " + places(f.h * 100, 0) + " cm junto do pilar e " + places(d.edge * 100, 0) + " cm na borda, com mesa de 5 cm em "
               "volta do pilar. " + places(d.volume, 2) + " m³, contra " + places(f.a * f.b * f.h, 2) + " m³ com altura constante.</p>";
    for (const auto& s : d.failures) out += "<p><b style='color:#c81e1e'>" + text(s) + "</b></p>";
    if (strip) out += soilHtml(f, d) + sinkingHtml(m, foundations::layoutOf(m, f), d);
    else out += "<p><b>Solo</b> — peso da sapata " + kn(d.self) + " kN e do aterro " + kn(d.backfill) +
           " kN. Pior combinação: " + text(d.soilCase) + ", N = " + kn(d.n) + " kN na base, excentricidades " +
           places(d.ex * 100, 1) + " cm em X e " + places(d.ey * 100, 1) + " cm em Y.<br>Tensão máxima <b>" +
           kn(d.peak, 0) + " kPa</b> (admissível " + kn(f.soil, 0) + "), mínima " + kn(d.lowest, 0) +
           " kPa. Área comprimida: " + places(100 * d.share, 0) + "% em serviço (mínimo 67%) e " +
           places(100 * d.shareUltimate, 0) + "% com as cargas de cálculo (mínimo 50%).<br>Deslizamento: " +
           (f.friction <= 0      ? QString("não verificado.")
            : d.sliding <= 0     ? QString("sem força horizontal.")
                                 : "segurança " + places(std::min(d.sliding, 99.0), 2) + " (mínima 1,5).") + "</p>";
    if (linked || strip) {
        const bool strap = f.kind == model::FootingKind::Boundary;
        const QString other = QString::fromStdString(m.elementName(d.partner));
        if (strip)
            out += "<p><b>Sapata corrida com viga de rigidez</b> — viga de " + places(f.beamWidth * 100, 0) + " × " + places(f.beamHeight * 100, 0) +
                   " cm sobre molas (Winkler), sem tração no solo; a tensão acompanha o recalque ao longo dela.";
        else out += "<p><b>" + QString(strap ? "Sapata de divisa com viga de equilíbrio" : "Sapata associada com viga de rigidez") + "</b> — viga de " +
               places(f.beamWidth * 100, 0) + " × " + places(f.beamHeight * 100, 0) + " cm até " + other + ".";
        if (strap)
            out += " A sapata recebe " + kn(d.reaction) + " kN, " + kn(d.lift) + " kN a mais que o pilar, e " + other + " é aliviado do mesmo tanto.";
        else if (!strip)
            out += " O centro fica a " + places(f.shift * 100, 0) + " cm do pilar do nó, na resultante das cargas.";
        out += "</p>";
        if (d.beam && d.beam->errors.empty()) {
            const auto& b = *d.beam;
            double top = 0, bottom = 0, shear = 0, asTop = 0, asBottom = 0;
            for (const auto& s : b.stations) {
                top = std::max(top, -s.mdMin), bottom = std::max(bottom, s.mdMax), shear = std::max(shear, std::abs(s.vd));
                asTop = std::max(asTop, s.steelTop), asBottom = std::max(asBottom, s.steelBottom);
            }
            out += "<p><b>Viga</b> — Md em cima " + kn(top) + " kN·m, embaixo " + kn(bottom) + " kN·m; Vd " + kn(shear) + " kN.<br>As em cima " +
                   places(asTop * 1e4, 2) + " cm², embaixo " + places(asBottom * 1e4, 2) + " cm². Momento até " + places(100 * b.momentRatio, 0) +
                   "% e cortante até " + places(100 * b.shearRatio, 0) + "% do permitido.<br>";
            for (const auto& position : b.positions)
                out += QString::fromUtf8("N%1: %2 φ%3, c = %4 cm (%5)<br>").arg(position.number).arg(position.quantity)
                           .arg(number(std::round(position.diameter * 1e4) / 10), places(position.length * 100, 0),
                                position.face == concrete::Face::Top ? "em cima" : position.face == concrete::Face::Bottom ? "embaixo" : "pele");
            QStringList zones;
            for (const auto& z : b.zones) zones << places(z.x0, 2) + " a " + places(z.x1, 2) + " m c/ " + number(std::round(z.spacing * 1000) / 10);
            out += QString::fromUtf8("Estribos φ%1, %2 ramos: ").arg(number(std::round(b.phiStirrup * 1e4) / 10)).arg(b.legs) + zones.join("; ") + ".</p>";
        }
    } else if (f.subgrade > 0 && !soil)
        out += "<p><b>Recalque</b> — estimado em " + places(d.settlement * 1000, 1) + " mm (" + text(d.settlementCase) +
               "), com kv = " + number(std::round(f.subgrade / 1000)) + " kN/m³. Só informativo: o solo está ignorado "
               "em Considerações, e o prédio foi calculado com apoio que não cede.</p>";
    else if (f.subgrade > 0)
        out += "<p><b>Recalque</b> — " + places(d.settlement * 1000, 1) + " mm em " + text(d.settlementCase) +
               ", com kv = " + number(std::round(f.subgrade / 1000)) + " kN/m³: carga do pilar / (kv · área). O apoio é "
               "uma mola de " + places(f.subgrade * f.a * f.b / 1e6, 0) + " MN/m na vertical, e o giro da base também "
               "cede onde o apoio é engastado.</p>";
    else
        out += "<p><b>Recalque</b> — não calculado: apoio considerado indeslocável (sem coeficiente de reação do "
               "solo).</p>";
    out += "<p><b>Altura</b> — rígida se h ≥ " + places(d.rigidity * 100, 1) + " cm; ancoragem dos arranques φ" +
           number(d.starter * 1000) + ": " + places(d.anchorage * 100, 1) + " cm, na altura útil de " +
           places((linked || strip ? f.beamHeight - f.cover - 0.02 : std::min(d.steel[0].d, d.steel[1].d)) * 100, 1) + " cm.</p>";
    out += "<p><b>Diagonal comprimida</b> no contorno do pilar: τSd = " + places(d.tau / 1e6, 2) + " MPa (" +
           places(d.tauAxial / 1e6, 2) + " da força normal) " + (d.tau <= d.tauLimit ? "≤" : ">") + " τRd2 = " +
           places(d.tauLimit / 1e6, 2) + " MPa. " + text(d.tauCase) + ".</p>";
    // Em pé: cabe no painel estreito da janela e na largura do memorial.
    const auto both = [&](const QString& label, const std::function<QString(const foundations::Direction&)>& cell) {
        return row({label, cell(d.steel[0]), cell(d.steel[1])});
    };
    using Bars = foundations::Direction;
    out += "<table cellspacing='0'>" + row({"Armadura", "Paralelas a X", "Paralelas a Y"}, "th");
    out += both("Balanço até S1 (cm)", [](const Bars& s) { return places(s.arm * 100, 1); });
    out += both("Md em S1 (kN·m)", [&](const Bars& s) { return kn(s.md); });
    out += both("Altura útil d (cm)", [](const Bars& s) { return places(s.d * 100, 1); });
    out += both("As necessária (cm²)", [](const Bars& s) { return places(s.required * 1e4, 2); });
    out += both("As mínima (cm²)", [](const Bars& s) { return places(s.minimum * 1e4, 2); });
    out += both("<b>Solução</b> (c/ em cm)", [](const Bars& s) {
        return s.bars ? "<b>" + footingSteelChoice(s) + "</b>" : QString("—");
    });
    out += both("As adotada (cm²)", [](const Bars& s) { return places(s.provided * 1e4, 2); });
    out += both("Cada barra, com ganchos (m)", [](const Bars& s) { return places(s.length, 2); });
    out += both("Massa (kg)", [](const Bars& s) { return places(s.mass, 1); });
    if (linked || strip)
        out += "</table><p><i>A aba trabalha em balanço a partir da viga: S1 fica a 0,15 da largura dela para dentro da face, "
               "e As = Md / (0,85·d·fyd). Na direção da viga vai a armadura de distribuição, um quinto da principal.</i></p>";
    else
        out += "</table><p><i>S1 fica a 0,15 do lado do pilar para dentro da face; As = Md / (0,85·d·fyd), CA-50. O mínimo "
           "é o das lajes armadas em duas direções (0,67·ρmín), pois a norma não fixa um para sapatas.</i></p>";
    out += startersHtml(m, d);
    for (const auto& s : d.notes) out += "<p><i>" + text(s) + "</i></p>";
    return out;
}

QString money(double value) {
    QString text = QString::number(std::abs(value), 'f', 2).replace('.', ',');
    for (int i = static_cast<int>(text.size()) - 6; i > 0; i -= 3) text.insert(i, '.');
    return (value <= -0.005 ? "−" : "") + text;
}

QString steelName(double diameter, int grade) {
    return QString::fromUtf8("φ") + number(std::round(diameter * 1e4) / 10) + QString(" CA-%1").arg(grade / 10);
}

namespace {
const char* const kPriceLink = "<a href='precos'>informar</a>";
QString metres(int centimetres) { return number(centimetres / 100.0); }

QString marksText(const std::vector<std::string>& marks, bool all) {
    QStringList out;
    const std::size_t most = all ? marks.size() : 8;
    for (std::size_t i = 0; i < std::min(most, marks.size()); ++i) out << QString::fromStdString(marks[i]).toHtmlEscaped();
    if (marks.size() > most) out << QString("e mais %1").arg(marks.size() - most);
    return out.join("; ");
}
}

QString shopHtml(const metal::Shop& shop, double stock) {
    if (shop.empty()) return {};
    const auto fixed = [](double v, int places) { return QString::number(v, 'f', places).replace('.', ','); };
    const auto text = [](const std::string& s) { return QString::fromStdString(s).toHtmlEscaped(); };
    const auto lengths = [](const std::vector<int>& list) {
        QStringList out;
        for (int v : list) out << QString::number(v);
        return out.join(" + ");
    };
    QString out = "<h2>Perfis de aço</h2><p>Barra comercial de <b>" + number(stock) + " m</b>; W, I e U laminados, de 12 m. <a href='precos'>Mudar</a></p>";
    out += "<h3>O que comprar</h3><table cellspacing='0'>" + row({"Perfil", "Barras inteiras", "Barra (m)", "Na obra (kg)", "Comprado (kg)", "Sobra (%)"}, "th");
    double net = 0, bought = 0;
    for (const auto& c : shop.cuts) {
        out += row({text(c.profile), "<b>" + QString::number(c.plan.bars) + "</b>", number(c.stock / 1000.0), fixed(c.net, 1), fixed(c.bought, 1), fixed(c.bought > 0 ? 100 * (1 - c.net / c.bought) : 0, 1)});
        net += c.net, bought += c.bought;
    }
    out += row({"<b>Total</b>", "", "", "<b>" + fixed(net, 1) + "</b>", "<b>" + fixed(bought, 1) + "</b>", fixed(bought > 0 ? 100 * (1 - net / bought) : 0, 1)}) + "</table>";
    for (const auto& t : shop.trusses) {
        out += QString("<h3>Tesoura %1: %2 igual(is)</h3><p>%3. Vão de %4 m, %5 kg cada, sem as chapas.</p>").arg(text(t.mark)).arg(t.count).arg(marksText(t.places, false), fixed(t.span, 2), fixed(t.mass, 1));
        out += "<table cellspacing='0'>" + row({"Pos.", "Perfil", "Comprimento (mm)", "Por tesoura", "Total", "Pontas e emendas"}, "th");
        for (const auto& p : t.pieces) out += row({text(p.mark), text(p.profile), QString::number(p.length), QString::number(p.each), QString::number(p.total), text(p.ends) + (!p.ends.empty() && !p.segments.empty() ? "; " : "") + lengths(p.segments)});
        out += "</table>";
    }
    if (!shop.loose.empty()) {
        out += "<h3>Peças soltas</h3><table cellspacing='0'>" + row({"Marca", "Perfil", "Comprimento (mm)", "Quantidade", "Massa (kg)"}, "th");
        for (const auto& p : shop.loose) out += row({text(p.mark), text(p.profile), QString::number(p.length), QString::number(p.total), fixed(p.mass * p.total, 1)});
        out += "</table>";
    }
    for (const auto& c : shop.cuts) {
        out += "<h3>" + text(c.profile) + QString(": %1 barra(s) de ").arg(c.plan.bars) + number(c.stock / 1000.0) + " m</h3><table cellspacing='0'>" + row({"Barras", "Cortes em cada uma (mm)", "Sobra (mm)"}, "th");
        for (const auto& p : c.plan.patterns) {
            QStringList list;
            for (const auto& cut : p.cuts) list << (cut.quantity > 1 ? QString::number(cut.quantity) + QString::fromUtf8(" × ") : QString()) + QString::number(cut.length);
            out += row({QString::number(p.times), list.join(" + "), QString::number(p.left)});
        }
        out += "</table>";
    }
    for (const auto& note : shop.notes) out += "<p>" + text(note) + "</p>";
    return out + QString("<p><i>Com %1 mm perdidos em cada corte. Só entra o aço que foi verificado e passa.</i></p>").arg(metal::kSaw);
}

QString cuttingHtml(const std::vector<concrete::CutGroup>& cuts, const concrete::Purchase& purchase, bool links) {
    if (cuts.empty())
        return "<p>Nenhuma armadura para cortar: detalhe as vigas e os pilares (D), crie as lajes (L) e calcule (F5).</p>";
    const auto fixed = [](double v, int places) { return QString::number(v, 'f', places).replace('.', ','); };
    QString out = "<p>Barra comercial de <b>" + number(purchase.stock) + " m</b>; sobra de " +
                  number(purchase.useful * 100) + " cm ou mais conta como aproveitável." +
                  (links ? " <a href='precos'>Mudar</a>" : "") + "</p>";
    out += "<h3>O que comprar</h3><table cellspacing='0'>" +
           row({"Aço", "Barras inteiras", "Massa (kg)", "Sobra aproveitável (m)", "Perda (m)", "Perda (%)"}, "th");
    const int useful = static_cast<int>(std::lround(purchase.useful * 100));
    double bought = 0, waste = 0, reusable = 0, total = 0;
    int bars = 0;
    for (const auto& g : cuts) {
        double kept = 0, lost = 0;
        for (const auto& p : g.plan.patterns) (p.left >= useful && p.left > 0 ? kept : lost) += p.times * p.left / 100.0;
        const double all = g.plan.bars * purchase.stock;
        const double per = concrete::barMass(g.diameter);
        out += row({steelName(g.diameter, g.grade), "<b>" + QString::number(g.plan.bars) + "</b>", fixed(g.boughtMass, 1),
                    fixed(kept, 2), fixed(lost, 2), fixed(all > 0 ? 100 * lost / all : 0, 1)});
        bars += g.plan.bars, bought += g.boughtMass, waste += lost * per, reusable += kept * per, total += all * per;
    }
    out += row({"<b>Total</b>", "<b>" + QString::number(bars) + "</b>", "<b>" + fixed(bought, 1) + "</b>",
                fixed(reusable, 1) + " kg", fixed(waste, 1) + " kg", fixed(total > 0 ? 100 * waste / total : 0, 1)});
    out += "</table>";
    int spliced = 0;
    for (const auto& g : cuts) {
        spliced += g.spliced;
        out += "<h3>" + steelName(g.diameter, g.grade) + QString(": %1 barra(s) de ").arg(g.plan.bars) +
               number(purchase.stock) + " m</h3>";
        out += g.plan.proven() ? QString("<p>É o mínimo possível para esta lista.</p>")
                               : QString("<p>No máximo %1 barra(s) acima do mínimo possível.</p>")
                                     .arg(g.plan.bars - g.plan.bound);
        for (const auto* lines : {&g.bars, &g.stirrups}) {
            if (lines->empty()) continue;
            out += QString("<b>%1</b><table cellspacing='0'>").arg(lines == &g.bars ? "Barras" : "Estribos e ganchos") +
                   row({"Comprimento (m)", "Quantidade", "Onde"}, "th");
            for (const auto& line : *lines)
                out += row({metres(line.length), QString::number(line.quantity), marksText(line.marks, false)});
            out += "</table>";
        }
        out += "<b>Como cortar</b><table cellspacing='0'>" + row({"Barras", "Cortes em cada uma (m)", "Sobra (m)"}, "th");
        for (const auto& p : g.plan.patterns) {
            QStringList list;
            for (const auto& cut : p.cuts)
                list << (cut.quantity > 1 ? QString::number(cut.quantity) + QString::fromUtf8(" × ") : QString()) +
                            metres(cut.length);
            out += row({QString::number(p.times), list.join(" + "),
                        p.left >= useful && p.left > 0 ? "<b>" + metres(p.left) + "</b>" : metres(p.left)});
        }
        out += "</table>";
    }
    if (spliced)
        out += QString("<p><b>%1 barra(s) são maiores que a comercial:</b> entram como barras inteiras mais um resto, com "
                       "traspasse de 2 vezes a ancoragem básica (todas emendadas na mesma seção). O lugar das emendas é "
                       "decisão do projetista: longe do momento máximo e, de preferência, alternadas.</p>").arg(spliced);
    out += "<p><i>Medidas de corte arredondadas para o centímetro de cima, sem descontar a espessura do corte. Só entra o aço "
           "das peças que atendem. Estribos de até 10 mm também se compram em rolo: aí não há sobra de ponta.</i></p>";
    return out;
}

QString takeoffHtml(const model::StructuralModel& model, const concrete::Takeoff& t, const concrete::Purchase& purchase,
                    const std::vector<concrete::CutGroup>& cuts, bool links) {
    const auto fixed = [](double v, int places) { return QString::number(v, 'f', places).replace('.', ','); };
    // Cada detalhamento pelos nomes das suas barras: "V1, V2; P3".
    const auto names = [&](const std::vector<int>& ids) {
        QStringList out;
        for (int id : ids)
            out << QString::fromStdString(model.elementNames(model.details().at(id).elements));
        return out.join("; ");
    };
    if (model.elements().empty() && model.works().empty()) return "<p>Desenhe a estrutura para ver o quantitativo.</p>";
    double cost = 0;
    int missing = 0;
    const auto priced = [&](const std::optional<double>& value) {
        if (!value) {
            ++missing;
            return QString("—");
        }
        cost += *value;
        return money(*value);
    };
    // O preço é um atalho para a janela em que ele se informa.
    const auto price = [&](const auto& list, const auto& key, const char* unit) {
        const auto found = list.find(key);
        const QString text = found == list.end() ? QString() : money(found->second) + unit;
        if (!links) return text.isEmpty() ? QString("—") : text;
        return text.isEmpty() ? QString(kPriceLink) : "<a href='precos'>" + text + "</a>";
    };

    QString out = "<h3>Volume por material</h3><table cellspacing='0'>";
    out += row({"Material", "Barras", "Volume (m³)", "Massa (t)", "Preço (R$)", "Custo (R$)"}, "th");
    for (const auto& item : t.materials)
        out += row({QString::fromStdString(item.name).toHtmlEscaped(),
                    QString::number(item.bars) + (item.slabs ? QString(" (+ %1 laje(s))").arg(item.slabs) : QString()) +
                        (item.footings ? QString(" (+ %1 sapata(s))").arg(item.footings) : QString()) +
                        (item.stairs ? QString(" (+ %1 escada(s))").arg(item.stairs) : QString()) +
                        (item.works ? QString(" (+ %1 muro(s), reservatório(s) ou consolo(s))").arg(item.works) : QString()),
                    fixed(item.volume, 3), item.mass > 0 ? fixed(item.mass / 1000, 2) : QString("—"),
                    price(purchase.materials, item.name, concrete::pricedByVolume(model, item.material) ? " /m³" : " /kg"),
                    priced(concrete::materialCost(model, item, purchase))});
    out += row({"<b>Total</b>", "", "<b>" + fixed(t.volume, 3) + "</b>", ""});
    out += "</table>";
    if (!t.supplies.empty()) {
        out += "<h3>Treliças e enchimento das lajes</h3><table cellspacing='0'>" + row({"Item", "Quantidade", "Massa (kg)", "Preço (R$)", "Custo (R$)"}, "th");
        for (const auto& item : t.supplies)
            out += row({QString::fromStdString(item.name), fixed(item.quantity, item.unit == "m" ? 1 : 2) + " " + QString::fromStdString(item.unit), fixed(item.mass, 1),
                        price(purchase.materials, item.name, item.unit == "m" ? " /m" : " /m³"), priced(concrete::supplyCost(item, purchase))});
        out += "</table>";
    }

    if (!t.profiles.empty()) {
        out += "<h3>Perfis de aço</h3><table cellspacing='0'>" + row({"Perfil", "Aço", "Barras", "Comprimento (m)", "kg/m", "Massa (kg)"}, "th");
        double mass = 0;
        for (const auto& p : t.profiles)
            mass += p.mass, out += row({QString::fromStdString(p.name).toHtmlEscaped(), QString::fromStdString(p.material).toHtmlEscaped(), QString::number(p.bars), fixed(p.length, 1), fixed(p.length > 0 ? p.mass / p.length : 0, 1), fixed(p.mass, 1)});
        out += row({"<b>Total</b>", "", "", "", "", "<b>" + fixed(mass, 1) + "</b>"}) + "</table><p><i>Comprimento entre nós, sem as ligações nem perdas de corte. O preço é o do material, por quilo, e já está na primeira tabela.</i></p>";
    }
    if (!t.connections.empty()) {
        out += "<h3>Ligações metálicas</h3><table cellspacing='0'>" + row({"Item", "Quantidade", "Massa (kg)", "Preço (R$)", "Custo (R$)"}, "th");
        for (const auto& item : t.connections)
            out += row({QString::fromStdString(item.name).toHtmlEscaped(), fixed(item.quantity, item.unit == "un" ? 0 : 1) + " " + QString::fromStdString(item.unit), fixed(item.mass, 1), price(purchase.materials, item.name, item.unit == "un" ? " /un" : " /kg"), priced(concrete::supplyCost(item, purchase))});
        out += "</table>";
    }
    if (!t.jointsFailing.empty()) {
        QStringList list;
        for (const auto& name : t.jointsFailing) list << QString::fromStdString(name);
        out += "<p><b style='color:#c81e1e'>Ligações que não atendem, não somadas: " + list.join(", ") + ".</b></p>";
    }
    out += "<h3>Aço das armaduras, por bitola</h3>";
    if (t.steel.empty()) {
        out += "<p>Nenhuma armadura somada: detalhe as vigas e os pilares (D), crie as lajes (L) e calcule (F5).</p>";
    } else {
        out += "<table cellspacing='0'>" + row({"Bitola", "Comprimento total (m)", "Massa (kg)",
                                               "Barras de " + number(purchase.stock) + " m", "Massa a comprar (kg)",
                                               "Preço (R$)", "Custo (R$)"}, "th");
        double bought = 0;
        int bars = 0;
        for (const auto& item : t.steel) {
            const auto group = std::find_if(cuts.begin(), cuts.end(), [&](const concrete::CutGroup& g) {
                return concrete::steelKey(g.diameter, g.grade) == concrete::steelKey(item.diameter, item.grade);
            });
            const bool known = group != cuts.end();
            const double mass = known ? group->boughtMass : item.mass;
            bought += mass, bars += known ? group->plan.bars : 0;
            out += row({steelName(item.diameter, item.grade), fixed(item.length, 1), fixed(item.mass, 1),
                        known ? QString::number(group->plan.bars) : QString("—"),
                        known ? fixed(mass, 1) : QString("—"),
                        price(purchase.steel, concrete::steelKey(item.diameter, item.grade), " /kg"),
                        priced(concrete::steelCost(item.diameter, item.grade, mass, purchase))});
        }
        out += row({"<b>Total de aço</b>", fixed(t.steelLength, 1), "<b>" + fixed(t.steelMass, 1) + " kg</b>",
                    bars ? QString::number(bars) : QString("—"), "<b>" + fixed(bought, 1) + " kg</b>", "", ""});
        out += "</table>";
    }
    out += cost > 0 || !missing ? "<p><b>Custo dos materiais: R$ " + money(cost) + "</b>" +
                                      (missing ? QString(", sem contar %1 item(ns) sem preço").arg(missing) : QString()) +
                                      ". O aço é o das barras inteiras, com as sobras. Aqui não entram mão de obra, fôrma nem alvenaria" +
                                      QString(links ? ": elas estão no pré-orçamento e na <a href='lista'>lista de materiais e custos (Excel ou PDF)</a>.</p>" : ".</p>")
                                : "<p>Informe os preços para ver o custo" +
                                      QString(links ? ": <a href='precos'>preços e barra comercial</a>.</p>" : ".</p>");

    QStringList notes;
    if (!t.counted.empty()) notes << "Aço somado de: " + names(t.counted) + " (inclui estribos, porta-estribos e ganchos).";
    if (!t.failing.empty()) notes << "<b style='color:#c81e1e'>Não atende, aço NÃO somado: " + names(t.failing) + ".</b>";
    if (!t.pending.empty()) notes << "<b>Calcule (F5) para somar o aço de: " + names(t.pending) + ".</b>";
    if (t.undetailedBeams) notes << QString("<b>Barras horizontais sem detalhamento (sem aço aqui): %1.</b>").arg(t.undetailedBeams);
    if (t.columns)
        notes << QString("<b>Pilares e barras inclinadas sem detalhamento (sem aço aqui): %1.</b>").arg(t.columns);
    if (t.slabVolume > 0)
        notes << "Lajes: " + fixed(t.slabVolume, 3) + " m³ e " + fixed(t.slabSteelMass, 1) +
                     " kg de aço, já somados nos totais.";
    if (!t.slabsFailing.empty()) {
        QStringList list;
        for (int id : t.slabsFailing) list << QString("L%1").arg(id);
        notes << "<b style='color:#c81e1e'>Não atende, aço NÃO somado: " + list.join(", ") + ".</b>";
    }
    if (t.footingVolume > 0)
        notes << "Fundações: " + fixed(t.footingVolume, 3) + " m³ e " + fixed(t.footingSteelMass, 1) +
                     " kg de aço, com os arranques dos pilares detalhados, já somados nos totais. Sem lastro.";
    if (!t.footingsFailing.empty()) {
        QStringList list;
        for (int id : t.footingsFailing) list << QString("fundação %1").arg(id);
        notes << "<b style='color:#c81e1e'>Não atende ou falta calcular, aço NÃO somado: " + list.join(", ") + ".</b>";
    }
    if (t.stairVolume > 0)
        notes << "Escadas: " + fixed(t.stairVolume, 3) + " m³ (com os degraus) e " + fixed(t.stairSteelMass, 1) +
                     " kg de aço, já somados nos totais.";
    if (!t.stairsFailing.empty()) {
        QStringList list;
        for (int id : t.stairsFailing) list << QString("ESC%1").arg(id);
        notes << "<b style='color:#c81e1e'>Não atende, aço NÃO somado: " + list.join(", ") + ".</b>";
    }
    if (t.workVolume > 0)
        notes << "Muros, reservatórios e consolos: " + fixed(t.workVolume, 3) + " m³ e " + fixed(t.workSteelMass, 1) + " kg de aço, já somados nos totais.";
    if (!t.worksFailing.empty()) {
        QStringList list;
        for (const auto& name : t.worksFailing) list << QString::fromStdString(name);
        notes << "<b style='color:#c81e1e'>Não atende, aço NÃO somado: " + list.join(", ") + ".</b>";
    }
    if (t.incomplete) notes << QString("<b>Barras sem material ou seção, fora do volume: %1.</b>").arg(t.incomplete);
    if (!t.otherConcrete.empty())
        notes << "<b>" + names(t.otherConcrete) + ": o fck usado no detalhamento é diferente do material das barras.</b>";
    notes << "Concreto sem perdas; o plano de corte do aço está em \"Corte do aço\". Volume pelo comprimento entre nós (os encontros contam em cada barra), "
             "sem descontar o aço.";
    for (const auto& note : notes) out += "<p><i>" + note + "</i></p>";
    return out;
}

QString spatialResultsHtml(const model::StructuralModel& model, const solver::Results3d& r) {
    const auto kilo = [](double v) { return number(units::toKilo(v)); };
    QString html = "<p>Análise 3D: <b>" + analysisName(r.type) + "</b></p>";
    if (r.type == solver::AnalysisType::Buckling && !r.modes.empty()) {
        html += "<b>Cargas críticas de flambagem</b><table>" +
                row({"Modo", "Fator λ (carga crítica = λ × cargas atuais)"}, "th");
        for (std::size_t i = 0; i < r.modes.size(); ++i)
            html += row({QString::number(i + 1), number(r.modes[i].factor)});
        html += "</table>";
        if (r.modes.front().factor < 1)
            html += "<p style='color:#b02020'><b>λ menor que 1: as cargas atuais já passam da carga crítica.</b></p>";
        html += "<br><b>Barras comprimidas, no 1º modo</b><table>" +
                row({"Barra", "N atual (kN)", "N crítico (kN)", "Comprimento de flambagem (m)", "K"}, "th");
        for (const auto& item : r.compressed)
            html += row({bar(model, item.element), kilo(item.axial), kilo(item.critical),
                         number(item.effectiveLength), number(item.k)});
        html += "</table><p>K é o comprimento de flambagem (no plano de menor inércia) dividido pelo comprimento da "
                "barra. Em barras pouco comprimidas, K sai alto e não serve para dimensionar. Os esforços e "
                "deslocamentos abaixo são os da análise linear.</p>";
    }
    for (const auto& note : r.notes) html += "<p>" + QString::fromStdString(note).toHtmlEscaped() + "</p>";
    if (r.selfWeight > 0) html += "<p>Peso próprio incluído: " + kilo(r.selfWeight) + " kN.</p>";
    html += "<br>" + checksHtml(model, r);
    if (r.firstOrder) {
        double moment = 0, sway = 0;
        for (const auto& member : r.members)
            for (auto effort : {solver::Effort::MomentY, solver::Effort::MomentZ}) {
                const auto& span = member.effort[static_cast<std::size_t>(effort)];
                moment = std::max({moment, std::abs(span.max), std::abs(span.min)});
            }
        for (const auto& d : r.displacements) sway = std::max(sway, std::hypot(d.value[0], d.value[1]));
        const auto ratio = [](double now, double before) {
            return before > 1e-9 ? number(now / before) : QString("—");
        };
        html += "<br><b>Comparação com a análise linear</b><table>" + row({"", "Linear", "P-Delta", "Razão"}, "th") +
                row({"Maior momento (kN·m)", kilo(r.firstOrder->moment), kilo(moment),
                     ratio(moment, r.firstOrder->moment)}) +
                row({"Maior deslocamento horizontal de nó (mm)", number(units::toMilli(r.firstOrder->sway)),
                     number(units::toMilli(sway)), ratio(sway, r.firstOrder->sway)}) +
                "</table>";
    }
    if (!r.storeys.empty()) html += "<br>" + storeyTable3d(r);
    if (r.gammaZ[0] || r.gammaZ[1]) html += "<br>" + gammaZTable(r.gammaZ, r.storeys.size(), true);

    html += "<br><b>Reações de apoio</b><table>" +
            row({"Nó", "FX (kN)", "FY (kN)", "FZ (kN)", "MX (kN·m)", "MY (kN·m)", "MZ (kN·m)"}, "th");
    solver::Six sum{};
    for (const auto& reaction : r.reactions) {
        QStringList cells{QString("N%1").arg(reaction.node)};
        for (int i = 0; i < 6; ++i) {
            cells << (reaction.restrained[i] ? kilo(reaction.value[i]) : QString("—"));
            sum[i] += reaction.value[i];
        }
        html += row(cells);
    }
    html += row({"<b>Soma</b>", kilo(sum[0]), kilo(sum[1]), kilo(sum[2]), "", "", ""}) +
            "</table><p>Forças no sentido dos eixos. MX e MZ pela regra da mão direita; MY positivo no sentido "
            "anti-horário visto de frente, como no desenho 2D.</p>";

    html += "<br><b>Esforços nas barras (máximo / mínimo)</b><table>" +
            row({"Barra", "N (kN)", "Vy (kN)", "Vz (kN)", "T (kN·m)", "My (kN·m)", "Mz (kN·m)", "Desloc. (mm)"},
                "th");
    for (const auto& member : r.members) {
        QStringList cells{bar(model, member.element)};
        for (const auto& span : member.effort) cells << kilo(span.max) + " / " + kilo(span.min);
        cells << number(units::toMilli(member.deflection));
        html += row(cells);
    }
    html += "</table><p>Eixos da barra: y na altura da seção (nas vigas, para cima; nos pilares, para −X), z na "
            "largura. N positivo é tração. Vy e Mz são a flexão principal (Mz positivo traciona a face de "
            "baixo), Vz e My a flexão lateral, T a torção.</p>";

    html += "<br><b>Deslocamentos dos nós</b><table>" +
            row({"Nó", "UX (mm)", "UY (mm)", "UZ (mm)", "RX (mrad)", "RY (mrad)", "RZ (mrad)"}, "th");
    for (const auto& d : r.displacements) {
        QStringList cells{QString("N%1").arg(d.node)};
        for (int i = 0; i < 6; ++i) cells << number(units::toMilli(d.value[i]));
        html += row(cells);
    }
    return html + "</table>";
}
}
