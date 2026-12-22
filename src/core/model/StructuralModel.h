#pragma once
#include <map>
#include <optional>
#include <string>
#include <vector>

// Geometria e conectividade. Não depende da interface gráfica.
namespace viga::model {

using NodeId = int;
using ElementId = int;

// Pontos mais próximos que isto são o mesmo ponto (metros).
inline constexpr double kCoincidence = 1e-6;
// Maior coordenada aceita, em valor absoluto (metros).
inline constexpr double kMaxCoordinate = 1e6;

struct Node {
    NodeId id = 0;
    double x = 0, y = 0, z = 0;  // nesta versão y = z = 0
    bool operator==(const Node&) const = default;
};

enum class ElementType { BeamEulerBernoulli };

struct Element {
    ElementId id = 0;
    NodeId start = 0, end = 0;  // start sempre à esquerda de end
    ElementType type = ElementType::BeamEulerBernoulli;
    bool operator==(const Element&) const = default;
};

// Cada operação é atômica: se for recusada, devolve o motivo e nada muda.
class StructuralModel {
public:
    const std::map<NodeId, Node>& nodes() const { return nodes_; }
    const std::map<ElementId, Element>& elements() const { return elements_; }
    bool operator==(const StructuralModel&) const = default;

    // Sobre um elemento, só insere se splitElement for verdadeiro.
    std::optional<std::string> addNode(double x, bool splitElement, NodeId* created = nullptr);
    std::optional<std::string> addElement(NodeId a, NodeId b, ElementId* created = nullptr);
    std::optional<std::string> moveNode(NodeId id, double x);
    // Exclui os itens pedidos e os elementos ligados aos nós excluídos.
    void remove(const std::vector<NodeId>& nodes, const std::vector<ElementId>& elements);

    std::optional<ElementId> elementContaining(double x) const;  // estritamente no interior
    std::vector<ElementId> elementsOf(NodeId node) const;
    double length(ElementId id) const;

    // Carga direta usada ao abrir arquivos; valide com validate().
    bool insertNode(const Node& node);
    bool insertElement(const Element& element);
    std::vector<std::string> validate() const;

private:
    void orient();

    std::map<NodeId, Node> nodes_;
    std::map<ElementId, Element> elements_;
};
}
