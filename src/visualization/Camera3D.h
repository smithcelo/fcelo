#pragma once
#include "core/model/StructuralModel.h"

#include <QPointF>
#include <QSizeF>
#include <algorithm>
#include <cmath>
#include <vector>

namespace viga::model {
// Soma e escala de pontos do espaço.
inline Point3 operator+(Point3 a, Point3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Point3 operator-(Point3 a, Point3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Point3 operator*(Point3 a, double k) { return {a.x * k, a.y * k, a.z * k}; }
}

namespace viga::view {
// Raio do olhar que passa por um ponto da tela.
struct Ray {
    model::Point3 origin, direction;  // direction unitário
};

inline double dot(model::Point3 a, model::Point3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline double norm(model::Point3 a) { return std::sqrt(dot(a, a)); }

enum class Preset { Isometric, Top, Front, Side };

// Projeção paralela (sem perspectiva) com giro em torno do eixo vertical Z.
class Camera3D {
public:
    Camera3D() { aim(); }
    static constexpr double kMinScale = 1e-4, kMaxScale = 1e5;  // pixels por metro
    static constexpr double kPi = 3.14159265358979323846;

    double scale() const { return scale_; }
    double azimuth() const { return azimuth_; }      // radianos
    double elevation() const { return elevation_; }  // radianos; 90° olha de cima
    model::Point3 target() const { return target_; }
    void setViewport(QSizeF size) { viewport_ = size; }

    model::Point3 forward() const { return forward_; }
    model::Point3 right() const { return right_; }
    model::Point3 up() const { return up_; }

    QPointF toScreen(model::Point3 p) const {
        const model::Point3 d = p - target_;
        return {viewport_.width() / 2 + dot(d, right_) * scale_, viewport_.height() / 2 - dot(d, up_) * scale_};
    }
    // Um deslocamento, sem a posição.
    QPointF toScreenWay(model::Point3 d) const { return {dot(d, right_) * scale_, -dot(d, up_) * scale_};
    }
    // Quanto maior, mais longe do observador.
    double depth(model::Point3 p) const { return dot(p - target_, forward_); }
    Ray ray(QPointF screen) const {
        const double x = (screen.x() - viewport_.width() / 2) / scale_;
        const double y = (viewport_.height() / 2 - screen.y()) / scale_;
        // A origem fica bem atrás da estrutura.
        return {target_ + right() * x + up() * y - forward() * 1e4, forward()};
    }

    void set(Preset preset) {
        azimuth_ = preset == Preset::Isometric ? kPi / 4 : preset == Preset::Side ? -kPi / 2 : 0;
        elevation_ = preset == Preset::Isometric ? std::atan(1 / std::sqrt(2.0))
                     : preset == Preset::Top     ? kPi / 2
                                                 : 0;
        aim();
    }
    // Arraste com o mouse, em pixels: o desenho acompanha a mão.
    void orbit(QPointF pixels) {
        azimuth_ = std::remainder(azimuth_ + pixels.x() * 0.008, 2 * kPi);
        elevation_ = std::clamp(elevation_ + pixels.y() * 0.008, -kPi / 2, kPi / 2);
        aim();
    }
    void pan(QPointF pixels) { target_ = target_ - right() * (pixels.x() / scale_) + up() * (pixels.y() / scale_); }
    // Mantém fixo o ponto sob o cursor.
    void zoomAt(QPointF screen, double factor) {
        const model::Point3 before = ray(screen).origin;
        scale_ = std::clamp(scale_ * factor, kMinScale, kMaxScale);
        target_ = target_ + (before - ray(screen).origin);
    }
    // Centraliza os pontos, com folga para rótulos e cargas.
    void fit(const std::vector<model::Point3>& points) {
        if (points.empty()) {
            target_ = {};
            scale_ = 60;
            return;
        }
        model::Point3 low = points.front(), high = points.front();
        for (const auto& p : points) {
            low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
            high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
        }
        target_ = (low + high) * 0.5;
        double left = 0, width = 0, bottom = 0, top = 0;
        for (const auto& p : points) {
            const double x = dot(p - target_, right()), y = dot(p - target_, up());
            left = std::min(left, x);
            width = std::max(width, x);
            bottom = std::min(bottom, y);
            top = std::max(top, y);
        }
        target_ = target_ + right() * ((left + width) / 2) + up() * ((bottom + top) / 2);
        const double wide = viewport_.width() * 0.78 / std::max(width - left, 1.0);
        const double tall = viewport_.height() * 0.72 / std::max(top - bottom, 1.0);
        scale_ = std::clamp(std::min(wide, tall), kMinScale, kMaxScale);
    }

private:
    // Os eixos da tela só mudam ao girar: guardados, porque cada ponto do desenho passa por eles.
    void aim() {
        const double ca = std::cos(azimuth_), sa = std::sin(azimuth_), ce = std::cos(elevation_), se = std::sin(elevation_);
        forward_ = {ce * sa, ce * ca, -se}, right_ = {ca, -sa, 0}, up_ = {se * sa, se * ca, ce};
    }
    model::Point3 forward_{}, right_{}, up_{};
    QSizeF viewport_{800, 600};
    model::Point3 target_{};
    double scale_ = 60;
    double azimuth_ = kPi / 4;
    double elevation_ = 0.6154797086703873;  // atan(1/√2): isométrica
};
}
