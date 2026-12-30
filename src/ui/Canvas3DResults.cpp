// Resultados sobre a vista 3D: deformada, reações, diagramas de esforços,
// rótulos sem sobreposição e a leitura no ponto sob o mouse.
#include "ui/Canvas3D.h"

#include "core/solver/Spatial.h"
#include "core/units/Number.h"
#include "ui/Canvas3DDraw.h"
#include "ui/DetailViews.h"

#include <QPaintEngine>
#include <cmath>
#include <map>
#include <unordered_map>
#include <vector>

namespace viga::ui {
namespace {
using model::Point3;
using solver::Effort;
using draw::decimal;

// Como cada um dos seis esforços aparece: em que eixo da barra, para que lado
// o valor positivo vai e a cor. Momentos saem do lado tracionado.
struct Look {
    Effort effort;
    unsigned group;
    const char* name;
    bool alongZ;   // eixo z local (largura); senão, y (altura)
    double sense;  // +1: positivo no sentido do eixo
    QColor color;
    Qt::PenStyle line;
};

const Look kLooks[] = {
    {Effort::Axial, Canvas3D::AxialForce, "N", false, 1, QColor(0, 125, 135), Qt::SolidLine},
    {Effort::ShearY, Canvas3D::ShearForce, "Vy", false, 1, QColor(30, 95, 200), Qt::SolidLine},
    {Effort::ShearZ, Canvas3D::ShearForce, "Vz", true, 1, QColor(30, 95, 200), Qt::DashLine},
    {Effort::Torsion, Canvas3D::TorsionMoment, "T", true, 1, QColor(165, 105, 0), Qt::SolidLine},
    {Effort::MomentZ, Canvas3D::BendingMoment, "Mz", false, -1, QColor(175, 30, 130), Qt::SolidLine},
    {Effort::MomentY, Canvas3D::BendingMoment, "My", true, -1, QColor(175, 30, 130), Qt::DashLine}};

int index(Effort e) { return static_cast<int>(e); }
// Abaixo disto (N ou N·m) é zero: não se desenha nem se escreve.
constexpr double kNothing = 5;

QString unit(Effort e) { return index(e) >= index(Effort::Torsion) ? "kN·m" : "kN"; }
}

solver::Stressor Canvas3D::barStressor() const {
    if (!diagrams_ || (diagrams_ & BendingMoment)) return solver::Stressor::Moment;
    if (diagrams_ & ShearForce) return solver::Stressor::Shear;
    if (diagrams_ & AxialForce) return solver::Stressor::Axial;
    return solver::Stressor::Torsion;
}

double Canvas3D::shareAt(solver::Stressor what, const solver::Piece3d& piece, double s) const {
    for (const auto& scale : colors_) {
        if (scale.what != what || !(scale.largest > 0)) continue;
        double a = 0, b = 0;
        switch (what) {
        case solver::Stressor::Axial: a = piece.at(Effort::Axial, s); break;
        case solver::Stressor::Shear: a = piece.at(Effort::ShearY, s), b = piece.at(Effort::ShearZ, s); break;
        case solver::Stressor::Moment: a = piece.at(Effort::MomentZ, s), b = piece.at(Effort::MomentY, s); break;
        case solver::Stressor::Torsion: a = piece.at(Effort::Torsion, s); break;
        }
        return scale.intensity.of(piece.element, a, b) / scale.largest;
    }
    return 0;
}

void Canvas3D::prepareColors() {
    colors_.clear();
    barShares_.clear();
    const auto& r = document_->spatialResults();
    if (!r || !stressColors_ || document_->shownEnvelope()) return;  // a envoltória usa a cor de cada esforço
    for (const auto what : {solver::Stressor::Axial, solver::Stressor::Shear, solver::Stressor::Moment,
                            solver::Stressor::Torsion}) {
        ColorScale scale{solver::Intensity(document_->model(), what), what, 0};
        for (const auto& piece : r->pieces)
            for (int i = 0; i <= 16; ++i) {
                const double s = piece.s0 + (piece.s1 - piece.s0) * i / 16;
                double a = 0, b = 0;
                if (what == solver::Stressor::Axial) a = piece.at(Effort::Axial, s);
                if (what == solver::Stressor::Shear) a = piece.at(Effort::ShearY, s), b = piece.at(Effort::ShearZ, s);
                if (what == solver::Stressor::Moment) a = piece.at(Effort::MomentZ, s), b = piece.at(Effort::MomentY, s);
                if (what == solver::Stressor::Torsion) a = piece.at(Effort::Torsion, s);
                // Ruído numérico não vira cor.
                if (std::hypot(a, b) >= kNothing)
                    scale.largest = std::max(scale.largest, scale.intensity.of(piece.element, a, b));
            }
        colors_.push_back(std::move(scale));
    }
    for (const auto& piece : r->pieces)
        for (int i = 0; i <= 16; ++i) {
            const double s = piece.s0 + (piece.s1 - piece.s0) * i / 16;
            barShares_[piece.element] = std::max(barShares_[piece.element], shareAt(barStressor(), piece, s));
        }
}

// Junto a cada barra com aviso: o permitido e o atuante.
void Canvas3D::drawAlerts(QPainter& p) const {
    if (!document_->spatialResults() || diagrams_) return;
    const auto& m = document_->model();
    for (const auto& w : document_->stressWarnings()) {
        if (!visibleElement(w.element)) continue;
        p.setPen(Canvas::alertColor(Canvas::Alert::Stress));
        label(p, camera_.toScreen(m.pointOn3d(w.element, m.length(w.element) * 0.35)),
              tr("%1: tensão permitida %2 MPa\ntensão atuante %3 MPa (%4)")
                  .arg(QString::fromStdString(m.elementName(w.element)))
                  .arg(decimal(units::toMega(w.limit), 1), decimal(units::toMega(w.stress), 1),
                       w.tension ? tr("tração") : tr("compressão")),
              document_->selectedElements().contains(w.element));
    }
    for (const auto& w : document_->deflectionWarnings()) {
        const int element = w.elements[w.elements.size() / 2];
        if (!visibleElement(element)) continue;
        p.setPen(Canvas::alertColor(Canvas::Alert::Deflection));
        label(p, camera_.toScreen(m.pointOn3d(element, m.length(element) * 0.5)),
              tr("%1: flecha máxima permitida %2 mm\nflecha atuante %3 mm")
                  .arg(QString::fromStdString(m.elementName(element)))
                  .arg(decimal(units::toMilli(w.limit), 1), decimal(units::toMilli(w.deflection), 1)),
              std::any_of(w.elements.begin(), w.elements.end(),
                          [this](int id) { return document_->selectedElements().contains(id); }));
    }
}

const concrete::Design* Canvas3D::designOf(int element, double* offset) const {
    const int detail = document_->model().detailOf(element);
    if (!detail) return nullptr;
    const auto found = document_->designs().find(detail);
    if (found == document_->designs().end() || found->second.stations.empty()) return nullptr;
    const auto& design = found->second;
    const auto at = std::find(design.elements.begin(), design.elements.end(), element);
    if (at == design.elements.end()) return nullptr;
    const auto index = at - design.elements.begin();
    if (offset) *offset = index ? design.joints.at(index - 1) : 0;
    return &design;
}

double Canvas3D::columnUse(int element) const {
    const int detail = document_->model().detailOf(element);
    const auto found = document_->columnDesigns().find(detail);
    if (!detail || found == document_->columnDesigns().end()) return -1;
    const auto* lance = found->second.lanceOf(element);
    if (!lance || !found->second.errors.empty()) return 2;
    // Um lance que atende não fica vermelho por causa de outro.
    return lance->bars() ? lance->worst : 2;
}

void Canvas3D::setDiagrams(unsigned diagrams) {
    if (diagrams == diagrams_) return;
    // Com diagramas, a deformada sai da frente. Ela só volta se for pedida.
    if (diagrams && !diagrams_) showDeformed_ = false;
    diagrams_ = diagrams;
    redraw();
    emit diagramsChanged();
}

void Canvas3D::setDiagramScale(double factor) {
    diagramFactor_ = factor;
    redraw();
}

bool Canvas3D::vacant(const QRectF& box) const {
    // Os textos já escritos, por quadrados da tela: com centenas deles, comparar com todos era o mais caro.
    constexpr double kCell = 80;
    const auto cells = [](const QRectF& r, const auto& use) {
        for (int y = static_cast<int>(std::floor(r.top() / kCell)); y <= static_cast<int>(std::floor(r.bottom() / kCell)); ++y)
            for (int x = static_cast<int>(std::floor(r.left() / kCell)); x <= static_cast<int>(std::floor(r.right() / kCell)); ++x)
                if (x >= -1 && y >= -1 && x < 512 && y < 512)
                    if (use((y + 1) * 1024 + x + 1)) return true;
        return false;
    };
    if (placed_ > written_.size()) placed_ = 0;
    if (placed_ == 0) near_.clear();
    for (; placed_ < written_.size(); ++placed_) cells(written_[placed_], [&](int key) { return near_[key].push_back(static_cast<int>(placed_)), false; });
    return !cells(box, [&](int key) {
        const auto found = near_.find(key);
        return found != near_.end() && std::any_of(found->second.begin(), found->second.end(), [&](int i) { return written_[i].intersects(box); });
    });
}

bool Canvas3D::label(QPainter& p, QPointF anchor, const QString& text, bool always, QRectF* used) const {
    // Medir texto é caro, e os mesmos valores voltam a cada desenho.
    if (textFont_ != p.font() || textSizes_.size() > 20000) textFont_ = p.font(), textSizes_.clear();
    auto known = textSizes_.constFind(text);
    if (known == textSizes_.constEnd()) known = textSizes_.insert(text, QRectF(p.fontMetrics().boundingRect(QRect(0, 0, 600, 200), Qt::AlignLeft, text)));
    const QRectF size = *known;
    const double w = size.width(), h = p.fontMetrics().height(), tall = size.height();
    // Do mais perto ao mais longe do ponto.
    const QPointF places[] = {{5, -tall - 1},        {5, 3},
                              {-w - 5, -tall - 1},   {-w - 5, 3},
                              {-w / 2, -tall - h},   {-w / 2, h},
                              {26, -tall - 1.6 * h}, {-w - 26, -tall - 1.6 * h},
                              {26, 1.6 * h},         {-w - 26, 1.6 * h},
                              {-w / 2, -tall - 3 * h}, {-w / 2, 3 * h},
                              {55, -tall / 2},       {-w - 55, -tall / 2}};
    const QRectF screen = rect();
    QRectF box;
    bool found = false;
    for (const QPointF& place : places) {
        box = QRectF(anchor + place, size.size());
        if (!screen.contains(box)) continue;
        found = vacant(box);
        if (found) break;
    }
    if (!found) box = QRectF(anchor + places[0], size.size());
    if (used) *used = box;
    if (!found && !always) {
        ++hidden_;
        return false;
    }
    written_ << box;
    queued_.push_back({anchor, box, text, p.pen().color()});
    labels_ << text;
    return true;
}

// Os textos vão por último, sobre setas e diagramas.
void Canvas3D::drawLabels(QPainter& p) const {
    for (const auto& [anchor, box, text, ink] : queued_) {
        // Longe do ponto, um fio diz de quem é o valor.
        const QPointF nearest(std::clamp(anchor.x(), box.left(), box.right()),
                              std::clamp(anchor.y(), box.top(), box.bottom()));
        if (std::hypot(nearest.x() - anchor.x(), nearest.y() - anchor.y()) > 12) {
            QColor faint = ink;
            faint.setAlpha(130);
            p.setPen(QPen(faint, 1));
            p.drawLine(anchor, nearest);
        }
        p.fillRect(box, QColor(255, 255, 255, 215));
        p.setPen(ink);
        p.drawText(box, Qt::AlignLeft, text);
    }
}

void Canvas3D::bakeDeformed() {
    const auto& r = document_->spatialResults();
    bake_.deformed = deformedScale();
    if (!r || !showDeformed_ || !(bake_.deformed > 0) || document_->shownEnvelope()) return;
    const auto& m = document_->model();
    std::unordered_map<int, solver::LocalAxes> axes;
    for (const auto& piece : r->pieces) {
        if (!visibleElement(piece.element)) continue;
        auto found = axes.find(piece.element);
        if (found == axes.end()) found = axes.emplace(piece.element, solver::localAxes(m, piece.element)).first;
        const auto& frame = found->second;
        auto& line = bake_.moved.emplace_back();
        for (int i = 0; i <= 16; ++i) {
            const double s = piece.s0 + (piece.s1 - piece.s0) * i / 16;
            const auto u = piece.moved(s);
            line[static_cast<std::size_t>(i)] = m.pointOn3d(piece.element, s) + (frame.x * u[0] + frame.y * u[1] + frame.z * u[2]) * bake_.deformed;
        }
    }
}

void Canvas3D::drawResults(QPainter& p, view::Raster* quick) const {
    if (bake_.moved.empty()) return;
    const QColor ink(130, 60, 170);
    const bool image = quick || fast(p);
    view::Raster& raster = quick ? *quick : raster_;
    if (!quick && image) raster.begin(width(), height(), p.device()->devicePixelRatioF());
    p.setPen(QPen(ink, 2, Qt::DashLine));
    p.setBrush(Qt::NoBrush);
    QPointF line[17];
    for (const auto& points : bake_.moved) {
        for (std::size_t i = 0; i < 17; ++i) line[i] = camera_.toScreen(points[i]);
        if (image) raster.polyline(line, 17, 2, ink.rgba(), true);
        else p.drawPolyline(line, 17);
    }
    if (!quick && image) stamp(p, raster);
}

// A imagem pronta serve se o desenho vai para a tela, sem ampliar. Numa folha vetorial ou ampliada, as formas
// saem como traços, na resolução dela.
bool Canvas3D::fast(const QPainter& p) const {
    const auto* engine = p.paintEngine();
    return engine && engine->type() == QPaintEngine::Raster && std::abs(p.worldTransform().m11() - 1) < 1e-6 && !p.viewTransformEnabled();
}

void Canvas3D::drawReactions(QPainter& p, view::Raster* quick) const {
    const auto& r = document_->spatialResults();
    if (!r || !showReactions_ || document_->shownEnvelope()) return;
    const auto& m = document_->model();
    const QColor green(20, 120, 70);
    const Point3 axis[] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    // O apoio selecionado escolhe lugar primeiro e aparece de qualquer jeito.
    const auto selected = [this](const solver::Reaction3d& reaction) {
        return document_->selectedNodes().contains(reaction.node);
    };
    auto reactions = r->reactions;
    std::stable_partition(reactions.begin(), reactions.end(), selected);
    for (const auto& reaction : reactions) {
        if (!visibleNode(reaction.node)) continue;
        const Point3 at = m.point3d(reaction.node);
        const QPointF tip = camera_.toScreen(at);
        QStringList text;
        for (int i = 0; i < 6; ++i) {
            const double value = units::toKilo(reaction.value[i]);
            if (std::abs(value) < 0.005) continue;
            if (!quick) text << QString("%1 %2").arg(solver::kForceNames[i], decimal(value));
            if (i >= 3) continue;
            const QPointF d = camera_.toScreenWay(axis[i] * (value < 0 ? -1.0 : 1.0));
            const double n = std::hypot(d.x(), d.y());
            if (n < 0.2 * camera_.scale()) continue;
            const QPointF tail = tip - d / n * 40, head = tip - d / n * 6;
            if (quick) {
                const QPointF u = d / n, side(-u.y(), u.x());
                for (const QPointF& end : {tail, head - u * 7 + side * 3.5, head - u * 7 - side * 3.5}) quick->line(head, end, 2, green.rgba());
                continue;
            }
            p.setPen(QPen(green, 2));
            draw::arrow(p, tail, head);
        }
        if (text.isEmpty()) continue;
        // Em uma ou duas linhas.
        const int half = (static_cast<int>(text.size()) + 1) / 2;
        QString lines = text.mid(0, half).join("  ");
        if (text.size() > half) lines += '\n' + text.mid(half).join("  ");
        p.setPen(green);
        label(p, tip + QPointF(-18, 20), lines, selected(reaction));
    }
}

// Máximos e mínimos de cada barra no que está sendo mostrado.
std::vector<solver::Member3d> Canvas3D::shownMembers() const {
    const auto& r = document_->spatialResults();
    if (!r) return {};
    const auto* envelope = document_->shownEnvelope();
    if (!envelope) return r->members;
    std::vector<solver::Member3d> out;
    for (const auto& bar : envelope->bars) {
        solver::Member3d member;
        member.element = bar.element;
        for (std::size_t e = 0; e < solver::kEfforts; ++e)
            member.effort[e] = {bar.max[e].value, bar.min[e].value, bar.max[e].at, bar.min[e].at};
        out.push_back(member);
    }
    return out;
}

double Canvas3D::diagramLength(int effort) const {
    const auto& r = document_->spatialResults();
    const auto& m = document_->model();
    if (!r || m.elements().empty()) return 0;
    // Uma escala por grupo: Vy com Vz, My com Mz. Torção e fletor juntos na tela
    // usam a mesma, para se compararem.
    unsigned group = 0;
    for (const auto& look : kLooks)
        if (index(look.effort) == effort) group = look.group;
    constexpr unsigned moments = TorsionMoment | BendingMoment;
    if ((group & moments) && (diagrams_ & moments) == moments) group = moments;
    double largest = 0;
    for (const auto& member : bake_.members)
        for (const auto& look : kLooks) {
            if (!(look.group & group)) continue;
            const auto& span = member.effort[index(look.effort)];
            largest = std::max({largest, std::abs(span.max), std::abs(span.min)});
        }
    if (largest < kNothing) return 0;
    // O maior valor do grupo ocupa uma fração da barra típica.
    double total = 0, extent = 1;
    const auto first = m.nodes().begin()->first;
    for (const auto& [id, e] : m.elements()) total += m.length(id);
    for (const auto& [id, n] : m.nodes()) extent = std::max(extent, view::norm(m.point3d(id) - m.point3d(first)));
    const double amplitude = std::min(0.12 * extent, 0.3 * total / static_cast<double>(m.elements().size()));
    return amplitude * diagramFactor_ / largest;
}

// A escala percorre a estrutura toda: calculada uma vez por desenho, não a cada
// ponto. Os eixos de cada barra, também.
void Canvas3D::prepareDiagrams() const {
    axes_.clear();
    for (int effort = 0; effort < 6; ++effort) lengths_[effort] = diagrams_ ? diagramLength(effort) : 0;
}

QPointF Canvas3D::diagramOffset(int element, int effort, double value) const {
    const auto& m = document_->model();
    const auto& e = m.elements().at(element);
    auto found = axes_.find(element);
    if (found == axes_.end()) {
        const auto frame = solver::localAxes(m, element);
        found = axes_.emplace(element, std::array<model::Point3, 2>{frame.y, frame.z}).first;
    }
    const Look* look = &kLooks[0];
    for (const auto& candidate : kLooks)
        if (index(candidate.effort) == effort) look = &candidate;
    const Point3 base = m.point3d(e.start);
    QPointF way = camera_.toScreen(base + found->second[look->alongZ ? 1 : 0]) - camera_.toScreen(base);
    // Plano do diagrama quase de frente para o observador: rebate na tela.
    if (std::hypot(way.x(), way.y()) < 0.25 * camera_.scale()) {
        const QPointF bar = camera_.toScreen(m.point3d(e.end)) - camera_.toScreen(base);
        const double length = std::hypot(bar.x(), bar.y());
        if (length < 1) return {};
        way = QPointF(bar.y(), -bar.x()) / length * camera_.scale();
    }
    return way * (look->sense * value * lengths_[effort]);
}

void Canvas3D::Curve::place(const view::Camera3D& camera, QPointF (&base)[17], QPointF (&tip)[17]) const {
    QPointF side = camera.toScreenWay(way);
    // Plano do diagrama quase de frente para o observador: rebate na tela.
    if (std::hypot(side.x(), side.y()) < 0.25 * camera.scale()) {
        const QPointF along = camera.toScreenWay(bar);
        const double length = std::hypot(along.x(), along.y());
        side = length < 1 ? QPointF() : QPointF(along.y(), -along.x()) / length * camera.scale();
    }
    const QPointF from = camera.toScreen(start), each = camera.toScreenWay(step);
    for (int i = 0; i < 17; ++i) base[i] = from + each * i, tip[i] = base[i] + side * reach[static_cast<std::size_t>(i)];
}

void Canvas3D::bakeCurves() {
    const auto& r = document_->spatialResults();
    if (!r || !diagrams_) return;
    const auto& m = document_->model();
    const auto* envelope = document_->shownEnvelope();
    std::unordered_map<int, solver::LocalAxes> axes;
    for (const auto& look : kLooks) {
        const double scale = lengths_[static_cast<std::size_t>(index(look.effort))];
        if (!(diagrams_ & look.group) || !(scale > 0)) continue;
        QColor fill = look.color;
        fill.setAlpha(look.line == Qt::SolidLine ? 45 : 28);
        const solver::Stressor what = look.effort == Effort::Axial    ? solver::Stressor::Axial
                                      : look.effort == Effort::Torsion ? solver::Stressor::Torsion
                                      : look.effort == Effort::ShearY || look.effort == Effort::ShearZ
                                          ? solver::Stressor::Shear
                                          : solver::Stressor::Moment;
        // Na envoltória, duas curvas por barra: a dos máximos e a dos mínimos.
        for (int pass = 0; pass < (envelope ? 2 : 1); ++pass)
            for (std::size_t index_ = 0; index_ < r->pieces.size(); ++index_) {
                const auto& piece = r->pieces[index_];
                if (!visibleElement(piece.element)) continue;
                Curve curve;
                bool any = false;
                static_assert(solver::kEnvelopeSamples == 17);
                for (int i = 0; i <= 16; ++i) {
                    const double value = envelope ? (pass ? envelope->low : envelope->high)[index_][static_cast<std::size_t>(look.effort)][static_cast<std::size_t>(i)]
                                                  : piece.at(look.effort, piece.s0 + (piece.s1 - piece.s0) * i / 16);
                    any = any || std::abs(value) >= kNothing;
                    curve.reach[static_cast<std::size_t>(i)] = look.sense * value * scale;
                }
                if (!any) continue;
                auto frame = axes.find(piece.element);
                if (frame == axes.end()) frame = axes.emplace(piece.element, solver::localAxes(m, piece.element)).first;
                const auto& e = m.elements().at(piece.element);
                curve.start = m.pointOn3d(piece.element, piece.s0), curve.step = (m.pointOn3d(piece.element, piece.s1) - curve.start) * (1.0 / 16);
                curve.way = look.alongZ ? frame->second.z : frame->second.y, curve.bar = m.point3d(e.end) - m.point3d(e.start);
                curve.ink = look.color.rgba(), curve.dash = look.line != Qt::SolidLine;
                if (colors_.empty()) {
                    curve.runs.push_back({0, 16, fill.rgba()});
                } else {
                    // O preenchimento mostra a solicitação; o contorno, o esforço.
                    // Trechos vizinhos de mesma cor viram um polígono só.
                    const double use = columnUse(piece.element);
                    double offset = 0;
                    const auto* design = designOf(piece.element, &offset);
                    for (int i = 0; i < 16; ++i) {
                        const double middle = piece.s0 + (piece.s1 - piece.s0) * (i + 0.5) / 16;
                        QColor colour = Canvas::stressColor(shareAt(what, piece, middle));
                        colour.setAlpha(look.line == Qt::SolidLine ? 95 : 60);
                        if (use >= 0 && (what == solver::Stressor::Moment || what == solver::Stressor::Axial)) {
                            colour = utilizationColor(use);
                            colour.setAlpha(150);
                        } else if (design) {
                            const auto& st = design->at(offset + middle);
                            double ratio = -1;
                            if (look.effort == Effort::MomentZ) ratio = st.momentUnresisted() ? 2 : st.momentRatio();
                            if (look.effort == Effort::ShearY) ratio = st.shearUnresisted() ? 2 : st.shearRatio();
                            if (look.effort == Effort::Torsion && design->torsionRatio > 0)
                                ratio = st.torsionUnresisted() ? 2 : st.torsionRatio();
                            if (ratio >= 0) {
                                colour = utilizationColor(ratio);
                                colour.setAlpha(175);
                            }
                        }
                        const std::uint32_t shade = colour.rgba();
                        if (!curve.runs.empty() && curve.runs.back().colour == shade) curve.runs.back().to = i + 1;
                        else curve.runs.push_back({i, i + 1, shade});
                    }
                }
                bake_.curves.push_back(std::move(curve));
            }
    }
}

void Canvas3D::drawCurves(view::Raster& raster) const {
    QPointF base[17], tip[17], shape[19];
    for (const auto& curve : bake_.curves) {
        curve.place(camera_, base, tip);
        // Menos de meio ponto de altura some debaixo da própria barra.
        double most = 0;
        for (int i = 0; i < 17; ++i) most = std::max({most, std::abs(tip[i].x() - base[i].x()), std::abs(tip[i].y() - base[i].y())});
        if (most < 0.5) continue;
        for (const auto& run : curve.runs) {
            std::size_t n = 0;
            shape[n++] = base[run.from];
            for (int i = run.from; i <= run.to; ++i) shape[n++] = tip[i];
            shape[n++] = base[run.to];
            raster.polygon(shape, n, run.colour);
        }
        shape[0] = base[0], shape[18] = base[16];
        std::copy(std::begin(tip), std::end(tip), shape + 1);
        raster.polyline(shape, 19, 1.4, curve.ink, curve.dash);
    }
}

void Canvas3D::drawDiagrams(QPainter& p) const {
    if (bake_.curves.empty()) return;
    if (fast(p)) {
        raster_.begin(width(), height(), p.device()->devicePixelRatioF());
        drawCurves(raster_);
        return stamp(p, raster_);
    }
    QPointF base[17], tip[17];
    for (const auto& curve : bake_.curves) {
        curve.place(camera_, base, tip);
        p.setPen(Qt::NoPen);
        for (const auto& run : curve.runs) {
            QPolygonF strip;
            strip << base[run.from];
            for (int i = run.from; i <= run.to; ++i) strip << tip[i];
            strip << base[run.to];
            p.setBrush(QColor::fromRgba(run.colour));
            p.drawPolygon(strip);
        }
        QPolygonF outline;
        outline << base[0];
        for (const QPointF& q : tip) outline << q;
        outline << base[16];
        p.setPen(QPen(QColor::fromRgba(curve.ink), 1.4, curve.dash ? Qt::DashLine : Qt::SolidLine));
        p.setBrush(Qt::NoBrush);
        p.drawPolyline(outline);
    }
}

// Só o que se lê num diagrama: as pontas de cada barra e os picos.
void Canvas3D::drawDiagramValues(QPainter& p) const {
    const auto& r = document_->spatialResults();
    if (!r || !diagrams_) return;
    const auto& m = document_->model();
    std::map<int, std::pair<const solver::Piece3d*, const solver::Piece3d*>> ends;
    for (const auto& piece : r->pieces) {
        auto [found, added] = ends.emplace(piece.element, std::pair{&piece, &piece});
        if (!added) found->second.second = &piece;
    }
    // As barras selecionadas escolhem lugar primeiro e aparecem de qualquer jeito.
    auto members = bake_.members;
    const bool envelope = document_->shownEnvelope();
    std::stable_partition(members.begin(), members.end(), [this](const solver::Member3d& member) {
        return document_->selectedElements().contains(member.element);
    });
    for (const auto& member : members) {
        const int id = member.element;
        if (!visibleElement(id)) continue;
        const double length = m.length(id);
        const bool selected = document_->selectedElements().contains(id);
        for (const auto& look : kLooks) {
            if (!(diagrams_ & look.group)) continue;
            const auto& span = member.effort[index(look.effort)];
            if (std::max(std::abs(span.max), std::abs(span.min)) < kNothing) continue;
            const double tolerance = std::max(kNothing, 0.005 * std::max(std::abs(span.max), std::abs(span.min)));
            std::vector<std::pair<double, double>> values;  // (posição, valor)
            if (span.max - span.min < tolerance) {
                values = {{length / 2, span.max}};
            } else {
                const auto add = [&](double s, double v) {
                    if (std::abs(v) < tolerance) return;
                    for (const auto& [at, value] : values)
                        if (std::abs(at - s) < 0.15 * length && std::abs(value - v) < tolerance) return;
                    values.emplace_back(s, v);
                };
                add(span.atMax, span.max);
                add(span.atMin, span.min);
                if (!envelope) {
                    add(0, ends.at(id).first->at(look.effort, 0));
                    add(length, ends.at(id).second->at(look.effort, length));
                }
            }
            p.setPen(look.color);
            for (const auto& [s, v] : values) {
                // Nas pontas o rótulo entra um pouco na barra, para não se juntar ao da vizinha.
                const double shown = std::clamp(s, 0.08 * length, 0.92 * length);
                const QPointF anchor = camera_.toScreen(m.pointOn3d(id, shown)) +
                                       diagramOffset(id, index(look.effort), v);
                label(p, anchor, QString("%1 %2").arg(look.name, decimal(units::toKilo(v))), selected);
            }
        }
    }
}

// O que cada cor quer dizer.
std::vector<std::pair<QColor, QString>> Canvas3D::legend() const {
    const auto& r = document_->spatialResults();
    std::vector<std::pair<QColor, QString>> lines;
    if (!r) return lines;
    if (const auto& all = document_->combined(); all && (diagrams_ || !document_->shownEnvelope())) {
        const int shown = document_->shownCombination();
        const auto& c = shown >= 0 ? all->list[static_cast<std::size_t>(shown)] : all->base;
        lines.push_back({QColor(35, 40, 50),
                         shown == Document::kEnvelope
                             ? tr("Envoltória ELU: maior e menor valor entre as combinações últimas (de cálculo)")
                             : tr("%1: %2").arg(QString::fromStdString(c.name()), QString::fromStdString(c.formula()))});
    }
    if (showDeformed_ && deformedScale() > 0 && !document_->shownEnvelope())
        lines.push_back({QColor(130, 60, 170),
                         tr("Deformada ampliada %1 vezes · maior deslocamento %2 mm (%3)")
                             .arg(decimal(deformedScale(), 0), decimal(units::toMilli(r->maxDisplacement), 3))
                             .arg(QString::fromStdString(document_->model().elementName(r->maxDisplacementElement)))});
    if (diagrams_ & AxialForce) lines.push_back({kLooks[0].color, tr("N (kN): positivo é tração")});
    if (diagrams_ & ShearForce) lines.push_back({kLooks[1].color, tr("V (kN): Vy cheio, Vz tracejado")});
    if (diagrams_ & TorsionMoment) lines.push_back({kLooks[3].color, tr("T (kN·m): torção")});
    if (diagrams_ & BendingMoment)
        lines.push_back({kLooks[4].color, tr("M (kN·m), no lado tracionado: Mz cheio, My tracejado")});
    for (const auto& scale : colors_)
        if (scale.what == barStressor() && scale.largest > 0)
            lines.push_back({QColor(35, 40, 50),
                             Canvas::stressLegend(scale.intensity, scale.what, scale.largest)
                                 .section(" Azul", 0, 0) + tr(" É comparação, não verificação.")});
    return lines;
}

namespace {
bool anyDetailed(const Document& d) {
    return !d.columnDesigns().empty() ||
           std::any_of(d.designs().begin(), d.designs().end(),
                       [](const auto& entry) { return !entry.second.stations.empty(); });
}
}

// As duas escalas, com a amostra de cada cor.
void Canvas3D::drawColourKey(QPainter& p, double y) const {
    if (!stressColors_) return;
    const auto line = [&](const QString& title, const std::vector<std::pair<QColor, QString>>& items) {
        const double h = p.fontMetrics().height();
        double x = 10;
        double width = p.fontMetrics().horizontalAdvance(title) + 8;
        for (const auto& [colour, text] : items) width += 12 + 5 + p.fontMetrics().horizontalAdvance(text) + 12;
        p.fillRect(QRectF(x - 3, y - h + 3, width, h + 1), QColor(255, 255, 255, 225));
        p.setPen(QColor(35, 40, 50));
        p.drawText(QPointF(x, y), title);
        x += p.fontMetrics().horizontalAdvance(title) + 8;
        for (const auto& [colour, text] : items) {
            p.fillRect(QRectF(x, y - 10, 12, 12), colour);
            x += 17;
            p.drawText(QPointF(x, y), text);
            x += p.fontMetrics().horizontalAdvance(text) + 12;
        }
        y += h + 2;
    };
    const bool detailed = anyDetailed(*document_);
    if (!colors_.empty())
        line(detailed ? tr("Sem detalhamento, % da maior:") : tr("% da maior:"),
             {{Canvas::stressColor(0.1), "< 20"}, {Canvas::stressColor(0.3), "20–40"},
              {Canvas::stressColor(0.5), "40–60"}, {Canvas::stressColor(0.7), "60–80"},
              {Canvas::stressColor(0.9), "> 80"}});
    if (detailed)
        line(tr("Detalhadas, % do permitido:"),
             {{utilizationColor(0.3), "< 60"}, {utilizationColor(0.7), "60–80"}, {utilizationColor(0.9), "80–100"},
              {utilizationColor(1.5), tr("> 100 ou não atende")}});
}

void Canvas3D::reserveLegend(QPainter& p) const {
    if (!document_->spatialResults()) return;
    double y = 18;
    for (const auto& [color, text] : legend())
        for (const QString& line : text.split('\n')) {
            written_ << QRectF(p.fontMetrics().boundingRect(line)).translated(10, y);
            y += p.fontMetrics().height() + 2;
        }
    if (stressColors_) written_ << QRectF(8, y - p.fontMetrics().height(), 480, 2 * p.fontMetrics().height() + 6);
    // O canto do aviso de valores sem espaço.
    written_ << QRectF(width() - 470, height() - 26, 470, 26);
}

// A legenda no alto à esquerda e, embaixo, quantos valores ficaram de fora.
void Canvas3D::drawLegend(QPainter& p) const {
    if (!document_->spatialResults()) return;
    double y = 18;
    for (const auto& [color, text] : legend())
        for (const QString& line : text.split('\n')) {
            const QRectF box = QRectF(p.fontMetrics().boundingRect(line)).translated(10, y).adjusted(-3, -1, 3, 1);
            p.fillRect(box, QColor(255, 255, 255, 225));
            p.setPen(color);
            p.drawText(QPointF(10, y), line);
            y += p.fontMetrics().height() + 2;
        }
    drawColourKey(p, y);
    if (hidden_ > 0) {
        const QString text = (isVisible() ? tr("%1 valor(es) sem espaço: aproxime com a roda ou clique na barra.")
                                          : tr("%1 valor(es) sem espaço na figura: veja as tabelas.")).arg(hidden_);
        const double x = width() - p.fontMetrics().horizontalAdvance(text) - 10;
        p.setPen(QColor(110, 110, 110));
        p.drawText(QPointF(x, height() - 10), text);
    }
}

// Todos os esforços no ponto da barra sob o mouse.
void Canvas3D::drawReadout(QPainter& p) const {
    const auto& r = document_->spatialResults();
    if (!r || skeleton_ || !shape_.empty() || tool_ != Canvas::Tool::Select || !cursor_ || !hovering_ || pan_ || orbit_) return;
    const auto& m = document_->model();
    if (nodeUnder(*cursor_, kNodePx)) return;
    const auto element = elementUnder(*cursor_, 10);
    if (!element || (!diagrams_ && !document_->selectedElements().contains(*element))) return;
    const auto& e = m.elements().at(*element);
    const QPointF a = camera_.toScreen(m.point3d(e.start)), b = camera_.toScreen(m.point3d(e.end));
    double share = 0;
    draw::distanceToSegment(*cursor_, a, b, &share);
    const double length = m.length(*element);
    const double pixels = std::hypot(b.x() - a.x(), b.y() - a.y());
    double s = std::round(share * length * 100) / 100;
    // Perto de uma ponta ou de um pico, o ponto é exatamente ele.
    const auto near = [&](double at) { return std::abs(share * length - at) / length * pixels < 7; };
    for (const auto& member : shownMembers()) {
        if (member.element != *element) continue;
        for (const auto& look : kLooks) {
            const auto& span = member.effort[index(look.effort)];
            if (!(diagrams_ & look.group) || span.max - span.min < kNothing) continue;
            if (near(span.atMax)) s = span.atMax;
            if (near(span.atMin)) s = span.atMin;
        }
    }
    if (near(0)) s = 0;
    if (near(length)) s = length;
    s = std::clamp(s, 0.0, length);
    const solver::Piece3d* piece = nullptr;
    for (const auto& candidate : r->pieces)
        if (candidate.element == *element && (!piece || candidate.s0 <= s + 1e-9)) piece = &candidate;
    if (!piece) return;
    const auto* envelope = document_->shownEnvelope();
    const auto value = [&](Effort effort) {
        QString shown = decimal(units::toKilo(piece->at(effort, s)));
        if (envelope) {
            // Entre as amostras, em linha reta.
            const auto i = static_cast<std::size_t>(piece - r->pieces.data()), e = static_cast<std::size_t>(effort);
            const double t = (s - piece->s0) / (piece->s1 - piece->s0) * (solver::kEnvelopeSamples - 1);
            const auto k = static_cast<std::size_t>(std::clamp(t, 0.0, solver::kEnvelopeSamples - 2.0));
            const double f = t - static_cast<double>(k);
            const auto mix = [&](const auto& curve) { return curve[k] + (curve[k + 1] - curve[k]) * f; };
            shown = tr("%1 a %2").arg(decimal(units::toKilo(mix(envelope->low[i][e]))),
                                      decimal(units::toKilo(mix(envelope->high[i][e]))));
        }
        return QString("%1 %2 %3").arg(kLooks[effort == Effort::Axial ? 0
                                              : effort == Effort::ShearY ? 1
                                              : effort == Effort::ShearZ ? 2
                                              : effort == Effort::Torsion ? 3
                                              : effort == Effort::MomentZ ? 4 : 5].name,
                                       shown, unit(effort));
    };
    const auto moved = piece->moved(s);
    const double axial = piece->at(Effort::Axial, s);
    readout_ << tr("%1, a %2 m de N%3").arg(QString::fromStdString(m.elementName(*element))).arg(decimal(s)).arg(e.start)
             << value(Effort::Axial) + (envelope ? QString() : axial > kNothing ? tr(" (tração)")
                                        : axial < -kNothing ? tr(" (compressão)") : QString())
             << value(Effort::ShearY) + " · " + value(Effort::ShearZ)
             << value(Effort::Torsion)
             << value(Effort::MomentZ) + " · " + value(Effort::MomentY)
             << tr("deslocamento %1 mm")
                    .arg(decimal(units::toMilli(std::hypot(moved[0], moved[1], moved[2])), 3));
    const QPointF at = camera_.toScreen(m.pointOn3d(*element, s));
    p.setPen(QPen(QColor(35, 40, 50), 2));
    p.setBrush(Qt::white);
    p.drawEllipse(at, 4.5, 4.5);
    const QString text = readout_.join('\n');
    QRectF box = p.fontMetrics().boundingRect(QRect(0, 0, 400, 200), Qt::AlignLeft, text).adjusted(-7, -5, 7, 5);
    box.moveTopRight(QPointF(width() - 8, 8));
    // Não cobre o ponto que está sendo lido.
    if (box.adjusted(-20, -20, 20, 20).contains(at)) box.moveBottomRight(QPointF(width() - 8, height() - 24));
    p.setPen(QColor(150, 155, 165));
    p.setBrush(QColor(255, 255, 255, 240));
    p.drawRect(box);
    p.setPen(QColor(35, 40, 50));
    p.drawText(box.adjusted(7, 5, -7, -5), Qt::AlignLeft, text);
}
}
