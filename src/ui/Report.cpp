#include "ui/Report.h"

#include "ui/WindSketch.h"

#include "core/concrete/Reference.h"

#include "BuildInfo.h"
#include "core/concrete/Takeoff.h"
#include "core/units/Number.h"
#include "ui/Canvas.h"
#include "ui/Canvas3D.h"
#include "ui/ResultsText.h"

#include <QDate>
#include <QFileInfo>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QAbstractTextDocumentLayout>
#include <QPainter>
#include <QSaveFile>
#include <QTextDocument>
#include <algorithm>
#include <cmath>

namespace viga::ui {
namespace {
QString num(double v, int places) {
    QString text = QString::number(v, 'f', places);
    if (text.startsWith('-') && text.mid(1).count(QChar('0')) + text.mid(1).count(QChar('.')) == text.size() - 1)
        text.remove(0, 1);  // "-0,00"
    return text.replace('.', ',');
}
QString trimmed(double v) { return QString::fromStdString(units::formatDecimal(v)); }
QString kilo(double v, int places = 2) { return num(v / 1000, places); }

QString row(const QStringList& cells, const char* tag = "td") {
    QString out = "<tr>";
    for (const auto& c : cells) out += QString("<%1 align='left'>%2</%1>").arg(tag, c);
    return out + "</tr>";
}
QString table(const QStringList& head) {
    return "<table border='1' cellspacing='0' cellpadding='3' style='border-color:#999999'>" + row(head, "th");
}
QString name(const model::StructuralModel& m, int element) {
    return QString::fromStdString(m.elementName(element));
}
QString names(const model::StructuralModel& m, const std::vector<int>& elements) {
    return QString::fromStdString(m.elementNames(elements)).toHtmlEscaped();
}

QString supportText(const model::Support& s, bool spatial) {
    QStringList out;
    if (s.ux) out << "X";
    if (spatial && s.ud) out << "Y";
    if (s.uy) out << "Z";
    if (spatial && s.rx) out << "giro X";
    if (s.rz) out << (spatial ? "giro Y" : "giro");
    if (spatial && s.rv) out << "giro Z";
    return out.join(", ");
}

QString loadText(const model::StructuralModel& m, const model::Load& l) {
    QString kind = l.type == model::LoadType::PointForce    ? "Força"
                   : l.type == model::LoadType::PointMoment ? "Momento"
                                                            : "Distribuída";
    const QString unit = l.type == model::LoadType::PointForce    ? "kN"
                         : l.type == model::LoadType::PointMoment ? "kN·m"
                                                                  : "kN/m";
    QString value = kilo(l.value);
    if (l.valueEnd && *l.valueEnd != l.value) value += " a " + kilo(*l.valueEnd);
    QString direction;
    if (l.type == model::LoadType::PointMoment)
        direction = l.axis == model::MomentAxis::X   ? "em torno de X"
                    : l.axis == model::MomentAxis::Z ? "em torno de Z"
                                                     : (m.spatial() ? "em torno de Y" : "no plano");
    else
        switch (l.direction) {
        case model::LoadDirection::Y: direction = "vertical (+ para cima)"; break;
        case model::LoadDirection::X: direction = "X"; break;
        case model::LoadDirection::Depth: direction = "Y"; break;
        case model::LoadDirection::Local: direction = "perpendicular à barra"; break;
        case model::LoadDirection::ProjectedY: direction = "vertical por projeção"; break;
        }
    QString where;
    if (l.node)
        where = QString("nó N%1").arg(l.node);
    else {
        QStringList parts;
        for (const auto& s : l.segments)
            parts << (s.a == s.b ? QString("%1 a %2 m").arg(name(m, s.element), trimmed(s.a))
                                 : QString("%1 de %2 a %3 m").arg(name(m, s.element), num(s.a, 2), num(s.b, 2)));
        where = parts.join("; ");
    }
    return row({QString::number(l.id), kind, QString::fromUtf8(solver::actionSymbol(l.action)), value + " " + unit,
                direction, where});
}

// Pontos ao longo da barra em que os esforços são listados.
std::vector<double> stations(double length, std::vector<double> breaks, int parts) {
    for (int i = 0; i <= parts; ++i) breaks.push_back(length * i / parts);
    std::sort(breaks.begin(), breaks.end());
    std::vector<double> out;
    for (double s : breaks)
        if (out.empty() || s - out.back() > 1e-6) out.push_back(s);
    return out;
}

// Na análise plana, o resumo dos resultados só traz os extremos da estrutura;
// aqui vão os de cada barra (a espacial já traz essa tabela).
QString barEfforts(const Document& doc) {
    const auto& flat = doc.results();
    if (!flat) return {};
    std::map<int, std::array<double, 8>> extremes;
    for (const auto& piece : flat->pieces) {
        auto [it, fresh] = extremes.try_emplace(piece.element);
        auto& e = it->second;
        if (fresh)
            for (int i = 0; i < 4; ++i) e[2 * i] = -1e300, e[2 * i + 1] = 1e300;
        for (int i = 0; i <= 20; ++i) {
            const double s = piece.s0 + (piece.s1 - piece.s0) * i / 20;
            const double v[4] = {piece.axial(s), piece.shear(s), piece.moment(s), piece.deflection(s)};
            for (int k = 0; k < 4; ++k)
                e[2 * k] = std::max(e[2 * k], v[k]), e[2 * k + 1] = std::min(e[2 * k + 1], v[k]);
        }
    }
    QString out = "<h3>Esforços extremos por barra (máximo / mínimo)</h3>" +
                  table({"Barra", "N (kN)", "V (kN)", "M (kN·m)", "Flecha (mm)"});
    for (const auto& [id, e] : extremes)
        out += row({name(doc.model(), id), kilo(e[0]) + " / " + kilo(e[1]), kilo(e[2]) + " / " + kilo(e[3]),
                    kilo(e[4]) + " / " + kilo(e[5]), num(e[6] * 1000, 2) + " / " + num(e[7] * 1000, 2)});
    return out + "</table>";
}

QString beamSections(const Document& doc) {
    const auto& m = doc.model();
    const auto& options = doc.analysisOptions().combinations;
    QString out;
    for (const auto& [id, d] : doc.designs()) {
        const auto found = m.details().find(id);
        if (found == m.details().end()) continue;
        const auto& p = found->second.params;
        out += "<h3>Viga " + names(m, found->second.elements) + "</h3>";
        out += "<p>" + num(d.width * 100, 0) + " × " + num(d.height * 100, 0) + " cm";
        if (d.flangeWidth > d.width)
            out += " (mesa " + num(d.flangeWidth * 100, 0) + " × " + num(d.flangeThickness * 100, 0) + " cm)";
        out += ", comprimento " + num(d.length, 2) + " m, fck " + num(p.fck / 1e6, 0) + " MPa, fyk " +
               num(p.fyk / 1e6, 0) + " MPa, cobrimento " + num(p.cover * 100, 1) + " cm, γf " +
               (options.enabled ? QString("das combinações") : trimmed(p.gammaF)) + ", γc " + trimmed(p.gammaC) + ", γs " + trimmed(p.gammaS) + ".</p>";
        for (const auto& text : d.errors) out += "<p><b>" + QString::fromStdString(text).toHtmlEscaped() + "</b></p>";
        for (const auto& text : d.failures)
            out += "<p style='color:#c81e1e'><b>" + QString::fromStdString(text).toHtmlEscaped() + "</b></p>";
        if (!d.positions.empty()) {
            out += table({"Posição", "Onde", "Quantidade", "φ (mm)", "De (m)", "Até (m)", "Comprimento (m)",
                          "Massa (kg)"});
            for (const auto& pos : d.positions) {
                const QString face = pos.hanger                           ? "porta-estribo"
                                     : pos.face == concrete::Face::Bottom ? "embaixo"
                                     : pos.face == concrete::Face::Top    ? "em cima"
                                     : pos.face == concrete::Face::Flange ? "mesa"
                                     : d.torsionSteel > 0                 ? "lateral"
                                                                          : "pele";
                out += row({"N" + QString::number(pos.number), face, QString::number(pos.quantity),
                            trimmed(pos.diameter * 1000), num(pos.x0, 2), num(pos.x1, 2), num(pos.length, 2),
                            num(pos.mass, 1)});
            }
            out += "</table>";
        }
        if (!d.zones.empty()) {
            QStringList zones;
            for (const auto& z : d.zones)
                zones << num(z.x0, 2) + "–" + num(z.x1, 2) + " m c/ " + num(z.spacing * 100, 1) + " cm";
            out += "<p>Estribos φ" + trimmed(d.phiStirrup * 1000) + " mm, " + QString::number(d.legs) +
                   " ramos: " + zones.join("; ") + ".</p>";
        }
        if (!d.anchors.empty()) {
            out += "<p>Ancoragem nas pontas (da face do apoio à ponta do gancho):</p>" +
                   table({"Apoio", "x (m)", "Barras", "φ (mm)", "As a ancorar (cm²)", "Precisa (cm)", "Tem (cm)", "Como"});
            for (const auto& a : d.anchors)
                out += row({QString::fromStdString(m.elementNames({a.element})), num(a.x, 2), a.top ? "de cima" : "de baixo", trimmed(a.diameter * 1000),
                            num(a.steel * 1e4, 2), num(std::ceil(a.needed * 100 - 1e-6), 0), num(a.available * 100, 1),
                            !a.ok ? QString("<b>não ancora</b>")
                                  : a.hairpins ? QString("%1 grampo(s) φ%2, pernas de %3 cm").arg(a.hairpins).arg(trimmed(a.hairpinDiameter * 1000), num(a.hairpinLeg * 100, 0))
                                  : a.longBend ? QString("dobra de 35φ")
                                  : a.sheltered ? QString("gancho; 7 cm ou mais de concreto ao lado") : QString("gancho")});
            out += "</table>";
        }
        out += jointShearHtml(m, found->second, d) + hangingsHtml(m, d) + serviceHtml(m, d);
        for (const auto& note : d.notes) out += "<p><i>" + QString::fromStdString(note).toHtmlEscaped() + "</i></p>";
    }
    return out;
}

QString columnSections(const Document& doc) {
    const auto& m = doc.model();
    const auto& options = doc.analysisOptions().combinations;
    QString out;
    for (const auto& [id, d] : doc.columnDesigns()) {
        const auto found = m.details().find(id);
        if (found == m.details().end()) continue;
        const auto& p = found->second.params;
        out += "<h3>Pilar " + names(m, found->second.elements) + "</h3>";
        out += "<p>fck " + num(p.fck / 1e6, 0) + " MPa, fyk " + num(p.fyk / 1e6, 0) + " MPa, cobrimento " +
               num(d.cover * 100, 1) + " cm, γf " +
               (options.enabled ? QString("das combinações") : trimmed(p.gammaF)) + ".</p>";
        for (const auto& text : d.errors) out += "<p><b>" + QString::fromStdString(text).toHtmlEscaped() + "</b></p>";
        for (const auto& text : d.failures)
            out += "<p style='color:#c81e1e'><b>" + QString::fromStdString(text).toHtmlEscaped() + "</b></p>";
        out += table({"Lance", "Cotas (m)", "Seção (cm)", "le (m)", "λ h / b", "Nd máx (kN)", "Armadura",
                      "Estribos", "Aproveitamento"});
        int index = 0;
        for (const auto& l : d.lances) {
            ++index;
            out += row({QString::number(index), num(l.z0, 2) + " a " + num(l.z1, 2),
                        QString::fromStdString(concrete::sizeText(l)), num(l.le, 2),
                        num(l.direction[0].lambda, 0) + " / " + num(l.direction[1].lambda, 0), kilo(l.nMax, 0),
                        l.bars() ? QString("%1 φ%2").arg(l.bars()).arg(trimmed(l.phi * 1000)) : QString("—"),
                        l.bars() ? QString("φ%1 c/ %2 cm").arg(trimmed(l.phiStirrup * 1000), num(l.spacing * 100, 1))
                                 : QString("—"),
                        l.bars() ? num(100 * l.worst, 0) + "%" : QString("—")});
        }
        out += "</table>";
        if (!d.transitions.empty()) {
            out += "<p>Passagens de um lance ao de cima:</p>" +
                   table({"Cota (m)", "Seções (cm)", "Seguem retas", "Desviam", "Param", "Arranques", "Traspasse (cm)"});
            for (const auto& t : d.transitions)
                out += row({num(t.z, 2), QString::fromStdString(concrete::sizeText(d.lances.at(t.lower)) + " para " + concrete::sizeText(d.lances.at(t.lower + 1))),
                            QString::number(t.count(concrete::BarFate::Straight)), QString::number(t.count(concrete::BarFate::Crank)),
                            QString::number(t.count(concrete::BarFate::Stop)),
                            t.starters ? QString("%1 φ%2, %3 cm").arg(t.starters).arg(trimmed(t.starterDiameter * 1000), num(t.starterLength() * 100, 0)) : QString("—"),
                            num(t.lap * 100, 0)});
            out += "</table>";
        }
        out += "<p>Casos verificados (momentos de cálculo em kN·m):</p>" +
               table({"Lance", "Caso", "Combinação", "Nd (kN)", "Md h", "Md b", "Aproveitamento"});
        index = 0;
        for (const auto& l : d.lances) {
            ++index;
            QString previous;
            auto cases = l.cases;
            // Com muitas combinações, os mais solicitados primeiro, até oito por lance.
            if (d.combinations.size() > 1) {
                std::stable_sort(cases.begin(), cases.end(),
                                 [](const auto& a, const auto& b) { return a.ratio > b.ratio; });
                if (cases.size() > 8) cases.resize(8);
            }
            for (const auto& c : cases) {
                const auto k = static_cast<std::size_t>(c.combination);
                const QString combination =
                    k < d.combinations.size() ? QString::fromStdString(d.combinations[k]).section(" (", 0, 0) : QString();
                const QString line = row({QString::number(index), QString::fromStdString(c.name),
                                          combination.isEmpty() ? QString("—") : combination, kilo(c.n, 1),
                                          kilo(c.mh), kilo(c.mb),
                                          l.bars() ? num(100 * c.ratio, 0) + "%" : QString("—")});
                if (line != previous) out += line;  // direções com momento acima do mínimo repetem o caso
                previous = line;
            }
        }
        out += "</table>";
        for (const auto& note : d.notes) out += "<p><i>" + QString::fromStdString(note).toHtmlEscaped() + "</i></p>";
    }
    return out;
}

constexpr int kFigureDetail = 3;  // 2700 pontos na largura da página: 380 por polegada
// A figura é desenhada já na resolução do papel (e não uma cópia da tela).
template <class C>
QImage grabCanvas(C& canvas) {
    QImage image(canvas.size() * kFigureDetail, QImage::Format_RGB32);
    image.setDevicePixelRatio(kFigureDetail);
    image.fill(Qt::white);
    QPainter p(&image);
    canvas.paintScene(p);
    p.end();
    image.setDevicePixelRatio(1);
    return image;
}
}

std::vector<ReportFigure> reportFigures(Document& document) {
    std::vector<ReportFigure> out;
    const auto& m = document.model();
    if (m.nodes().empty() && m.works().empty()) return out;
    // A seleção não aparece nas figuras.
    const auto nodes = document.selectedNodes(), elements = document.selectedElements(),
               loads = document.selectedLoads(), supports = document.selectedSupports(),
               slabs = document.selectedSlabs(), footings = document.selectedFootings(), stairs = document.selectedStairs(), pieces = document.selectedWorks();
    document.clearSelection();
    // O memorial é da estrutura inteira, também com grupos ocultos na tela.
    const auto visibility = document.visibility();
    document.showEverything();
    const QSize size(m.spatial() ? QSize(900, 1000) : QSize(900, 580));
    // A figura da estrutura traz todas as cargas; as outras, o que está na tela e a
    // envoltória das combinações.
    const int shown = document.shownCombination();
    const bool envelope = document.combined() && !document.combined()->envelope.high.empty();
    const bool shed = document.windSettings().shed.on;
    if (envelope) document.showCombination(shed ? Document::kCharacteristic : Document::kEnvelope);  // oito ventos juntos não se leem
    if (shed)
        if (const auto wind = actions::computeShedWind(m, document.windSettings()); wind.errors.empty())
            out.push_back({"Vento no galpão: coeficientes externos (sucção em vermelho, pressão em azul)", shedWindImage(wind, 900)});
    if (m.spatial()) {
        Canvas3D canvas(&document);
        canvas.resize(size);
        canvas.setShowAlerts(false);
        canvas.setShowDeformed(false);
        canvas.setShowReactions(false);
        canvas.fit();
        out.push_back({"Estrutura e cargas (kN, kN/m, kN·m)", grabCanvas(canvas)});
        canvas.setShowLoads(false);
        canvas.setStressColors(false);
        canvas.setSolids(Canvas3D::AllSolids);
        out.push_back({"Estrutura com as seções reais", grabCanvas(canvas)});
        canvas.setSolids(0);
        canvas.setStressColors(true);
        canvas.setShowLoads(true);
        if (envelope) document.showCombination(shown);
        if (document.spatialResults()) {
            canvas.setShowLoads(false);
            canvas.setShowReactions(true);
            const std::pair<unsigned, const char*> plots[] = {
                {Canvas3D::BendingMoment, "Diagrama de momento fletor (kN·m) e reações"},
                {Canvas3D::ShearForce, "Diagrama de força cortante (kN)"},
                {Canvas3D::AxialForce, "Diagrama de força normal (kN)"},
                {Canvas3D::TorsionMoment, "Diagrama de momento de torção (kN·m)"}};
            for (const auto& [mask, title] : plots) {
                if (mask == Canvas3D::TorsionMoment) {
                    bool twisted = false;
                    for (const auto& member : document.spatialResults()->members) {
                        const auto& t = member.effort[static_cast<std::size_t>(solver::Effort::Torsion)];
                        twisted = twisted || std::max(std::abs(t.max), std::abs(t.min)) > 10;
                    }
                    if (!twisted) continue;
                }
                canvas.setDiagrams(mask);
                canvas.fit();
                out.push_back({title, grabCanvas(canvas)});
            }
            if (envelope && shown != Document::kEnvelope) {
                document.showCombination(Document::kEnvelope);
                for (const auto& [mask, title] :
                     {std::pair{+Canvas3D::BendingMoment, "Envoltória ELU de momento fletor (kN·m, de cálculo)"},
                      std::pair{+Canvas3D::ShearForce, "Envoltória ELU de força cortante (kN, de cálculo)"}}) {
                    canvas.setDiagrams(static_cast<unsigned>(mask));
                    canvas.fit();
                    out.push_back({title, grabCanvas(canvas)});
                }
                document.showCombination(shown);
            }
        }
    } else {
        Canvas canvas(&document);
        canvas.resize(size);
        canvas.setShowAlerts(false);
        canvas.fitToModel();
        out.push_back({"Estrutura e cargas", grabCanvas(canvas)});
        if (envelope) document.showCombination(shown);
        if (document.results()) {
            const std::pair<Plot, const char*> plots[] = {{Plot::Moment, "Diagrama de momento fletor (kN·m)"},
                                                          {Plot::Shear, "Diagrama de força cortante (kN)"},
                                                          {Plot::Axial, "Diagrama de força normal (kN)"},
                                                          {Plot::Deformed, "Linha elástica"}};
            for (const auto& [plot, title] : plots) {
                canvas.setPlot(plot);
                canvas.fitToModel();
                out.push_back({title, grabCanvas(canvas)});
            }
            if (envelope && shown != Document::kEnvelope) {
                document.showCombination(Document::kEnvelope);
                for (const auto& [plot, title] :
                     {std::pair{Plot::Moment, "Envoltória ELU de momento fletor (kN·m, de cálculo)"},
                      std::pair{Plot::Shear, "Envoltória ELU de força cortante (kN, de cálculo)"}}) {
                    canvas.setPlot(plot);
                    out.push_back({title, grabCanvas(canvas)});
                }
                document.showCombination(shown);
            }
        }
    }
    document.setVisibility(visibility);
    document.select(nodes, elements, loads, supports);
    if (!slabs.isEmpty()) document.selectSlabs(slabs);
    if (!footings.isEmpty()) document.selectFootings(footings);
    if (!stairs.isEmpty()) document.selectStairs(stairs);
    if (!pieces.isEmpty()) document.selectWorks(pieces);
    return out;
}

QString reportHtml(const Document& doc, const std::vector<ReportFigure>& figures, int width) {
    const auto& m = doc.model();
    const auto& options = doc.analysisOptions();
    const bool spatial = m.spatial();
    const QString project = doc.filePath().isEmpty() ? QString("Projeto sem nome")
                                                     : QFileInfo(doc.filePath()).completeBaseName();
    QString out = "<h1>Memorial de cálculo</h1><p><b>" + project.toHtmlEscaped() + "</b><br>SIGMA " +
                  QString::fromUtf8(build::kVersion) + " · " + QDate::currentDate().toString("dd/MM/yyyy") +
                  "<br>Concreto armado: ABNT NBR 6118:2023 (a Emenda 1:2026 não está incorporada).</p>";

    // 1. Critérios.
    QStringList criteria;
    const char* types[] = {"linear (1ª ordem)", "segunda ordem (P-Delta)", "grandes deslocamentos",
                           "flambagem elástica"};
    criteria << QString("Modelo: %1, barras de Euler-Bernoulli (método da rigidez).")
                    .arg(spatial ? "pórtico espacial" : "estrutura plana");
    criteria << QString("Análise: %1.").arg(types[static_cast<int>(options.type)]);
    criteria << (options.selfWeight ? "Peso próprio das barras, lajes e escadas incluído." : "Peso próprio NÃO incluído.");
    if (spatial && options.torsionStiffness < 1)
        criteria << QString("Rigidez à torção reduzida a %1%.").arg(num(100 * options.torsionStiffness, 0));
    if (options.jointReduction >= 1)
        criteria << QString("Ligações viga-pilar flexibilizadas nas pontas das vigas: mola de 4EI/l do pilar dividida por %1.")
                        .arg(trimmed(options.jointReduction));
    if (options.rigidJoints)
        criteria << "Largura dos pilares no cálculo: trechos rígidos nos nós (NBR 6118, 14.6.2.1) e armadura das vigas com o momento na face do pilar.";
    if (std::any_of(m.details().begin(), m.details().end(), [](const auto& d) { return d.second.alignB || d.second.alignH; }))
        criteria << "Pilares com face alinhada onde a seção muda: o desvio entre os eixos entra no pórtico.";
    if (spatial && !m.slabs().empty())
        criteria << (options.diaphragm ? "Lajes consideradas como diafragma rígido no plano de cada piso."
                                       : "Lajes sem efeito de diafragma: só levam carga às vigas.");
    if (!doc.slabDesigns().empty() && std::any_of(doc.slabDesigns().begin(), doc.slabDesigns().end(), [](const auto& d) { return d.meshed; }))
        criteria << QString("Lajes por malha de placa sobre vigas deformáveis (elementos de no máximo 50 cm), em %1.")
                        .arg(options.slabMesh ? "todos os pisos" : "cada piso com laje de contorno livre, abertura ou borda sem viga");
    if (std::any_of(m.slabs().begin(), m.slabs().end(), [](const auto& s) { return s.second.ribbed(); }))
        criteria << "Lajes treliçadas e nervuradas: seção T, com a rigidez à torção das nervuras desprezada (NBR 6118, 13.2.4.2 e 14.7.7).";
    if (options.slabEdgeSteel && !m.slabs().empty()) criteria << "Armadura negativa mínima nas bordas das lajes sem laje vizinha.";
    if (options.combinations.enabled && options.combinations.alternate)
        criteria << "Sobrecarga também em vãos alternados e em vãos vizinhos (NBR 6118, 14.6.6.3).";
    if (options.physicalNonlinearity)
        criteria << "Não linearidade física aproximada (NBR 6118, 15.7.3): EI reduzido (0,8 pilares, 0,4 demais).";
    if (std::any_of(m.footings().begin(), m.footings().end(), [](const auto& f) {
            return f.second.kind == model::FootingKind::Isolated && f.second.subgrade > 0;
        }))
        criteria << (options.soil ? "Sapatas isoladas sobre molas: o recalque e o giro delas entram nos esforços."
                                  : "Efeito do solo no prédio ignorado: apoios indeslocáveis, mesmo nas sapatas com kv informado.");
    if (std::any_of(m.footings().begin(), m.footings().end(), [](const auto& f) { return f.second.elastic(); }))
        criteria << (options.soilShared ? "Radier e sapata corrida calculados junto com o prédio: o recalque de um pilar chega aos vizinhos pela fundação."
                                        : "Radier e sapata corrida calculados à parte: no prédio, os apoios sobre eles não cedem.");
    if (options.slabFrames)
        criteria << "Lajes lisas no pórtico contra o vento (NBR 6118, 14.7.8), com 0,3 EI: rigidez da placa entre os pilares sem viga. Armadura e punção somam "
                    "os momentos do vento com a carga vertical inteira.";
    if (options.strain.enabled) {
        const auto& s = options.strain;
        criteria << "Temperatura uniforme de +" + trimmed(s.rise) + " °C e −" + trimmed(s.fall) + " °C (α " + trimmed(s.expansion * 1e5) +
                        " × 10⁻⁵/°C) e retração do concreto de " + trimmed(s.shrinkage * 1e5) + " × 10⁻⁵, só nas combinações: γ " + trimmed(s.gamma) + ", ψ0 " +
                        trimmed(s.psi0) + ", ψ1 " + trimmed(s.psi1) + ", ψ2 " + trimmed(s.psi2) + ".";
    }
    if (options.plumb > 0) criteria << "Desaprumo de 1/" + trimmed(std::round(1 / options.plumb)) + ".";
    if (options.combinations.enabled) {
        const auto& c = options.combinations;
        criteria << "Combinações pela NBR 8681 e NBR 6118: γg " + trimmed(c.gammaG) + " (favorável " +
                        trimmed(c.gammaGFavourable) + "), γq " + trimmed(c.gammaQ) + ", vento " + trimmed(c.gammaW) +
                        "; acidental ψ0 " + trimmed(c.psi0) + ", ψ1 " + trimmed(c.psi1) + ", ψ2 " + trimmed(c.psi2) +
                        "; vento ψ0 " + trimmed(c.psi0Wind) + ", ψ1 " + trimmed(c.psi1Wind) + ", ψ2 " +
                        trimmed(c.psi2Wind) + ".";
    } else {
        criteria << "Sem combinações de ações: todas as cargas atuam juntas.";
    }
    if (options.deflectionRatio > 0)
        criteria << "Aviso de flecha: vão / " + trimmed(options.deflectionRatio) + ".";
    out += "<h2>1. Critérios</h2><p>" + criteria.join("<br>") + "</p>";

    // 2. Materiais e seções em uso.
    out += "<h2>2. Materiais e seções</h2>" +
           table({"Material", "E (GPa)", "Resist. compressão (MPa)", "Peso específico (kN/m³)", "ν"});
    for (const auto& [id, material] : m.materials())
        if (m.materialUse(id))
            out += row({QString::fromStdString(material.name).toHtmlEscaped(), num(material.e / 1e9, 1),
                        material.strengthCompression > 0 ? num(material.strengthCompression / 1e6, 0) : QString("—"),
                        material.unitWeight > 0 ? num(material.unitWeight / 1000, 1) : QString("—"),
                        material.poisson > 0 ? trimmed(material.poisson) : QString("—")});
    out += "</table><br>" + table({"Seção", "Área (cm²)", "Inércia (cm⁴)"});
    for (const auto& [id, section] : m.sections())
        if (m.sectionUse(id))
            out += row({QString::fromStdString(section.name).toHtmlEscaped(), num(section.area * 1e4, 1),
                        num(section.inertia * 1e8, 0)});
    out += "</table>";

    // 3. Geometria.
    out += "<h2>3. Geometria</h2>" + table({"Nó", "X (m)", "Y (m)", "Z (m)", "Apoio (travado)"});
    for (const auto& [id, n] : m.nodes()) {
        const auto at = m.point3d(id);
        const auto support = m.supports().find(id);
        out += row({QString("N%1").arg(id), num(at.x, 2), num(at.y, 2), num(at.z, 2),
                    support == m.supports().end() ? QString() : supportText(support->second, spatial)});
    }
    out += "</table><br>" + table({"Barra", "Nós", "Comprimento (m)", "Seção", "Material"});
    for (const auto& [id, e] : m.elements()) {
        const auto section = m.sections().find(e.section);
        const auto material = m.materials().find(e.material);
        out += row({name(m, id), QString("N%1–N%2").arg(e.start).arg(e.end), num(m.length(id), 2),
                    section == m.sections().end() ? QString("—")
                                                  : QString::fromStdString(section->second.name).toHtmlEscaped(),
                    material == m.materials().end() ? QString("—")
                                                    : QString::fromStdString(material->second.name).toHtmlEscaped()});
    }
    out += "</table>";

    // 4. Cargas.
    out += "<h2>4. Cargas</h2>";
    if (m.loads().empty()) out += "<p>Nenhuma carga aplicada nas barras ou nós.</p>";
    else {
        out += table({"Nº", "Tipo", "Natureza", "Valor", "Direção", "Onde"});
        const bool shed = doc.windSettings().shed.on;
        int hidden = 0;
        for (const auto& [id, load] : m.loads())
            if (shed && model::madeByWind(load.origin)) ++hidden;
            else out += loadText(m, load);
        if (hidden) out += QString("<tr><td colspan='6'>Mais %1 cargas do vento no galpão, resumidas abaixo.</td></tr>").arg(hidden);
        out += "</table><p><i>G: permanente; Q: acidental; W: vento e seu sentido.</i></p>";
    }
    if (std::any_of(m.loads().begin(), m.loads().end(),
                    [](const auto& item) { return item.second.origin == model::LoadOrigin::Wind; })) {
        const auto& w = doc.windSettings();
        out += "<p>Vento (NBR 6123:2023): V0 = " + trimmed(w.v0) + " m/s, S1 = " + trimmed(w.s1) + ", categoria " +
               QStringList{"I", "II", "III", "IV", "V"}.at(w.category - 1) + ", S3 = " + trimmed(w.s3) + ".</p>";
        if (w.shed.on) out += shedWindHtml(actions::computeShedWind(m, w), w);
        const auto wind = w.shed.on ? actions::Wind{} : actions::computeWind(m, w);
        for (const auto& c : wind.cases) {
            out += QString("<p>Vento em %1: coeficiente %2, classe %3, força total %4 kN.</p>")
                       .arg(c.alongX ? "X" : "Y", num(c.coefficient, 2))
                       .arg(QChar(c.buildingClass))
                       .arg(kilo(c.total, 1)) +
                   table({"Cota (m)", "S2", "Vk (m/s)", "q (kN/m²)", "Fachada (m²)", "Força (kN)"});
            for (const auto& level : c.levels)
                out += row({num(level.z, 2), num(level.s2, 3), num(level.speed, 1), kilo(level.pressure, 3),
                            num(level.width * level.height, 2), kilo(level.force)});
            out += "</table>";
        }
        out += "<p><i>Tabela refeita com a geometria atual; as forças aplicadas são as listadas acima.</i></p>";
    }
    if (!m.slabs().empty()) {
        out += "<p>Cargas de área das lajes, levadas às vigas pelas charneiras plásticas (NBR 6118, 14.7.6.1) ou, nos pisos "
               "calculados assim, pela malha:</p>" +
               table({"Laje", "Tipo", "h (cm)", "Peso próprio (kN/m²)", "Revestimento (kN/m²)", "Sobrecarga (kN/m²)", "ψ2", "Borda livre (kN/m)"});
        for (const auto& [id, slab] : m.slabs())
            out += row({QString("L%1").arg(id), slabKindName(slab.kind), num(slab.thickness * 100, 0), kilo(slabs::selfLoad(m, slab)), kilo(slab.finishes),
                        kilo(slab.live), trimmed(slab.psi2), slab.edgeLoad > 0 ? kilo(slab.edgeLoad) : QString("—")});
        out += "</table>";
    }

    // Figuras.
    out += "<h2 style='page-break-before:always'>5. Figuras</h2>";
    for (std::size_t i = 0; i < figures.size(); ++i) {
        // O título nunca se separa da figura: uma por página se for alta, senão duas.
        const bool tall = figures[i].image.height() > 0.75 * figures[i].image.width();
        out += (i && (tall || i % 2 == 0) ? "<p style='page-break-before:always'><b>" : "<p><b>") + figures[i].title +
               "</b><br><img src='figura" + QString::number(i) + "' width='" + QString::number(width) + "'></p>";
    }

    // 6. Resultados.
    out += "<h2 style='page-break-before:always'>6. Resultados da análise</h2>";
    if (doc.combined() && doc.solved()) out += combinationsHtml(m, *doc.combined(), doc.shownCombination());
    if (const auto& r = doc.spatialResults()) out += spatialResultsHtml(m, *r);
    else if (const auto& flat = doc.results()) out += resultsHtml(m, *flat);
    else out += "<p>Estrutura não calculada.</p>";
    out += barEfforts(doc);

    // 7. Vigas e pilares.
    out += "<h2 style='page-break-before:always'>7. Vigas e pilares de concreto armado</h2>";
    if (doc.designs().empty() && doc.columnDesigns().empty()) out += "<p>Nenhum detalhamento gravado.</p>";
    out += detailsHtml(m, doc.designs()) + columnsHtml(m, doc.columnDesigns()) + beamSections(doc) +
           columnSections(doc);

    // 8. Lajes.
    if (!m.slabs().empty()) {
        out += "<h2 style='page-break-before:always'>8. Lajes</h2>";
        const auto& floors = doc.slabDesigns();
        out += slabsHtml(floors);
        for (const auto& floor : floors) out += slabReportHtml(m, floor);
    }

    int chapter = m.slabs().empty() ? 8 : 9;
    if (!m.stairs().empty() || !m.elevators().empty()) {
        out += QString("<h2 style='page-break-before:always'>%1. Escadas e elevadores</h2>").arg(chapter++);
        out += stairsHtml(m, doc.stairDesigns(), doc.elevatorChecks());
        for (const auto& d : doc.stairDesigns()) out += stairReportHtml(m, d);
    }
    if (!m.footings().empty()) {
        out += QString("<h2 style='page-break-before:always'>%1. Fundações</h2>").arg(chapter++);
        out += footingsHtml(m, doc.footingDesigns());
        for (const auto& [id, d] : doc.footingDesigns()) out += footingReportHtml(m, m.footings().at(id), d, options.soil);
    }

    if (!m.works().empty()) {
        out += QString("<h2 style='page-break-before:always'>%1. Muros de arrimo, reservatórios e consolos</h2>").arg(chapter++);
        out += worksHtml(m, doc.workDesigns());
        for (const auto& d : doc.workDesigns()) out += workReportHtml(d);
    }

    if (!doc.steelDesigns().empty()) {
        out += QString("<h2 style='page-break-before:always'>%1. Barras de aço</h2>").arg(chapter++);
        out += "<p>Resistências pela NBR 8800:2024: tração, compressão com flambagem global e local, flexão com tombamento lateral e flambagem da mesa e da alma, cortante e esforços combinados. "
               "As ligações estão no capítulo delas, se houver.</p>";
        out += steelHtml(doc.steelDesigns());
        for (const auto& d : doc.steelDesigns()) out += steelReportHtml(d);
    }
    if (!doc.jointDesigns().empty()) {
        out += QString("<h2 style='page-break-before:always'>%1. Ligações metálicas</h2>").arg(chapter++);
        out += "<p>Parafusos, soldas e chapas pela NBR 8800:2024, com os esforços de todas as combinações na ponta de cada barra. Os desenhos estão nas pranchas.</p>";
        out += jointsHtml(doc.jointDesigns());
        for (const auto& d : doc.jointDesigns()) out += jointReportHtml(d);
    }

    out += QString("<h2>%1. Quantitativo de materiais</h2>").arg(chapter++);
    const auto materials = doc.takeoff();
    const auto& cuts = doc.cutting(materials);
    out += takeoffHtml(m, materials, concrete::completed(doc.purchase(), materials, m), cuts, false);
    if (!cuts.empty()) {
        out += QString("<h2>%1. Corte do aço</h2>").arg(chapter++);
        out += cuttingHtml(cuts, doc.purchase(), false);
    }

    out += QString("<h2>%1. Limitações</h2>").arg(chapter);
    out += "<p>Este memorial é gerado por programa e precisa ser conferido por um engenheiro responsável. Não há "
           "ligações, sismo, fogo nem fissuração dos pilares. As lajes "
           "fora da malha consideram apoios indeformáveis nas vigas, e todas são dimensionadas com carga em todos os vãos ao mesmo tempo. As escadas entram como carga nas vigas, sem travar os pisos, "
           "e os elevadores, só com as cargas informadas. A flecha das vigas "
           "detalhadas inclui fissuração e fluência; a das outras é a da seção bruta. " +
           QString(options.combinations.enabled
                       ? "As combinações são as normais de edifícios: sem ações excepcionais, de construção, recalques, "
                         "temperatura nem, se desligada, alternância de sobrecarga."
                       : "As combinações de ações estão desligadas: vale o carregamento lançado, com os coeficientes "
                         "informados.") + "</p>";
    return out;
}

QString writePdf(const QString& path, const QString& title, const std::vector<ReportFigure>& figures,
                 const std::function<QString(int width)>& html) {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return "Não foi possível gravar o arquivo: " + file.errorString();
    {
        QPdfWriter pdf(&file);
        pdf.setPageSize(QPageSize(QPageSize::A4));
        pdf.setPageMargins(QMarginsF(15, 15, 15, 15), QPageLayout::Millimeter);
        pdf.setResolution(600);
        pdf.setTitle(title);
        pdf.setCreator(QString("SIGMA ") + QString::fromUtf8(build::kVersion));
        // O texto é composto a 96 por polegada e ampliado: as letras são vetores.
        constexpr int kLayout = 96;
        const QSizeF page = pdf.pageLayout().paintRectPixels(kLayout).size();
        QTextDocument text;
        text.setUseDesignMetrics(true);
        QFont font = text.defaultFont();
        font.setPointSizeF(9);
        text.setDefaultFont(font);
        for (std::size_t i = 0; i < figures.size(); ++i)
            text.addResource(QTextDocument::ImageResource, QUrl("figura" + QString::number(i)), figures[i].image);
        text.setHtml(html(static_cast<int>(page.width()) - 4));
        text.setPageSize(page);
        QPainter p(&pdf);
        // Sem isto as figuras são gravadas em JPEG, com borrões em volta das letras.
        p.setRenderHint(QPainter::LosslessImageRendering);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        const double zoom = static_cast<double>(pdf.resolution()) / kLayout;
        p.scale(zoom, zoom);
        const int pages = text.pageCount();
        for (int i = 0; i < pages; ++i) {
            if (i) pdf.newPage();
            p.save();
            p.translate(0, -i * page.height());
            const QRectF area(0, i * page.height(), page.width(), page.height());
            p.setClipRect(area);
            QAbstractTextDocumentLayout::PaintContext context;
            context.clip = area;
            context.palette.setColor(QPalette::Text, Qt::black);
            text.documentLayout()->draw(&p, context);
            p.restore();
        }
    }
    if (!file.commit()) return "Não foi possível gravar o arquivo: " + file.errorString();
    return {};
}

QString writeReport(Document& document, const QString& path) {
    if (!document.solved()) return "Calcule a estrutura (F5) antes de gerar o memorial.";
    const auto figures = reportFigures(document);
    return writePdf(path, "Memorial de cálculo", figures, [&](int width) { return reportHtml(document, figures, width); });
}

QString resultsCsv(const Document& doc) {
    const auto& m = doc.model();
    QString out;
    const auto line = [&out](const QStringList& cells) {
        QStringList safe;
        for (QString cell : cells) {
            // Aspas quando o texto tem o separador; nunca começa como fórmula.
            if (cell.startsWith('=') || cell.startsWith('+') || cell.startsWith('@')) cell.prepend('\'');
            if (cell.contains(';') || cell.contains('"') || cell.contains('\n'))
                cell = '"' + cell.replace('"', "\"\"") + '"';
            safe << cell;
        }
        out += safe.join(';') + "\r\n";
    };
    const auto title = [&](const QString& text) {
        out += "\r\n";
        line({text});
    };
    line({QString("SIGMA ") + QString::fromUtf8(build::kVersion), "Resultados",
          QDate::currentDate().toString("dd/MM/yyyy")});

    if (const auto& r = doc.spatialResults()) {
        title("REAÇÕES DE APOIO");
        line({"Nó", "FX (kN)", "FY (kN)", "FZ (kN)", "MX (kN.m)", "MY (kN.m)", "MZ (kN.m)"});
        for (const auto& x : r->reactions) {
            QStringList cells{QString("N%1").arg(x.node)};
            for (int i = 0; i < 6; ++i) cells << (x.restrained[i] ? kilo(x.value[i], 3) : QString());
            line(cells);
        }
        title("DESLOCAMENTOS DOS NÓS");
        line({"Nó", "X (mm)", "Y (mm)", "Z (mm)", "Giro X (mrad)", "Giro Y (mrad)", "Giro Z (mrad)"});
        for (const auto& d : r->displacements) {
            QStringList cells{QString("N%1").arg(d.node)};
            for (int i = 0; i < 6; ++i) cells << num(d.value[i] * 1000, 4);
            line(cells);
        }
        title("ESFORÇOS NAS BARRAS");
        line({"Barra", "Posição (m)", "N (kN)", "Vy (kN)", "Vz (kN)", "T (kN.m)", "My (kN.m)", "Mz (kN.m)"});
        for (const auto& [id, e] : m.elements()) {
            std::vector<const solver::Piece3d*> pieces;
            for (const auto& piece : r->pieces)
                if (piece.element == id) pieces.push_back(&piece);
            for (const auto* piece : pieces)
                for (double s : stations(piece->s1 - piece->s0, {}, std::max(1, static_cast<int>(std::ceil(
                                                                          (piece->s1 - piece->s0) / 0.5))))) {
                    QStringList cells{name(m, id), num(piece->s0 + s, 3)};
                    for (int k = 0; k < solver::kEfforts; ++k)
                        cells << kilo(piece->at(static_cast<solver::Effort>(k), piece->s0 + s), 3);
                    line(cells);
                }
        }
    } else if (const auto& r = doc.results()) {
        title("REAÇÕES DE APOIO");
        line({"Nó", "Força horizontal (kN, + direita)", "Força vertical (kN, + cima)", "Momento (kN.m, + anti-horário)"});
        for (const auto& x : r->reactions)
            line({QString("N%1").arg(x.node), x.hasForceX ? kilo(x.forceX, 3) : QString(),
                  x.hasForce ? kilo(x.force, 3) : QString(), x.hasMoment ? kilo(x.moment, 3) : QString()});
        title("DESLOCAMENTOS DOS NÓS");
        line({"Nó", "Horizontal (mm)", "Vertical (mm)", "Rotação (mrad)"});
        for (const auto& d : r->displacements)
            line({QString("N%1").arg(d.node), num(d.u * 1000, 4), num(d.v * 1000, 4), num(d.rotationLeft * 1000, 4)});
        title("ESFORÇOS NAS BARRAS");
        line({"Barra", "Posição (m)", "N (kN)", "V (kN)", "M (kN.m)", "Flecha (mm)"});
        for (const auto& piece : r->pieces)
            for (double s : stations(piece.s1 - piece.s0, {}, std::max(1, static_cast<int>(std::ceil(
                                                                    (piece.s1 - piece.s0) / 0.5))))) {
                const double at = piece.s0 + s;
                line({name(m, piece.element), num(at, 3), kilo(piece.axial(at), 3), kilo(piece.shear(at), 3),
                      kilo(piece.moment(at), 3), num(piece.deflection(at) * 1000, 4)});
            }
    }

    if (const auto& all = doc.combined()) {
        title("COMBINAÇÕES");
        line({"Nome", "Soma"});
        for (const auto& c : all->list) line({QString::fromStdString(c.name()), QString::fromStdString(c.formula())});
        const auto from = [&](int index) {
            return QString::fromStdString(all->list[static_cast<std::size_t>(index)].name());
        };
        title("ENVOLTÓRIA ELU DAS BARRAS (DE CÁLCULO)");
        line({"Barra", "Esforço", "Máximo", "Posição (m)", "Combinação", "Mínimo", "Posição (m)", "Combinação"});
        const char* efforts[] = {"N (kN)", "Vy (kN)", "Vz (kN)", "T (kN.m)", "My (kN.m)", "Mz (kN.m)"};
        for (const auto& b : all->envelope.bars)
            for (std::size_t e = 0; e < solver::kEfforts; ++e) {
                if (!m.spatial() && e != 0 && e != 1 && e != 5) continue;
                line({name(m, b.element), efforts[e], kilo(b.max[e].value, 3), num(b.max[e].at, 2),
                      from(b.max[e].combination), kilo(b.min[e].value, 3), num(b.min[e].at, 2),
                      from(b.min[e].combination)});
            }
        title("ENVOLTÓRIA ELU DAS REAÇÕES (DE CÁLCULO)");
        line({"Nó", "Componente", "Máximo (kN, kN.m)", "Combinação", "Mínimo (kN, kN.m)", "Combinação"});
        for (const auto& support : all->envelope.supports)
            for (std::size_t c = 0; c < 6; ++c)
                if (support.restrained[c])
                    line({QString("N%1").arg(support.node), solver::kForceNames[c], kilo(support.max[c].value, 3),
                          from(support.max[c].combination), kilo(support.min[c].value, 3),
                          from(support.min[c].combination)});
    }
    if (!doc.designs().empty()) {
        title("ARMADURAS DAS VIGAS");
        line({"Viga", "Posição", "Quantidade", "Bitola (mm)", "De (m)", "Até (m)", "Comprimento (m)", "Massa (kg)"});
        for (const auto& [id, d] : doc.designs()) {
            const auto found = m.details().find(id);
            if (found == m.details().end()) continue;
            const QString beam = QString::fromStdString(m.elementNames(found->second.elements));
            for (const auto& pos : d.positions)
                line({beam, "N" + QString::number(pos.number), QString::number(pos.quantity),
                      trimmed(pos.diameter * 1000), num(pos.x0, 2), num(pos.x1, 2), num(pos.length, 2),
                      num(pos.mass, 2)});
            for (const auto& z : d.zones)
                line({beam, "estribos c/ " + num(z.spacing * 100, 1) + " cm", "", trimmed(d.phiStirrup * 1000),
                      num(z.x0, 2), num(z.x1, 2), "", ""});
            for (const auto& h : d.hangings)
                line({beam, "suspensão", QString::number(h.count), trimmed(d.phiStirrup * 1000), num(h.x0, 2),
                      num(h.x1, 2), "", ""});
        }
    }
    if (!doc.columnDesigns().empty()) {
        title("ARMADURAS DOS PILARES");
        line({"Pilar", "Lance", "De (m)", "Até (m)", "Barras", "Bitola (mm)", "Estribo (mm)", "Espaçamento (cm)",
              "Aproveitamento (%)"});
        for (const auto& [id, d] : doc.columnDesigns()) {
            const auto found = m.details().find(id);
            if (found == m.details().end()) continue;
            int index = 0;
            for (const auto& l : d.lances)
                line({QString::fromStdString(m.elementNames(found->second.elements)), QString::number(++index),
                      num(l.z0, 2), num(l.z1, 2), QString::number(l.bars()), trimmed(l.phi * 1000),
                      trimmed(l.phiStirrup * 1000), num(l.spacing * 100, 1), num(100 * l.worst, 0)});
        }
    }
    if (!m.slabs().empty()) {
        title("ARMADURAS DAS LAJES");
        line({"Laje", "Posição", "As (cm2/m)", "Bitola (mm)", "Espaçamento (cm)", "Barras", "Comprimento (m)",
              "Massa (kg)"});
        for (const auto& d : doc.slabDesigns())
            for (const auto& s : d.steel)
                line({QString("L%1").arg(d.id), slabSteelPlace(s), num(s.required * 1e4, 2),
                      trimmed(s.diameter * 1000), num(s.spacing * 100, 1), QString::number(s.bars),
                      num(s.length, 2), num(s.mass, 2)});
    }

    if (std::any_of(doc.slabDesigns().begin(), doc.slabDesigns().end(), [](const auto& d) { return !d.columns.empty(); })) {
        title("PUNÇÃO NAS LAJES");
        line({"Laje", "Pilar", "Posição", "FSd (kN)", "d (cm)", "rho (%)", "tSd C (MPa)", "tRd2 (MPa)", "tSd C' (MPa)", "tRd1 (MPa)", "Linhas", "Conectores por linha",
              "Bitola (mm)", "tSd C'' (MPa)", "As colapso (cm2)", "As pedida (cm2)", "Situação"});
        for (const auto& d : doc.slabDesigns())
            for (const auto& c : d.columns) {
                const auto& r = c.result;
                line({QString("L%1").arg(d.id), c.element ? name(m, c.element) : QString(),
                      r.place == slabs::ColumnPlace::Inner ? "interno" : r.place == slabs::ColumnPlace::Edge ? "borda" : "canto", num(r.force / 1000, 1), num(r.d * 100, 1),
                      num(r.rho * 100, 2), num(r.tauFace / 1e6, 2), num(r.limitFace / 1e6, 2), num(r.tau / 1e6, 2), num(r.plain / 1e6, 2), QString::number(r.studs.layers),
                      QString::number(r.studs.each), r.studs.layers ? trimmed(r.studs.diameter * 1000) : QString(), r.studs.layers ? num(r.tauOuter / 1e6, 2) : QString(),
                      num(c.crossing * 1e4, 2), num(c.integrity * 1e4, 2), r.failures.empty() ? "atende" : "não atende"});
            }
    }

    if (!m.stairs().empty()) {
        title("ESCADAS");
        line({"Escada", "Lance", "Vão (m)", "h (cm)", "Md (kN.m/m)", "As (cm2/m)", "Bitola (mm)", "Espaçamento (cm)", "Flecha (mm)",
              "Limite (mm)", "Reação embaixo G (kN/m)", "Reação embaixo Q (kN/m)", "Reação em cima G (kN/m)", "Reação em cima Q (kN/m)",
              "Situação"});
        for (const auto& d : doc.stairDesigns())
            for (std::size_t i = 0; i < d.strips.size(); ++i) {
                const auto& r = d.strips[i];
                line({QString("ESC%1").arg(d.id), QString::fromStdString(d.plan.strips[i].name), num(r.span, 2), num(d.h * 100, 0),
                      num(r.md / 1000, 2), num(r.required * 1e4, 2), trimmed(r.diameter * 1000), num(r.spacing * 100, 1),
                      num(r.deflection * 1000, 1), num(r.limit * 1000, 1), num(r.reactions.first.dead / 1000, 2),
                      num(r.reactions.first.live / 1000, 2), num(r.reactions.second.dead / 1000, 2), num(r.reactions.second.live / 1000, 2),
                      d.ok() ? "atende" : "não atende"});
            }
    }

    if (!doc.jointDesigns().empty()) {
        title("LIGAÇÕES METÁLICAS");
        line({"Ligação", "Tipo", "Onde", "Verificação", "Esforço", "Resistência", "Unidade", "Uso (%)", "Combinação", "Situação"});
        for (const auto& d : doc.jointDesigns()) {
            const QStringList start{QString::fromStdString(d.name), joints::kindName(d.kind), QString::fromStdString(d.place)};
            for (const auto* list : {&d.errors, &d.failures})
                for (const auto& e : *list) line(start + QStringList{QString::fromStdString(e), "", "", "", "", "", "não atende"});
            for (const auto& c : d.checks) {
                const bool force = c.unit == joints::Check::Unit::Force, moment = c.unit == joints::Check::Unit::Moment, length = c.unit == joints::Check::Unit::Length;
                const double scale = force || moment ? 1e-3 : length ? 1e3 : 1;
                line(start + QStringList{QString::fromStdString(c.name), num(c.demand * scale, 3), num(c.capacity * scale, 3), force ? "kN" : moment ? "kN.m" : length ? "mm" : "", num(c.ratio * 100, 1), QString::fromStdString(c.where), c.ok() ? "atende" : "não atende"});
            }
        }
        line({"Ligação", "Peça", "Material", "Quantidade", "Massa (kg)"});
        for (const auto& d : doc.jointDesigns())
            for (const auto& p : d.parts) line({QString::fromStdString(d.name), QString::fromStdString(p.name), QString::fromStdString(p.material), num(p.quantity, p.kind == joints::Part::Kind::Weld ? 2 : 0), num(p.mass, 2)});
    }

    if (!doc.steelDesigns().empty()) {
        title("BARRAS DE AÇO");
        line({"Barra", "Perfil", "Comprimento (m)", "Lx (m)", "Ly (m)", "Lb (m)", "Verificação", "Esforço", "Resistência", "Unidade", "Uso (%)", "Onde", "Estado-limite", "Situação"});
        for (const auto& d : doc.steelDesigns()) {
            const QStringList start{QString::fromStdString(d.name), QString::fromStdString(d.section), num(d.length, 2), num(d.lx, 2), num(d.ly, 2), num(d.lb, 2)};
            if (!d.verified()) line(start + QStringList{"não verificada", "", "", "", "", "", QString::fromStdString(d.skipped), ""});
            for (const auto& c : d.checks) {
                const bool force = c.unit == metal::Check::Unit::Force, moment = c.unit == metal::Check::Unit::Moment, length = c.unit == metal::Check::Unit::Length;
                const double scale = force || moment ? 1e-3 : length ? 1e3 : 1;
                line(start + QStringList{QString::fromStdString(c.name), num(c.demand * scale, 2), num(c.capacity * scale, 2), force ? "kN" : moment ? "kN.m" : length ? "mm" : "", num(c.ratio * 100, 1),
                                         QString::fromStdString(c.where), QString::fromStdString(c.mode), c.ratio <= 1 + 1e-6 ? "atende" : "não atende"});
            }
        }
    }

    if (!m.works().empty()) {
        title("MUROS, RESERVATÓRIOS E CONSOLOS");
        line({"Peça", "Verificação", "Valor", "Limite", "Unidade", "Situação"});
        for (const auto& d : doc.workDesigns()) {
            const auto name = QString::fromStdString(d.name);
            for (const auto& e : d.errors) line({name, QString::fromStdString(e), "", "", "", "não atende"});
            for (const auto& f : d.failures) line({name, QString::fromStdString(f), "", "", "", "não atende"});
            for (const auto& c : d.checks)
                line({name, QString::fromStdString(c.name), num(c.value, c.places), (c.atLeast ? "min. " : "max. ") + num(c.limit, c.places), QString::fromStdString(c.unit), c.ok() ? "atende" : "não atende"});
        }
    }

    if (!m.footings().empty()) {
        title("SAPATAS");
        line({"Sapata", "Pilar", "Lado X (cm)", "Lado Y (cm)", "h (cm)", "Tensão (kPa)", "Admissível (kPa)", "Direção",
              "Md (kN.m)", "As (cm2)", "Barras", "Bitola (mm)", "Espaçamento (cm)", "Comprimento (m)", "Massa (kg)",
              "Situação", "Recalque (mm)"});
        for (const auto& [id, d] : doc.footingDesigns()) {
            const auto& f = m.footings().at(id);
            if (f.kind == model::FootingKind::PileCap || f.kind == model::FootingKind::Raft) continue;
            for (int k = 0; k < 2; ++k) {
                const auto& bars = d.steel[static_cast<std::size_t>(k)];
                line({QString::fromStdString(foundations::nameOf(f)), d.column ? name(m, d.column) : QString(), num(f.a * 100, 0),
                      num(f.b * 100, 0), num(f.h * 100, 0), num(d.peak / 1000, 1), num(f.soil / 1000, 1),
                      k ? "Y" : "X", num(bars.md / 1000, 2), num(bars.required * 1e4, 2), QString::number(bars.bars),
                      trimmed(bars.diameter * 1000), num(bars.spacing * 100, 1), num(bars.length, 2),
                      num(bars.mass, 2), d.ok() ? "atende" : "não atende",
                      d.settlements.empty() && !f.elastic() ? QString() : num(d.settlement * 1000, 2)});
            }
        }
    }

    if (std::any_of(m.footings().begin(), m.footings().end(), [](const auto& f) { return f.second.kind == model::FootingKind::Raft; })) {
        title("RADIERS");
        line({"Radier", "Lado X (cm)", "Lado Y (cm)", "h (cm)", "Tensão (kPa)", "Admissível (kPa)", "Face", "Direção", "Md (kN.m/m)", "As (cm2/m)", "Barras",
              "Bitola (mm)", "Espaçamento (cm)", "Comprimento (m)", "Reforços", "Massa com reforços (kg)", "Situação", "Recalque (mm)"});
        for (const auto& [id, d] : doc.footingDesigns()) {
            const auto& f = m.footings().at(id);
            if (!d.raft) continue;
            for (std::size_t face = 0; face < 2; ++face)
                for (std::size_t way = 0; way < 2; ++way) {
                    const auto& mesh = d.raft->mesh[face][way];
                    int extra = 0;
                    double mass = mesh.mass;
                    for (const auto& p : d.raft->patches)
                        if (p.face == static_cast<int>(face) && p.way == static_cast<int>(way)) extra += p.bars, mass += p.mass;
                    line({QString::fromStdString(foundations::nameOf(f)), num(f.a * 100, 0), num(f.b * 100, 0), num(f.h * 100, 0), num(d.peak / 1000, 1), num(f.soil / 1000, 1),
                          face ? "em cima" : "embaixo", way ? "Y" : "X", num(mesh.md / 1000, 2), num(mesh.required * 1e4, 2), QString::number(mesh.bars), trimmed(mesh.diameter * 1000),
                          num(mesh.spacing * 100, 1), num(mesh.length(), 2), QString::number(extra), num(mass, 2), d.ok() ? "atende" : "não atende", num(d.settlement * 1000, 2)});
                }
        }
        title("PUNÇÃO NOS RADIERS");
        line({"Radier", "Pilar", "Posição", "FSd (kN)", "d (cm)", "rho (%)", "tSd C (MPa)", "tRd2 (MPa)", "tSd C' (MPa)", "tRd1 (MPa)", "Conectores", "Recalque (mm)", "Situação"});
        for (const auto& [id, d] : doc.footingDesigns()) {
            if (!d.raft) continue;
            const auto& f = m.footings().at(id);
            const auto plan = foundations::layoutOf(m, f);
            for (std::size_t i = 0; i < d.raft->columns.size(); ++i) {
                const auto& r = d.raft->columns[i].result;
                const char* where[] = {"interno", "borda", "canto"};
                line({QString::fromStdString(foundations::nameOf(f)), name(m, plan.pillars[i].column), where[static_cast<int>(r.place)], num(r.force / 1000, 1), num(r.d * 100, 1),
                      num(r.rho * 100, 2), num(r.tauFace / 1e6, 2), num(r.limitFace / 1e6, 2), num(r.tau / 1e6, 2), num(r.plain / 1e6, 2), QString::number(r.studs.count()),
                      num(d.sunk[i] * 1000, 2), r.failures.empty() ? "atende" : "não atende"});
            }
        }
    }

    const bool caps = std::any_of(m.footings().begin(), m.footings().end(),
                                  [](const auto& f) { return f.second.kind == model::FootingKind::PileCap; });
    if (caps) {
        title("BLOCOS SOBRE ESTACAS");
        line({"Bloco", "Pilar", "Estacas", "Diâmetro (cm)", "Entre eixos (cm)", "h (cm)", "Estaca mais carregada (kN)", "Admissível (kN)",
              "Armadura", "Barras", "Bitola (mm)", "Espaçamento (cm)", "Comprimento (m)", "Massa (kg)", "Situação"});
        for (const auto& [id, d] : doc.footingDesigns()) {
            const auto& f = m.footings().at(id);
            if (f.kind != model::FootingKind::PileCap) continue;
            for (const auto& bar : d.bars)
                line({QString::fromStdString(foundations::nameOf(f)), d.column ? name(m, d.column) : QString(), QString::number(f.piles),
                      num(f.pileDiameter * 100, 0), num(f.pileSpacing * 100, 0), num(f.h * 100, 0), num(d.pilePeak / 1000, 1),
                      num(f.pileLoad / 1000, 1), QString::fromStdString(bar.place), QString::number(bar.quantity), trimmed(bar.diameter * 1000),
                      num(bar.spacing * 100, 1), num(bar.length, 2), num(bar.mass(), 2), d.ok() ? "atende" : "não atende"});
        }
    }

    if (std::any_of(doc.footingDesigns().begin(), doc.footingDesigns().end(), [](const auto& d) { return !d.second.starters.empty(); })) {
        title("ARRANQUES DOS PILARES");
        line({"Fundação", "Pilar", "Barras", "Bitola (mm)", "Dentro da fundação (cm)", "Pé (cm)", "Traspasse (cm)", "Comprimento (m)", "Estribos",
              "Bitola do estribo (mm)"});
        for (const auto& [id, d] : doc.footingDesigns())
            for (const auto& s : d.starters)
                line({QString::fromStdString(foundations::nameOf(m.footings().at(id))), name(m, s.column), QString::number(s.bars), trimmed(s.diameter * 1000),
                      num(s.down * 100, 0), num(s.leg * 100, 0), num(s.up * 100, 0), num(s.length(), 2), QString::number(s.stirrups), trimmed(s.phiStirrup * 1000)});
    }

    const auto t = doc.takeoff();
    const auto purchase = concrete::completed(doc.purchase(), t, m);
    title("CONCRETO E OUTROS MATERIAIS");
    line({"Material", "Volume (m3)", "Massa (t)", "Preço (R$)", "Unidade", "Custo (R$)"});
    for (const auto& item : t.materials) {
        const auto price = purchase.materials.find(item.name);
        const auto cost = concrete::materialCost(m, item, purchase);
        line({QString::fromStdString(item.name), num(item.volume, 3), num(item.mass / 1000, 3),
              price == purchase.materials.end() ? QString() : num(price->second, 2),
              concrete::pricedByVolume(m, item.material) ? "m3" : "kg", cost ? num(*cost, 2) : QString()});
    }
    for (const auto& item : t.supplies) {
        const auto price = purchase.materials.find(item.name);
        const auto cost = concrete::supplyCost(item, purchase);
        line({QString::fromStdString(item.name), num(item.quantity, 2) + (item.unit == "m" ? " m" : " m3"), num(item.mass / 1000, 3),
              price == purchase.materials.end() ? QString() : num(price->second, 2), item.unit == "m" ? "m" : "m3", cost ? num(*cost, 2) : QString()});
    }
    for (const auto& item : t.connections) {
        const auto price = purchase.materials.find(item.name);
        const auto cost = concrete::supplyCost(item, purchase);
        line({QString::fromStdString(item.name), num(item.quantity, item.unit == "un" ? 0 : 1) + " " + QString::fromStdString(item.unit), num(item.mass / 1000, 3),
              price == purchase.materials.end() ? QString() : num(price->second, 2), QString::fromStdString(item.unit), cost ? num(*cost, 2) : QString()});
    }
    title("AÇO POR BITOLA");
    const auto& cuts = doc.cutting(t);
    line({"Bitola (mm)", "Categoria", "Comprimento (m)", "Massa (kg)", "Barras de " + num(purchase.stock, 2) + " m",
          "Massa a comprar (kg)", "Preço (R$/kg)", "Custo (R$)"});
    for (const auto& item : t.steel) {
        const auto key = concrete::steelKey(item.diameter, item.grade);
        const auto price = purchase.steel.find(key);
        for (const auto& g : cuts) {
            if (concrete::steelKey(g.diameter, g.grade) != key) continue;
            const auto cost = concrete::steelCost(item.diameter, item.grade, g.boughtMass, purchase);
            line({trimmed(item.diameter * 1000), QString("CA-%1").arg(item.grade / 10), num(item.length, 1),
                  num(item.mass, 1), QString::number(g.plan.bars), num(g.boughtMass, 1),
                  price == purchase.steel.end() ? QString() : num(price->second, 2), cost ? num(*cost, 2) : QString()});
        }
    }
    if (!cuts.empty()) {
        title("LISTA DE CORTE");
        line({"Bitola (mm)", "Categoria", "Tipo", "Comprimento (cm)", "Quantidade", "Onde"});
        for (const auto& g : cuts)
            for (const auto* list : {&g.bars, &g.stirrups})
                for (const auto& cut : *list) {
                    QStringList marks;
                    for (const auto& mark : cut.marks) marks << QString::fromStdString(mark);
                    line({trimmed(g.diameter * 1000), QString("CA-%1").arg(g.grade / 10), cut.stirrup ? "estribo" : "barra",
                          QString::number(cut.length), QString::number(cut.quantity), marks.join(" / ")});
                }
        title("COMO CORTAR AS BARRAS");
        line({"Bitola (mm)", "Categoria", "Barras", "Cortes em cada uma (cm)", "Sobra (cm)"});
        for (const auto& g : cuts)
            for (const auto& p : g.plan.patterns) {
                QStringList list;
                for (const auto& cut : p.cuts) list << QString("%1x%2").arg(cut.quantity).arg(cut.length);
                line({trimmed(g.diameter * 1000), QString("CA-%1").arg(g.grade / 10), QString::number(p.times),
                      list.join(" + "), QString::number(p.left)});
            }
    }
    return out;
}

QString writeCsv(const Document& document, const QString& path) {
    if (!document.solved()) return "Calcule a estrutura (F5) antes de exportar os resultados.";
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return "Não foi possível gravar o arquivo: " + file.errorString();
    file.write("\xEF\xBB\xBF");  // o Excel reconhece os acentos
    file.write(resultsCsv(document).toUtf8());
    if (!file.commit()) return "Não foi possível gravar o arquivo: " + file.errorString();
    return {};
}
}
