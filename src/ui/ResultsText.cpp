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
QString sideSense(double v) { return v > 0 ? "para a direita" : v < 0 ? "para a esquerda" : ""; }
QString momentSense(double v) { return v > 0 ? "anti-horário" : v < 0 ? "horário" : ""; }
}

QString resultsHtml(const solver::Results& r) {
    QString html = "<b>Reações de apoio</b><table>" +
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
        return r.horizontal ? number(e.x) : QString("E%1, %2").arg(e.element).arg(number(e.s));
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
    html += "</table><p>O cálculo é linear e não inclui peso próprio nem deformação por cortante.</p>";
    for (const auto& note : r.notes) html += "<p><i>" + QString::fromStdString(note).toHtmlEscaped() + "</i></p>";
    return html;
}
}
