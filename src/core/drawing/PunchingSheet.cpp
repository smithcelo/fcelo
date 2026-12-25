#include "core/drawing/PunchingSheet.h"

#include "core/drawing/Pen.h"

namespace viga::drawing {
using namespace pen;

Drawing punchingDrawing(const slabs::SlabColumn& c, int slab, const std::vector<concrete::Piece>& pieces, const std::string& name, bool raft) {
    Drawing out;
    constexpr double k = kZoom * 100;
    const auto& in = c.input;
    const auto& r = c.result;
    const auto low = in.column.low(), high = in.column.high();
    // --- planta
    const auto at = [&](const slabs::Point2& p) { return Point{p[0] * k, p[1] * k}; };
    if (in.column.round()) {
        out.circles.push_back({Layer::Concrete, at(in.column.hull.front()), in.column.radius * k, false});
    } else {
        Path path{Layer::Concrete, {}, true, false};
        for (const auto& p : in.column.hull) path.points.push_back(at(p));
        out.paths.push_back(std::move(path));
    }
    const auto contour = [&](const std::vector<std::vector<slabs::Point2>>& pieces, Layer layer) {
        for (const auto& piece : pieces) {
            Path path{layer, {}, false, true};
            for (std::size_t i = 0; i < piece.size(); i += 4) path.points.push_back(at(piece[i]));
            if (!piece.empty()) path.points.push_back(at(piece.back()));
            if (path.points.size() > 1) out.paths.push_back(std::move(path));
        }
    };
    contour(c.critical, Layer::Axis);
    if (r.studs.layers) contour(c.outer, Layer::Dimension);
    const double dot = std::max(r.studs.diameter * 1.5 * k, mm(0.45));
    for (const auto& p : c.studs) out.circles.push_back({Layer::Stirrup, at(p), dot, true});
    dimension(out, {low[0] * k, low[1] * k - mm(3)}, {high[0] * k, low[1] * k - mm(3)}, centimetres(high[0] - low[0]), -1);
    dimension(out, {low[0] * k - mm(3), low[1] * k}, {low[0] * k - mm(3), high[1] * k}, centimetres(high[1] - low[1]));
    Box plan = out.bounds();
    // --- corte, embaixo da planta
    const double top = plan.y0 - mm(raft ? 26 : 16), bottom = top - in.h * k;
    const double base = raft ? top : bottom, away = raft ? 1 : -1;  // a face do pilar, e para onde ele vai
    const double x0 = std::min(plan.x0, low[0] * k - mm(12)), x1 = std::max(plan.x1, high[0] * k + mm(12));
    const double left = r.freeSides[0] ? low[0] * k : x0, right = r.freeSides[1] ? high[0] * k : x1;
    const double flat = raft ? bottom : top;
    out.line(Layer::Concrete, {left, flat}, {right, flat});
    out.line(Layer::Concrete, {left, base}, {low[0] * k, base}), out.line(Layer::Concrete, {high[0] * k, base}, {right, base});
    for (double x : {low[0] * k, high[0] * k}) out.line(Layer::Concrete, {x, base}, {x, base + away * mm(10)});
    broken(out, {low[0] * k, base + away * mm(10)}, {high[0] * k, base + away * mm(10)});
    if (r.freeSides[0]) out.line(Layer::Concrete, {left, bottom}, {left, top});
    else broken(out, {left, bottom}, {left, top});
    if (r.freeSides[1]) out.line(Layer::Concrete, {right, bottom}, {right, top});
    else broken(out, {right, bottom}, {right, top});
    const double cover = in.cover * k;
    const double pulled = raft ? bottom + cover + mm(0.4) : top - cover - mm(0.4);
    out.line(Layer::Steel, {left + cover, pulled}, {right - cover, pulled});
    const auto& s = r.studs;
    for (int layer = 0; layer < s.layers; ++layer)
        for (const int side : {0, 1}) {
            if (r.freeSides[static_cast<std::size_t>(side)]) continue;
            const double x = (side ? high[0] : low[0]) * k + (side ? 1 : -1) * (s.first + layer * s.spacing) * k;
            out.line(Layer::Stirrup, {x, bottom + cover}, {x, top - cover});
            for (double y : {bottom + cover, top - cover}) out.line(Layer::Stirrup, {x - dot, y}, {x + dot, y});
        }
    if (s.layers) {
        const std::size_t side = r.freeSides[1] ? 0 : 1;
        const double sign = side ? 1 : -1, face = (side ? high[0] : low[0]) * k, y = raft ? top + mm(12) : top + mm(3);
        dimension(out, {face, y}, {face + sign * s.first * k, y}, centimetres(s.first));
        dimension(out, {face + sign * s.first * k, y + mm(4)}, {face + sign * s.reach() * k, y + mm(4)},
                  std::to_string(s.layers - 1) + "×" + centimetres(s.spacing));
    }
    dimension(out, {x0 - mm(4), bottom}, {x0 - mm(4), top}, centimetres(in.h));
    // Barras contra o colapso progressivo.
    double y = bottom - mm(raft ? 5 : 15);
    for (const auto& bar : pieces) {
        if (bar.use != concrete::BarUse::SlabIntegrity || bar.owner != concrete::Owner::Slab || bar.id != slab) continue;
        const double cx = (bar.x0 + bar.x1) / 2 - c.x, cy = (bar.y0 + bar.y1) / 2 - c.y;
        if (std::abs(cx) > (bar.x1 - bar.x0) / 2 + 0.01 || std::abs(cy) > (bar.y1 - bar.y0) / 2 + 0.01) continue;
        if (bar.alongX) {
            const double from = std::max(left + cover, (bar.x0 - c.x) * k), to = std::min(right - cover, (bar.x1 - c.x) * k);
            out.line(Layer::Steel, {from, bottom + cover + mm(0.4)}, {to, bottom + cover + mm(0.4)});
        }
        write(out, {x0, y}, "N" + std::to_string(bar.number) + " " + std::to_string(bar.quantity) + " " + phi(bar.diameter) + " C=" + std::to_string(static_cast<int>(std::ceil(bar.length * 100 - 1e-6))) +
                                (bar.alongX ? " em X" : " em Y") + ", embaixo, passando entre as barras do pilar", kSmall);
        y -= mm(4);
    }
    if (s.layers)
        write(out, {x0, y}, std::to_string(s.count()) + " conectores " + phi(s.diameter) + " × " + centimetres(s.height) + " cm: " + std::to_string(s.layers) +
                                " linhas de " + std::to_string(s.each) + ", cabeças de " + plain(3 * s.diameter * 1000) + " mm", kSmall);
    else
        write(out, {x0, y}, "Sem conectores: o concreto resiste à punção sozinho.", kSmall);
    y -= mm(4);
    write(out, {x0, y}, "Tracejado azul: contorno " + (r.nearer > 0 ? "a " + centimetres(r.nearer) + " cm" : std::string("C' (2d)")) + std::string(s.layers ? "; cinza: C''" : ""), kSmall);
    write(out, {x0, plan.y1 + mm(8)}, "Força de cálculo " + plain(std::round(r.force / 1e3)) + " kN; τSd " + decimal(r.tau / 1e6, 2) + ", τRd1 " + decimal(r.plain / 1e6, 2) + " MPa" +
                                          (s.layers ? "; com conectores " + decimal(r.tauStuds / 1e6, 2) : std::string()), kSmall);
    write(out, {x0, plan.y1 + mm(13)}, "Punção: " + name, kTitle);
    return out;
}
}
