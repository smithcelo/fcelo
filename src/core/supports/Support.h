#pragma once

namespace viga::model {

// Restrições independentes no nó. Os tipos da interface são combinações delas.
// Nomes internos: x horizontal, y vertical (o Z da tela) e a profundidade (o Y
// da tela). Os três primeiros são os do pórtico plano.
struct Support {
    bool ux = false, uy = false, rz = false;  // rz: giro no plano da frente (em torno do Y da tela)
    bool ud = false;                          // deslocamento em profundidade (Y da tela)
    bool rx = false;                          // giro em torno de X
    bool rv = false;                          // giro em torno do eixo vertical (Z da tela)
    bool operator==(const Support&) const = default;
    Support inPlane() const { return {ux, uy, rz}; }
    bool outOfPlane() const { return ud || rx || rv; }
};
inline constexpr Support kRoller{false, true, false}, kPinned{true, true, false}, kFixed{true, true, true},
    kGuided{false, true, true};
// Em 3D: engaste trava tudo; articulação trava só os deslocamentos.
inline constexpr Support kFixed3d{true, true, true, true, true, true}, kPinned3d{true, true, false, true};

// Para onde o desenho do apoio aponta, do nó para a base. A ordem é o sentido
// horário na tela, em passos de 90°.
enum class Facing { Down, Left, Up, Right };
}
