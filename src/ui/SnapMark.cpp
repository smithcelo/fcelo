#include "ui/SnapMark.h"

#include <QCoreApplication>
#include <QPixmap>
#include <cmath>

namespace viga::ui {
namespace {
using view::Snap;
const QColor kMark(0, 150, 90);
QString tr(const char* text) { return QCoreApplication::translate("Snap", text); }
}

QString snapName(Snap kind) {
    switch (kind) {
    case Snap::Node: return tr("Nó");
    case Snap::Middle: return tr("Meio da barra");
    case Snap::Crossing: return tr("Interseção");
    case Snap::Centre: return tr("Centro");
    case Snap::Perpendicular: return tr("Perpendicular");
    case Snap::Aligned: return tr("Alinhado com um nó");
    case Snap::OnBar: return tr("Sobre a barra");
    case Snap::PlanEnd: return tr("Ponta de linha da planta");
    case Snap::None: break;
    }
    return {};
}

QString snapHelp(Snap kind) {
    switch (kind) {
    case Snap::Node: return tr("Nós da estrutura, em qualquer altura.");
    case Snap::Middle: return tr("O meio de cada barra, de um nó ao outro.");
    case Snap::Crossing: return tr("Onde duas barras se cruzam sem nó (clicar ali cria o nó e une as duas) e onde duas linhas da planta em DXF se cruzam.");
    case Snap::Centre: return tr("O centro do pilar na planta de um piso, e o centro dos círculos e dos pilares retangulares da planta em DXF.");
    case Snap::Perpendicular: return tr("Ao desenhar uma barra: o ponto da outra em que as duas ficam a 90°.");
    case Snap::Aligned: return tr("A mesma coordenada de um nó, com uma linha tracejada até ele.");
    case Snap::OnBar: return tr("Qualquer ponto de uma barra.");
    case Snap::PlanEnd: return tr("Pontas das linhas da planta em DXF.");
    case Snap::None: break;
    }
    return {};
}

void drawSnapMark(QPainter& p, QPointF c, Snap kind) {
    p.save();
    p.setBrush(Qt::NoBrush);
    QPen pen(kMark, 2.5);
    pen.setJoinStyle(Qt::MiterJoin);
    p.setPen(pen);
    switch (kind) {
    case Snap::Node: p.drawRect(QRectF(c - QPointF(8, 8), QSizeF(16, 16))); break;
    case Snap::Middle: p.drawPolygon(QPolygonF{c + QPointF(0, -10), c + QPointF(9, 7), c + QPointF(-9, 7)}); break;
    case Snap::Crossing:
        p.drawLine(c + QPointF(-8, -8), c + QPointF(8, 8));
        p.drawLine(c + QPointF(-8, 8), c + QPointF(8, -8));
        break;
    case Snap::Centre: p.drawEllipse(c, 9, 9); break;
    case Snap::Perpendicular:
        p.drawPolyline(QPolygonF{c + QPointF(-9, -9), c + QPointF(-9, 9), c + QPointF(9, 9)});
        p.drawPolyline(QPolygonF{c + QPointF(-9, 1), c + QPointF(-1, 1), c + QPointF(-1, 9)});
        break;
    case Snap::OnBar: p.drawPolygon(QPolygonF{c + QPointF(-8, -9), c + QPointF(8, -9), c + QPointF(-8, 9), c + QPointF(8, 9)}); break;
    case Snap::PlanEnd: p.drawPolygon(QPolygonF{c + QPointF(0, -10), c + QPointF(10, 0), c + QPointF(0, 10), c + QPointF(-10, 0)}); break;
    case Snap::Aligned:
    case Snap::None:
        p.setPen(QPen(kind == Snap::Aligned ? kMark : QColor(20, 100, 220), 1.5));
        p.drawLine(c - QPointF(9, 0), c + QPointF(9, 0));
        p.drawLine(c - QPointF(0, 9), c + QPointF(0, 9));
        break;
    }
    p.restore();
}

QIcon snapIcon(Snap kind) {
    QPixmap image(48, 48);
    image.setDevicePixelRatio(2);
    image.fill(Qt::transparent);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(12, 12);
    p.scale(0.9, 0.9);
    if (kind == Snap::Aligned) {
        p.setPen(QPen(kMark, 1.5, Qt::DashLine));
        p.drawLine(QPointF(-11, 0), QPointF(11, 0));
        p.setBrush(kMark);
        p.drawEllipse(QPointF(-7, 0), 3, 3);
        p.drawLine(QPointF(7, -6), QPointF(7, 6));
    } else {
        drawSnapMark(p, {0, 0}, kind);
    }
    return QIcon(image);
}

QString snapText(const model::StructuralModel& m, const view::Placed& at) {
    const auto name = [&](int id) { return QString::fromStdString(m.elementName(id)); };
    if (at.plan) return tr("%1 da planta").arg(QString::fromUtf8(at.plan));
    switch (at.snap) {
    case Snap::Node: return tr("nó N%1").arg(at.node);
    case Snap::Middle: return tr("meio de %1").arg(name(at.element));
    case Snap::Crossing: return tr("interseção de %1 e %2").arg(name(at.element), name(at.other));
    case Snap::Centre: return tr("centro de %1").arg(name(at.element));
    case Snap::Perpendicular: return tr("perpendicular a %1").arg(name(at.element));
    case Snap::OnBar: return tr("sobre %1").arg(name(at.element));
    case Snap::Aligned: {
        QStringList nodes;
        for (const auto& p : at.with)
            if (p)
                if (const auto node = m.nodeAtPoint(*p)) nodes << QString("N%1").arg(*node);
        nodes.removeDuplicates();
        return nodes.isEmpty() ? tr("alinhado com o início") : tr("alinhado com %1").arg(nodes.join(tr(" e ")));
    }
    case Snap::PlanEnd:
    case Snap::None: break;
    }
    return {};
}

void drawGuides(QPainter& p, const view::Placed& at, const std::function<QPointF(model::Point3)>& screen) {
    if (at.snap != Snap::Aligned) return;
    p.save();
    p.setBrush(kMark);
    for (const auto& from : at.with) {
        if (!from) continue;
        p.setPen(QPen(kMark, 1.2, Qt::DashLine));
        p.drawLine(screen(*from), screen(at.point));
        p.drawEllipse(screen(*from), 3, 3);
    }
    p.restore();
}

void drawSnapNote(QPainter& p, QPointF c, const QString& text, QSizeF area) {
    if (text.isEmpty()) return;
    p.save();
    QRectF box = p.fontMetrics().boundingRect(QRect(0, 0, 400, 100), Qt::AlignLeft, text).adjusted(-4, -2, 4, 2);
    box.moveTopLeft(c + QPointF(14, 14));
    if (box.right() > area.width()) box.moveRight(c.x() - 14);
    if (box.bottom() > area.height()) box.moveBottom(c.y() - 14);
    p.fillRect(box, QColor(255, 255, 255, 225));
    p.setPen(QColor(35, 40, 48));
    p.drawText(box.adjusted(4, 2, -4, -2), Qt::AlignLeft, text);
    p.restore();
}
}
