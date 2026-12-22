#pragma once
#include <map>
#include <optional>
#include <set>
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

// Valores sempre em SI; "unit" é só a unidade escolhida para exibição.
struct Material {
    int id = 0;
    std::string name;
    double e = 0;  // Pa
    std::string unit = "GPa";
    bool operator==(const Material&) const = default;
};

struct Section {
    int id = 0;
    std::string name;
    double area = 0;     // m²
    double inertia = 0;  // m⁴
    std::string areaUnit = "cm2", inertiaUnit = "cm4";
    // Seção paramétrica: A e I são calculados das medidas (em metros).
    std::string shape = "custom";
    std::vector<double> dimensions = {};
    std::string dimensionUnit = "mm";
    bool operator==(const Section&) const = default;
};

struct Element {
    ElementId id = 0;
    NodeId start = 0, end = 0;  // start sempre à esquerda de end
    ElementType type = ElementType::BeamEulerBernoulli;
    int material = 0, section = 0;  // 0 = não definido
    bool operator==(const Element&) const = default;
};

// Restrições independentes no nó. Os tipos da interface são combinações delas.
struct Support {
    bool ux = false, uy = false, rz = false;
    bool operator==(const Support&) const = default;
};
inline constexpr Support kRoller{false, true, false}, kPinned{true, true, false}, kFixed{true, true, true},
    kGuided{false, true, true};

enum class LoadType { PointForce, PointMoment, Distributed };

// Trecho sobre um elemento: distâncias (m) desde o nó inicial. Carga pontual: a == b.
struct Segment {
    ElementId element = 0;
    double a = 0, b = 0;
    bool operator==(const Segment&) const = default;
};

// Sinais: força e taxa positivas para cima (+Y); momento positivo anti-horário.
// Unidades: N, N·m, N/m.
struct Load {
    int id = 0;
    LoadType type = LoadType::PointForce;
    double value = 0;
    NodeId node = 0;                 // carga pontual aplicada em um nó
    std::vector<Segment> segments;   // caso contrário, um trecho por elemento
    bool operator==(const Load&) const = default;
};

// Cada operação é atômica: se for recusada, devolve o motivo e nada muda.
class StructuralModel {
public:
    const std::map<NodeId, Node>& nodes() const { return nodes_; }
    const std::map<ElementId, Element>& elements() const { return elements_; }
    bool operator==(const StructuralModel&) const = default;

    const std::map<int, Material>& materials() const { return materials_; }
    const std::map<int, Section>& sections() const { return sections_; }
    // id 0 cria um item novo; outro id altera o existente.
    std::optional<std::string> putMaterial(Material material, int* created = nullptr);
    std::optional<std::string> putSection(Section section, int* created = nullptr);
    // Recusa excluir o que está em uso.
    std::optional<std::string> removeMaterial(int id);
    std::optional<std::string> removeSection(int id);
    int materialUse(int id) const;
    int sectionUse(int id) const;
    // Altera só a propriedade informada.
    std::optional<std::string> assign(const std::vector<ElementId>& elements,
                                      std::optional<int> material, std::optional<int> section);
    void addExampleLibrary();
    // Carga direta usada ao abrir arquivos.
    bool insertMaterial(const Material& m);
    bool insertSection(const Section& s);

    // Sobre um elemento, só insere se splitElement for verdadeiro.
    std::optional<std::string> addNode(double x, bool splitElement, NodeId* created = nullptr);
    std::optional<std::string> addElement(NodeId a, NodeId b, ElementId* created = nullptr);
    std::optional<std::string> moveNode(NodeId id, double x);
    // Exclui os itens pedidos e tudo que depende deles.
    void remove(const std::vector<NodeId>& nodes, const std::vector<ElementId>& elements,
                const std::vector<int>& loads = {});

    const std::map<NodeId, Support>& supports() const { return supports_; }
    const std::set<NodeId>& hinges() const { return hinges_; }
    const std::map<int, Load>& loads() const { return loads_; }
    // Support vazio remove o apoio.
    std::optional<std::string> setSupport(NodeId node, Support support);
    std::optional<std::string> setHinge(NodeId node, bool hinge);
    // Cargas em coordenadas globais. x2 só vale para a distribuída.
    std::optional<std::string> addLoad(LoadType type, double x1, double x2, double value, int* created = nullptr);
    std::optional<std::string> moveLoad(int id, double x1, double x2);
    std::optional<std::string> setLoadValue(int id, double value);
    std::pair<double, double> loadSpan(int id) const;  // posição global atual
    bool loadInside(int id) const;                     // cabe nos elementos
    // Situações que impedem a análise, criadas por edições de geometria.
    std::vector<std::string> diagnose() const;

    std::optional<ElementId> elementContaining(double x) const;  // estritamente no interior
    std::vector<ElementId> elementsOf(NodeId node) const;
    double length(ElementId id) const;

    // Carga direta usada ao abrir arquivos; valide com validate().
    bool insertNode(const Node& node);
    bool insertElement(const Element& element);
    bool insertSupport(NodeId node, const Support& support);
    bool insertHinge(NodeId node);
    bool insertLoad(const Load& load);
    std::vector<std::string> validate() const;

private:
    void orient();
    bool momentAt(NodeId node) const;
    std::optional<std::string> place(Load& load, double x1, double x2) const;
    void splitLoads(ElementId left, ElementId right, NodeId node, double at);

    std::map<NodeId, Node> nodes_;
    std::map<ElementId, Element> elements_;
    std::map<int, Material> materials_;
    std::map<int, Section> sections_;
    std::map<NodeId, Support> supports_;
    std::set<NodeId> hinges_;
    std::map<int, Load> loads_;
};
}
