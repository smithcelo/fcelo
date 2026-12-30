#pragma once
#include "core/model/Ids.h"

#include <optional>
#include <string>
#include <vector>

namespace viga::model {

enum class LoadType { PointForce, PointMoment, Distributed };

// Direção de forças e cargas distribuídas. Y (vertical), X e Depth (o Y da tela)
// são globais; Local é perpendicular à barra; ProjectedY é vertical por metro de
// projeção horizontal.
enum class LoadDirection { Y, X, Local, ProjectedY, Depth };

// Eixo de um momento aplicado. Front: no plano da frente, anti-horário positivo
// (o momento do desenho 2D). X e Z: em torno dos eixos da tela, regra da mão direita.
enum class MomentAxis { Front, X, Z };

// Natureza da carga, para as combinações (NBR 8681 e NBR 6118). O vento tem um
// caso por sentido: dois sentidos nunca atuam juntos. Nos galpões, o mesmo sentido volta
// com a outra pressão interna (os quatro últimos).
enum class Action { Permanent, Live, WindXPlus, WindXMinus, WindYPlus, WindYMinus, WindXPlus2, WindXMinus2, WindYPlus2, WindYMinus2 };
inline constexpr int kActions = 10;
inline constexpr bool isWind(Action a) { return a >= Action::WindXPlus; }
inline constexpr bool secondWind(Action a) { return a >= Action::WindXPlus2; }
// 0 a 3: +X, −X, +Y, −Y.
inline constexpr int windDirection(Action a) { return (static_cast<int>(a) - static_cast<int>(Action::WindXPlus)) % 4; }

// Quem criou a carga: o vento e as paredes calculados pelo programa podem ser
// refeitos sem tocar nas cargas desenhadas pelo usuário. WindBalance: nos nós das terças, o contrário
// do pico de sucção, que não passa para os pórticos; não aparece no desenho.
enum class LoadOrigin { User, Wall, Wind, WindBalance };
inline constexpr bool madeByWind(LoadOrigin o) { return o == LoadOrigin::Wind || o == LoadOrigin::WindBalance; }

// Trecho sobre um elemento: distâncias (m) desde o nó inicial. Carga pontual: a == b.
struct Segment {
    ElementId element = 0;
    double a = 0, b = 0;
    bool operator==(const Segment&) const = default;
};

// A parede que deu origem à carga, para a lista de materiais. Nome vazio: não informada (projetos
// anteriores à versão 0.40).
struct WallInfo {
    std::string name;     // tipo da alvenaria, com a espessura e o revestimento
    double height = 0;    // m
    double openings = 0;  // fração de portas e janelas
    bool operator==(const WallInfo&) const = default;
};

// Sinais: positivo no sentido do eixo escolhido; momento positivo anti-horário.
// Unidades: N, N·m, N/m.
struct Load {
    int id = 0;
    LoadType type = LoadType::PointForce;
    double value = 0;                // intensidade no início, se distribuída
    NodeId node = 0;                 // carga pontual aplicada em um nó
    std::vector<Segment> segments;   // caso contrário, um trecho por elemento
    LoadDirection direction = LoadDirection::Y;
    std::optional<double> valueEnd;  // intensidade no fim; vazio: uniforme
    double offset = 0;               // excentricidade da força (m), para +y local
    MomentAxis axis = MomentAxis::Front;  // só para momentos
    Action action = Action::Permanent;
    LoadOrigin origin = LoadOrigin::User;
    WallInfo wall;                   // só com origin == Wall
    double endValue() const { return valueEnd.value_or(value); }
    // Só existe no cálculo 3D.
    bool outOfPlane() const { return direction == LoadDirection::Depth || axis != MomentAxis::Front; }
    bool operator==(const Load&) const = default;
};
}
