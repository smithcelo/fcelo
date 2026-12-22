#include "ui/Canvas.h"

#include "visualization/Symbols.h"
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
    kInk(35, 40, 50), kSelected(214, 96, 0), kPreview(0, 110, 200), kLoad(20, 90, 170), kWrong(200, 30, 30);
}

Canvas::Canvas(Document* document, QWidget* parent) : QWidget(parent), document_(document) {
    setObjectName("drawingArea");
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(300, 200);
    connect(document_, &Document::changed, this, QOverload<>::of(&QWidget::update));
    connect(document_, &Document::selectionChanged, this, QOverload<>::of(&QWidget::update));
    connect(document_, &Document::resultsChanged, this, QOverload<>::of(&QWidget::update));
}

void Canvas::setTool(Tool tool) {
    tool_ = tool;
    firstNode_.reset();
    firstX_.reset();
    setCursor(tool == Tool::Select ? Qt::ArrowCursor : Qt::CrossCursor);
    update();
}

void Canvas::setPlot(Plot plot) {
    if (plot != Plot::Structure) {
        document_->clearSelection();  // nada invisível pode ficar selecionado
        firstNode_.reset();
        firstX_.reset();
    }
    plot_ = plot;
    update();
}

void Canvas::setDiagramScale(double scale) {
    diagramScale_ = scale;
    update();
}

DiagramLayout Canvas::diagram() const {
    if (!document_->results()) return {};
    return layoutDiagram(*document_->results(), plot_, camera_, diagramScale_, QFontMetricsF(font()));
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

double Canvas::placement(QPointF screen) const {
    const auto& m = document_->model();
    if (const auto node = view::nodeAt(m, camera_, screen)) return m.nodes().at(*node).x;
    return document_->snap().apply(camera_.toWorld(screen).x());
}

int Canvas::supportSide(int node) const {
    const auto& m = document_->model();
    const auto elements = m.elementsOf(node);
    if (elements.size() != 1) return 0;
    return m.elements().at(elements.front()).start == node ? -1 : 1;
}

QRectF Canvas::loadArea(int id) const {
    for (const auto& shape : loadShapes(document_->model(), camera_))
        if (shape.id == id) return shape.area;
    return {};
}

QList<std::pair<QString, QPointF>> Canvas::labels() const {
    const auto& m = document_->model();
    QList<std::pair<QString, QPointF>> out;
    for (const auto& [id, n] : m.nodes()) {
        const auto s = m.supports().count(id) ? m.supports().at(id) : model::Support{};
        const bool leftSymbol = s.ux && !s.uy && supportSide(id) != 1;
        out.append({QString("N%1").arg(id),
                    camera_.toScreen({n.x, 0}) + (leftSymbol               ? QPointF(8, 24)
                                                  : s == model::Support{} ? QPointF(-24, 18)
                                                                          : QPointF(-37, 18))});
    }
    for (const auto& [id, e] : m.elements()) {
        const double middle = (m.nodes().at(e.start).x + m.nodes().at(e.end).x) / 2;
        out.append({QString("E%1").arg(id), camera_.toScreen({middle, 0}) + QPointF(-8, 34)});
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
    const bool editing = plot_ == Plot::Structure;
    const DiagramLayout diagramLayout = diagram();
    if (!editing) {
        QColor fill = diagramColor(plot_);
        fill.setAlpha(45);
        p.fillPath(diagramLayout.area, fill);
        p.strokePath(diagramLayout.area, QPen(diagramColor(plot_), 1.6));
    }
    for (const auto& [id, e] : m.elements()) {
        const bool selected = document_->selectedElements().contains(id);
        p.setPen(QPen(selected ? kSelected : kInk, selected ? 6 : 4, Qt::SolidLine, Qt::FlatCap));
        p.drawLine(camera_.toScreen({m.nodes().at(e.start).x, 0}), camera_.toScreen({m.nodes().at(e.end).x, 0}));
    }
    for (const auto& [id, s] : m.supports()) {
        const QPointF at = camera_.toScreen({m.nodes().at(id).x, 0});
        p.setOpacity(editing ? 1.0 : 0.45);
        drawSupport(p, at, s, supportSide(id));
        p.setOpacity(1.0);
        if (document_->selectedSupports().contains(id)) {
            p.setPen(QPen(kSelected, 2, Qt::DashLine));
            p.setBrush(Qt::NoBrush);
            p.drawRect(supportArea(at, s, supportSide(id)));
        }
    }
    for (const auto& shape : editing ? loadShapes(m, camera_) : QList<LoadShape>{}) {
        const bool selected = document_->selectedLoads().contains(shape.id);
        drawLoad(p, m.loads().at(shape.id), shape,
                 !m.loadInside(shape.id) ? kWrong : selected ? kSelected : kLoad);
    }
    for (const auto& [id, n] : m.nodes()) {
        const bool selected = document_->selectedNodes().contains(id);
        const bool first = firstNode_ == id;
        p.setPen(QPen(selected ? kSelected : first ? kPreview : kInk, 2));
        p.setBrush(selected ? kSelected : first ? kPreview : kPaper);
        p.drawEllipse(camera_.toScreen({n.x, 0}), 5, 5);
        if (m.hinges().count(id)) {
            drawHinge(p, camera_.toScreen({n.x, 0}));
            if (selected) {
                p.setPen(QPen(kSelected, 2));
                p.drawEllipse(camera_.toScreen({n.x, 0}), 11, 11);
            }
        }
    }
    if (const auto& results = document_->results(); results && editing) {
        for (const auto& r : results->reactions)
            drawReaction(p, camera_.toScreen({m.nodes().at(r.node).x, 0}), r);
    }
    // Rótulos por cima de tudo, com fundo claro para continuarem legíveis.
    if (!editing) {
        const QColor color = diagramColor(plot_);
        const QFont normal = p.font();
        QFont bold = normal;
        bold.setBold(true);
        for (const auto& label : diagramLayout.labels) {  // ordenadas nos pontos com valor
            p.setPen(QPen(color, 0.8));
            p.drawLine(QPointF(label.point.x(), camera_.toScreen({0, 0}).y()), label.point);
        }
        for (const auto& label : diagramLayout.labels) {
            p.setFont(label.extreme ? bold : normal);
            if (label.extreme) {
                p.setPen(Qt::NoPen);
                p.setBrush(color);
                p.drawEllipse(label.point, 3.5, 3.5);
            }
            p.fillRect(label.box, QColor(255, 255, 255, 215));
            p.setPen(color);
            p.drawText(label.box, Qt::AlignCenter, label.text);
        }
        p.setFont(bold);
        double y = 6;
        for (const auto& line : diagramLayout.title) {
            const QRectF box(8, y, p.fontMetrics().horizontalAdvance(line) + 8, p.fontMetrics().height());
            p.fillRect(box, QColor(255, 255, 255, 230));
            p.setPen(y < 10 ? color : kInk);
            p.drawText(box, Qt::AlignCenter, line);
            y += box.height() + 2;
            p.setFont(normal);
        }
        return;
    }
    p.setPen(kInk);
    for (const auto& [text, at] : labels()) {
        const QRectF box = p.fontMetrics().boundingRect(text);
        p.fillRect(box.translated(at).adjusted(-1, 0, 1, 0), QColor(255, 255, 255, 215));
        p.drawText(at, text);
    }

    if (firstX_) {
        p.setPen(QPen(kPreview, 2));
        const QPointF at = camera_.toScreen({*firstX_, 0});
        p.drawLine(at + QPointF(0, -30), at);
    }
    if (cursor_ && tool_ != Tool::Select && tool_ != Tool::AddElement) {
        const double x = tool_ == Tool::AddNode ? document_->snap().apply(camera_.toWorld(*cursor_).x())
                                                : placement(*cursor_);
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
    if (event->button() != Qt::LeftButton || plot_ != Plot::Structure) return;
    const auto& m = document_->model();
    const auto node = view::nodeAt(m, camera_, pos);

    const bool needsNode = tool_ == Tool::AddElement || tool_ == Tool::AddSupport || tool_ == Tool::AddHinge;
    if (needsNode && !node) {
        emit document_->message(tr("Clique em um nó existente."));
    } else if (tool_ == Tool::AddNode) {
        document_->addNode(document_->snap().apply(camera_.toWorld(pos).x()));
    } else if (tool_ == Tool::AddElement) {
        if (!firstNode_) {
            firstNode_ = node;
        } else {
            document_->addElement(*firstNode_, *node);
            firstNode_.reset();
        }
    } else if (tool_ == Tool::AddSupport) {
        document_->setSupport({*node}, supportType);
    } else if (tool_ == Tool::AddHinge) {
        document_->setHinge({*node}, !m.hinges().count(*node));
    } else if (tool_ != Tool::Select) {
        const double x = placement(pos);
        if (!loadValue) {
            emit document_->message(tr("Informe na barra um valor de carga maior que zero."));
        } else if (tool_ == Tool::AddForce) {
            document_->addLoad(model::LoadType::PointForce, x, x, *loadValue);
        } else if (tool_ == Tool::AddMoment) {
            document_->addLoad(model::LoadType::PointMoment, x, x, *loadValue);
        } else if (!firstX_) {
            firstX_ = x;
            emit document_->message(tr("Início em %1 m. Clique no fim da carga.").arg(x));
        } else {
            document_->addLoad(model::LoadType::Distributed, *firstX_, x, *loadValue);
            firstX_.reset();
        }
    } else {
        const bool additive = event->modifiers() & Qt::ShiftModifier;
        QSet<int> nodes, elements, loads, supports;
        if (additive) {
            nodes = document_->selectedNodes();
            elements = document_->selectedElements();
            loads = document_->selectedLoads();
            supports = document_->selectedSupports();
        }
        const auto toggle = [additive](QSet<int>& set, int id) {
            if (additive && set.contains(id)) set.remove(id);
            else set.insert(id);
        };
        // Prioridade: nó, carga, apoio, elemento.
        std::optional<int> load, support;
        for (const auto& shape : loadShapes(m, camera_))
            if (shape.area.contains(pos)) load = shape.id;
        for (const auto& [id, s] : m.supports())
            if (supportArea(camera_.toScreen({m.nodes().at(id).x, 0}), s, supportSide(id)).contains(pos))
                support = id;
        if (node) toggle(nodes, *node);
        else if (load) toggle(loads, *load);
        else if (support) toggle(supports, *support);
        else if (const auto element = view::elementAt(m, camera_, pos)) toggle(elements, *element);
        document_->select(nodes, elements, loads, supports);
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
        firstX_.reset();
        document_->clearSelection();
        update();
    } else {
        QWidget::keyPressEvent(event);
    }
}
}
