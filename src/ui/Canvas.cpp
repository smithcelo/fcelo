#include "ui/Canvas.h"

#include "core/units/Number.h"
#include "visualization/Symbols.h"
#include "visualization/HitTester.h"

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
}

void Canvas::setTool(Tool tool) {
    tool_ = tool;
    firstNode_.reset();
    first_.reset();
    setCursor(tool == Tool::Select ? Qt::ArrowCursor : Qt::CrossCursor);
    update();
}

void Canvas::setPlot(Plot plot) {
    if (plot != Plot::Structure) {
        document_->clearSelection();  // nada invisível pode ficar selecionado
        firstNode_.reset();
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
    return layoutDiagram(*document_->results(), plot_, camera_, diagramScale_, QFontMetricsF(font()), bucklingMode_);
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
    if (grid.enabled) return out;
    // Sem snap, ainda alinha com o eixo e com os nós: evita barras quase horizontais.
    const double reach = view::kNodeRadiusPx / camera_.scale();
    if (std::abs(out.y) <= reach) out.y = 0;
    for (const auto& [id, n] : document_->model().nodes()) {
        if (std::abs(world.y() - n.y) <= reach) out.y = n.y;
        if (std::abs(world.x() - n.x) <= reach / 2) out.x = n.x;
    }
    return out;
}

model::Point Canvas::placement(QPointF screen) const {
    const auto& m = document_->model();
    // Cargas "grudam" no nó com folga, para não ficarem um pouco fora dele.
    if (const auto node = view::nodeAt(m, camera_, screen, 14)) return m.position(*node);
    const auto element = view::elementAt(m, camera_, screen, 2 * view::kElementRadiusPx);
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

QPointF Canvas::nodeOnScreen(int node) const {
    const model::Point at = document_->model().position(node);
    return camera_.toScreen({at.x, at.y});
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
        const bool leftSymbol = s.ux && !s.uy && m.supportFacing(id) == model::Facing::Left;
        out.append({QString("N%1").arg(id),
                    nodeOnScreen(id) + (leftSymbol               ? QPointF(8, 24)
                                        : s == model::Support{} ? QPointF(-24, 18)
                                                                : QPointF(-37, 18))});
    }
    for (const auto& [id, e] : m.elements()) {
        const auto t = m.direction(id);
        const QPointF middle = (nodeOnScreen(e.start) + nodeOnScreen(e.end)) / 2;
        out.append({QString("E%1").arg(id), middle - QPointF(-t.y, -t.x) * 34 + QPointF(-8, 0)});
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
        if (diagramLayout.filled) p.fillPath(diagramLayout.area, fill);
        p.strokePath(diagramLayout.area, QPen(diagramColor(plot_), diagramLayout.filled ? 1.6 : 2.4));
    }
    const bool faded = plot_ == Plot::Deformed || plot_ == Plot::Buckling;  // a original fica ao fundo
    for (const auto& [id, e] : m.elements()) {
        const bool selected = document_->selectedElements().contains(id);
        const auto alerts = alertsOf(id);
        const QColor color = selected ? kSelected : !alerts.empty() ? alertColor(alerts.front()) : faded ? kAxis : kInk;
        const int width = !alerts.empty() ? 8 : selected ? 6 : 4;
        p.setPen(QPen(color, width, Qt::SolidLine, Qt::FlatCap));
        p.drawLine(nodeOnScreen(e.start), nodeOnScreen(e.end));
        // Mais de um problema na mesma barra: tracejado com a cor dos outros.
        for (std::size_t i = 1; i < alerts.size(); ++i) {
            QPen dashes(alertColor(alerts[i]), width, Qt::CustomDashLine, Qt::FlatCap);
            const double count = static_cast<double>(alerts.size());
            dashes.setDashPattern({2, 2 * (count - 1)});
            dashes.setDashOffset(-2.0 * static_cast<double>(i));
            p.setPen(dashes);
            p.drawLine(nodeOnScreen(e.start), nodeOnScreen(e.end));
        }
    }
    for (const auto& [id, e] : m.elements()) {
        const QPointF along = nodeOnScreen(e.end) - nodeOnScreen(e.start);
        drawReleases(p, nodeOnScreen(e.start), along, e.releaseStart);
        drawReleases(p, nodeOnScreen(e.end), -along, e.releaseEnd);
        if (e.springStart > 0) drawSpring(p, nodeOnScreen(e.start), along);
        if (e.springEnd > 0) drawSpring(p, nodeOnScreen(e.end), -along);
    }
    for (const auto& [id, s] : m.supports()) {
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
        p.drawEllipse(nodeOnScreen(id), 5, 5);
        if (m.hinges().count(id)) {
            drawHinge(p, nodeOnScreen(id));
            if (selected) {
                p.setPen(QPen(kSelected, 2));
                p.drawEllipse(nodeOnScreen(id), 11, 11);
            }
        }
    }
    if (const auto& results = document_->results(); results && editing && showReactions_) {
        for (const auto& r : results->reactions) {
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
        for (const auto& label : diagramLayout.labels) {  // ordenadas nos pontos com valor
            p.setPen(QPen(color, 0.8));
            p.drawLine(label.base, label.point);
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
    if (cursor_ && tool_ != Tool::Select && tool_ != Tool::AddElement) {
        const model::Point at = tool_ == Tool::AddNode ? gridPoint(*cursor_) : placement(*cursor_);
        p.setPen(QPen(kPreview, 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(camera_.toScreen({at.x, at.y}), 6, 6);
    }
    drawAlerts(p);
}

QColor Canvas::alertColor(Alert type) {
    if (type == Alert::Buckling) return kWrong;                  // vermelho
    if (type == Alert::Stress) return QColor(132, 40, 165);      // roxo
    return QColor(150, 100, 0);                                  // flecha: âmbar escuro
}

std::vector<Canvas::Alert> Canvas::alertsOf(int element) const {
    std::vector<Alert> out;
    const auto& overload = document_->overload();
    if (overload && std::any_of(overload->bars.begin(), overload->bars.end(),
                                [element](const auto& bar) { return bar.element == element; }))
        out.push_back(Alert::Buckling);
    if (const auto& results = document_->results()) {
        if (std::any_of(results->stressWarnings.begin(), results->stressWarnings.end(),
                        [element](const auto& w) { return w.element == element; }))
            out.push_back(Alert::Stress);
        for (const auto& w : results->deflectionWarnings)
            if (std::find(w.elements.begin(), w.elements.end(), element) != w.elements.end()) {
                out.push_back(Alert::Deflection);
                break;
            }
    }
    return out;
}

QList<Canvas::AlertBox> Canvas::alertBoxes() const {
    const auto& m = document_->model();
    struct Entry { Alert type; QStringList lines; model::Point at, along; QString bar; };
    QList<Entry> entries;
    const auto middle = [&](int element) { return m.pointOn(element, m.length(element) / 2); };
    const auto name = [](int element) { return QString("E%1").arg(element); };
    const auto decimal = [](double value, int places) {
        return QString::number(value, 'f', places).replace('.', ',');
    };
    if (const auto& overload = document_->overload())
        for (const auto& bar : overload->bars)
            entries.append({Alert::Buckling,
                            {tr("N máximo permitido: %1 kN").arg(decimal(units::toKilo(bar.critical), 1)),
                             tr("N atuante: %1 kN").arg(decimal(units::toKilo(bar.axial), 1))},
                            middle(bar.element), m.direction(bar.element), name(bar.element)});
    if (const auto& results = document_->results()) {
        // Na tensão, só o pior lado de cada barra (tração ou compressão).
        std::map<int, solver::StressWarning> worst;
        for (const auto& w : results->stressWarnings) {
            const auto it = worst.find(w.element);
            if (it == worst.end() || w.stress / w.limit > it->second.stress / it->second.limit)
                worst[w.element] = w;
        }
        for (const auto& [id, w] : worst)
            entries.append({Alert::Stress,
                            {tr("σ máxima permitida: %1 MPa").arg(decimal(units::toMega(w.limit), 1)),
                             tr("σ atuante: %1 MPa (%2)")
                                 .arg(decimal(units::toMega(w.stress), 1), w.tension ? tr("tração") : tr("compressão"))},
                            middle(id), m.direction(id), name(id)});
        for (const auto& w : results->deflectionWarnings) {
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
    const auto names = [](std::set<int> ids) {
        QStringList out;
        for (int id : ids) out << QString("E%1").arg(id);
        return out.join(", ");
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
    const auto& results = document_->results();
    if (!results) return {};
    if (type == Alert::Stress) {
        for (const auto& w : results->stressWarnings) ids.insert(w.element);
        return ids.empty() ? QString() : tr("TENSÃO ACIMA DA RESISTÊNCIA DO MATERIAL (%1).").arg(names(ids));
    }
    for (const auto& w : results->deflectionWarnings) ids.insert(w.elements.begin(), w.elements.end());
    if (ids.empty()) return {};
    return tr("FLECHA ACIMA DO LIMITE L/%1 (%2).")
        .arg(QString::number(document_->analysisOptions().deflectionRatio, 'g', 6).replace('.', ','), names(ids));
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
        // Perto de uma barra, o nó cai exatamente sobre ela (e a divide).
        const model::Point at = view::elementAt(m, camera_, pos) ? placement(pos) : gridPoint(pos);
        document_->addNode(at.x, at.y);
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
        for (const auto& shape : loadShapes(m, camera_))
            if (shape.outline.containsPoint(pos, Qt::OddEvenFill)) load = shape.id;
        for (const auto& [id, s] : m.supports())
            if (supportArea(nodeOnScreen(id), s, m.supportFacing(id)).contains(pos)) support = id;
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
        fitted_ = false;
        panFrom_ = pos;
    }
    cursor_ = pos;
    const QPointF world = camera_.toWorld(pos);
    const model::Point at = tool_ == Tool::AddNode ? gridPoint(pos) : model::Point{world.x(), world.y()};
    emit cursorMoved(at.x, at.y);
    update();
}

void Canvas::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::MiddleButton || event->button() == Qt::RightButton) panFrom_.reset();
}

void Canvas::wheelEvent(QWheelEvent* event) {
    camera_.zoomAt(event->position(), std::pow(1.2, event->angleDelta().y() / 120.0));
    fitted_ = false;
    update();
    event->accept();
}

void Canvas::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        firstNode_.reset();
        first_.reset();
        document_->clearSelection();
        update();
    } else {
        QWidget::keyPressEvent(event);
    }
}
}
