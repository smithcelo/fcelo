#include "ui/SlabBearing.h"

#include <QComboBox>
#include <QCoreApplication>
#include <algorithm>
#include <cmath>

namespace viga::ui {
void addSlabBearings(QComboBox* box) {
    const auto tr = [](const char* text) { return QCoreApplication::translate("SlabBearing", text); };
    box->addItem(tr("Em todas as vigas"), 0);
    box->addItem(tr("Biapoiada: menor vão"), 1);
    box->addItem(tr("Biapoiada: vão em X"), 2);
    box->addItem(tr("Biapoiada: vão em Y"), 3);
}

void drawBearing(QPainter& p, const slabs::Rect& part, const std::array<bool, 4>& sides,
                 const std::function<QPointF(double, double)>& at, const QSizeF& label, const QColor& colour) {
    const double x = (part.x0 + part.x1) / 2, y = (part.y0 + part.y1) / 2;
    const QPointF centre = at(x, y);
    const QPointF ends[4] = {at(x, part.y0), at(part.x1, y), at(x, part.y1), at(part.x0, y)};
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    for (std::size_t k = 0; k < 4; ++k) {
        if (!sides[k]) continue;
        const QPointF way = ends[k] - centre;
        const double length = std::hypot(way.x(), way.y());
        if (length < 1) continue;
        const QPointF u = way / length, across(-u.y(), u.x());
        // Começa onde o texto do centro acaba, nesta direção.
        const double beyond = std::min(std::abs(u.x()) > 1e-6 ? label.width() / 2 / std::abs(u.x()) : 1e9,
                                       std::abs(u.y()) > 1e-6 ? label.height() / 2 / std::abs(u.y()) : 1e9) + 4;
        const double stop = std::min(0.86 * length, beyond + 44);
        // Sem espaço ao lado do texto, só a ponta da seta, junto do apoio.
        const bool whole = stop - beyond >= 9;
        if (!whole && length - 10 < beyond) continue;
        const QPointF tip = centre + u * (whole ? stop : length - 2);
        if (whole) {
            p.setPen(QPen(colour, 1.8));
            p.drawLine(centre + u * beyond, tip - u * 5);
        }
        p.setPen(Qt::NoPen);
        p.setBrush(colour);
        p.drawPolygon(QPolygonF{tip, tip - u * 8 + across * 4, tip - u * 8 - across * 4});
    }
    p.restore();
}
}
