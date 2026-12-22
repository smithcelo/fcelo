#include "visualization/Symbols.h"

#include "core/units/Number.h"

#include <QSet>
#include <algorithm>
#include <QPainterPath>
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

int supportSide(const model::StructuralModel& m, model::NodeId node) {
    const auto elements = m.elementsOf(node);
    if (elements.size() != 1) return 0;
    const bool first = m.elements().at(elements.front()).start == node;
    const auto t = m.direction(elements.front());
    if (std::abs(t.y) > std::abs(t.x)) return 0;  // pilar: o apoio fica embaixo
    return first ? -1 : 1;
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

void drawReleases(QPainter& p, QPointF end, QPointF inward, unsigned release) {
    if (!release) return;
    const double length = std::hypot(inward.x(), inward.y());
    if (length <= 0) return;
    const QPointF t = inward / length, n(-t.y(), t.x());
    p.setPen(QPen(kSupport, 1.6));
    p.setBrush(Qt::white);
    double at = 11;
    if (release & model::kReleaseMoment) {
        p.drawEllipse(end + t * at, 4.5, 4.5);
        at += 10;
    }
    if (release & model::kReleaseShear) {  // corte transversal
        for (double d : {0.0, 4.0}) p.drawLine(end + t * (at + d) - n * 8, end + t * (at + d) + n * 8);
        at += 11;
    }
    if (release & model::kReleaseAxial) {  // luva ao longo da barra
        for (double d : {-4.0, 4.0}) p.drawLine(end + t * (at - 2) + n * d, end + t * (at + 10) + n * d);
    }
    p.setBrush(Qt::NoBrush);
}

void drawSpring(QPainter& p, QPointF end, QPointF inward) {
    const double length = std::hypot(inward.x(), inward.y());
    if (length <= 0) return;
    const QPointF center = end + inward / length * 12;
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::white);
    p.drawEllipse(center, 7.5, 7.5);
    QPainterPath spiral(center);
    for (int i = 1; i <= 60; ++i) {
        const double angle = i * 4 * std::numbers::pi / 60, radius = 7.5 * i / 60;
        spiral.lineTo(center + QPointF(std::cos(angle), std::sin(angle)) * radius);
    }
    p.setPen(QPen(kSupport, 1.4));
    p.setBrush(Qt::NoBrush);
    p.drawPath(spiral);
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
    if (r.hasForceX && r.forceX != 0) {  // sempre à esquerda do nó
        const QPointF far(n.x() - 84, n.y()), near(n.x() - 36, n.y());
        const QPointF tip = r.forceX > 0 ? near : far, tail = r.forceX > 0 ? far : near;
        p.drawLine(tail, tip);
        arrowHead(p, tip, tip - tail);
        p.drawText(QPointF(far.x(), n.y() - 7), amount(r.forceX) + " kN");
    }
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

namespace {
using model::LoadDirection;
using model::LoadType;

QPointF unit(QPointF v) {
    const double length = std::hypot(v.x(), v.y());
    return length > 0 ? v / length : QPointF(0, 0);
}
double dot(QPointF a, QPointF b) { return a.x() * b.x() + a.y() * b.y(); }

// Sentido na tela de uma força de intensidade "value".
QPointF forceSense(LoadDirection direction, double value, model::Point t) {
    const double sign = value < 0 ? -1 : 1;
    if (direction == LoadDirection::X) return {sign, 0};
    if (direction == LoadDirection::Local) return QPointF(-t.y, -t.x) * sign;
    return {0, -sign};
}

QString amountText(double si) {
    return QString::fromStdString(units::formatDecimal(units::toKilo(std::abs(si))));
}
}

QList<LoadShape> loadShapes(const model::StructuralModel& m, const view::Camera& c) {
    QList<LoadShape> out;
    const auto screen = [&](model::Point q) { return c.toScreen({q.x, q.y}); };
    // Trechos distribuídos já desenhados: elemento, limites e lado.
    struct Used { int element; double a, b; QPointF sense; };
    QList<Used> used;
    const auto stacked = [&](int element, double a, double b, QPointF sense) {
        QSet<int> levels;
        int count = 0;
        for (const auto& u : used)
            if (u.element == element && u.a <= b + 1e-9 && a <= u.b + 1e-9 && dot(u.sense, sense) > 0.7) ++count;
        return count;
    };

    // Distribuídas primeiro: as forças precisam saber quantas passam por baixo delas.
    for (const auto& [id, load] : m.loads()) {
        if (load.type != LoadType::Distributed) continue;
        LoadShape shape;
        shape.id = id;
        shape.text = load.valueEnd ? amountText(load.value) + " a " + amountText(*load.valueEnd) + " kN/m"
                                   : amountText(load.value) + " kN/m";
        const double peak = std::max(std::abs(load.value), std::abs(load.endValue()));
        double total = 0, at = 0;
        for (const auto& seg : load.segments) total += seg.b - seg.a;
        int level = 0;
        for (const auto& seg : load.segments) {
            const auto t = m.direction(seg.element);
            level = std::max(level, stacked(seg.element, seg.a + 1e-6, seg.b - 1e-6,
                                            forceSense(load.direction, load.value != 0 ? load.value : load.endValue(), t)));
        }
        const double near = 8 + level * 34;
        QPolygonF tips, tails;
        for (const auto& seg : load.segments) {
            const auto t = m.direction(seg.element);
            const QPointF a = screen(m.pointOn(seg.element, seg.a)), b = screen(m.pointOn(seg.element, seg.b));
            const double pixels = std::hypot(b.x() - a.x(), b.y() - a.y());
            const auto value = [&](double share) {  // share: 0 a 1 neste trecho
                const double along = at + share * (seg.b - seg.a);
                return total > 0 ? load.value + (load.endValue() - load.value) * along / total : load.value;
            };
            const double reference = load.value != 0 ? load.value : load.endValue();
            const QPointF sense = forceSense(load.direction, reference, t);
            const QPointF tangent = unit(b - a), side(-t.y, -t.x);
            used.append({seg.element, seg.a, seg.b, sense});
            const int count = std::max(1, static_cast<int>(pixels / 22));
            if (std::abs(dot(sense, tangent)) > 0.95) {  // axial: setas ao longo, fora da barra
                const QPointF lift = side * (12 + level * 14);
                for (int i = 0; i < count; ++i) {
                    const QPointF from = a + (b - a) * ((i + 0.15) / count) + lift;
                    const QPointF to = a + (b - a) * ((i + 0.75) / count) + lift;
                    const bool forward = dot(forceSense(load.direction, value((i + 0.5) / count), t), tangent) > 0;
                    shape.arrows << (forward ? QLineF(from, to) : QLineF(to, from));
                }
                tips << a + side * (6 + level * 14) << b + side * (6 + level * 14);
                tails << a + side * (19 + level * 14) << b + side * (19 + level * 14);
            } else {
                const auto length = [&](double share) { return peak > 0 ? 28 * std::abs(value(share)) / peak : 0; };
                const auto tipAt = [&](double share) {
                    return a + (b - a) * share - forceSense(load.direction, value(share), t) * near;
                };
                const auto tailAt = [&](double share) {
                    return a + (b - a) * share - forceSense(load.direction, value(share), t) * (near + length(share));
                };
                for (int i = 0; i <= count; ++i) {
                    const double share = double(i) / count;
                    if (length(share) > 3) shape.arrows << QLineF(tailAt(share), tipAt(share));
                }
                shape.lines << QLineF(tailAt(0), tailAt(1));
                tips << tipAt(0) << tipAt(1);
                tails << tailAt(0) << tailAt(1);
            }
            at += seg.b - seg.a;
        }
        shape.outline = tips;
        for (auto it = tails.rbegin(); it != tails.rend(); ++it) shape.outline << *it;
        shape.area = shape.outline.boundingRect();
        const QPointF middle = (tails.first() + tails.last()) / 2;
        const bool below = middle.y() > (tips.first() + tips.last()).y() / 2 + 1;
        shape.textAt = middle + QPointF(load.valueEnd ? -34 : -20, below ? 14 : -4);
        out.append(shape);
    }

    for (const auto& [id, load] : m.loads()) {
        if (load.type == LoadType::Distributed) continue;
        LoadShape shape;
        shape.id = id;
        model::Point where, t{1, 0};
        int element = 0;
        double s = 0;
        if (load.node) {
            where = m.position(load.node);
            const auto elements = m.elementsOf(load.node);
            if (!elements.empty()) {
                element = elements.front();
                t = m.direction(element);
                s = m.elements().at(element).start == load.node ? 0 : m.length(element);
            }
        } else {
            element = load.segments.front().element;
            s = load.segments.front().a;
            t = m.direction(element);
            where = m.pointOn(element, s);
        }
        QPointF at = screen(where);
        if (load.type == LoadType::PointMoment) {
            shape.text = amountText(load.value) + " kN·m";
            shape.moment = at;
            shape.outline = QPolygonF(QRectF(at.x() - 22, at.y() - 22, 44, 44));
            shape.textAt = at + QPointF(14, -18);
        } else {
            shape.text = amountText(load.value) + " kN";
            const QPointF sense = forceSense(load.direction, load.value, t);
            const QPointF side(-t.y, -t.x), tangent(t.x, -t.y);
            if (load.offset != 0) {  // excentricidade: haste até o ponto de aplicação
                const QPointF lifted = at + side * (load.offset > 0 ? 14 : -14);
                shape.lines << QLineF(at, lifted);
                at = lifted;
            } else if (std::abs(dot(sense, tangent)) > 0.95) {
                at += side * 10;
            }
            const int under = element ? stacked(element, s, s, sense) : 0;
            const double length = 54 + under * 34;  // sobressai acima das distribuídas
            const QPointF tip = at - sense * 8, tail = at - sense * (8 + length);
            shape.arrows << QLineF(tail, tip);
            const QPointF across(-sense.y() * 7, sense.x() * 7);
            shape.outline << tail - across << tail + across << tip + across << tip - across;
            shape.textAt = std::abs(sense.x()) > 0.7 ? tail + QPointF(sense.x() > 0 ? 0 : -30, -6)
                                                     : tail + QPointF(6, sense.y() > 0 ? 10 : 0);
        }
        shape.area = shape.outline.boundingRect();
        out.append(shape);
    }
    return out;
}

void drawLoad(QPainter& p, const model::Load& load, const LoadShape& shape, const QColor& color) {
    p.setPen(QPen(color, 1.8));
    p.setBrush(Qt::NoBrush);
    for (const auto& line : shape.lines) p.drawLine(line);
    for (const auto& arrow : shape.arrows) {
        p.drawLine(arrow);
        arrowHead(p, arrow.p2(), arrow.p2() - arrow.p1());
    }
    if (shape.moment) {
        const QPointF o = *shape.moment;
        const bool counterclockwise = load.value > 0;
        // Arco de 270° com a ponta no sentido do momento.
        p.drawArc(QRectF(o.x() - 18, o.y() - 18, 36, 36), -45 * 16, 270 * 16);
        const double end = (counterclockwise ? 225.0 : -45.0) * std::numbers::pi / 180;
        const QPointF at = o + QPointF(18 * std::cos(end), -18 * std::sin(end));
        QPointF tangent(-std::sin(end), -std::cos(end));  // anti-horário na tela
        arrowHead(p, at, counterclockwise ? tangent : -tangent);
    }
    p.drawText(shape.textAt, shape.text);
}
}
