#include "visualization/Coordinates.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace viga::view {
namespace {
using model::Point3;
constexpr double kTiny = 1e-9;
constexpr double kEdgeOn = 0.05;  // plano visto quase de perfil

double& axis(Point3& p, int i) { return i == 0 ? p.x : i == 1 ? p.y : p.z; }
double axis(const Point3& p, int i) { return i == 0 ? p.x : i == 1 ? p.y : p.z; }
std::array<std::optional<double>, 3> cartesian(const Locks& l) { return {l.x, l.y, l.z}; }

// Parâmetro do ponto da reta q + t·e (e unitário) mais próximo do raio.
std::optional<double> nearest(const Ray& ray, Point3 q, Point3 e) {
    const Point3 w = q - ray.origin;
    const double b = dot(e, ray.direction), denominator = 1 - b * b;
    if (denominator < 1e-6) return std::nullopt;  // reta apontada para o observador
    return (b * dot(ray.direction, w) - dot(e, w)) / denominator;
}

// Ponto do raio no plano que passa por p com normal n.
std::optional<Point3> onPlane(const Ray& ray, Point3 p, Point3 n) {
    const double denominator = dot(ray.direction, n);
    if (std::abs(denominator) < kEdgeOn) return std::nullopt;
    return ray.origin + ray.direction * (dot(p - ray.origin, n) / denominator);
}

Point3 facing(const Ray& ray, Point3 through) {
    return ray.origin + ray.direction * dot(through - ray.origin, ray.direction);
}

Point3 freePoint(const Ray& ray, const Locks& locks, Point3 through) {
    const auto lock = cartesian(locks);
    Point3 p;
    switch (locks.fixed()) {
    case 3: return {*lock[0], *lock[1], *lock[2]};
    case 2: {  // reta paralela ao eixo livre
        const int free = !lock[0] ? 0 : !lock[1] ? 1 : 2;
        Point3 q{lock[0].value_or(0), lock[1].value_or(0), lock[2].value_or(0)}, e;
        axis(e, free) = 1;
        axis(q, free) = nearest(ray, q, e).value_or(axis(through, free));
        return q;
    }
    case 1: {  // plano perpendicular ao eixo travado
        const int i = lock[0] ? 0 : lock[1] ? 1 : 2;
        Point3 n, base = through;
        axis(n, i) = 1;
        axis(base, i) = *lock[i];
        p = onPlane(ray, base, n).value_or(facing(ray, base));
        axis(p, i) = *lock[i];
        return p;
    }
    default: return onPlane(ray, through, {0, 0, 1}).value_or(facing(ray, through));
    }
}

double wrap(double angle) { return std::remainder(angle, 2 * Camera3D::kPi); }
}

bool satisfies(Point3 p, const Locks& locks, const std::optional<Point3>& reference) {
    const auto lock = cartesian(locks);
    for (int i = 0; i < 3; ++i)
        if (lock[i] && std::abs(axis(p, i) - *lock[i]) > model::kCoincidence) return false;
    if (!reference || !locks.polar()) return true;
    const Point3 v = p - *reference;
    const double horizontal = std::hypot(v.x, v.y);
    if (locks.length && std::abs(norm(v) - *locks.length) > model::kCoincidence) return false;
    if (locks.azimuth && horizontal > model::kCoincidence &&
        std::abs(wrap(std::atan2(v.y, v.x) - *locks.azimuth)) * horizontal > model::kCoincidence)
        return false;
    if (locks.inclination && norm(v) > model::kCoincidence &&
        std::abs(wrap(std::atan2(v.z, horizontal) - *locks.inclination)) * norm(v) > model::kCoincidence)
        return false;
    return true;
}

Placed place(const Ray& ray, const Locks& locks, const std::optional<Point3>& reference, Point3 through) {
    Placed out;
    out.point = freePoint(ray, locks, through);
    if (!reference || !locks.polar()) return out;

    const Point3 r = *reference;
    const Point3 v = out.point - r;
    const auto lock = cartesian(locks);
    const auto impossible = [&](const std::string& why) {
        out.ok = false;
        out.problem = why;
        return out;
    };
    // Distância ao longo de uma direção definida: por coordenada travada, por L ou pelo mouse.
    const auto along = [&](Point3 u) {
        for (int i = 2; i >= 0; --i)
            if (lock[i] && std::abs(axis(u, i)) > kTiny) return (*lock[i] - axis(r, i)) / axis(u, i);
        if (locks.length) return *locks.length;
        return std::max(0.0, nearest(ray, r, u).value_or(0.0));
    };
    const std::string conflict = "As travas se contradizem: destrave uma delas.";

    if (locks.inclination) {
        const double ci = std::cos(*locks.inclination), si = std::sin(*locks.inclination);
        double hx = 1, hy = 0;
        if (locks.azimuth) {
            hx = std::cos(*locks.azimuth), hy = std::sin(*locks.azimuth);
        } else if (const double h = std::hypot(v.x, v.y); h > kTiny) {
            hx = v.x / h, hy = v.y / h;
        }
        const Point3 u{ci * hx, ci * hy, si};
        const double t = along(u);
        if (t < -kTiny) return impossible(conflict);
        out.point = r + u * t;
    } else if (locks.azimuth) {
        const Point3 h{std::cos(*locks.azimuth), std::sin(*locks.azimuth), 0};
        std::optional<double> a, b;  // ao longo da direção e na vertical
        for (int i = 0; i < 2; ++i)
            if (lock[i] && std::abs(axis(h, i)) > kTiny) a = (*lock[i] - axis(r, i)) / axis(h, i);
        if (lock[2]) b = *lock[2] - r.z;
        double free_a = dot(v, h), free_b = v.z;
        if (const auto q = onPlane(ray, r, {-h.y, h.x, 0})) free_a = dot(*q - r, h), free_b = q->z - r.z;
        free_a = std::max(free_a, 0.0);
        if (locks.length) {
            const double L = *locks.length;
            if (a && !b) {
                if (std::abs(*a) > L + kTiny) return impossible(conflict);
                b = std::copysign(std::sqrt(std::max(0.0, L * L - *a * *a)), free_b);
            } else if (b && !a) {
                if (std::abs(*b) > L + kTiny) return impossible(conflict);
                a = std::sqrt(std::max(0.0, L * L - *b * *b));
            } else if (!a && !b) {
                const double n = std::hypot(free_a, free_b);
                a = n > kTiny ? free_a * L / n : L;
                b = n > kTiny ? free_b * L / n : 0;
            }
        }
        if (a && *a < -kTiny) return impossible(conflict);
        out.point = r + h * a.value_or(free_a) + Point3{0, 0, b.value_or(free_b)};
    } else {  // só o comprimento: gira ao redor da referência
        const double L = *locks.length;
        Point3 fixed, free = v;
        for (int i = 0; i < 3; ++i)
            if (lock[i]) axis(fixed, i) = *lock[i] - axis(r, i), axis(free, i) = 0;
        const double rest = L * L - dot(fixed, fixed);
        if (rest < -kTiny) return impossible("Com essas travas, o comprimento informado não alcança o ponto.");
        if (locks.fixed() < 3) {
            if (norm(free) <= kTiny) axis(free, !lock[0] ? 0 : !lock[1] ? 1 : 2) = 1;
            free = free * (std::sqrt(std::max(0.0, rest)) / norm(free));
        }
        out.point = r + fixed + free;
    }
    if (!satisfies(out.point, locks, reference)) return impossible(conflict);
    // Coordenadas travadas saem exatas, sem resto de arredondamento.
    for (int i = 0; i < 3; ++i)
        if (lock[i]) axis(out.point, i) = *lock[i];
    return out;
}
}
