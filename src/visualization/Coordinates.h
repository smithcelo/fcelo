#pragma once
#include "visualization/Camera3D.h"
#include "visualization/Snaps.h"

#include <optional>
#include <string>

// Entrada de coordenadas com travas: dado o olhar do mouse e o que o usuário
// travou, qual é o ponto. Não depende de janela nenhuma.
namespace viga::view {
struct Locks {
    std::optional<double> x, y, z;  // coordenadas absolutas (m)
    // Em relação ao ponto de referência (o início da barra em desenho).
    std::optional<double> length;       // m
    std::optional<double> azimuth;      // ângulo em planta a partir do eixo X (rad)
    std::optional<double> inclination;  // em relação à horizontal (rad)
    int fixed() const { return x.has_value() + y.has_value() + z.has_value(); }
    bool polar() const { return length || azimuth || inclination; }
};

struct Placed {
    model::Point3 point;
    bool ok = true;
    std::string problem;  // preenchido quando as travas se contradizem
    int node = 0, element = 0;  // objeto em que o ponto foi capturado
    int other = 0;               // a segunda barra, na interseção
    const char* plan = nullptr;  // ponto da planta de fundo: "ponta", "cruzamento" ou "centro"
    Snap snap = Snap::None;      // o que pegou o ponto
    std::array<std::optional<model::Point3>, 3> with{};  // alinhado: o nó que deu cada coordenada
    // Um ponto exato de alguma coisa, e não uma posição qualquer.
    bool exact() const { return snap != Snap::None && snap != Snap::Aligned && snap != Snap::OnBar; }
};

// through: ponto por onde passa o plano de trabalho quando nada o define.
Placed place(const Ray& ray, const Locks& locks, const std::optional<model::Point3>& reference,
             model::Point3 through);

bool satisfies(model::Point3 p, const Locks& locks, const std::optional<model::Point3>& reference);
}
