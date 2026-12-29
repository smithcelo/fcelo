#include "core/drawing/Location.h"

#include "core/concrete/Supports.h"
#include "core/drawing/Pen.h"
#include "core/solver/Spatial.h"

#include <set>

namespace viga::drawing {
namespace {
using namespace pen;

constexpr double kSame = 0.01;  // eixos a menos de 1 cm são o mesmo

struct Foot {
    model::NodeId node = 0;
    model::ElementId column = 0;
    std::vector<std::array<double, 2>> outline;  // no modelo
    double x = 0, y = 0;                         // centro
    double wide = 0, deep = 0;                   // em X e em Y
};

std::string letters(std::size_t i) {
    std::string out;
    for (++i; i > 0; i = (i - 1) / 26) out.insert(out.begin(), static_cast<char>('A' + (i - 1) % 26));
    return out;
}

std::vector<double> clustered(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    std::vector<double> out;
    for (double v : values)
        if (out.empty() || v - out.back() > kSame) out.push_back(v);
    return out;
}
std::size_t axisOf(const std::vector<double>& axes, double v) {
    std::size_t best = 0;
    for (std::size_t i = 0; i < axes.size(); ++i)
        if (std::abs(axes[i] - v) < std::abs(axes[best] - v)) best = i;
    return best;
}

// Posições afastadas de pelo menos "gap", o mais perto possível das desejadas.
std::vector<double> apart(const std::vector<double>& wanted, double gap) {
    struct Block { double sum = 0; int count = 0; double at = 0; };
    std::vector<Block> blocks;
    for (double w : wanted) {
        blocks.push_back({w, 1, w});
        while (blocks.size() > 1) {
            auto& a = blocks[blocks.size() - 2];
            const auto& b = blocks.back();
            const double end = a.at + (a.count - 1) * gap / 2 + gap / 2, start = b.at - (b.count - 1) * gap / 2 - gap / 2;
            if (end <= start + 1e-9) break;
            a.sum += b.sum, a.count += b.count, a.at = a.sum / a.count;
            blocks.pop_back();
        }
    }
    std::vector<double> out;
    for (const auto& b : blocks)
        for (int i = 0; i < b.count; ++i) out.push_back(b.at + (i - (b.count - 1) / 2.0) * gap);
    return out;
}

Box boxOf(const Text& t) {
    const double w = textWidth(t.text, t.height), left = t.align == Align::Left ? 0 : t.align == Align::Center ? -w / 2 : -w;
    Box box;
    if (std::abs(t.angle) < 1) box.add({t.at.x + left, t.at.y}), box.add({t.at.x + left + w, t.at.y + t.height});
    else box.add({t.at.x - t.height, t.at.y + left}), box.add({t.at.x, t.at.y + left + w});
    return box;
}

// Quadro: título, cabeçalho e linhas; em mais de uma parte se passar de "most" linhas.
void table(std::vector<Drawing>& out, const std::string& title, const std::vector<std::string>& head, const std::vector<std::vector<std::string>>& rows) {
    constexpr double kRow = mm(5);
    constexpr std::size_t kMost = 60;
    std::vector<double> widths;
    for (std::size_t c = 0; c < head.size(); ++c) {
        double w = textWidth(head[c], kSmall);
        for (const auto& row : rows) w = std::max(w, textWidth(row[c], kSmall));
        widths.push_back(w + mm(4));
    }
    double total = 0;
    for (double w : widths) total += w;
    for (std::size_t from = 0; from < rows.size(); from += kMost) {
        const std::size_t to = std::min(rows.size(), from + kMost);
        Drawing d;
        double y = 0;
        write(d, {total / 2, mm(1.5)}, title + (from ? " (cont.)" : ""), kNormal, Align::Center, 0, Layer::Table);
        const auto rule = [&] { d.line(Layer::Table, {0, y}, {total, y}); };
        const auto line = [&](const std::vector<std::string>& cells) {
            double x = 0;
            for (std::size_t c = 0; c < cells.size(); x += widths[c], ++c)
                write(d, {x + widths[c] / 2, y - kRow + mm(1.4)}, cells[c], kSmall, Align::Center, 0, Layer::Table);
            y -= kRow;
            rule();
        };
        rule();
        line(head);
        for (std::size_t i = from; i < to; ++i) line(rows[i]);
        double x = 0;
        for (std::size_t c = 0; c <= widths.size(); ++c) {
            d.line(Layer::Table, {x, 0}, {x, y});
            if (c < widths.size()) x += widths[c];
        }
        out.push_back(std::move(d));
    }
}
}

Location locationPlan(const SheetData& data) {
    Location out;
    const auto& m = *data.model;
    std::vector<Foot> feet;
    for (const auto& [node, support] : m.supports()) {
        Foot foot;
        foot.node = node;
        if (!foundations::checkNode(m, node, &foot.column).empty()) continue;
        const auto at = m.point3d(node);
        Box box;
        for (const auto& q : concrete::columnPlan(m, foot.column)) {
            foot.outline.push_back({at.x + q[0], at.y + q[1]});
            box.add({at.x + q[0], at.y + q[1]});
        }
        if (foot.outline.empty()) continue;
        foot.x = (box.x0 + box.x1) / 2, foot.y = (box.y0 + box.y1) / 2;
        foot.wide = box.width(), foot.deep = box.height();
        feet.push_back(std::move(foot));
    }
    if (feet.empty()) return out;
    std::sort(feet.begin(), feet.end(), [](const Foot& a, const Foot& b) { return a.column < b.column; });

    std::vector<double> xs, ys;
    for (const auto& f : feet) xs.push_back(f.x), ys.push_back(f.y);
    out.axesX = clustered(xs), out.axesY = clustered(ys);
    out.x0 = out.axesX.front(), out.y0 = out.axesY.front();
    for (double& v : out.axesX) v -= out.x0;
    for (double& v : out.axesY) v -= out.y0;

    // O que a planta abrange, para escolher a escala.
    Box extent;
    for (const auto& f : feet)
        for (const auto& q : f.outline) extent.add({q[0] - out.x0, q[1] - out.y0});
    std::map<int, foundations::Layout> plans;
    for (const auto& [id, f] : m.footings()) {
        auto plan = foundations::layoutOf(m, f);
        if (!plan.error.empty()) continue;
        const auto at = m.point3d(f.node);
        for (const auto& q : plan.outline) extent.add({at.x + q[0] - out.x0, at.y + q[1] - out.y0});
        plans.emplace(id, std::move(plan));
    }
    double zoom = 1;
    while (out.scale < 200 && (extent.width() * 1000 / out.scale > 700 || extent.height() * 1000 / out.scale > 440)) out.scale *= 2, zoom /= 2;
    const auto at = [&](double x, double y) { return Point{cm(x - out.x0) * zoom, cm(y - out.y0) * zoom}; };
    const Point low{cm(extent.x0) * zoom, cm(extent.y0) * zoom}, high{cm(extent.x1) * zoom, cm(extent.y1) * zoom};

    Drawing d;
    std::vector<Box> taken;
    const auto label = [&](const std::string& text, double height, const std::vector<std::pair<Point, Align>>& places) {
        for (std::size_t i = 0; i <= places.size(); ++i) {
            const auto& [p, align] = places[i < places.size() ? i : 0];
            const Text t{Layer::Text, p, height, text, align, 0};
            const Box box = boxOf(t);
            const bool hits = std::any_of(taken.begin(), taken.end(), [&](const Box& o) {
                return box.x0 < o.x1 && o.x0 < box.x1 && box.y0 < o.y1 && o.y0 < box.y1;
            });
            if (hits && i < places.size()) continue;
            d.texts.push_back(t), taken.push_back(box);
            return;
        }
    };
    // Vigas baldrame: as que saem do pé dos pilares.
    std::set<model::ElementId> ground;
    for (const auto& f : feet)
        for (model::ElementId id : m.elementsOf(f.node))
            if (m.level(id)) ground.insert(id);
    for (model::ElementId id : ground) {
        const auto& e = m.elements().at(id);
        const auto section = m.sections().find(e.section);
        if (section == m.sections().end() || section->second.dimensions.empty()) continue;
        const auto a = m.point3d(e.start), b = m.point3d(e.end);
        const double length = std::hypot(b.x - a.x, b.y - a.y), half = section->second.dimensions[0] / 2,
                     nx = -(b.y - a.y) / length * half, ny = (b.x - a.x) / length * half;
        for (double side : {-1.0, 1.0}) d.line(Layer::Dimension, at(a.x + side * nx, a.y + side * ny), at(b.x + side * nx, b.y + side * ny));
    }
    // Fundações.
    struct Pile { int cap; double x, y, diameter; };
    std::vector<Pile> piles;
    for (const auto& [id, plan] : plans) {
        const auto& f = m.footings().at(id);
        const auto node = m.point3d(f.node);
        Path path{Layer::Axis, {}, true, false};
        for (const auto& q : plan.outline) path.points.push_back(at(node.x + q[0], node.y + q[1]));
        d.paths.push_back(std::move(path));
        if (f.sloped && plan.edge < plan.height - 1e-6) {
            const Point a = at(node.x - plan.topA / 2, node.y - plan.topB / 2), b = at(node.x + plan.topA / 2, node.y + plan.topB / 2);
            d.rectangle(Layer::Axis, a.x, a.y, b.x, b.y);
            for (const double u : {-1.0, 1.0})
                for (const double v : {-1.0, 1.0})
                    d.line(Layer::Axis, at(node.x + u * f.a / 2, node.y + v * f.b / 2), at(node.x + u * plan.topA / 2, node.y + v * plan.topB / 2));
        }
        for (const auto& q : plan.piles) {
            const Point c = at(node.x + q[0], node.y + q[1]);
            const double r = cm(f.pileDiameter / 2) * zoom;
            d.circles.push_back({Layer::Axis, c, r, false});
            d.line(Layer::Dimension, {c.x - r - mm(1), c.y}, {c.x + r + mm(1), c.y}), d.line(Layer::Dimension, {c.x, c.y - r - mm(1)}, {c.x, c.y + r + mm(1)});
            piles.push_back({id, node.x + q[0] - out.x0, node.y + q[1] - out.y0, f.pileDiameter});
            label("E" + std::to_string(piles.size()), kSmall, {{{c.x + mm(0.8), c.y - r - mm(2.8)}, Align::Left}, {{c.x + mm(0.8), c.y + r + mm(0.8)}, Align::Left}, {{c.x + r * 0.75 + mm(0.5), c.y + r * 0.75 + mm(0.3)}, Align::Left}});
        }
        if (plan.beam) {
            const double half = f.beamWidth / 2, u0 = plan.sign * plan.from, u1 = plan.sign * plan.to;
            const auto a = plan.alongX ? std::array{u0, -half} : std::array{-half, u0}, b = plan.alongX ? std::array{u1, half} : std::array{half, u1};
            const Point p = at(node.x + a[0], node.y + a[1]), q = at(node.x + b[0], node.y + b[1]);
            d.rectangle(Layer::Axis, std::min(p.x, q.x), std::min(p.y, q.y), std::max(p.x, q.x), std::max(p.y, q.y));
        }
    }
    // Pilares, cheios de contorno forte, com o centro marcado.
    for (const auto& f : feet) {
        const auto& section = m.sections().at(m.elements().at(f.column).section);
        if (section.shape == "circle") {
            d.circles.push_back({Layer::Concrete, at(f.x, f.y), cm(f.wide / 2) * zoom, false});
        } else {
            Path path{Layer::Concrete, {}, true, false};
            for (const auto& q : f.outline) path.points.push_back(at(q[0], q[1]));
            const auto corners = path.points;
            d.paths.push_back(std::move(path));
            if (corners.size() == 4) d.line(Layer::Concrete, corners[0], corners[2]);  // pilar que nasce
        }
        taken.push_back({at(f.x - f.wide / 2, 0).x, at(0, f.y - f.deep / 2).y, at(f.x + f.wide / 2, 0).x, at(0, f.y + f.deep / 2).y});
    }
    for (const auto& f : feet) {
        const Point a = at(f.x - f.wide / 2, f.y - f.deep / 2), b = at(f.x + f.wide / 2, f.y + f.deep / 2);
        label(m.elementName(f.column), kNormal,
              {{{b.x + mm(1), b.y + mm(1)}, Align::Left}, {{a.x - mm(1), b.y + mm(1)}, Align::Right}, {{b.x + mm(1), a.y - mm(3.5)}, Align::Left},
               {{a.x - mm(1), a.y - mm(3.5)}, Align::Right}, {{b.x + mm(1), b.y + mm(4.5)}, Align::Left}, {{a.x - mm(1), b.y + mm(4.5)}, Align::Right}});
    }
    for (const auto& [id, plan] : plans) {
        const auto& f = m.footings().at(id);
        const auto node = m.point3d(f.node);
        Box box;
        for (const auto& q : plan.outline) box.add(at(node.x + q[0], node.y + q[1]));
        const std::string text = foundations::nameOf(f) + " " + centimetres(box.width() / 100 / zoom) + "×" + centimetres(box.height() / 100 / zoom) + "×" + centimetres(f.h) +
                                 (f.sloped && plan.edge < plan.height - 1e-6 ? "/" + centimetres(plan.edge) : std::string());
        // Ao lado do eixo, para a linha não cortar o texto; o terceiro lugar é do outro lado.
        const double axis = at(node.x, 0).x, beside = std::max(axis, box.x0) + mm(2), before = axis - mm(2);
        std::vector<std::pair<Point, Align>> places;
        for (const auto& [x, align] : {std::pair{beside, Align::Left}, std::pair{before, Align::Right}})
            for (double v : {box.y0 - mm(3), box.y1 + mm(1), box.y0 - mm(6), box.y1 + mm(4)}) places.push_back({{x, v}, align});
        label(text, kSmall, places);
    }
    // Eixos: em cima os de X, à esquerda os de Y. Entre a linha e o círculo, o desvio que for preciso.
    const auto axes = [&](const std::vector<double>& list, bool vertical) {
        std::vector<double> where;
        for (double v : list) where.push_back(cm(v) * zoom);
        const auto spots = apart(where, mm(9));
        // t: ao longo dos eixos cotados; s: para fora da planta.
        const double edge = vertical ? high.y : -low.x, far = vertical ? low.y : -high.x;
        const auto to = [&](double t, double s) { return vertical ? Point{t, s} : Point{-s, t}; };
        const auto line = [&](Point a, Point b) { d.line(Layer::Dimension, a, b, true); };
        const double chain = edge + mm(9), total = chain + mm(6), bend = total + mm(3), bubble = bend + mm(9);
        for (std::size_t i = 0; i < where.size(); ++i) {
            line(to(where[i], far - mm(4)), to(where[i], bend));
            d.line(Layer::Dimension, to(where[i], bend), to(spots[i], bend + mm(4)));
            const Point c = to(spots[i], bubble);
            d.line(Layer::Dimension, to(spots[i], bend + mm(4)), to(spots[i], bubble - mm(3.5)));
            d.circles.push_back({Layer::Table, c, mm(3.5), false});
            write(d, {c.x, c.y - kNormal / 2}, vertical ? std::to_string(i + 1) : letters(i), kNormal, Align::Center, 0, Layer::Table);
            // Cota acumulada, para esticar a trena uma vez só.
            const std::string sum = centimetres(list[i]);
            if (vertical) write(d, {c.x + kSmall / 2, c.y + mm(4.5)}, sum, kSmall, Align::Left, 90, Layer::Dimension);
            else write(d, {c.x - mm(4.5), c.y - kSmall / 2}, sum, kSmall, Align::Right, 0, Layer::Dimension);
        }
        bool raised = false;
        for (std::size_t i = 0; i + 1 < where.size(); ++i) {
            const std::string text = centimetres(list[i + 1] - list[i]);
            const Point a = to(where[i], chain), b = to(where[i + 1], chain);
            const bool tight = where[i + 1] - where[i] < textWidth(text, kSmall) + mm(1.5);
            raised = tight && !raised;
            if (!raised) {
                dimension(d, a, b, text);
            } else {
                dimension(d, a, b, "");
                const double middle = (where[i] + where[i + 1]) / 2;
                if (vertical) write(d, {middle, chain - mm(3)}, text, kSmall, Align::Center, 0, Layer::Dimension);
                else write(d, {-chain + mm(3), middle}, text, kSmall, Align::Center, 90, Layer::Dimension);
            }
        }
        if (where.size() > 2) {
            // O valor fica entre dois eixos, para não cair em cima de um deles.
            const std::size_t i = (where.size() - 1) / 2;
            const double middle = (where[i] + where[i + 1]) / 2;
            dimension(d, to(where.front(), total), to(where.back(), total), "");
            if (vertical) write(d, {middle, total + mm(0.8)}, centimetres(list.back()), kSmall, Align::Center, 0, Layer::Dimension);
            else write(d, {-total - mm(0.8), middle}, centimetres(list.back()), kSmall, Align::Center, 90, Layer::Dimension);
        }
    };
    axes(out.axesX, true), axes(out.axesY, false);
    // Origem.
    d.circles.push_back({Layer::Steel, {0, 0}, mm(1), true});
    std::string origin = "Origem das cotas (ponto vermelho): eixo 1 com eixo A, no centro dos pilares";
    if (std::abs(out.x0) > 1e-4 || std::abs(out.y0) > 1e-4)
        origin += "; no modelo, X = " + centimetres(out.x0) + " e Y = " + centimetres(out.y0) + " cm";
    double y = low.y - mm(12);
    write(d, {low.x, y}, origin + ".", kSmall);
    write(d, {low.x, y -= mm(4)}, "Cotas entre eixos e, junto aos círculos, acumuladas desde a origem. O eixo passa no centro do pilar do primeiro lance.", kSmall);
    if (!plans.empty()) write(d, {low.x, y -= mm(4)}, "Em azul, as fundações, com lado X × lado Y × altura.", kSmall);
    write(d, {low.x, d.bounds().y1 + mm(5)}, "Planta de locação — 1:" + std::to_string(out.scale), kTitle);
    out.blocks.push_back(std::move(d));

    // Quadros.
    const bool any = !plans.empty();
    std::vector<std::string> head{"Pilar", "Seção X×Y (cm)", "Eixos", "X (cm)", "Y (cm)"};
    if (data.feet) head.insert(head.end(), {"N máx. (kN)", "N mín. (kN)"});
    if (any) head.insert(head.end(), {"Fundação", "Centro X", "Centro Y", "Base (cm)"});
    std::vector<std::vector<std::string>> rows;
    for (const auto& f : feet) {
        const auto& section = m.sections().at(m.elements().at(f.column).section);
        std::vector<std::string> row{m.elementName(f.column), section.shape == "circle" ? "φ" + centimetres(f.wide) : centimetres(f.wide) + "×" + centimetres(f.deep),
                                     letters(axisOf(out.axesY, f.y - out.y0)) + "-" + std::to_string(axisOf(out.axesX, f.x - out.x0) + 1),
                                     centimetres(f.x - out.x0), centimetres(f.y - out.y0)};
        if (data.feet) {
            const auto load = data.feet->find(f.node);
            for (std::size_t k : {0u, 1u}) row.push_back(load == data.feet->end() ? "—" : decimal(load->second[k] / 1e3, 0));
        }
        if (any) {
            const auto own = std::find_if(plans.begin(), plans.end(), [&](const auto& item) {
                return m.footings().at(item.first).serves(f.node);
            });
            if (own == plans.end()) {
                row.insert(row.end(), {"—", "—", "—", "—"});
            } else {
                const auto& g = m.footings().at(own->first);
                const auto node = m.point3d(g.node);
                row.insert(row.end(), {foundations::nameOf(g), centimetres(node.x + own->second.cx - out.x0), centimetres(node.y + own->second.cy - out.y0), "−" + centimetres(g.depth)});
            }
        }
        rows.push_back(std::move(row));
    }
    table(out.blocks, "LOCAÇÃO DOS PILARES", head, rows);
    rows.clear();
    for (std::size_t i = 0; i < piles.size(); ++i)
        rows.push_back({"E" + std::to_string(i + 1), foundations::nameOf(m.footings().at(piles[i].cap)), "φ" + centimetres(piles[i].diameter), centimetres(piles[i].x), centimetres(piles[i].y)});
    if (!rows.empty()) table(out.blocks, "LOCAÇÃO DAS ESTACAS", {"Estaca", "Bloco", "Diâmetro (cm)", "X (cm)", "Y (cm)"}, rows);
    return out;
}
}
