#include "ui/PasteTool.h"

#include "core/model/Axes.h"

#include <QCoreApplication>
#include <QLineF>
#include <array>
#include <cmath>

namespace viga::ui {
using model::Point3;

Point3 pointedOffset(const Pasting& pasting, Point3 base, QPointF cursor, const ScreenMap& screen,
                     const std::optional<Point3>& node, const std::optional<Point3>& loose, double spacing,
                     bool upright) {
    const auto snapped = [spacing](double v) { return spacing > 0 ? std::round(v / spacing) * spacing : v; };
    if (pasting.axis == Pasting::Axis::Free) {
        if (node) return {node->x - base.x, node->y - base.y, node->z - base.z};
        if (!loose) return {};
        return {snapped(loose->x - base.x), snapped(loose->y - base.y), snapped(loose->z - base.z)};
    }
    const std::array<Point3, 3> axes{Point3{1, 0, 0}, Point3{0, 1, 0}, Point3{0, 0, 1}};
    const std::array<double, 3> toNode = node ? std::array<double, 3>{node->x - base.x, node->y - base.y,
                                                                      node->z - base.z}
                                              : std::array<double, 3>{};
    // Um nó que difere do ponto de pega em uma só coordenada já diz o eixo.
    int only = -1;
    if (node && pasting.axis == Pasting::Axis::Auto) {
        int differing = 0;
        for (int i = 0; i < 3; ++i)
            if (std::abs(toNode[i]) > model::kCoincidence) ++differing, only = i;
        if (differing != 1) only = -1;
    }
    const QPointF origin = screen(base), pointer = cursor - origin;
    int chosen = -1;
    double value = 0, nearest = 0;
    for (int i = 0; i < 3; ++i) {
        if (pasting.axis != Pasting::Axis::Auto && i != static_cast<int>(pasting.axis) - 1) continue;
        if (only >= 0 && i != only) continue;
        if (upright && i == 2 && pasting.axis == Pasting::Axis::Auto) continue;
        const QPointF unit = screen({base.x + axes[i].x, base.y + axes[i].y, base.z + axes[i].z}) - origin;
        const double squared = QPointF::dotProduct(unit, unit);
        if (squared < 1) continue;  // eixo perpendicular à tela
        const double t = QPointF::dotProduct(pointer, unit) / squared;
        const QPointF off = pointer - unit * t;
        const double distance = std::hypot(off.x(), off.y());
        if (chosen < 0 || distance < nearest) chosen = i, value = t, nearest = distance;
    }
    if (chosen < 0) return {};
    value = node ? toNode[chosen] : snapped(value);
    return {axes[chosen].x * value, axes[chosen].y * value, axes[chosen].z * value};
}

void aim(Document& document, const view::Placed& at, QPointF cursor, const ScreenMap& screen, Point3 away) {
    const auto& now = *document.pasting();
    const bool line = now.mode == Pasting::Mode::Turn || now.axis == Pasting::Axis::Free;
    Point3 pointed;
    if (now.pivot) {
        if (line) pointed = {at.point.x - now.pivot->x, at.point.y - now.pivot->y, at.point.z - now.pivot->z};
        // Vista de cima ou inclinada: espelhar é para um dos lados, e não de cabeça para baixo.
        else pointed = pointedOffset(now, *now.pivot, cursor, screen, {}, {}, 0, away.z > 0.5);
    }
    const double step = document.snap().enabled ? 15 : 0;
    document.editPaste([&](Pasting& p) { p.candidate = at.point, p.pointed = pointed, p.away = away, p.exact = at.exact(), p.step = step; });
}

namespace {
QString metres(double v) { return QString::number(std::abs(v) < 0.0005 ? 0.0 : v, 'f', 2).replace('.', ','); }

// O plano do espelho, do tamanho do trecho: de frente ou de cima, uma linha. Devolve onde ele termina, em cima.
QPointF drawMirror(QPainter& p, const model::Fragment& piece, const model::Motion& motion, Point3 pivot, const ScreenMap& screen) {
    // Duas direções do plano: a mais vertical possível e a perpendicular a ela.
    Point3 n;
    for (const Point3 e : {Point3{1, 0, 0}, Point3{0, 1, 0}, Point3{0, 0, 1}}) {
        const Point3 r = motion.direction(e);  // e - r = 2 (e·n) n
        const Point3 v{e.x - r.x, e.y - r.y, e.z - r.z};
        if (std::hypot(v.x, v.y, v.z) > std::hypot(n.x, n.y, n.z)) n = v;
    }
    const auto unit = [](Point3 v) { return model::scaled(v, 1 / std::sqrt(model::dot(v, v))); };
    n = unit(n);
    const Point3 u = unit(model::cross(n, std::abs(n.z) > 0.9 ? Point3{0, 1, 0} : Point3{0, 0, 1})), v = model::cross(n, u);
    double lo[2] = {0, 0}, hi[2] = {0, 0};
    for (const auto& vertex : piece.vertices) {
        const Point3 d{vertex.at.x - pivot.x, vertex.at.y - pivot.y, vertex.at.z - pivot.z};
        const double s[2] = {model::dot(d, u), model::dot(d, v)};
        for (int i = 0; i < 2; ++i) lo[i] = std::min(lo[i], s[i]), hi[i] = std::max(hi[i], s[i]);
    }
    const double margin = 0.08 * std::max({hi[0] - lo[0], hi[1] - lo[1], 2.0});
    QPolygonF shape;
    for (const auto& [i, j] : {std::pair{0, 0}, std::pair{1, 0}, std::pair{1, 1}, std::pair{0, 1}}) {
        const double a = i ? hi[0] + margin : lo[0] - margin, b = j ? hi[1] + margin : lo[1] - margin;
        shape << screen(model::sum(pivot, model::sum(model::scaled(u, a), model::scaled(v, b))));
    }
    const QColor ink(190, 60, 150);
    p.setPen(QPen(ink, 1.6, Qt::DashDotLine));
    p.setBrush(QColor(ink.red(), ink.green(), ink.blue(), 22));
    p.drawPolygon(shape);
    const QRectF box = shape.boundingRect();
    return {box.center().x(), box.top()};
}
}

void drawGhost(QPainter& p, const Document& document, const ScreenMap& screen) {
    const auto& pasting = document.pasting();
    const auto* fragment = document.pasted();
    if (!fragment || !pasting) return;
    const bool move = pasting->mode == Pasting::Mode::Move, mirror = pasting->mode == Pasting::Mode::Mirror;
    const Point3 offset = pasting->offset();
    const auto motion = pasting->motion();
    const QColor ink(20, 100, 220);
    p.save();
    QPointF top;
    if (mirror && motion) top = drawMirror(p, *fragment, *motion, motion->pivot, screen);
    const int copies = move || motion ? (mirror ? 1 : pasting->copies) : 0;
    for (int copy = 1; copy <= copies; ++copy) {
        const auto carried = move ? model::Motion{} : motion->power(copy);
        const auto placed = [&](Point3 q) {
            return move ? Point3{q.x + offset.x * copy, q.y + offset.y * copy, q.z + offset.z * copy} : carried(q);
        };
        const auto at = [&](Point3 q) { return screen(placed(q)); };
        p.setPen(QPen(ink, 2.5, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        for (const auto& bar : fragment->bars)
            p.drawLine(at(fragment->vertices[bar.a].at), at(fragment->vertices[bar.b].at));
        p.setPen(QPen(ink, 1.5));
        for (const auto& v : fragment->vertices) {
            const QPointF c = at(v.at);
            if (v.create) p.drawEllipse(c, 4, 4);
            // Como na colagem: o apoio não cai sobre um nó que já é da estrutura.
            const auto node = document.model().nodeAtPoint(placed(v.at));
            const bool occupied = !fragment->bars.empty() && node && !document.model().elementsOf(*node).empty();
            if (v.support && pasting->options.supports && !occupied)
                p.drawPolygon(QPolygonF{c, c + QPointF(-8, 13), c + QPointF(8, 13)});
        }
        if (!pasting->options.loads) continue;
        for (const auto& load : fragment->loads)
            for (const auto& part : load.parts) {
                const QPointF a = at(part.a), b = at(part.b);
                if (QLineF(a, b).length() < 1) {
                    p.drawLine(a + QPointF(-5, -14), a);
                    p.drawLine(a + QPointF(5, -14), a);
                } else {
                    p.drawLine(a + QPointF(0, -12), b + QPointF(0, -12));
                    for (int i = 0; i <= 4; ++i) {
                        const QPointF c = a + (b - a) * (i / 4.0);
                        p.drawLine(c + QPointF(0, -12), c);
                    }
                }
            }
    }
    const auto write = [&](QPointF to, const QString& text) {
        const QRectF box(to + QPointF(14, 8), QSizeF(p.fontMetrics().horizontalAdvance(text) + 10,
                                                     p.fontMetrics().height() + 4));
        p.fillRect(box, QColor(255, 255, 255, 235));
        p.setPen(ink);
        p.drawText(box, Qt::AlignCenter, text);
    };
    if (!move) {
        if (pasting->pivot) {
            const QPointF c = screen(*pasting->pivot);
            p.setPen(QPen(ink, 1.5));
            p.setBrush(ink);
            p.drawEllipse(c, 4, 4);
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(c, 9, 9);
            if (!mirror && !pasting->distance) {
                const Point3 to{pasting->pivot->x + pasting->pointed.x, pasting->pivot->y + pasting->pointed.y, pasting->pivot->z + pasting->pointed.z};
                p.setPen(QPen(ink, 1, Qt::DotLine));
                p.drawLine(c, screen(to));
            }
            if (!mirror && motion) write(c, QString::number(pasting->angle(), 'f', 1).replace('.', ',') + "°" + (copies > 1 ? QString("  × %1").arg(copies) : QString()));
        }
        if (mirror && motion) {
            const auto& r = motion->r;
            const QString z = document.model().spatial() ? "Z" : "Y";
            const QString where = r[0][0] == -1 ? "X = " + metres(motion->pivot.x) : r[1][1] == -1 ? "Y = " + metres(motion->pivot.y)
                                  : r[2][2] == -1 ? z + " = " + metres(motion->pivot.z) : QString();
            write(top - QPointF(14, p.fontMetrics().height() + 16), where.isEmpty() ? QCoreApplication::translate("PasteTool", "eixo inclinado")
                                                         : QCoreApplication::translate("PasteTool", "eixo em %1 m").arg(where));
        }
        p.restore();
        return;
    }
    // Ponto de pega e o deslocamento atual.
    const Point3 base = fragment->base();
    const QPointF from = screen(base),
                  to = screen({base.x + offset.x, base.y + offset.y, base.z + offset.z});
    p.setPen(QPen(ink, 1, Qt::DotLine));
    p.drawLine(from, to);
    p.setBrush(ink);
    p.drawEllipse(from, 3.5, 3.5);
    p.drawEllipse(to, 3.5, 3.5);
    QStringList parts;
    if (std::abs(offset.x) > model::kCoincidence) parts << "ΔX " + metres(offset.x);
    if (std::abs(offset.y) > model::kCoincidence) parts << "ΔY " + metres(offset.y);
    if (std::abs(offset.z) > model::kCoincidence)
        parts << (document.model().spatial() ? "ΔZ " : "ΔY ") + metres(offset.z);
    if (!parts.isEmpty()) {
        QString text = parts.join("  ") + " m";
        if (pasting->copies > 1) text += QString("  × %1").arg(pasting->copies);
        write(to, text);
    }
    p.restore();
}

bool segmentTouches(const QRectF& box, QPointF a, QPointF b) {
    if (box.contains(a) || box.contains(b)) return true;
    const QLineF segment(a, b);
    const QLineF edges[] = {{box.topLeft(), box.topRight()},
                            {box.topRight(), box.bottomRight()},
                            {box.bottomRight(), box.bottomLeft()},
                            {box.bottomLeft(), box.topLeft()}};
    for (const auto& edge : edges)
        if (segment.intersects(edge, nullptr) == QLineF::BoundedIntersection) return true;
    return false;
}

void drawWindow(QPainter& p, QPointF from, QPointF to) {
    const bool crossing = to.x() < from.x();
    const QColor color = crossing ? QColor(30, 150, 80) : QColor(20, 100, 220);
    p.save();
    p.setPen(QPen(color, 1, crossing ? Qt::DashLine : Qt::SolidLine));
    p.setBrush(QColor(color.red(), color.green(), color.blue(), 30));
    p.drawRect(QRectF(from, to).normalized());
    p.restore();
}
}
