#include "visualization/Diagram.h"

#include "core/units/Number.h"

#include <QColor>
#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

namespace viga::ui {
namespace {
using solver::Quantity;

// Até duas casas, vírgula decimal, sem zeros sobrando.
QString number(double v) {
    QString text = QString::number(v, 'f', 2);
    while (text.endsWith('0')) text.chop(1);
    if (text.endsWith('.')) text.chop(1);
    if (text == "-0") text = "0";
    return text.replace('.', ',').replace('-', QChar(0x2212));
}

bool curved(const solver::Piece& p, Quantity quantity) {
    const auto c = p.polynomial(quantity);
    return c[2] != 0 || c[3] != 0 || c[4] != 0 || c[5] != 0;
}
}

QColor diagramColor(Plot plot) {
    switch (plot) {
    case Plot::Shear: return {20, 90, 170};
    case Plot::Axial: return {120, 60, 150};
    case Plot::Deformed: return {20, 130, 60};
    case Plot::Rotation: return {150, 100, 20};
    case Plot::Buckling: return {200, 90, 0};
    default: return {180, 50, 40};
    }
}

namespace {
// Em pórticos, o diagrama encolhe com as barras na tela, para não encobrir as vizinhas.
double diagramHeight(const solver::Results& r, const view::Camera& camera) {
    if (r.horizontal) return kDiagramHeight;
    std::map<int, double> lengths;
    for (const auto& p : r.pieces) lengths[p.element] = std::max(lengths[p.element], p.s1 * camera.scale());
    std::vector<double> sorted;
    for (const auto& [element, length] : lengths) sorted.push_back(length);
    std::nth_element(sorted.begin(), sorted.begin() + sorted.size() / 2, sorted.end());
    return std::clamp(0.6 * sorted[sorted.size() / 2], 28.0, kDiagramHeight);
}
}

DiagramLayout layoutEnvelope(const model::StructuralModel& m, const solver::Results& r, const solver::Envelope& env,
                             Plot plot, const view::Camera& camera, double scale, const QFontMetricsF& font) {
    DiagramLayout out;
    if (r.pieces.empty() || env.high.size() != r.pieces.size()) return out;
    const auto effort = static_cast<std::size_t>(plot == Plot::Shear    ? solver::Effort::ShearY
                                                 : plot == Plot::Moment ? solver::Effort::MomentZ
                                                                        : solver::Effort::Axial);
    double largest = 0;
    model::ElementId highest = 0, lowest = 0;
    double top = -1e300, bottom = 1e300;
    for (const auto& bar : env.bars) {
        if (bar.max[effort].value > top) top = bar.max[effort].value, highest = bar.element;
        if (bar.min[effort].value < bottom) bottom = bar.min[effort].value, lowest = bar.element;
    }
    largest = std::max(std::abs(top), std::abs(bottom));
    out.pixels = largest > 0 ? diagramHeight(r, camera) * scale / largest : 0;
    const double direction = plot == Plot::Moment ? -1 : 1;
    const auto baseAt = [&](const solver::Piece& p, double s) {
        return camera.toScreen({p.ox + p.cx * s, p.oy + p.cy * s});
    };
    const auto normal = [](const solver::Piece& p) { return QPointF(-p.cy, -p.cx); };
    for (std::size_t i = 0; i < r.pieces.size(); ++i) {
        const auto& p = r.pieces[i];
        const auto at = [&](std::size_t k, double value) {
            const double s = p.s0 + (p.s1 - p.s0) * static_cast<double>(k) / (solver::kEnvelopeSamples - 1);
            return baseAt(p, s) + normal(p) * (direction * value * out.pixels);
        };
        for (const auto* curve : {&env.high[i][effort], &env.low[i][effort]}) {
            out.area.moveTo(baseAt(p, p.s0));
            for (std::size_t k = 0; k < solver::kEnvelopeSamples; ++k) out.area.lineTo(at(k, (*curve)[k]));
            out.area.lineTo(baseAt(p, p.s1));
        }
    }
    const QString unit = plot == Plot::Moment ? "kN·m" : "kN";
    out.title << QString("Envoltória ELU — %1 (%2), valores de cálculo")
                     .arg(plot == Plot::Shear ? "cortante" : plot == Plot::Moment ? "momento fletor" : "normal", unit);
    out.title << QString("Máximo: %1 %2 em %3     Mínimo: %4 %2 em %5")
                     .arg(number(units::toKilo(top)), unit, QString::fromStdString(m.elementName(highest)),
                          number(units::toKilo(bottom)), QString::fromStdString(m.elementName(lowest)));
    for (const auto& bar : env.bars) {
        const solver::Piece* place = nullptr;
        for (const auto& p : r.pieces)
            if (p.element == bar.element && !place) place = &p;
        if (!place) continue;
        for (const auto* limit : {&bar.max[effort], &bar.min[effort]}) {
            DiagramLabel label;
            label.text = number(units::toKilo(limit->value));
            if (label.text == "0" || std::abs(limit->value) < 0.02 * largest) continue;
            label.value = limit->value;
            label.base = baseAt(*place, limit->at);
            label.x = place->ox + place->cx * limit->at;
            label.point = label.base + normal(*place) * (direction * limit->value * out.pixels);
            label.extreme = limit->value == top || limit->value == bottom;
            const double width = font.horizontalAdvance(label.text) * (label.extreme ? 1.12 : 1.0) + 4;
            const double height = font.height();
            const QPointF outward = normal(*place) * (direction * limit->value > 0 ? 1 : -1);
            const QPointF center =
                label.point + QPointF(outward.x() * (width / 2 + 2), outward.y() * (height / 2 + 2));
            label.box = QRectF(center.x() - width / 2, center.y() - height / 2, width, height);
            const auto overlaps = [&] {
                return std::any_of(out.labels.begin(), out.labels.end(),
                                   [&](const DiagramLabel& o) { return o.box.intersects(label.box); });
            };
            for (int tries = 0; tries < 6 && overlaps(); ++tries) label.box.translate(outward * (height + 1));
            if (!label.extreme && overlaps()) continue;
            out.labels << label;
        }
    }
    return out;
}

DiagramLayout layoutDiagram(const model::StructuralModel& m, const solver::Results& r, Plot plot,
                            const view::Camera& camera, double scale, const QFontMetricsF& font, int mode) {
    DiagramLayout out;
    const bool buckling = plot == Plot::Buckling;
    if (plot == Plot::Structure || plot == Plot::Detailing || r.pieces.empty() || (buckling && r.modes.empty())) return out;
    const int count = static_cast<int>(r.modes.size());
    mode = std::clamp(mode, 0, std::max(count - 1, 0));
    const auto& pieces = buckling ? r.modes[mode].pieces : r.pieces;
    const bool deformed = plot == Plot::Deformed || buckling;
    const Quantity quantity = plot == Plot::Shear    ? Quantity::Shear
                              : plot == Plot::Moment ? Quantity::Moment
                              : plot == Plot::Axial  ? Quantity::Axial
                              : deformed             ? Quantity::Deflection
                                                     : Quantity::Rotation;
    const auto& max = plot == Plot::Shear    ? r.maxShear
                      : plot == Plot::Moment ? r.maxMoment
                      : plot == Plot::Axial  ? r.maxAxial
                      : deformed             ? r.maxDeflection
                                             : r.maxRotation;
    const auto& min = plot == Plot::Shear    ? r.minShear
                      : plot == Plot::Moment ? r.minMoment
                      : plot == Plot::Axial  ? r.minAxial
                      : deformed             ? r.minDeflection
                                             : r.minRotation;
    const auto shown = [&](double v) {
        return deformed || plot == Plot::Rotation ? units::toMilli(v) : units::toKilo(v);
    };

    // Maior ordenada (ou maior deslocamento) define a escala.
    double largest = buckling ? 0 : std::max(std::abs(max.value), std::abs(min.value));
    if (deformed)
        for (const auto& p : pieces)
            for (int i = 0; i <= 16; ++i) {
                const double s = p.s0 + (p.s1 - p.s0) * i / 16;
                largest = std::max(largest, std::hypot(p.axialDisplacement(s), p.deflection(s)));
            }
    // Grandes deslocamentos, quando visíveis, são desenhados em escala real.
    const bool real = plot == Plot::Deformed && r.type == solver::AnalysisType::LargeDisplacement &&
                      largest * camera.scale() >= 20;
    const double height = diagramHeight(r, camera);
    const double pixels = real ? camera.scale() * scale : largest > 0 ? height * scale / largest : 0;
    out.pixels = pixels;
    const double direction = plot == Plot::Moment ? -1 : 1;  // momento positivo do lado -y local

    const auto baseAt = [&](const solver::Piece& p, double s) {
        return camera.toScreen({p.ox + p.cx * s, p.oy + p.cy * s});
    };
    // Eixos da barra na tela (y cresce para baixo).
    const auto tangent = [](const solver::Piece& p) { return QPointF(p.cx, -p.cy); };
    const auto normal = [](const solver::Piece& p) { return QPointF(-p.cy, -p.cx); };
    const auto pointAt = [&](const solver::Piece& p, double s) {
        QPointF point = baseAt(p, s);
        if (deformed)
            point += (tangent(p) * p.axialDisplacement(s) + normal(p) * p.deflection(s)) * pixels;
        else
            point += normal(p) * (direction * p.value(quantity, s) * pixels);
        return point;
    };

    // Um contorno por trecho contínuo: divisões entre elementos não viram linhas.
    out.filled = !deformed;
    const solver::Piece* previous = nullptr;
    const auto close = [&] {
        if (previous && !deformed) out.area.lineTo(baseAt(*previous, previous->s1));
    };
    for (const auto& piece : pieces) {
        bool joined = false;
        if (previous) {
            const QPointF gap = baseAt(piece, piece.s0) - baseAt(*previous, previous->s1);
            joined = std::hypot(gap.x(), gap.y()) < 0.5 && std::abs(piece.cx - previous->cx) < 1e-9 &&
                     std::abs(piece.cy - previous->cy) < 1e-9;
            if (joined && deformed) {  // uma ligação liberada faz um degrau
                const QPointF step = pointAt(piece, piece.s0) - pointAt(*previous, previous->s1);
                joined = std::hypot(step.x(), step.y()) < 0.5;
            }
        }
        if (!joined) {
            close();
            out.area.moveTo(deformed ? pointAt(piece, piece.s0) : baseAt(piece, piece.s0));
        }
        const bool curve = deformed || curved(piece, quantity);
        const int steps = curve ? 32 : 1;
        for (int i = 0; i <= steps; ++i)
            out.area.lineTo(pointAt(piece, piece.s0 + (piece.s1 - piece.s0) * i / steps));
        previous = &piece;
    }
    close();

    if (buckling) {  // a forma do modo não tem escala: não há valores a marcar
        out.title << QString("Flambagem — modo %1 de %2: fator crítico λ = %3").arg(mode + 1).arg(count)
                         .arg(number(r.modes[mode].factor));
        out.title << QString("A estrutura flamba com as cargas atuais multiplicadas por λ; forma sem escala");
        return out;
    }

    const QString unit = plot == Plot::Moment     ? "kN·m"
                         : deformed               ? "mm"
                         : plot == Plot::Rotation ? "mrad"
                                                  : "kN";
    const auto where = [&](const solver::Extreme& e) {
        return r.horizontal ? QString("em X = %1 m").arg(number(e.x))
                            : QString("em %1, a %2 m do início").arg(QString::fromStdString(m.elementName(e.element)), number(e.s));
    };
    if (plot == Plot::Shear)
        out.title << (r.horizontal ? QString("DEC — esforço cortante (kN), positivo acima da viga")
                                   : QString("DEC — esforço cortante (kN), positivo no lado +y de cada barra"));
    else if (plot == Plot::Moment)
        out.title << QString("DMF — momento fletor (kN·m), desenhado no lado tracionado");
    else if (plot == Plot::Axial)
        out.title << QString("DEN — esforço normal (kN), tração positiva");
    else if (deformed)
        out.title << QString("Linha elástica — flecha (mm, perpendicular à barra); %1")
                         .arg(real && scale == 1 ? "deslocamentos em escala real" : "desenho ampliado");
    else
        out.title << QString("Rotações (mrad), anti-horário positivo");
    const double peak = std::max(std::abs(max.value), std::abs(min.value));
    if (deformed) {
        const auto& worst = std::abs(max.value) > std::abs(min.value) ? max : min;
        out.title << QString("Maior flecha: %1 mm %2").arg(number(shown(std::abs(worst.value))), where(worst));
    } else {
        out.title << QString("Máximo: %1 %2 %3     Mínimo: %4 %2 %5")
                         .arg(number(shown(max.value)), unit, where(max), number(shown(min.value)), where(min));
    }

    bool markedMax = false, markedMin = false;
    for (const auto& k : solver::keyPoints(r, quantity)) {
        const solver::Piece& p = r.pieces[k.piece];
        DiagramLabel label;
        label.text = number(shown(k.value));
        // Na linha elástica, deslocamentos desprezíveis só atrapalham a leitura.
        if (label.text == "0" || (deformed && std::abs(k.value) < 0.05 * peak)) continue;
        label.value = k.value;
        label.x = k.x;
        label.base = baseAt(p, k.s);
        label.point = pointAt(p, k.s);
        const double tolerance = 1e-6 * peak;
        if (!markedMax && std::abs(k.value - max.value) <= tolerance && std::abs(k.x - max.x) <= 1e-6)
            label.extreme = markedMax = true;
        else if (!markedMin && std::abs(k.value - min.value) <= tolerance && std::abs(k.x - min.x) <= 1e-6)
            label.extreme = markedMin = true;

        // Valor do lado de fora do diagrama; nos saltos, um de cada lado.
        const double width = font.horizontalAdvance(label.text) * (label.extreme ? 1.12 : 1.0) + 4;
        const double height = font.height();
        const QPointF outward = normal(p) * (direction * k.value > 0 ? 1 : -1);
        const QPointF center = label.point +
                               QPointF(outward.x() * (width / 2 + 2), outward.y() * (height / 2 + 2)) +
                               tangent(p) * (k.side * (width / 2 + 2));
        label.box = QRectF(center.x() - width / 2, center.y() - height / 2, width, height);
        const auto overlaps = [&] {
            return std::any_of(out.labels.begin(), out.labels.end(), [&](const DiagramLabel& o) {
                return o.box.intersects(label.box);
            });
        };
        for (int tries = 0; tries < 6 && overlaps(); ++tries) label.box.translate(outward * (height + 1));
        // Em um pórtico visto de longe, um valor sem espaço é omitido; aproxime para vê-lo.
        if (!r.horizontal && !label.extreme && overlaps()) continue;
        out.labels << label;
    }
    return out;
}
}
