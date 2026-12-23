#pragma once
#include <iosfwd>
#include <string>
#include <vector>

// Desenho técnico em 2D, sem depender de tela: linhas, círculos e textos em camadas.
// Unidade: centímetro. Uma prancha de escala 1:50 tem 5 unidades por milímetro de papel.
namespace viga::drawing {

enum class Layer { Concrete, Steel, Stirrup, Dimension, Text, Axis, Table, Frame, kCount };
const char* layerName(Layer layer);  // nome no DXF: "SIGMA-ARMADURA"
int layerColor(Layer layer);         // índice de cor do AutoCAD

enum class Align { Left, Center, Right };

struct Point {
    double x = 0, y = 0;
};
struct Path {
    Layer layer = Layer::Concrete;
    std::vector<Point> points;
    bool closed = false, dashed = false;
};
struct Circle {
    Layer layer = Layer::Steel;
    Point center;
    double radius = 0;
    bool filled = false;
};
// at: base da linha do texto. O φ é gravado no DXF como o símbolo de diâmetro.
struct Text {
    Layer layer = Layer::Text;
    Point at;
    double height = 0;  // altura das maiúsculas
    std::string text;   // UTF-8
    Align align = Align::Left;
    double angle = 0;   // graus, anti-horário
};
struct Box {
    double x0 = 1e30, y0 = 1e30, x1 = -1e30, y1 = -1e30;
    bool empty() const { return x1 < x0; }
    double width() const { return empty() ? 0 : x1 - x0; }
    double height() const { return empty() ? 0 : y1 - y0; }
    void add(Point p);
};

struct Drawing {
    std::vector<Path> paths;
    std::vector<Circle> circles;
    std::vector<Text> texts;
    void line(Layer layer, Point a, Point b, bool dashed = false) { paths.push_back({layer, {a, b}, false, dashed}); }
    void rectangle(Layer layer, double x0, double y0, double x1, double y1);
    void add(const Drawing& other, Point offset, double scale = 1);  // o texto não muda de altura
    Box bounds() const;
};
// Largura aproximada de um texto, para compor tabelas.
double textWidth(const std::string& text, double height);

struct Sheet {
    std::string title;
    double width = 0, height = 0;  // unidades do desenho; canto inferior esquerdo em (0, 0)
    Drawing drawing;
};

// DXF R12 (AC1009), que todo CAD lê, com as pranchas lado a lado no espaço do modelo.
void writeDxf(std::ostream& out, const std::vector<Sheet>& sheets);
}
