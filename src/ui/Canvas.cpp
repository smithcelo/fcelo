#include "ui/Canvas.h"

#include "visualization/HitTester.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <cmath>

namespace viga::ui {
namespace {
// Cores fixas: a área de desenho é clara mesmo com o Windows em modo escuro.
const QColor kPaper(255, 255, 255), kGrid(232, 232, 236), kAxis(190, 190, 198),
    kInk(35, 40, 50), kSelected(214, 96, 0), kPreview(0, 110, 200);
}

Canvas::Canvas(Document* document, QWidget* parent) : QWidget(parent), document_(document) {
    setObjectName("drawingArea");
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(300, 200);
    connect(document_, &Document::changed, this, QOverload<>::of(&QWidget::update));
    connect(document_, &Document::selectionChanged, this, QOverload<>::of(&QWidget::update));
}

void Canvas::setTool(Tool tool) {
    tool_ = tool;
    firstNode_.reset();
    setCursor(tool == Tool::Select ? Qt::ArrowCursor : Qt::CrossCursor);
    update();
}

void Canvas::zoom(double factor) {
    camera_.zoomAt({width() / 2.0, height() / 2.0}, factor);
    update();
}

void Canvas::fitToModel() {
    const auto& nodes = document_->model().nodes();
    double lo = 0, hi = 10;
    if (!nodes.empty()) {
        lo = hi = nodes.begin()->second.x;
        for (const auto& [id, n] : nodes) {
            lo = std::min(lo, n.x);
            hi = std::max(hi, n.x);
        }
    }
    camera_.setViewport(size());
    camera_.fit(lo, hi);
    update();
}

QList<std::pair<QString, QPointF>> Canvas::labels() const {
    const auto& m = document_->model();
    QList<std::pair<QString, QPointF>> out;
    for (const auto& [id, n] : m.nodes())
        out.append({QString("N%1").arg(id), camera_.toScreen({n.x, 0}) + QPointF(-8, 22)});
    for (const auto& [id, e] : m.elements()) {
        const double middle = (m.nodes().at(e.start).x + m.nodes().at(e.end).x) / 2;
        out.append({QString("E%1").arg(id), camera_.toScreen({middle, 0}) + QPointF(-8, -10)});
    }
    return out;
}

void Canvas::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), kPaper);
    p.setRenderHint(QPainter::Antialiasing);

    // Grade: o passo dobra até as linhas ficarem a pelo menos 12 pixels.
    double step = document_->snap().spacing;
    while (step * camera_.scale() < 12) step *= 2;
    const QPointF lo = camera_.toWorld({0, double(height())}), hi = camera_.toWorld({double(width()), 0});
    p.setPen(QPen(kGrid, 1));
    for (double i = std::floor(lo.x() / step); i * step <= hi.x(); ++i) {
        const double x = camera_.toScreen({i * step, 0}).x();
        p.drawLine(QPointF(x, 0), QPointF(x, height()));
    }
    for (double i = std::floor(lo.y() / step); i * step <= hi.y(); ++i) {
        const double y = camera_.toScreen({0, i * step}).y();
        p.drawLine(QPointF(0, y), QPointF(width(), y));
    }
    const double axis = camera_.toScreen({0, 0}).y();
    p.setPen(QPen(kAxis, 1, Qt::DashLine));
    p.drawLine(QPointF(0, axis), QPointF(width(), axis));

    const auto& m = document_->model();
    for (const auto& [id, e] : m.elements()) {
        const bool selected = document_->selectedElements().contains(id);
        p.setPen(QPen(selected ? kSelected : kInk, selected ? 6 : 4, Qt::SolidLine, Qt::FlatCap));
        p.drawLine(camera_.toScreen({m.nodes().at(e.start).x, 0}), camera_.toScreen({m.nodes().at(e.end).x, 0}));
    }
    for (const auto& [id, n] : m.nodes()) {
        const bool selected = document_->selectedNodes().contains(id);
        const bool first = firstNode_ == id;
        p.setPen(QPen(selected ? kSelected : first ? kPreview : kInk, 2));
        p.setBrush(selected ? kSelected : first ? kPreview : kPaper);
        p.drawEllipse(camera_.toScreen({n.x, 0}), 5, 5);
    }
    p.setPen(kInk);
    for (const auto& [text, at] : labels()) p.drawText(at, text);

    if (cursor_ && tool_ == Tool::AddNode) {
        const double x = document_->snap().apply(camera_.toWorld(*cursor_).x());
        p.setPen(QPen(kPreview, 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(camera_.toScreen({x, 0}), 6, 6);
    }
}

void Canvas::resizeEvent(QResizeEvent*) { camera_.setViewport(size()); }

void Canvas::mousePressEvent(QMouseEvent* event) {
    const QPointF pos = event->position();
    if (event->button() == Qt::MiddleButton || event->button() == Qt::RightButton) {
        panFrom_ = pos;
        return;
    }
    if (event->button() != Qt::LeftButton) return;
    const auto& m = document_->model();
    const auto node = view::nodeAt(m, camera_, pos);

    if (tool_ == Tool::AddNode) {
        document_->addNode(document_->snap().apply(camera_.toWorld(pos).x()));
    } else if (tool_ == Tool::AddElement) {
        if (!node) {
            emit document_->message(tr("Clique em um nó existente."));
        } else if (!firstNode_) {
            firstNode_ = node;
        } else {
            document_->addElement(*firstNode_, *node);
            firstNode_.reset();
        }
    } else {
        const bool additive = event->modifiers() & Qt::ShiftModifier;
        QSet<int> nodes = additive ? document_->selectedNodes() : QSet<int>{};
        QSet<int> elements = additive ? document_->selectedElements() : QSet<int>{};
        const auto toggle = [additive](QSet<int>& set, int id) {
            if (additive && set.contains(id)) set.remove(id);
            else set.insert(id);
        };
        if (node) toggle(nodes, *node);
        else if (const auto element = view::elementAt(m, camera_, pos)) toggle(elements, *element);
        document_->select(nodes, elements);
    }
    update();
}

void Canvas::mouseMoveEvent(QMouseEvent* event) {
    const QPointF pos = event->position();
    if (panFrom_) {
        camera_.pan(pos - *panFrom_);
        panFrom_ = pos;
    }
    cursor_ = pos;
    const double x = camera_.toWorld(pos).x();
    emit cursorMoved(tool_ == Tool::AddNode ? document_->snap().apply(x) : x);
    update();
}

void Canvas::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::MiddleButton || event->button() == Qt::RightButton) panFrom_.reset();
}

void Canvas::wheelEvent(QWheelEvent* event) {
    camera_.zoomAt(event->position(), std::pow(1.2, event->angleDelta().y() / 120.0));
    update();
    event->accept();
}

void Canvas::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        firstNode_.reset();
        document_->clearSelection();
        update();
    } else {
        QWidget::keyPressEvent(event);
    }
}
}
