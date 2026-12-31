#include "ui/Canvas.h"
#include "ui/PasteTool.h"
#include "ui/Canvas3DDraw.h"
#include "ui/SnapMark.h"

#include <QScopeGuard>
#include "ui/DetailViews.h"

#include "core/units/Number.h"
#include "visualization/Symbols.h"
#include "visualization/HitTester.h"

#include <QSet>
#include <QPainterPath>
#include <algorithm>
#include <set>
#include <map>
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
constexpr double kSnapPx = 10, kAlignPx = 6;
}

Canvas::Canvas(Document* document, QWidget* parent) : QWidget(parent), document_(document) {
    setObjectName("drawingArea");
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(300, 200);
    connect(document_, &Document::changed, this, QOverload<>::of(&QWidget::update));
    // Editando, a vista fica onde está.
    connect(document_, &Document::changed, this, [this] { fitted_ = false; });
    connect(document_, &Document::selectionChanged, this, QOverload<>::of(&QWidget::update));
    connect(document_, &Document::resultsChanged, this, QOverload<>::of(&QWidget::update));
    connect(document_, &Document::visibilityChanged, this, QOverload<>::of(&QWidget::update));
    connect(document_, &Document::pasteChanged, this, QOverload<>::of(&QWidget::update));
    connect(document_, &Document::snapChanged, this, QOverload<>::of(&QWidget::update));
}

namespace {
// As cargas que entram no que está sendo mostrado.
QList<LoadShape> shownLoads(const Document& document, const view::Camera& camera) {
    auto out = loadShapes(document.model(), camera);
    out.removeIf([&](const LoadShape& s) { return !document.loadShown(document.model().loads().at(s.id)); });
    return out;
}
std::optional<solver::Stressor> stressorOf(Plot plot) {
    if (plot == Plot::Shear) return solver::Stressor::Shear;
    if (plot == Plot::Moment) return solver::Stressor::Moment;
    if (plot == Plot::Axial) return solver::Stressor::Axial;
    return std::nullopt;
}
solver::Quantity quantityOf(Plot plot) {
    return plot == Plot::Shear ? solver::Quantity::Shear
           : plot == Plot::Moment ? solver::Quantity::Moment
                                  : solver::Quantity::Axial;
}
}

void Canvas::setTool(Tool tool) {
    tool_ = tool;
    firstNode_.reset();
    firstPoint_.reset();
    first_.reset();
    setCursor(tool == Tool::Select ? Qt::ArrowCursor : Qt::CrossCursor);
    update();
}

void Canvas::setPlot(Plot plot) {
    if (plot != Plot::Structure) {
        document_->clearSelection();  // nada invisível pode ficar selecionado
        firstNode_.reset();
        firstPoint_.reset();
        first_.reset();
    }
    plot_ = plot;
    update();
}

void Canvas::setDiagramScale(double scale) {
    diagramScale_ = scale;
    update();
}

void Canvas::setBucklingMode(int mode) {
    bucklingMode_ = mode;
    update();
}

DiagramLayout Canvas::diagram() const {
    if (!document_->results()) return {};
    // Com grupos ocultos, só os trechos à vista; a escala continua a da estrutura inteira.
    std::optional<solver::Results> visible;
    const bool some = document_->hidingAny();
    const auto gone = [this](const auto& piece) { return !document_->elementShown(piece.element); };
    if (some) {
        visible = *document_->results();
        std::erase_if(visible->pieces, gone);
        for (auto& mode : visible->modes) std::erase_if(mode.pieces, gone);
    }
    const auto& results = some ? *visible : *document_->results();
    if (const auto* envelope = document_->shownEnvelope(); envelope && stressorOf(plot_)) {
        if (!some)
            return layoutEnvelope(document_->model(), results, *envelope, plot_, camera_, diagramScale_,
                                  QFontMetricsF(font()));
        solver::Envelope part;
        const auto& all = document_->results()->pieces;
        for (std::size_t i = 0; i < all.size() && i < envelope->high.size(); ++i)
            if (!gone(all[i])) {
                part.high.push_back(envelope->high[i]);
                part.low.push_back(envelope->low[i]);
            }
        for (const auto& bar : envelope->bars)
            if (!gone(bar)) part.bars.push_back(bar);
        return layoutEnvelope(document_->model(), results, part, plot_, camera_, diagramScale_, QFontMetricsF(font()));
    }
    auto out = layoutDiagram(document_->model(), results, plot_, camera_, diagramScale_, QFontMetricsF(font()),
                             bucklingMode_);
    if (const int shown = document_->shownCombination(); shown >= 0 && !out.title.isEmpty()) {
        const auto& c = document_->combined()->list[static_cast<std::size_t>(shown)];
        out.title << QString::fromStdString(c.name() + ": " + c.formula());
    }
    return out;
}

void Canvas::zoom(double factor) {
    camera_.zoomAt({width() / 2.0, height() / 2.0}, factor);
    fitted_ = false;
    update();
}

void Canvas::fitToModel() {
    const auto& nodes = document_->model().nodes();
    double lo = 0, hi = 10, bottom = 0, top = 0;
    if (!nodes.empty()) {
        lo = hi = nodes.begin()->second.x;
        bottom = top = nodes.begin()->second.y;
        for (const auto& [id, n] : nodes) {
            lo = std::min(lo, n.x);
            hi = std::max(hi, n.x);
            bottom = std::min(bottom, n.y);
            top = std::max(top, n.y);
        }
    }
    camera_.setViewport(size());
    camera_.fit(lo, hi, bottom, top);
    fitted_ = true;
    update();
}

model::Point Canvas::gridPoint(QPointF screen) const {
    const auto& grid = document_->snap();
    const QPointF world = camera_.toWorld(screen);
    model::Point out{grid.apply(world.x()), grid.apply(world.y())};
    return out;
}

view::SnapView Canvas::snapView() const {
    return {[this](model::Point3 p) { return camera_.toScreen({p.x, p.z}); }, [this](int id) { return document_->elementShown(id); },
            [this](int id) { return document_->nodeShown(id); }, {}};
}

view::Placed Canvas::snapped(QPointF screen, const std::optional<model::Point3>& from) const {
    using view::Snap;
    const auto& m = document_->model();
    const auto& choice = document_->snapChoice();
    view::Placed out;
    if (const auto node = choice.has(Snap::Node) ? nodeUnder(screen) : std::nullopt) {
        out.point = m.point3d(*node), out.node = *node, out.snap = Snap::Node;
        return out;
    }
    if (const auto on = view::snapOnBars(m, snapView(), screen, kSnapPx, choice, from)) {
        out.point = on->point, out.element = on->bar, out.other = on->other, out.snap = on->kind;
        return out;
    }
    if (choice.has(Snap::OnBar))
        if (const auto bar = elementUnder(screen)) {
            const model::Point at = placement(screen);
            out.point = {at.x, 0, at.y}, out.element = *bar, out.snap = Snap::OnBar;
            return out;
        }
    const auto& grid = document_->snap();
    const QPointF world = camera_.toWorld(screen);
    const model::Point free = gridPoint(screen);
    out.point = {world.x(), 0, world.y()};
    if (choice.has(Snap::Aligned)) {
        const double reach = kAlignPx / camera_.scale();
        const auto limit = [&](double raw, double on) { return grid.enabled ? std::min(reach, std::abs(raw - on) + 1e-9) : reach; };
        const auto found = view::aligned(m, snapView(), out.point, {limit(world.x(), free.x), -1, limit(world.y(), free.y)}, from);
        if (found.any()) out.with = found.with, out.snap = Snap::Aligned;
        // O eixo Y = 0 também vale: evita barras quase horizontais.
        if (!grid.enabled && !out.with[2] && std::abs(world.y()) <= reach) out.point.z = 0;
        else out.point.z = out.with[2] ? out.with[2]->z : free.y;
    } else {
        out.point.z = free.y;
    }
    out.point.x = out.with[0] ? out.with[0]->x : free.x;
    return out;
}

model::Point Canvas::placement(QPointF screen) const {
    const auto& m = document_->model();
    // Cargas "grudam" no nó com folga, para não ficarem um pouco fora dele.
    if (const auto node = nodeUnder(screen, 14)) return m.position(*node);
    // O meio e a interseção valem também para as cargas.
    if (const auto on = view::snapOnBars(m, snapView(), screen, kSnapPx, document_->snapChoice(), {})) return {on->point.x, on->point.z};
    const auto element = elementUnder(screen, 2 * view::kElementRadiusPx);
    if (!element) return gridPoint(screen);
    // Sobre a barra: o snap vale para X, para Y ou para a distância, conforme a direção.
    const model::Point a = m.position(m.elements().at(*element).start), t = m.direction(*element);
    const QPointF world = camera_.toWorld(screen);
    const auto& grid = document_->snap();
    double s = (world.x() - a.x) * t.x + (world.y() - a.y) * t.y;
    if (std::abs(t.y) < 1e-9) s = (grid.apply(world.x()) - a.x) / t.x;
    else if (std::abs(t.x) < 1e-9) s = (grid.apply(world.y()) - a.y) / t.y;
    else s = grid.apply(s);
    return m.pointOn(*element, std::clamp(s, 0.0, m.length(*element)));
}

std::optional<int> Canvas::nodeUnder(QPointF screen, double radius) const {
    return view::nodeAt(document_->model(), camera_, screen, radius, [this](int id) { return document_->nodeShown(id); });
}

std::optional<int> Canvas::elementUnder(QPointF screen, double radius) const {
    return view::elementAt(document_->model(), camera_, screen, radius,
                           [this](int id) { return document_->elementShown(id); });
}

bool Canvas::detailShown(const std::vector<int>& elements) const {
    return std::any_of(elements.begin(), elements.end(), [this](int id) { return document_->elementShown(id); });
}

QRectF Canvas::footingArea(const model::Footing& f) const {
    const QPointF at = nodeOnScreen(f.node);
    const auto plan = foundations::layoutOf(document_->model(), f);
    double left = 1e9, right = -1e9;
    for (const auto& q : plan.outline) left = std::min(left, q[0]), right = std::max(right, q[0]);
    return {at.x() + left * camera_.scale(), at.y(), (right - left) * camera_.scale(), plan.height * camera_.scale()};
}

QPointF Canvas::nodeOnScreen(int node) const {
    const model::Point at = document_->model().position(node);
    return camera_.toScreen({at.x, at.y});
}

QRectF Canvas::loadArea(int id) const {
    for (const auto& shape : shownLoads(*document_, camera_))
        if (shape.id == id) return shape.area;
    return {};
}

QList<std::pair<QString, QPointF>> Canvas::labels() const {
    const auto& m = document_->model();
    QList<std::pair<QString, QPointF>> out;
    for (const auto& [id, n] : m.nodes()) {
        if (!document_->nodeShown(id)) continue;
        const auto s = m.supports().count(id) ? m.supports().at(id) : model::Support{};
        const bool leftSymbol = s.ux && !s.uy && m.supportFacing(id) == model::Facing::Left;
        out.append({QString("N%1").arg(id),
                    nodeOnScreen(id) + (leftSymbol               ? QPointF(8, 24)
                                        : s == model::Support{} ? QPointF(-24, 18)
                                                                : QPointF(-37, 18))});
    }
    for (const auto& [id, e] : m.elements()) {
        if (!document_->elementShown(id)) continue;
        const auto t = m.direction(id);
        const QPointF middle = (nodeOnScreen(e.start) + nodeOnScreen(e.end)) / 2;
        out.append({QString::fromStdString(m.elementName(id)), middle - QPointF(-t.y, -t.x) * 34 + QPointF(-8, 0)});
    }
    return out;
}

void Canvas::paintEvent(QPaintEvent*) {
    QPainter p(this);
    paintScene(p);
}

void Canvas::paintScene(QPainter& p) {
    p.setFont(font());
    p.fillRect(rect(), kPaper);
    p.setRenderHint(QPainter::Antialiasing);
    // Por cima de tudo, seja qual for a vista: a prévia da colagem e a janela.
    const auto overlay = qScopeGuard([this, &p] {
        p.setFont(font());
        drawGhost(p, *document_, [this](model::Point3 q) { return camera_.toScreen({q.x, q.z}); });
        if (windowing_ && windowFrom_ && cursor_) drawWindow(p, *windowFrom_, *cursor_);
    });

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
        const bool coloured = stressorOf(plot_).has_value() && !document_->shownEnvelope();
        if (diagramLayout.filled && !coloured) p.fillPath(diagramLayout.area, fill);
        drawStress(p, diagramLayout.pixels);
        drawCapacity(p, diagramLayout.pixels);
        if (plot_ != Plot::Detailing)
            p.strokePath(diagramLayout.area, QPen(diagramColor(plot_), diagramLayout.filled ? 1.6 : 2.4));
    }
    const bool faded = plot_ == Plot::Deformed || plot_ == Plot::Buckling;  // a original fica ao fundo
    const auto shares = stressShares();
    for (const auto& [id, e] : m.elements()) {
        if (!document_->elementShown(id)) continue;
        const bool selected = document_->selectedElements().contains(id);
        const auto alerts = alertsOf(id);
        const bool status = plot_ == Plot::Detailing;
        const QColor color = selected                ? kSelected
                             : status                ? detailColor(id)
                             : !alerts.empty()       ? alertColor(alerts.front())
                             : shares.count(id)      ? stressColor(shares.at(id))
                             : faded                 ? kAxis
                                                     : kInk;
        const int width = status ? 8 : !alerts.empty() ? 8 : selected ? 6 : 4;
        p.setPen(QPen(color, width, Qt::SolidLine, Qt::FlatCap));
        p.drawLine(nodeOnScreen(e.start), nodeOnScreen(e.end));
        // Mais de um problema na mesma barra: tracejado com a cor dos outros.
        for (std::size_t i = 1; i < alerts.size() && !status; ++i) {
            QPen dashes(alertColor(alerts[i]), width, Qt::CustomDashLine, Qt::FlatCap);
            const double count = static_cast<double>(alerts.size());
            dashes.setDashPattern({2, 2 * (count - 1)});
            dashes.setDashOffset(-2.0 * static_cast<double>(i));
            p.setPen(dashes);
            p.drawLine(nodeOnScreen(e.start), nodeOnScreen(e.end));
        }
    }
    for (const auto& [id, e] : m.elements()) {
        if (!document_->elementShown(id)) continue;
        const QPointF along = nodeOnScreen(e.end) - nodeOnScreen(e.start);
        drawReleases(p, nodeOnScreen(e.start), along, e.releaseStart);
        drawReleases(p, nodeOnScreen(e.end), -along, e.releaseEnd);
        if (e.springStart > 0) drawSpring(p, nodeOnScreen(e.start), along);
        if (e.springEnd > 0) drawSpring(p, nodeOnScreen(e.end), -along);
    }
    // Sapatas em corte, abaixo do apoio.
    for (const auto& [id, f] : m.footings()) {
        if (!editing || skeleton_ || !document_->footingShown(f)) continue;
        const QRectF box = footingArea(f);
        const auto& design = document_->footingDesigns().at(id);
        const bool bad = showAlerts_ && document_->solved() && !design.ok();
        p.setPen(QPen(document_->selectedFootings().contains(id) ? kSelected : bad ? QColor(200, 60, 50) : QColor(110, 105, 95),
                      document_->selectedFootings().contains(id) ? 3 : 1.5));
        p.setBrush(bad ? QColor(225, 90, 75, 60) : QColor(170, 160, 140, 90));
        const auto plan = foundations::layoutOf(m, f);
        if (f.sloped && plan.edge < plan.height - 1e-6) {
            const double scale = camera_.scale(), half = plan.topA / 2 * scale, middle = nodeOnScreen(f.node).x(), low = box.bottom() - plan.edge * scale;
            p.drawPolygon(QPolygonF{box.bottomLeft(), box.bottomRight(), {box.right(), low}, {middle + half, box.top()}, {middle - half, box.top()}, {box.left(), low}});
        } else {
            p.drawRect(box);
        }
        p.drawText(QRectF(box.center().x() - 30, box.bottom() + 1, 60, 18), Qt::AlignCenter, QString::fromStdString(foundations::nameOf(f)));
        p.setBrush(Qt::NoBrush);
    }
    for (const auto& [id, s] : m.supports()) {
        if (!document_->nodeShown(id)) continue;
        const QPointF at = nodeOnScreen(id);
        p.setOpacity(editing ? 1.0 : 0.45);
        drawSupport(p, at, s, m.supportFacing(id));
        p.setOpacity(1.0);
        if (document_->selectedSupports().contains(id)) {
            p.setPen(QPen(kSelected, 2, Qt::DashLine));
            p.setBrush(Qt::NoBrush);
            p.drawRect(supportArea(at, s, m.supportFacing(id)));
        }
    }
    for (const auto& shape : editing && !skeleton_ ? shownLoads(*document_, camera_) : QList<LoadShape>{}) {
        const bool selected = document_->selectedLoads().contains(shape.id);
        drawLoad(p, m.loads().at(shape.id), shape,
                 !m.loadInside(shape.id) ? kWrong : selected ? kSelected : actionColor(m.loads().at(shape.id).action, kLoad));
    }
    for (const auto& [id, n] : m.nodes()) {
        if (!document_->nodeShown(id)) continue;
        const bool selected = document_->selectedNodes().contains(id);
        const bool first = firstNode_ == id;
        p.setPen(QPen(selected ? kSelected : first ? kPreview : kInk, 2));
        p.setBrush(selected ? kSelected : first ? kPreview : kPaper);
        p.drawEllipse(nodeOnScreen(id), 5, 5);
        if (m.hinges().count(id)) {
            drawHinge(p, nodeOnScreen(id));
            if (selected) {
                p.setPen(QPen(kSelected, 2));
                p.drawEllipse(nodeOnScreen(id), 11, 11);
            }
        }
    }
    if (const auto& results = document_->results(); results && editing && !skeleton_ && showReactions_ &&
        document_->shownCombination() != Document::kEnvelope) {
        for (const auto& r : results->reactions) {
            if (!document_->nodeShown(r.node)) continue;
            // Com força vertical no mesmo nó, a reação fica embaixo para não encobri-la.
            // Havendo força no nó na mesma direção, fica do lado de sempre para não cobri-la.
            const auto force = [&](model::LoadDirection direction) {
                return std::any_of(m.loads().begin(), m.loads().end(), [&](const auto& item) {
                    return item.second.node == r.node && item.second.type == model::LoadType::PointForce &&
                           item.second.direction == direction;
                });
            };
            const auto facing = m.supportFacing(r.node);
            drawReaction(p, nodeOnScreen(r.node), r,
                         facing == model::Facing::Up && !force(model::LoadDirection::Y),
                         facing == model::Facing::Right && !force(model::LoadDirection::X));
        }
    }
    // Rótulos por cima de tudo, com fundo claro para continuarem legíveis.
    if (!editing) {
        const QColor color = diagramColor(plot_);
        const QFont normal = p.font();
        QFont bold = normal;
        bold.setBold(true);
        const auto values = showValues_ ? diagramLayout.labels : QList<DiagramLabel>{};
        for (const auto& label : values) {  // ordenadas nos pontos com valor
            p.setPen(QPen(color, 0.8));
            p.drawLine(label.base, label.point);
        }
        for (const auto& label : values) {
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
        drawCapacityText(p);
        drawDetailStatus(p);
        drawAlerts(p);
        return;
    }
    p.setPen(kInk);
    for (const auto& [text, at] : labels()) {
        const QRectF box = p.fontMetrics().boundingRect(text);
        p.fillRect(box.translated(at).adjusted(-1, 0, 1, 0), QColor(255, 255, 255, 215));
        p.drawText(at, text);
    }

    if (first_) {
        p.setPen(QPen(kPreview, 2));
        const QPointF at = camera_.toScreen({first_->x, first_->y});
        p.drawLine(at + QPointF(0, -30), at);
    }
    drawAxes(p);
    drawCursor(p);
    drawAlerts(p);
}

// O mesmo ícone da vista 3D, e em que vista se está: no 2D não há barra de coordenadas.
void Canvas::drawAxes(QPainter& p) const {
    const QPointF origin(20, height() - 20);
    p.setPen(QPen(QColor(200, 50, 50), 2));
    draw::arrow(p, origin, origin + QPointF(28, 0));
    p.drawText(origin + QPointF(34, 5), "X");
    p.setPen(QPen(QColor(40, 90, 200), 2));
    draw::arrow(p, origin, origin + QPointF(0, -28));
    p.drawText(origin + QPointF(-4, -34), "Z");
    const QString text = tr("Desenho 2D. Tecle T para a vista 3D.");
    const QPointF at = origin + QPointF(56, 5);
    p.fillRect(QRectF(at + QPointF(-3, -p.fontMetrics().ascent() - 1), QSizeF(p.fontMetrics().horizontalAdvance(text) + 6, p.fontMetrics().height() + 2)), QColor(255, 255, 255, 215));
    p.setPen(QColor(110, 110, 110));
    p.drawText(at, text);
}

void Canvas::drawCursor(QPainter& p) const {
    if (!cursor_) return;
    const auto map = [this](model::Point3 q) { return camera_.toScreen({q.x, q.z}); };
    const auto& pasting = document_->pasting();
    const bool aiming = pasting && pasting->mode != Pasting::Mode::Move && pasting->wantsPoint();
    if (!aiming && (pasting || tool_ == Tool::Select)) return;
    if (!aiming && tool_ != Tool::AddNode && tool_ != Tool::AddElement) {
        const model::Point at = placement(*cursor_);
        const QPointF c = camera_.toScreen({at.x, at.y});
        const bool load = tool_ != Tool::AddSupport && tool_ != Tool::AddHinge;
        if (const auto on = snapped(*cursor_); load && (on.snap == view::Snap::Middle || on.snap == view::Snap::Crossing)) {
            drawSnapMark(p, c, on.snap);
            drawSnapNote(p, c, snapText(document_->model(), on), size());
            return;
        }
        p.setPen(QPen(kPreview, 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(c, 6, 6);
        return;
    }
    std::optional<model::Point3> from;
    if (!aiming && tool_ == Tool::AddElement) from = firstNode_ ? std::optional(document_->model().point3d(*firstNode_)) : firstPoint_;
    const auto at = snapped(*cursor_, from);
    // A barra vai de um nó, ou de um ponto exato de outra barra, a outro.
    if (!aiming && tool_ == Tool::AddElement) {
        if (from) {
            p.setPen(QPen(kPreview, 2, Qt::DashLine));
            p.drawLine(map(*from), at.exact() ? map(at.point) : *cursor_);
        }
        if (!at.exact()) return;
    }
    drawGuides(p, at, map);
    drawSnapMark(p, map(at.point), at.snap);
    drawSnapNote(p, map(at.point), snapText(document_->model(), at), size());
}

namespace {
// Texto em uma faixa branca, quebrando a linha quando a área é estreita.
void drawNote(QPainter& p, const QString& text, double width, double height, bool bottom) {
    const QRect room(0, 0, std::max(100, static_cast<int>(width) - 26), 1000);
    const QRect needed = p.fontMetrics().boundingRect(room, Qt::TextWordWrap, text);
    const double w = needed.width() + 10, h = needed.height() + 4;
    const QRectF box(8, bottom ? height - h - 8 : 8, w, h);
    p.fillRect(box, QColor(255, 255, 255, 235));
    p.setPen(kInk);
    p.drawText(box.adjusted(5, 2, -5, -2), Qt::AlignLeft | Qt::TextWordWrap, text);
}
QString whole(double value) { return QString::number(value, 'f', std::abs(value) < 10 ? 1 : 0).replace('.', ','); }
}

// Situação do detalhamento de uma barra: verde atende, vermelho não, amarelo
// ainda sem cálculo, cinza sem detalhamento.
QColor Canvas::detailColor(int element) const {
    const int detail = document_->model().detailOf(element);
    if (!detail) return {165, 165, 165};
    const auto found = document_->designs().find(detail);
    if (found == document_->designs().end()) return {225, 165, 0};
    return found->second.ok() ? QColor(40, 140, 70) : QColor(200, 30, 30);
}

QList<std::pair<QString, QPointF>> Canvas::detailLabels() const {
    const auto& m = document_->model();
    QList<std::pair<QString, QPointF>> out;
    if (plot_ != Plot::Detailing) return out;
    const auto& results = document_->results();
    for (const auto& [id, detail] : m.details()) {
        double left = 0, right = 0, y = 0;
        bool first = true;
        for (int element : detail.elements) {
            for (int node : {m.elements().at(element).start, m.elements().at(element).end}) {
                const auto at = m.position(node);
                left = first ? at.x : std::min(left, at.x);
                right = first ? at.x : std::max(right, at.x);
                y = at.y;
                first = false;
            }
        }
        const auto& bars = m.details().at(id).elements;
        if (!detailShown(bars)) continue;
        QString text = bars.size() > 3 ? QString::fromStdString(m.elementName(bars.front()) + "…" + m.elementName(bars.back()))
                                       : QString::fromStdString(m.elementNames(bars));
        const auto design = document_->designs().find(id);
        if (design == document_->designs().end()) {
            text += tr(": detalhada (calcule para verificar)");
        } else if (!design->second.ok()) {
            text += tr(": NÃO ATENDE");
        } else {
            text += tr(": momento %1%, cortante %2%")
                        .arg(whole(100 * design->second.momentRatio), whole(100 * design->second.shearRatio));
            // Flecha do pior vão desta viga, com fissuração e fluência se verificada.
            bool full = false;
            double sag = 0;
            if (results)
                for (const auto& span : results->spans)
                    if (span.limit > 0 && m.detailOf(span.elements.front()) == id)
                        sag = std::max(sag, span.deflection / span.limit), full = full || span.elastic > 0;
            if (sag > 0) text += (full ? tr(", flecha %1%") : tr(", flecha %1% (seção bruta)")).arg(whole(100 * sag));
        }
        out.append({text, camera_.toScreen({(left + right) / 2, y}) + QPointF(0, -26)});
    }
    for (const auto& [id, e] : m.elements()) {
        if (!document_->elementShown(id) || m.detailOf(id) || std::abs(m.direction(id).y) > 1e-6) continue;
        out.append({tr("%1: sem detalhamento").arg(QString::fromStdString(m.elementName(id))),
                    (nodeOnScreen(e.start) + nodeOnScreen(e.end)) / 2 + QPointF(0, 30)});
    }
    return out;
}

void Canvas::drawDetailStatus(QPainter& p) const {
    if (plot_ != Plot::Detailing) return;
    p.setFont(font());
    const auto box = [&](const QString& text, QPointF center, const QColor& color) {
        const double w = p.fontMetrics().horizontalAdvance(text) + 10, h = p.fontMetrics().height() + 4;
        const QRectF area(center.x() - w / 2, center.y() - h / 2, w, h);
        p.fillRect(area, QColor(255, 255, 255, 235));
        p.setPen(color);
        p.drawText(area, Qt::AlignCenter, text);
    };
    int detailed = 0, pending = 0;
    for (const auto& [id, e] : document_->model().elements()) {
        if (std::abs(document_->model().direction(id).y) > 1e-6) continue;
        document_->model().detailOf(id) ? ++detailed : ++pending;
    }
    for (const auto& [text, at] : detailLabels()) box(text, at, kInk);
    const QString title = tr("Detalhamento — vigas: %1 barra(s) detalhada(s), %2 sem detalhamento. "
                             "Verde atende, vermelho não atende, cinza falta detalhar (pilares não entram).")
                              .arg(detailed)
                              .arg(pending);
    drawNote(p, title, width(), height(), false);
}

// Vigas detalhadas nos diagramas: área colorida pelo aproveitamento e o limite
// permitido tracejado (dividido por γf, para comparar com o diagrama mostrado).
void Canvas::drawCapacity(QPainter& p, double pixels) const {
    if ((plot_ != Plot::Moment && plot_ != Plot::Shear) || !(pixels > 0)) return;
    const auto& m = document_->model();
    const bool moment = plot_ == Plot::Moment;
    for (const auto& [id, design] : document_->designs()) {
        if (design.stations.empty() || !detailShown(design.elements)) continue;
        const double gamma = document_->designDivisor(m.details().at(id).params.gammaF);
        const auto origin = m.position(m.elements().at(design.elements.front()).start);
        const auto at = [&](double x, double value) {  // momento positivo para baixo
            return camera_.toScreen({origin.x + x, origin.y}) + QPointF(0, (moment ? 1 : -1) * value * pixels);
        };
        p.setPen(Qt::NoPen);
        for (std::size_t i = 1; i < design.stations.size(); ++i) {
            const auto& a = design.stations[i - 1];
            const auto& b = design.stations[i];
            if (b.x - a.x < 1e-9) continue;
            const bool unresisted = moment ? a.momentUnresisted() || b.momentUnresisted()
                                           : a.shearUnresisted() || b.shearUnresisted();
            QColor color = utilizationColor(unresisted ? 2.0
                                            : moment   ? std::max(a.momentRatio(), b.momentRatio())
                                                       : std::max(a.shearRatio(), b.shearRatio()));
            color.setAlpha(170);
            p.setBrush(color);
            // A faixa entre o maior e o menor esforço, sempre ligada à barra.
            const double top[2] = {moment ? a.mdMax : a.vdMax, moment ? b.mdMax : b.vdMax};
            const double low[2] = {moment ? a.mdMin : a.vdMin, moment ? b.mdMin : b.vdMin};
            const auto upper = [&](int k) { return std::max(top[k], 0.0) / gamma; };
            const auto lower = [&](int k) { return std::min(low[k], 0.0) / gamma; };
            p.drawPolygon(QPolygonF{at(a.x, lower(0)), at(a.x, upper(0)), at(b.x, upper(1)), at(b.x, lower(1))});
        }
        p.setBrush(Qt::NoBrush);
        for (const double sign : {1.0, -1.0}) {
            QPainterPath path;
            for (std::size_t i = 0; i < design.stations.size(); ++i) {
                const auto& s = design.stations[i];
                const double limit = moment ? (sign > 0 ? s.mrdPositive : s.mrdNegative) : s.vrd;
                const QPointF point = at(s.x, sign * limit / gamma);
                if (i) path.lineTo(point);
                else path.moveTo(point);
            }
            p.setPen(QPen(kInk, 1.3, Qt::DashLine));
            p.drawPath(path);
        }
    }
}

QList<Canvas::Capacity> Canvas::capacityLabels() const {
    QList<Capacity> out;
    if (plot_ != Plot::Moment && plot_ != Plot::Shear) return out;
    const double pixels = diagram().pixels;
    if (!(pixels > 0)) return out;
    const auto& m = document_->model();
    const bool moment = plot_ == Plot::Moment;
    for (const auto& [id, design] : document_->designs()) {
        if (design.stations.empty() || !detailShown(design.elements)) continue;
        const double gamma = document_->designDivisor(m.details().at(id).params.gammaF);
        const auto origin = m.position(m.elements().at(design.elements.front()).start);
        // Um rótulo no ponto crítico de cada vão: momento positivo, negativo ou cortante.
        std::vector<double> limits{0};
        for (double x : design.supports) limits.push_back(x);
        limits.push_back(design.length);
        double peak = 0;
        const auto acting = [moment](const concrete::Station& s, int sign) {
            return !moment ? std::abs(s.vd) : sign > 0 ? s.mdMax : -s.mdMin;
        };
        for (const auto& s : design.stations)
            peak = std::max(peak, moment ? std::max(s.mdMax, -s.mdMin) : std::abs(s.vd));
        std::vector<std::pair<double, int>> marked;
        for (std::size_t span = 1; span < limits.size(); ++span) {
            if (limits[span] - limits[span - 1] < 1e-6) continue;
            // Sobre um apoio há duas amostras (antes e depois): cada vão usa a sua.
            std::size_t begin = 0, end = 0;
            for (std::size_t i = 0; i < design.stations.size(); ++i) {
                if (design.stations[i].x <= limits[span - 1] + 1e-9) begin = i;
                if (design.stations[i].x < limits[span] - 1e-9) end = i + 1;
            }
            end = std::min(end, design.stations.size() - 1);
            for (const int sign : moment ? std::vector<int>{1, -1} : std::vector<int>{0}) {
                const concrete::Station* worst = nullptr;
                for (std::size_t i = begin; i <= end; ++i) {
                    const auto& s = design.stations[i];
                    if (!worst || acting(s, sign) > acting(*worst, sign)) worst = &s;
                }
                if (!worst) continue;
                const double value = acting(*worst, sign);
                if (value <= 0.03 * peak) continue;
                // O momento sobre o apoio é o mesmo dos dois lados: um rótulo só.
                if (moment && std::any_of(marked.begin(), marked.end(), [&](const auto& o) {
                        return o.second == sign && std::abs(o.first - worst->x) < 0.1;
                    }))
                    continue;
                marked.emplace_back(worst->x, sign);
                const double limit = !moment ? worst->vrd : sign > 0 ? worst->mrdPositive : worst->mrdNegative;
                const double ratio = limit > 0 ? value / limit : 2.0;  // sem armadura: vermelho
                const QString text =
                    limit > 0 ? (moment ? tr("Msd %1 / MRd %2 kN·m (%3%)") : tr("Vsd %1 / VRd %2 kN (%3%)"))
                                    .arg(whole(units::toKilo(value)), whole(units::toKilo(limit)), whole(100 * ratio))
                              : (moment ? tr("Msd %1 kN·m: sem armadura definida")
                                        : tr("Vsd %1 kN: sem estribo definido"))
                                    .arg(whole(units::toKilo(value)));
                // Fora do diagrama e do limite, do lado em que o valor está.
                const double side = moment ? sign : (worst->vd >= 0 ? -1 : 1);
                const QPointF base = camera_.toScreen({origin.x + worst->x, origin.y});
                const double reach = std::min(std::max(value, limit) / gamma * pixels, 2.0 * kDiagramHeight);
                // No apoio, o cortante de cada lado fica voltado para o seu vão.
                const double aside = moment ? 0
                                     : worst->x >= limits[span] - 1e-6     ? -110
                                     : worst->x <= limits[span - 1] + 1e-6 ? 110
                                                                           : 0;
                out.append({text, base + QPointF(aside, side * (reach + 30)), ratio});
            }
        }
    }
    return out;
}

void Canvas::drawCapacityText(QPainter& p) const {
    const auto labels = capacityLabels();
    QFont bold = font();
    bold.setBold(true);
    p.setFont(bold);
    for (const auto& label : showValues_ ? labels : decltype(capacityLabels()){}) {
        const double w = p.fontMetrics().horizontalAdvance(label.text) + 10, h = p.fontMetrics().height() + 4;
        const QRectF box(std::clamp(label.at.x() - w / 2, 2.0, std::max(2.0, width() - w - 2.0)),
                         label.at.y() - h / 2, w, h);
        const QColor color = utilizationColor(label.ratio);
        p.fillRect(box, QColor(255, 255, 255, 240));
        p.setPen(QPen(color, 2));
        p.setBrush(Qt::NoBrush);
        p.drawRect(box);
        p.setPen(kInk);
        p.drawText(box, Qt::AlignCenter, label.text);
    }
    QStringList legend;
    if (!labels.isEmpty())
        legend << tr("Vigas detalhadas, pelo aproveitamento (cor cheia): verde < 60% · verde-amarelado 60–80% · "
                     "amarelo 80–100% · vermelho > 100%. Tracejado: permitido, na escala do diagrama.");
    if (const auto what = stressorOf(plot_); what && !stressShares().empty()) {
        const solver::Intensity intensity(document_->model(), *what);
        legend << tr("Hachurado. ") + stressLegend(intensity, *what, largestStress(intensity));
    }
    if (legend.isEmpty()) return;
    p.setFont(font());
    drawNote(p, legend.join("\n"), width(), height(), true);
}

QColor Canvas::alertColor(Alert type) {
    if (type == Alert::Buckling) return kWrong;                  // vermelho
    if (type == Alert::Stress) return QColor(132, 40, 165);      // roxo
    return QColor(150, 100, 0);                                  // flecha: âmbar escuro
}

std::vector<Canvas::Alert> Canvas::alertsOf(int element) const {
    std::vector<Alert> out;
    if (!showAlerts_ || skeleton_) return out;
    const auto& overload = document_->overload();
    if (overload && std::any_of(overload->bars.begin(), overload->bars.end(),
                                [element](const auto& bar) { return bar.element == element; }))
        out.push_back(Alert::Buckling);
    {
        const auto& stresses = document_->stressWarnings();
        if (std::any_of(stresses.begin(), stresses.end(), [element](const auto& w) { return w.element == element; }))
            out.push_back(Alert::Stress);
        for (const auto& w : document_->deflectionWarnings())
            if (std::find(w.elements.begin(), w.elements.end(), element) != w.elements.end()) {
                out.push_back(Alert::Deflection);
                break;
            }
    }
    return out;
}

QList<Canvas::AlertBox> Canvas::alertBoxes() const {
    if (!showAlerts_ || skeleton_) return {};
    const auto& m = document_->model();
    struct Entry { Alert type; QStringList lines; model::Point at, along; QString bar; };
    QList<Entry> entries;
    const auto middle = [&](int element) { return m.pointOn(element, m.length(element) / 2); };
    const auto name = [&m](int element) { return QString::fromStdString(m.elementName(element)); };
    const auto decimal = [](double value, int places) {
        return QString::number(value, 'f', places).replace('.', ',');
    };
    if (const auto& overload = document_->overload())
        for (const auto& bar : overload->bars)
            if (document_->elementShown(bar.element)) entries.append({Alert::Buckling,
                            {tr("N máximo permitido: %1 kN").arg(decimal(units::toKilo(bar.critical), 1)),
                             tr("N atuante: %1 kN").arg(decimal(units::toKilo(bar.axial), 1))},
                            middle(bar.element), m.direction(bar.element), name(bar.element)});
    if (const auto& results = document_->results()) {
        // Na tensão, só o pior lado de cada barra (tração ou compressão).
        std::map<int, solver::StressWarning> worst;
        for (const auto& w : document_->stressWarnings()) {
            const auto it = worst.find(w.element);
            if (it == worst.end() || w.stress / w.limit > it->second.stress / it->second.limit)
                worst[w.element] = w;
        }
        for (const auto& [id, w] : worst)
            if (document_->elementShown(id)) entries.append({Alert::Stress,
                            {tr("σ máxima permitida: %1 MPa").arg(decimal(units::toMega(w.limit), 1)),
                             tr("σ atuante: %1 MPa (%2)")
                                 .arg(decimal(units::toMega(w.stress), 1), w.tension ? tr("tração") : tr("compressão"))},
                            middle(id), m.direction(id), name(id)});
        for (const auto& w : document_->deflectionWarnings()) {
            if (!detailShown(w.elements)) continue;
            // No meio do vão, que pode ter vários elementos.
            double s = w.length / 2;
            int element = w.elements.front();
            for (int id : w.elements) {
                element = id;
                if (s <= m.length(id)) break;
                s -= m.length(id);
            }
            entries.append({Alert::Deflection,
                            {tr("Flecha máxima permitida: %1 mm").arg(decimal(units::toMilli(w.limit), 1)),
                             tr("Flecha atuante: %1 mm").arg(decimal(units::toMilli(w.deflection), 1))},
                            m.pointOn(element, std::min(s, m.length(element))), m.direction(element),
                            w.elements.size() == 1 ? name(element)
                                                   : name(w.elements.front()) + "–" + name(w.elements.back())});
        }
    }

    QFont bold = font();
    bold.setBold(true);
    const QFontMetricsF metrics(bold);
    QList<AlertBox> out;
    for (const Entry& entry : entries) {
        double width = 0;
        for (qsizetype i = 0; i < entry.lines.size(); ++i)
            width = std::max(width, metrics.horizontalAdvance((i ? QString() : entry.bar + ": ") + entry.lines[i]));
        const QSizeF size(width + 10, 2 * metrics.height() + 4);
        const QPointF at = camera_.toScreen({entry.at.x, entry.at.y});
        const bool upright = std::abs(entry.along.y) > std::abs(entry.along.x);
        // Pilar: à esquerda da barra. Viga: abaixo, depois do nome dela.
        QRectF box(upright ? QPointF(at.x() - 12 - size.width(), at.y() - size.height() / 2)
                           : QPointF(at.x() - size.width() / 2, at.y() + 44),
                   size);
        // Avisos no mesmo lugar são empilhados.
        for (bool moved = true; moved;) {
            moved = false;
            for (const auto& placed : out)
                if (placed.box.intersects(box)) {
                    box.moveTop(placed.box.bottom() + 2);
                    moved = true;
                }
        }
        out.append({entry.type, entry.lines, box, at, entry.bar});
    }
    return out;
}

// Junto a cada barra: o valor permitido e, embaixo, o atuante.
void Canvas::drawAlerts(QPainter& p) const {
    if (plot_ != Plot::Structure) return;
    QFont bold = p.font();
    bold.setBold(true);
    p.setFont(bold);
    const double line = QFontMetricsF(bold).height();
    const auto boxes = alertBoxes();
    // Um traço liga cada caixa à sua barra; as caixas vêm por cima dos traços.
    for (const auto& alert : boxes) {
        const QPointF near(std::clamp(alert.anchor.x(), alert.box.left(), alert.box.right()),
                           std::clamp(alert.anchor.y(), alert.box.top(), alert.box.bottom()));
        p.setPen(QPen(alertColor(alert.type), 1, Qt::DashLine));
        p.drawLine(alert.anchor, near);
    }
    for (const auto& alert : boxes) {
        const QColor color = alertColor(alert.type);
        p.fillRect(alert.box, QColor(255, 255, 255, 240));
        p.setPen(QPen(color, 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawRect(alert.box);
        for (int i = 0; i < alert.lines.size(); ++i)
            p.drawText(QRectF(alert.box.left() + 5, alert.box.top() + 2 + i * line, alert.box.width() - 8, line),
                       Qt::AlignLeft, (i ? QString() : alert.bar + ": ") + alert.lines[i]);
    }
}

QString Canvas::alertBanner(Alert type) const {
    if (!showAlerts_ || skeleton_) return {};
    const auto names = [this](const std::set<int>& ids) {
        return QString::fromStdString(document_->model().elementNames({ids.begin(), ids.end()}));
    };
    std::set<int> ids;
    if (type == Alert::Buckling) {
        const auto& overload = document_->overload();
        if (!overload) return {};
        for (const auto& bar : overload->bars) ids.insert(bar.element);
        return tr("FLAMBAGEM: CARGA ACIMA DA CRÍTICA (%1). A estrutura flamba com %2 × as cargas aplicadas; "
                  "os resultados não valem.")
            .arg(names(ids), QString::number(overload->factor, 'f', 3).replace('.', ','));
    }
    if (type == Alert::Stress) {
        for (const auto& w : document_->stressWarnings()) ids.insert(w.element);
        return ids.empty() ? QString() : tr("TENSÃO ACIMA DA RESISTÊNCIA DO MATERIAL (%1).").arg(names(ids));
    }
    for (const auto& w : document_->deflectionWarnings()) ids.insert(w.elements.begin(), w.elements.end());
    if (ids.empty()) return {};
    // Terças de aço têm limite próprio.
    const auto& all = document_->deflectionWarnings();
    const double ratio = document_->analysisOptions().deflectionRatio;
    if (std::any_of(all.begin(), all.end(), [&](const auto& w) { return !w.cantilever && w.limit > w.length / ratio * 1.001; }))
        return tr("FLECHA ACIMA DO LIMITE (%1).").arg(names(ids));
    return tr("FLECHA ACIMA DO LIMITE L/%1 (%2).")
        .arg(QString::number(document_->analysisOptions().deflectionRatio, 'g', 6).replace('.', ','), names(ids));
}

// Cinco faixas do azul (pouco solicitada) ao vermelho (a mais solicitada).
QColor Canvas::stressColor(double share) {
    if (share < 0.2) return {70, 110, 210};
    if (share < 0.4) return {0, 165, 190};
    if (share < 0.6) return {75, 170, 60};
    if (share < 0.8) return {240, 165, 0};
    return {215, 35, 35};
}

QString Canvas::stressLegend(const solver::Intensity& intensity, solver::Stressor what, double largest) {
    const auto value = [](double v) { return QString::number(v, 'f', 1).replace('.', ','); };
    const bool force = !intensity.isStress();
    const QString name = what == solver::Stressor::Shear     ? tr("cortante")
                         : what == solver::Stressor::Moment  ? tr("flexão")
                         : what == solver::Stressor::Torsion ? tr("torção")
                                                             : tr("força normal");
    const QString top = force ? value(units::toKilo(largest)) +
                                    (what == solver::Stressor::Moment || what == solver::Stressor::Torsion ? " kN·m"
                                                                                                          : " kN")
                              : value(units::toMega(largest)) + " MPa";
    return (force ? tr("Cores: %1 em cada barra comparada com a maior da estrutura (100% = %2).")
                  : tr("Cores: tensão de %1 em cada barra comparada com a maior da estrutura (100% = %2)."))
               .arg(name, top) +
           tr(" Azul < 20% · ciano 20–40% · verde 40–60% · laranja 60–80% · vermelho > 80%. "
              "É comparação, não verificação.");
}

double Canvas::largestStress(const solver::Intensity& intensity) const {
    const auto& r = document_->results();
    double largest = 0;
    for (const auto& piece : r->pieces)
        for (int i = 0; i <= 32; ++i) {
            const double s = piece.s0 + (piece.s1 - piece.s0) * i / 32;
            largest = std::max(largest, intensity.of(piece.element, piece.value(quantityOf(plot_), s)));
        }
    return largest;
}

bool Canvas::stressStyled(int element) const {
    // Viga detalhada já é colorida pelo aproveitamento real nos diagramas DEC e DMF.
    if (plot_ == Plot::Axial) return true;
    const int detail = document_->model().detailOf(element);
    if (!detail) return true;
    const auto found = document_->designs().find(detail);
    return found == document_->designs().end() || found->second.stations.empty();
}

std::map<int, double> Canvas::stressShares() const {
    std::map<int, double> out;
    const auto what = stressorOf(plot_);
    if (!what || !document_->results() || document_->shownEnvelope()) return out;
    const solver::Intensity intensity(document_->model(), *what);
    const double largest = largestStress(intensity);
    if (!(largest > 1e-6)) return out;
    for (const auto& piece : document_->results()->pieces) {
        if (!stressStyled(piece.element)) continue;
        for (int i = 0; i <= 32; ++i) {
            const double s = piece.s0 + (piece.s1 - piece.s0) * i / 32;
            const double share = intensity.of(piece.element, piece.value(quantityOf(plot_), s)) / largest;
            out[piece.element] = std::max(out[piece.element], share);
        }
    }
    return out;
}

// Área do diagrama hachurada com a cor da faixa de cada ponto; a hachura a
// distingue do aproveitamento (cor cheia) das vigas detalhadas.
void Canvas::drawStress(QPainter& p, double pixels) const {
    const auto what = stressorOf(plot_);
    if (!what || !(pixels > 0) || !document_->results() || document_->shownEnvelope()) return;
    const solver::Intensity intensity(document_->model(), *what);
    const double largest = largestStress(intensity);
    if (!(largest > 1e-6)) return;
    const double direction = plot_ == Plot::Moment ? -1 : 1;
    const auto quantity = quantityOf(plot_);
    p.save();
    p.setPen(Qt::NoPen);
    for (const auto& piece : document_->results()->pieces) {
        if (!stressStyled(piece.element) || !document_->elementShown(piece.element)) continue;
        const QPointF normal(-piece.cy, -piece.cx);
        const auto base = [&](double s) {
            return camera_.toScreen({piece.ox + piece.cx * s, piece.oy + piece.cy * s});
        };
        for (int i = 0; i < 32; ++i) {
            const double a = piece.s0 + (piece.s1 - piece.s0) * i / 32;
            const double b = piece.s0 + (piece.s1 - piece.s0) * (i + 1) / 32;
            const double va = piece.value(quantity, a), vb = piece.value(quantity, b);
            const double share = intensity.of(piece.element, piece.value(quantity, (a + b) / 2)) / largest;
            QColor fill = stressColor(share);
            const QPolygonF shape{base(a), base(a) + normal * (direction * va * pixels),
                                  base(b) + normal * (direction * vb * pixels), base(b)};
            fill.setAlpha(85);
            p.setBrush(fill);
            p.drawPolygon(shape);
            fill.setAlpha(230);
            p.setBrush(QBrush(fill, Qt::BDiagPattern));
            p.drawPolygon(shape);
        }
    }
    p.restore();
}

void Canvas::setShowReactions(bool show) {
    showReactions_ = show;
    update();
}

void Canvas::resizeEvent(QResizeEvent*) {
    // Uma faixa de aviso que aparece encolhe o desenho: reenquadra se ninguém mexeu na vista.
    if (fitted_) fitToModel();
    else camera_.setViewport(size());
}

void Canvas::pointPaste(QPointF screen) {
    const auto map = [this](model::Point3 q) { return camera_.toScreen({q.x, q.z}); };
    const auto on = snapped(screen);
    if (document_->pasting()->mode != Pasting::Mode::Move) return aim(*document_, on, screen, map, {0, 1, 0});
    std::optional<model::Point3> target;
    if (on.exact()) target = on.point;
    const model::Point grid = gridPoint(screen);
    const double spacing = document_->snap().enabled ? document_->snap().spacing : 0;
    // O desenho 2D é o plano Y = 0: o ponto livre fica na profundidade do original.
    const model::Point3 base = document_->pasted()->base();
    const auto offset = pointedOffset(*document_->pasting(), base, screen, map, target,
                                      model::Point3{grid.x, base.y, grid.y}, spacing);
    document_->editPaste([&](Pasting& p) { p.pointed = {offset.x, 0, offset.z}; });
}

void Canvas::selectWindow(QPointF from, QPointF to, bool additive) {
    const auto& m = document_->model();
    const QRectF box = QRectF(from, to).normalized();
    const bool crossing = to.x() < from.x();
    QSet<int> nodes, elements, loads, supports;
    if (additive) {
        nodes = document_->selectedNodes();
        elements = document_->selectedElements();
        loads = document_->selectedLoads();
        supports = document_->selectedSupports();
    }
    for (const auto& [id, e] : m.elements()) {
        if (!document_->elementShown(id)) continue;
        const QPointF a = nodeOnScreen(e.start), b = nodeOnScreen(e.end);
        if (crossing ? segmentTouches(box, a, b) : box.contains(a) && box.contains(b)) elements.insert(id);
    }
    if (plot_ == Plot::Structure) {
        for (const auto& [id, n] : m.nodes())
            if (document_->nodeShown(id) && box.contains(nodeOnScreen(id))) {
                nodes.insert(id);
                if (m.supports().count(id)) supports.insert(id);
            }
        for (const auto& shape : skeleton_ ? QList<LoadShape>{} : shownLoads(*document_, camera_)) {
            const QRectF area = shape.outline.boundingRect();
            if (crossing ? box.intersects(area) : box.contains(area)) loads.insert(shape.id);
        }
    }
    document_->select(nodes, elements, loads, supports);
}

void Canvas::mousePressEvent(QMouseEvent* event) {
    const QPointF pos = event->position();
    if (document_->pasting() && event->button() == Qt::LeftButton) {
        pointPaste(pos);
        document_->clickPaste();
        update();
        return;
    }
    if (event->button() == Qt::MiddleButton || event->button() == Qt::RightButton) {
        panFrom_ = pos;
        return;
    }
    if (event->button() == Qt::LeftButton && plot_ == Plot::Detailing) {
        // Um clique escolhe a viga detalhada inteira; Shift junta barras.
        const auto element = elementUnder(pos, 2 * view::kElementRadiusPx);
        QSet<int> chosen = event->modifiers() & Qt::ShiftModifier ? document_->selectedElements() : QSet<int>{};
        if (element) {
            const int detail = document_->model().detailOf(*element);
            if (detail)
                for (int id : document_->model().details().at(detail).elements) chosen.insert(id);
            else
                chosen.insert(*element);
        }
        document_->select({}, chosen);
        if (!element) windowFrom_ = pos;
        return;
    }
    if (event->button() != Qt::LeftButton || plot_ != Plot::Structure) return;
    const auto& m = document_->model();
    const auto node = nodeUnder(pos);

    const bool needsNode = tool_ == Tool::AddSupport || tool_ == Tool::AddHinge;
    if (needsNode && !node) {
        emit document_->message(tr("Clique em um nó existente."));
    } else if (tool_ == Tool::AddNode) {
        // Perto de uma barra, o nó cai exatamente sobre ela (e a divide).
        const auto at = snapped(pos).point;
        document_->addNode(at.x, at.z);
    } else if (tool_ == Tool::AddElement) {
        const auto from = firstNode_ ? std::optional(m.point3d(*firstNode_)) : firstPoint_;
        const auto at = snapped(pos, from);
        if (!node && !at.exact()) {
            emit document_->message(tr("Clique em um nó existente, ou no meio, na interseção ou na perpendicular de uma barra."));
        } else if (!from) {
            if (node) firstNode_ = node;
            else firstPoint_ = at.point;
        } else {
            if (node && firstNode_) document_->addElement(*firstNode_, *node);
            else document_->addBar(*from, node ? m.point3d(*node) : at.point);
            firstNode_.reset();
            firstPoint_.reset();
        }
    } else if (tool_ == Tool::AddSupport) {
        document_->setSupport({*node}, supportType);
    } else if (tool_ == Tool::AddHinge) {
        document_->setHinge({*node}, !m.hinges().count(*node));
    } else if (tool_ != Tool::Select) {
        const model::Point at = placement(pos);
        if (!loadValue) {
            emit document_->message(tr("Informe na barra um valor de carga maior que zero."));
        } else if (tool_ == Tool::AddDistributed && !first_) {
            first_ = at;
            emit document_->message(tr("Início marcado. Clique no fim da carga."));
        } else {
            model::Load load{0, tool_ == Tool::AddForce    ? model::LoadType::PointForce
                                : tool_ == Tool::AddMoment ? model::LoadType::PointMoment
                                                           : model::LoadType::Distributed,
                             *loadValue};
            load.direction = loadDirection;
            load.action = loadAction;
            if (tool_ == Tool::AddMoment) load.axis = loadAxis;
            if (tool_ == Tool::AddDistributed) {
                load.valueEnd = loadValueEnd;
                document_->addLoad(load, *first_, at);
                first_.reset();
            } else {
                document_->addLoad(load, at, at);
            }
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
        for (const auto& shape : skeleton_ ? QList<LoadShape>{} : shownLoads(*document_, camera_))
            if (shape.outline.containsPoint(pos, Qt::OddEvenFill)) load = shape.id;
        for (const auto& [id, s] : m.supports())
            if (document_->nodeShown(id) && supportArea(nodeOnScreen(id), s, m.supportFacing(id)).contains(pos)) support = id;
        if (node) toggle(nodes, *node);
        else if (load) toggle(loads, *load);
        else if (support) toggle(supports, *support);
        else if (const auto element = elementUnder(pos)) toggle(elements, *element);
        else {
            for (const auto& [id, f] : m.footings())
                if (!skeleton_ && document_->footingShown(f) && footingArea(f).contains(pos)) {
                    auto chosen = additive ? document_->selectedFootings() : QSet<int>{};
                    toggle(chosen, id);
                    document_->selectFootings(chosen);
                    update();
                    return;
                }
            windowFrom_ = pos;  // no vazio: arrastar abre a janela
        }
        document_->select(nodes, elements, loads, supports);
    }
    update();
}

void Canvas::mouseMoveEvent(QMouseEvent* event) {
    const QPointF pos = event->position();
    if (panFrom_) {
        camera_.pan(pos - *panFrom_);
        fitted_ = false;
        panFrom_ = pos;
    }
    cursor_ = pos;
    if (windowFrom_ && (event->buttons() & Qt::LeftButton) &&
        std::hypot(pos.x() - windowFrom_->x(), pos.y() - windowFrom_->y()) > 4)
        windowing_ = true;
    if (document_->pasting()) pointPaste(pos);
    const QPointF world = camera_.toWorld(pos);
    const bool aiming = document_->pasting() && document_->pasting()->wantsPoint();
    const model::Point3 at = tool_ == Tool::AddNode || aiming ? snapped(pos).point : model::Point3{world.x(), 0, world.y()};
    emit cursorMoved(at.x, at.z);
    update();
}

void Canvas::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::MiddleButton || event->button() == Qt::RightButton) panFrom_.reset();
    if (event->button() == Qt::LeftButton) {
        if (windowing_ && windowFrom_)
            selectWindow(*windowFrom_, event->position(), event->modifiers() & Qt::ShiftModifier);
        windowFrom_.reset();
        windowing_ = false;
        update();
    }
}

void Canvas::wheelEvent(QWheelEvent* event) {
    camera_.zoomAt(event->position(), std::pow(1.2, event->angleDelta().y() / 120.0));
    fitted_ = false;
    update();
    event->accept();
}

bool Canvas::event(QEvent* event) {
    // Durante a colagem, os números são da distância, e não os atalhos das vistas.
    if (event->type() == QEvent::ShortcutOverride && document_->pasting()) {
        const auto* key = static_cast<QKeyEvent*>(event);
        const int k = key->key();
        const bool number = (k >= Qt::Key_0 && k <= Qt::Key_9) || k == Qt::Key_Minus || k == Qt::Key_Comma || k == Qt::Key_Period;
        if (number && !(key->modifiers() & (Qt::ControlModifier | Qt::AltModifier))) {
            event->accept();
            return true;
        }
    }
    return QWidget::event(event);
}

void Canvas::keyPressEvent(QKeyEvent* event) {
    if (document_->pasting()) {
        const int key = event->key();
        using Axis = Pasting::Axis;
        const auto toggle = [this](Axis axis) {
            document_->editPaste([axis](Pasting& p) { p.axis = p.axis == axis ? Axis::Auto : axis; });
            if (cursor_) pointPaste(*cursor_);
        };
        if (key == Qt::Key_Escape) document_->cancelPaste();
        else if (key == Qt::Key_Return || key == Qt::Key_Enter) document_->confirmPaste();
        else if (const QString text = event->text(); !text.isEmpty() && (text.front().isDigit() || text == "-" || text == "," || text == "."))
            emit pasteTyped(text);
        else if (document_->pasting()->mode == Pasting::Mode::Turn) QWidget::keyPressEvent(event);  // só há um giro no plano
        else if (key == Qt::Key_X) toggle(Axis::X);
        else if (key == Qt::Key_Y || key == Qt::Key_Z) toggle(Axis::Z);  // no 2D, a vertical
        else QWidget::keyPressEvent(event);
        update();
        return;
    }
    if (event->key() == Qt::Key_Escape) {
        firstNode_.reset();
        firstPoint_.reset();
        first_.reset();
        document_->clearSelection();
        update();
    } else {
        QWidget::keyPressEvent(event);
    }
}
}
