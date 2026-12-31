#include "ui/SectionPreview.h"

#include "core/sections/Folded.h"
#include "core/sections/Shapes.h"

#include <QPainter>
#include <QPainterPath>
#include <algorithm>

namespace viga::ui {
SectionPreview::SectionPreview(QWidget* parent) : QWidget(parent) { setMinimumSize(180, 170); }

void SectionPreview::setShape(const std::string& shape, std::vector<double> d) {
    shape_ = shape;
    if (!sections::compute(shape, d)) {
        if (shape == "rectangle") d = {2, 4};
        else if (shape == "square" || shape == "circle") d = {3};
        else if (shape == "circular_tube") d = {10, 1.5};
        else if (shape == "rectangular_tube") d = {6, 10, 1};
        else if (shape == "l") d = {10, 8, 1.5};
        else if (shape == "t" || shape == "t_inverted") d = {10, 10, 3, 2.5};
        else if (shape == "w") d = {10, 6, 1, 1.5, 0.8};
        else if (shape == "ue") d = {10, 5, 2, 0.4};
        else if (shape == "ze") d = {10, 4, 1.5, 0.4};
        else if (shape == "cr") d = {6, 7, 2.5, 0.4};
        else if (shape == "ud" || shape == "tf") d = {10, 5, 0.5};
        else d = {10, 6, 1, 1.5};
    }
    d_ = std::move(d);
    update();
}

void SectionPreview::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), Qt::white);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QColor(35, 40, 50));
    if (shape_ == "custom" || d_.empty()) {
        p.drawText(rect(), Qt::AlignCenter, "Sem desenho");
        return;
    }
    const bool round = shape_ == "circle" || shape_ == "circular_tube";
    const bool iLike = shape_ == "i" || shape_ == "h" || shape_ == "w" || shape_ == "u";
    const bool folded = sections::isFolded(shape_), tee = shape_ == "t" || shape_ == "t_inverted";
    double w = d_[0], h = d_[0];
    if (shape_ == "rectangle" || shape_ == "rectangular_tube") { w = d_[0]; h = d_[1]; }
    else if (iLike || tee || folded) { h = d_[0]; w = shape_ == "ze" ? 2 * d_[1] - d_[3] : shape_ == "cr" ? d_[1] - 2 * d_[3] + 2 * d_[2] : d_[1]; }
    else if (shape_ == "l") { h = d_[0]; w = d_[1]; }
    const double s = std::min((width() - 70) / w, (height() - 50) / h);
    const QRectF box((width() - w * s) / 2, (height() - h * s) / 2 - 6, w * s, h * s);

    QPainterPath path;
    path.setFillRule(Qt::OddEvenFill);
    if (round) {
        path.addEllipse(box);
        if (shape_ == "circular_tube") path.addEllipse(box.adjusted(d_[1] * s, d_[1] * s, -d_[1] * s, -d_[1] * s));
    } else if (folded) {
        const std::vector<double> sizes(d_.begin(), d_.end());
        const auto f = sections::foldedOf(shape_, sizes);
        if (sections::possible(f)) {
            // Do centro de gravidade para o meio do quadro.
            const auto loops = sections::drawn(f, 6);
            double left = 1e9, top = -1e9;
            for (const auto& q : loops.front()) left = std::min(left, q[0]), top = std::max(top, q[1]);
            for (const auto& points : loops) {
                QPolygonF loop;
                for (const auto& q : points) loop << QPointF(box.left() + (q[0] - left) * s, box.top() + (top - q[1]) * s);
                path.addPolygon(loop), path.closeSubpath();
            }
        }
    } else if (iLike) {
        const double tw = d_[2] * s, tf = d_[3] * s;
        const double left = shape_ == "u" ? box.left() : box.center().x() - tw / 2;
        path.moveTo(box.topLeft());
        path.lineTo(box.topRight());
        path.lineTo(box.right(), box.top() + tf);
        path.lineTo(left + tw, box.top() + tf);
        path.lineTo(left + tw, box.bottom() - tf);
        path.lineTo(box.right(), box.bottom() - tf);
        path.lineTo(box.bottomRight());
        path.lineTo(box.bottomLeft());
        path.lineTo(box.left(), box.bottom() - tf);
        path.lineTo(left, box.bottom() - tf);
        path.lineTo(left, box.top() + tf);
        path.lineTo(box.left(), box.top() + tf);
        path.closeSubpath();
    } else if (tee) {
        const double bw = d_[2] * s, hf = d_[3] * s, left = box.center().x() - bw / 2;
        const bool top = shape_ == "t";
        const double flange = top ? box.top() + hf : box.bottom() - hf;
        const double edge = top ? box.top() : box.bottom(), end = top ? box.bottom() : box.top();
        path.moveTo(box.left(), edge);
        path.lineTo(box.right(), edge);
        path.lineTo(box.right(), flange);
        path.lineTo(left + bw, flange);
        path.lineTo(left + bw, end);
        path.lineTo(left, end);
        path.lineTo(left, flange);
        path.lineTo(box.left(), flange);
        path.closeSubpath();
    } else if (shape_ == "l") {
        const double t = d_[2] * s;
        path.moveTo(box.topLeft());
        path.lineTo(box.left() + t, box.top());
        path.lineTo(box.left() + t, box.bottom() - t);
        path.lineTo(box.right(), box.bottom() - t);
        path.lineTo(box.bottomRight());
        path.lineTo(box.bottomLeft());
        path.closeSubpath();
    } else {
        path.addRect(box);
        if (shape_ == "rectangular_tube") path.addRect(box.adjusted(d_[2] * s, d_[2] * s, -d_[2] * s, -d_[2] * s));
    }
    p.setBrush(QColor(190, 200, 215));
    p.drawPath(path);

    const QString horizontal = round ? "D" : shape_ == "square" ? "a" : iLike || tee || folded ? "bf" : "b";
    const QString vertical = round ? "" : shape_ == "square" ? "a" : "h";
    p.drawText(QRectF(box.left() - 20, box.bottom() + 4, box.width() + 40, 18), Qt::AlignCenter, horizontal);
    p.drawText(QRectF(box.left() - 28, box.center().y() - 9, 22, 18), Qt::AlignRight, vertical);
    if (iLike) p.drawText(QPointF(box.right() + 6, box.center().y()), "tw, tf");
    else if (tee) p.drawText(QPointF(box.right() + 6, box.center().y()), "bw, hf");
    else if (folded) p.drawText(QPointF(box.right() + 6, box.top() + 12), shape_ == "ud" || shape_ == "tf" ? "t" : "D, t");
    else if (shape_ == "l" || shape_.ends_with("tube")) p.drawText(QPointF(box.right() + 6, box.top() + 12), "t");
}
}
