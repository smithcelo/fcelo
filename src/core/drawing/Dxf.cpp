#include "core/drawing/Drawing.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <locale>
#include <numbers>
#include <ostream>
#include <sstream>

namespace viga::drawing {
namespace {
struct LayerStyle { const char* name; int color; };
constexpr LayerStyle kLayers[] = {{"SIGMA-CONCRETO", 7}, {"SIGMA-ARMADURA", 1}, {"SIGMA-ESTRIBOS", 3},
                                  {"SIGMA-COTAS", 8}, {"SIGMA-TEXTOS", 7}, {"SIGMA-EIXOS", 5},
                                  {"SIGMA-TABELAS", 7}, {"SIGMA-FOLHA", 7}};

std::vector<char32_t> decode(const std::string& text) {
    std::vector<char32_t> out;
    for (std::size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i]);
        const int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        char32_t code = extra == 3 ? c & 0x07 : extra == 2 ? c & 0x0F : extra == 1 ? c & 0x1F : c;
        for (int k = 1; k <= extra && i + static_cast<std::size_t>(k) < text.size(); ++k)
            code = (code << 6) | (static_cast<unsigned char>(text[i + static_cast<std::size_t>(k)]) & 0x3F);
        out.push_back(code);
        i += static_cast<std::size_t>(extra) + 1;
    }
    return out;
}

// Texto na página de código 1252, a do R12 em português.
std::string encode(const std::string& text) {
    std::string out;
    for (char32_t c : decode(text)) {
        if (c == U'φ' || c == U'Ø') out += "%%c";
        else if (c == U'–') out += '\x96';
        else if (c == U'—') out += '\x97';
        else if (c == U'−') out += '-';
        else if (c == U'≥') out += ">=";
        else if (c == U'≤') out += "<=";
        else if (c < 32) out += ' ';
        else if (c < 128 || (c >= 160 && c < 256)) out += static_cast<char>(c);
        else out += '?';
    }
    return out;
}

class Writer {
public:
    explicit Writer(std::ostream& out) : out_(out) {}
    void put(int code, const std::string& value) { out_ << std::setw(3) << code << "\r\n" << value << "\r\n"; }
    void put(int code, int value) { put(code, std::to_string(value)); }
    void number(int code, double value) {
        std::ostringstream text;
        text.imbue(std::locale::classic());
        text << std::fixed << std::setprecision(4) << (std::abs(value) < 5e-5 ? 0.0 : value);
        put(code, text.str());
    }
    void point(Point p, int base = 10) { number(base, p.x), number(base + 10, p.y), number(base + 20, 0); }
    void entity(const char* type, Layer layer) { put(0, type), put(8, layerName(layer)); }

private:
    std::ostream& out_;
};

void path(Writer& w, const Path& p, Point at) {
    const auto moved = [&](Point q) { return Point{q.x + at.x, q.y + at.y}; };
    if (p.points.size() < 2) return;
    if (p.points.size() == 2 && !p.closed) {
        w.entity("LINE", p.layer);
        if (p.dashed) w.put(6, "DASHED");
        w.point(moved(p.points[0])), w.point(moved(p.points[1]), 11);
        return;
    }
    w.entity("POLYLINE", p.layer);
    if (p.dashed) w.put(6, "DASHED");
    w.put(66, 1), w.point({}), w.put(70, p.closed ? 1 : 0);
    for (const auto& q : p.points) w.entity("VERTEX", p.layer), w.point(moved(q));
    w.entity("SEQEND", p.layer);
}

void circle(Writer& w, const Circle& c, Point at) {
    const Point center{c.center.x + at.x, c.center.y + at.y};
    if (!c.filled) {
        w.entity("CIRCLE", c.layer), w.point(center), w.number(40, c.radius);
        return;
    }
    // Disco cheio no R12: dois arcos de raio r/2 com largura r (o "donut").
    w.entity("POLYLINE", c.layer);
    w.put(66, 1), w.point({}), w.put(70, 1), w.number(40, c.radius), w.number(41, c.radius);
    for (double side : {-0.5, 0.5})
        w.entity("VERTEX", c.layer), w.point({center.x + side * c.radius, center.y}), w.number(42, 1);
    w.entity("SEQEND", c.layer);
}

void text(Writer& w, const Text& t, Point at) {
    const Point p{t.at.x + at.x, t.at.y + at.y};
    w.entity("TEXT", t.layer), w.point(p), w.number(40, t.height), w.put(1, encode(t.text));
    if (t.angle != 0) w.number(50, t.angle);
    w.put(7, "SIGMA");
    if (t.align != Align::Left) w.put(72, t.align == Align::Center ? 1 : 2), w.point(p, 11);
}
}

const char* layerName(Layer layer) { return kLayers[static_cast<std::size_t>(layer)].name; }
int layerColor(Layer layer) { return kLayers[static_cast<std::size_t>(layer)].color; }

void Box::add(Point p) {
    x0 = std::min(x0, p.x), y0 = std::min(y0, p.y), x1 = std::max(x1, p.x), y1 = std::max(y1, p.y);
}

double textWidth(const std::string& text, double height) {
    return 0.80 * height * static_cast<double>(decode(text).size());
}

void Drawing::rectangle(Layer layer, double x0, double y0, double x1, double y1) {
    paths.push_back({layer, {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}, true, false});
}

void Drawing::add(const Drawing& other, Point offset, double scale) {
    const auto moved = [&](Point p) { return Point{p.x * scale + offset.x, p.y * scale + offset.y}; };
    for (Path p : other.paths) {
        for (auto& q : p.points) q = moved(q);
        paths.push_back(std::move(p));
    }
    for (Circle c : other.circles) c.center = moved(c.center), c.radius *= scale, circles.push_back(c);
    for (Text t : other.texts) t.at = moved(t.at), texts.push_back(std::move(t));
}

Box Drawing::bounds() const {
    Box box;
    for (const auto& p : paths)
        for (const auto& q : p.points) box.add(q);
    for (const auto& c : circles)
        box.add({c.center.x - c.radius, c.center.y - c.radius}), box.add({c.center.x + c.radius, c.center.y + c.radius});
    for (const auto& t : texts) {
        const double w = textWidth(t.text, t.height), from = t.align == Align::Left ? 0 : t.align == Align::Center ? -w / 2 : -w;
        const double a = t.angle * std::numbers::pi / 180, cos = std::cos(a), sin = std::sin(a);
        for (double u : {from, from + w})
            for (double v : {-0.25 * t.height, t.height}) box.add({t.at.x + u * cos - v * sin, t.at.y + u * sin + v * cos});
    }
    return box;
}

void writeDxf(std::ostream& out, const std::vector<Sheet>& sheets) {
    Writer w(out);
    constexpr double kGap = 250;
    double right = 0, top = 0;
    for (const auto& sheet : sheets) right += sheet.width + kGap, top = std::max(top, sheet.height);
    w.put(0, "SECTION"), w.put(2, "HEADER");
    w.put(9, "$ACADVER"), w.put(1, "AC1009");
    w.put(9, "$DWGCODEPAGE"), w.put(3, "ANSI_1252");
    w.put(9, "$EXTMIN"), w.point({0, 0});
    w.put(9, "$EXTMAX"), w.point({std::max(right - kGap, 1.0), std::max(top, 1.0)});
    w.put(9, "$LTSCALE"), w.number(40, 1);
    w.put(0, "ENDSEC");

    w.put(0, "SECTION"), w.put(2, "TABLES");
    w.put(0, "TABLE"), w.put(2, "LTYPE"), w.put(70, 2);
    w.put(0, "LTYPE"), w.put(2, "CONTINUOUS"), w.put(70, 0), w.put(3, "Solid line"), w.put(72, 65), w.put(73, 0), w.number(40, 0);
    w.put(0, "LTYPE"), w.put(2, "DASHED"), w.put(70, 0), w.put(3, "__ __ __"), w.put(72, 65), w.put(73, 2), w.number(40, 20),
        w.number(49, 12), w.number(49, -8);
    w.put(0, "ENDTAB");
    constexpr int kCount = static_cast<int>(Layer::kCount);
    w.put(0, "TABLE"), w.put(2, "LAYER"), w.put(70, kCount + 1);
    w.put(0, "LAYER"), w.put(2, "0"), w.put(70, 0), w.put(62, 7), w.put(6, "CONTINUOUS");
    for (const auto& layer : kLayers)
        w.put(0, "LAYER"), w.put(2, layer.name), w.put(70, 0), w.put(62, layer.color), w.put(6, "CONTINUOUS");
    w.put(0, "ENDTAB");
    w.put(0, "TABLE"), w.put(2, "STYLE"), w.put(70, 1);
    w.put(0, "STYLE"), w.put(2, "SIGMA"), w.put(70, 0), w.number(40, 0), w.number(41, 1), w.number(50, 0), w.put(71, 0),
        w.number(42, 12.5), w.put(3, "arial.ttf"), w.put(4, "");
    w.put(0, "ENDTAB");
    w.put(0, "ENDSEC");
    w.put(0, "SECTION"), w.put(2, "BLOCKS"), w.put(0, "ENDSEC");

    w.put(0, "SECTION"), w.put(2, "ENTITIES");
    Point at;
    for (const auto& sheet : sheets) {
        for (const auto& p : sheet.drawing.paths) path(w, p, at);
        for (const auto& c : sheet.drawing.circles) circle(w, c, at);
        for (const auto& t : sheet.drawing.texts) text(w, t, at);
        at.x += sheet.width + kGap;
    }
    w.put(0, "ENDSEC"), w.put(0, "EOF");
}
}
