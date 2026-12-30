#include "core/drawing/JointSheet.h"

#include "core/drawing/Pen.h"

#include <algorithm>
#include <cmath>

namespace viga::drawing {
using namespace pen;
namespace {
using joints::Spot;
using joints::View;

struct Extent {
    double x0 = 1e30, x1 = -1e30, y0 = 1e30, y1 = -1e30;
    void add(const Spot& p) { x0 = std::min(x0, p.x), x1 = std::max(x1, p.x), y0 = std::min(y0, p.y), y1 = std::max(y1, p.y); }
};
Extent extentOf(const View& v) {
    Extent out;
    for (const auto& line : v.lines)
        for (const auto& p : line.points) out.add(p);
    return out;
}
Layer layerOf(View::Ink ink) {
    switch (ink) {
    case View::Ink::Plate: return Layer::Steel;
    case View::Ink::Weld: return Layer::Stirrup;
    case View::Ink::Axis: return Layer::Axis;
    default: return Layer::Concrete;
    }
}
}

int jointScale(const joints::JointDesign& d) {
    double most = 0;
    for (const auto& v : d.views) {
        const auto e = extentOf(v);
        most = std::max({most, e.x1 - e.x0, e.y1 - e.y0});
    }
    return most > 1.8 ? 20 : most > 0.8 ? 10 : 5;
}

Drawing jointDrawing(const joints::JointDesign& d) {
    if (!d.errors.empty()) return {};
    return viewsDrawing(d.views, std::vector<int>(d.views.size(), jointScale(d)));
}

Drawing viewsDrawing(const std::vector<View>& views, const std::vector<int>& scales) {
    Drawing out;
    double x = 0;
    for (std::size_t index = 0; index < views.size(); ++index) {
        const auto& v = views[index];
        const double zoom = 50.0 / scales[index];  // as pranchas são em 1:50
        Drawing part;
        const auto at = [&](const Spot& p) { return Point{cm(p.x) * zoom, cm(p.y) * zoom}; };
        for (const auto& line : v.lines) {
            Path path{layerOf(line.ink), {}, line.closed, line.ink == View::Ink::Hidden || line.ink == View::Ink::Axis};
            for (const auto& p : line.points) path.points.push_back(at(p));
            part.paths.push_back(std::move(path));
        }
        for (const auto& dot : v.dots) {
            const Point c = at(dot.at);
            const double r = cm(dot.diameter) * zoom / 2, arm = r + mm(0.8);
            part.circles.push_back({Layer::Steel, c, r, dot.filled});
            part.line(Layer::Axis, {c.x - arm, c.y}, {c.x + arm, c.y}), part.line(Layer::Axis, {c.x, c.y - arm}, {c.x, c.y + arm});
        }
        for (const auto& s : v.sizes) dimension(part, at(s.a), at(s.b), s.text, s.side);
        // Textos com seta, um abaixo do outro quando caem na mesma altura.
        auto labels = v.labels;
        std::sort(labels.begin(), labels.end(), [](const auto& a, const auto& b) { return a.to.y > b.to.y; });
        std::vector<std::pair<Point, double>> placed;
        for (const auto& l : labels) {
            const Point from = at(l.from);
            Point to = at(l.to);
            const bool right = to.x >= from.x;
            const double wide = textWidth(l.text, kSmall);
            const auto clash = [&](const Point& p) {
                const double a = right ? p.x : p.x - wide;
                return std::any_of(placed.begin(), placed.end(), [&](const auto& q) { return std::abs(q.first.y - p.y) < mm(3.2) && a < q.first.x + q.second && q.first.x < a + wide; });
            };
            while (clash(to)) to.y -= mm(3.4);
            placed.push_back({{right ? to.x : to.x - wide, to.y}, wide});
            part.line(Layer::Dimension, from, to);
            write(part, {to.x + (right ? mm(0.8) : -mm(0.8)), to.y - mm(0.9)}, l.text, kSmall, right ? Align::Left : Align::Right);
        }
        const Box box = part.bounds();
        write(part, {box.x0, box.y1 + mm(4)}, v.title + " (1:" + std::to_string(scales[index]) + ")", kNormal);
        const Box whole = part.bounds();
        out.add(part, {x - whole.x0, -whole.y1});
        x += whole.width() + mm(16);
    }
    return out;
}
}
