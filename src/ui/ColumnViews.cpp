#include "ui/ColumnViews.h"

#include "core/units/Number.h"

#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

namespace viga::ui {
namespace {
const QColor kBar(20, 90, 170), kStirrup(70, 70, 70), kConcrete(228, 228, 222);

QString decimal(double value, int places) { return QString::number(value, 'f', places).replace('.', ','); }
QString phi(double diameter) {
    const double mm = units::toMilli(diameter);
    return QString::fromUtf8("φ") + decimal(mm, std::abs(mm - std::round(mm)) < 1e-6 ? 0 : 1);
}
}

ColumnSectionDrawing::ColumnSectionDrawing(QWidget* parent) : QWidget(parent) {
    setObjectName("columnSection");
    setMinimumSize(280, 320);
}

void ColumnSectionDrawing::setLance(const concrete::Lance& lance, double cover, const QString& direction) {
    lance_ = lance;
    cover_ = cover;
    direction_ = direction;
    update();
}

void ColumnSectionDrawing::clear() {
    lance_ = {};
    update();
}

int ColumnSectionDrawing::barsShown() const { return lance_.bars(); }

QStringList ColumnSectionDrawing::lines() const {
    QStringList out;
    if (!lance_.bars()) return out;
    out << tr("%1 %2 (%3 cm², ρ = %4%)")
               .arg(lance_.bars())
               .arg(phi(lance_.phi))
               .arg(decimal(lance_.steelArea * 1e4, 2), decimal(lance_.rho * 100, 2));
    out << tr("Estribos %1 c/ %2 cm (%3 no lance)")
               .arg(phi(lance_.phiStirrup), decimal(lance_.spacing * 100, 1))
               .arg(lance_.stirrups);
    if (lance_.crossties) out << tr("%1 gancho(s) suplementar(es) em cada estribo").arg(lance_.crossties);
    if (lance_.lap > 0) out << tr("Barras com %1 cm de traspasse").arg(decimal(lance_.lap * 100, 0));
    return out;
}

void ColumnSectionDrawing::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), Qt::white);
    p.setRenderHint(QPainter::Antialiasing);
    if (!(lance_.b > 0 && lance_.h > 0)) {
        p.drawText(rect(), Qt::AlignCenter, tr("Sem armadura para mostrar."));
        return;
    }
    const QStringList text = lines();
    const double line = p.fontMetrics().height() + 2;
    const double below = line * (text.size() + 2) + 10, margin = 44;
    const double scale = std::max(1.0, std::min((width() - 2 * margin) / lance_.b,
                                                (height() - below - margin) / lance_.h));
    const QRectF body((width() - lance_.b * scale) / 2, margin / 2 + 8, lance_.b * scale, lance_.h * scale);
    // Origem da seção (centro de gravidade) na tela.
    const auto section = concrete::sectionOf(lance_, cover_);
    QPointF centre = body.center();
    const bool round = lance_.shape == concrete::ColumnShape::Circle, angle = lance_.shape == concrete::ColumnShape::Angle;
    if (angle) centre = body.bottomLeft() + QPointF(-section.outline.front()[0] * scale, section.outline.front()[1] * scale);
    const auto at = [&](double z, double y) { return centre + QPointF(z * scale, -y * scale); };
    QPainterPath concrete;
    if (round) {
        concrete.addEllipse(body);
    } else {
        QPolygonF corners;
        for (const auto& q : section.outline) corners << at(q[0], q[1]);
        concrete.addPolygon(corners);
        concrete.closeSubpath();
    }
    p.fillPath(concrete, kConcrete);
    p.setPen(QPen(Qt::black, 1.4));
    p.drawPath(concrete);

    if (!section.bars.empty()) {
        const double inset = (cover_ + lance_.phiStirrup / 2) * scale;
        p.setPen(QPen(kStirrup, std::max(1.4, lance_.phiStirrup * scale)));
        p.setBrush(Qt::NoBrush);
        const auto stirrup = [&](const QRectF& box) {
            const QRectF inner = box.adjusted(inset, inset, -inset, -inset);
            if (round) p.drawEllipse(inner);
            else p.drawRoundedRect(inner, lance_.phi * scale, lance_.phi * scale);
        };
        if (angle) {
            stirrup(QRectF(body.left(), body.top(), lance_.t * scale, body.height()));
            stirrup(QRectF(body.left(), body.bottom() - lance_.t * scale, body.width(), lance_.t * scale));
        } else {
            stirrup(body);
        }
        // Ganchos suplementares nas barras que o estribo não segura.
        p.setPen(QPen(kStirrup, std::max(1.0, lance_.phiStirrup * scale), Qt::SolidLine, Qt::RoundCap));
        for (const auto& tie : concrete::tiesOf(lance_, cover_)) p.drawLine(at(tie[0][0], tie[0][1]), at(tie[1][0], tie[1][1]));
        p.setPen(Qt::NoPen);
        p.setBrush(kBar);
        const double radius = std::max(2.5, lance_.phi / 2 * scale);
        for (const auto& bar : section.bars) p.drawEllipse(at(bar.z, bar.y), radius, radius);
        p.setBrush(Qt::NoBrush);
    }

    // Cotas.
    p.setPen(Qt::black);
    const QString width_ = round   ? tr("D = %1 cm").arg(decimal(lance_.b * 100, 0))
                           : angle ? tr("b = %1 cm, abas de %2 cm").arg(decimal(lance_.b * 100, 0), decimal(lance_.t * 100, 0))
                                   : tr("b = %1 cm").arg(decimal(lance_.b * 100, 0));
    p.drawText(QRectF(4, body.bottom() + 4, 2 * body.center().x() - 8, line), Qt::AlignHCenter, width_);
    if (!round) {
        p.save();
        p.translate(body.left() - 6, body.center().y());
        p.rotate(-90);
        const double wide = std::max(body.height(), 160.0);
        p.drawText(QRectF(-wide / 2, -line, wide, line), Qt::AlignHCenter,
                   tr("h = %1 cm (%2)").arg(decimal(lance_.h * 100, 0), direction_));
        p.restore();
    }
    double y = body.bottom() + line + 14;
    for (const auto& item : text) {
        p.drawText(QRectF(4, y, width() - 8, line), Qt::AlignHCenter, item);
        y += line;
    }
}

InteractionDrawing::InteractionDrawing(QWidget* parent) : QWidget(parent) {
    setObjectName("columnInteraction");
    setMinimumSize(280, 320);
}

void InteractionDrawing::setLance(const concrete::Params& params, const concrete::Lance& lance, double cover) {
    clear();
    if (!lance.bars() || lance.cases.empty()) return;
    // As faixas de um pilar-parede têm outra seção: aqui vai o pilar inteiro.
    const auto worst = std::max_element(lance.cases.begin(), lance.cases.end(), [](const auto& a, const auto& b) {
        return (a.strip > 0 ? -1 : a.ratio) < (b.strip > 0 ? -1 : b.ratio);
    });
    n_ = worst->n;
    shape_ = lance.shape;
    for (const auto& c : lance.cases) {
        if (c.strip > 0) continue;
        if (std::abs(c.n - n_) > 0.01 * std::abs(n_) + 100) continue;
        if (&c == &*worst) critical_ = static_cast<int>(cases_.size());
        cases_.push_back(c);
    }
    contour_ = concrete::interaction(params, concrete::sectionOf(lance, cover), n_, 120);
    update();
}

void InteractionDrawing::clear() {
    contour_.clear();
    cases_.clear();
    n_ = 0;
    critical_ = 0;
    update();
}

void InteractionDrawing::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), Qt::white);
    p.setRenderHint(QPainter::Antialiasing);
    if (cases_.empty()) {
        p.drawText(rect(), Qt::AlignCenter, tr("Sem diagrama de interação."));
        return;
    }
    const double line = p.fontMetrics().height() + 2;
    p.setPen(Qt::black);
    p.drawText(QRectF(4, 2, width() - 8, 2 * line), Qt::AlignHCenter | Qt::TextWordWrap,
               tr("Resistente (curva) e atuante (pontos)\npara Nd = %1 kN").arg(decimal(n_ / 1000, 0)));
    // Só o primeiro quadrante quando a seção e a armadura são simétricas; no L, os quatro.
    const bool whole = shape_ == concrete::ColumnShape::Angle;
    double largest = 1;
    for (const auto& q : contour_) largest = std::max({largest, std::abs(q[0]), std::abs(q[1])});
    for (const auto& c : cases_) largest = std::max({largest, std::abs(c.mh), std::abs(c.mb)});
    const double left = 46, top = 2 * line + 12, size = std::max(10.0, std::min(width() - left - 16.0,
                                                                               height() - top - 2.0 * line - 8));
    const double scale = size / (1.08 * largest * (whole ? 2 : 1));
    const QPointF origin = whole ? QPointF(left + size / 2, top + size / 2) : QPointF(left, top + size);
    const auto at = [&](double mh, double mb) { return origin + QPointF(mh * scale, -mb * scale); };
    const double end = 1.08 * largest, start = whole ? -end : 0;
    p.setPen(QPen(Qt::black, 1.2));
    p.drawLine(at(start, 0), at(end, 0));
    p.drawLine(at(0, start), at(0, end));
    p.drawText(QRectF(left, top + size + 2 + line, size, line), Qt::AlignHCenter,
               shape_ == concrete::ColumnShape::Circle ? tr("Momento resultante (kN·m)") : tr("M na direção h (kN·m)"));
    p.save();
    p.translate(14, top + size / 2);
    p.rotate(-90);
    p.drawText(QRectF(-size / 2, -line / 2, size, line), Qt::AlignHCenter,
               shape_ == concrete::ColumnShape::Circle ? tr("na direção perpendicular") : tr("M na direção b (kN·m)"));
    p.restore();
    // Marcas em valores redondos (kN·m), nas bordas de baixo e da esquerda.
    const double rough = largest / (whole ? 2000 : 4000), power = std::pow(10.0, std::floor(std::log10(rough)));
    const double step = power * (rough / power < 1.5 ? 1 : rough / power < 3.5 ? 2 : rough / power < 7.5 ? 5 : 10);
    for (int i = whole ? -20 : 1; i * step * 1000 <= 1.05 * largest; ++i) {
        const double value = i * step * 1000;
        if (std::abs(value) > 1.05 * largest || i == 0) continue;
        const QString label = decimal(value / 1000, step < 1 ? 1 : 0);
        p.setPen(QColor(120, 120, 120));
        p.drawLine(at(value, 0), at(value, 0) + QPointF(0, 4));
        p.drawLine(at(0, value), at(0, value) + QPointF(-4, 0));
        p.drawText(QRectF(at(value, 0).x() - 24, top + size + 4, 48, line), Qt::AlignHCenter, label);
        p.drawText(QRectF(0, at(0, value).y() - line / 2, left - 6, line), Qt::AlignRight, label);
    }
    if (!contour_.empty()) {
        QPainterPath path;
        // Do eixo h ao eixo b; no L, a volta toda.
        const std::size_t last = whole ? contour_.size() - 1 : contour_.size() / 4;
        for (std::size_t i = 0; i <= last; ++i) {
            const auto& q = contour_[i];
            const QPointF point = whole ? at(q[0], q[1]) : at(std::max(q[0], 0.0), std::max(q[1], 0.0));
            if (i == 0) path.moveTo(point);
            else path.lineTo(point);
        }
        QPainterPath area = path;
        if (whole) path.closeSubpath();
        else area.lineTo(at(0, 0));
        area.closeSubpath();
        p.fillPath(area, QColor(40, 140, 70, 35));
        p.setPen(QPen(QColor(40, 140, 70), 2));
        p.drawPath(path);
    }
    for (std::size_t i = 0; i < cases_.size(); ++i) {
        const auto& c = cases_[i];
        const bool main = static_cast<int>(i) == critical_;
        p.setPen(QPen(Qt::black, 1));
        p.setBrush(c.ratio > 1 + 1e-6 ? QColor(200, 30, 30) : main ? QColor(225, 165, 0) : QColor(90, 90, 90));
        p.drawEllipse(at(c.mh, c.mb), main ? 5.5 : 3.5, main ? 5.5 : 3.5);
    }
}
}
