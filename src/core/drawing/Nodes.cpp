#include "core/drawing/Nodes.h"

#include "core/concrete/Node.h"
#include "core/drawing/Pen.h"
#include "core/solver/Spatial.h"

#include <set>

namespace viga::drawing {
namespace {
using namespace pen;
using concrete::BarFate;
using concrete::Face;
using concrete::SupportKind;

constexpr double z(double metres) { return cm(metres) * kZoom; }
constexpr double kStub = 0.40;  // quanto se vê de cada pilar e viga além do nó (m)

// Extensão de um contorno ao longo de uma direção.
std::pair<double, double> extent(const std::vector<std::array<double, 2>>& outline, double ux, double uy) {
    double low = 1e30, high = -1e30;
    for (const auto& q : outline) low = std::min(low, q[0] * ux + q[1] * uy), high = std::max(high, q[0] * ux + q[1] * uy);
    return {low, high};
}

// Rótulos em coluna, sem se cobrirem, com um traço até o que nomeiam.
struct Label { double y; double x; std::string text; };
void column(Drawing& d, std::vector<Label> labels, double x) {
    std::sort(labels.begin(), labels.end(), [](const Label& a, const Label& b) { return a.y < b.y; });
    double last = -1e30;
    for (const auto& label : labels) {
        const double at = std::max(label.y, last + mm(3.2));
        d.paths.push_back({Layer::Dimension, {{label.x, label.y}, {x - mm(3), at}, {x - mm(1), at}}, false, false});
        write(d, {x, at - kSmall / 2}, label.text, kSmall);
        last = at;
    }
}

const concrete::Lance* lanceAbove(const concrete::ColumnDesign& c, const concrete::Lance* l) {
    const auto i = static_cast<std::size_t>(l - c.lances.data());
    return i + 1 < c.lances.size() ? &c.lances[i + 1] : nullptr;
}
}

std::string nodeName(const NodeData& data, int beam, std::size_t support) {
    const auto& d = data.beams->at(beam);
    const auto& s = d.holders.at(support);
    return data.model->elementNames(d.elements) + (s.kind == SupportKind::Beam ? " na " : " no ") + data.model->elementNames({s.element});
}

Drawing nodeDrawing(const NodeData& data, int beam, std::size_t support) {
    Drawing out;
    const auto& m = *data.model;
    const auto& d = data.beams->at(beam);
    if (support >= d.holders.size()) return out;
    const auto& s = d.holders[support];
    if (s.kind == SupportKind::Point) return out;
    const auto& params = m.details().at(beam).params;
    const auto& first = m.elements().at(d.elements.front());
    const auto a = m.point3d(first.start), b = m.point3d(first.end);
    const double run = std::hypot(b.x - a.x, b.y - a.y), ux = (b.x - a.x) / run, uy = (b.y - a.y) / run, nx = -uy, ny = ux;
    const bool left = s.x > 1e-6, right = s.x < d.length - 1e-6;
    // Barras em até 10 φ do gancho não bastam para ver: a dobra e o traspasse mandam na janela.
    const double behind = s.before + (left ? kStub : 0.12), ahead = s.after + (right ? kStub : 0.12);
    const double top = -params.drop, bottom = top - d.height;  // o piso é o zero

    // --- corte ao longo da viga
    const concrete::ColumnDesign* column_ = nullptr;
    const concrete::Lance* lance = nullptr;
    if (s.kind == SupportKind::Column) {
        const auto found = data.columns->find(m.detailOf(s.element));
        if (found != data.columns->end() && found->second.errors.empty()) column_ = &found->second, lance = column_->lanceOf(s.element);
        const auto outline = concrete::columnPlan(m, s.element);
        const auto [low, high] = extent(outline, ux, uy);
        const double foot = bottom - kStub;
        if (s.below) {
            for (double x : {low, high}) out.line(Layer::Concrete, {z(x), z(foot)}, {z(x), z(bottom)});
            broken(out, {z(low), z(foot)}, {z(high), z(foot)});
        }
        // Face de fora, onde a viga termina.
        if (!left) out.line(Layer::Concrete, {z(low), z(bottom)}, {z(low), 0});
        if (!right) out.line(Layer::Concrete, {z(high), z(bottom)}, {z(high), 0});
        // Viga rebaixada: a face do pilar aparece entre o topo dela e o piso.
        if (top < -1e-6) {
            if (left) out.line(Layer::Concrete, {z(low), z(top)}, {z(low), 0});
            if (right) out.line(Layer::Concrete, {z(high), z(top)}, {z(high), 0});
        }
        const concrete::Lance* next = lance && s.below ? lanceAbove(*column_, lance) : nullptr;
        std::pair<double, double> upper{low, high};
        if (next) upper = extent(concrete::columnPlan(m, next->elements.front()), ux, uy);
        const bool above = next != nullptr;
        if (above) {
            for (double x : {upper.first, upper.second}) out.line(Layer::Concrete, {z(x), 0}, {z(x), z(kStub)});
            broken(out, {z(upper.first), z(kStub)}, {z(upper.second), z(kStub)});
            if (upper.first > low + 1e-3 && !left) out.line(Layer::Concrete, {z(low), 0}, {z(upper.first), 0});
            if (upper.second < high - 1e-3 && !right) out.line(Layer::Concrete, {z(upper.second), 0}, {z(high), 0});
        } else {
            out.line(Layer::Concrete, {z(low), 0}, {z(high), 0});
        }
        dimension(out, {z(low), z(foot) - mm(5)}, {z(high), z(foot) - mm(5)}, centimetres(high - low), -1);
        if (lance && lance->bars() > 0) {
            // Estribos do pilar também dentro do nó (NBR 6118, 18.4.3).
            const double inset = column_->cover;
            for (double y = foot + lance->spacing / 2; y < top - 0.02 && s.below; y += lance->spacing)
                out.line(Layer::Stirrup, {z(low + inset), z(y)}, {z(high - inset), z(y)});
            if (next && next->bars() > 0)
                for (double y = 0.04; y < kStub; y += next->closeBase > 0 ? next->closeSpacing : next->spacing)
                    out.line(Layer::Stirrup, {z(upper.first + inset), z(y)}, {z(upper.second - inset), z(y)});
            const double to = above ? kStub : -inset, from = s.below ? foot : bottom + inset;
            std::set<long> drawn;
            const concrete::Transition* t = column_->transitionAbove(static_cast<std::size_t>(lance - column_->lances.data()));
            for (const auto& bar : concrete::columnBarsAt(m, *column_, s.element)) {
                const double x = bar.x * ux + bar.y * uy;
                if (!drawn.insert(std::lround(x * 1000) * 10 + static_cast<int>(bar.fate) + (bar.starter ? 5 : 0)).second) continue;
                if (bar.starter) {
                    out.line(Layer::Axis, {z(x), z(std::max(from, -t->starterDown))}, {z(x), z(to)});
                } else if (bar.fate == BarFate::Stop || bar.fate == BarFate::End) {
                    const double side = x < (low + high) / 2 ? 1 : -1, y = above ? -inset : to;
                    out.paths.push_back({Layer::Steel, {{z(x), z(from)}, {z(x), z(y)}, {z(x + side * 0.08), z(y)}}, false, false});
                } else if (bar.fate == BarFate::Crank) {
                    const double side = x < (upper.first + upper.second) / 2 ? 1 : -1;
                    double offset = 0;
                    for (const auto& g : lance->groups)
                        if (g.fate == BarFate::Crank) offset = g.offset;
                    out.paths.push_back({Layer::Steel, {{z(x), z(from)}, {z(x), z(-6 * offset)}, {z(x + side * offset), 0}, {z(x + side * offset), z(to)}}, false, false});
                } else {
                    out.line(Layer::Steel, {z(x), z(from)}, {z(x), z(to)});
                }
            }
        }
    } else {
        // A viga que segura, em corte.
        const double t = -s.drop, u = t - s.height;
        out.rectangle(Layer::Concrete, z(-s.before), z(u), z(s.after), z(t));
        dimension(out, {z(-s.before), z(std::min(u, bottom)) - mm(5)}, {z(s.after), z(std::min(u, bottom)) - mm(5)}, centimetres(s.width()), -1);
        const auto found = data.beams->find(m.detailOf(s.element));
        if (found != data.beams->end() && found->second.errors.empty()) {
            const auto& other = found->second;
            const double cover = m.details().at(found->first).params.cover;
            out.rectangle(Layer::Stirrup, z(-s.before + cover), z(u + cover), z(s.after - cover), z(t - cover));
            // No cruzamento: do começo da viga até este nó.
            double at = 0;
            const auto node = s.x < 1e-6 ? first.start : m.elements().at(d.elements.back()).end;
            for (model::ElementId id : other.elements) {
                if (m.elements().at(id).start == node) break;
                at += m.length(id);
            }
            for (const auto* bar : other.barsAt(at))
                if (bar->face != Face::Flange)
                    out.circles.push_back({Layer::Steel, {z(-s.before + bar->across - (other.boxWidth() - other.width) / 2), z(u + bar->height)},
                                           std::max(z(bar->diameter) / 2, mm(0.4)), true});
        }
    }
    // A viga.
    const double x0 = left ? -behind : (s.kind == SupportKind::Beam ? s.after : 0), x1 = right ? ahead : (s.kind == SupportKind::Beam ? -s.before : 0);
    const double face0 = s.kind == SupportKind::Beam ? s.after : extent(concrete::columnPlan(m, s.element), ux, uy).second;
    const double face1 = s.kind == SupportKind::Beam ? -s.before : extent(concrete::columnPlan(m, s.element), ux, uy).first;
    if (left) {
        for (double y : {top, bottom}) out.line(Layer::Concrete, {z(x0), z(y)}, {z(face1), z(y)});
        broken(out, {z(x0), z(bottom)}, {z(x0), z(top)});
    }
    if (right) {
        for (double y : {top, bottom}) out.line(Layer::Concrete, {z(face0), z(y)}, {z(x1), z(y)});
        broken(out, {z(x1), z(bottom)}, {z(x1), z(top)});
    }
    std::vector<Label> labels;
    std::set<std::string> seen;
    // Onde cada camada fica de verdade, com as barras da outra viga no caminho.
    const auto crossing = [&] {
        double along = 0;
        model::NodeId at = first.start;
        for (model::ElementId id : d.elements) {
            if (s.x < along + 1e-6) break;
            along += m.length(id), at = m.elements().at(id).end;
        }
        return at;
    }();
    const auto stack = concrete::nodeStack(m, crossing, *data.beams);
    const auto settled = [&](int id, Face face, int layer) {
        for (const auto& l : stack.layers)
            if (l.beam == id && l.face == face && l.layer == layer) return l.placed - l.assumed;
        return 0.0;
    };
    // As barras das vigas que chegam de lado, em corte.
    if (s.kind == SupportKind::Column)
        for (const auto& bar : concrete::nodeCage(m, crossing, *data.beams, *data.columns).bars) {
            if (bar.beam == 0 || bar.beam == beam || (bar.kind != concrete::CageBar::Kind::Top && bar.kind != concrete::CageBar::Kind::Bottom)) continue;
            // O trecho horizontal: os dois pontos de mesma altura.
            for (std::size_t i = 1; i < bar.points.size(); ++i) {
                const auto &q0 = bar.points[i - 1], &q1 = bar.points[i];
                if (std::abs(q0[2] - q1[2]) > 1e-6) continue;
                const double dx = q1[0] - q0[0], dy = q1[1] - q0[1], length = std::hypot(dx, dy);
                if (length < 1e-6 || std::abs(dx * ux + dy * uy) / length > 0.3) continue;
                out.circles.push_back({bar.kind == concrete::CageBar::Kind::Top ? Layer::Steel : Layer::Axis, {z((q0[0] + q1[0]) / 2 * ux + (q0[1] + q1[1]) / 2 * uy), z(q0[2])}, std::max(z(bar.diameter) / 2, mm(0.4)), true});
            }
        }
    for (const auto& position : d.positions) {
        if (position.face == Face::Flange) continue;
        const double from = std::max(position.x0 - s.x, -behind), to = std::min(position.x1 - s.x, ahead);
        if (to - from < 0.02) continue;
        const concrete::Bar* bar = nullptr;
        for (const auto& candidate : d.bars)
            if (candidate.position == position.number && (!bar || candidate.layer < bar->layer)) bar = &candidate;
        if (!bar) continue;
        const double y = bottom + bar->height + (position.face == Face::Top ? -d.sinkAt(s.x) : d.sinkAt(s.x, position.face)) + settled(beam, position.face, bar->layer), way = position.face == Face::Top ? -1 : 1;
        const double room = d.height - 2 * params.cover;
        Path line{Layer::Steel, {}, false, position.hanger};
        const bool end0 = position.x0 - s.x > -behind + 1e-6, end1 = position.x1 - s.x < ahead - 1e-6;
        // Uma dobra maior que a viga desce pelo pilar.
        const auto leg = [&](double length) { return s.kind == SupportKind::Column && s.below ? std::min(length, d.height + kStub - 0.05) : std::min(length, room); };
        if (end0 && position.leg0 > 0) line.points.push_back({z(from), z(y + way * leg(position.leg0))});
        line.points.push_back({z(from), z(y)}), line.points.push_back({z(to), z(y)});
        if (end1 && position.leg1 > 0) line.points.push_back({z(to), z(y + way * leg(position.leg1))});
        out.paths.push_back(std::move(line));
        labels.push_back({z(y), right ? z(std::min(to, x1)) : z(to), "N" + std::to_string(position.number) + " " + std::to_string(position.quantity) + " " + phi(position.diameter) +
                                                                         (position.hanger ? " (porta-estribo)" : "")});
    }
    for (const auto& anchor : d.anchors) {
        if (std::abs(anchor.x - s.x) > 1e-6 || anchor.top || !anchor.hairpins) continue;
        const double y = bottom + params.cover + 0.05, tip = s.x < 1e-6 ? s.after - anchor.available : -s.before + anchor.available;
        const double end = tip + (s.x < 1e-6 ? 1 : -1) * anchor.hairpinLeg;
        out.line(Layer::Axis, {z(tip), z(y)}, {z(std::clamp(end, -behind, ahead)), z(y)});
        labels.push_back({z(y), z(std::clamp(end, -behind, ahead)), std::to_string(anchor.hairpins) + " grampo(s) " + phi(anchor.hairpinDiameter) + " C=" + centimetres(anchor.hairpinLength)});
    }
    const double wall = z(ahead) + mm(8);
    column(out, labels, wall);
    dimension(out, {z(-behind) - mm(4), z(bottom)}, {z(-behind) - mm(4), z(top)}, centimetres(d.height));

    // --- planta, embaixo do corte
    Drawing plan;
    const auto at = [&](double x, double y) { return Point{z(x * ux + y * uy), z(x * nx + y * ny)}; };
    const auto polygon = [&](const std::vector<std::array<double, 2>>& outline, bool dashed) {
        Path path{Layer::Concrete, {}, true, dashed};
        for (const auto& q : outline) path.points.push_back(at(q[0], q[1]));
        plan.paths.push_back(std::move(path));
    };
    std::vector<std::array<double, 2>> outline;
    if (s.kind == SupportKind::Column) {
        outline = concrete::columnPlan(m, s.element);
        polygon(outline, false);
        if (lance && column_) {
            if (const auto* next = lanceAbove(*column_, lance); next && s.below) {
                const auto over = concrete::columnPlan(m, next->elements.front());
                double apart = 0;
                for (std::size_t i = 0; i < std::min(over.size(), outline.size()); ++i)
                    apart = std::max(apart, std::hypot(over[i][0] - outline[i][0], over[i][1] - outline[i][1]));
                if (over.size() != outline.size() || apart > 1e-3) polygon(over, true);
            }
            for (const auto& bar : concrete::columnBarsAt(m, *column_, s.element))
                plan.circles.push_back({bar.starter ? Layer::Axis : Layer::Steel, at(bar.x, bar.y), std::max(z(bar.diameter) / 2, mm(0.4)), true});
        }
    }
    const auto node = s.x < 1e-6 ? first.start : [&] {
        double along = 0;
        for (model::ElementId id : d.elements) {
            along += m.length(id);
            if (std::abs(along - s.x) < 1e-6) return m.elements().at(id).end;
        }
        return m.elements().at(d.elements.back()).end;
    }();
    const auto widthOf = [&](model::ElementId id) {
        const auto found = m.sections().find(m.elements().at(id).section);
        if (found == m.sections().end() || found->second.dimensions.empty()) return 0.0;
        return found->second.shape == "t" || found->second.shape == "t_inverted" ? found->second.dimensions[2] : found->second.dimensions[0];
    };
    bool crossed = false;
    for (model::ElementId id : m.elementsOf(node)) {
        if (!m.level(id)) continue;
        const auto& e = m.elements().at(id);
        const auto from = m.point3d(node), to = m.point3d(e.start == node ? e.end : e.start);
        const double length = std::hypot(to.x - from.x, to.y - from.y), ex = (to.x - from.x) / length, ey = (to.y - from.y) / length;
        const double half = widthOf(id) / 2;
        if (!(half > 0)) continue;
        crossed = crossed || std::abs(ex * ux + ey * uy) < 0.7;
        const bool own = std::find(d.elements.begin(), d.elements.end(), id) != d.elements.end();
        // Até a face do pilar; sem pilar, a viga que segura passa direto.
        double begin = 0;
        if (!outline.empty()) begin = extent(outline, ex, ey).second;
        else if (own) begin = std::max(s.before, s.after);
        const double reach = begin + kStub;
        for (double side : {-half, half})
            plan.line(Layer::Concrete, at(ex * begin - ey * side, ey * begin + ex * side), at(ex * reach - ey * side, ey * reach + ex * side));
        broken(plan, at(ex * reach + ey * half, ey * reach - ex * half), at(ex * reach - ey * half, ey * reach + ex * half));
        const Point name = at(ex * (reach + 0.05), ey * (reach + 0.05));
        const Point turned{name.x, name.y - kSmall / 2};
        write(plan, turned, m.elementNames({id}), kSmall, std::abs(ex * ux + ey * uy) > 0.7 ? (ex * ux + ey * uy > 0 ? Align::Left : Align::Right) : Align::Center);
        // As barras de cima e de baixo da primeira camada, na posição que têm na seção.
        const auto detail = data.beams->find(m.detailOf(id));
        if (detail == data.beams->end() || !detail->second.errors.empty()) continue;
        const auto& other = detail->second;
        double start = 0;
        for (model::ElementId k : other.elements) {
            if (k == id) break;
            start += m.length(k);
        }
        const bool forward = e.start == node;
        const double here = forward ? start : start + m.length(id);
        std::set<long> lines;
        // Primeiro as de cima: escondem as de baixo que têm o mesmo prumo.
        for (const Face face : {Face::Top, Face::Bottom})
            for (const auto* bar : other.barsAt(here + (forward ? 1e-3 : -1e-3))) {
                if (bar->layer != 1 || bar->face != face) continue;
                const double u = (bar->across - other.boxWidth() / 2) * (forward ? 1 : -1);
                if (std::abs(u) > half || !lines.insert(std::lround(u * 1000)).second) continue;
                // Quanto a barra passa do nó, para o outro lado.
                const double past = std::min(forward ? here - bar->x0 : bar->x1 - here, begin + 0.02);
                plan.line(face == Face::Top ? Layer::Steel : Layer::Axis, at(-ex * past - ey * u, -ey * past + ex * u), at(ex * reach - ey * u, ey * reach + ex * u));
            }
    }
    const Box low = plan.bounds(), high = out.bounds();
    out.add(plan, {0, high.y0 - mm(10) - low.y1});
    const Box whole = out.bounds();
    write(out, {whole.x0, high.y0 - mm(6)}, "Planta: em vermelho as barras de cima; em azul as de baixo", kSmall);

    // --- o que o cálculo diz da ancoragem
    double y = high.y1 + mm(4);
    std::vector<std::string> text;
    for (const auto& anchor : d.anchors) {
        if (std::abs(anchor.x - s.x) > 1e-6) continue;
        text.push_back(std::string(anchor.top ? "Em cima" : "Embaixo") + ": " + phi(anchor.diameter) + " pede " + centimetres(std::ceil(anchor.needed * 100 - 1e-6) / 100) +
                       " cm da face à ponta do gancho e tem " + centimetres(anchor.available) + (anchor.longBend ? ", com dobra de 35φ" : "") +
                       (anchor.hairpins ? ", com grampos" : anchor.ok ? "" : ": NÃO ANCORA"));
    }
    if (left && right) text.push_back("As barras de baixo que chegam ao apoio passam direto por ele.");
    if (crossed) {
        // Quem passa por cima, como o cálculo considerou.
        bool under = false;
        for (const auto& c : d.crossings)
            if (c.bottom && std::abs(c.x - s.x) < 1e-6)
                text.push_back("As barras de baixo passam por cima das da " + m.elementNames({c.over}) + ": sobem " + plain(std::round(c.loss * 1e4) / 10) + " mm, já descontados no cálculo.");
        for (const auto& settle : stack.settles)
            if (settle.beam == beam)
                text.push_back(std::string("As barras de ") + (settle.face == Face::Top ? "cima" : "baixo") + " ficam mais " + plain(std::round(settle.extra * 1e4) / 10) + " mm para dentro por causa das camadas da outra viga: " +
                               (settle.after > 0 ? "momento em " + plain(std::round(settle.after * 100)) + "% do resistente" + (settle.ok() ? ", atende." : ": NÃO ATENDE.") : std::string("sem momento desse lado, atende.")));
        for (const auto& c : d.crossings)
            if (!c.bottom && std::abs(c.x - s.x) < 1e-6) {
                under = true;
                text.push_back("As barras de cima passam por baixo das da " + m.elementNames({c.over}) + ": descem " + plain(c.loss * 1000) +
                               " mm, já descontados no cálculo.");
            }
        for (const auto& [id, other] : *data.beams) {
            if (under || id == beam) continue;
            for (const auto& c : other.crossings)
                if (!c.bottom && std::find(d.elements.begin(), d.elements.end(), c.over) != d.elements.end() &&
                    (m.elements().at(c.over).start == node || m.elements().at(c.over).end == node) &&
                    std::any_of(other.elements.begin(), other.elements.end(), [&](int e) { return m.elements().at(e).start == node || m.elements().at(e).end == node; })) {
                    text.push_back("As barras de cima passam por cima das da " + m.elementNames(other.elements) + ".");
                    under = true;
                    break;
                }
        }
    }
    for (const auto& j : concrete::jointShears(m, m.details().at(beam), d))
        if (j.support == support)
            text.push_back("Cortante no nó (critério do ACI 318): " + plain(j.force / 1e3) + " kN, resiste a " + plain(j.resistance / 1e3) + " kN" +
                           (j.ok() ? "." : ": NÃO ATENDE."));
    for (std::size_t i = text.size(); i-- > 0; y += mm(4)) write(out, {whole.x0, y}, text[i], kSmall);
    write(out, {whole.x0, y + mm(1)}, nodeName(data, beam, support), kNormal);
    return out;
}

Drawing transitionDrawing(const concrete::ColumnDesign& c, const concrete::Transition& t) {
    Drawing out;
    const auto &low = c.lances.at(t.lower), &up = c.lances.at(t.lower + 1);
    const auto below = concrete::barsOf(low, c.cover), above = concrete::barsOf(up, c.cover);
    const double depth = std::max(t.depth, 0.10);
    double lapTop = t.lap;
    if (t.starters) lapTop = std::max(lapTop, t.starterUp);
    const double head = lapTop + 0.10, foot = -(std::max(depth, t.starters ? t.starterDown : 0.0) + 0.15);
    double x = 0;
    for (int axis : {0, 1}) {  // b na horizontal; depois h
        Drawing view;
        const double w0 = axis ? low.h : low.b, w1 = axis ? up.h : up.b, shift = t.shift[static_cast<std::size_t>(axis)];
        const auto across = [&](const concrete::SteelBar& bar) { return axis ? bar.y : bar.z; };
        for (double side : {-0.5, 0.5}) {
            view.line(Layer::Concrete, {z(side * w0), z(foot)}, {z(side * w0), 0});
            view.line(Layer::Concrete, {z(shift + side * w1), 0}, {z(shift + side * w1), z(head)});
            view.line(Layer::Concrete, {z(side * w0), 0}, {z(shift + side * w1), 0});
        }
        broken(view, {z(-w0 / 2), z(foot)}, {z(w0 / 2), z(foot)});
        broken(view, {z(shift - w1 / 2), z(head)}, {z(shift + w1 / 2), z(head)});
        if (t.floor && t.depth > 0) {
            view.line(Layer::Dimension, {z(-w0 / 2) - mm(4), z(-t.depth)}, {z(w0 / 2) + mm(4), z(-t.depth)}, true);
            view.line(Layer::Dimension, {z(-w0 / 2) - mm(4), 0}, {z(w0 / 2) + mm(4), 0}, true);
        }
        const double s0 = t.resized ? low.closeSpacing : low.spacing, s1 = t.resized ? up.closeSpacing : up.spacing;
        for (double y = -s0 / 2; y > foot + 0.02; y -= s0) view.line(Layer::Stirrup, {z(-w0 / 2 + c.cover), z(y)}, {z(w0 / 2 - c.cover), z(y)});
        for (double y = s1 / 2; y < head - 0.02; y += s1) view.line(Layer::Stirrup, {z(shift - w1 / 2 + c.cover), z(y)}, {z(shift + w1 / 2 - c.cover), z(y)});
        std::set<std::pair<long, int>> drawn;
        for (const auto& link : t.links) {
            const auto once = [&](double at, int kind) { return drawn.insert({std::lround(at * 1000), kind}).second; };
            if (link.lower >= 0) {
                const double u = across(below[static_cast<std::size_t>(link.lower)]);
                if (link.fate == BarFate::Stop) {
                    if (once(u, 0)) view.paths.push_back({Layer::Steel, {{z(u), z(foot)}, {z(u), z(-c.cover)}, {z(u + (u < shift ? 1 : -1) * std::min(0.12, w0 / 3)), z(-c.cover)}}, false, false});
                    continue;
                }
                const double to = shift + across(above[static_cast<std::size_t>(link.upper)]);
                if (link.fate == BarFate::Crank) {
                    const double beside = to + (u < to ? -1 : u > to ? 1 : 0) * std::min((low.phi + up.phi) / 2, std::abs(u - to));
                    if (once(u, 1)) view.paths.push_back({Layer::Steel, {{z(u), z(foot)}, {z(u), z(-6 * std::max(std::abs(u - beside), 1e-6))}, {z(beside), 0}, {z(beside), z(t.lap)}}, false, false});
                } else if (once(u, 2)) {
                    view.line(Layer::Steel, {z(u), z(foot)}, {z(u), z(t.lap)});
                }
                if (once(to, 3)) view.line(Layer::Stirrup, {z(to), 0}, {z(to), z(head)});
            } else {
                const double to = shift + across(above[static_cast<std::size_t>(link.upper)]);
                if (once(to, 4)) view.line(Layer::Axis, {z(to), z(-t.starterDown)}, {z(to), z(t.starterUp)});
                if (once(to, 3)) view.line(Layer::Stirrup, {z(to), 0}, {z(to), z(head)});
            }
        }
        dimension(view, {z(-w0 / 2), z(foot) - mm(5)}, {z(w0 / 2), z(foot) - mm(5)}, centimetres(w0), -1);
        dimension(view, {z(shift - w1 / 2), z(head) + mm(5)}, {z(shift + w1 / 2), z(head) + mm(5)}, centimetres(w1));
        const Box box = view.bounds();
        out.add(view, {x - box.x0, 0});
        if (axis == 0) {
            const double edge = x + box.width() + mm(5);
            dimension(out, {edge, 0}, {edge, z(t.lap)}, centimetres(t.lap));
            if (t.starters) dimension(out, {edge, z(-t.starterDown)}, {edge, 0}, centimetres(t.starterDown));
            if (t.resized) write(out, {edge + mm(4), z(-0.10)}, "estribos c/" + centimetres(low.closeSpacing), kSmall);
        }
        x += box.width() + mm(axis == 0 ? 34 : 14);
    }
    // As duas seções, uma sobre a outra.
    Drawing cut;
    const auto rectangle = [&](const concrete::Lance& l, double dz, double dy, bool dashed) {
        const auto shape = concrete::sectionOf(l, c.cover);
        if (l.shape == concrete::ColumnShape::Circle) {
            cut.circles.push_back({Layer::Concrete, {z(dz), z(dy)}, z(l.b / 2), false});
            return;
        }
        Path path{Layer::Concrete, {}, true, dashed};
        for (const auto& q : shape.outline) path.points.push_back({z(q[0] + dz), z(q[1] + dy)});
        cut.paths.push_back(std::move(path));
    };
    rectangle(low, 0, 0, false), rectangle(up, t.shift[0], t.shift[1], true);
    for (const auto& link : t.links) {
        if (link.lower >= 0) {
            const auto& bar = below[static_cast<std::size_t>(link.lower)];
            const Point at{z(bar.z), z(bar.y)};
            const double r = std::max(z(low.phi) / 2, mm(0.6));
            cut.circles.push_back({Layer::Steel, at, r, link.fate != BarFate::Stop});
            if (link.fate == BarFate::Crank) {
                const auto& to = above[static_cast<std::size_t>(link.upper)];
                cut.line(Layer::Steel, at, {z(to.z + t.shift[0]), z(to.y + t.shift[1])});
            }
        } else {
            const auto& bar = above[static_cast<std::size_t>(link.upper)];
            cut.circles.push_back({Layer::Axis, {z(bar.z + t.shift[0]), z(bar.y + t.shift[1])}, std::max(z(t.starterDiameter) / 2, mm(0.6)), true});
        }
    }
    const Box box = cut.bounds();
    out.add(cut, {x - box.x0, -(box.y0 + box.y1) / 2});
    double y = -(box.y1 - box.y0) / 2 - mm(5);
    const auto note = [&](const std::string& text) { write(out, {x, y}, text, kSmall), y -= mm(4); };
    if (const int n = t.count(BarFate::Straight)) note(std::to_string(n) + " " + phi(low.phi) + " seguem retas, traspasse " + centimetres(t.lap));
    if (const int n = t.count(BarFate::Crank)) note(std::to_string(n) + " " + phi(low.phi) + " desviam (1:6 no máximo)");
    if (const int n = t.count(BarFate::Stop)) note(std::to_string(n) + " " + phi(low.phi) + " param com gancho (vazadas)");
    if (t.starters) note(std::to_string(t.starters) + " arranques " + phi(t.starterDiameter) + " C=" + centimetres(t.starterLength()) + " (azuis)");
    note("Em verde fino, as barras do lance de cima: " + std::to_string(up.bars()) + " " + phi(up.phi));
    if (t.crankStirrups) note("+" + std::to_string(t.crankStirrups) + " estribo(s) junto da dobra");
    const Box whole = out.bounds();
    write(out, {whole.x0, whole.y1 + mm(4)}, "Passagem na cota " + decimal(t.z, 2) + " m: de " + concrete::sizeText(low) + " para " + concrete::sizeText(up), kNormal);
    return out;
}
}
