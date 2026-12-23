#pragma once
// Pequenas rotinas comuns aos arquivos que desenham a vista 3D.
#include <QPainter>
#include <QString>
#include <algorithm>
#include <cmath>

namespace viga::ui::draw {
inline QString decimal(double v, int digits = 2) {
    QString text = QString::number(std::abs(v) < 0.5 * std::pow(10, -digits) ? 0.0 : v, 'f', digits);
    return text.replace('.', ',');
}

inline double distanceToSegment(QPointF p, QPointF a, QPointF b, double* share = nullptr) {
    const QPointF d = b - a, r = p - a;
    const double squared = d.x() * d.x() + d.y() * d.y();
    const double t = squared > 0 ? std::clamp((r.x() * d.x() + r.y() * d.y()) / squared, 0.0, 1.0) : 0;
    if (share) *share = t;
    const QPointF off = r - d * t;
    return std::hypot(off.x(), off.y());
}

inline void arrow(QPainter& p, QPointF tail, QPointF tip) {
    p.drawLine(tail, tip);
    const QPointF d = tip - tail;
    const double n = std::hypot(d.x(), d.y());
    if (n < 6) return;
    const QPointF u = d / n, side(-u.y(), u.x());
    p.drawLine(tip, tip - u * 7 + side * 3.5);
    p.drawLine(tip, tip - u * 7 - side * 3.5);
}
}
