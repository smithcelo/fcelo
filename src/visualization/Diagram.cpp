#include "visualization/Diagram.h"

#include "core/units/Number.h"

#include <QColor>
#include <algorithm>
#include <cmath>

namespace viga::ui {
namespace {
// Até duas casas, vírgula decimal, sem zeros sobrando.
QString number(double v) {
    QString text = QString::number(v, 'f', 2);
    while (text.endsWith('0')) text.chop(1);
    if (text.endsWith('.')) text.chop(1);
    if (text == "-0") text = "0";
    return text.replace('.', ',').replace('-', QChar(0x2212));
}
}

QColor diagramColor(Plot plot) { return plot == Plot::Shear ? QColor(20, 90, 170) : QColor(180, 50, 40); }

DiagramLayout layoutDiagram(const solver::Results& r, Plot plot, const view::Camera& camera, double scale,
                            const QFontMetricsF& font) {
    DiagramLayout out;
    if (plot == Plot::Structure || r.pieces.empty()) return out;
    const bool moment = plot == Plot::Moment;
    const auto& max = moment ? r.maxMoment : r.maxShear;
    const auto& min = moment ? r.minMoment : r.minShear;
    const double largest = std::max(std::abs(max.value), std::abs(min.value));
    const double pixels = largest > 0 ? kDiagramHeight * scale / largest : 0;
    // Cortante positivo para cima; momento positivo para baixo (tela: y cresce para baixo).
    const double direction = moment ? 1 : -1;
    const auto screen = [&](double x, double value) {
        return camera.toScreen({x, 0}) + QPointF(0, direction * value * pixels);
    };

    // Um contorno por trecho contínuo de viga: divisões entre elementos não viram linhas.
    double drawnTo = 0;
    bool open = false;
    for (const auto& piece : r.pieces) {
        const auto value = [&](double x) { return moment ? piece.moment(x) : piece.shear(x); };
        const int steps = moment && piece.q != 0 ? 32 : 1;
        if (open && piece.x0 - drawnTo > 1e-9) {  // há um vão sem viga
            out.area.lineTo(camera.toScreen({drawnTo, 0}));
            open = false;
        }
        if (!open) out.area.moveTo(camera.toScreen({piece.x0, 0}));
        open = true;
        drawnTo = piece.x1;
        for (int i = 0; i <= steps; ++i) {
            const double x = piece.x0 + (piece.x1 - piece.x0) * i / steps;
            out.area.lineTo(screen(x, value(x)));
        }
    }
    out.area.lineTo(camera.toScreen({drawnTo, 0}));

    const QString unit = moment ? "kN·m" : "kN";
    out.title << (moment ? QString("DMF — momento fletor (kN·m), desenhado no lado tracionado")
                         : QString("DEC — esforço cortante (kN), positivo acima da viga"));
    out.title << QString("Máximo: %1 %2 em X = %3 m     Mínimo: %4 %2 em X = %5 m")
                     .arg(number(units::toKilo(max.value)), unit, number(max.x), number(units::toKilo(min.value)), number(min.x));

    bool markedMax = false, markedMin = false;
    for (const auto& k : solver::keyPoints(r, moment)) {
        DiagramLabel label;
        label.text = number(units::toKilo(k.value));
        label.value = k.value;
        label.x = k.x;
        label.point = screen(k.x, k.value);
        const double tolerance = 1e-6 * std::max(1.0, largest);
        if (!markedMax && std::abs(k.value - max.value) <= tolerance && std::abs(k.x - max.x) <= 1e-9)
            label.extreme = markedMax = true;
        else if (!markedMin && std::abs(k.value - min.value) <= tolerance && std::abs(k.x - min.x) <= 1e-9)
            label.extreme = markedMin = true;

        // Valor do lado de fora do diagrama; nos saltos, um de cada lado.
        const double width = font.horizontalAdvance(label.text) * (label.extreme ? 1.12 : 1.0) + 4;
        const double height = font.height();
        const double outward = direction * k.value > 0 ? 1 : -1;
        double left = label.point.x() - width / 2;
        if (k.side < 0) left = label.point.x() - width - 2;
        if (k.side > 0) left = label.point.x() + 2;
        double top = outward > 0 ? label.point.y() + 2 : label.point.y() - height - 2;
        label.box = QRectF(left, top, width, height);
        for (int tries = 0; tries < 6; ++tries) {
            const bool overlaps = std::any_of(out.labels.begin(), out.labels.end(), [&](const DiagramLabel& o) {
                return o.box.intersects(label.box);
            });
            if (!overlaps) break;
            label.box.translate(0, outward * (height + 1));
        }
        out.labels << label;
    }
    return out;
}
}
