#pragma once
#include "core/model/Ids.h"

#include <string>

// Ligações de barras de aço. Unidades SI.
namespace viga::model {

enum class JointKind { Cleats, Tab, EndPlate, Base, Splice, Gusset, Purlin, Truss, Seat, Girt, Portal, Cap, Fin };
inline constexpr int kJointKinds = 13;
// As que valem para o nó inteiro, sem uma barra que as identifique.
inline constexpr bool wholeNode(JointKind k) { return k == JointKind::Truss || k == JointKind::Seat || k == JointKind::Cap; }
// Com barra ou sem: o gusset de um plano só, e a tesoura de um dos lados do pilar de aço.
inline constexpr bool maybeBar(JointKind k) { return k == JointKind::Gusset || k == JointKind::Portal; }
// Embaixo da tesoura: fica no mesmo nó que a solda das barras dela.
inline constexpr bool underTruss(JointKind k) { return k == JointKind::Seat || k == JointKind::Cap; }

// Uma ligação num nó. bar: a barra que chega (a viga, o pilar na base, um dos lados da emenda); no nó de treliça, no apoio de tesoura e na tesoura presa ao pilar de aço, 0.
// Cada tipo usa parte dos campos (core/joints/Fields).
struct Joint {
    int id = 0;
    JointKind kind = JointKind::Tab;
    NodeId node = 0;
    ElementId bar = 0;

    // Parafusos.
    int grade = 0;                 // joints::boltGrades()
    int size = 2;                  // joints::boltSizes()
    int rows = 3, columns = 1;     // fileiras na altura e colunas; na emenda, fileiras na mesa de cada lado
    double pitch = 0.070, edge = 0.035;  // entre parafusos; à borda
    double gauge = 0.100;          // entre as duas colunas, através da alma
    // Chapas.
    int steel = 0;                 // joints::plateSteels()
    double plate = 0.0095;         // cantoneira, chapa, chapa de topo, placa de base, chapa da mesa, gusset
    double leg = 0.0762;           // aba da cantoneira
    double width = 0, height = 0;  // chapa de topo (largura) e placa de base (na largura e na altura do perfil); 0 = automática
    double offset = 0.040;         // chapa de topo: da face da mesa ao parafuso
    bool extended = true;          // chapa de topo que passa das mesas, com parafusos dos dois lados delas
    int middle = 0;                // chapa de topo: fileiras no meio da alma
    double stiffener = 0;          // enrijecedor do pilar na altura das mesas; 0 = sem
    double doubler = 0;            // reforço na alma do pilar
    // Solda de filete.
    int electrode = 1;             // 0 = E60, 1 = E70
    double weld = 0.006;           // perna; na chapa de topo, a da mesa
    double webWeld = 0.005;        // perna na alma
    bool groove = false;           // mesas com penetração total
    bool minimum = true;           // força de cálculo de pelo menos 45 kN
    // Emenda: chapas da alma.
    double webPlate = 0.0063;
    int webRows = 3;
    // Base.
    int anchors = 4;               // chumbadores; metade de cada lado
    int anchorSteel = 0;           // joints::anchorSteels()
    int anchorSize = 4;            // joints::anchorSizes()
    bool outside = true;           // fora das mesas (base engastada); dentro delas (base rotulada)
    double embedment = 0.40;       // comprimento embutido
    double fck = 25e6;
    double blockX = 0.60, blockY = 0.60;  // topo do bloco ou pedestal, na largura e na altura do perfil
    bool blockSteel = false;       // a armadura do bloco leva o arrancamento do cone
    double lug = 0;                // barra de cisalhamento: altura abaixo da placa; 0 = sem
    bool anchorShear = false;      // chumbadores também levam o cortante (arruelas soldadas)
    // Suporte de terça: a terça apoiada direto na mesa da viga; se não, fica suspensa nos parafusos, com a folga offset.
    bool seat = false;
    bool operator==(const Joint&) const = default;
};
std::string jointName(const Joint& j);  // "LG1"
// Medidas e valores fora do que o programa cobre; vazio se estiver tudo certo.
std::string jointError(const Joint& j);
}
