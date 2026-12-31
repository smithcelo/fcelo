#include "ui/WindSketch.h"

#include "core/units/Number.h"

#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

namespace viga::ui {
namespace {
const QColor kSuction(0xb0, 0x20, 0x20), kPush(0x1f, 0x5f, 0xb0), kLine(0x20, 0x20, 0x20), kSoft(0x80, 0x80, 0x80);
constexpr const char* kNames[] = {"+X", "−X", "+Y", "−Y"};

QString fixed(double v, int places) { return QString::number(v, 'f', places).replace('.', ',').replace('-', QChar(0x2212)); }
QString signed2(double v) { return (v > 0 ? "+" : "") + fixed(std::abs(v) < 0.005 ? 0 : v, 2); }

void arrow(QPainter& p, QPointF from, QPointF to) {
    const QPointF d = to - from;
    const double n = std::hypot(d.x(), d.y());
    if (n < 2) return;
    const QPointF u = d / n, side(-u.y(), u.x());
    p.drawLine(from, to);
    QPainterPath head(to);
    head.lineTo(to - u * 7 + side * 3.5), head.lineTo(to - u * 7 - side * 3.5), head.closeSubpath();
    p.fillPath(head, p.pen().color());
}
void write(QPainter& p, QPointF at, const QString& text, const QColor& color = kLine) {
    const QRectF box = QRectF(p.fontMetrics().boundingRect(text)).adjusted(-2, -1, 2, 1);
    const QRectF place(at.x() - box.width() / 2, at.y() - box.height() / 2, box.width(), box.height());
    p.fillRect(place, QColor(255, 255, 255, 225));
    p.setPen(color);
    p.drawText(place, Qt::AlignCenter, text);
}
// Setas perpendiculares a uma face: para fora se for sucção, para dentro se for pressão.
void press(QPainter& p, QPointF a, QPointF b, QPointF outward, double ce, double unit) {
    p.setPen(QPen(ce < 0 ? kSuction : kPush, 1.4));
    const double size = 12 + unit * std::min(std::abs(ce), 1.5);
    const int count = std::max(2, static_cast<int>(std::hypot(b.x() - a.x(), b.y() - a.y()) / 34));
    for (int i = 0; i < count; ++i) {
        const QPointF on = a + (b - a) * ((i + 0.5) / count) + outward * 3, off = on + outward * size;
        ce < 0 ? arrow(p, on, off) : arrow(p, off, on);
    }
    // De lado, o número precisa de mais espaço que para cima.
    write(p, (a + b) / 2 + outward * (size + 14 + 12 * std::abs(outward.x())), signed2(ce), ce < 0 ? kSuction : kPush);
}

// O galpão em corte, com o vento da esquerda para a direita.
void section(QPainter& p, const QRectF& box, const actions::ShedShape& g, const actions::ShedCase& c) {
    const double wide = g.span(), high = g.ridge - g.ground, scale = std::min((box.width() - 190) / wide, (box.height() - 95) / high);
    const double left = box.center().x() - wide * scale / 2, floor = box.bottom() - 18;
    const auto at = [&](double x, double z) { return QPointF(left + x * scale, floor - z * scale); };
    // Numa água só, o telhado sobe ou desce com o vento, e a quebra do meio é onde muda o coeficiente.
    const bool climbs = g.single && (c.direction % 2 == 0) == g.rising;
    const double tall = g.height(), low = g.single ? g.eaves - g.ground : tall, first = climbs ? low : tall, second = g.single && !climbs ? low : tall;
    const QPointF a = at(0, 0), b = at(0, first), r = g.single ? at(wide / 2, (first + second) / 2) : at(wide / 2, high), d = at(wide, second), e = at(wide, 0);
    p.setPen(QPen(kSoft, 1));
    p.drawLine(QPointF(box.left() + 20, floor), QPointF(box.right() - 20, floor));
    p.setPen(QPen(kLine, 2.2));
    p.drawPolyline(QPolygonF{a, b, r, d, e});
    const double sine = std::sin(std::atan(g.slope())), cosine = std::cos(std::atan(g.slope()));
    const double unit = 22;
    press(p, a, b, {-1, 0}, c.walls.front, unit);
    const double lean = g.single ? (climbs ? -sine : sine) : 0;
    press(p, b, r, {g.single ? lean : -sine, -cosine}, c.roof.windward, unit);
    press(p, r, d, {g.single ? lean : sine, -cosine}, c.roof.leeward, unit);
    press(p, d, e, {1, 0}, c.walls.back, unit);
    write(p, at(wide / 2, g.height() * 0.45), QString("cpi = %1").arg([&] {
        QStringList list;
        for (double ci : c.internal) list << signed2(ci);
        list.removeDuplicates();
        return list.join(" ou ");
    }()));
}

// O galpão em planta. O vento entra pela esquerda; across: o vento é perpendicular à cumeeira.
void plan(QPainter& p, const QRectF& box, const actions::ShedShape& g, double length, const actions::ShedCase& c) {
    const double deep = c.alongRidge ? length : g.span(), wide = c.alongRidge ? g.span() : length;
    const double scale = std::min((box.width() - 170) / deep, (box.height() - 100) / wide);
    const QRectF r(box.center().x() - deep * scale / 2, box.center().y() - wide * scale / 2, deep * scale, wide * scale);
    p.setPen(QPen(kLine, 2));
    p.drawRect(r);
    p.setPen(QPen(kSoft, 1, Qt::DashLine));
    if (c.alongRidge) p.drawLine(QPointF(r.left(), r.center().y()), QPointF(r.right(), r.center().y()));
    else p.drawLine(QPointF(r.center().x(), r.top()), QPointF(r.center().x(), r.bottom()));
    // Telhado.
    if (c.alongRidge) {
        const double cuts[4] = {0, c.roof.length1, c.roof.length1 + c.roof.length2, length}, values[3] = {c.roof.part1, c.roof.part2, c.roof.part3};
        for (int i = 0; i < 3; ++i) {
            if (cuts[i + 1] - cuts[i] < 0.01) continue;
            const double x0 = r.left() + cuts[i] * scale, x1 = r.left() + cuts[i + 1] * scale;
            if (i) p.setPen(QPen(kSoft, 1)), p.drawLine(QPointF(x0, r.top()), QPointF(x0, r.bottom()));
            write(p, {(x0 + x1) / 2, r.center().y()}, signed2(values[i]), kSuction);
        }
    } else {
        write(p, {r.left() + r.width() / 4, r.center().y()}, signed2(c.roof.windward), c.roof.windward < 0 ? kSuction : kPush);
        write(p, {r.right() - r.width() / 4, r.center().y()}, signed2(c.roof.leeward), kSuction);
    }
    // Paredes.
    press(p, r.topLeft(), r.bottomLeft(), {-1, 0}, c.walls.front, 18);
    press(p, r.topRight(), r.bottomRight(), {1, 0}, c.walls.back, 18);
    const double cuts[4] = {0, c.walls.length1, c.walls.length1 + c.walls.length2, deep}, values[3] = {c.walls.side1, c.walls.side2, c.walls.side3};
    for (int i = 0; i < 3; ++i) {
        if (cuts[i + 1] - cuts[i] < 0.01) continue;
        const double x0 = r.left() + cuts[i] * scale, x1 = r.left() + cuts[i + 1] * scale;
        for (int side : {-1, 1}) {
            const double y = side < 0 ? r.top() : r.bottom();
            press(p, {x0, y}, {x1, y}, {0, double(side)}, values[i], 14);
            if (i) p.setPen(QPen(kSoft, 1)), p.drawLine(QPointF(x0, y - 5), QPointF(x0, y + 5));
        }
    }
}
}

QImage shedWindImage(const actions::ShedWind& wind, int width) {
    // Um caso de cada tipo: perpendicular e paralelo à cumeeira.
    const actions::ShedCase *cross = nullptr, *along = nullptr;
    for (const auto& c : wind.cases) {
        auto& slot = c.alongRidge ? along : cross;
        if (!slot) slot = &c;
    }
    const int rows = (cross != nullptr) + (along != nullptr);
    if (!rows) return {};
    constexpr double kWide = 900, kRow = 330;
    QImage image(width * 2, static_cast<int>(width * 2 * kRow * rows / kWide), QImage::Format_RGB32);
    image.fill(Qt::white);
    QPainter p(&image);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    p.scale(width * 2 / kWide, width * 2 / kWide);
    QFont font = p.font();
    font.setPixelSize(13), p.setFont(font);
    double y = 0;
    const auto& g = wind.shape;
    for (const auto* c : {cross, along}) {
        if (!c) continue;
        p.setPen(kLine);
        font.setBold(true), p.setFont(font);
        p.drawText(QPointF(12, y + 18), (g.single ? (c->alongRidge ? QString("Vento paralelo às terças (%1)") : QString("Vento atravessado às terças (%1)")) : c->alongRidge ? QString("Vento paralelo à cumeeira (%1)") : QString("Vento perpendicular à cumeeira (%1)")).arg(kNames[c->direction]));
        font.setBold(false), p.setFont(font);
        // O pórtico isolado não tem planta desenhada: o comprimento dele é só um número.
        const bool half = !c->alongRidge && !g.plane;
        if (!c->alongRidge) section(p, QRectF(0, y + 24, half ? kWide / 2 : kWide, kRow - 30), g, *c);
        if (!g.plane) plan(p, QRectF(half ? kWide / 2 : 0, y + 24, half ? kWide / 2 : kWide, kRow - 30), g, g.length(), *c);
        else if (c->alongRidge) {
            write(p, {kWide / 2, y + kRow / 2}, QString("telhado %1, paredes laterais %2").arg(signed2(std::min(c->roof.part1, c->roof.part2)), signed2(c->walls.side1)), kSuction);
        }
        y += kRow;
    }
    return image;
}

QString shedWindHtml(const actions::ShedWind& wind, const actions::WindSettings& s) {
    using Openings = actions::ShedSettings::Openings;
    if (!wind.errors.empty()) return {};
    const auto& g = wind.shape;
    constexpr const char* faces[] = {"−X", "+X", "−Y", "+Y"};
    QString inside;
    switch (s.shed.openings) {
    case Openings::AllFaces: inside = "quatro faces igualmente permeáveis"; break;
    case Openings::TwoFacesX: inside = "aberturas só nas faces −X e +X"; break;
    case Openings::TwoFacesY: inside = "aberturas só nas faces −Y e +Y"; break;
    case Openings::Dominant: inside = QString("abertura dominante na face %1, com %2 vezes a área das outras; também com ela fechada").arg(faces[s.shed.face], fixed(s.shed.ratio, 2)); break;
    case Openings::Sealed: inside = "edificação estanque, com janelas fixas"; break;
    case Openings::Given: inside = "pressão interna digitada"; break;
    }
    QString html = QString("<p>Galpão de %1 m de vão%2, %3 m até o beiral%9 e %4 m até " + QString(g.single ? "o ponto mais alto" : "a cumeeira") + ", telhado " + (g.single ? "de uma água " : "") + "com %5°. Aberturas: %6. "
                           "Quem recebe o vento: no telhado, %7; nas paredes, %8.</p>")
                       .arg(fixed(g.span(), 2), g.plane ? QString() : QString(" por %1 m").arg(fixed(g.length(), 2)), fixed(g.height(), 2), fixed(g.ridge - g.ground, 2), fixed(g.degrees(), 1), inside,
                            QString::fromStdString(wind.roofBars), QString::fromStdString(wind.wallBars), g.single ? QString(" mais alto") : QString());
    const auto row = [&](const QStringList& cells, const char* tag = "td") {
        QString out = "<tr>";
        for (const auto& c : cells) out += QString("<%1 align='left'>").arg(tag) + c + QString("</%1>").arg(tag);
        return out + "</tr>";
    };
    html += "<table cellspacing='0' cellpadding='3'>" + row({"Vento", "Classe", "q parede (kN/m²)", "q telhado (kN/m²)", "Paredes: frente, trás, lados", "Telhado", "cpi"}, "th");
    for (const auto& c : wind.cases) {
        QStringList ci, sides{signed2(c.walls.side1), signed2(c.walls.side2)};
        for (double v : c.internal) ci << signed2(v);
        ci.removeDuplicates();
        if (std::abs(c.walls.side3 - c.walls.side2) > 1e-9) sides << signed2(c.walls.side3);
        QStringList roof = c.alongRidge ? QStringList{signed2(c.roof.part1), signed2(c.roof.part2), signed2(c.roof.part3)} : QStringList{signed2(c.roof.windward), signed2(c.roof.leeward)};
        if (g.single && !c.alongRidge) roof = QStringList{roof.join(" / ") + " (a 45°: " + signed2(c.roof.skewWindward) + " / " + signed2(c.roof.skewLeeward) + ")"};
        html += row({kNames[c.direction], QString(QChar(c.buildingClass)), fixed(c.wallPressure / 1000, 3), fixed(c.roofPressure / 1000, 3),
                     signed2(c.walls.front) + "; " + signed2(c.walls.back) + "; " + sides.join(" / "), roof.join(" / "), ci.join(" ou ")});
    }
    html += "</table><p>Força total no galpão (kN). Para cima, positivo:</p><table cellspacing='0' cellpadding='3'>" + row({"Vento", "cpi", "Em X", "Em Y", "Para cima"}, "th");
    for (const auto& c : wind.cases)
        for (std::size_t v = 0; v < c.total.size(); ++v)
            html += row({QString(kNames[c.direction]) + (v ? "₂" : ""), signed2(c.internal[v]), fixed(c.total[v][0] / 1000, 1), fixed(c.total[v][1] / 1000, 1), "<b>" + fixed(c.total[v][2] / 1000, 1) + "</b>"});
    html += "</table>";
    if (s.shed.peaks && !g.plane && !wind.cases.empty()) {
        const auto& c = wind.cases.front();
        html += QString("<p>Bordas do telhado, faixa de %1 m: cpe médio %2, com q = %3 kN/m² (classe A).</p>").arg(fixed(c.roof.strip, 2), signed2(c.roof.peak), fixed(c.localPressure / 1000, 3));
    }
    for (const auto& note : wind.notes) html += "<p><i>" + QString::fromStdString(note).toHtmlEscaped() + "</i></p>";
    return html;
}
}
