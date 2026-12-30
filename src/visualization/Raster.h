#pragma once
#include <QPointF>
#include <cstdint>
#include <vector>

// Desenho rápido de muitas formas pequenas (diagramas, cargas) numa imagem, com as bordas suavizadas. As
// formas entram numa lista, já em pontos da tela, e a imagem é feita de uma vez, em todos os núcleos. O
// resultado não depende de quantos são.
namespace viga::view {

class Raster {
public:
    // width e height em pontos da tela; detail: pixels por ponto.
    void begin(double width, double height, double detail);
    // Cores 0xAARRGGBB. Polígono qualquer, também o que se cruza (os dois lóbulos ficam cheios).
    void polygon(const QPointF* points, std::size_t count, std::uint32_t colour);
    void polygon(const std::vector<QPointF>& points, std::uint32_t colour) { polygon(points.data(), points.size(), colour); }
    // square: a linha avança meia largura em cada ponta. dash: traços de 4 larguras com vãos de 2.
    void line(QPointF a, QPointF b, double width, std::uint32_t colour, bool square = false);
    void polyline(const QPointF* points, std::size_t count, double width, std::uint32_t colour, bool dash = false);
    bool empty() const { return shapes_.empty(); }
    std::size_t shapes() const { return shapes_.size(); }
    // ARGB de 32 bits com o alfa já multiplicado, linha por linha.
    const std::vector<std::uint32_t>& finish();
    int width() const { return width_; }
    int height() const { return height_; }
    double detail() const { return detail_; }

private:
    struct Shape {
        std::uint32_t first = 0, count = 0, colour = 0;
        float top = 0, bottom = 0;
    };
    void add(const QPointF* points, std::size_t count, std::uint32_t colour);
    struct Band;
    void fill(const Shape& shape, Band& band);
    int width_ = 0, height_ = 0;
    double detail_ = 1;
    std::vector<float> x_, y_;
    std::vector<Shape> shapes_;
    std::vector<std::uint32_t> pixels_;
};
}
