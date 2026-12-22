#include "ui/ResultsText.h"

#include "core/units/Number.h"

#include <cmath>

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
QString momentSense(double v) { return v > 0 ? "anti-horário" : v < 0 ? "horário" : ""; }
}

QString resultsHtml(const solver::Results& r) {
    QString html = "<b>Reações de apoio</b><table>" +
                   row({"Nó", "Força vertical (kN)", "", "Momento (kN·m)", ""}, "th");
    for (const auto& x : r.reactions)
        html += row({QString("N%1").arg(x.node),
                     x.hasForce ? number(units::toKilo(std::abs(x.force))) : "—",
                     x.hasForce ? forceSense(x.force) : "",
                     x.hasMoment ? number(units::toKilo(std::abs(x.moment))) : "—",
                     x.hasMoment ? momentSense(x.moment) : ""});
    html += "</table><br><b>Esforços extremos</b><table>" + row({"", "Valor", "em X (m)"}, "th");
    const auto extreme = [&](const QString& name, const solver::Extreme& e, const QString& unit) {
        return row({name, number(units::toKilo(e.value)) + " " + unit, number(e.x)});
    };
    html += extreme("Cortante máximo", r.maxShear, "kN") + extreme("Cortante mínimo", r.minShear, "kN") +
            extreme("Momento máximo", r.maxMoment, "kN·m") + extreme("Momento mínimo", r.minMoment, "kN·m");
    html += "</table><p>Momento positivo traciona a fibra de baixo.</p>"
            "<b>Deslocamentos nos nós</b><table>" +
            row({"Nó", "Vertical (mm, + para cima)", "Rotação (mrad, + anti-horário)"}, "th");
    for (const auto& d : r.displacements) {
        QString rotation = number(units::toMilli(d.rotationLeft));
        if (d.rotationLeft != d.rotationRight)  // rótula
            rotation += " à esquerda; " + number(units::toMilli(d.rotationRight)) + " à direita";
        html += row({QString("N%1").arg(d.node), number(units::toMilli(d.v)), rotation});
    }
    html += "</table><p>A maior flecha pode estar entre dois nós. O cálculo não inclui peso próprio "
            "nem deformação por cortante.</p>";
    for (const auto& note : r.notes) html += "<p><i>" + QString::fromStdString(note).toHtmlEscaped() + "</i></p>";
    return html;
}
}
