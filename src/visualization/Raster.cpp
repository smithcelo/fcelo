#include "visualization/Raster.h"

#include "visualization/Parallel.h"

#include <algorithm>
#include <cmath>

namespace viga::view {

void Raster::begin(double width, double height, double detail) {
    width_ = std::max(0, static_cast<int>(std::ceil(width * detail))), height_ = std::max(0, static_cast<int>(std::ceil(height * detail)));
    detail_ = detail;
    x_.clear(), y_.clear(), shapes_.clear();
}

void Raster::add(const QPointF* points, std::size_t count, std::uint32_t colour) {
    if (count < 3 || !(colour >> 24)) return;
    double left = 1e30, right = -1e30, top = 1e30, bottom = -1e30;
    for (std::size_t i = 0; i < count; ++i) {
        const double x = points[i].x() * detail_, y = points[i].y() * detail_;
        if (!std::isfinite(x) || !std::isfinite(y)) return;
        left = std::min(left, x), right = std::max(right, x), top = std::min(top, y), bottom = std::max(bottom, y);
    }
    if (right <= 0 || bottom <= 0 || left >= width_ || top >= height_) return;
    const Shape shape{static_cast<std::uint32_t>(x_.size()), static_cast<std::uint32_t>(count), colour, static_cast<float>(top), static_cast<float>(bottom)};
    // Muito além da tela, a precisão de 32 bits não basta: corta longe.
    const double far = 4.0 * (width_ + height_) + 1000;
    for (std::size_t i = 0; i < count; ++i)
        x_.push_back(static_cast<float>(std::clamp(points[i].x() * detail_, -far, far))), y_.push_back(static_cast<float>(std::clamp(points[i].y() * detail_, -far, far)));
    shapes_.push_back(shape);
}

void Raster::polygon(const QPointF* points, std::size_t count, std::uint32_t colour) { add(points, count, colour); }

void Raster::line(QPointF a, QPointF b, double width, std::uint32_t colour, bool square) {
    const QPointF d = b - a;
    const double length = std::hypot(d.x(), d.y());
    if (!(length >= 1e-9) || !std::isfinite(length)) return;
    const QPointF u = d / length * (width / 2), side(-u.y(), u.x());
    if (square) a -= u, b += u;
    const QPointF corners[] = {a + side, b + side, b - side, a - side};
    add(corners, 4, colour);
}

void Raster::polyline(const QPointF* points, std::size_t count, double width, std::uint32_t colour, bool dash) {
    if (count < 2) return;
    // Pontos quase alinhados saem: 0,2 ponto da tela não se vê.
    thread_local std::vector<QPointF> kept;
    kept.assign(1, points[0]);
    std::size_t from = 0;
    for (std::size_t to = from + 2; to < count; ++to) {
        const QPointF a = points[from], d = points[to] - a;
        const double length = std::hypot(d.x(), d.y());
        bool straight = true;
        for (std::size_t i = from + 1; i < to && straight; ++i) {
            const QPointF r = points[i] - a;
            const double along = length > 1e-9 ? (r.x() * d.x() + r.y() * d.y()) / length : 0;
            const double off = length > 1e-9 ? std::abs(r.x() * d.y() - r.y() * d.x()) / length : std::hypot(r.x(), r.y());
            straight = off < 0.2 && along > -0.2 && along < length + 0.2;
        }
        if (!straight) from = to - 1, kept.push_back(points[from]);
    }
    kept.push_back(points[count - 1]);
    if (!dash) {
        for (std::size_t i = 1; i < kept.size(); ++i) line(kept[i - 1], kept[i], width, colour);
        return;
    }
    const double on = 4 * width, off = 2 * width;
    double phase = 0;  // já percorrido dentro do traço ou do vão
    bool drawing = true;
    for (std::size_t i = 1; i < kept.size(); ++i) {
        const QPointF a = kept[i - 1], d = kept[i] - a;
        const double length = std::hypot(d.x(), d.y());
        if (!(length >= 1e-9) || !std::isfinite(length)) continue;
        double at = 0;
        while (at < length) {
            const double end = std::min(length, at + (drawing ? on : off) - phase);
            if (drawing) line(a + d * (at / length), a + d * (end / length), width, colour);
            phase += end - at, at = end;
            if (phase >= (drawing ? on : off) - 1e-9) phase = 0, drawing = !drawing;
        }
    }
}

// Cobertura exata de cada pixel: cada aresta soma, nas linhas que cruza, a área que fica à direita dela;
// depois, cada linha acumula da esquerda para a direita.
struct Raster::Band {
    int from = 0, to = 0;
    std::vector<float> cover;     // uma linha de width_ + 2 para cada linha da faixa
    std::vector<int> low, high;   // pixels tocados em cada uma
};

void Raster::fill(const Shape& shape, Band& band) {
    const int first = std::max(band.from, static_cast<int>(std::floor(shape.top))), last = std::min(band.to, static_cast<int>(std::ceil(shape.bottom)));
    if (first >= last) return;
    const float* x = x_.data() + shape.first;
    const float* y = y_.data() + shape.first;
    const std::uint32_t n = shape.count;
    const float wide = static_cast<float>(width_) - 0.001f, begin = static_cast<float>(first), end = static_cast<float>(last);
    const auto stride = static_cast<std::size_t>(width_) + 2;
    for (std::uint32_t i = 0; i < n; ++i) {
        const std::uint32_t j = i + 1 == n ? 0 : i + 1;
        float x0 = x[i], y0 = y[i], x1 = x[j], y1 = y[j];
        if (y0 == y1) continue;
        float sign = 1;
        if (y0 > y1) std::swap(x0, x1), std::swap(y0, y1), sign = -1;
        if (y1 <= begin || y0 >= end) continue;
        const float slope = (x1 - x0) / (y1 - y0), top = std::max(y0, begin), bottom = std::min(y1, end);
        float ya = top, a = x0 + (ya - y0) * slope;
        for (int row = static_cast<int>(ya); row < last && ya < bottom; ++row) {
            const float yb = std::min(static_cast<float>(row + 1), bottom), b = x0 + (yb - y0) * slope, dy = (yb - ya) * sign;
            float l = std::min(a, b), r = std::max(a, b);
            ya = yb, a = b;
            const auto k = static_cast<std::size_t>(row - band.from);
            // À direita da tela a aresta não aparece, mas a forma vai até a borda.
            if (r > wide) band.high[k] = width_;
            if (l >= wide) continue;
            float* const line = band.cover.data() + k * stride;
            const float whole = r - l;
            if (l < 0) {
                // O pedaço à esquerda da tela conta inteiro no primeiro pixel.
                line[0] += dy * (whole > 0 ? (std::min(r, 0.0f) - l) / whole : 1);
                band.low[k] = 0, band.high[k] = std::max(band.high[k], 0);
                if (r <= 0) continue;
                l = 0;
            }
            r = std::min(r, wide);
            const int il = static_cast<int>(l), ir = static_cast<int>(r);
            band.low[k] = std::min(band.low[k], il), band.high[k] = std::max(band.high[k], ir);
            if (il == ir) {
                const float right = (l + r) / 2 - static_cast<float>(il), part = whole > 0 ? dy * (r - l) / whole : dy;
                line[il] += part * (1 - right), line[il + 1] += part * right;
            } else {
                // Cruza vários pixels: a parte de cada um é proporcional ao trecho dela nele.
                const float per = dy / whole;
                for (int q = il; q <= ir; ++q) {
                    const float s = std::max(l, static_cast<float>(q)), t = std::min(r, static_cast<float>(q + 1));
                    const float part = per * (t - s), right = (s + t) / 2 - static_cast<float>(q);
                    line[q] += part * (1 - right), line[q + 1] += part * right;
                }
            }
        }
    }
    const std::uint32_t alpha = shape.colour >> 24;
    const float strength = static_cast<float>(alpha);
    // Dois canais por vez, com o alfa já multiplicado.
    const std::uint32_t rb = shape.colour & 0x00ff00ffu, ag = 0x00ff0000u | ((shape.colour >> 8) & 0xffu);
    for (int row = first; row < last; ++row) {
        const auto k = static_cast<std::size_t>(row - band.from);
        const int low = band.low[k], high = std::min(band.high[k] + 1, width_);
        if (band.high[k] < 0) continue;
        band.low[k] = width_, band.high[k] = -1;
        float* const line = band.cover.data() + k * stride;
        std::uint32_t* const out = pixels_.data() + static_cast<std::size_t>(row) * static_cast<std::size_t>(width_);
        float sum = 0;
        for (int q = low; q <= high; ++q) {
            sum += line[q], line[q] = 0;
            if (q == width_) break;
            const auto a = static_cast<std::uint32_t>(std::min(1.0f, std::abs(sum)) * strength + 0.5f);
            if (!a) continue;
            const std::uint32_t under = out[q], keep = 255 - a;
            const auto over = [](std::uint32_t v) { return ((v + ((v >> 8) & 0x00ff00ffu) + 0x00800080u) >> 8) & 0x00ff00ffu; };  // ÷ 255
            out[q] = over(rb * a + (under & 0x00ff00ffu) * keep) | (over(ag * a + ((under >> 8) & 0x00ff00ffu) * keep) << 8);
        }
    }
}

const std::vector<std::uint32_t>& Raster::finish() {
    pixels_.resize(static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_));
    inBands(height_, [this](int from, int to) {
        const auto w = static_cast<std::size_t>(width_), rows = static_cast<std::size_t>(to - from);
        std::fill_n(pixels_.begin() + static_cast<std::ptrdiff_t>(static_cast<std::size_t>(from) * w), rows * w, 0u);
        Band band{from, to, std::vector<float>(rows * (w + 2), 0.0f), std::vector<int>(rows, width_), std::vector<int>(rows, -1)};
        for (const auto& shape : shapes_)
            if (shape.bottom > static_cast<float>(from) && shape.top < static_cast<float>(to)) fill(shape, band);
    });
    return pixels_;
}
}
