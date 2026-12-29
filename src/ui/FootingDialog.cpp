#include "ui/FootingDialog.h"

#include "core/concrete/Formulas.h"
#include "core/units/Number.h"
#include "core/drawing/Sheets.h"
#include "ui/DetailViews.h"
#include "ui/NodeDialog.h"
#include "ui/PresetItems.h"
#include "ui/ResultsText.h"
#include "ui/Scroll.h"

#include <QApplication>
#include <QCheckBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextEdit>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace viga::ui {
namespace {
QString decimal(double value, int places) { return QString::number(value, 'f', places).replace('.', ','); }
QString plain(double value) { return QString::fromStdString(units::formatDecimal(value)); }
QString centimetres(double v) { return plain(std::round(v * 1000) / 10); }
// Um radier grande leva alguns segundos.
struct Waiting {
    Waiting() { QApplication::setOverrideCursor(Qt::WaitCursor); }
    ~Waiting() { QApplication::restoreOverrideCursor(); }
};
const QColor kLine(60, 65, 75), kSteel(30, 90, 190), kConcrete(232, 232, 226), kSoil(214, 196, 168);

// Cota horizontal ou vertical com o texto no meio.
void dimension(QPainter& p, QPointF a, QPointF b, const QString& text) {
    p.setPen(QPen(QColor(110, 115, 125), 1));
    p.drawLine(a, b);
    const bool flat = std::abs(a.y() - b.y()) < 1;
    const QPointF tick = flat ? QPointF(0, 4) : QPointF(4, 0);
    p.drawLine(a - tick, a + tick);
    p.drawLine(b - tick, b + tick);
    const QRectF box = QRectF(p.fontMetrics().boundingRect(text)).adjusted(-3, 0, 3, 0);
    QRectF at(QPointF(), box.size());
    at.moveCenter((a + b) / 2);
    p.fillRect(at, Qt::white);
    p.setPen(QColor(40, 45, 55));
    p.drawText(at, Qt::AlignCenter, text);
}
}

FootingDrawing::FootingDrawing(QWidget* parent) : QWidget(parent) {
    setObjectName("footingDrawing");
    setMinimumSize(300, 260);
}

void FootingDrawing::show(const model::StructuralModel& m, const model::Footing& footing,
                          const foundations::FootingDesign& design) {
    layout_ = foundations::layoutOf(m, footing);
    footing_ = footing;
    design_ = design;
    update();
}

void FootingDrawing::clear() {
    footing_.reset();
    update();
}

void FootingDrawing::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), Qt::white);
    p.setRenderHint(QPainter::Antialiasing);
    if (!footing_ || !design_.errors.empty()) {
        p.setPen(Qt::gray);
        p.drawText(rect().adjusted(20, 20, -20, -20), Qt::AlignCenter | Qt::TextWordWrap,
                   footing_ ? QString::fromStdString(design_.errors.front()) : tr("Nenhuma fundação escolhida."));
        return;
    }
    // Lado a lado se houver largura; senão, um em cima do outro.
    const QRectF all = QRectF(rect()).adjusted(8, 8, -8, -8);
    if (footing_->kind == model::FootingKind::Raft) {
        if (!design_.raft) return;
        // Os dois mapas lado a lado ou um em cima do outro: o que os deixar maiores.
        const double beside = std::min((all.width() / 2 - 60) / footing_->a, (all.height() - 60) / footing_->b);
        const double over = std::min((all.width() - 60) / footing_->a, (all.height() / 2 - 60) / footing_->b);
        const bool wide = beside > over;
        drawMap(p, {all.left(), all.top(), wide ? all.width() / 2 - 6 : all.width(), wide ? all.height() : all.height() / 2 - 4}, true);
        drawMap(p, {wide ? all.center().x() + 6 : all.left(), wide ? all.top() : all.center().y() + 4, wide ? all.width() / 2 - 6 : all.width(),
                    wide ? all.height() : all.height() / 2 - 4}, false);
        return;
    }
    if (footing_->kind == model::FootingKind::Strip) {
        drawLayout(p, {all.left(), all.top(), all.width(), all.height() * 0.44});
        drawProfile(p, {all.left(), all.top() + all.height() * 0.46, all.width(), all.height() * 0.54});
        return;
    }
    if (footing_->kind != model::FootingKind::Isolated) {
        drawLayout(p, {all.left(), all.top(), all.width(), all.height() * 0.58});
        drawAlong(p, {all.left(), all.top() + all.height() * 0.60, all.width(), all.height() * 0.40});
        return;
    }
    if (all.width() > 1.15 * all.height()) {
        drawPlan(p, {all.left(), all.top(), all.width() / 2 - 6, all.height()});
        drawSection(p, {all.center().x() + 6, all.top(), all.width() / 2 - 6, all.height()});
    } else {
        drawPlan(p, {all.left(), all.top(), all.width(), all.height() * 0.58});
        drawSection(p, {all.left(), all.top() + all.height() * 0.60, all.width(), all.height() * 0.40});
    }
}

void FootingDrawing::drawPlan(QPainter& p, const QRectF& area) const {
    const auto& f = *footing_;
    p.setPen(kLine);
    p.drawText(area, Qt::AlignTop | Qt::AlignLeft, tr("Planta: tensão no solo e barras"));
    const QRectF room = area.adjusted(46, 24, -10, -62);
    const double scale = std::min(room.width() / f.a, room.height() / f.b);
    if (!(scale > 0)) return;
    const auto at = [&](double x, double y) { return QPointF(room.center().x() + x * scale, room.center().y() - y * scale); };
    const QRectF base(at(-f.a / 2, f.b / 2), at(f.a / 2, -f.b / 2));
    const auto soil = foundations::contact(f.a, f.b, design_.n, design_.ex, design_.ey);
    constexpr int kCells = 28;
    if (soil)
        for (int i = 0; i < kCells; ++i)
            for (int j = 0; j < kCells; ++j) {
                const double x = ((i + 0.5) / kCells - 0.5) * f.a, y = ((j + 0.5) / kCells - 0.5) * f.b;
                const double s = soil->plane[0] + soil->plane[1] * x + soil->plane[2] * y;
                if (s <= 0) continue;  // sem contato: fica branco
                QColor colour = utilizationColor(s / f.soil);
                colour.setAlpha(110);
                const QPointF corner = at(x - f.a / kCells / 2, y + f.b / kCells / 2);
                p.fillRect(QRectF(corner, QSizeF(f.a / kCells * scale + 0.6, f.b / kCells * scale + 0.6)), colour);
            }
    p.setBrush(Qt::NoBrush);
    // As barras, na posição real.
    for (int k = 0; k < 2; ++k) {
        const auto& s = design_.steel[static_cast<std::size_t>(k)];
        const double across = k ? f.a : f.b, half = (k ? f.b : f.a) / 2 - f.cover;
        p.setPen(QPen(k ? QColor(30, 90, 190, 150) : QColor(190, 60, 40, 150), 1));
        for (int i = 0; i < s.bars; ++i) {
            const double t = -across / 2 + f.cover + s.diameter / 2 + i * s.spacing;
            p.drawLine(k ? at(t, -half) : at(-half, t), k ? at(t, half) : at(half, t));
        }
    }
    p.setPen(QPen(kLine, 1.6));
    p.drawRect(base);
    if (f.sloped && layout_.edge < f.h - 1e-6) {
        // As arestas da face inclinada, dos cantos à mesa.
        const QRectF seat(at(-layout_.topA / 2, layout_.topB / 2), at(layout_.topA / 2, -layout_.topB / 2));
        p.setPen(QPen(kLine, 1.3));
        p.drawRect(seat);
        p.drawLine(base.topLeft(), seat.topLeft()), p.drawLine(base.topRight(), seat.topRight());
        p.drawLine(base.bottomLeft(), seat.bottomLeft()), p.drawLine(base.bottomRight(), seat.bottomRight());
    }
    p.setBrush(QColor(90, 95, 105));
    p.drawRect(QRectF(at(-design_.ap / 2, design_.bp / 2), at(design_.ap / 2, -design_.bp / 2)));
    p.setBrush(Qt::NoBrush);
    dimension(p, {base.left(), base.bottom() + 14}, {base.right(), base.bottom() + 14}, centimetres(f.a) + " cm (X)");
    dimension(p, {base.left() - 16, base.top()}, {base.left() - 16, base.bottom()}, centimetres(f.b));
    const auto bars = [&](int k) {
        const auto& s = design_.steel[static_cast<std::size_t>(k)];
        return s.bars ? footingSteelChoice(s) : tr("não cabe");
    };
    QRectF text(area.left(), base.bottom() + 24, area.width(), 18);
    p.setPen(QColor(190, 60, 40));
    p.drawText(text, Qt::AlignCenter, tr("Paralelas a X: %1").arg(bars(0)));
    text.translate(0, 17);
    p.setPen(kSteel);
    p.drawText(text, Qt::AlignCenter, tr("Paralelas a Y: %1").arg(bars(1)));
}

void FootingDrawing::drawSection(QPainter& p, const QRectF& area) const {
    const auto& f = *footing_;
    p.setPen(kLine);
    p.drawText(area, Qt::AlignTop | Qt::AlignLeft, tr("Corte paralelo a X"));
    const double stub = std::max(0.35, 0.25 * f.a);  // pilar mostrado acima do terreno
    const QRectF room = area.adjusted(48, 26, -54, -26);
    const double scale = std::min(room.width() / f.a, room.height() / (f.depth + stub));
    if (!(scale > 0)) return;
    const double bottom = room.center().y() + (f.depth + stub) * scale / 2;
    const auto at = [&](double x, double z) { return QPointF(room.center().x() + x * scale, bottom - z * scale); };
    // Terreno.
    p.fillRect(QRectF(at(-f.a / 2 - 0.15 * f.a, f.depth), at(f.a / 2 + 0.15 * f.a, 0)), kSoil);
    p.setPen(QPen(QColor(120, 95, 60), 1.5));
    p.drawLine(at(-0.65 * f.a, f.depth), at(0.65 * f.a, f.depth));
    p.setPen(QPen(kLine, 1.5));
    p.setBrush(kConcrete);
    p.drawRect(QRectF(at(-design_.ap / 2, f.depth + stub), at(design_.ap / 2, f.h)));
    const double edge = f.sloped ? layout_.edge : f.h, seat = edge < f.h - 1e-6 ? layout_.topA / 2 : f.a / 2;
    p.drawPolygon(QPolygonF{at(-f.a / 2, 0), at(f.a / 2, 0), at(f.a / 2, edge), at(seat, f.h), at(-seat, f.h), at(-f.a / 2, edge)});
    p.setBrush(Qt::NoBrush);
    // Armadura com os ganchos, a outra direção em corte e os arranques.
    const auto& x = design_.steel[0];
    const auto& y = design_.steel[1];
    if (x.bars) {
        const double hook = (x.length - (f.a - 2 * f.cover)) / 2, z = f.h - x.d, half = f.a / 2 - f.cover;
        p.setPen(QPen(QColor(190, 60, 40), 2));
        p.drawPolyline(QPolygonF{at(-half, z + hook), at(-half, z), at(half, z), at(half, z + hook)});
    }
    if (y.bars) {
        p.setPen(Qt::NoPen);
        p.setBrush(kSteel);
        const double z = f.h - y.d;
        for (int i = 0; i < y.bars; ++i)
            p.drawEllipse(at(-f.a / 2 + f.cover + y.diameter / 2 + i * y.spacing, z), 2.2, 2.2);
        p.setBrush(Qt::NoBrush);
    }
    p.setPen(QPen(QColor(60, 120, 70), 1.6));
    for (int side : {-1, 1}) {
        const auto* s = design_.starters.empty() ? nullptr : &design_.starters.front();
        const double at0 = side * (design_.ap / 2 - 0.04), foot = s ? f.h - s->down : f.cover + 0.03;
        p.drawPolyline(QPolygonF{at(at0, std::min(f.depth + stub * 0.8, s ? f.h + s->up : 1e9)), at(at0, foot), at(at0 + side * (s ? s->leg : 0.12), foot)});
    }
    const double right = at(f.a / 2, 0).x() + 14, left = at(-f.a / 2, 0).x() - 14;
    dimension(p, {right, at(0, f.h).y()}, {right, at(0, 0).y()}, tr("h %1").arg(centimetres(f.h)));
    dimension(p, {left, at(0, f.depth).y()}, {left, at(0, 0).y()}, centimetres(f.depth));
    if (edge < f.h - 1e-6) dimension(p, {left + 26, at(0, edge).y()}, {left + 26, at(0, 0).y()}, centimetres(edge));
    p.setPen(QColor(40, 45, 55));
    p.drawText(QRectF(area.left(), bottom + 6, area.width(), 18), Qt::AlignCenter,
               tr("Medidas em cm · concreto %1 m³ · aço %2 kg").arg(decimal(design_.volume, 2), decimal(design_.steelMass, 1)));
}

namespace {
QColor between(const QColor& a, const QColor& b, double t) {
    t = std::clamp(t, 0.0, 1.0);
    const auto mix = [t](int u, int v) { return static_cast<int>(std::lround(u + (v - u) * t)); };
    return {mix(a.red(), b.red()), mix(a.green(), b.green()), mix(a.blue(), b.blue())};
}
const QColor kPressLow(255, 243, 222), kPressHigh(200, 98, 20), kSinkLow(231, 240, 251), kSinkHigh(36, 92, 164), kOver(200, 30, 30);
}

void FootingDrawing::drawMap(QPainter& p, const QRectF& area, bool pressure) const {
    const auto& f = *footing_;
    const auto& raft = *design_.raft;
    const auto& values = pressure ? raft.pressure : raft.sunk;
    if (values.empty()) return;
    const auto [low, high] = std::minmax_element(values.begin(), values.end());
    const double from = *low, to = *high, unit = pressure ? 1e3 : 1e-3;
    p.setPen(kLine);
    p.drawText(area, Qt::AlignTop | Qt::AlignLeft,
               pressure ? tr("Maior tensão no solo: de %1 a %2 kPa (admissível %3)").arg(decimal(from / unit, 0), decimal(to / unit, 0), decimal(f.soil / unit, 0))
                        : tr("Maior recalque: de %1 a %2 mm").arg(decimal(from / unit, 1), decimal(to / unit, 1)));
    const QRectF room = area.adjusted(46, 22, -10, -26);
    const double scale = std::min(room.width() / f.a, room.height() / f.b);
    if (!(scale > 0)) return;
    const auto at = [&](double x, double y) { return QPointF(room.center().x() + (x - layout_.cx) * scale, room.center().y() - (y - layout_.cy) * scale); };
    const std::size_t nx = raft.xs.size();
    p.setRenderHint(QPainter::Antialiasing, false);
    for (std::size_t j = 0; j + 1 < raft.ys.size(); ++j)
        for (std::size_t i = 0; i + 1 < nx; ++i) {
            const double v = (values[j * nx + i] + values[j * nx + i + 1] + values[(j + 1) * nx + i] + values[(j + 1) * nx + i + 1]) / 4;
            const double t = to - from > 1e-9 * std::abs(to) ? (v - from) / (to - from) : 0.5;
            const QColor colour = pressure && v > f.soil * (1 + 1e-6) ? kOver : pressure ? between(kPressLow, kPressHigh, t) : between(kSinkLow, kSinkHigh, t);
            p.fillRect(QRectF(at(raft.xs[i], raft.ys[j + 1]), at(raft.xs[i + 1], raft.ys[j])).adjusted(0, 0, 0.6, 0.6), colour);
        }
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(kLine, 1.6));
    p.setBrush(Qt::NoBrush);
    const QRectF base(at(layout_.cx - f.a / 2, layout_.cy + f.b / 2), at(layout_.cx + f.a / 2, layout_.cy - f.b / 2));
    p.drawRect(base);
    // Pilares, com o recalque de cada um no mapa de recalques. O texto tem fundo claro, para ler sobre a cor.
    for (std::size_t i = 0; i < layout_.pillars.size(); ++i) {
        const auto& q = layout_.pillars[i];
        const double half = std::max(2.5, q.ap / 2 * scale), tall = std::max(2.5, q.bp / 2 * scale);
        const QPointF c = at(q.x, q.y);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(60, 65, 75));
        if (q.round) p.drawEllipse(c, half, tall);
        else p.drawRect(QRectF(c.x() - half, c.y() - tall, 2 * half, 2 * tall));
        if (pressure || i >= design_.sunk.size()) continue;
        const QString text = decimal(design_.sunk[i] * 1000, 1);
        QRectF box = QRectF(p.fontMetrics().boundingRect(text)).adjusted(-3, 0, 3, 0);
        box.moveCenter({c.x(), c.y() - tall - box.height() / 2 - 2});
        if (box.top() < base.top()) box.moveCenter({c.x(), c.y() + tall + box.height() / 2 + 2});
        if (box.left() < base.left()) box.moveLeft(base.left());
        if (box.right() > base.right()) box.moveRight(base.right());
        p.fillRect(box, QColor(255, 255, 255, 215));
        p.setPen(QColor(40, 45, 55));
        p.drawText(box, Qt::AlignCenter, text);
    }
    p.setBrush(Qt::NoBrush);
    dimension(p, {base.left(), base.bottom() + 13}, {base.right(), base.bottom() + 13}, centimetres(f.a) + " cm (X)");
    dimension(p, {base.left() - 16, base.top()}, {base.left() - 16, base.bottom()}, centimetres(f.b));
}

void FootingDrawing::drawProfile(QPainter& p, const QRectF& area) const {
    const auto& line = design_.profile;
    if (line.size() < 2) return;
    double press = footing_->soil, sunk = 0;
    for (const auto& q : line) press = std::max(press, q[1]), sunk = std::max(sunk, q[2]);
    const double from = line.front()[0], to = line.back()[0];
    const auto chart = [&](const QRectF& box, const QString& title, std::size_t k, double top, const QColor& colour, bool limit, double unit, int places) {
        p.setPen(kLine);
        p.drawText(box, Qt::AlignTop | Qt::AlignLeft, title);
        const QRectF room = box.adjusted(46, 22, -14, -6);
        if (room.height() < 20 || !(top > 0)) return;
        // Para baixo, como o solo: o zero em cima.
        const auto at = [&](double t, double v) { return QPointF(room.left() + (t - from) / (to - from) * room.width(), room.top() + v / (1.12 * top) * room.height()); };
        p.setPen(QPen(QColor(205, 208, 214), 1));
        for (const auto& q : layout_.pillars) {
            const double t = layout_.alongX ? q.x : q.y;
            p.drawLine(at(t, 0), at(t, 1.12 * top));
        }
        if (limit) {
            p.setPen(QPen(kOver, 1.2, Qt::DashLine));
            p.drawLine(at(from, footing_->soil), at(to, footing_->soil));
        }
        QPolygonF curve;
        for (const auto& q : line) curve << at(q[0], q[k]);
        QPolygonF fill = curve;
        fill << at(to, 0) << at(from, 0);
        QColor light = colour;
        light.setAlpha(45);
        p.setPen(Qt::NoPen), p.setBrush(light), p.drawPolygon(fill), p.setBrush(Qt::NoBrush);
        p.setPen(QPen(colour, 2)), p.drawPolyline(curve);
        p.setPen(QPen(kLine, 1.2)), p.drawLine(at(from, 0), at(to, 0));
        // O maior e o menor valor.
        const auto [low, high] = std::minmax_element(line.begin(), line.end(), [k](const auto& a, const auto& b) { return a[k] < b[k]; });
        for (const auto& mark : {high, low}) {
            const QString text = decimal((*mark)[k] / unit, places);
            QRectF label = QRectF(p.fontMetrics().boundingRect(text)).adjusted(-3, 0, 3, 0);
            const QPointF spot = at((*mark)[0], (*mark)[k]);
            label.moveCenter({std::clamp(spot.x(), room.left() + label.width() / 2, room.right() - label.width() / 2), spot.y() - label.height() / 2 - 4});
            p.fillRect(label, QColor(255, 255, 255, 215));
            p.setPen(QColor(40, 45, 55)), p.drawText(label, Qt::AlignCenter, text);
            p.setPen(Qt::NoPen), p.setBrush(colour), p.drawEllipse(spot, 3, 3), p.setBrush(Qt::NoBrush);
        }
    };
    chart({area.left(), area.top(), area.width(), area.height() / 2 - 2}, tr("Maior tensão no solo (kPa); tracejada: admissível, %1").arg(decimal(footing_->soil / 1e3, 0)), 1, press, kPressHigh, true, 1e3, 0);
    chart({area.left(), area.center().y() + 2, area.width(), area.height() / 2 - 2}, tr("Maior recalque (mm)"), 2, sunk, kSinkHigh, false, 1e-3, 1);
}

void FootingDrawing::drawLayout(QPainter& p, const QRectF& area) const {
    const auto& f = *footing_;
    const bool cap = f.kind == model::FootingKind::PileCap;
    p.setPen(kLine);
    p.drawText(area, Qt::AlignTop | Qt::AlignLeft, cap ? tr("Planta: estacas e armadura principal") : f.kind == model::FootingKind::Strip ? tr("Planta: sapata, viga e pilares") : tr("Planta: divisa, sapata, viga e pilares"));
    double x0 = -layout_.ap / 2, x1 = layout_.ap / 2, y0 = -layout_.bp / 2, y1 = layout_.bp / 2;
    for (const auto& q : layout_.outline) x0 = std::min(x0, q[0]), x1 = std::max(x1, q[0]), y0 = std::min(y0, q[1]), y1 = std::max(y1, q[1]);
    const double far = layout_.sign * layout_.distance;
    const QPointF second = layout_.alongX ? QPointF(far, 0) : QPointF(0, far);
    if (layout_.beam) {
        x0 = std::min(x0, second.x() - layout_.ap2 / 2 - 0.2), x1 = std::max(x1, second.x() + layout_.ap2 / 2 + 0.2);
        y0 = std::min(y0, second.y() - layout_.bp2 / 2 - 0.2), y1 = std::max(y1, second.y() + layout_.bp2 / 2 + 0.2);
    }
    const QRectF room = area.adjusted(52, 24, -14, -44);
    const double scale = std::min(room.width() / (x1 - x0), room.height() / (y1 - y0));
    if (!(scale > 0)) return;
    const auto at = [&](double x, double y) {
        return QPointF(room.center().x() + (x - (x0 + x1) / 2) * scale, room.center().y() - (y - (y0 + y1) / 2) * scale);
    };
    QPolygonF base;
    for (const auto& q : layout_.outline) base << at(q[0], q[1]);
    const bool strip = f.kind == model::FootingKind::Strip;
    if (const auto soil = cap || strip ? std::nullopt : foundations::contact(f.a, f.b, design_.n, design_.ex, design_.ey)) {
        QColor colour = utilizationColor(soil->peak / f.soil);
        colour.setAlpha(90);
        p.setBrush(colour);
    } else {
        p.setBrush(kConcrete);
    }
    p.setPen(QPen(kLine, 1.6));
    p.drawPolygon(base);
    p.setBrush(Qt::NoBrush);
    if (layout_.beam) {
        // Barras da aba, a viga e a linha da divisa.
        const auto& bent = design_.steel[layout_.alongX ? 1 : 0];
        const double length = layout_.alongX ? f.a : f.b, reach = (layout_.alongX ? f.b : f.a) / 2 - f.cover;
        p.setPen(QPen(QColor(30, 90, 190, 130), 1));
        for (int i = 0; i < bent.bars; ++i) {
            const double t = layout_.sign * (layout_.from + f.cover + (length - 2 * f.cover) * (bent.bars > 1 ? double(i) / (bent.bars - 1) : 0.5));
            p.drawLine(layout_.alongX ? at(t, -reach) : at(-reach, t), layout_.alongX ? at(t, reach) : at(reach, t));
        }
        const double t0 = layout_.sign * layout_.from, t1 = layout_.sign * layout_.to, half = f.beamWidth / 2;
        p.setPen(QPen(kLine, 1.4));
        p.setBrush(QColor(190, 60, 40, 60));
        p.drawRect(QRectF(layout_.alongX ? at(t0, half) : at(-half, t0), layout_.alongX ? at(t1, -half) : at(half, t1)).normalized());
        p.setBrush(QColor(90, 95, 105));
        p.drawRect(QRectF(at(second.x() - layout_.ap2 / 2, second.y() + layout_.bp2 / 2), at(second.x() + layout_.ap2 / 2, second.y() - layout_.bp2 / 2)));
        if (f.kind == model::FootingKind::Boundary || (f.atLimit && !strip)) {
            p.setPen(QPen(QColor(200, 30, 30), 2, Qt::DashDotLine));
            p.drawLine(layout_.alongX ? at(t0, y0 - 0.1) : at(x0 - 0.1, t0), layout_.alongX ? at(t0, y1 + 0.1) : at(x1 + 0.1, t0));
            p.drawText(layout_.alongX ? at(t0, y1) + QPointF(4, 12) : at(x0, t0) + QPointF(4, -4), tr("divisa"));
        }
    }
    p.setPen(QPen(QColor(90, 80, 60), 1.4, Qt::DashLine));
    p.setBrush(QColor(214, 196, 168, 150));
    for (const auto& pile : layout_.piles) p.drawEllipse(at(pile[0], pile[1]), f.pileDiameter / 2 * scale, f.pileDiameter / 2 * scale);
    p.setBrush(Qt::NoBrush);
    if (layout_.piles.size() > 1) {
        // Tirantes de estaca a estaca.
        p.setPen(QPen(QColor(190, 60, 40), 2.4));
        const std::size_t ring = layout_.piles.size() == 5 ? 4 : layout_.piles.size();
        for (std::size_t i = 0; i < (ring == 2 ? 1 : ring); ++i) {
            const auto &a = layout_.piles[i], &b = layout_.piles[(i + 1) % ring];
            const double length = std::hypot(b[0] - a[0], b[1] - a[1]), over = design_.bars.empty() ? 0.0 : (design_.bars.front().straight - length) / 2;
            const double ux = (b[0] - a[0]) / length * over, uy = (b[1] - a[1]) / length * over;
            p.drawLine(at(a[0] - ux, a[1] - uy), at(b[0] + ux, b[1] + uy));
        }
    }
    p.setPen(QPen(kLine, 1));
    p.setBrush(QColor(90, 95, 105));
    p.drawRect(QRectF(at(-layout_.ap / 2, layout_.bp / 2), at(layout_.ap / 2, -layout_.bp / 2)));
    for (const auto& q : layout_.pillars) p.drawRect(QRectF(at(q.x - q.ap / 2, q.y + q.bp / 2), at(q.x + q.ap / 2, q.y - q.bp / 2)));
    p.setBrush(Qt::NoBrush);
    double left = 1e9, right = -1e9, low = 1e9, high = -1e9;
    for (const auto& q : layout_.outline) left = std::min(left, q[0]), right = std::max(right, q[0]), low = std::min(low, q[1]), high = std::max(high, q[1]);
    const double under = at(0, y0).y() + 16, aside = at(x0, 0).x() - 18;
    dimension(p, {at(left, 0).x(), under}, {at(right, 0).x(), under}, centimetres(right - left) + " cm (X)");
    dimension(p, {aside, at(0, high).y()}, {aside, at(0, low).y()}, centimetres(high - low));
    if (layout_.beam && !strip) {
        const QPointF a = layout_.alongX ? QPointF(at(0, 0).x(), under + 18) : QPointF(at(x1, 0).x() + 8, at(0, 0).y());
        const QPointF b = layout_.alongX ? QPointF(at(far, 0).x(), under + 18) : QPointF(at(x1, 0).x() + 8, at(0, far).y());
        dimension(p, a, b, centimetres(layout_.distance));
    }
}

void FootingDrawing::drawAlong(QPainter& p, const QRectF& area) const {
    const auto& f = *footing_;
    const bool cap = f.kind == model::FootingKind::PileCap;
    p.setPen(kLine);
    p.drawText(area, Qt::AlignTop | Qt::AlignLeft, cap ? tr("Corte paralelo a X") : tr("Corte ao longo da viga"));
    double t0 = 1e9, t1 = -1e9;
    for (const auto& q : layout_.outline) {
        const double t = cap || layout_.alongX ? q[0] : q[1];
        t0 = std::min(t0, (cap ? 1 : layout_.sign) * t), t1 = std::max(t1, (cap ? 1 : layout_.sign) * t);
    }
    const double slab0 = t0, slab1 = t1, H = layout_.height, stub = 0.5, pile = cap ? 0.6 : 0;
    if (layout_.beam) t1 = std::max(t1, layout_.distance + 0.3);
    const QRectF room = area.adjusted(56, 24, -56, -26);
    const double scale = std::min(room.width() / (t1 - t0), room.height() / (f.depth + stub + pile));
    if (!(scale > 0)) return;
    const double bottom = room.center().y() + (f.depth + stub + pile) * scale / 2 - pile * scale;
    const auto at = [&](double t, double z) { return QPointF(room.center().x() + (t - (t0 + t1) / 2) * scale, bottom - z * scale); };
    p.fillRect(QRectF(at(t0 - 0.2, f.depth), at(t1 + 0.2, -pile)), kSoil);
    p.setPen(QPen(QColor(120, 95, 60), 1.5));
    p.drawLine(at(t0 - 0.2, f.depth), at(t1 + 0.2, f.depth));
    p.setPen(QPen(kLine, 1.4));
    p.setBrush(kConcrete);
    for (const auto& q : layout_.piles) p.drawRect(QRectF(at(q[0] - f.pileDiameter / 2, f.pileEmbed), at(q[0] + f.pileDiameter / 2, -pile)));
    const double w = cap || layout_.alongX ? layout_.ap : layout_.bp, w2 = layout_.alongX ? layout_.ap2 : layout_.bp2;
    p.drawRect(QRectF(at(-w / 2, f.depth + stub), at(w / 2, H)));
    if (layout_.beam) p.drawRect(QRectF(at(layout_.distance - w2 / 2, f.depth + stub), at(layout_.distance + w2 / 2, H)));
    if (cap) {
        p.drawRect(QRectF(at(slab0, H), at(slab1, 0)));
        if (f.piles > 1) {
            const double z = std::max(f.pileEmbed, f.cover) + 0.01, hook = std::min(0.25, H - z - f.cover);
            p.setPen(QPen(QColor(190, 60, 40), 2));
            p.drawPolyline(QPolygonF{at(slab0 + f.cover, z + hook), at(slab0 + f.cover, z), at(slab1 - f.cover, z), at(slab1 - f.cover, z + hook)});
            // As bielas do modelo.
            p.setPen(QPen(QColor(70, 120, 180), 1.4, Qt::DashLine));
            for (const auto& q : layout_.piles)
                if (std::abs(q[0]) > 1e-6) p.drawLine(at(q[0], z), at((q[0] > 0 ? 1 : -1) * w / 4, H));
        }
    } else {
        p.drawRect(QRectF(at(layout_.from, H), at(layout_.to, 0)));
        p.setPen(QPen(kLine, 1, Qt::DashLine));
        p.drawLine(at(slab0, f.h), at(slab1, f.h));
        p.drawLine(at(slab1, 0), at(slab1, f.h));
        p.setPen(QPen(QColor(190, 60, 40), 2));
        p.drawLine(at(layout_.from + f.cover, H - f.cover), at(layout_.to - f.cover, H - f.cover));
        p.drawLine(at(layout_.from + f.cover, f.cover), at(layout_.to - f.cover, f.cover));
    }
    p.setBrush(Qt::NoBrush);
    const double right = at(t1, 0).x() + 22, left = at(t0, 0).x() - 22;
    dimension(p, {right, at(0, H).y()}, {right, at(0, 0).y()}, centimetres(H));
    dimension(p, {left, at(0, f.depth).y()}, {left, at(0, 0).y()}, centimetres(f.depth));
    p.setPen(QColor(40, 45, 55));
    p.drawText(QRectF(area.left(), area.bottom() - 18, area.width(), 18), Qt::AlignCenter,
               tr("Medidas em cm · concreto %1 m³ · aço %2 kg").arg(decimal(design_.volume, 2), decimal(design_.steelMass, 1)));
}

FootingDialog::FootingDialog(Document* document, QWidget* parent)
    : QDialog(parent), document_(document), nodes_(document->selectedNodes() + document->selectedSupports()) {
    setObjectName("footingDialog");
    setWindowTitle(tr("Fundações: sapatas e blocos sobre estacas"));
    QSize size(1260, 780);
    if (const auto* display = screen()) size = size.boundedTo(display->availableGeometry().size() - QSize(40, 60));
    resize(size);
    setWindowFlag(Qt::WindowMaximizeButtonHint);
    const auto& m = document->model();
    // Só os apoios valem; com um nó qualquer selecionado, "Criar" serve a todos.
    nodes_.removeIf([&](int id) { return !m.supports().count(id); });

    auto* form = form_ = new QFormLayout;
    kind_ = new QComboBox;
    kind_->setObjectName("footingKind");
    kind_->addItem(tr("Sapata isolada"), 0);
    kind_->addItem(tr("Sapata de divisa"), 1);
    kind_->addItem(tr("Sapata associada"), 2);
    kind_->addItem(tr("Bloco sobre estacas"), 3);
    kind_->addItem(tr("Sapata corrida"), 4);
    kind_->addItem(tr("Radier"), 5);
    kind_->setToolTip(tr("Corrida: uma sapata para todos os pilares de um alinhamento, com viga de rigidez. Radier: uma laje no solo sob "
                         "todos os pilares. Divisa: sapata encostada no limite do terreno, com viga de equilíbrio até um pilar interno. Associada: uma "
                         "sapata para dois pilares próximos, com viga de rigidez."));
    form->addRow(tr("Tipo"), kind_);
    limitSide_ = new QComboBox;
    limitSide_->setObjectName("footingLimitSide");
    for (const auto& text : {tr("−X (esquerda)"), tr("+X (direita)"), tr("−Y (frente)"), tr("+Y (fundos)")}) limitSide_->addItem(text);
    limitSide_->setToolTip(tr("De que lado dos pilares está a divisa. A viga de equilíbrio vai para o lado oposto, até o pilar "
                              "alinhado mais próximo."));
    form->addRow(tr("Divisa do lado"), limitSide_);
    way_ = new QComboBox;
    way_->setObjectName("footingWay");
    way_->addItems({tr("X"), tr("Y")});
    way_->setToolTip(tr("Uma sapata para cada linha de dois ou mais pilares nesta direção."));
    form->addRow(tr("Paralela a"), way_);
    const auto pillars = [&](QComboBox*& box, const char* name, const QString& label) {
        box = new QComboBox;
        box->setObjectName(name);
        for (const auto& [node, support] : m.supports()) {
            int column = 0;
            if (foundations::checkNode(m, node, &column).empty())
                box->addItem(QString("%1 (N%2)").arg(QString::fromStdString(m.elementName(column))).arg(node), node);
        }
        form->addRow(label, box);
    };
    pillars(column_, "footingColumn", tr("Pilar"));
    pillars(other_, "footingOther", tr("Outro pilar"));
    sloped_ = new QCheckBox(tr("Face de cima inclinada (menos concreto)"));
    sloped_->setObjectName("footingSloped");
    sloped_->setToolTip(tr("A altura diminui do pilar até a borda. O programa escolhe a altura da borda: pelo menos h/3 e 15 cm, com rampa de "
                           "até 30° para dispensar fôrma em cima. Desmarcada: altura constante."));
    form->addRow(sloped_);
    atLimit_ = new QCheckBox(tr("O primeiro pilar está na divisa"));
    atLimit_->setObjectName("footingAtLimit");
    form->addRow(atLimit_);
    material_ = new QComboBox;
    material_->setObjectName("footingMaterial");
    material_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    addConcretes(material_, m);
    form->addRow(tr("Concreto"), material_);
    const model::Footing standard;
    const auto field = [&](QLineEdit*& edit, const char* name, const QString& label, double value, const QString& tip) {
        edit = new QLineEdit(plain(value));
        edit->setObjectName(name);
        edit->setMaximumWidth(80);
        edit->setToolTip(tip);
        form->addRow(label, edit);
    };
    field(gap_, "footingGap", tr("Folga até a divisa (cm)"), standard.gap * 100, tr("Entre a face do pilar e a divisa."));
    field(added_, "footingAdded", tr("Carga a mais (kN/m²)"), 0, {});
    piles_ = new QComboBox;
    piles_->setObjectName("footingPiles");
    piles_->addItem(tr("Automático"), 0);
    for (int n = 1; n <= 5; ++n) piles_->addItem(QString::number(n), n);
    piles_->setToolTip(tr("Automático: o menor número, até 5, que atende."));
    form->addRow(tr("Estacas por bloco"), piles_);
    field(pile_, "footingPile", tr("Diâmetro da estaca (cm)"), standard.pileDiameter * 100, {});
    field(pileLoad_, "footingPileLoad", tr("Carga por estaca (kN)"), standard.pileLoad / 1000,
          tr("Do projeto geotécnico e do fornecedor. O valor inicial é só um exemplo."));
    field(spacing_, "footingSpacing", tr("Entre estacas (cm)"), standard.pileSpacing * 100,
          tr("Entre eixos. Usual: 3 diâmetros nas moldadas no local e 2,5 nas pré-moldadas."));
    field(margin_, "footingMargin", tr("Da estaca à face (cm)"), standard.pileMargin * 100, tr("Folga de concreto em volta das estacas."));
    field(soil_, "footingSoil", tr("Tensão admissível (kPa)"), standard.soil / 1000,
          tr("Vem da sondagem e do projeto geotécnico. O valor inicial é só um exemplo. 1 kgf/cm² ≈ 98 kPa."));
    field(depth_, "footingDepth", tr("Profundidade da base (cm)"), standard.depth * 100,
          tr("Do terreno até a base. O nó do apoio é o topo da sapata."));
    field(friction_, "footingFriction", tr("Atrito com o solo (tan δ)"), standard.friction,
          tr("Para o deslizamento. 0 não verifica (por exemplo, com vigas baldrames que travam as sapatas)."));
    field(backfill_, "footingBackfill", tr("Peso do aterro (kN/m³)"), standard.soilWeight / 1000,
          tr("Do solo sobre a sapata."));
    field(cover_, "footingCover", tr("Cobrimento (cm)"), standard.cover * 100, tr("Contra o solo, use 4 cm ou mais."));
    field(subgrade_, "footingSubgrade", tr("Reação do solo kv (kN/m³)"), 0,
          tr("Do relatório geotécnico. Com ele, a sapata cede (recalque) e a estrutura redistribui os esforços. "
             "0 = apoio que não cede. 1 kgf/cm³ ≈ 9807 kN/m³."));
    // Atalho da distância usual ao trocar o diâmetro.
    connect(pile_, &QLineEdit::textEdited, this, [this](const QString& text) {
        if (const auto v = units::parseDecimal(text.toStdString()); v && *v > 0) spacing_->setText(plain(std::round(*v * 3)));
    });
    auto* estimate = new QPushButton(tr("Estimar kv"));
    estimate->setObjectName("footingEstimate");
    estimate->setAutoDefault(false);
    estimate->setToolTip(tr("kv = 120 × tensão admissível (Bowles). É uma estimativa grosseira, só para sentir o "
                            "efeito: o valor de projeto vem do geotécnico."));
    connect(estimate, &QPushButton::clicked, this, [this] {
        if (const auto soil = units::parseDecimal(soil_->text().toStdString()))
            subgrade_->setText(plain(std::round(foundations::estimatedSubgrade(*soil * 1000) / 1000)));
    });
    form->addRow(QString(), estimate);
    soilOff_ = new QLabel(tr("Solo ignorado: o prédio é calculado com apoios que não cedem. Para usar o kv, ligue "
                             "“Recalque do solo” em Considerações."));
    soilOff_->setObjectName("footingSoilOff");
    soilOff_->setWordWrap(true);
    form->addRow(soilOff_);
    phi_ = new QComboBox;
    phi_->setObjectName("footingPhi");
    phi_->addItem(tr("Automática"), 0.0);
    for (double d : concrete::barDiameters())
        if (d > 0.0099 && d < 0.0251) phi_->addItem(QString::fromUtf8("φ") + plain(units::toMilli(d)) + " mm", d);
    form->addRow(tr("Bitola"), phi_);

    const auto button = [&](const QString& text, const char* name, const QString& tip, const std::function<void()>& run) {
        auto* b = new QPushButton(text);
        b->setObjectName(name);
        b->setToolTip(tip);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, run);
        return b;
    };
    auto* create = create_ = button(QString(), "footingCreate", tr("Calcula a estrutura, se preciso, e escolhe lados, altura e armadura."),
                          [this] {
                              model::Footing data;
                              if (!readForm(data, false)) return;
                              const auto before = document_->model().footings();
                              const Waiting busy;
                              const int made = document_->createFootings(data, nodes_, data.kind == model::FootingKind::Strip ? way_->currentIndex() : limitSide_->currentIndex());
                              refresh();
                              if (!made) status_->setText(tr("Nenhuma fundação criada: veja o motivo na aba Mensagens."));
                              // Mostra a primeira que nasceu.
                              for (const auto& [id, f] : document_->model().footings())
                                  if (const auto old = before.find(id); old == before.end() || old->second != f) {
                                      if (made) select(id);
                                      break;
                                  }
                          });
    const auto none = [this] { status_->setText(tr("Marque na tabela as sapatas que devem mudar.")); };
    auto* resize = button(tr("Redimensionar marcadas"), "footingResize",
                          tr("Aplica os dados acima e escolhe de novo os lados e a altura."), [this, none] {
        const auto ids = marked();
        if (ids.isEmpty()) return none();
        model::Footing data;
        if (!readForm(data, false)) return;
        auto* undo = document_->undoStack();
        const Waiting busy;
        undo->beginMacro(tr("Dimensionar sapatas"));
        const bool ok = document_->changeFootings(ids, [&](model::Footing& f) {
            const auto old = f;
            f = data;
            f.id = old.id, f.node = old.node, f.group = old.group, f.a = old.a, f.b = old.b, f.h = old.h;
            f.kind = old.kind, f.partner = old.partner, f.shift = old.shift, f.turned = old.turned;
            f.others = old.others, f.shiftY = old.shiftY;
            f.beamWidth = old.beamWidth, f.beamHeight = old.beamHeight;
            if (!f.piles) f.piles = old.piles;
        }) && document_->resizeFootings(ids, piles_->currentData().toInt() == 0);
        undo->endMacro();
        refresh();
        if (!ok) status_->setText(tr("Não foi possível dimensionar: veja o motivo na aba Mensagens."));
    });

    auto* sizes = sizes_ = new QFormLayout;
    const auto side = [&](QLineEdit*& edit, const char* name, const QString& label) {
        edit = new QLineEdit;
        edit->setObjectName(name);
        edit->setMaximumWidth(80);
        sizes->addRow(label, edit);
    };
    side(a_, "footingA", tr("Lado em X (cm)"));
    side(b_, "footingB", tr("Lado em Y (cm)"));
    side(h_, "footingH", tr("Altura h (cm)"));
    side(beamWidth_, "footingBeamWidth", tr("Largura da viga (cm)"));
    side(beamHeight_, "footingBeamHeight", tr("Altura da viga (cm)"));
    turned_ = new QCheckBox(tr("Girar as estacas 90°"));
    turned_->setObjectName("footingTurned");
    sizes->addRow(turned_);
    auto* apply = button(tr("Aplicar às marcadas"), "footingApply",
                         tr("Usa os dados e as medidas digitadas, sem escolher outras; o programa só verifica."),
                         [this, none] {
        const auto ids = marked();
        if (ids.isEmpty()) return none();
        model::Footing data;
        if (!readForm(data, true)) return;
        document_->changeFootings(ids, [&](model::Footing& f) {
            const auto old = f;
            f = data;
            f.id = old.id, f.node = old.node, f.group = old.group;
            f.kind = old.kind, f.partner = old.partner, f.shift = old.shift;
            f.others = old.others, f.shiftY = old.shiftY;
            if (!f.piles) f.piles = old.piles;
        });
        refresh();
    });
    auto* erase = button(tr("Excluir marcadas"), "footingDelete", {}, [this] {
        if (const auto ids = marked(); !ids.isEmpty()) {
            document_->removeFootings(ids);
            refresh();
        }
    });

    for (auto* box : {kind_, limitSide_, way_, column_, other_, piles_}) {
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(8);
        box->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    }
    auto* left = new QWidget;
    auto* leftLayout = new QVBoxLayout(left);
    leftLayout->addLayout(form);
    leftLayout->addWidget(create);
    leftLayout->addWidget(resize);
    leftLayout->addSpacing(8);
    leftLayout->addLayout(sizes);
    leftLayout->addWidget(apply);
    leftLayout->addWidget(erase);
    auto* hint = new QLabel(tr("As cargas são as reações de todas as combinações. Sapatas rígidas e retangulares; blocos "
                               "rígidos de 1 a 5 estacas; sapata corrida e radier sobre molas. Para ligar as fundações: Analisar > Vigas baldrame."));
    hint->setWordWrap(true);
    leftLayout->addWidget(hint);
    leftLayout->addStretch(1);
    auto* scroll = new QScrollArea;  // telas baixas
    scroll->setWidget(left);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFixedWidth(384);

    table_ = new QTableWidget(0, 9);
    table_->setObjectName("footingTable");
    table_->setHorizontalHeaderLabels({tr("Fundação"), tr("Pilar"), tr("N serviço (kN)"), tr("Medidas (cm)"),
                                       tr("Solo (kPa) ou estaca (kN)"), tr("Diagonal ou biela (%)"), tr("Aço (kg)"), tr("Recalque (mm)"),
                                       tr("Situação")});
    table_->verticalHeader()->hide();
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setStretchLastSection(true);
    drawing_ = new FootingDrawing;
    report_ = new QTextEdit;
    report_->setObjectName("footingReport");
    report_->setReadOnly(true);
    report_->setMinimumWidth(300);
    auto* bottom = new QSplitter(Qt::Horizontal);
    girder_ = new BeamElevation;
    drawings_ = new QTabWidget;
    drawings_->setObjectName("footingDrawings");
    drawings_->addTab(drawing_, tr("Planta e corte"));
    drawings_->addTab(scrollable(girder_, true, {300, 240}), tr("Viga"));
    // As mesmas plantas e cortes das pranchas.
    auto* steel = new QWidget;
    auto* steelLayout = new QVBoxLayout(steel);
    steelLayout->setContentsMargins(0, 4, 0, 0);
    sheet_ = new QComboBox;
    sheet_->setObjectName("footingSheet");
    steel_ = new DrawingView;
    steel_->setObjectName("footingSteel");
    steelLayout->addWidget(sheet_);
    steelLayout->addWidget(steel_, 1);
    drawings_->addTab(steel, tr("Armadura"));
    connect(sheet_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i >= 0 && i < static_cast<int>(sheets_.size())) steel_->setDrawing(sheets_[static_cast<std::size_t>(i)]);
    });
    bottom->addWidget(drawings_);
    bottom->addWidget(report_);
    bottom->setSizes({500, 430});
    auto* right = new QSplitter(Qt::Vertical);
    right->addWidget(table_);
    right->addWidget(bottom);
    right->setSizes({220, 500});
    auto* top = new QHBoxLayout;
    top->addWidget(scroll);
    top->addWidget(right, 1);
    status_ = new QLabel;
    status_->setObjectName("footingStatus");
    status_->setWordWrap(true);
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(status_, 1);
    buttons->addWidget(button(tr("Fechar"), "footingClose", {}, [this] { reject(); }));
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top, 1);
    layout->addLayout(buttons);

    connect(table_, &QTableWidget::itemSelectionChanged, this, [this] {
        if (filling_) return;
        const auto rows = table_->selectionModel()->selectedRows();
        if (rows.isEmpty()) return;
        const int now = table_->currentRow();
        const int row = now >= 0 && table_->item(now, 0)->isSelected() ? now : rows.front().row();
        current_ = table_->item(row, 0)->data(Qt::UserRole).toInt();
        if (const auto found = document_->model().footings().find(current_); found != document_->model().footings().end())
            loadForm(found->second);
        showCurrent();
    });
    connect(document_, &Document::analysisChanged, this, [this] { syncSoil(); });
    connect(kind_, &QComboBox::currentIndexChanged, this, [this] { showKind(); });
    connect(kind_, &QComboBox::activated, this, [this] {
        // A borda usual muda com o tipo; o que já foi digitado fica.
        const QString limit = centimetres(model::Footing{}.gap), wide = "20";
        const bool elastic = kind() == model::FootingKind::Strip || kind() == model::FootingKind::Raft;
        if (gap_->text() == (elastic ? limit : wide)) gap_->setText(elastic ? wide : limit);
    });
    if (nodes_.size() == 2) {  // dois apoios escolhidos: são os da associada
        const auto list = nodes_.values();
        column_->setCurrentIndex(column_->findData(std::min(list[0], list[1])));
        other_->setCurrentIndex(other_->findData(std::max(list[0], list[1])));
    } else if (other_->count() > 1) {
        other_->setCurrentIndex(1);
    }
    showKind();
    connect(document_, &Document::changed, this, [this] { refresh(); });
    connect(document_, &Document::resultsChanged, this, [this] { refresh(); });
    refresh();
    // Abre na sapata selecionada no desenho ou na do apoio selecionado.
    int first = m.footings().empty() ? 0 : m.footings().begin()->first;
    for (int node : nodes_)
        if (const int id = m.footingUnder(node)) first = id;
    if (!document_->selectedFootings().isEmpty()) first = *document_->selectedFootings().begin();
    if (first) select(first);
}

model::FootingKind FootingDialog::kind() const { return static_cast<model::FootingKind>(kind_->currentData().toInt()); }

void FootingDialog::showKind() {
    using model::FootingKind;
    const auto now = kind();
    const bool cap = now == FootingKind::PileCap, strap = now == FootingKind::Boundary, joint = now == FootingKind::Combined;
    form_->setRowVisible(limitSide_, strap);
    form_->setRowVisible(column_, joint);
    form_->setRowVisible(other_, joint);
    const bool strip = now == FootingKind::Strip, raft = now == FootingKind::Raft, elastic = strip || raft;
    form_->setRowVisible(way_, strip);
    form_->setRowVisible(sloped_, now == FootingKind::Isolated);
    form_->setRowVisible(atLimit_, joint || elastic);
    atLimit_->setText(elastic ? tr("Não passar dessa borda") : tr("O primeiro pilar está na divisa"));
    form_->setRowVisible(gap_, strap || joint || elastic);
    const auto label = [&](QWidget* field, const QString& text) {
        if (auto* own = qobject_cast<QLabel*>(form_->labelForField(field))) own->setText(text);
    };
    label(gap_, elastic ? tr("Borda além dos pilares (cm)") : tr("Folga até a divisa (cm)"));
    gap_->setToolTip(elastic ? tr("Da face dos pilares de fora à borda da base. É a mínima: ela cresce se o solo ou a punção pedirem.")
                             : tr("Entre a face do pilar e a divisa."));
    form_->setRowVisible(added_, elastic);
    label(added_, raft ? tr("Carga no radier (kN/m²)") : tr("Parede no eixo (kN/m)"));
    added_->setToolTip(raft ? tr("Piso, revestimento e uso do térreo apoiados direto no radier. Vai toda para o solo.")
                            : tr("Carga permanente ao longo da viga, como uma parede do térreo."));
    for (QWidget* w : std::initializer_list<QWidget*>{piles_, pile_, pileLoad_, spacing_, margin_}) form_->setRowVisible(w, cap);
    form_->setRowVisible(soil_, !cap);
    form_->setRowVisible(friction_, !cap);
    form_->setRowVisible(subgrade_, now == FootingKind::Isolated || elastic);
    form_->setRowVisible(findChild<QPushButton*>("footingEstimate"), now == FootingKind::Isolated || elastic);
    syncSoil();
    for (QWidget* w : {a_, b_}) sizes_->setRowVisible(w, !cap);
    for (QWidget* w : {beamWidth_, beamHeight_}) sizes_->setRowVisible(w, strap || joint || strip);
    sizes_->setRowVisible(turned_, cap);
    create_->setText(joint                ? tr("Criar para os dois pilares")
                     : raft               ? (nodes_.isEmpty() ? tr("Criar sob todos os pilares") : tr("Criar sob os pilares selecionados"))
                     : strip              ? (nodes_.isEmpty() ? tr("Criar em todas as linhas de pilares") : tr("Criar sob os pilares selecionados"))
                     : !nodes_.isEmpty()  ? tr("Criar nos apoios selecionados")
                     : strap              ? tr("Criar nos pilares da divisa")
                                          : tr("Criar em todos os apoios livres"));
}

// Sapata isolada com o solo desligado: o kv fica guardado, mas não se edita aqui.
void FootingDialog::syncSoil() {
    const bool ignored = !document_->analysisOptions().soil && kind() == model::FootingKind::Isolated;
    subgrade_->setEnabled(!ignored);
    findChild<QPushButton*>("footingEstimate")->setEnabled(!ignored);
    form_->setRowVisible(soilOff_, ignored);
}

bool FootingDialog::readForm(model::Footing& f, bool sizes) {
    if (material_->currentIndex() < 0) {
        status_->setText(tr("Escolha o concreto."));
        return false;
    }
    f.material = material_->currentData().toInt();
    std::vector<std::tuple<QLineEdit*, double*, double>> fields{
        {soil_, &f.soil, 1e3}, {depth_, &f.depth, 1e-2}, {friction_, &f.friction, 1},
        {backfill_, &f.soilWeight, 1e3}, {cover_, &f.cover, 1e-2}, {gap_, &f.gap, 1e-2},
        {pile_, &f.pileDiameter, 1e-2}, {pileLoad_, &f.pileLoad, 1e3}, {spacing_, &f.pileSpacing, 1e-2}, {margin_, &f.pileMargin, 1e-2}};
    f.kind = kind();
    if (f.kind == model::FootingKind::Isolated || f.elastic()) fields.push_back({subgrade_, &f.subgrade, 1e3});
    if (f.elastic()) fields.push_back({added_, &f.added, 1e3});
    if (sizes) {
        fields.push_back({h_, &f.h, 1e-2});
        if (f.kind != model::FootingKind::PileCap) fields.insert(fields.end(), {{a_, &f.a, 1e-2}, {b_, &f.b, 1e-2}});
        if (f.kind == model::FootingKind::Boundary || f.kind == model::FootingKind::Combined || f.kind == model::FootingKind::Strip)
            fields.insert(fields.end(), {{beamWidth_, &f.beamWidth, 1e-2}, {beamHeight_, &f.beamHeight, 1e-2}});
        f.turned = turned_->isChecked();
    }
    f.piles = piles_->currentData().toInt();
    f.atLimit = atLimit_->isChecked();
    f.sloped = f.kind == model::FootingKind::Isolated && sloped_->isChecked();
    if (f.kind == model::FootingKind::Combined) f.node = column_->currentData().toInt(), f.partner = other_->currentData().toInt();
    for (const auto& [edit, target, factor] : fields) {
        const auto value = units::parseDecimal(edit->text().toStdString());
        if (!value) {
            status_->setText(tr("\"%1\" não é um número.").arg(edit->text()));
            return false;
        }
        *target = *value * factor;
    }
    f.phi = phi_->currentData().toDouble();
    status_->clear();
    return true;
}

void FootingDialog::loadForm(const model::Footing& f) {
    kind_->setCurrentIndex(kind_->findData(static_cast<int>(f.kind)));
    gap_->setText(centimetres(f.gap));
    added_->setText(plain(f.added / 1000));
    piles_->setCurrentIndex(std::max(0, piles_->findData(f.kind == model::FootingKind::PileCap ? f.piles : 0)));
    pile_->setText(centimetres(f.pileDiameter));
    pileLoad_->setText(plain(f.pileLoad / 1000));
    spacing_->setText(centimetres(f.pileSpacing));
    margin_->setText(centimetres(f.pileMargin));
    beamWidth_->setText(centimetres(f.beamWidth));
    beamHeight_->setText(centimetres(f.beamHeight));
    turned_->setChecked(f.turned);
    atLimit_->setChecked(f.atLimit);
    sloped_->setChecked(f.sloped);
    if (f.kind == model::FootingKind::Combined)
        column_->setCurrentIndex(column_->findData(f.node)), other_->setCurrentIndex(other_->findData(f.partner));
    if (const int i = material_->findData(f.material); i >= 0) material_->setCurrentIndex(i);
    soil_->setText(plain(f.soil / 1000));
    depth_->setText(centimetres(f.depth));
    friction_->setText(plain(f.friction));
    backfill_->setText(plain(f.soilWeight / 1000));
    cover_->setText(centimetres(f.cover));
    subgrade_->setText(plain(std::round(f.subgrade / 1000)));
    a_->setText(centimetres(f.a));
    b_->setText(centimetres(f.b));
    h_->setText(centimetres(f.h));
    for (int i = 0; i < phi_->count(); ++i)
        if (std::abs(phi_->itemData(i).toDouble() - f.phi) < 1e-9) phi_->setCurrentIndex(i);
}

QSet<int> FootingDialog::marked() const {
    QSet<int> out;
    for (const auto& index : table_->selectionModel()->selectedRows())
        out.insert(table_->item(index.row(), 0)->data(Qt::UserRole).toInt());
    return out;
}

void FootingDialog::select(int id) {
    for (int r = 0; r < table_->rowCount(); ++r)
        if (table_->item(r, 0)->data(Qt::UserRole).toInt() == id) {
            table_->selectRow(r);
            return;
        }
}

void FootingDialog::refresh() {
    const auto keep = marked();
    filling_ = true;
    // Um concreto pronto que entrou no projeto passa a ter o número dele.
    const QString concreteName = material_->currentText();
    material_->clear();
    addConcretes(material_, document_->model());
    if (const int i = material_->findText(concreteName); i >= 0) material_->setCurrentIndex(i);
    table_->setRowCount(0);
    const auto& m = document_->model();
    int failing = 0;
    for (const auto& [id, f] : m.footings()) {
        const auto& d = document_->footingDesigns().at(id);
        const int r = table_->rowCount();
        table_->insertRow(r);
        const bool solved = d.errors.empty(), cap = f.kind == model::FootingKind::PileCap;
        QString situation = tr("atende");
        if (!solved) situation = QString::fromStdString(d.errors.front());
        else if (!d.failures.empty()) situation = tr("não atende: ") + QString::fromStdString(d.failures.front());
        failing += !d.ok();
        const QStringList cells{
            QString::fromStdString(foundations::nameOf(f)),
            (f.elastic() ? foundationColumns(m, f) : d.column ? QString::fromStdString(m.elementName(d.column)) : QString("N%1").arg(f.node)) +
                (d.partner ? (f.kind == model::FootingKind::Combined ? " e " : " → ") + QString::fromStdString(m.elementName(d.partner)) : QString()),
            solved ? decimal(d.n / 1000, 1) : QString("—"),
            cap ? tr("%1 φ%2, h %3").arg(f.piles).arg(centimetres(f.pileDiameter), centimetres(f.h))
                : QString("%1 × %2 × %3").arg(centimetres(f.a), centimetres(f.b), centimetres(f.h)) +
                      (f.sloped && d.edge > 0 && d.edge < f.h - 1e-6 ? tr(" (borda %1)").arg(centimetres(d.edge)) : QString()),
            !solved ? QString("—")
            : cap   ? decimal(d.pilePeak / 1000, 0) + " / " + decimal(f.pileLoad / 1000, 0)
                    : decimal(d.peak / 1000, 0) + " / " + decimal(f.soil / 1000, 0),
            solved && cap && d.limitPile > 0
                ? decimal(100 * std::max(d.strutColumn / d.limitColumn, d.strutPile / d.limitPile), 0)
            : solved && d.tauLimit > 0 ? decimal(100 * d.tau / d.tauLimit, 0) : QString("—"),
            solved ? decimal(d.steelMass, 1) : QString("—"),
            d.settlements.empty() && !(solved && f.elastic()) ? QString("—") : decimal(d.settlement * 1000, 1),
            situation};
        for (int c = 0; c < cells.size(); ++c) {
            auto* item = new QTableWidgetItem(cells[c]);
            item->setData(Qt::UserRole, id);
            if (c == 8) {
                item->setToolTip(situation);
                item->setForeground(d.ok() ? QColor(40, 140, 70) : QColor(200, 30, 30));
            }
            table_->setItem(r, c, item);
        }
    }
    table_->setSelectionMode(QAbstractItemView::MultiSelection);
    for (int r = 0; r < table_->rowCount(); ++r)
        if (keep.contains(table_->item(r, 0)->data(Qt::UserRole).toInt())) table_->selectRow(r);
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    filling_ = false;
    if (!m.footings().count(current_)) {
        current_ = m.footings().empty() ? 0 : m.footings().begin()->first;
        if (current_) select(current_);
    }
    if (const auto found = m.footings().find(current_); found != m.footings().end() && keep.contains(current_))
        loadForm(found->second);
    if (m.footings().empty()) status_->setText(tr("Ainda não há fundações."));
    else if (failing) status_->setText(tr("<b style='color:#c81e1e'>%1 de %2 fundação(ões) não atendem.</b>")
                                           .arg(failing).arg(m.footings().size()));
    else status_->setText(tr("<b style='color:#288c46'>%1 fundação(ões), todas atendem.</b>").arg(m.footings().size()));
    showCurrent();
}

void FootingDialog::showCurrent() {
    const auto& m = document_->model();
    const auto found = m.footings().find(current_);
    if (found == m.footings().end()) {
        drawing_->clear();
        report_->clear();
        return;
    }
    const auto& design = document_->footingDesigns().at(current_);
    drawing_->show(m, found->second, design);
    drawings_->setTabVisible(1, design.beam.has_value());
    if (design.beam) girder_->setDesign(*design.beam);
    // A armadura da corrida e do radier, com os desenhos das pranchas.
    sheets_.clear();
    if (found->second.elastic() && design.ok()) {
        const auto pieces = concrete::footingPieces(m, design);
        if (design.raft) sheets_ = drawing::raftDrawings(m, design, pieces);
        else sheets_.push_back(drawing::stripDrawing(m, design, pieces));
    }
    const int kept = sheet_->currentIndex();
    sheet_->clear();
    for (const auto& s : sheets_) sheet_->addItem(design.raft ? QString::fromStdString(s.texts.back().text) : tr("Planta e corte transversal"));
    if (!sheets_.empty()) sheet_->setCurrentIndex(kept >= 0 && kept < sheet_->count() ? kept : 0);
    drawings_->setTabVisible(2, !sheets_.empty());
    report_->setHtml(footingReportHtml(m, found->second, design, document_->analysisOptions().soil));
}
}
