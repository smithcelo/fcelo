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

    // Enquadra um retângulo do plano; uma viga horizontal cai no caso acima.
    // No plano sobra uma margem fixa em pixels, para cargas, reações e diagramas.
    void fit(double minX, double maxX, double minY, double maxY) {
        fit(minX, maxX);
        const double height = maxY - minY;
        if (height <= 0) {
            center_.setY(minY);
            return;
        }
        const double mx = std::min(110.0, viewport_.width() * 0.2);
        // Em cima sobra mais, para o título do diagrama.
        const double above = std::min(110.0, viewport_.height() * 0.28);
        const double below = std::min(130.0, viewport_.height() * 0.32);
        const double wide = (viewport_.width() - 2 * mx) / std::max(maxX - minX, 1.0);
        const double tall = (viewport_.height() - above - below) / height;
        scale_ = std::clamp(std::min(wide, tall), kMinScale, kMaxScale);
        center_.setY((minY + maxY) / 2 + (above - below) / 2 / scale_);
    }

private:
    QSizeF viewport_{800, 600};
    QPointF center_{5, 0};
    double scale_ = 60;
};
}
