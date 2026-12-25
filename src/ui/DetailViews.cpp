#include "ui/DetailViews.h"

#include "core/concrete/Formulas.h"
#include "core/units/Number.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>
#include <map>

namespace viga::ui {
namespace {
using concrete::Face;
const QColor kBottomBar(20, 90, 170), kTopBar(170, 60, 30), kSkinBar(100, 100, 100), kStirrup(70, 70, 70), kHanging(120, 40, 150),
    kFlangeBar(40, 130, 90),
    kConcrete(228, 228, 222), kCursor(230, 120, 0);
constexpr double kMargin = 36, kLine = 19, kDiagram = 170;

QString decimal(double value, int places) { return QString::number(value, 'f', places).replace('.', ','); }
QString phi(double diameter) {
    const double mm = units::toMilli(diameter);
    return QString::fromUtf8("φ") + decimal(mm, std::abs(mm - std::round(mm)) < 1e-6 ? 0 : 1);
}
QString centimetres(double metres, int places = 0) { return decimal(metres * 100, places); }
QColor faceColor(Face face) {
    return face == Face::Bottom ? kBottomBar : face == Face::Top ? kTopBar
                                             : face == Face::Flange ? kFlangeBar : kSkinBar;
}
}

QColor utilizationColor(double ratio) {
    if (ratio > 1 + 1e-6) return {200, 30, 30};  // passou do limite
    if (ratio >= 0.8) return {225, 165, 0};      // uso ótimo
    if (ratio >= 0.6) return {135, 175, 30};
    return {40, 140, 70};                        // sobra material
}

QString barDescription(const concrete::Design& d, double x, Face face) {
    std::map<double, int> count;
    for (const auto* bar : d.barsAt(x))
        if (bar->face == face) ++count[bar->diameter];
    QStringList parts;
    for (auto it = count.rbegin(); it != count.rend(); ++it)
        parts << QString("%1 %2").arg(it->second).arg(phi(it->first));
    return parts.isEmpty() ? QString("—") : parts.join(" + ");
}

BeamElevation::BeamElevation(QWidget* parent) : QWidget(parent) {
    setObjectName("beamElevation");
    setMinimumSize(560, 420);
    setCursor(Qt::PointingHandCursor);
}

void BeamElevation::setDesign(const concrete::Design& design) {
    design_ = design;
    x_ = std::clamp(x_, 0.0, design_.length);
    // Com muitas posições ou viga comprida, o desenho cresce e a janela ganha rolagem: o
    // diagrama de momentos, embaixo, sempre tem altura para ser lido.
    const double rows = 3 + static_cast<double>(design_.positions.size());
    setMinimumSize(static_cast<int>(std::clamp(40 * design_.length + 2 * kMargin, 560.0, 3000.0)),
                   std::max(420, static_cast<int>(rows * kLine + 102 + kDiagram)));
    update();
}

void BeamElevation::setCursorX(double x) {
    x_ = std::clamp(x, 0.0, design_.length);
    update();
}

double BeamElevation::screenX(double x) const {
    const double from = design_.first(), to = std::max(design_.last(), from + 1e-9);  // as barras entram nos apoios das pontas
    return kMargin + (x - from) / (to - from) * (width() - 2 * kMargin);
}

QPointF BeamElevation::pointFor(double x) const { return {screenX(x), beamTop_ + 20}; }

void BeamElevation::mousePressEvent(QMouseEvent* event) {
    if (design_.length <= 0) return;
    const double x = design_.first() + (event->position().x() - kMargin) / (width() - 2 * kMargin) * (design_.last() - design_.first());
    setCursorX(std::round(x * 100) / 100);
    emit picked(x_);
}

void BeamElevation::mouseMoveEvent(QMouseEvent* event) {
    if (event->buttons() & Qt::LeftButton) mousePressEvent(event);
}

void BeamElevation::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), Qt::white);
    p.setRenderHint(QPainter::Antialiasing);
    if (design_.length <= 0 || design_.stations.empty()) {
        p.drawText(rect(), Qt::AlignCenter, tr("Sem detalhamento para mostrar."));
        return;
    }
    QFont small = font();
    small.setPointSizeF(std::max(7.0, small.pointSizeF() - 1));
    p.setFont(small);

    // Uma linha por posição de barra.
    std::vector<const concrete::Position*> top, bottom;
    for (const auto& position : design_.positions)
        (position.face == Face::Bottom ? bottom : top).push_back(&position);
    double y = 6;
    const auto title = [&](const QString& text) {
        p.setPen(Qt::black);
        p.drawText(QPointF(6, y + 11), text);
        y += kLine;
    };
    const auto barLines = [&](const std::vector<const concrete::Position*>& positions) {
        for (const auto* position : positions) {
            const QColor color = faceColor(position->face);
            // Posições iguais em trechos diferentes aparecem cada uma no seu lugar.
            const double a = screenX(position->x0), b = screenX(position->x1), at = y + 15;
            p.setPen(QPen(color, 2.6));
            p.drawLine(QPointF(a, at), QPointF(b, at));
            const bool up = position->face == Face::Bottom;  // o gancho vira para dentro da viga
            for (const auto& bar : design_.bars) {
                if (bar.position != position->number) continue;
                if (bar.hook0) p.drawLine(QPointF(a, at), QPointF(a, at + (up ? -6 : 6)));
                if (bar.hook1) p.drawLine(QPointF(b, at), QPointF(b, at + (up ? -6 : 6)));
                break;
            }
            QString text = QString("N%1: %2 %3  c=%4 cm")
                               .arg(position->number)
                               .arg(position->quantity)
                               .arg(phi(position->diameter), centimetres(position->length));
            if (position->hanger) text += tr("  (porta-estribos)");
            const double w = p.fontMetrics().horizontalAdvance(text);
            p.drawText(QPointF(std::clamp((a + b - w) / 2, 2.0, std::max(2.0, width() - w - 2.0)), at - 5), text);
            y += kLine;
        }
    };
    const bool sides = std::any_of(design_.bars.begin(), design_.bars.end(),
                                   [](const concrete::Bar& b) { return b.face == Face::Skin; });
    title(tr("Armadura de cima") + (sides ? tr(", das laterais") : QString()) +
          (design_.flangeWidth > 0 ? tr(" e da mesa") : QString()));
    barLines(top);
    y += 4;

    // A viga, os estribos e os apoios.
    beamTop_ = y;
    const double depth = 46;
    const QRectF body(screenX(0), y, screenX(design_.length) - screenX(0), depth);
    p.fillRect(body, kConcrete);
    p.setPen(QPen(Qt::black, 1.2));
    p.drawRect(body);
    for (const auto& zone : design_.zones) {
        const double scale = screenX(1) - screenX(0);
        // Com a viga pequena na tela, os estribos ficam espaçados demais para ler.
        const double step = std::max(zone.spacing, 4 / scale);
        p.setPen(QPen(kStirrup, 0.8));
        for (double s = zone.x0 + step / 2; s < zone.x1; s += step)
            p.drawLine(QPointF(screenX(s), y + 3), QPointF(screenX(s), y + depth - 3));
        p.setPen(QPen(kStirrup, 1, Qt::DashLine));
        p.drawLine(QPointF(screenX(zone.x1), y), QPointF(screenX(zone.x1), y + depth + 14));
        const QString text = QString("%1 c/%2").arg(phi(design_.phiStirrup),
                                                    centimetres(zone.spacing, zone.spacing * 100 != std::floor(zone.spacing * 100) ? 1 : 0));
        const double w = p.fontMetrics().horizontalAdvance(text);
        if (screenX(zone.x1) - screenX(zone.x0) >= w) {
            const QRectF box((screenX(zone.x0) + screenX(zone.x1) - w) / 2 - 2, y + depth / 2 - 8, w + 4, 16);
            p.fillRect(box, QColor(255, 255, 255, 235));
            p.setPen(Qt::black);
            p.drawText(box, Qt::AlignCenter, text);
        }
    }
    // Suspensão: estribos a mais no cruzamento com a viga que se apoia nesta.
    for (const auto& hanging : design_.hangings) {
        p.setPen(QPen(kHanging, 1.4));
        for (int i = 0; i < hanging.count; ++i) {
            const double s = hanging.x0 + (hanging.x1 - hanging.x0) * (i + 0.5) / hanging.count;
            p.drawLine(QPointF(screenX(s), y + 3), QPointF(screenX(s), y + depth - 3));
        }
        const QString text = tr("+%1 %2").arg(hanging.count * std::max(1, design_.legs / 2)).arg(phi(design_.phiStirrup));
        const double w = p.fontMetrics().horizontalAdvance(text);
        p.setPen(kHanging);
        p.drawText(QPointF(std::clamp(screenX(hanging.x) - w / 2, 2.0, width() - w - 2.0), y + depth + 12), text);
    }
    p.setPen(QPen(Qt::black, 1.5));
    p.setBrush(Qt::white);
    for (std::size_t k = 0; k < design_.supports.size(); ++k) {
        const double support = design_.supports[k];
        if (k < design_.holders.size() && design_.holders[k].kind != concrete::SupportKind::Point) {
            // Pilar ou viga de apoio, com a largura real.
            const auto& holder = design_.holders[k];
            const double a = screenX(support - holder.before), b = screenX(support + holder.after);
            const bool column = holder.kind == concrete::SupportKind::Column;
            p.fillRect(QRectF(a, y, b - a, column ? depth + 11 : depth), QColor(200, 200, 192, 120));
            p.setPen(QPen(Qt::black, 1, column ? Qt::SolidLine : Qt::DashLine));
            for (double x : {a, b}) p.drawLine(QPointF(x, column ? y + depth : y), QPointF(x, y + depth + (column ? 11 : 0)));
            p.setPen(QPen(Qt::black, 1.5));
            continue;
        }
        const QPointF at(screenX(support), y + depth);
        p.drawPolygon(QPolygonF{at, at + QPointF(-7, 11), at + QPointF(7, 11)});
    }
    p.setBrush(Qt::NoBrush);
    y += depth + 14;
    p.setPen(Qt::black);
    for (double mark : {0.0, design_.length}) {
        const QString text = decimal(mark, 2) + " m";
        const double w = p.fontMetrics().horizontalAdvance(text);
        p.drawText(QPointF(std::clamp(screenX(mark) - w / 2, 2.0, width() - w - 2.0), y + 11), text);
    }
    y += 16;

    title(tr("Armadura de baixo"));
    barLines(bottom);
    y += 8;

    // Cobertura do diagrama: o momento atuante de cálculo e o resistente.
    title(tr("Momento de cálculo (colorido) e resistente (tracejado), kN·m"));
    double largest = 1;
    for (const auto& s : design_.stations)
        largest = std::max({largest, s.mdMax, -s.mdMin, s.mrdPositive, s.mrdNegative});
    const double room = std::max(90.0, height() - y - 8);
    const double zero = y + room / 2, scale = (room / 2 - 2) / largest;
    for (std::size_t i = 1; i < design_.stations.size(); ++i) {
        const auto& a = design_.stations[i - 1];
        const auto& b = design_.stations[i];
        QColor color = utilizationColor(a.momentUnresisted() || b.momentUnresisted()
                                            ? 2.0
                                            : std::max(a.momentRatio(), b.momentRatio()));
        color.setAlpha(150);
        p.setPen(Qt::NoPen);
        p.setBrush(color);  // positivo para baixo, do lado tracionado
        // Entre o menor e o maior momento, sempre ligado ao eixo.
        const auto low = [&](const concrete::Station& s) { return zero + std::min(s.mdMin, 0.0) * scale; };
        const auto high = [&](const concrete::Station& s) { return zero + std::max(s.mdMax, 0.0) * scale; };
        p.drawPolygon(QPolygonF{QPointF(screenX(a.x), low(a)), QPointF(screenX(a.x), high(a)),
                                QPointF(screenX(b.x), high(b)), QPointF(screenX(b.x), low(b))});
    }
    p.setBrush(Qt::NoBrush);
    for (const double sign : {1.0, -1.0}) {
        QPainterPath path;
        for (std::size_t i = 0; i < design_.stations.size(); ++i) {
            const auto& s = design_.stations[i];
            const QPointF at(screenX(s.x), zero + sign * (sign > 0 ? s.mrdPositive : s.mrdNegative) * scale);
            if (i) path.lineTo(at);
            else path.moveTo(at);
        }
        p.setPen(QPen(Qt::black, 1.2, Qt::DashLine));
        p.drawPath(path);
    }
    p.setPen(QPen(Qt::black, 1));
    p.drawLine(QPointF(screenX(0), zero), QPointF(screenX(design_.length), zero));

    // O ponto escolhido.
    p.setPen(QPen(kCursor, 1.8));
    p.drawLine(QPointF(screenX(x_), 4), QPointF(screenX(x_), height() - 4));
}

SectionDrawing::SectionDrawing(QWidget* parent) : QWidget(parent) {
    setObjectName("sectionDrawing");
    setMinimumSize(250, 420);
}

void SectionDrawing::setDesign(const concrete::Design& design, double x) {
    design_ = design;
    x_ = x;
    fitText();
    update();
}

void SectionDrawing::resizeEvent(QResizeEvent*) { fitText(); }

// Altura para o desenho e todas as linhas, na largura de agora.
void SectionDrawing::fitText() {
    double height = 8 + 30 + 150;
    for (const auto& line : lines())
        height += fontMetrics().boundingRect(QRect(0, 0, std::max(250, width()) - 8, 1000), Qt::TextWordWrap, line).height() + 2;
    setMinimumHeight(std::max(420, static_cast<int>(height)));
}

int SectionDrawing::barsShown() const { return static_cast<int>(design_.barsAt(x_).size()); }

QStringList SectionDrawing::lines() const {
    if (design_.stations.empty()) return {};
    const auto& s = design_.at(x_);
    QStringList out;
    out << tr("Seção em x = %1 m (%2 × %3 cm)")
               .arg(decimal(x_, 2), centimetres(design_.width), centimetres(design_.height));
    out << tr("Baixo: %1  (%2 cm²)")
               .arg(barDescription(design_, x_, Face::Bottom), decimal(s.steelBottom * 1e4, 2));
    out << tr("Cima: %1  (%2 cm²)").arg(barDescription(design_, x_, Face::Top), decimal(s.steelTop * 1e4, 2));
    int hangers = 0;
    double hangerDiameter = 0;
    for (const auto* bar : design_.barsAt(x_))
        if (bar->hanger) {
            ++hangers;
            hangerDiameter = bar->diameter;
        }
    if (hangers) out << tr("Porta-estribos: %1 %2 (já contados em cima)").arg(hangers).arg(phi(hangerDiameter));
    if (barDescription(design_, x_, Face::Skin) != QString("—"))
        out << (design_.torsionSteel > 0 ? tr("Laterais: %1") : tr("Pele: %1"))
                   .arg(barDescription(design_, x_, Face::Skin));
    if (design_.flange.count)
        out << tr("Mesa: %1 nas pontas; transversal %2 c/ %3 cm")
                   .arg(barDescription(design_, x_, Face::Flange), phi(design_.flange.diameter),
                        centimetres(design_.flange.spacing, 1));
    if (s.spacing > 0)
        out << tr("Estribos: %1 c/ %2 cm, %3 ramos")
                   .arg(phi(design_.phiStirrup), centimetres(s.spacing, 1))
                   .arg(design_.legs);
    const double resisting = s.md >= 0 ? s.mrdPositive : s.mrdNegative;
    out << tr("M atuante %1 kN·m (traciona %2)")
               .arg(decimal(units::toKilo(std::abs(s.md)), 1), s.md >= 0 ? tr("embaixo") : tr("em cima"));
    if (s.momentUnresisted()) out << tr("M: SEM ARMADURA DEFINIDA (não atende)");
    else
        out << tr("M permitido %1 kN·m (%2% usado)")
                   .arg(decimal(units::toKilo(resisting), 1), decimal(100 * s.momentRatio(), 0));
    const auto from = [&](int index) {
        // Só o nome: "ELU 5 (1,4 G + ...)" -> "ELU 5".
        const auto i = static_cast<std::size_t>(index);
        return i < design_.cases.size() ? QString::fromStdString(design_.cases[i]).section(" (", 0, 0) : QString();
    };
    if (const QString name = from(s.momentCase); !name.isEmpty())
        out.last() += tr(", manda %1").arg(QString::fromStdString(design_.cases[static_cast<std::size_t>(s.momentCase)]));
    out << tr("V atuante %1 kN").arg(decimal(units::toKilo(std::abs(s.vd)), 1));
    if (s.shearUnresisted()) out << tr("V: SEM ESTRIBO DEFINIDO (não atende)");
    else
        out << tr("V permitido %1 kN (%2% usado)")
                   .arg(decimal(units::toKilo(s.vrd), 1), decimal(100 * s.shearRatio(), 0));
    if (const QString name = from(s.shearCase); !name.isEmpty()) out.last() += tr(", manda %1").arg(name);
    if (s.trd > 0 || s.torsionUnresisted()) {
        out << tr("T atuante %1 kN·m").arg(decimal(units::toKilo(std::abs(s.td)), 1));
        if (s.torsionUnresisted()) out << tr("T: SEM ARMADURA DEFINIDA (não atende)");
        else
            out << tr("T permitido %1 kN·m (%2% usado)")
                       .arg(decimal(units::toKilo(s.trd), 1), decimal(100 * s.torsionRatio(), 0));
    }
    return out;
}

void SectionDrawing::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), Qt::white);
    p.setRenderHint(QPainter::Antialiasing);
    if (design_.stations.empty() || design_.width <= 0) return;
    // Altura do texto, quebrando as linhas que não couberem na largura.
    const QStringList text = lines();
    const auto wrapped = [&](const QString& line) {
        return p.fontMetrics().boundingRect(QRect(0, 0, width() - 8, 1000), Qt::TextWordWrap, line).height() + 2;
    };
    double textHeight = 8;
    for (const auto& line : text) textHeight += wrapped(line);
    const double box = design_.boxWidth();
    const double scale = std::max(1.0, std::min((width() - 60) / box, (height() - textHeight - 30) / design_.height));
    const double w = box * scale, h = design_.height * scale;
    const QRectF body((width() - w) / 2 + 10, 8, w, h);
    // A alma ocupa o meio; nas seções T a mesa fica em cima ou embaixo.
    const double webLeft = (box - design_.width) / 2;
    const QRectF web(body.left() + webLeft * scale, body.top(), design_.width * scale, h);
    QPainterPath outline;
    outline.addRect(web);
    if (design_.flangeWidth > 0) {
        const double hf = design_.flangeThickness * scale;
        QPainterPath flange;
        flange.addRect(QRectF(body.left(), design_.flangeTop ? body.top() : body.bottom() - hf, w, hf));
        outline = outline.united(flange);
    }
    p.setPen(QPen(Qt::black, 1.4));
    p.setBrush(kConcrete);
    p.drawPath(outline);
    p.setBrush(Qt::NoBrush);

    // Estribo (e um segundo, interno, quando são quatro ramos).
    const auto& s = design_.at(x_);
    const double inner = design_.phiStirrup;
    double edge = design_.width;
    for (const auto& bar : design_.bars)
        if (bar.face != Face::Flange && bar.across >= webLeft && bar.across <= webLeft + design_.width)
            edge = std::min(edge, bar.across - webLeft - bar.diameter / 2);
    const double offset = std::max(edge - inner / 2, 0.0) * scale;
    if (s.spacing > 0) {
        p.setPen(QPen(kStirrup, std::max(1.5, inner * scale)));
        const QRectF stirrup = web.adjusted(offset, offset, -offset, -offset);
        p.drawRoundedRect(stirrup, 2 * inner * scale, 2 * inner * scale);
        if (design_.legs >= 4) p.drawRect(stirrup.adjusted(stirrup.width() / 3, 0, -stirrup.width() / 3, 0));
    }
    // Barra transversal da mesa, com os ganchos.
    if (design_.flange.count) {
        const double side = offset, hf = design_.flangeThickness * scale;
        const double at = design_.flangeTop ? body.top() + side : body.bottom() - side;
        const double turn = std::max(hf - 2 * side, 4.0) * (design_.flangeTop ? 1 : -1);
        p.setPen(QPen(kFlangeBar, std::max(1.5, design_.flange.diameter * scale)));
        p.drawPolyline(QPolygonF{QPointF(body.left() + side, at + turn), QPointF(body.left() + side, at),
                                 QPointF(body.right() - side, at), QPointF(body.right() - side, at + turn)});
    }
    for (const auto* bar : design_.barsAt(x_)) {
        const QPointF at(body.left() + bar->across * scale, body.bottom() - bar->height * scale);
        const double radius = std::max(2.5, bar->diameter * scale / 2);
        const bool anchored = x_ >= bar->effective0 - 1e-9 && x_ <= bar->effective1 + 1e-9;
        p.setPen(QPen(faceColor(bar->face), 1.2));
        // Vazada: barra em trecho de ancoragem, que ainda não conta na resistência.
        p.setBrush(anchored ? QBrush(faceColor(bar->face)) : QBrush(Qt::white));
        p.drawEllipse(at, radius, radius);
    }
    p.setBrush(Qt::NoBrush);
    p.setPen(Qt::black);
    p.drawText(QRectF(body.left(), body.bottom() + 2, body.width(), 16), Qt::AlignCenter,
               design_.flangeWidth > 0 ? tr("bw %1 cm · bf %2 cm · hf %3 cm")
                                             .arg(centimetres(design_.width), centimetres(design_.flangeWidth),
                                                  centimetres(design_.flangeThickness))
                                       : centimetres(design_.width) + " cm");
    p.save();
    p.translate(body.left() - 6, body.center().y());
    p.rotate(-90);
    p.drawText(QRectF(-h / 2, -16, h, 16), Qt::AlignCenter, centimetres(design_.height) + " cm");
    p.restore();
    double y = body.bottom() + 24;
    for (const auto& line : text) {
        p.drawText(QRectF(4, y, width() - 8, wrapped(line)), Qt::AlignLeft | Qt::TextWordWrap, line);
        y += wrapped(line);
    }
}
}
