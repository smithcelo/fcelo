#include "ui/PasteTool.h"

#include <QCoreApplication>
#include <QLineF>
#include <array>
#include <cmath>

namespace viga::ui {
using model::Point3;

Point3 pointedOffset(const Pasting& pasting, Point3 base, QPointF cursor, const ScreenMap& screen,
                     const std::optional<Point3>& node, const std::optional<Point3>& loose, double spacing) {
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

void drawGhost(QPainter& p, const Document& document, const ScreenMap& screen) {
    const auto* fragment = document.clipboard();
    const auto& pasting = document.pasting();
    if (!fragment || !pasting) return;
    const Point3 offset = pasting->offset();
    const QColor ink(20, 100, 220);
    p.save();
    for (int copy = 1; copy <= pasting->copies; ++copy) {
        const auto at = [&](Point3 q) {
            return screen({q.x + offset.x * copy, q.y + offset.y * copy, q.z + offset.z * copy});
        };
        p.setPen(QPen(ink, 2.5, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        for (const auto& bar : fragment->bars)
            p.drawLine(at(fragment->vertices[bar.a].at), at(fragment->vertices[bar.b].at));
        p.setPen(QPen(ink, 1.5));
        for (const auto& v : fragment->vertices) {
            const QPointF c = at(v.at);
            if (v.create) p.drawEllipse(c, 4, 4);
            // Como na colagem: o apoio não cai sobre um nó que já é da estrutura.
            const Point3 there{v.at.x + offset.x * copy, v.at.y + offset.y * copy, v.at.z + offset.z * copy};
            const auto node = document.model().nodeAtPoint(there);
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
    // Ponto de pega e o deslocamento atual.
    const Point3 base = fragment->base();
    const QPointF from = screen(base),
                  to = screen({base.x + offset.x, base.y + offset.y, base.z + offset.z});
    p.setPen(QPen(ink, 1, Qt::DotLine));
    p.drawLine(from, to);
    p.setBrush(ink);
    p.drawEllipse(from, 3.5, 3.5);
    p.drawEllipse(to, 3.5, 3.5);
    const auto metres = [](double v) {
        return QString::number(std::abs(v) < 0.0005 ? 0.0 : v, 'f', 2).replace('.', ',');
    };
    QStringList parts;
    if (std::abs(offset.x) > model::kCoincidence) parts << "ΔX " + metres(offset.x);
    if (std::abs(offset.y) > model::kCoincidence) parts << "ΔY " + metres(offset.y);
    if (std::abs(offset.z) > model::kCoincidence)
        parts << (document.model().spatial() ? "ΔZ " : "ΔY ") + metres(offset.z);
    if (!parts.isEmpty()) {
        QString text = parts.join("  ") + " m";
        if (pasting->copies > 1) text += QString("  × %1").arg(pasting->copies);
        const QRectF box(to + QPointF(14, 8), QSizeF(p.fontMetrics().horizontalAdvance(text) + 10,
                                                     p.fontMetrics().height() + 4));
        p.fillRect(box, QColor(255, 255, 255, 235));
        p.setPen(ink);
        p.drawText(box, Qt::AlignCenter, text);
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
