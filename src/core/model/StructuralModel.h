#pragma once
#include "core/slabs/Slab.h"
#include "core/stairs/Stair.h"
#include "core/joints/Joint.h"
#include "core/steel/Rules.h"
#include "core/works/Work.h"
#include "core/foundations/Footing.h"
#include "core/concrete/Params.h"
#include "core/loads/Load.h"
#include "core/materials/Material.h"
#include "core/model/Ids.h"
#include "core/model/Membership.h"
#include "core/sections/Section.h"
#include "core/supports/Support.h"
#include <array>
#include <atomic>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

// Geometria e conectividade. Não depende da interface gráfica.
namespace viga::model {

// Pontos mais próximos que isto são o mesmo ponto (metros).
inline constexpr double kCoincidence = 1e-6;
// Maior coordenada aceita, em valor absoluto (metros).
inline constexpr double kMaxCoordinate = 1e6;

struct Node {
    NodeId id = 0;
    // x e y (vertical) formam o plano das estruturas 2D; depth é a profundidade.
    // Na tela e nas vistas 3D: X = x, Y = depth, Z (vertical) = y.
    double x = 0, y = 0, depth = 0;
    bool operator==(const Node&) const = default;
};

enum class ElementType { BeamEulerBernoulli };

struct Point {
    double x = 0, y = 0;
};

// Ponto no espaço, nos eixos que o usuário vê: z é a cota.
struct Point3 {
    double x = 0, y = 0, z = 0;
    bool operator==(const Point3&) const = default;
};

// Ligações liberadas na extremidade de uma barra (soma de bits).
inline constexpr unsigned kReleaseAxial = 1, kReleaseShear = 2, kReleaseMoment = 4;

struct Element {
    ElementId id = 0;
    NodeId start = 0, end = 0;  // start à esquerda de end (ou abaixo, se vertical)
    ElementType type = ElementType::BeamEulerBernoulli;
    int material = 0, section = 0;  // 0 = não definido
    unsigned releaseStart = 0, releaseEnd = 0;
    // Ligação semirrígida: rigidez à rotação na ponta (N·m/rad); 0 = rígida.
    double springStart = 0, springEnd = 0;
    int group = 0;    // grupo de exibição; 0 = Padrão. Não entra no cálculo
    double roll = 0;  // giro da seção em torno da barra (rad), usado no cálculo 3D
    std::vector<int> moreGroups = {};  // os outros grupos da barra (Membership.h)
    // Pilar vinculado: a seção e o giro são os do trecho de baixo, até o usuário mudar este
    // (core/building/Columns.h). section e roll já trazem o valor herdado.
    bool follow = false;
    metal::Rules steel = {};  // só nas barras de aço (core/steel)
    bool operator==(const Element&) const = default;
};

// Pavimento-tipo: os pisos destas cotas têm as mesmas vigas, lajes e cargas
// (core/building/Floors.h).
struct FloorType {
    int id = 0;
    std::string name;
    std::vector<double> levels;  // cotas, de baixo para cima
    bool sameSteel = true;       // vigas iguais com a mesma armadura, a do pior piso
    bool operator==(const FloorType&) const = default;
};

class StructuralModel;
// Nome de cada barra e quem chega a cada nó, já prontos: sem isso, cada pergunta percorre o modelo inteiro. Montado na quarta pergunta
// depois de uma mudança, porque em quem está montando um modelo as mudanças vêm uma atrás da outra. Não faz parte da igualdade.
class ModelIndex {
public:
    struct Data {
        std::vector<std::pair<ElementId, std::string>> names;     // na ordem dos ids
        std::vector<std::pair<NodeId, ElementId>> meetings;       // na ordem dos nós e, em cada um, das barras
    };
    ModelIndex() = default;
    ModelIndex(const ModelIndex& other) : data_(other.data_.load()) {}
    ModelIndex(ModelIndex&& other) noexcept : data_(other.data_.load()) { other.drop(); }
    ModelIndex& operator=(const ModelIndex& other) { return data_.store(other.data_.load()), asked_ = 0, *this; }
    ModelIndex& operator=(ModelIndex&& other) noexcept {
        if (this != &other) data_.store(other.data_.load()), asked_ = 0, other.drop();
        return *this;
    }
    bool operator==(const ModelIndex&) const { return true; }
    void drop() { data_.store(nullptr), asked_ = 0; }
    std::shared_ptr<const Data> of(const StructuralModel& m) const;  // vazio: ainda não vale a pena

private:
    mutable std::atomic<std::shared_ptr<const Data>> data_{};
    mutable std::atomic<int> asked_{0};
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
    std::optional<std::string> addNode(double x, bool splitElement, NodeId* created = nullptr) {
        return addNodeAt(x, 0, splitElement, created);
    }
    std::optional<std::string> addNodeAt(double x, double y, bool splitElement, NodeId* created = nullptr);
    std::optional<std::string> addNode3d(Point3 at, bool splitElement, NodeId* created = nullptr);
    std::optional<std::string> addElement(NodeId a, NodeId b, ElementId* created = nullptr);
    std::optional<std::string> moveNode(NodeId id, double x) {
        return moveNodeTo(id, x, nodes_.count(id) ? nodes_.at(id).y : 0);
    }
    std::optional<std::string> moveNodeTo(NodeId id, double x, double y);  // mantém a profundidade
    std::optional<std::string> moveNode3d(NodeId id, Point3 to);
    std::optional<std::string> setReleases(ElementId id, unsigned start, unsigned end);
    // Uma ponta com mola deixa de ter o momento liberado; stiffness 0 volta a ser rígida.
    std::optional<std::string> setSpring(ElementId id, bool atStart, double stiffness);
    // Exclui os itens pedidos e tudo que depende deles.
    void remove(const std::vector<NodeId>& nodes, const std::vector<ElementId>& elements,
                const std::vector<int>& loads = {});

    const std::map<NodeId, Support>& supports() const { return supports_; }
    const std::set<NodeId>& hinges() const { return hinges_; }
    // Orientação escolhida pelo usuário; sem entrada, é a automática.
    const std::map<NodeId, Facing>& chosenFacings() const { return facings_; }
    Facing supportFacing(NodeId node) const;  // a escolhida ou a automática
    // Gira o apoio 90°. Se ele trava uma só translação, a direção travada
    // acompanha o desenho (X vira Y e vice-versa).
    std::optional<std::string> rotateSupport(NodeId node);
    const std::map<int, Load>& loads() const { return loads_; }

    // Vigas detalhadas. id 0 cria; um detalhamento substitui os que dividem barras com ele.
    const std::map<int, concrete::BeamDetail>& details() const { return details_; }
    std::optional<std::string> setDetail(concrete::BeamDetail detail, int* created = nullptr);
    void removeDetail(int id) { details_.erase(id); }
    int detailOf(ElementId element) const;  // 0 = sem detalhamento
    bool insertDetail(const concrete::BeamDetail& detail);  // ao abrir arquivos
    // Grupos, só para exibir e selecionar (id -> nome). Uma peça pode estar em vários. O grupo 0,
    // Padrão, é o de quem não está em nenhum e não está na lista.
    const std::map<int, std::string>& groups() const { return groups_; }
    std::string groupName(int id) const;
    // id 0 cria; outro id renomeia. Nomes não se repetem.
    std::optional<std::string> putGroup(int id, const std::string& name, int* created = nullptr);
    void removeGroup(int id);  // as barras continuam nos outros grupos delas
    // Deixa as barras só neste grupo (0: em nenhum).
    std::optional<std::string> setGroup(const std::vector<ElementId>& elements, int group);
    // Põe ou tira, sem mexer nos outros grupos.
    std::optional<std::string> joinGroup(const std::vector<ElementId>& elements, int group, bool in = true);
    bool insertGroup(int id, const std::string& name);  // ao abrir arquivos
    // Iguais em tudo que entra na análise: só grupos, sapatas e o que
    // não é usado por barras e lajes podem diferir.
    bool sameAnalysis(const StructuralModel& other) const;
    // Lajes (L1, L2...). id 0 cria; outro id altera. Sai junto com um nó de canto.
    const std::map<int, Slab>& slabs() const { return slabs_; }
    std::optional<std::string> putSlab(Slab slab, int* created = nullptr);
    void removeSlab(int id) { slabs_.erase(id); }
    bool insertSlab(const Slab& slab);  // ao abrir arquivos
    std::optional<std::string> setSlabGroup(int slab, int group);
    // Escadas (ESC1...) e poços de elevador (EL1...). id 0 cria; outro id altera. Saem junto
    // com o nó de referência ou um nó de canto.
    const std::map<int, Stair>& stairs() const { return stairs_; }
    std::optional<std::string> putStair(Stair stair, int* created = nullptr);
    void removeStair(int id) { stairs_.erase(id); }
    bool insertStair(const Stair& stair);  // ao abrir arquivos
    const std::map<int, Elevator>& elevators() const { return elevators_; }
    std::optional<std::string> putElevator(Elevator elevator, int* created = nullptr);
    void removeElevator(int id) { elevators_.erase(id); }
    bool insertElevator(const Elevator& elevator);  // ao abrir arquivos
    // Muros de arrimo, reservatórios e consolos.
    const std::map<int, Work>& works() const { return works_; }
    std::optional<std::string> putWork(Work work, int* created = nullptr);
    void removeWork(int id) { works_.erase(id); }
    bool insertWork(const Work& work);  // ao abrir arquivos
    Point3 workOrigin(const Work& work) const;  // o nó de referência e o afastamento
    // Ligações das barras de aço. Saem junto com o nó ou a barra.
    const std::map<int, Joint>& joints() const { return joints_; }
    std::optional<std::string> putJoint(Joint joint, int* created = nullptr);
    void removeJoint(int id) { joints_.erase(id); }
    bool insertJoint(const Joint& joint);  // ao abrir arquivos
    // Sapatas (S1, S2...), uma por nó de apoio. id 0 cria (ou substitui a do nó); outro
    // id altera. Sai junto com o apoio.
    const std::map<int, Footing>& footings() const { return footings_; }
    std::optional<std::string> putFooting(Footing footing, int* created = nullptr);
    void removeFooting(int id) { footings_.erase(id); }
    // Apoios elásticos das sapatas com coeficiente de reação informado.
    std::map<NodeId, SoilSpring> soilSprings() const;
    // Numa cópia de cálculo: tira o kv das sapatas isoladas, que passam a apoios indeslocáveis.
    void forgetSoil();
    bool insertFooting(const Footing& footing);  // ao abrir arquivos
    int footingAt(NodeId node) const;            // 0 = sem sapata
    int footingUnder(NodeId node) const;         // conta também os outros pilares de uma fundação comum
    // Support vazio remove o apoio.
    std::optional<std::string> setSupport(NodeId node, Support support);
    std::optional<std::string> setHinge(NodeId node, bool hinge);
    // spec traz tipo, valores, direção e excentricidade; a e b são a posição
    // (b só vale para a distribuída). As versões com x valem para o eixo y = 0.
    std::optional<std::string> addLoad(const Load& spec, Point a, Point b, int* created = nullptr);
    std::optional<std::string> addLoad(LoadType type, double x1, double x2, double value, int* created = nullptr) {
        return addLoad(Load{0, type, value}, {x1, 0}, {x2, 0}, created);
    }
    std::optional<std::string> moveLoad(int id, Point a, Point b);
    // Em 3D: a posição é um nó, um trecho de barra ou dois pontos do espaço.
    std::optional<std::string> addLoadOnNode(const Load& spec, NodeId node, int* created = nullptr);
    std::optional<std::string> addLoadOnElement(const Load& spec, ElementId element, double a, double b,
                                                int* created = nullptr);
    std::optional<std::string> addLoad3d(const Load& spec, Point3 a, Point3 b, int* created = nullptr);
    std::optional<std::string> moveLoad3d(int id, Point3 a, Point3 b);
    std::pair<Point3, Point3> loadEnds3d(int id) const;
    std::optional<std::string> moveLoad(int id, double x1, double x2) { return moveLoad(id, {x1, 0}, {x2, 0}); }
    // Altera valores, direção e excentricidade sem mudar a posição.
    std::optional<std::string> changeLoad(const Load& changed);
    std::optional<std::string> setLoadValue(int id, double value);
    // Multiplica cada carga pelo fator da sua ação (inclusive zero). Só para as
    // cópias usadas no cálculo das combinações.
    void scaleLoads(const std::array<double, kActions>& factors);
    std::pair<Point, Point> loadEnds(int id) const;    // posição global atual
    std::pair<double, double> loadSpan(int id) const {
        const auto [a, b] = loadEnds(id);
        return {a.x, b.x};
    }
    bool loadInside(int id) const;                     // cabe nos elementos
    // Situações que impedem a análise, criadas por edições de geometria.
    std::vector<std::string> diagnose() const;

    std::optional<ElementId> elementContaining(double x, double y = 0) const;  // estritamente no interior
    std::vector<ElementId> elementsOf(NodeId node) const;
    double length(ElementId id) const;
    Point direction(ElementId id) const;               // unitário, do início ao fim
    Point pointOn(ElementId id, double s) const;       // a uma distância s do início
    Point position(NodeId id) const { return {nodes_.at(id).x, nodes_.at(id).y}; }
    bool horizontal() const;                           // todos os nós na mesma altura

    // Geometria no espaço.
    Point3 point3d(NodeId id) const {
        const Node& n = nodes_.at(id);
        return {n.x, n.depth, n.y};
    }
    Point3 pointOn3d(ElementId id, double s) const;
    std::optional<NodeId> nodeAtPoint(Point3 at) const;
    std::optional<ElementId> element3d(Point3 at) const;  // estritamente no interior
    std::vector<ElementId> elementsAt(Point3 at) const;   // todas as que passam ali
    bool vertical(ElementId id) const;                    // pilar
    // Nome mostrado: pilares P1, P2...; vigas (barras horizontais) V1, V2...;
    // inclinadas E1, E2..., cada tipo na ordem em que as barras foram criadas.
    std::string elementName(ElementId id) const;
    std::string elementNames(const std::vector<ElementId>& ids) const;  // "V1, V2, P3"
    bool level(ElementId id) const;                       // as duas pontas na mesma cota
    bool planar() const;                                  // tudo no plano Y = 0
    // Precisa do cálculo 3D: geometria fora do plano ou cargas fora do plano.
    bool spatial() const;
    std::optional<std::string> setRoll(ElementId id, double radians);
    void setFollow(ElementId id, bool follow);
    void setSteelRules(ElementId id, const metal::Rules& rules);
    const std::map<int, FloorType>& floorTypes() const { return floorTypes_; }
    // id 0 cria. As cotas são ordenadas, e uma cota só fica num tipo.
    std::optional<std::string> putFloorType(FloorType type, int* created = nullptr);
    void removeFloorType(int id) { floorTypes_.erase(id); }
    bool insertFloorType(int id, FloorType type);  // ao abrir arquivos

    // Carga direta usada ao abrir arquivos; valide com validate().
    bool insertNode(const Node& node);
    bool insertElement(const Element& element);
    bool insertSupport(NodeId node, const Support& support);
    bool insertHinge(NodeId node);
    bool insertFacing(NodeId node, Facing facing);  // depois do apoio
    bool insertLoad(const Load& load);
    std::vector<std::string> validate() const;

private:
    void orient();
    bool momentAt(NodeId node) const;
    std::optional<std::string> place(Load& load, Point3 a, Point3 b) const;
    std::optional<std::string> onNode(Load& load, NodeId node) const;
    void splitLoads(ElementId left, ElementId right, NodeId node, double at);

    std::map<NodeId, Node> nodes_;
    std::map<ElementId, Element> elements_;
    ModelIndex index_;  // quem mexe nas pontas das barras, em quais existem ou no lugar dos nós chama index_.drop()
    std::map<int, Material> materials_;
    std::map<int, Section> sections_;
    std::map<NodeId, Support> supports_;
    std::map<NodeId, Facing> facings_;
    std::set<NodeId> hinges_;
    std::map<int, Load> loads_;
    std::map<int, concrete::BeamDetail> details_;
    std::map<int, Slab> slabs_;
    std::map<int, Footing> footings_;
    std::map<int, Stair> stairs_;
    std::map<int, Elevator> elevators_;
    std::map<int, Work> works_;
    std::map<int, Joint> joints_;
    std::map<int, std::string> groups_;
    std::map<int, FloorType> floorTypes_;
};
}
