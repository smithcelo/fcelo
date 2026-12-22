#pragma once
#include <QPointF>
#include <QSizeF>
#include <algorithm>

namespace viga::view {
// Única conversão entre tela (pixels, y para baixo) e estrutura (metros, y para cima).
class Camera {
public:
    static constexpr double kMinScale = 1e-4, kMaxScale = 1e5;  // pixels por metro

    double scale() const { return scale_; }
    QPointF center() const { return center_; }
    void setViewport(QSizeF size) { viewport_ = size; }

    QPointF toScreen(QPointF world) const {
        return {viewport_.width() / 2 + (world.x() - center_.x()) * scale_,
                viewport_.height() / 2 - (world.y() - center_.y()) * scale_};
    }
    QPointF toWorld(QPointF screen) const {
        return {center_.x() + (screen.x() - viewport_.width() / 2) / scale_,
                center_.y() - (screen.y() - viewport_.height() / 2) / scale_};
    }
    // Mantém fixo o ponto da estrutura sob o cursor.
    void zoomAt(QPointF screen, double factor) {
        const QPointF before = toWorld(screen);
        scale_ = std::clamp(scale_ * factor, kMinScale, kMaxScale);
        center_ += before - toWorld(screen);
    }
    void pan(QPointF pixels) { center_ += QPointF(-pixels.x() / scale_, pixels.y() / scale_); }
    // Enquadra o trecho [minX, maxX] do eixo da viga com 10% de folga de cada lado.
    void fit(double minX, double maxX) {
        const double span = std::max(maxX - minX, 1.0);
        center_ = {(minX + maxX) / 2, 0};
        scale_ = std::clamp(viewport_.width() * 0.8 / span, kMinScale, kMaxScale);
    }

private:
    QSizeF viewport_{800, 600};
    QPointF center_{5, 0};
    double scale_ = 60;
};
}
