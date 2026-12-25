#pragma once
#include "core/drawing/Drawing.h"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <string>

// O traço comum das pranchas: escalas, alturas de letra, números e cotas.
namespace viga::drawing::pen {
inline constexpr double kPaper = 5;    // unidades por milímetro de papel (1:50, em cm)
inline constexpr double kZoom = 2;     // cortes em 1:25
constexpr double mm(double paper) { return paper * kPaper; }
inline constexpr double kSmall = mm(2.0), kNormal = mm(2.5), kTitle = mm(3.5);
constexpr double cm(double metres) { return metres * 100; }

inline std::string decimal(double v, int places) {
    std::ostringstream out;
    out.setf(std::ios::fixed);
    out.precision(places);
    out << (std::abs(v) < 0.5 * std::pow(10, -places) ? 0.0 : v);
    std::string text = out.str();
    std::replace(text.begin(), text.end(), '.', ',');
    return text;
}
inline std::string plain(double v) {
    std::string text = decimal(v, 1);
    if (text.size() > 2 && text.ends_with(",0")) text.resize(text.size() - 2);
    return text;
}
inline std::string centimetres(double metres) { return plain(std::round(metres * 1000) / 10); }
inline std::string phi(double diameter) { return "φ" + plain(diameter * 1000); }

inline void write(Drawing& d, Point at, const std::string& text, double height = kNormal, Align align = Align::Left,
           double angle = 0, Layer layer = Layer::Text) {
    d.texts.push_back({layer, at, height, text, align, angle});
}

// Cota horizontal ou vertical: linha com traços nas pontas e o valor real escrito.
inline void dimension(Drawing& d, Point a, Point b, const std::string& text, double side = 1) {
    d.line(Layer::Dimension, a, b);
    const double tick = mm(1);
    for (const Point& p : {a, b}) d.line(Layer::Dimension, {p.x - tick, p.y - tick}, {p.x + tick, p.y + tick});
    const bool vertical = std::abs(a.x - b.x) < std::abs(a.y - b.y);
    const Point middle{(a.x + b.x) / 2, (a.y + b.y) / 2};
    if (vertical) write(d, {middle.x - (side > 0 ? mm(0.8) : -mm(2.8)), middle.y}, text, kSmall, Align::Center, 90, Layer::Dimension);
    else write(d, {middle.x, middle.y + (side > 0 ? mm(0.8) : -mm(2.8))}, text, kSmall, Align::Center, 0, Layer::Dimension);
}

// Traço de interrupção numa peça que continua.
inline void broken(Drawing& d, Point a, Point b) {
    const Point c{(a.x + b.x) / 2, (a.y + b.y) / 2};
    const double length = std::hypot(b.x - a.x, b.y - a.y), ux = (b.x - a.x) / length, uy = (b.y - a.y) / length, s = mm(1.2);
    d.paths.push_back({Layer::Dimension,
                       {{a.x - ux * s, a.y - uy * s}, {c.x - ux * s, c.y - uy * s}, {c.x - uy * s, c.y + ux * s}, {c.x + uy * s, c.y - ux * s},
                        {c.x + ux * s, c.y + uy * s}, {b.x + ux * s, b.y + uy * s}}, false, false});
}
}
