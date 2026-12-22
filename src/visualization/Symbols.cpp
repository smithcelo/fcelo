#include "visualization/Symbols.h"

#include "core/units/Number.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace viga::ui {
namespace {
const QColor kSupport(35, 40, 50);

void hatch(QPainter& p, QPointF from, QPointF to, QPointF outward) {
    p.drawLine(from, to);
    for (int i = 0; i <= 4; ++i) {
        const QPointF at = from + (to - from) * (i / 4.0);
        p.drawLine(at, at + outward);
    }
}

void arrowHead(QPainter& p, QPointF tip, QPointF direction) {
    direction /= std::hypot(direction.x(), direction.y());
    const QPointF side(-direction.y(), direction.x());
    const QPointF points[] = {tip, tip - direction * 9 + side * 4, tip - direction * 9 - side * 4};
    p.setBrush(p.pen().color());
    p.drawPolygon(points, 3);
    p.setBrush(Qt::NoBrush);
}
}

void drawSupport(QPainter& p, QPointF n, model::Support s, int side) {
    if (s == model::Support{}) return;
    p.setPen(QPen(kSupport, 1.6));
    p.setBrush(Qt::NoBrush);
    if (s.ux && s.uy && s.rz) {  // engaste
        if (side == 0) {
            p.drawLine(n, n + QPointF(0, 11));
            hatch(p, n + QPointF(-15, 11), n + QPointF(15, 11), {-6, 7});
        }
        else hatch(p, n + QPointF(side * 6, -18), n + QPointF(side * 6, 18), {side * 7.0, 6});
        return;
    }
    if (s.rz && !s.ux && !s.uy) {  // só rotação: quadrado no nó
        p.drawRect(QRectF(n - QPointF(11, 11), QSizeF(22, 22)));
        return;
    }
    // Os demais são desenhados para baixo (trava em Y) e girados se a trava for em X.
    p.save();
    p.translate(n);
    if (s.ux && !s.uy) p.rotate(side == 1 ? -90 : 90);
    if (s.rz) {  // mancal: placa presa ao nó, roletes e base
        p.drawLine(QPointF(0, 0), QPointF(0, 10));
        p.drawLine(QPointF(-14, 10), QPointF(14, 10));
        p.drawEllipse(QPointF(-7, 15), 4.5, 4.5);
        p.drawEllipse(QPointF(7, 15), 4.5, 4.5);
        hatch(p, {-15, 20}, {15, 20}, {-5, 6});
    } else {  // móvel e articulado
        const QPointF triangle[] = {QPointF(0, 6), QPointF(-11, 24), QPointF(11, 24)};
        p.drawPolygon(triangle, 3);
        double ground = 24;
        if (!(s.ux && s.uy)) {
            p.drawEllipse(QPointF(-6, 28), 3.5, 3.5);
            p.drawEllipse(QPointF(6, 28), 3.5, 3.5);
            ground = 32;
        }
        hatch(p, {-15, ground}, {15, ground}, {-5, 6});
    }
    p.restore();
}

QRectF supportArea(QPointF n, model::Support s, int side) {
    if (s.ux && s.uy && s.rz) {
        if (side == 0) return QRectF(n + QPointF(-16, 6), n + QPointF(16, 24));
        return QRectF(n + QPointF(side * 4, -20), n + QPointF(side * 16, 20)).normalized();
    }
    if (s.rz && !s.ux && !s.uy) return QRectF(n - QPointF(13, 13), QSizeF(26, 26));
    const double far = s.rz ? 28 : 36;
    if (s.ux && !s.uy) {  // de lado
        const double d = side == 1 ? 1 : -1;
        return QRectF(n + QPointF(d * 6, -16), n + QPointF(d * far, 16)).normalized();
    }
    return QRectF(n + QPointF(-16, 6), n + QPointF(16, far));
}

QString supportName(model::Support s) {
    if (s == model::Support{}) return "Sem apoio";
    if (s == model::kRoller) return "Móvel (1º gênero)";
    if (s == model::Support{true, false, false}) return "Móvel girado 90° (1º gênero)";
    if (s == model::kPinned) return "Articulado (2º gênero)";
    if (s == model::kFixed) return "Engaste (3º gênero)";
    if (s == model::kGuided) return "Mancal (guiado): desliza em X";
    if (s == model::Support{true, false, true}) return "Mancal (guiado): desliza em Y";
    return "Trava só de rotação";
}

void drawHinge(QPainter& p, QPointF n) {
    p.setPen(QPen(kSupport, 2));
    p.setBrush(Qt::white);
    p.drawEllipse(n, 8, 8);
    p.setBrush(kSupport);
    p.drawEllipse(n, 2, 2);
    p.setBrush(Qt::NoBrush);
}

void drawReaction(QPainter& p, QPointF n, const solver::Reaction& r) {
    const QColor green(20, 130, 60);
    p.setPen(QPen(green, 2.2));
    p.setBrush(Qt::NoBrush);
    double textY = n.y() + 108;
    const auto centered = [&](const QString& text) {
        const double width = p.fontMetrics().horizontalAdvance(text);
        p.drawText(QPointF(n.x() - width / 2, textY), text);
        textY += 15;
    };
    const auto amount = [](double si) {
        QString text = QString::number(units::toKilo(std::abs(si)), 'f', 2);
        return text.replace('.', ',');
    };
    if (r.hasForce && r.force != 0) {
        const QPointF high(n.x(), n.y() + 44), low(n.x(), n.y() + 92);
        const QPointF tip = r.force > 0 ? high : low, tail = r.force > 0 ? low : high;
        p.drawLine(tail, tip);
        arrowHead(p, tip, tip - tail);
    }
    if (r.hasForce) centered(amount(r.force) + " kN");
    if (r.hasMoment && r.moment != 0) {
        const bool counterclockwise = r.moment > 0;
        p.drawArc(QRectF(n.x() - 26, n.y() - 26, 52, 52), -45 * 16, 270 * 16);
        const double end = (counterclockwise ? 225.0 : -45.0) * std::numbers::pi / 180;
        const QPointF at = n + QPointF(26 * std::cos(end), -26 * std::sin(end));
        const QPointF tangent(-std::sin(end), -std::cos(end));
        arrowHead(p, at, counterclockwise ? tangent : -tangent);
    }
    if (r.hasMoment) centered(amount(r.moment) + " kN·m");
}

QList<LoadShape> loadShapes(const model::StructuralModel& m, const view::Camera& c) {
    QList<LoadShape> out;
    QList<std::pair<double, double>> usedUp, usedDown;  // trechos distribuídos já desenhados
    // Distribuídas primeiro: as forças precisam saber quantas passam por baixo delas.
    QList<const model::Load*> order;
    for (const auto& [id, load] : m.loads())
        if (load.type == model::LoadType::Distributed) order << &load;
    for (const auto& [id, load] : m.loads())
        if (load.type != model::LoadType::Distributed) order << &load;
    for (const auto* item : order) {
        const auto& load = *item;
        const int id = load.id;
        const auto [x1, x2] = m.loadSpan(id);
        const QPointF a = c.toScreen({x1, 0}), b = c.toScreen({x2, 0});
        const QString amount = QString::fromStdString(units::formatDecimal(units::toKilo(std::abs(load.value))));
        LoadShape shape{id, {}, amount};
        const bool fromAbove = load.value < 0;
        if (load.type == model::LoadType::PointForce) {
            shape.text += " kN";
            const auto& used = fromAbove ? usedDown : usedUp;
            const double under = std::count_if(used.begin(), used.end(), [x = x1](const auto& r) {
                return r.first <= x && x <= r.second;
            });
            const double length = 54 + under * 34;  // sobressai acima das distribuídas
            shape.area = fromAbove ? QRectF(a.x() - 7, a.y() - 8 - length, 14, length)
                                   : QRectF(a.x() - 7, a.y() + 8, 14, length);
        } else if (load.type == model::LoadType::PointMoment) {
            shape.text += " kN·m";
            shape.area = QRectF(a.x() - 22, a.y() - 22, 44, 44);
        } else {
            shape.text += " kN/m";
            auto& used = fromAbove ? usedDown : usedUp;
            const double level = std::count_if(used.begin(), used.end(), [&, x1 = x1, x2 = x2](const auto& r) {
                return r.first < x2 && x1 < r.second;
            });
            used.append({x1, x2});
            const double near = 8 + level * 34, far = near + 28;
            shape.area = fromAbove ? QRectF(a.x(), a.y() - far, b.x() - a.x(), 28)
                                   : QRectF(a.x(), a.y() + near, b.x() - a.x(), 28);
        }
        out.append(shape);
    }
    return out;
}

void drawLoad(QPainter& p, const model::Load& load, const LoadShape& shape, const QColor& color) {
    p.setPen(QPen(color, 1.8));
    p.setBrush(Qt::NoBrush);
    const QRectF& r = shape.area;
    const bool fromAbove = load.value < 0;
    const double tail = fromAbove ? r.top() : r.bottom(), tip = fromAbove ? r.bottom() : r.top();
    if (load.type == model::LoadType::PointForce) {
        const double x = r.center().x();
        p.drawLine(QPointF(x, tail), QPointF(x, tip));
        arrowHead(p, {x, tip}, {0, tip - tail});
        p.drawText(QPointF(x + 6, tail + (fromAbove ? 10 : 0)), shape.text);
    } else if (load.type == model::LoadType::PointMoment) {
        const QPointF o = r.center();
        const bool counterclockwise = load.value > 0;
        // Arco de 270° com a ponta no sentido do momento.
        p.drawArc(QRectF(o.x() - 18, o.y() - 18, 36, 36), -45 * 16, 270 * 16);
        const double end = (counterclockwise ? 225.0 : -45.0) * std::numbers::pi / 180;
        const QPointF at = o + QPointF(18 * std::cos(end), -18 * std::sin(end));
        QPointF tangent(-std::sin(end), -std::cos(end));  // anti-horário na tela
        arrowHead(p, at, counterclockwise ? tangent : -tangent);
        p.drawText(QPointF(o.x() + 14, o.y() - 18), shape.text);
    } else {
        p.drawLine(QPointF(r.left(), tail), QPointF(r.right(), tail));
        const int count = std::max(1, static_cast<int>(r.width() / 22));
        for (int i = 0; i <= count; ++i) {
            const double x = r.left() + r.width() * i / count;
            p.drawLine(QPointF(x, tail), QPointF(x, tip));
            arrowHead(p, {x, tip}, {0, tip - tail});
        }
        p.drawText(QPointF(r.center().x() - 20, fromAbove ? tail - 4 : tail + 14), shape.text);
    }
}
}
