#include "ui/Canvas3D.h"

#include "ui/DetailViews.h"
#include "ui/PasteTool.h"
#include "ui/SnapMark.h"

#include <QScopeGuard>

#include "core/solver/Spatial.h"
#include "core/units/Number.h"
#include "ui/Canvas3DDraw.h"
#include "ui/SlabBearing.h"
#include "visualization/Symbols.h"

#include <QElapsedTimer>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QTimer>
#include <QWheelEvent>
#include <algorithm>
#include <set>
#include <cmath>
#include <utility>
#include <numbers>

namespace viga::ui {
namespace {
constexpr double kElementPx = 7;
constexpr double kAlignPx = 6;  // folga para alinhar com um nó
using model::Point3;
using view::Camera3D;
using draw::arrow;
using draw::decimal;
using draw::distanceToSegment;
const QColor kInk(35, 40, 50), kSelected(230, 126, 34), kAccent(41, 98, 200), kGrid(226, 229, 234);
const QColor kSnap(0, 150, 90);
const QColor kAxisX(200, 50, 50), kAxisY(40, 150, 70), kAxisZ(40, 90, 200);

double radians(double degrees) { return degrees * Camera3D::kPi / 180; }
double degrees(double radians) { return radians * 180 / Camera3D::kPi; }
}

Canvas3D::Canvas3D(Document* document, QWidget* parent) : QWidget(parent), document_(document) {
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(300, 220);
    locks_[Z] = 0;
    connect(document_, &Document::selectionChanged, this, [this] { relooked(); });
    connect(document_, &Document::pasteChanged, this, [this] { update(); });
    connect(document_, &Document::snapChanged, this, [this] {
        update();
        emit stateChanged();
    });
    connect(document_, &Document::resultsChanged, this, [this] { redraw(); });
    connect(document_, &Document::visibilityChanged, this, [this] { redraw(); });
    connect(document_, &Document::changed, this, [this] {
        // Desfazer a última barra encerra o desenho encadeado.
        if (start_ && last_ && *start_ == *last_ && !document_->model().nodeAtPoint(*start_)) start_.reset();
        this->changed();
    });
}

void Canvas3D::redraw() {
    dataStale_ = looksStale_ = true;
    moved();
}

void Canvas3D::relooked() {
    looksStale_ = true;
    moved();
}

void Canvas3D::moved() {
    sceneStale_ = true;
    update();
}

void Canvas3D::changeEvent(QEvent* event) {
    if (event->type() == QEvent::FontChange || event->type() == QEvent::PaletteChange) sceneStale_ = true;
    QWidget::changeEvent(event);
}

void Canvas3D::changed() {
    redraw();
    emit stateChanged();
}

void Canvas3D::reset() {
    locks_ = {};
    once_ = {};
    locks_[Z] = 0;
    automaticZ_ = true;
    relative_ = false;
    start_.reset();
    last_.reset();
    cursor_.reset();
    show_ = Show::All;
    level_ = 0;
    isolatedNodes_.clear();
    isolatedElements_.clear();
    camera_ = {};
    camera_.setViewport(size());
    fit();
    setDiagrams(0);
    showDeformed_ = true;
}

void Canvas3D::setTool(Canvas::Tool tool) {
    if (tool_ == tool) return;
    tool_ = tool;
    start_.reset();
    path_.clear();
    setCursor(tool == Canvas::Tool::Select ? Qt::ArrowCursor : Qt::CrossCursor);
    changed();
}

model::Point3 Canvas3D::reference() const {
    if (start_) return *start_;
    return last_.value_or(Point3{});
}

view::Locks Canvas3D::absoluteLocks() const {
    const Point3 base = relative_ ? reference() : Point3{};
    view::Locks out;
    if (locks_[X]) out.x = base.x + *locks_[X];
    if (locks_[Y]) out.y = base.y + *locks_[Y];
    if (locks_[Z]) out.z = base.z + *locks_[Z];
    // Comprimento e ângulos só existem enquanto há uma barra sendo desenhada.
    if (start_) {
        out.length = locks_[Length];
        if (locks_[Angle]) out.azimuth = radians(*locks_[Angle]);
        if (locks_[Slope]) out.inclination = radians(*locks_[Slope]);
    }
    return out;
}

void Canvas3D::setLock(Field field, std::optional<double> value, bool keep) {
    if (value && field == Length && !(*value > 0)) return;
    if (value && field == Slope && std::abs(*value) > 90) return;
    locks_[field] = value;
    once_[field] = value && !keep;
    if (field == Z) automaticZ_ = false;
    // Quem pede uma barra subindo não quer continuar preso ao plano Z = 0 inicial.
    if (field == Slope && value && *value != 0 && automaticZ_) {
        locks_[Z].reset();
        automaticZ_ = false;
    }
    changed();
}

// O Z inicial segue o último ponto: quem começa numa barra a 3 m continua a 3 m.
void Canvas3D::follow(Point3 at) {
    if (automaticZ_ && locks_[Z] && !relative_) locks_[Z] = at.z;
}

void Canvas3D::releaseTyped() {
    for (int i = 0; i < kFields; ++i)
        if (once_[i]) locks_[i].reset(), once_[i] = false;
}

void Canvas3D::toggleLock(Field field) {
    if (locks_[field]) {
        setLock(field, std::nullopt);
        return;
    }
    auto value = shown(field);
    // Sem o mouse sobre o desenho, a coordenada trava no plano de trabalho.
    if (!value && field <= Z) {
        const Point3 at = through() - (relative_ ? reference() : Point3{});
        value = field == X ? at.x : field == Y ? at.y : at.z;
    }
    if (value) setLock(field, std::round(*value * 1e4) / 1e4);
}

void Canvas3D::setRelative(bool on) {
    if (relative_ == on) return;
    // Os valores travados continuam apontando para o mesmo lugar.
    const Point3 base = reference();
    const double sign = on ? -1 : 1;
    if (locks_[X]) *locks_[X] += sign * base.x;
    if (locks_[Y]) *locks_[Y] += sign * base.y;
    if (locks_[Z]) *locks_[Z] += sign * base.z;
    relative_ = on;
    changed();
}

model::Point3 Canvas3D::through() const {
    Point3 p = start_.value_or(camera_.target());
    const auto locks = absoluteLocks();
    if (locks.z) p.z = *locks.z;
    else if (!start_) p.z = show_ == Show::Plan ? level_ : 0;
    return p;
}

view::SnapView Canvas3D::snapView() const {
    return {[this](Point3 p) { return camera_.toScreen(p); }, [this](int id) { return visibleElement(id); },
            [this](int id) { return visibleNode(id); }, {}};
}

std::optional<view::Placed> Canvas3D::onBar(QPointF screen, const view::Locks& locks, bool anywhere) const {
    const auto& m = document_->model();
    const std::optional<Point3> ref = start_;
    const auto& snap = document_->snap();
    const auto& choice = document_->snapChoice();
    // Os pontos exatos primeiro: meio, interseção, perpendicular.
    auto look = snapView();
    look.accepts = [&](Point3 p) { return view::satisfies(p, locks, ref); };
    if (const auto on = view::snapOnBars(m, look, screen, kNodePx, choice, ref)) {
        view::Placed out;
        out.point = on->point, out.element = on->bar, out.other = on->other, out.snap = on->kind;
        return out;
    }
    std::optional<view::Placed> best;
    double radius = kElementPx;
    // Na planta, o centro do pilar que atravessa a cota também captura.
    if (choice.has(view::Snap::Centre))
        for (const auto& [id, at] : columnMarks()) {
            const QPointF off = camera_.toScreen(at) - screen;
            const double distance = std::hypot(off.x(), off.y());
            if (distance <= std::max(radius, kNodePx) && view::satisfies(at, locks, ref)) {
                best = view::Placed{at, true, {}, 0, id}, radius = distance;
                best->snap = view::Snap::Centre;
            }
        }
    if (best || (!anywhere && !choice.has(view::Snap::OnBar))) return best;
    for (const auto& [id, e] : m.elements()) {
        if (!visibleElement(id)) continue;
        const Point3 a = m.point3d(e.start), b = m.point3d(e.end), d = b - a;
        double t = 0;
        std::optional<double> forced;
        bool excluded = false;
        const std::optional<double> fixed[3] = {locks.x, locks.y, locks.z};
        const double from[3] = {a.x, a.y, a.z}, step[3] = {d.x, d.y, d.z};
        for (int i = 0; i < 3; ++i) {
            if (!fixed[i]) continue;
            if (std::abs(step[i]) > model::kCoincidence) forced = (*fixed[i] - from[i]) / step[i];
            else if (std::abs(from[i] - *fixed[i]) > model::kCoincidence) excluded = true;
        }
        if (excluded) continue;
        double near = 0;  // onde o ponteiro toca a barra
        if (forced) {
            t = near = *forced;
        } else {
            distanceToSegment(screen, camera_.toScreen(a), camera_.toScreen(b), &near);
            t = near;
            // Ao longo da barra, o ponto segue a grade; se ela só cai nas pontas
            // (barra curta), vale o ponto clicado.
            const double length = m.length(id);
            if (snap.enabled) {
                const double onGrid = std::round(t * length / snap.spacing) * snap.spacing / length;
                if (onGrid > 0 && onGrid < 1) t = onGrid;
            }
        }
        if (t <= 0 || t >= 1) continue;
        const Point3 p = a + d * t;
        if (!view::satisfies(p, locks, ref)) continue;
        // A captura é pela distância até a barra, não até o ponto da grade.
        const QPointF off = camera_.toScreen(a + d * near) - screen;
        const double distance = std::hypot(off.x(), off.y());
        if (distance <= radius) {
            best = view::Placed{p, true, {}, 0, id}, radius = distance;
            best->snap = view::Snap::OnBar;
        }
    }
    return best;
}

std::optional<view::Placed> Canvas3D::onObject(QPointF screen, const view::Locks& rule) const {
    if (document_->snapChoice().has(view::Snap::Node)) {
        const auto& m = document_->model();
        view::Placed best;
        bool found = false;
        double bestScore = 0;
        for (const auto& [id, n] : m.nodes()) {
            const Point3 p = m.point3d(id);
            if (!visibleNode(id) || !view::satisfies(p, rule, start_)) continue;
            const QPointF d = camera_.toScreen(p) - screen;
            const double distance = std::hypot(d.x(), d.y());
            // Nós sobrepostos na tela: vale o mais próximo do observador.
            const double score = distance + camera_.depth(p) * 1e-6;
            if (distance <= kNodePx && (!found || score < bestScore))
                best = {p, true, {}, id, 0}, found = true, bestScore = score;
        }
        best.snap = view::Snap::Node;
        if (found) return best;
    }
    return onBar(screen, rule);
}

// Coordenadas livres: iguais às de um nó, quando quase coincidem; as outras, na grade.
void Canvas3D::settle(view::Placed& out, const view::Locks& locks) const {
    const auto& snap = document_->snap();
    const double grid[3] = {snap.apply(out.point.x), snap.apply(out.point.y), snap.apply(out.point.z)};
    const std::optional<double> fixed[3] = {locks.x, locks.y, locks.z};
    double at[3] = {out.point.x, out.point.y, out.point.z};
    if (document_->snapChoice().has(view::Snap::Aligned)) {
        const Point3 axes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        const QPointF origin = camera_.toScreen(out.point);
        std::array<double, 3> limit{};
        for (int i = 0; i < 3; ++i) {
            const QPointF unit = camera_.toScreen(out.point + axes[i]) - origin;
            const double pixels = std::hypot(unit.x(), unit.y());
            if (fixed[i] || pixels < 0.1 * camera_.scale()) limit[i] = -1;
            else limit[i] = snap.enabled ? std::min(kAlignPx / pixels, std::abs(grid[i] - at[i]) + 1e-9) : kAlignPx / pixels;
        }
        const auto found = view::aligned(document_->model(), snapView(), out.point, limit, start_);
        if (found.any()) out.with = found.with, out.snap = view::Snap::Aligned;
    }
    for (int i = 0; i < 3; ++i) {
        if (fixed[i]) continue;
        if (const auto& p = out.with[static_cast<std::size_t>(i)]) at[i] = i == 0 ? p->x : i == 1 ? p->y : p->z;
        else at[i] = grid[i];
    }
    out.point = {at[0], at[1], at[2]};
}

view::Placed Canvas3D::placeAt(QPointF screen) const {
    const auto locks = absoluteLocks();
    const std::optional<Point3> ref = start_;
    const view::Ray ray = camera_.ray(screen);
    view::Placed out = view::place(ray, locks, ref, through());
    const auto& choice = document_->snapChoice();
    if (choice.on) {
        // A cota Z não impede de pegar um nó ou uma barra de outra altura; as demais travas continuam
        // valendo. Primeiro o que está na cota de trabalho, depois o que está fora dela.
        view::Locks loose = locks;
        loose.z.reset();
        for (const view::Locks* rule : {&locks, static_cast<const view::Locks*>(&loose)})
            if (const auto on = onObject(screen, *rule)) return *on;
        // Planta de fundo: pontas, cruzamentos e centros, na cota de trabalho.
        if (out.ok)
            if (const auto on = onPlan(screen, locks.z.value_or(through().z)); on && view::satisfies(on->point, locks, ref)) return *on;
    }

    const auto& snap = document_->snap();
    if (!out.ok) return out;
    if (!ref || !locks.polar()) {
        settle(out, locks);
        return out;
    }
    if (!snap.enabled) return out;
    const Point3 v = out.point - *ref;
    view::Locks rounded = locks;
    if (!locks.azimuth && !locks.inclination) {
        // Com o comprimento travado, o ângulo em planta anda de 15 em 15 graus.
        if (std::hypot(v.x, v.y) > model::kCoincidence)
            rounded.azimuth = radians(std::round(degrees(std::atan2(v.y, v.x)) / 15) * 15);
    } else if (!locks.length) {
        const double length = std::round(view::norm(v) / snap.spacing) * snap.spacing;
        if (length > 0) rounded.length = length;
    }
    const view::Placed snapped = view::place(ray, rounded, ref, through());
    return snapped.ok && view::satisfies(snapped.point, locks, ref) ? snapped : out;
}

// Ponto do eixo ao espelhar e girar: um objeto, em qualquer altura, ou o plano de trabalho.
view::Placed Canvas3D::aimAt(QPointF screen) const {
    if (document_->snapChoice().on) {
        if (const auto on = onObject(screen, {})) return *on;
        if (const auto on = onPlan(screen, through().z)) return *on;
    }
    const auto& pasting = document_->pasting();
    const view::Ray ray = camera_.ray(screen);
    const Point3 forward = camera_.forward(), base = pasting && pasting->pivot ? *pasting->pivot : document_->pasted()->base();
    const Point3 normal = std::abs(forward.z) > 0.2 ? Point3{0, 0, 1} : forward;
    view::Placed out;
    const double slant = view::dot(ray.direction, normal);
    out.point = std::abs(slant) > 1e-9 ? ray.origin + ray.direction * (view::dot(base - ray.origin, normal) / slant) : base;
    settle(out, {});
    return out;
}

std::optional<view::Placed> Canvas3D::current() const {
    // Apontando para um objeto, é ele.
    std::optional<view::Placed> pointed;
    if (cursor_) pointed = placeAt(*cursor_);
    if (hovering_ && pointed && (pointed->node || pointed->element || pointed->plan)) return pointed;
    // Se as travas já definem o ponto, o mouse não importa.
    const auto locks = absoluteLocks();
    const std::optional<Point3> ref = start_;
    const QPointF middle(width() / 2.0, height() / 2.0);
    const view::Placed a = view::place(camera_.ray(middle), locks, ref, through());
    const view::Placed b = view::place(camera_.ray(middle + QPointF(137, 89)), locks, ref, through());
    if (a.ok && b.ok && view::norm(a.point - b.point) <= model::kCoincidence) return a;
    return pointed;
}

std::optional<double> Canvas3D::shown(Field field) const {
    if (locks_[field]) return locks_[field];
    const auto at = current();
    if (!at || !at->ok) return std::nullopt;
    const Point3 base = relative_ ? reference() : Point3{};
    if (field == X) return at->point.x - base.x;
    if (field == Y) return at->point.y - base.y;
    if (field == Z) return at->point.z - base.z;
    if (!start_) return std::nullopt;
    const Point3 v = at->point - *start_;
    if (field == Length) return view::norm(v);
    if (field == Angle) return degrees(std::atan2(v.y, v.x));
    return degrees(std::atan2(v.z, std::hypot(v.x, v.y)));
}

void Canvas3D::act(Point3 at) {
    const auto& m = document_->model();
    const auto before = m.nodes().empty() ? 0 : m.nodes().rbegin()->first;
    const auto elementsBefore = m.elements().empty() ? 0 : m.elements().rbegin()->first;
    bool done = false;
    if (tool_ == Canvas::Tool::AddNode) {
        done = document_->addNode3d(at);
        if (done) last_ = at, releaseTyped(), follow(at);
    } else if (tool_ == Canvas::Tool::AddElement) {
        if (!start_) {
            start_ = at;
            releaseTyped();
            follow(at);
            emit document_->message(tr("Início da barra marcado. Indique o fim (Esc cancela)."));
        } else if (view::norm(at - *start_) <= model::kCoincidence) {
            emit document_->message(tr("O fim da barra coincide com o início."));
        } else if (document_->addBar(*start_, at)) {
            // A próxima barra parte do fim desta, como no AutoCAD.
            start_ = last_ = at;
            releaseTyped();
            follow(at);
            done = true;
        }
    } else if (tool_ == Canvas::Tool::AddSlab) {
        addCorner(at);
        return;
    }
    // O que foi criado numa seleção isolada continua aparecendo.
    if (done && show_ == Show::Isolated) {
        for (const auto& [id, n] : document_->model().nodes())
            if (id > before) isolatedNodes_.insert(id);
        for (const auto& [id, e] : document_->model().elements())
            if (id > elementsBefore) isolatedElements_.insert(id), isolatedNodes_.insert(e.start),
                isolatedNodes_.insert(e.end);
    }
    changed();
}

// Os lados da laje seguem X ou Y. Dois cliques em diagonal já fecham um retângulo.
void Canvas3D::addCorner(Point3 at) {
    const auto pixels = [this](Point3 a, Point3 b) {
        const QPointF d = camera_.toScreen(a) - camera_.toScreen(b);
        return std::hypot(d.x(), d.y());
    };
    const auto next = [&](Point3 p) {
        path_.push_back(p);
        start_ = p;
        releaseTyped();
        follow(p);
        changed();
    };
    if (path_.empty()) {
        next(at);
        emit document_->message(tr("Canto marcado. Clique no canto oposto para um retângulo, ou siga o contorno canto a canto "
                                   "e feche no primeiro (ou com Enter). Esc volta um canto."));
        return;
    }
    if (std::abs(at.z - path_.front().z) > model::kCoincidence) {
        emit document_->message(tr("Todos os cantos da laje ficam na mesma cota (%1 m).").arg(decimal(path_.front().z)));
        return;
    }
    if (path_.size() >= 3 && pixels(at, path_.front()) < kNodePx) return closeSlab();
    const Point3 last = path_.back();
    if (view::norm(at - last) < 0.05) return;
    // Um desalinhamento de poucos pixels é da mão.
    if (std::abs(at.x - last.x) > 1e-9 && pixels({last.x, at.y, at.z}, at) < 5) at.x = last.x;
    else if (std::abs(at.y - last.y) > 1e-9 && pixels({at.x, last.y, at.z}, at) < 5) at.y = last.y;
    const bool aligned = std::abs(at.x - last.x) < 1e-6 || std::abs(at.y - last.y) < 1e-6;
    if (!aligned && path_.size() == 1) {
        path_ = {last, {at.x, last.y, last.z}, at, {last.x, at.y, last.z}};
        return closeSlab();
    }
    if (!aligned) {
        emit document_->message(tr("Os lados da laje seguem X ou Y: alinhe este canto com o anterior (trave X ou Y)."));
        return;
    }
    next(at);
}

void Canvas3D::closeSlab() {
    auto corners = path_;
    if (corners.size() == 3) corners.push_back(corners[0] + corners[2] - corners[1]);  // o canto que falta do retângulo
    if (corners.size() < 4) {
        emit document_->message(tr("Marque pelo menos três cantos antes de fechar."));
        return;
    }
    std::vector<model::PlanPoint> outline;
    for (const Point3& p : corners) outline.push_back({p.x, p.y});
    const bool done = document_->drawSlab(corners.front().z, outline);
    if (done || path_.size() == 4) path_.clear(), start_.reset();
    releaseTyped();
    changed();
}

bool Canvas3D::confirm() {
    if (tool_ == Canvas::Tool::AddSlab && path_.size() >= 3 &&
        std::none_of(once_.begin(), once_.end(), [](bool typed) { return typed; })) {
        closeSlab();
        return true;
    }
    if (!drawing()) {
        emit document_->message(tr("Escolha a ferramenta Nó (N) ou Elemento (E) para criar pelo teclado."));
        return false;
    }
    const auto at = current();
    if (!at) {
        emit document_->message(tr("Trave mais coordenadas ou leve o mouse até o desenho."));
        return false;
    }
    if (!at->ok) {
        emit document_->message(QString::fromStdString(at->problem));
        return false;
    }
    act(at->point);
    return true;
}

void Canvas3D::cancel() {
    releaseTyped();
    if (!path_.empty()) {
        path_.pop_back();
        start_ = path_.empty() ? std::nullopt : std::optional(path_.back());
    } else if (start_) {
        start_.reset();
    } else if (locks_[Length] || locks_[Angle] || locks_[Slope]) {
        locks_[Length].reset();
        locks_[Angle].reset();
        locks_[Slope].reset();
    } else {
        document_->clearSelection();
    }
    changed();
}

void Canvas3D::setShow(Show show, double level) {
    if (show == Show::Isolated) {
        const auto& m = document_->model();
        if (document_->selectedNodes().isEmpty() && document_->selectedElements().isEmpty()) {
            emit document_->message(tr("Selecione o que quer isolar."));
            changed();
            return;
        }
        isolatedElements_ = document_->selectedElements();
        isolatedNodes_ = document_->selectedNodes();
        // Barras entre nós selecionados entram junto.
        for (const auto& [id, e] : m.elements()) {
            if (document_->selectedNodes().contains(e.start) && document_->selectedNodes().contains(e.end))
                isolatedElements_.insert(id);
            if (isolatedElements_.contains(id)) isolatedNodes_.insert(e.start), isolatedNodes_.insert(e.end);
        }
    }
    const bool wasPlane = show_ == Show::Plan || show_ == Show::ElevationX || show_ == Show::ElevationY;
    show_ = show;
    level_ = level;
    const bool plane = show == Show::Plan || show == Show::ElevationX || show == Show::ElevationY;
    if (plane || wasPlane) {
        // Entrar numa vista por plano trava a coordenada dele; sair volta ao plano Z = 0.
        locks_[X].reset();
        locks_[Y].reset();
        locks_[Z].reset();
        once_[X] = once_[Y] = once_[Z] = false;
        relative_ = false;
        start_.reset();
        const Field field = show == Show::ElevationX ? X : show == Show::ElevationY ? Y : Z;
        locks_[field] = plane ? level : 0;
        automaticZ_ = !plane;
        camera_.set(show == Show::Plan         ? view::Preset::Top
                    : show == Show::ElevationY ? view::Preset::Front
                    : show == Show::ElevationX ? view::Preset::Side
                                               : view::Preset::Isometric);
    }
    fit();
    changed();
}

bool Canvas3D::visibleNode(int id) const {
    return document_->nodeShown(id) && inView(id);
}

bool Canvas3D::inView(int id) const {
    const Point3 p = document_->model().point3d(id);
    switch (show_) {
    case Show::Plan: return std::abs(p.z - level_) <= model::kCoincidence;
    case Show::ElevationY: return std::abs(p.y - level_) <= model::kCoincidence;
    case Show::ElevationX: return std::abs(p.x - level_) <= model::kCoincidence;
    case Show::Isolated: return isolatedNodes_.contains(id);
    default: return true;
    }
}

bool Canvas3D::inView(const model::Slab& slab) const {
    const auto& m = document_->model();
    if (!slab.freeform()) return std::all_of(slab.corners.begin(), slab.corners.end(), [this](int node) { return inView(node); });
    const Point3 at = m.point3d(slab.corners[0]);
    // Numa elevação, a laje só apareceria de perfil.
    if (show_ == Show::ElevationX || show_ == Show::ElevationY) return false;
    return show_ == Show::Plan ? std::abs(at.z - level_) <= model::kCoincidence : inView(slab.corners[0]);
}

bool Canvas3D::visibleElement(int id) const {
    if (!document_->elementShown(id)) return false;
    if (show_ == Show::All) return true;
    if (show_ == Show::Isolated) return isolatedElements_.contains(id);
    const auto& e = document_->model().elements().at(id);
    return visibleNode(e.start) && visibleNode(e.end);  // só o que está contido no plano
}

QList<std::pair<int, model::Point3>> Canvas3D::columnMarks() const {
    QList<std::pair<int, Point3>> out;
    if (show_ != Show::Plan) return out;
    const auto& m = document_->model();
    for (const auto& [id, e] : m.elements()) {
        const Point3 a = m.point3d(e.start), b = m.point3d(e.end);
        if (!document_->elementShown(id) || m.level(id) || level_ < std::min(a.z, b.z) - model::kCoincidence ||
            level_ > std::max(a.z, b.z) + model::kCoincidence)
            continue;
        out << std::pair{id, a + (b - a) * ((level_ - a.z) / (b.z - a.z))};
    }
    return out;
}

std::optional<view::Placed> Canvas3D::onPlan(QPointF screen, double level) const {
    if (document_->underlays().empty()) return {};
    const auto ray = camera_.ray(screen);
    if (std::abs(ray.direction.z) < 0.05) return {};  // de lado não se vê a planta
    const Point3 at = ray.origin + ray.direction * ((level - ray.origin.z) / ray.direction.z);
    const auto hit = document_->planPoint(at.x, at.y, level, kNodePx / camera_.scale());
    if (!hit) return {};
    using Kind = drawing::PlanSnap::Kind;
    view::Placed out;
    out.snap = hit->kind == Kind::Centre ? view::Snap::Centre : hit->kind == Kind::Crossing ? view::Snap::Crossing : view::Snap::PlanEnd;
    out.point = {hit->x, hit->y, level};
    out.plan = hit->kind == Kind::Centre ? "centro" : hit->kind == Kind::Crossing ? "cruzamento" : "ponta";
    return out;
}

void Canvas3D::pickPoint(double level, Pick done) {
    pick_ = std::move(done), pickLevel_ = level;
    setCursor(Qt::CrossCursor);
    setFocus();
    update();
}

void Canvas3D::stopPicking() {
    if (!pick_) return;
    pick_ = {};
    unsetCursor();
    update();
}

void Canvas3D::setFaceMarks(std::vector<FaceMark> marks) {
    if (marks.empty() && faceMarks_.empty()) return;
    faceMarks_ = std::move(marks);
    redraw();
}

void Canvas3D::drawFaceMarks(QPainter& p) const {
    for (const auto& mark : faceMarks_) {
        if (show_ == Show::Plan && (level_ < mark.z0 - 1e-6 || level_ > mark.z1 + 1e-6)) continue;
        const double z = show_ == Show::Plan ? level_ : mark.z0;
        // Folga para a marca não sumir embaixo do pilar quando ele é pequeno na tela.
        const QPointF centre = screenOf({mark.x, mark.y, z});
        const auto side = [&](std::array<int, 2> plan, const QPen& pen) {
            p.setPen(pen);
            const auto corner = [&](double x, double y) {
                const QPointF q = screenOf({mark.x + x * mark.halfX, mark.y + y * mark.halfY, z}) - centre;
                const double length = std::hypot(q.x(), q.y());
                return centre + (length > 0 && length < 14 ? q * (14 / length) : q * 1.12);
            };
            if (plan[0]) p.drawLine(corner(plan[0], -1), corner(plan[0], 1));
            if (plan[1]) p.drawLine(corner(-1, plan[1]), corner(1, plan[1]));
            if (!plan[0] && !plan[1]) p.drawEllipse(centre, 3.0, 3.0);
        };
        p.setBrush(Qt::NoBrush);
        const QColor strong = mark.chosen ? QColor(214, 96, 0) : QColor(226, 150, 88);
        if (mark.now != mark.advised) side(mark.advised, QPen(QColor(120, 90, 200), 3, Qt::DotLine));
        side(mark.now, QPen(strong, mark.chosen ? 4 : 2.5));
        if (mark.doubt) {
            p.setPen(QColor(120, 90, 200));
            p.drawText(centre + QPointF(10, -10), "?");
        }
    }
}

// Atrás de tudo, em cinza. As de "todos os pisos" acompanham a cota de trabalho.
void Canvas3D::drawUnderlays(QPainter& p) const {
    if (show_ == Show::ElevationX || show_ == Show::ElevationY || std::abs(camera_.forward().z) < 0.02) return;
    const QRectF frame = QRectF(rect()).adjusted(-20, -20, 20, 20);
    for (std::size_t i = 0; i < document_->underlays().size(); ++i) {
        const auto& u = document_->underlays()[i];
        const double z = u.level.value_or(pick_ ? pickLevel_ : through().z);
        if (!u.shown || (show_ == Show::Plan && std::abs(z - level_) > 0.01)) continue;
        const auto& plan = document_->underlayPlan(i).plan;
        std::vector<char> off;
        for (const auto& layer : plan.layers) off.push_back(u.hidden.count(layer.name) > 0);
        // A projeção é paralela: do desenho à tela basta uma transformação plana.
        const auto map = [&](drawing::PlanPoint q) {
            const auto w = u.toProject(q);
            return camera_.toScreen({w[0], w[1], z});
        };
        const QPointF o = map({plan.low[0], plan.low[1]}), ox = map({plan.low[0] + 1, plan.low[1]}) - o, oy = map({plan.low[0], plan.low[1] + 1}) - o;
        const auto fast = [&](const drawing::PlanPoint& q) {
            const double x = q[0] - plan.low[0], y = q[1] - plan.low[1];
            return QPointF(o.x() + ox.x() * x + oy.x() * y, o.y() + ox.y() * x + oy.y() * y);
        };
        QVector<QLineF> lines;
        for (const auto& l : plan.lines) {
            if (off[static_cast<std::size_t>(l.layer)]) continue;
            QPointF a = fast(l.points.front());
            for (std::size_t k = 1; k < l.points.size(); ++k) {
                const QPointF b = fast(l.points[k]);
                // Fora da janela, ou menor que um pixel: não faz diferença no desenho.
                if (std::max(std::abs(b.x() - a.x()), std::abs(b.y() - a.y())) < 0.7 && k + 1 < l.points.size()) continue;
                if (frame.intersects(QRectF(a, b).normalized().adjusted(-0.5, -0.5, 0.5, 0.5))) lines.push_back({a, b});
                a = b;
            }
        }
        p.setRenderHint(QPainter::Antialiasing, lines.size() < 20000 && !lightFrame());
        p.setPen(QPen(QColor(150, 158, 172), 1));
        p.drawLines(lines);
        p.setRenderHint(QPainter::Antialiasing);
        if (lightFrame()) continue;
        p.setPen(QColor(120, 128, 145));
        const double pixels = std::hypot(ox.x(), ox.y());
        const QFont kept = p.font();
        int written = 0;
        for (const auto& t : plan.texts) {
            const double height = t.height * pixels;
            if (off[static_cast<std::size_t>(t.layer)] || height < 6 || height > 200 || written > 1500) continue;
            const QPointF at = fast(t.at);
            if (!frame.contains(at)) continue;
            const QPointF along = fast({t.at[0] + std::cos(t.angle), t.at[1] + std::sin(t.angle)}) - at;
            QFont font = kept;
            font.setPixelSize(std::max(1, static_cast<int>(height * 1.3)));
            p.save();
            p.setFont(font);
            p.translate(at);
            p.rotate(std::atan2(along.y(), along.x()) * 180 / view::Camera3D::kPi);
            p.drawText(QPointF(0, 0), QString::fromStdString(t.text));
            p.restore();
            ++written;
        }
        p.setFont(kept);
    }
}

std::vector<model::Point3> Canvas3D::visiblePoints() const {
    std::vector<Point3> out;
    // Com pouca estrutura desenhada, a planta também define o enquadramento.
    if (show_ == Show::All || show_ == Show::Plan)
        for (std::size_t i = 0; i < document_->underlays().size(); ++i) {
            const auto& u = document_->underlays()[i];
            const auto& loaded = document_->underlayPlan(i);
            const double z = u.level.value_or(through().z);
            if (!u.shown || !loaded.error.isEmpty() || (show_ == Show::Plan && std::abs(z - level_) > 0.01)) continue;
            const auto &a = loaded.plan.low, &b = loaded.plan.high;
            for (const drawing::PlanPoint corner : {drawing::PlanPoint{a[0], a[1]}, {b[0], a[1]}, {b[0], b[1]}, {a[0], b[1]}}) {
                const auto q = u.toProject(corner);
                out.push_back({q[0], q[1], z});
            }
        }
    for (const auto& [id, n] : document_->model().nodes())
        if (visibleNode(id)) out.push_back(document_->model().point3d(id));
    for (const auto& [id, at] : columnMarks()) out.push_back(at);
    if (show_ == Show::All)
        for (const auto& [id, w] : document_->model().works())
            if (document_->workShown(id))
                for (const auto& face : view::workSolid(document_->model(), w).faces) out.insert(out.end(), face.corners.begin(), face.corners.end());
    return out;
}

void Canvas3D::setPreset(view::Preset preset) {
    camera_.set(preset);
    fit();
    changed();
}

bool Canvas3D::objectSnap() const { return document_->snapChoice().on; }

void Canvas3D::setObjectSnap(bool on) {
    auto choice = document_->snapChoice();
    choice.on = on;
    document_->setSnapChoice(choice);
}

void Canvas3D::leaveEvent(QEvent*) {
    hovering_ = false;
}

void Canvas3D::setShowLoads(bool on) {
    showLoads_ = on;
    redraw();
}

void Canvas3D::focusOn(const std::vector<model::Point3>& points) {
    if (points.empty()) return;
    camera_.setViewport(size());
    std::vector<Point3> around;
    // No mínimo 3 m para cada lado.
    for (const Point3& p : points)
        for (const double s : {-3.0, 3.0}) around.push_back(p + Point3{s, 0, 0}), around.push_back(p + Point3{0, s, 0}), around.push_back(p + Point3{0, 0, s});
    camera_.fit(around);
    fitted_ = false;
    changed();
}

void Canvas3D::fit() {
    camera_.setViewport(size());
    camera_.fit(visiblePoints());
    fitted_ = true;
    redraw();
}

void Canvas3D::zoom(double factor) {
    camera_.zoomAt({width() / 2.0, height() / 2.0}, factor);
    fitted_ = false;
    moved();
}

std::optional<int> Canvas3D::nodeUnder(QPointF screen, double radius) const {
    std::optional<int> best;
    double bestScore = 0;
    for (const auto& [id, n] : document_->model().nodes()) {
        if (!visibleNode(id) || !nodeDrawn(id)) continue;
        const Point3 p = document_->model().point3d(id);
        const QPointF d = camera_.toScreen(p) - screen;
        const double distance = std::hypot(d.x(), d.y()), score = distance + camera_.depth(p) * 1e-6;
        if (distance <= radius && (!best || score < bestScore)) best = id, bestScore = score;
    }
    return best;
}

std::optional<int> Canvas3D::elementUnder(QPointF screen, double radius) const {
    const auto& m = document_->model();
    std::optional<int> best;
    // Com volume, vale a peça que aparece no ponto; as desenhadas só pelo eixo, pela distância.
    if (const auto* solid = solidUnder(screen)) {
        if (m.elements().count(solid->id) && (solid->kind == view::SolidKind::Beam || solid->kind == view::SolidKind::Column))
            return solid->id;
    }
    for (const auto& [id, e] : m.elements()) {
        if (!visibleElement(id) || solidBars_.count(id)) continue;
        const double distance = distanceToSegment(screen, camera_.toScreen(m.point3d(e.start)),
                                                  camera_.toScreen(m.point3d(e.end)));
        if (distance <= radius) best = id, radius = distance;
    }
    for (const auto& [id, at] : columnMarks()) {
        const QPointF d = camera_.toScreen(at) - screen;
        const double distance = std::hypot(d.x(), d.y());
        if (distance <= radius) best = id, radius = distance;
    }
    return best;
}

void Canvas3D::pointPaste(QPointF screen) {
    const auto map = [this](Point3 q) { return camera_.toScreen(q); };
    const Point3 forward = camera_.forward();
    const bool above = std::abs(forward.z) > 0.2;
    if (document_->pasting()->mode != Pasting::Mode::Move) {
        const Point3 away = above ? Point3{0, 0, 1} : std::abs(forward.x) > std::abs(forward.y) ? Point3{1, 0, 0} : Point3{0, 1, 0};
        aim(*document_, aimAt(screen), screen, map, away);
        return;
    }
    const Point3 base = document_->pasted()->base();
    std::optional<Point3> target;
    if (const auto on = document_->snapChoice().on ? onObject(screen, {}) : std::nullopt; on && on->exact()) target = on->point;
    // Direção livre: o plano horizontal do ponto de pega; numa elevação, o plano
    // de frente para o observador.
    const view::Ray ray = camera_.ray(screen);
    const Point3 normal = above ? Point3{0, 0, 1} : forward;
    std::optional<Point3> loose;
    const double slant = view::dot(ray.direction, normal);
    if (std::abs(slant) > 1e-9)
        loose = ray.origin + ray.direction * (view::dot(base - ray.origin, normal) / slant);
    const double spacing = document_->snap().enabled ? document_->snap().spacing : 0;
    const auto offset = pointedOffset(*document_->pasting(), base, screen, map, target, loose, spacing);
    document_->editPaste([&](Pasting& p) { p.pointed = offset; });
}

void Canvas3D::selectWindow(QPointF from, QPointF to, bool additive) {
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
        if (!visibleElement(id)) continue;
        const QPointF a = camera_.toScreen(m.point3d(e.start)), b = camera_.toScreen(m.point3d(e.end));
        if (crossing ? segmentTouches(box, a, b) : box.contains(a) && box.contains(b)) elements.insert(id);
    }
    for (const auto& [id, n] : m.nodes())
        if (visibleNode(id) && box.contains(camera_.toScreen(m.point3d(id)))) {
            nodes.insert(id);
            if (m.supports().count(id)) supports.insert(id);
        }
    if (showLoads_)
        for (const auto& [id, area] : loadAreas_)
            if (crossing ? box.intersects(area) : box.contains(area)) loads.insert(id);
    document_->select(nodes, elements, loads, supports);
}

void Canvas3D::click(QPointF screen, Qt::KeyboardModifiers modifiers) {
    cursor_ = screen;
    if (drawing()) {
        const view::Placed at = placeAt(screen);
        if (at.ok) act(at.point);
        else emit document_->message(QString::fromStdString(at.problem));
        return;
    }
    if (tool_ != Canvas::Tool::Select) {
        place(screen);
        return;
    }
    const bool additive = modifiers & (Qt::ShiftModifier | Qt::ControlModifier);
    QSet<int> nodes = additive ? document_->selectedNodes() : QSet<int>{};
    QSet<int> elements = additive ? document_->selectedElements() : QSet<int>{};
    QSet<int> loads = additive ? document_->selectedLoads() : QSet<int>{};
    QSet<int> supports = additive ? document_->selectedSupports() : QSet<int>{};
    const auto toggle = [additive](QSet<int>& set, int id) {
        if (additive && set.contains(id)) set.remove(id);
        else set.insert(id);
    };
    const auto node = nodeUnder(screen, kNodePx);
    std::optional<int> load, support;
    if (!node) {
        if (showLoads_)
            for (const auto& [id, area] : loadAreas_)
                if (area.contains(screen)) load = id;
        for (const auto& [id, area] : supportAreas_)
            if (area.contains(screen)) support = id;
    }
    if (node) toggle(nodes, *node);
    else if (load) toggle(loads, *load);
    else if (support) toggle(supports, *support);
    else if (const auto element = elementUnder(screen, kElementPx)) toggle(elements, *element);
    else {
        // No vazio: arrastar abre a janela; soltar no lugar escolhe a laje ou a sapata.
        windowFrom_ = screen;
        if (additive && (!document_->selectedSlabs().isEmpty() || !document_->selectedFootings().isEmpty() ||
                         !document_->selectedStairs().isEmpty() || !document_->selectedWorks().isEmpty())) return;
    }
    document_->select(nodes, elements, loads, supports);
}

bool Canvas3D::pickPanel(QPointF screen, bool additive) {
    const auto under = [&](const std::vector<Panel>& panels) {
        const Panel* best = nullptr;
        for (const auto& panel : panels)
            if (panel.area.contains(screen) && (!best || panel.depth < best->depth)) best = &panel;
        return best ? best->id : 0;
    };
    const auto toggled = [additive](QSet<int> set, int id) {
        if (!additive) return QSet<int>{id};
        if (set.contains(id)) set.remove(id);
        else set.insert(id);
        return set;
    };
    // Somar a uma seleção de barras não faz sentido: a laje não se mistura com elas.
    const bool bars = !document_->selectedElements().isEmpty() || !document_->selectedNodes().isEmpty();
    if (additive && bars) return false;
    if (const auto* solid = solidUnder(screen); solid && solid->kind != view::SolidKind::Beam && solid->kind != view::SolidKind::Column) {
        // A peça que aparece no ponto, e não a que está atrás dela.
        if (solid->kind == view::SolidKind::Footing) document_->selectFootings(toggled(document_->selectedFootings(), solid->id));
        else if (solid->kind == view::SolidKind::Work) document_->selectWorks(toggled(document_->selectedWorks(), solid->id));
        else if (solid->kind == view::SolidKind::Joint) document_->select({document_->model().joints().at(solid->id).node}, {});
        else if (solid->kind == view::SolidKind::Stair) document_->selectStairs(toggled(document_->selectedStairs(), solid->id));
        else document_->selectSlabs(toggled(document_->selectedSlabs(), solid->id));
        return true;
    }
    if (const int id = under(footingAreas_)) document_->selectFootings(toggled(document_->selectedFootings(), id));
    else if (const int stair = under(stairAreas_)) document_->selectStairs(toggled(document_->selectedStairs(), stair));
    else if (const int work = under(workAreas_)) document_->selectWorks(toggled(document_->selectedWorks(), work));
    else if (const int slab = under(slabAreas_)) document_->selectSlabs(toggled(document_->selectedSlabs(), slab));
    else return false;
    return true;
}

bool Canvas3D::loadTool() const {
    return tool_ == Canvas::Tool::AddForce || tool_ == Canvas::Tool::AddMoment ||
           tool_ == Canvas::Tool::AddDistributed;
}

void Canvas3D::place(QPointF screen) {
    if (!options_) return;
    const auto& m = document_->model();
    const auto node = nodeUnder(screen, kNodePx);
    if (tool_ == Canvas::Tool::AddSupport || tool_ == Canvas::Tool::AddHinge) {
        if (!node) emit document_->message(tr("Clique em um nó."));
        else if (tool_ == Canvas::Tool::AddSupport) document_->setSupport({*node}, options_->supportType);
        else document_->setHinge({*node}, !m.hinges().count(*node));
        return;
    }
    if (!options_->loadValue) {
        emit document_->message(tr("Informe um valor de carga maior que zero na barra de ferramentas."));
        return;
    }
    model::Load load{0, tool_ == Canvas::Tool::AddForce    ? model::LoadType::PointForce
                        : tool_ == Canvas::Tool::AddMoment ? model::LoadType::PointMoment
                                                           : model::LoadType::Distributed,
                     *options_->loadValue};
    load.direction = options_->loadDirection;
    load.action = options_->loadAction;
    if (tool_ == Canvas::Tool::AddMoment) load.axis = options_->loadAxis;
    std::optional<view::Placed> bar;
    if (!node) bar = onBar(screen, {}, true);
    if (!node && !bar) {
        emit document_->message(tr("Clique em um nó ou em uma barra."));
        return;
    }
    const Point3 at = node ? m.point3d(*node) : bar->point;
    if (tool_ != Canvas::Tool::AddDistributed) {
        if (node) {
            document_->addLoadOnNode(load, *node);
        } else {
            const Point3 a = m.point3d(m.elements().at(bar->element).start);
            document_->addLoadOnElement(load, bar->element, view::norm(at - a));
        }
    } else {
        load.valueEnd = options_->loadValueEnd;
        if (start_) {
            if (view::norm(at - *start_) > model::kCoincidence && document_->addLoad3d(load, *start_, at))
                start_.reset();
        } else if (node) {
            start_ = at;
            emit document_->message(tr("Início da carga marcado. Indique o fim (Esc cancela)."));
        } else {
            // Clique na barra: ela inteira; se está selecionada, todas as selecionadas.
            const auto& chosen = document_->selectedElements();
            document_->addLoadOnBars(load, chosen.contains(bar->element) ? chosen : QSet<int>{bar->element});
        }
    }
    changed();
}

bool Canvas3D::event(QEvent* event) {
    // Com uma ferramenta de desenho, números são coordenadas. Em Selecionar, 1 a 8 trocam a
    // vista, como no desenho 2D. X, Y e Z travam os eixos.
    if (event->type() == QEvent::ShortcutOverride) {
        const auto* key = static_cast<QKeyEvent*>(event);
        const bool plain = !(key->modifiers() & (Qt::ControlModifier | Qt::AltModifier));
        const int k = key->key();
        const bool pasteKey = document_->pasting() && (k == Qt::Key_Escape || k == Qt::Key_Return);
        const bool digit = k >= Qt::Key_0 && k <= Qt::Key_9;
        const bool view = tool_ == Canvas::Tool::Select && !document_->pasting() && k >= Qt::Key_1 && k <= Qt::Key_8;
        if (pasteKey || (plain && ((digit && !view) || k == Qt::Key_Minus || k == Qt::Key_Comma ||
                      k == Qt::Key_Period || k == Qt::Key_X || k == Qt::Key_Y || k == Qt::Key_Z))) {
            event->accept();
            return true;
        }
    }
    // Tab leva ao primeiro campo, em vez de passear pela janela.
    if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Tab) {
        emit typed({});
        return true;
    }
    return QWidget::event(event);
}

void Canvas3D::keyPressEvent(QKeyEvent* event) {
    hovering_ = false;  // quem digita não está apontando
    const int key = event->key();
    const QString text = event->text();
    if (document_->pasting()) {
        using Axis = Pasting::Axis;
        const auto toggle = [this](Axis axis) {
            document_->editPaste([axis](Pasting& p) { p.axis = p.axis == axis ? Axis::Auto : axis; });
            if (cursor_) pointPaste(*cursor_);
        };
        if (key == Qt::Key_Escape) document_->cancelPaste();
        else if (key == Qt::Key_Return || key == Qt::Key_Enter) document_->confirmPaste();
        else if (key == Qt::Key_X) toggle(Axis::X);
        else if (key == Qt::Key_Y) toggle(Axis::Y);
        else if (key == Qt::Key_Z) toggle(Axis::Z);
        else if (!text.isEmpty() && (text.front().isDigit() || text == "-" || text == "," || text == "."))
            emit pasteTyped(text);
        else QWidget::keyPressEvent(event);
        return;
    }
    if (key == Qt::Key_Escape && pick_) {
        const auto done = std::exchange(pick_, {});
        unsetCursor();
        update();
        done(std::nullopt);
        return;
    }
    if (key == Qt::Key_Escape) cancel();
    else if (key == Qt::Key_Return || key == Qt::Key_Enter) emit confirmRequested();
    else if (key == Qt::Key_X) toggleLock(X);
    else if (key == Qt::Key_Y) toggleLock(Y);
    else if (key == Qt::Key_Z) toggleLock(Z);
    else if (text == "@") setRelative(!relative_);
    else if (!text.isEmpty() && (text.front().isDigit() || text == "-" || text == "," || text == ".")) emit typed(text);
    else QWidget::keyPressEvent(event);
}

void Canvas3D::resizeEvent(QResizeEvent*) {
    if (fitted_) fit();
    else camera_.setViewport(size());
}

void Canvas3D::mousePressEvent(QMouseEvent* event) {
    setFocus();
    pressed_ = event->position();
    if (event->button() == Qt::MiddleButton ||
        (event->button() == Qt::RightButton && (event->modifiers() & Qt::ShiftModifier)))
        pan_ = pressed_;
    else if (event->button() == Qt::RightButton) orbit_ = pressed_;
    else if (event->button() == Qt::LeftButton) {
        if (pick_) {
            const auto ray = camera_.ray(pressed_);
            if (std::abs(ray.direction.z) < 0.05) return;
            Point3 at = ray.origin + ray.direction * ((pickLevel_ - ray.origin.z) / ray.direction.z);
            if (const auto on = onPlan(pressed_, pickLevel_)) at = on->point;
            const auto done = std::exchange(pick_, {});
            unsetCursor();
            update();
            done(at);
        } else if (document_->pasting()) {
            pointPaste(pressed_);
            document_->clickPaste();
        } else {
            windowFrom_.reset();
            click(pressed_, event->modifiers());
        }
    }
}

void Canvas3D::mouseMoveEvent(QMouseEvent* event) {
    const QPointF pos = event->position();
    if (pan_) {
        camera_.pan(pos - *pan_);
        pan_ = pos;
        fitted_ = false;
        moved();
        return;
    }
    if (orbit_) {
        camera_.orbit(pos - *orbit_);
        orbit_ = pos;
        fitted_ = false;
        moved();
        return;
    }
    cursor_ = pos;
    hovering_ = true;
    if (windowFrom_ && (event->buttons() & Qt::LeftButton) &&
        std::hypot(pos.x() - windowFrom_->x(), pos.y() - windowFrom_->y()) > 4)
        windowing_ = true;
    if (document_->pasting()) pointPaste(pos);
    if (const auto at = current(); at && at->ok) emit cursorMoved(at->point.x, at->point.y, at->point.z);
    // Só o que acompanha o mouse muda: a imagem guardada continua valendo.
    update();
    emit stateChanged();
}

void Canvas3D::mouseReleaseEvent(QMouseEvent* event) {
    // Botão direito sem arrastar encerra a sequência de barras.
    const QPointF moved = event->position() - pressed_;
    if (event->button() == Qt::RightButton && orbit_ && std::hypot(moved.x(), moved.y()) < 4 && start_) cancel();
    const bool moving = pan_ || orbit_;
    pan_.reset();
    orbit_.reset();
    if (moving) this->moved();  // agora completo
    if (event->button() == Qt::LeftButton) {
        if (windowing_ && windowFrom_)
            selectWindow(*windowFrom_, event->position(), event->modifiers() & Qt::ShiftModifier);
        else if (windowFrom_)
            pickPanel(event->position(), event->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier));
        windowFrom_.reset();
        windowing_ = false;
        this->moved();
    }
}

void Canvas3D::wheelEvent(QWheelEvent* event) {
    camera_.zoomAt(event->position(), std::pow(1.2, event->angleDelta().y() / 120.0));
    fitted_ = false;
    if (!settle_) {
        settle_ = new QTimer(this);
        settle_->setSingleShot(true);
        settle_->setInterval(180);
        connect(settle_, &QTimer::timeout, this, [this] { moved(); });
    }
    settle_->start();
    moved();
}

void Canvas3D::paintEvent(QPaintEvent*) {
    camera_.setViewport(size());
    const qreal ratio = devicePixelRatioF();
    if (sceneStale_ || scene_.size() != size() * ratio) {
        if (scene_.size() != size() * ratio) scene_ = QPixmap(size() * ratio);
        scene_.setDevicePixelRatio(ratio);
        QElapsedTimer clock;
        clock.start();
        scene_.fill(Qt::white);
        QPainter scene(&scene_);
        scene.setFont(font());
        scene.setRenderHint(QPainter::Antialiasing);
        const bool moving = lightFrame();
        drawScene(scene);
        sceneStale_ = false;
        // Tela grande ou computador lento: os quadros em movimento saem com menos pontos, e o parado, com todos.
        if (moving) {
            const auto spent = clock.elapsed();
            if (spent > 33) motion_ = std::max(0.5, motion_ * 0.8);
            else if (spent < 14) motion_ = std::min(1.0, motion_ * 1.1);
        }
        ++renders_;
    }
    QPainter p(this);
    p.drawPixmap(0, 0, scene_);
    p.setRenderHint(QPainter::Antialiasing);
    readout_.clear();
    drawTarget(p);
    drawReadout(p);
    drawCursor(p);
    if (document_->model().nodes().empty() && document_->model().works().empty() && !start_) {
        p.setPen(Qt::gray);
        p.drawText(rect().adjusted(20, 20, -20, -20), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
                   tr("Escolha Elemento (E) e clique, ou digite as coordenadas e tecle Enter."));
    }
    p.setFont(font());
    drawGhost(p, *document_, [this](Point3 q) { return camera_.toScreen(q); });
    if (windowing_ && windowFrom_ && cursor_) drawWindow(p, *windowFrom_, *cursor_);
}

bool Canvas3D::lightFrame() const {
    constexpr std::size_t kLarge = 120;
    const auto& m = document_->model();
    return (orbit_ || pan_ || (settle_ && settle_->isActive())) && m.elements().size() + m.loads().size() + m.slabs().size() > kLarge;
}

void Canvas3D::drawScene(QPainter& p) {
    written_.clear(), near_.clear(), placed_ = 0;
    queued_.clear();
    labels_.clear();
    slabAreas_.clear();
    footingAreas_.clear();
    stairAreas_.clear();
    workAreas_.clear();
    hidden_ = 0;
    solidImage_.clear();
    bake();
    if (skeleton_) {
        loadAreas_.clear();
        drawGrid(p);
        drawUnderlays(p);
        drawStructure(p);
        drawAxes(p);
        return;
    }
    if (!shape_.empty()) {
        loadAreas_.clear();
        drawGrid(p);
        drawStructure(p);
        drawShape(p);
        drawAxes(p);
        return;
    }
    drawGrid(p);
    drawUnderlays(p);
    drawSolids(p);
    drawFootings(p);
    if (lightFrame()) {
        // Em movimento tudo continua à vista, menos os textos; as formas vão juntas, numa imagem só.
        loadAreas_.clear();
        drawStairs(p);
        drawWorks(p);
        raster_.begin(width(), height(), p.device()->devicePixelRatioF() * motion_);
        drawScenery(raster_);
        drawReactions(p, &raster_);
        if (showLoads_) drawLoads(p, &raster_);
        drawResults(p, &raster_);
        stamp(p, raster_);
        drawColumnMarks(p);
        drawSupports(p);
        drawFaceMarks(p);
        drawLegend(p);
        return drawAxes(p);
    }
    drawSlabs(p);
    drawStairs(p);
    drawWorks(p);
    drawDiagrams(p);
    drawStructure(p);
    drawFaceMarks(p);
    loadAreas_.clear();
    drawResults(p);
    reserveLegend(p);
    // Quem rotula primeiro escolhe o lugar: com diagramas na tela, os valores
    // deles; depois as reações e as cargas.
    if (diagrams_) {
        if (showValues_) drawDiagramValues(p);
        drawReactions(p);
        if (showLoads_) drawLoads(p);
    } else {
        if (showAlerts_) drawAlerts(p);
        if (showLoads_) drawLoads(p);
        drawReactions(p);
    }
    drawLabels(p);
    drawLegend(p);
    drawAxes(p);
}

void Canvas3D::paintScene(QPainter& p) {
    camera_.setViewport(size());
    p.fillRect(rect(), Qt::white);
    p.setFont(font());
    p.setRenderHint(QPainter::Antialiasing);
    dataStale_ = looksStale_ = true;  // a figura pode ser pedida com outro estado do documento
    drawScene(p);
    sceneStale_ = true;
}

void Canvas3D::setShape(std::vector<solver::Piece3d> shape, const QString& title) {
    if (shape.empty() && shape_.empty()) return;
    shape_ = std::move(shape);
    title_ = title;
    phase_ = 0;
    if (shape_.empty()) setAnimated(false);
    redraw();
}

void Canvas3D::setAnimated(bool on) {
    if (!animation_) {
        if (!on) return;
        animation_ = new QTimer(this);
        animation_->setInterval(40);
        connect(animation_, &QTimer::timeout, this, [this] {
            if (!isVisible()) return;
            phase_ = std::fmod(phase_ + 2 * std::numbers::pi / 40, 2 * std::numbers::pi);
            moved();
        });
    }
    if (on && !shape_.empty()) {
        animation_->start();
    } else {
        animation_->stop();
        if (phase_ != 0) phase_ = 0, redraw();
    }
}

bool Canvas3D::animated() const { return animation_ && animation_->isActive(); }

void Canvas3D::drawShape(QPainter& p) const {
    const auto& m = document_->model();
    if (m.nodes().empty()) return;
    // O maior deslocamento da forma (igual a 1) aparece com 8% da estrutura.
    double size = 1;
    const auto first = m.nodes().begin()->first;
    for (const auto& [id, n] : m.nodes()) size = std::max(size, view::norm(m.point3d(id) - m.point3d(first)));
    const double scale = 0.08 * size * std::cos(phase_);
    p.setPen(QPen(QColor(205, 70, 20), 2.5));
    p.setBrush(Qt::NoBrush);
    std::map<int, solver::LocalAxes> axes;
    for (const auto& piece : shape_) {
        if (!m.elements().count(piece.element) || !visibleElement(piece.element)) continue;
        auto found = axes.find(piece.element);
        if (found == axes.end()) found = axes.emplace(piece.element, solver::localAxes(m, piece.element)).first;
        const auto& frame = found->second;
        QPolygonF line;
        for (int i = 0; i <= 8; ++i) {
            const double s = piece.s0 + (piece.s1 - piece.s0) * i / 8;
            const auto u = piece.moved(s);
            line << camera_.toScreen(m.pointOn3d(piece.element, s) +
                                     (frame.x * u[0] + frame.y * u[1] + frame.z * u[2]) * scale);
        }
        p.drawPolyline(line);
    }
    p.setPen(kInk);
    p.drawText(rect().adjusted(10, 8, -10, -8), Qt::AlignTop | Qt::AlignHCenter | Qt::TextWordWrap, title_);
}

void Canvas3D::drawGrid(QPainter& p) const {
    // A grade mostra o plano de trabalho: o da coordenada travada (Z primeiro).
    const auto locks = absoluteLocks();
    const int normal = locks.z ? 2 : locks.y ? 1 : locks.x ? 0 : 2;
    const double value = normal == 2 ? locks.z.value_or(0) : normal == 1 ? *locks.y : *locks.x;
    const int u = normal == 0 ? 1 : 0, v = normal == 2 ? 1 : 2;
    double low[3] = {0, 0, 0}, high[3] = {0, 0, 0};
    for (const auto& [id, n] : document_->model().nodes()) {
        const Point3 q = document_->model().point3d(id);
        const double c[3] = {q.x, q.y, q.z};
        for (int i = 0; i < 3; ++i) low[i] = std::min(low[i], c[i]), high[i] = std::max(high[i], c[i]);
    }
    double step = std::max(document_->snap().spacing, 0.01);
    const double margin = 4;
    const double span = std::max(high[u] - low[u], high[v] - low[v]) + 2 * margin;
    while (step * camera_.scale() < 12 || span / step > 120) step *= 2;
    const auto corner = [&](double a, double b) {
        double c[3];
        c[normal] = value;
        c[u] = a;
        c[v] = b;
        return camera_.toScreen({c[0], c[1], c[2]});
    };
    const double u0 = std::floor((low[u] - margin) / step) * step, u1 = std::ceil((high[u] + margin) / step) * step;
    const double v0 = std::floor((low[v] - margin) / step) * step, v1 = std::ceil((high[v] + margin) / step) * step;
    p.setPen(QPen(kGrid, 1));
    for (int i = 0; u0 + i * step <= u1 + 1e-9; ++i) p.drawLine(corner(u0 + i * step, v0), corner(u0 + i * step, v1));
    for (int i = 0; v0 + i * step <= v1 + 1e-9; ++i) p.drawLine(corner(u0, v0 + i * step), corner(u1, v0 + i * step));
}

// Lajes: painéis translúcidos pelos quatro cantos; depois do cálculo, as que não
// atendem ficam avermelhadas (se os avisos estiverem ligados).
void Canvas3D::drawSlabs(QPainter& p) const {
    const auto& m = document_->model();
    slabAreas_.clear();
    for (const auto& slab : bake_.slabs) {
        const int id = slab.id;
        QPainterPath outline;
        outline.setFillRule(Qt::OddEvenFill);
        for (const auto& loop : slab.loops) {
            QPolygonF out;
            for (const Point3& q : loop) out << camera_.toScreen(q);
            outline.addPolygon(out), outline.closeSubpath();
        }
        const bool bad = slab.bad, chosen = document_->selectedSlabs().contains(id);
        Panel panel{id, {}, 0};
        panel.area = outline;
        const auto& middle = slab.middle;
        panel.depth = camera_.depth(middle);
        slabAreas_.push_back(panel);
        const bool solid = solids_ & SolidSlabs;
        p.setPen(QPen(bad ? QColor(200, 60, 50) : QColor(130, 145, 165), 1, Qt::DashLine));
        p.setBrush(bad ? QColor(225, 90, 75, 55) : QColor(120, 145, 180, 45));
        if (chosen) p.setPen(QPen(kSelected, 3)), p.setBrush(QColor(230, 126, 34, 60));
        if (!solid) p.drawPath(outline);
        const QPointF centre = camera_.toScreen(middle);
        const auto* front = solid ? solidUnder(centre) : nullptr;
        // Uma seta para cada lado que recebe a laje. Na vista do esqueleto e girando, não.
        if (!skeleton_ && (!solid || (front && *front == view::SolidItem{view::SolidKind::Slab, id})))
            drawBearing(p, slab.widest, slab.sides, [&](double x, double y) { return camera_.toScreen({x, y, slab.z}); }, {30, 16},
                        bad ? QColor(170, 30, 30) : QColor(35, 80, 140));
        if (m.slabs().size() <= 120 && (!solid || (front && *front == view::SolidItem{view::SolidKind::Slab, id}))) {
            p.setPen(bad ? QColor(170, 30, 30) : QColor(80, 95, 115));
            p.drawText(QRectF(centre - QPointF(30, 9), QSizeF(60, 18)), Qt::AlignCenter, QString("L%1").arg(id));
        }
    }
    p.setBrush(Qt::NoBrush);
}

// Sapatas: o bloco abaixo do nó. Vermelhas se não atendem (com os avisos ligados).
void Canvas3D::drawFootings(QPainter& p) const {
    const auto& m = document_->model();
    footingAreas_.clear();
    for (const auto& [id, f] : m.footings()) {
        if (!document_->footingShown(f) || !inView(f.node)) continue;
        const Point3 top = m.point3d(f.node);
        const bool bad = showAlerts_ && document_->solved() && !document_->footingDesigns().at(id).ok();
        const bool chosen = document_->selectedFootings().contains(id);
        Panel panel{id, {}, camera_.depth(top)};
        p.setPen(QPen(chosen ? kSelected : bad ? QColor(200, 60, 50) : QColor(120, 112, 98), chosen ? 2.5 : 1));
        p.setBrush(bad ? QColor(225, 90, 75, 40) : QColor(170, 160, 140, 45));
        double lowest = 0;
        for (const auto& part : view::footingParts(m, f)) {
            lowest = std::min(lowest, part.pile ? 0 : part.low);
            const auto corner = [&](std::size_t i, double z) {
                const auto& q = (z == part.high && !part.top.empty() ? part.top : part.outline)[i % part.outline.size()];
                return camera_.toScreen({top.x + q[0], top.y + q[1], top.z + z});
            };
            const std::size_t count = part.outline.size();
            std::vector<QPolygonF> faces(2);
            for (std::size_t i = 0; i < count; ++i) {
                faces[0] << corner(i, part.high), faces[1] << corner(i, part.low);
                if (!part.pile) faces.push_back({corner(i, part.high), corner(i + 1, part.high), corner(i + 1, part.low), corner(i, part.low)});
            }
            for (const auto& shape : faces) {
                if (!(solids_ & SolidFootings)) p.drawPolygon(shape);
                if (part.pile) continue;
                QPainterPath piece;
                piece.addPolygon(shape);
                piece.closeSubpath();
                panel.area.setFillRule(Qt::WindingFill);
                panel.area = panel.area.united(piece);
            }
        }
        footingAreas_.push_back(panel);
        if (solidImage_.covers(top + Point3{0, 0, lowest}, camera_, 0.5 * std::hypot(f.a, f.b) + 0.6)) continue;
        const QRectF box = panel.area.boundingRect();
        p.setPen(bad ? QColor(170, 30, 30) : QColor(95, 85, 70));
        p.drawText(QRectF(box.center().x() - 30, box.bottom(), 60, 16), Qt::AlignCenter, QString::fromStdString(foundations::nameOf(f)));
        written_ << QRectF(box.center().x() - 12, box.bottom(), 24, 16);
    }
    p.setBrush(Qt::NoBrush);
}

// Escadas com os degraus e poços de elevador tracejados. Vermelhos se não atendem.
void Canvas3D::drawWorks(QPainter& p) const {
    workAreas_.clear();
    if (show_ != Show::All) return;
    const auto& m = document_->model();
    for (const auto& d : document_->workDesigns()) {
        if (!document_->workShown(d.id)) continue;
        const auto solid = view::workSolid(m, m.works().at(d.id));
        const bool bad = showAlerts_ && !d.ok(), chosen = document_->selectedWorks().contains(d.id);
        p.setPen(QPen(chosen ? kSelected : bad ? QColor(200, 60, 50) : QColor(95, 125, 95), chosen ? 2 : 1));
        p.setBrush(chosen ? QColor(230, 126, 34, 30) : bad ? QColor(225, 90, 75, 30) : QColor(150, 180, 150, 30));
        Panel panel{d.id, {}, 0};
        panel.area.setFillRule(Qt::WindingFill);
        Point3 middle, highest{0, 0, -1e30};
        double count = 0;
        for (const auto& face : solid.faces) {
            QPolygonF shape;
            for (const auto& q : face.corners) {
                shape << camera_.toScreen(q);
                middle = {middle.x + q.x, middle.y + q.y, middle.z + q.z}, ++count;
                if (q.z > highest.z) highest = q;
            }
            if (!(solids_ & SolidWorks)) p.drawPolygon(shape);
            QPainterPath part;
            part.addPolygon(shape);
            part.closeSubpath();
            panel.area = panel.area.united(part);
        }
        middle = {middle.x / count, middle.y / count, middle.z / count};
        panel.depth = camera_.depth(middle);
        if (!solidImage_.covers({middle.x, middle.y, highest.z}, camera_)) {
            p.setPen(bad ? QColor(170, 30, 30) : QColor(50, 90, 50));
            const QPointF at = camera_.toScreen({middle.x, middle.y, highest.z});
            const QRectF where(at.x() - 30, at.y() - 20, 60, 18);
            p.drawText(where, Qt::AlignCenter, QString::fromStdString(d.name));
            written_ << where.adjusted(12, 2, -12, -2);
        }
        workAreas_.push_back(std::move(panel));
    }
    p.setBrush(Qt::NoBrush);
}

void Canvas3D::drawStairs(QPainter& p) const {
    const auto& m = document_->model();
    stairAreas_.clear();
    const auto label = [&](const QRectF& box, const QString& text, bool bad) {
        p.setPen(bad ? QColor(170, 30, 30) : QColor(95, 75, 45));
        const QRectF at(box.center().x() - 30, box.center().y() - 9, 60, 18);
        p.drawText(at, Qt::AlignCenter, text);
        written_ << at.adjusted(12, 2, -12, -2);
    };
    for (const auto& d : document_->stairDesigns()) {
        const auto& stair = m.stairs().at(d.id);
        if (!document_->stairShown(d.id) || !inView(stair.node)) continue;
        const auto plan = d.plan.panels.empty() ? stairs::layout(m, stair, false, false) : d.plan;
        const bool bad = showAlerts_ && !d.ok(), chosen = document_->selectedStairs().contains(d.id);
        const QPen edge(chosen ? kSelected : bad ? QColor(200, 60, 50) : QColor(150, 120, 75), chosen ? 2.5 : 1.2);
        Panel panel{d.id, {}, 0};
        panel.area.setFillRule(Qt::WindingFill);
        for (const auto& q : plan.panels) {
            // A cota varia no sentido da subida.
            const auto corner = [&](double x, double y) {
                const double t = q.direction < 0 ? 0 : q.direction == 0 ? (x - q.x0) / (q.x1 - q.x0) : q.direction == 1 ? (y - q.y0) / (q.y1 - q.y0)
                               : q.direction == 2 ? (q.x1 - x) / (q.x1 - q.x0) : (q.y1 - y) / (q.y1 - q.y0);
                return camera_.toScreen({x, y, q.z0 + t * (q.z1 - q.z0)});
            };
            const QPolygonF shape{corner(q.x0, q.y0), corner(q.x1, q.y0), corner(q.x1, q.y1), corner(q.x0, q.y1)};
            p.setPen(edge);
            p.setBrush(chosen ? QColor(230, 126, 34, 70) : bad ? QColor(225, 90, 75, 60) : QColor(205, 180, 135, 90));
            const bool solid = solids_ & SolidStairs;
            if (!solid) p.drawPolygon(shape);
            p.setPen(QPen(edge.color(), 0.8));
            for (int i = 1; i < q.treads && !solid; ++i) {
                const double t = static_cast<double>(i) / q.treads;
                const double x = q.x0 + t * (q.x1 - q.x0), y = q.y0 + t * (q.y1 - q.y0);
                if (q.direction % 2 == 0) p.drawLine(corner(x, q.y0), corner(x, q.y1));
                else p.drawLine(corner(q.x0, y), corner(q.x1, y));
            }
            QPainterPath part;
            part.addPolygon(shape);
            part.closeSubpath();
            panel.area = panel.area.united(part);
            panel.depth += camera_.depth({(q.x0 + q.x1) / 2, (q.y0 + q.y1) / 2, (q.z0 + q.z1) / 2}) / static_cast<double>(plan.panels.size());
        }
        if (plan.panels.empty()) continue;
        const auto& first = plan.panels.front();
        if (!solidImage_.covers({(first.x0 + first.x1) / 2, (first.y0 + first.y1) / 2, std::max(first.z0, first.z1)}, camera_))
            label(panel.area.boundingRect(), QString("ESC%1").arg(d.id), bad);
        stairAreas_.push_back(std::move(panel));
    }
    for (const auto& c : document_->elevatorChecks()) {
        const auto& e = m.elevators().at(c.id);
        if (!document_->stairShown(-c.id) || !inView(e.corners[0]) || !(c.rect.lx() > 0)) continue;
        const bool bad = showAlerts_ && !c.ok(), chosen = document_->selectedStairs().contains(-c.id);
        const auto corner = [&](int k, double z) {
            return camera_.toScreen({k == 0 || k == 3 ? c.rect.x0 : c.rect.x1, k < 2 ? c.rect.y0 : c.rect.y1, z});
        };
        p.setPen(QPen(chosen ? kSelected : bad ? QColor(200, 60, 50) : QColor(110, 110, 140), chosen ? 2.5 : 1, Qt::DashLine));
        p.setBrush(chosen ? QColor(230, 126, 34, 60) : QColor(150, 150, 190, 60));
        const QPolygonF top{corner(0, c.rect.z), corner(1, c.rect.z), corner(2, c.rect.z), corner(3, c.rect.z)};
        p.drawPolygon(top);
        p.drawLine(top[0], top[2]), p.drawLine(top[1], top[3]);
        for (int k = 0; k < 4; ++k) {
            p.drawLine(top[k], corner(k, c.bottom));
            p.drawLine(corner(k, c.bottom), corner((k + 1) % 4, c.bottom));
        }
        Panel panel{-c.id, {}, camera_.depth({(c.rect.x0 + c.rect.x1) / 2, (c.rect.y0 + c.rect.y1) / 2, c.rect.z})};
        panel.area.addPolygon(top);
        panel.area.closeSubpath();
        label(panel.area.boundingRect(), QString("EL%1").arg(c.id), bad);
        stairAreas_.push_back(std::move(panel));
    }
    p.setBrush(Qt::NoBrush);
}

// Cor do aviso de uma barra, se houver: tensão vale mais que flecha.
std::optional<QColor> Canvas3D::warningColour(int id) const {
    const auto found = bake_.warnings.find(id);
    return found == bake_.warnings.end() ? std::nullopt : std::optional(found->second);
}

const Canvas3D::BarLook& Canvas3D::lookOf(int id) const {
    static const BarLook usual;
    const auto found = bake_.looks.find(id);
    return found == bake_.looks.end() ? usual : found->second;
}

Canvas3D::BarLook Canvas3D::computeLook(int id) const {
    const auto& m = document_->model();
    BarLook look{kInk, 3, true};
    const auto use = [&look](const QColor& colour, double width) { look = {colour, width, false}; };
    if (const auto share = barShares_.find(id); share != barShares_.end() && share->second > 0)
        use(Canvas::stressColor(share->second), 4);
    double offset = 0;
    if (const auto* design = designOf(id, &offset); design && stressColors_ && !skeleton_) {
        double worst = design->ok() ? 0 : 2;
        for (const auto& st : design->stations)
            if (st.x >= offset - 1e-9 && st.x <= offset + m.length(id) + 1e-9)
                worst = std::max({worst, st.momentRatio(), st.shearRatio(), st.torsionRatio()});
        use(utilizationColor(worst), 6);
    } else if (const double share = columnUse(id); share >= 0 && stressColors_ && !skeleton_) {
        use(utilizationColor(share), 6);
    } else if (const auto* steel = document_->steelAt(id); steel && steel->verified() && stressColors_ && !skeleton_) {
        use(utilizationColor(steel->ok() ? std::min(steel->ratio, 1.0) : 2), 6);
    }
    // Sem a escala de cores, a própria barra leva a cor do aviso.
    if (const auto warning = warningColour(id); warning && barShares_.empty()) use(*warning, 7);
    if (document_->selectedElements().contains(id)) use(kSelected, std::max(look.width, 5.0));
    return look;
}

void Canvas3D::setSolids(unsigned solids) {
    if (solids_ == solids) return;
    solids_ = solids;
    redraw();
}

bool Canvas3D::nodeDrawn(int id) const {
    if (solidBars_.empty() || tool_ != Canvas::Tool::Select || document_->pasting()) return true;
    return std::binary_search(bake_.nodes.begin(), bake_.nodes.end(), id);
}

std::uint32_t Canvas3D::solidColour(const view::SolidItem& item) const {
    using Kind = view::SolidKind;
    const auto& m = document_->model();
    const int id = item.id;
    const bool judged = showAlerts_ && document_->solved();
    const QColor failing(222, 120, 108);
    const QColor colour = [&]() -> QColor {
        switch (item.kind) {
        case Kind::Beam:
        case Kind::Column: {
            const auto& look = lookOf(id);
            if (!look.plain) return look.colour;
            const auto material = m.materials().find(m.elements().at(id).material);
            if (material != m.materials().end() && !model::looksConcrete(material->second)) return QColor(140, 165, 195);
            return item.kind == Kind::Column ? QColor(165, 174, 184) : QColor(192, 200, 209);
        }
        case Kind::Slab: {
            const auto slab = std::find_if(bake_.slabs.begin(), bake_.slabs.end(), [id](const SlabInk& s) { return s.id == id; });
            return document_->selectedSlabs().contains(id) ? kSelected : slab != bake_.slabs.end() && slab->bad ? failing : QColor(222, 227, 233);
        }
        case Kind::Footing:
            return document_->selectedFootings().contains(id) ? kSelected : judged && !document_->footingDesigns().at(id).ok() ? failing : QColor(203, 193, 172);
        case Kind::Stair:
            for (const auto& d : document_->stairDesigns())
                if (d.id == id) return document_->selectedStairs().contains(id) ? kSelected : showAlerts_ && !d.ok() ? failing : QColor(219, 200, 160);
            break;
        case Kind::Joint:
            for (const auto& d : document_->jointDesigns())
                if (d.id == id) return showAlerts_ && !d.ok() ? failing : QColor(226, 178, 92);
            break;
        case Kind::Work:
            for (const auto& d : document_->workDesigns())
                if (d.id == id) return document_->selectedWorks().contains(id) ? kSelected : showAlerts_ && !d.ok() ? failing : QColor(188, 200, 186);
            break;
        }
        return kInk;
    }();
    return static_cast<std::uint32_t>(colour.rgb());
}

void Canvas3D::bake() {
    const auto& m = document_->model();
    const bool plain = skeleton_ || !shape_.empty();  // sem resultados na tela
    if (dataStale_) {
        ++bakes_;
        bake_ = {};
        bake_.members = shownMembers();
        if (plain) colors_.clear(), barShares_.clear();
        else prepareColors();
        prepareDiagrams();
        if (showAlerts_ && !skeleton_) {
            const QColor stress = Canvas::alertColor(Canvas::Alert::Stress), sag = Canvas::alertColor(Canvas::Alert::Deflection);
            for (const auto& w : document_->deflectionWarnings())
                for (int id : w.elements) bake_.warnings[id] = sag;
            for (const auto& w : document_->stressWarnings()) bake_.warnings[w.element] = stress;
            for (const auto& d : document_->steelDesigns())
                if (d.verified() && !d.ok())
                    for (int id : d.elements) bake_.warnings[id] = stress;
        }
        std::set<int> failing;
        if (!m.slabs().empty() && showAlerts_ && document_->solved())
            for (const auto& d : document_->slabDesigns())
                if (!d.ok()) failing.insert(d.id);
        for (const auto& [id, slab] : m.slabs()) {
            if (!document_->slabShown(slab) || !inView(slab)) continue;
            const auto shape = slabs::region(m, slab);
            if (!shape) continue;
            SlabInk ink;
            ink.id = id, ink.z = shape->z, ink.bad = failing.count(id) > 0;
            const auto place = [&](const std::vector<model::PlanPoint>& loop) {
                std::vector<Point3> out;
                for (const auto& q : loop) out.push_back({q[0], q[1], shape->z});
                ink.loops.push_back(std::move(out));
            };
            place(shape->outline);
            for (const auto& hole : shape->holes) place(hole);
            // O nome vai na maior parte da laje; num retângulo, no centro.
            const auto parts = shape->parts();
            ink.widest = *std::max_element(parts.begin(), parts.end(), [](const auto& a, const auto& b) { return a.lx() * a.ly() < b.lx() * b.ly(); });
            ink.middle = {(ink.widest.x0 + ink.widest.x1) / 2, (ink.widest.y0 + ink.widest.y1) / 2, shape->z};
            if (!skeleton_) ink.sides = slabs::supportSides(m, slab);
            bake_.slabs.push_back(std::move(ink));
        }
        if (!plain) bakeDeformed(), bakeCurves(), bakeSolids();
        else solidBars_.clear();
    }
    if (dataStale_ || looksStale_) {
        bake_.looks.clear();
        for (const auto& [id, e] : m.elements()) bake_.looks.emplace(id, computeLook(id));
        for (auto& solid : bake_.solids) solid.colour = solidColour(solid.item);
        // Barras de cada nó de uma vez: perguntar nó a nó percorreria todas as barras a cada um.
        std::unordered_map<int, bool> covered;
        for (const auto& [id, e] : m.elements()) {
            const bool hidden = solidBars_.count(id) || !visibleElement(id);
            for (int node : {e.start, e.end}) {
                const auto [at, fresh] = covered.emplace(node, hidden);
                if (!fresh) at->second = at->second && hidden;
            }
        }
        bake_.nodes.clear();
        const bool all = solidBars_.empty() || tool_ != Canvas::Tool::Select || document_->pasting();
        for (const auto& [id, n] : m.nodes()) {
            if (!visibleNode(id)) continue;
            const auto at = covered.find(id);
            if (all || document_->selectedNodes().contains(id) || m.hinges().count(id) || (at != covered.end() && !at->second)) bake_.nodes.push_back(id);
        }
    }
    dataStale_ = looksStale_ = false;
}

void Canvas3D::bakeSolids() {
    solidBars_.clear();
    if (!solids_) return;
    const auto& m = document_->model();
    auto& all = bake_.solids;
    const auto addBar = [&](int id, view::Solid solid) {
        if (solid.faces.empty()) return;  // sem medidas: fica o eixo
        solidBars_.insert(id);
        all.push_back(std::move(solid));
    };
    for (const auto& [id, e] : m.elements())
        if (visibleElement(id) && (solids_ & (m.level(id) ? SolidBeams : SolidColumns))) addBar(id, view::barSolid(m, id));
    if (solids_ & SolidColumns)
        for (const auto& [id, at] : columnMarks()) addBar(id, view::columnCut(m, id, at.z));
    if (solids_ & SolidSlabs)
        for (const auto& [id, slab] : m.slabs())
            if (document_->slabShown(slab) && inView(slab)) all.push_back(view::slabSolid(m, id));
    if (solids_ & SolidFootings)
        for (const auto& [id, f] : m.footings()) {
            if (!document_->footingShown(f) || !inView(f.node)) continue;
            all.push_back(view::footingSolid(m, id));
        }
    if (solids_ & SolidStairs)
        for (const auto& d : document_->stairDesigns()) {
            const auto& stair = m.stairs().at(d.id);
            if (!document_->stairShown(d.id) || !inView(stair.node)) continue;
            all.push_back(view::stairSolid(d.id, d.plan.panels.empty() ? stairs::layout(m, stair, false, false) : d.plan,
                                           stair.thickness));
        }
    if (solids_ & (SolidBeams | SolidColumns))
        for (const auto& d : document_->jointDesigns()) {
            const auto& joint = m.joints().at(d.id);
            if (!inView(joint.node) || std::none_of(d.bars.begin(), d.bars.end(), [&](int id) { return visibleElement(id); })) continue;
            all.push_back(view::jointSolid(d));
        }
    if ((solids_ & SolidWorks) && show_ == Show::All)
        for (const auto& d : document_->workDesigns()) {
            if (!document_->workShown(d.id)) continue;
            all.push_back(view::workSolid(m, m.works().at(d.id)));
        }
}

void Canvas3D::drawSolids(QPainter& p) const {
    if (bake_.solids.empty()) return;
    // O dobro da resolução suaviza as linhas; girando ou arrastando, vale a rapidez.
    const double device = p.device()->devicePixelRatioF();
    const double pixels = width() * device * height() * device;
    const bool moving = orbit_ || pan_ || (settle_ && settle_->isActive());
    const double finer = moving ? (lightFrame() ? motion_ : 1) : pixels > 5e6 ? 1 : 2;
    const int across = static_cast<int>(std::ceil(width() * device * finer)), down = static_cast<int>(std::ceil(height() * device * finer));
    solidImage_.begin(across, down, device * finer);
    solidImage_.draw(bake_.solids, camera_);
    const QImage image(reinterpret_cast<const uchar*>(solidImage_.pixels().data()), across, down, across * 4, QImage::Format_ARGB32);
    const QRectF target(0, 0, across / (device * finer), down / (device * finer));
    if (finer > 1) p.drawImage(target, image.scaled(across / 2, down / 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    else {
        p.setRenderHint(QPainter::SmoothPixmapTransform, finer < 1);
        p.drawImage(target, image);
        p.setRenderHint(QPainter::SmoothPixmapTransform, false);
    }
}

void Canvas3D::stamp(QPainter& p, view::Raster& raster) const {
    if (raster.empty()) return;
    const auto& pixels = raster.finish();
    const QImage image(reinterpret_cast<const uchar*>(pixels.data()), raster.width(), raster.height(), raster.width() * 4, QImage::Format_ARGB32_Premultiplied);
    const bool same = std::abs(raster.detail() - p.device()->devicePixelRatioF()) < 1e-9;
    if (!same) p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(QRectF(0, 0, raster.width() / raster.detail(), raster.height() / raster.detail()), image);
    if (!same) p.setRenderHint(QPainter::SmoothPixmapTransform, false);
}

void Canvas3D::drawScenery(view::Raster& raster) const {
    const auto& m = document_->model();
    std::vector<QPointF> loop;
    if (!(solids_ & SolidSlabs))
        for (const auto& slab : bake_.slabs) {
            const bool chosen = document_->selectedSlabs().contains(slab.id);
            // As aberturas entram no mesmo polígono, no sentido contrário: a ida e a volta até elas se anulam.
            loop.clear();
            double turn = 0;
            for (std::size_t k = 0; k < slab.loops.size(); ++k) {
                const auto& ring = slab.loops[k];
                double area = 0;
                for (std::size_t i = 0; i < ring.size(); ++i) {
                    const auto &a = ring[i], &b = ring[(i + 1) % ring.size()];
                    area += a.x * b.y - b.x * a.y;
                }
                if (k == 0) turn = area;
                const bool back = k > 0 && area * turn > 0;
                const std::size_t home = 0;
                for (std::size_t i = 0; i <= ring.size(); ++i) loop.push_back(camera_.toScreen(ring[(back ? ring.size() * 2 - i : i) % ring.size()]));
                if (k > 0) loop.push_back(loop[home]);
            }
            raster.polygon(loop, chosen ? QColor(230, 126, 34, 60).rgba() : slab.bad ? QColor(225, 90, 75, 55).rgba() : QColor(120, 145, 180, 45).rgba());
            for (const auto& ring : slab.loops) {
                loop.clear();
                for (std::size_t i = 0; i <= ring.size(); ++i) loop.push_back(camera_.toScreen(ring[i % ring.size()]));
                raster.polyline(loop.data(), loop.size(), chosen ? 3 : 1, (chosen ? kSelected : slab.bad ? QColor(200, 60, 50) : QColor(130, 145, 165)).rgba(), !chosen);
            }
        }
    drawCurves(raster);
    const bool outlined = showAlerts_ && !diagrams_ && !barShares_.empty();
    for (const bool halo : {true, false}) {
        if (halo && !outlined) continue;
        for (const auto& [id, e] : m.elements()) {
            if (solidBars_.count(id) || !visibleElement(id)) continue;
            const auto warning = halo ? warningColour(id) : std::nullopt;
            if (halo && !warning) continue;
            const auto& look = lookOf(id);
            raster.line(camera_.toScreen(m.point3d(e.start)), camera_.toScreen(m.point3d(e.end)), halo ? 11 : look.width, (halo ? *warning : look.colour).rgba(), true);
        }
    }
    for (const int id : bake_.nodes) {
        const QPointF at = camera_.toScreen(m.point3d(id));
        const bool hinge = m.hinges().count(id) > 0;
        const double r = hinge ? 6 : 4.5;
        QPointF ring[8];
        for (int k = 0; k < 8; ++k) ring[k] = at + QPointF(r * std::cos(k * std::numbers::pi / 4), r * std::sin(k * std::numbers::pi / 4));
        const QColor ink = document_->selectedNodes().contains(id) ? kSelected : kInk;
        raster.polygon(ring, 8, ink.rgba());
        if (!hinge) continue;
        for (auto& q : ring) q = at + (q - at) * 0.65;
        raster.polygon(ring, 8, 0xffffffffu);
    }
}

// Na planta, o quadrado e o nome de cada pilar que passa pela cota; também com a vista em movimento.
void Canvas3D::drawColumnMarks(QPainter& p) const {
    if (show_ != Show::Plan) return;
    const auto& m = document_->model();
    // Pilar que chega e pilar que continua ficam no mesmo quadrado: "E1/E4".
    struct Mark {
        QPointF at;
        QStringList names;
        bool selected = false, solid = false;
    };
    std::vector<Mark> marks;
    for (const auto& [id, at] : columnMarks()) {
        const QPointF c = camera_.toScreen(at);
        auto mark = std::find_if(marks.begin(), marks.end(),
                                 [&](const Mark& other) { return (other.at - c).manhattanLength() < 2; });
        if (mark == marks.end()) mark = marks.insert(marks.end(), Mark{c, {}, false, false});
        mark->names << QString::fromStdString(m.elementName(id));
        mark->solid = mark->solid || solidBars_.count(id) > 0;
        mark->selected = mark->selected || document_->selectedElements().contains(id);
    }
    for (const auto& mark : marks) {
        p.setPen(QPen(mark.selected ? kSelected : kInk, 2));
        p.setBrush(QColor(170, 176, 186));
        if (!mark.solid) p.drawRect(QRectF(mark.at - QPointF(7, 7), QSizeF(14, 14)));
        p.setPen(kInk);
        p.drawText(mark.at + QPointF(9, 16), mark.names.join('/'));
    }
}

void Canvas3D::drawStructure(QPainter& p) const {
    const auto& m = document_->model();
    const bool labels = m.elements().size() <= 150;
    drawColumnMarks(p);
    // Sem diagramas e com a escala ligada, o aviso vira um contorno: a cor de
    // tensão da barra continua visível por dentro. Desenhado antes de todas as
    // barras para não cobrir as vizinhas nos nós.
    const bool outlined = showAlerts_ && !diagrams_ && !barShares_.empty();
    if (outlined)
        for (const auto& [id, e] : m.elements()) {
            const auto warning = warningColour(id);
            if (!warning || !visibleElement(id) || solidBars_.count(id)) continue;
            p.setPen(QPen(*warning, 11, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(camera_.toScreen(m.point3d(e.start)), camera_.toScreen(m.point3d(e.end)));
        }
    for (const auto& [id, e] : m.elements()) {
        if (!visibleElement(id)) continue;
        const QPointF a = camera_.toScreen(m.point3d(e.start)), b = camera_.toScreen(m.point3d(e.end));
        const bool selected = document_->selectedElements().contains(id), solid = solidBars_.count(id) > 0;
        const auto& [colour, width, plain] = lookOf(id);
        p.setPen(QPen(colour, width, Qt::SolidLine, Qt::RoundCap));
        if (!solid) p.drawLine(a, b);
        // Nome de uma peça coberta por outra não aparece.
        const auto* front = solid ? solidUnder((a + b) / 2 + QPointF(0, 2)) : nullptr;
        const bool covered = solid && !(front && front->id == id && (front->kind == view::SolidKind::Beam || front->kind == view::SolidKind::Column));
        if (labels && !covered && std::hypot(b.x() - a.x(), b.y() - a.y()) > 24) {
            p.setPen(selected ? kSelected.darker(130) : QColor(90, 100, 115));
            const QString name = QString::fromStdString(m.elementName(id));
            const QPointF at = (a + b) / 2 + QPointF(4, -4);
            written_ << QRectF(p.fontMetrics().boundingRect(name)).translated(at);
            p.drawText(at, name);
        }
    }
    drawSupports(p);
    for (const int id : bake_.nodes) {
        const QPointF at = camera_.toScreen(m.point3d(id));
        const bool selected = document_->selectedNodes().contains(id);
        p.setPen(QPen(selected ? kSelected : kInk, 2));
        p.setBrush(m.hinges().count(id) ? QColor(Qt::white) : selected ? kSelected : kInk);
        p.drawEllipse(at, m.hinges().count(id) ? 5 : 3.5, m.hinges().count(id) ? 5 : 3.5);
        if (labels) {
            p.setPen(selected ? kSelected.darker(130) : kAccent);
            const QString name = QString("N%1").arg(id);
            written_ << QRectF(p.fontMetrics().boundingRect(name)).translated(at + QPointF(6, -6));
            p.drawText(at + QPointF(6, -6), name);
        }
    }
}

// Engaste: quadrado; só deslocamentos: triângulo; outros: triângulo com as travas.
void Canvas3D::drawSupports(QPainter& p) const {
    const auto& m = document_->model();
    supportAreas_.clear();
    for (const auto& [id, s] : m.supports()) {
        if (!visibleNode(id) || solidImage_.covers(m.point3d(id), camera_)) continue;
        const QPointF at = camera_.toScreen(m.point3d(id));
        supportAreas_.append({id, QRectF(at + QPointF(-11, 3), QSizeF(22, 17))});
        const bool chosen = document_->selectedSupports().contains(id);
        p.setPen(QPen(chosen ? QColor(20, 100, 220) : QColor(30, 130, 90), chosen ? 3 : 2));
        p.setBrush(chosen ? QColor(190, 215, 255) : QColor(200, 235, 215));
        if (s == model::kFixed3d) {
            p.drawRect(QRectF(at + QPointF(-9, 1), QSizeF(18, 11)));
            for (int i = -9; i < 9; i += 6) p.drawLine(at + QPointF(i + 4, 12), at + QPointF(i, 17));
            continue;
        }
        p.drawPolygon(QPolygonF{at, at + QPointF(-9, 15), at + QPointF(9, 15)});
        if (s == model::kPinned3d) continue;
        QStringList locked;
        const std::pair<bool, const char*> all[] = {{s.ux, "X"}, {s.ud, "Y"},  {s.uy, "Z"},
                                                    {s.rx, "gX"}, {s.rz, "gY"}, {s.rv, "gZ"}};
        for (const auto& [on, name] : all)
            if (on) locked << name;
        p.drawText(at + QPointF(-14, 28), locked.join(' '));
    }
}

double Canvas3D::deformedScale() const {
    const auto& r = document_->spatialResults();
    if (!r || !(r->maxDisplacement > 0)) return 0;
    // O maior deslocamento aparece com 6% do tamanho da estrutura.
    const auto& m = document_->model();
    double size = 1;
    const auto first = m.nodes().begin()->first;
    for (const auto& [id, n] : m.nodes()) size = std::max(size, view::norm(m.point3d(id) - m.point3d(first)));
    return 0.06 * size / r->maxDisplacement;
}

// O que o clique vai pegar, com as ferramentas de apoio e de carga.
void Canvas3D::drawTarget(QPainter& p) const {
    if (tool_ == Canvas::Tool::Select || drawing()) return;
    const auto& m = document_->model();
    if (start_) {
        p.setPen(QPen(kAccent, 2));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(camera_.toScreen(*start_), 6, 6);
    }
    if (!cursor_ || !hovering_) return;
    QString text;
    QPointF c;
    p.setBrush(Qt::NoBrush);
    if (const auto node = nodeUnder(*cursor_, kNodePx)) {
        c = camera_.toScreen(m.point3d(*node));
        p.setPen(QPen(kSnap, 2.5));
        p.drawRect(QRectF(c - QPointF(8, 8), QSizeF(16, 16)));
        text = tr("nó N%1").arg(*node);
    } else {
        if (!loadTool()) return;
        const auto bar = onBar(*cursor_, {}, true);
        if (!bar) return;
        c = camera_.toScreen(bar->point);
        const auto& e = m.elements().at(bar->element);
        p.setPen(QPen(kSnap, 2.5));
        if (tool_ == Canvas::Tool::AddDistributed && !start_) {
            const auto& chosen = document_->selectedElements();
            const QSet<int> target = chosen.contains(bar->element) ? chosen : QSet<int>{bar->element};
            for (int id : target)
                p.drawLine(camera_.toScreen(m.point3d(m.elements().at(id).start)),
                           camera_.toScreen(m.point3d(m.elements().at(id).end)));
            text = target.size() > 1 ? tr("nas %1 barras selecionadas").arg(target.size())
                                     : tr("barra %1 inteira").arg(QString::fromStdString(m.elementName(bar->element)));
        } else {
            drawSnapMark(p, c, bar->snap);
            text = (bar->snap == view::Snap::OnBar ? QString() : snapText(m, *bar) + "\n") + tr("%1 a %2 m").arg(QString::fromStdString(m.elementName(bar->element))).arg(decimal(view::norm(bar->point - m.point3d(e.start))));
        }
    }
    p.setPen(kInk);
    p.drawText(QRectF(c + QPointF(14, 8), QSizeF(400, 60)), Qt::AlignLeft | Qt::AlignTop, text);
}

void Canvas3D::drawLoads(QPainter& p, view::Raster* quick) const {
    const auto& m = document_->model();
    // Sob os diagramas, as cargas ficam mais claras para não competir com eles.
    const QColor color(190, 40, 40, diagrams_ && document_->spatialResults() ? 110 : 255);
    int current = 0;
    loadAreas_.clear();
    // As setas são muitas: vão para uma imagem, também com a vista parada.
    view::Raster* ink_ = quick;
    if (!ink_ && fast(p)) raster_.begin(width(), height(), p.device()->devicePixelRatioF()), ink_ = &raster_;
    const auto stroke = [&](QPointF a, QPointF b) {
        if (ink_) ink_->line(a, b, p.pen().widthF(), p.pen().color().rgba());
        else p.drawLine(a, b);
    };
    const auto write = [&](QPointF at, const QString& text) {
        if (quick) return;
        QRectF box;
        const QPen pen = p.pen();
        label(p, at, text, document_->selectedLoads().contains(current), &box);
        p.setPen(pen);
        loadAreas_ << std::pair{current, box.adjusted(-3, -3, 3, 3)};
    };
    // Direção da força nos eixos da tela 3D.
    const auto direction = [&](const model::Load& load, int element) {
        if (load.direction == model::LoadDirection::X) return Point3{1, 0, 0};
        if (load.direction == model::LoadDirection::Depth) return Point3{0, 1, 0};
        if (load.direction == model::LoadDirection::Local && element) return solver::localAxes(m, element).y;
        return Point3{0, 0, 1};
    };
    // Seta que chega ao ponto; devolve a cauda. De frente para o observador,
    // vira um círculo: com X entrando na tela, com ponto saindo dela.
    const auto draw = [&](Point3 at, Point3 unit, double value) {
        const QPointF tip = camera_.toScreen(at);
        if (value == 0) return tip;
        const Point3 way = unit * (value < 0 ? -1.0 : 1.0);
        const QPointF d = camera_.toScreenWay(way);
        const double n = std::hypot(d.x(), d.y());
        if (n < 0.2 * camera_.scale()) {
            if (quick) return quick->line(tip - QPointF(4, 0), tip + QPointF(4, 0), 8, p.pen().color().rgba()), tip;
            const bool away = view::dot(way, camera_.forward()) > 0;
            p.setBrush(Qt::white);
            p.drawEllipse(tip, 6, 6);
            if (away) {
                p.drawLine(tip + QPointF(-4, -4), tip + QPointF(4, 4));
                p.drawLine(tip + QPointF(-4, 4), tip + QPointF(4, -4));
            } else {
                p.setBrush(p.pen().color());
                p.drawEllipse(tip, 1.5, 1.5);
            }
            return tip;
        }
        const QPointF tail = tip - d / n * 34;
        if (!ink_) return arrow(p, tail, tip), tail;
        const QPointF u = d / n, side(-u.y(), u.x());
        stroke(tail, tip), stroke(tip, tip - u * 7 + side * 3.5), stroke(tip, tip - u * 7 - side * 3.5);
        return tail;
    };
    // O eixo vai escrito junto do valor.
    const auto about = [](const model::Load& load) {
        const QString tag = actionTag(load.action);
        if (load.type == model::LoadType::PointMoment)
            return (load.axis == model::MomentAxis::X ? " (X)" : load.axis == model::MomentAxis::Z ? " (Z)" : " (Y)") + tag;
        if (load.direction == model::LoadDirection::X) return " (X)" + tag;
        if (load.direction == model::LoadDirection::Depth) return " (Y)" + tag;
        if (load.direction == model::LoadDirection::Local) return " (⊥)" + tag;
        return " (Z)" + tag;
    };
    for (const auto& [id, load] : m.loads()) {
        if (!document_->loadShown(load)) continue;
        current = id;
        const bool selected = document_->selectedLoads().contains(id);
        const QColor ink = selected ? kSelected : actionColor(load.action, color);
        p.setPen(QPen(ink, selected ? 2.5 : 1.5));
        const double value = units::toKilo(load.value);
        if (load.node) {
            if (!visibleNode(load.node)) continue;
            const Point3 at = m.point3d(load.node);
            if (load.type == model::LoadType::PointMoment)
                write(camera_.toScreen(at) + QPointF(8, 16), decimal(value) + " kN·m" + about(load));
            else
                write(draw(at, direction(load, 0), load.value) + QPointF(8, -4), decimal(std::abs(value)) + " kN" + about(load));
            continue;
        }
        QPointF middle;
        int count = 0;
        bool flat = false;  // cargas vistas de frente: o rótulo vai para baixo da barra
        for (const auto& segment : load.segments) {
            if (!visibleElement(segment.element)) continue;
            if (load.type != model::LoadType::Distributed) {
                const Point3 at = m.pointOn3d(segment.element, segment.a);
                if (load.type == model::LoadType::PointMoment)
                    write(camera_.toScreen(at) + QPointF(8, 16), decimal(value) + " kN·m" + about(load));
                else
                    write(draw(at, direction(load, segment.element), load.value) + QPointF(8, -4),
                          decimal(std::abs(value)) + " kN" + about(load));
                continue;
            }
            const double sign = load.value != 0 ? load.value : load.endValue();
            const int arrows = std::max(2, static_cast<int>((segment.b - segment.a) * camera_.scale() / 28));
            QPointF previous;
            const Point3 from = m.pointOn3d(segment.element, segment.a), along = m.pointOn3d(segment.element, segment.b) - from, unit = direction(load, segment.element);
            p.setPen(QPen(ink, selected ? 2.5 : 1.5));
            for (int i = 0; i <= arrows; ++i) {
                const Point3 at = from + along * (static_cast<double>(i) / arrows);
                const QPointF tail = draw(at, unit, sign);
                if (i) stroke(previous, tail);
                previous = tail;
                if (i == arrows / 2) middle += tail, ++count, flat = tail == camera_.toScreen(at);
            }
        }
        if (!count || quick) continue;
        QString text = decimal(std::abs(value));
        if (load.valueEnd) text += tr(" a ") + decimal(std::abs(units::toKilo(*load.valueEnd)));
        write(middle / count + QPointF(-20, flat ? 19 : -9), text + " kN/m" + about(load));
    }
    if (ink_ && !quick) stamp(p, *ink_);
}

void Canvas3D::setShowReactions(bool on) {
    showReactions_ = on;
    redraw();
}

void Canvas3D::setShowDeformed(bool on) {
    if (showDeformed_ == on) return;
    showDeformed_ = on;
    redraw();
    emit diagramsChanged();
}

void Canvas3D::drawCursor(QPainter& p) const {
    if (pick_ && cursor_) {
        if (const auto on = onPlan(*cursor_, pickLevel_)) drawSnapMark(p, camera_.toScreen(on->point), on->snap);
        return;
    }
    const auto& pasting = document_->pasting();
    if (pasting && pasting->mode != Pasting::Mode::Move && cursor_ && hovering_ && pasting->wantsPoint()) {
        const auto at = aimAt(*cursor_);
        const auto map = [this](Point3 q) { return camera_.toScreen(q); };
        drawGuides(p, at, map);
        drawSnapMark(p, map(at.point), at.snap);
        drawSnapNote(p, map(at.point), snapText(document_->model(), at), size());
        return;
    }
    if (!drawing()) return;
    const auto at = current();
    for (std::size_t i = 0; i < path_.size(); ++i) {
        const QPointF a = camera_.toScreen(path_[i]);
        p.setPen(QPen(kAccent, 2.5));
        if (i) p.drawLine(camera_.toScreen(path_[i - 1]), a);
        p.setBrush(i ? QBrush(kAccent) : QBrush(Qt::white));
        p.drawEllipse(a, 4, 4);
    }
    if (start_) {
        const QPointF a = camera_.toScreen(*start_);
        p.setPen(QPen(kAccent, 2));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(a, 6, 6);
    }
    if (!at) return;
    if (!at->ok) {
        p.setPen(QColor(190, 40, 40));
        p.drawText(rect().adjusted(10, 8, -10, -8), Qt::AlignTop | Qt::AlignHCenter | Qt::TextWordWrap,
                   QString::fromStdString(at->problem));
        return;
    }
    const QPointF c = camera_.toScreen(at->point);
    // Linhas-guia ao longo do que ainda está livre, quando só resta um eixo.
    const auto locks = absoluteLocks();
    if (locks.fixed() == 2) {
        const Point3 e = !locks.x ? Point3{1, 0, 0} : !locks.y ? Point3{0, 1, 0} : Point3{0, 0, 1};
        p.setPen(QPen(!locks.x ? kAxisX : !locks.y ? kAxisY : kAxisZ, 1, Qt::DashLine));
        p.drawLine(camera_.toScreen(at->point - e * 1e3), camera_.toScreen(at->point + e * 1e3));
    }
    if (start_) {
        p.setPen(QPen(kAccent, 2, Qt::DashLine));
        p.drawLine(camera_.toScreen(*start_), c);
    }
    QString text = QString("X %1  Y %2  Z %3").arg(decimal(at->point.x), decimal(at->point.y), decimal(at->point.z));
    drawGuides(p, *at, [this](Point3 q) { return camera_.toScreen(q); });
    drawSnapMark(p, c, at->snap);
    if (const QString what = snapText(document_->model(), *at); !what.isEmpty()) text = what + "\n" + text;
    if (start_) {
        const Point3 v = at->point - *start_;
        text += QString("\nL %1 m  ∠ %2°  incl. %3°")
                    .arg(decimal(view::norm(v)), decimal(degrees(std::atan2(v.y, v.x)), 1),
                         decimal(degrees(std::atan2(v.z, std::hypot(v.x, v.y))), 1));
    }
    drawSnapNote(p, c, text, size());
}

void Canvas3D::drawAxes(QPainter& p) const {
    const QPointF origin(44, height() - 40);
    const std::tuple<Point3, QColor, QString> axes[] = {
        {{1, 0, 0}, kAxisX, "X"}, {{0, 1, 0}, kAxisY, "Y"}, {{0, 0, 1}, kAxisZ, "Z"}};
    for (const auto& [e, color, name] : axes) {
        const QPointF d(view::dot(e, camera_.right()) * 28, -view::dot(e, camera_.up()) * 28);
        p.setPen(QPen(color, 2));
        if (std::hypot(d.x(), d.y()) < 4) continue;  // eixo apontado para o observador
        arrow(p, origin, origin + d);
        p.drawText(origin + d * 1.3 + QPointF(-3, 4), name);
    }
}
}
