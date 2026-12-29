#pragma once
// Uso interno do cálculo: barras, malha e montagem do sistema.
#include "core/model/StructuralModel.h"
#include "core/results/Results.h"
#include "core/solver/Spatial.h"

#include <Eigen/Sparse>
#include <Eigen/SparseCholesky>

#include <array>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace viga::solver::detail {

// Cargas no interior de uma barra, já nos eixos locais; a e b desde o início.
struct ElementLoads {
    struct Force { double a, t, n; };                  // axial e transversal
    struct Couple { double a, m; };                    // anti-horário
    struct Spread { double a, b, pa, pb, qa, qb; };    // linear de a até b
    std::vector<Force> forces;
    std::vector<Couple> moments;
    std::vector<Spread> spread;
};

struct NodeLoad { double x = 0, y = 0, m = 0; };

// Elemento do modelo.
struct Member {
    model::ElementId id = 0;
    model::NodeId start = 0, end = 0;
    double length = 0, c = 1, s = 0, ea = 0, ei = 0;
    double strain = 0;                  // alongamento livre, de temperatura e retração
    ElementLoads loads;
    std::array<unsigned, 2> release{};  // bits kRelease*, já com as rótulas de nó
    std::array<double, 2> spring{};     // rigidez à rotação; 0 = rígida
    std::array<double, 2> rigid{};      // trechos rígidos, no começo e no fim (m)
    std::array<double, 2> jump{};       // quanto o eixo se afasta do nó em cada ponta, em X (m)
};
// Trecho rígido: tantas vezes a rigidez da barra. Mais que isto só piora o sistema.
inline constexpr double kRigid = 1000;

// Trecho de cálculo: um elemento inteiro ou parte dele.
struct Bar {
    model::ElementId element = 0;
    double s0 = 0, s1 = 0;          // posição no elemento
    std::array<int, 2> node{};      // nós da malha
    std::array<int, 6> own{-1, -1, -1, -1, -1, -1};  // grau próprio (ligação liberada ou mola)
    double length = 0, c = 1, s = 0;  // geometria, com a imperfeição se houver
    double ea = 0, ei = 0, strain = 0;
    std::array<double, 2> jump{};   // desvio do eixo em cada ponta, em X
    ElementLoads loads;             // posições a partir de s0
};

struct Spring { int a = 0, b = 0; double k = 0; };
// Um termo da rigidez de um radier ou sapata corrida, entre graus de nós e do chão.
struct Coupling { int a = 0, b = 0; double k = 0; };

struct Mesh {
    std::vector<model::Point> points;      // os primeiros são os nós do modelo
    std::vector<model::NodeId> nodes;      // nós do modelo ligados a barras
    std::map<model::NodeId, int> index;    // nó do modelo -> nó da malha
    std::vector<Bar> bars;                 // na ordem das barras e de s
    std::vector<Spring> springs;
    std::vector<bool> fixed;               // por grau de liberdade
    std::map<int, int> ground;             // grau apoiado em mola -> grau do chão, fixo
    std::vector<Coupling> beds;
    int dofs = 0;
};

struct Term { int dof; double weight; };
using Rows = std::array<std::vector<Term>, 6>;  // local = soma(peso * global)

using Vector6 = Eigen::Matrix<double, 6, 1>;
using Matrix6 = Eigen::Matrix<double, 6, 6>;
using Sparse = Eigen::SparseMatrix<double>;

std::string list(const std::vector<int>& ids, const char* prefix);
// Fração de EI de uma barra na não linearidade física aproximada.
double stiffnessFactor(const model::StructuralModel& m, model::ElementId id, bool physical);
std::vector<std::string> preconditions(const model::StructuralModel& m);
std::map<model::ElementId, Member> buildMembers(const model::StructuralModel& m, bool physical = false, bool rigid = false,
                                                 const Strain& strain = {});
std::map<model::NodeId, NodeLoad> nodeLoads(const model::StructuralModel& m);
double loadScale(const std::map<model::ElementId, Member>& members, const std::map<model::NodeId, NodeLoad>& nodal);
std::vector<model::ElementId> ordered(const model::StructuralModel& m);
std::set<model::NodeId> horizontalAnchors(const model::StructuralModel& m,
                                          const std::map<model::ElementId, Member>& members,
                                          const std::map<model::NodeId, NodeLoad>& nodal, double total);
// Nomes das barras ou nós que podem se mover sem deformar; vazio se não há mecanismo.
std::string mechanism(const model::StructuralModel& m, const std::map<model::ElementId, Member>& members,
                      const std::set<model::NodeId>& anchors);
// divisions 0: um trecho por elemento. Senão, cada elemento é dividido em partes
// iguais e também nos pontos de carga.
Mesh buildMesh(const model::StructuralModel& m, const std::map<model::ElementId, Member>& members,
               const std::set<model::NodeId>& anchors, int divisions, const Beds& beds = {});
void applyGeometry(Mesh& mesh);  // recalcula comprimento e direção a partir dos pontos

Rows rows(const Bar& bar);
Matrix6 stiffness(double ea, double ei, double length);
Matrix6 geometric(double axial, double length);  // N de tração positivo
Vector6 equivalent(const Bar& bar);  // das cargas e do alongamento livre
Vector6 localDisplacement(const Rows& rows, const Eigen::VectorXd& d);

// Rigidez de uma fundação elástica nos graus que os apoios travam. dofs: por nó dela, o grau vertical e
// os giros em torno de X e do Y interno (−1 = livre ou fora da malha). ground recebe um grau fixo novo
// por grau travado, a partir de next.
void couple(const foundations::Bed& bed, const std::vector<int>& dofs, int& next, const std::function<void(int dof, int floor)>& hold,
            std::vector<Coupling>& out);
Sparse assembleStiffness(const Mesh& mesh, const std::vector<double>* axial);
Sparse assembleGeometric(const Mesh& mesh, const std::vector<double>& axial);
Eigen::VectorXd assembleLoads(const Mesh& mesh, const std::map<model::NodeId, NodeLoad>& nodal);
// Graus que entram no sistema. Devolve false se há carga onde nada a recebe.
bool freeDofs(const Mesh& mesh, const Sparse& k, const Eigen::VectorXd& f, double total, std::vector<int>& free);

struct Solution {
    std::optional<Eigen::VectorXd> d;  // vazio: sistema singular ou mal condicionado
    bool positive = true;              // falso: a rigidez não é positiva definida
};
// A rigidez fatorada: serve a quantos carregamentos forem precisos, também de
// várias tarefas ao mesmo tempo.
class Factor {
public:
    Factor(const Sparse& k, std::vector<int> free);
    Solution solve(const Eigen::VectorXd& f) const;

private:
    std::vector<int> free_;
    Eigen::VectorXd scale_;
    Sparse reduced_;
    Eigen::SimplicialLDLT<Sparse> ldlt_;
    bool factored_ = false, positive_ = false;
};
Solution solveSystem(const Sparse& k, const Eigen::VectorXd& f, const std::vector<int>& free);

// Deslocamentos, forças nas pontas e trechos dos diagramas.
struct BarState {
    Vector6 d;    // deslocamentos locais
    Vector6 end;  // k·d menos as cargas equivalentes
};
void recoverLinear(std::vector<Piece>& out, const Member& member, const model::StructuralModel& m,
                   const Bar& bar, const BarState& state);
// Polinômios ajustados para as análises de segunda ordem.
struct Fit {
    Piece piece;                   // posição já preenchida
    double u0 = 0, w0 = 0, th0 = 0, u1 = 0, w1 = 0, th1 = 0;  // nas pontas, eixos do elemento
    double n0 = 0, m0 = 0, m1 = 0;
    double p0 = 0, p1 = 0, q0 = 0, q1 = 0;  // cargas distribuídas do trecho
    double axialForDelta = 0;      // N que amplifica a flecha dentro do trecho (efeito P-δ)
    double alpha = 0;              // giro de corpo rígido do trecho (grandes deslocamentos)
    bool corotational = false;
};
Piece fitted(const Fit& fit);
Piece placed(const model::StructuralModel& m, const Member& member, const Bar& bar, bool first);
void spreadAt(const ElementLoads& loads, double length, double& p0, double& p1, double& q0, double& q1);

// Análise não linear geométrica.
struct NonlinearResult {
    Eigen::VectorXd d;          // deslocamentos totais
    Eigen::VectorXd internal;   // forças internas, para as reações
    std::vector<Piece> pieces;
    bool stable = true;
    std::string error;
};
NonlinearResult solveNonlinear(const model::StructuralModel& m, const std::map<model::ElementId, Member>& members,
                               const Mesh& mesh, const std::map<model::NodeId, NodeLoad>& nodal,
                               const std::vector<int>& free, int steps, double total);
}
