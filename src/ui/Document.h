#pragma once
#include "core/building/Facade.h"
#include "core/building/Floors.h"
#include "core/actions/Walls.h"
#include "core/actions/Wind.h"
#include "core/combinations/Combinations.h"
#include "core/concrete/Column.h"
#include "core/concrete/Design.h"
#include "core/model/Fragment.h"
#include "core/model/Motion.h"
#include "visualization/Snaps.h"
#include "core/model/StructuralModel.h"
#include "core/concrete/Cutting.h"
#include "core/concrete/Purchase.h"
#include "core/foundations/Buried.h"
#include "core/foundations/FootingDesign.h"
#include "core/sizing/Sizing.h"
#include "core/slabs/SlabDesign.h"
#include "core/stairs/StairDesign.h"
#include "core/joints/JointDesign.h"
#include "core/steel/Fabrication.h"
#include "core/steel/Member.h"
#include "core/works/WorkDesign.h"
#include "core/solver/Solver.h"
#include "core/solver/Spatial.h"
#include "persistence/ProjectSerializer.h"
#include "persistence/RobotFile.h"

#include <QElapsedTimer>
#include <QObject>
#include <QSet>
#include <QUndoStack>
#include <functional>

namespace viga::ui {
// Colagem em andamento: o trecho copiado segue o mouse e só entra no projeto
// quando confirmado. Os eixos são os da tela: Z é a cota.
struct Pasting {
    enum class Axis { Auto, X, Y, Z, Free };
    // Espelhar e girar usam a seleção, e não o que foi copiado com Ctrl+C. Os originais ficam.
    enum class Mode { Move, Mirror, Turn };
    Mode mode = Mode::Move;
    Axis axis = Axis::Auto;          // Auto: um eixo só, o que o mouse indicar
    std::optional<double> distance;  // digitada (m); vazia: a do mouse
    int copies = 1;
    model::PasteOptions options;
    model::Point3 pointed;           // deslocamento indicado pelo mouse
    model::Point3 offset() const;    // o que será aplicado
    // Espelhar e girar. pointed é o que vai do ponto fixo ao mouse; distance, a posição do eixo do
    // espelho (m) ou o ângulo (graus). Free, no espelho: eixo inclinado, por dois pontos.
    std::optional<model::Point3> pivot;
    model::Point3 candidate;         // onde o ponto fixo cairia agora
    model::Point3 away{0, 1, 0};     // para onde a vista olha: gira em torno disto
    bool exact = false;              // apontando para um objeto: o ângulo não é arredondado
    double step = 15;                // graus; 0: livre
    bool wantsPoint() const;         // falta clicar no ponto fixo ou, no eixo inclinado, no segundo
    int turnAxis() const;            // 0 = X, 1 = Y, 2 = Z
    double angle() const;            // graus
    std::optional<model::Motion> motion() const;  // vazio: ainda falta informação
};

// Projeto aberto, seleção e histórico de desfazer. Toda edição passa por aqui.
// O que "Detalhar tudo" fez.
struct DetailAll {
    int beams = 0, columns = 0;  // detalhados agora pela primeira vez
    int extended = 0;            // já gravados que receberam barras emendadas
    int kept = 0;                // com bitola escolhida à mão, mantida
    int automatic = 0;           // bitola à mão que reprovava, trocada pela automática
    int total = 0, failing = 0;  // detalhamentos no projeto, e os que não atendem
    std::vector<int> skipped;    // barras que ficaram sem detalhamento
    std::string why;             // o motivo da primeira delas
};

class Document : public QObject {
    Q_OBJECT
public:
    explicit Document(QObject* parent = nullptr);
    ~Document() override;

    const model::StructuralModel& model() const { return project_.model; }
    const view::SnapGrid& snap() const { return project_.snap; }
    // Em que pontos o cursor gruda. É do programa, e não do projeto: vale para todos.
    const view::SnapChoice& snapChoice() const { return snapChoice_; }
    void setSnapChoice(const view::SnapChoice& choice);
    QUndoStack* undoStack() { return &undo_; }
    QString filePath() const { return path_; }
    bool isModified() const { return !undo_.isClean() || settingsModified_; }

    const QSet<int>& selectedNodes() const { return nodes_; }
    const QSet<int>& selectedElements() const { return elements_; }
    const QSet<int>& selectedLoads() const { return loads_; }
    const QSet<int>& selectedSupports() const { return supports_; }  // ids dos nós
    void select(QSet<int> nodes, QSet<int> elements, QSet<int> loads = {}, QSet<int> supports = {});
    void clearSelection() { select({}, {}); }
    // Lajes e sapatas são selecionadas à parte: não se misturam com as barras.
    const QSet<int>& selectedSlabs() const { return slabs_; }
    const QSet<int>& selectedFootings() const { return footings_; }
    void selectSlabs(const QSet<int>& ids);
    void selectFootings(const QSet<int>& ids);
    // Escadas e elevadores andam juntos: os elevadores com o número negativo.
    const QSet<int>& selectedStairs() const { return stairs_; }
    void selectStairs(const QSet<int>& ids);
    const QSet<int>& selectedWorks() const { return works_; }
    void selectWorks(const QSet<int>& ids);

    // Devolvem false e emitem message() quando a operação é recusada.
    bool addNode(double x, double y = 0);
    bool addElement(int a, int b);
    // Vista 3D: cria o nó no espaço, ou a barra entre dois pontos (com os nós
    // que faltarem, tudo num passo só de desfazer).
    bool addNode3d(model::Point3 at);
    bool addBar(model::Point3 a, model::Point3 b);
    bool moveNode3d(int id, model::Point3 to);
    bool moveNode(int id, double x);
    bool moveNode(int id, double x, double y);
    bool deleteSelection();
    bool setSupport(const QSet<int>& nodes, model::Support support);
    bool setHinge(const QSet<int>& nodes, bool hinge);
    // Gira 90° os apoios dos nós indicados.
    bool rotateSupports(const QSet<int>& nodes);
    // Altera um único travamento, preservando os outros de cada nó.
    bool setRestraint(const QSet<int>& nodes, bool model::Support::* direction, bool locked);
    bool addLoad(model::LoadType type, double x1, double x2, double value);
    bool addLoad(const model::Load& spec, model::Point a, model::Point b);
    bool moveLoad(int id, double x1, double x2);
    bool moveLoad(int id, model::Point a, model::Point b);
    // Em 3D. Em várias barras de uma vez, um passo só de desfazer.
    bool addLoadOnNode(const model::Load& spec, int node);
    bool addLoadOnElement(const model::Load& spec, int element, double at);
    bool addLoadOnBars(const model::Load& spec, const QSet<int>& elements);  // barras inteiras
    bool addLoad3d(const model::Load& spec, model::Point3 a, model::Point3 b);
    bool moveLoad3d(int id, model::Point3 a, model::Point3 b);
    bool setRoll(const QSet<int>& elements, double radians);
    // Altera uma característica de todas as cargas selecionadas.
    bool editSelectedLoads(const std::function<void(model::Load&)>& change);
    // bit: kReleaseAxial, kReleaseShear ou kReleaseMoment.
    bool setRelease(const QSet<int>& elements, bool atStart, unsigned bit, bool released);
    // Altera o módulo ou o sentido das cargas selecionadas, sem tocar no resto.
    bool setSelectedLoads(std::optional<double> magnitude, std::optional<bool> positive);
    bool putMaterial(const model::Material& m);
    bool putSection(const model::Section& s);
    bool removeMaterial(int id);
    bool removeSection(int id);
    // Números negativos são os itens prontos do programa (ver PresetItems.h): entram no
    // projeto no mesmo passo de desfazer.
    bool assignToSelection(std::optional<int> material, std::optional<int> section);
    static int adoptMaterial(model::StructuralModel& m, int id);
    static int adoptSection(model::StructuralModel& m, int id);
    // Biblioteca global (modelos reutilizáveis). A troca é sempre por cópia.
    QString libraryPath;
    bool exportMaterial(int id);
    bool exportSection(int id);
    int importLibrary();  // itens copiados para o projeto
    void setSnap(bool enabled, double spacing);

    // Tipo de análise e imperfeições: ficam no projeto e descartam os resultados.
    const solver::Options& analysisOptions() const { return project_.analysis; }
    void setAnalysisOptions(const solver::Options& options);
    // Rigidez de ligação semirrígida (N·m/rad; 0 = rígida).
    bool setSpring(const QSet<int>& elements, bool atStart, double stiffness);
    // Vigas (horizontais) ou pilares (verticais); sem argumento, todas as barras.
    void selectElements(std::optional<bool> vertical = {});

    // Copiar (Ctrl+C) guarda o que está selecionado; colar (Ctrl+V) abre a
    // prévia, e nada muda até confirmar.
    bool copySelection();
    bool hasClipboard() const { return clipboard_ && !clipboard_->empty(); }
    const model::Fragment* clipboard() const { return clipboard_ ? &*clipboard_ : nullptr; }
    bool startPaste();
    bool startMirror();
    bool startTurn();
    const model::Fragment* pasted() const;  // o trecho em movimento
    bool clickPaste();                      // clique: marca o ponto fixo ou confirma
    void cancelPaste();
    bool confirmPaste();
    const std::optional<Pasting>& pasting() const { return pasting_; }
    // Alteram a colagem em andamento (sem ela, não fazem nada).
    void editPaste(const std::function<void(Pasting&)>& change);

    // Calcula o modelo atual. Qualquer edição do modelo descarta os resultados.
    bool analyze();
    void rememberAnalyses(bool on) { remember_ = on, memory_.clear(); }
    // Os resultados mostrados: os característicos ou os da combinação escolhida.
    const std::optional<solver::Results>& results() const {
        return shown_ >= 0 ? combined_->analyses[static_cast<std::size_t>(shown_)].results : results_;
    }
    // Estrutura 3D: os resultados vêm aqui.
    const std::optional<solver::Results3d>& spatialResults() const {
        return shown_ >= 0 ? combined_->analyses[static_cast<std::size_t>(shown_)].spatial : spatial_;
    }
    bool solved() const { return results_ || spatial_; }
    // Quantos cálculos já foram feitos e há quanto tempo o último começou (s).
    int calculations() const { return calculations_; }
    double sinceCalculation() const { return clock_.isValid() ? clock_.nsecsElapsed() / 1e9 : 0; }
    // Combinações de ações do último cálculo; vazio se estiverem desligadas. O campo
    // "characteristic" fica vazio: esses resultados são os de results().
    const std::optional<solver::Combined>& combined() const { return combined_; }
    // O que a tela mostra: uma combinação (índice da lista), os valores
    // característicos ou a envoltória das combinações últimas.
    static constexpr int kCharacteristic = -1, kEnvelope = -2;
    int shownCombination() const { return shown_; }
    bool showCombination(int index);
    const solver::Envelope* shownEnvelope() const {
        return shown_ == kEnvelope && !combined_->envelope.high.empty() ? &combined_->envelope : nullptr;
    }
    // Os esforços de cálculo divididos por isto são comparáveis ao diagrama mostrado.
    double designDivisor(double gammaF) const;
    // Frequências naturais: à parte do cálculo estático; mudar o modelo descarta.
    bool vibrate(solver::VibrationSettings settings);
    const std::optional<solver::Vibration>& vibration() const { return vibration_; }
    // Avisos de limite do último cálculo (vazios sem resultados).
    const std::vector<solver::StressWarning>& stressWarnings() const {
        static const std::vector<solver::StressWarning> none;
        return results_ ? results_->stressWarnings : spatial_ ? spatial_->stressWarnings : none;
    }
    const std::vector<solver::DeflectionWarning>& deflectionWarnings() const {
        static const std::vector<solver::DeflectionWarning> none;
        return results_ ? results_->deflectionWarnings : spatial_ ? spatial_->deflectionWarnings : none;
    }
    // Detalhamento de cada viga gravada, refeito a cada cálculo (por id).
    const std::map<int, concrete::Design>& designs() const { return designs_; }
    // Detalhamentos de viga reprovados por torção.
    std::vector<int> torsionFailures() const;
    // Grava o detalhamento e, se havia resultados, recalcula.
    bool setDetail(const concrete::BeamDetail& detail);
    // Detalhamentos de vigas retangulares com laje no topo, e a laje delas como mesa (viga T), em todas.
    std::vector<int> beamsUnderSlabs() const;
    bool setSlabFlanges(bool on);
    // Detalha com os resultados atuais (2D ou 3D); sem resultados, só o erro.
    concrete::Design designFor(const concrete::BeamDetail& detail) const;
    // O mesmo para pilares (detail.column).
    const std::map<int, concrete::ColumnDesign>& columnDesigns() const { return columns_; }
    concrete::ColumnDesign columnFor(const concrete::BeamDetail& detail) const;
    bool removeDetail(int id);
    // Detalha todas as vigas e pilares de concreto com os esforços atuais (calcula antes, se
    // preciso), num passo só de desfazer. Quem já tem detalhamento é mantido; bitola escolhida
    // à mão só é trocada se reprovar e a automática passar. Vazio se não deu para calcular.
    std::optional<DetailAll> detailAll();
    // Experimenta seções usuais em cada viga ou pilar com os esforços do último cálculo.
    // Não altera o projeto. progress devolve falso para parar (a lista vem vazia).
    std::vector<sizing::Member> trySections(bool columns, const QSet<int>& bars, bool keepWidth,
                                            const std::function<bool(int done, int total)>& progress = {});
    // Troca as seções num passo só de desfazer e recalcula; detail grava também o
    // detalhamento das peças que não têm.
    bool applySections(const std::vector<std::pair<concrete::BeamDetail, sizing::Shape>>& chosen, bool detail);
    // Barras de aço (NBR 8800), refeitas a cada cálculo. Vazio sem resultados ou sem barra de aço.
    const std::vector<metal::MemberDesign>& steelDesigns() const;
    const metal::MemberDesign* steelAt(int element) const;  // nulo se a barra não é de aço
    std::string steelBlocked() const;  // por que não há verificação, se for o caso
    // Muda os dados da verificação das barras de aço (a barra inteira, com todos os trechos em linha).
    bool setSteelRules(const QSet<int>& bars, const metal::Rules& rules);
    // Perfil mais leve do catálogo que atende, recalculando a estrutura até os esforços pararem de mudar. Não altera o
    // projeto. Alike: as que hoje têm o mesmo perfil continuam iguais; One: um só para todas.
    enum class Grouping { Each, Alike, One };
    struct SteelSizing {
        struct Change {
            std::vector<int> elements;
            std::string before, after;  // after vazio: nenhum atende
            double ratio = 0;           // uso do perfil novo
            double massBefore = 0, massAfter = 0;  // kg
        };
        std::vector<Change> changes;
        model::StructuralModel from, to;
        std::string error;
        bool settled = false;  // todas atendem com os esforços já recalculados
    };
    SteelSizing sizeSteel(const QSet<int>& bars, Grouping grouping, const std::function<bool(int round)>& progress = {}) const;
    bool applySteel(const SteelSizing& sizing);
    // Troca o perfil (id negativo: do catálogo, como nas listas) e recalcula.
    bool setSteelSection(const QSet<int>& bars, int section);
    // Ligações das barras de aço, com os esforços do último cálculo. Vazio sem resultados.
    const std::vector<joints::JointDesign>& jointDesigns() const;
    bool putJoint(const model::Joint& joint, int* created = nullptr);
    bool putJoints(const model::StructuralModel& changed);  // várias num passo só; só as ligações mudam
    bool removeJoints(const QSet<int>& ids);
    // Como ficaria a ligação, sem gravar nada.
    joints::JointDesign tryJoint(const model::Joint& joint) const;
    // Com os esforços de agora, a ligação teria medidas que atendem neste outro modelo?
    bool jointFits(const model::StructuralModel& changed, model::Joint joint) const { return joints::suggestJoint(changed, joint, jointEnds()); }
    bool suggestJoint(model::Joint& joint, bool keepBolt = false) const;
    // Cria as que faltam nas pontas das barras de aço (das escolhidas; vazio = todas), já com medidas que atendem, num
    // passo só de desfazer. As de mesmo tipo, perfil e apoio saem iguais. Devolve quantas criou.
    int createJoints(const QSet<int>& bars, const std::function<bool(int done, int total)>& progress = {});
    // Novas medidas para as que não atendem, e para as iguais a elas, num passo só de desfazer. As outras não mudam. Devolve quantas mudou.
    int redoJoints(const std::function<bool(int done, int total)>& progress = {});
    // Sapatas em no máximo "types" tamanhos (0 = cada uma com o seu), sem alterar o projeto.
    std::map<int, model::Footing> standardFootings(const QSet<int>& ids, int types);
    bool putFootings(const std::map<int, model::Footing>& footings);
    // As cargas que chegam a uma fundação, com o outro pilar da associada ou da divisa e o alívio das vigas de equilíbrio.
    foundations::Loads footingLoads(const model::StructuralModel& m, const model::Footing& footing) const;
    // Lajes: cria nos vãos fechados (das barras ou nós escolhidos; vazios = todos),
    // altera ou exclui. Cada operação é um passo só de desfazer.
    // irregular: também nos vãos fechados que não são um retângulo (o piso deles passa à malha).
    // Laje lisa em cada piso com pilares e sem laje, num retângulo que vai "beyond" além do eixo dos pilares
    // de fora (m); negativo: até a face de fora deles. Com nós escolhidos, só os pilares deles.
    bool createFlatSlabs(const model::Slab& model, double beyond, const QSet<int>& nodes);
    bool createSlabs(const model::Slab& model, const QSet<int>& elements = {}, const QSet<int>& nodes = {}, bool irregular = false);
    // Laje de contorno livre, com os dados da última laje usada; dentro de outra, abre um vão nela.
    bool drawSlab(double z, const std::vector<model::PlanPoint>& outline);
    // Os dados que a próxima laje desenhada recebe.
    model::Slab slabTemplate() const;
    void setSlabTemplate(const model::Slab& slab) { slabTemplate_ = slab; }
    void setSlabMesh(bool on);
    void setRigidJoints(bool on);
    void setSlabEdgeSteel(bool on);  // armadura em cima nas bordas, fora da malha
    bool editSlabs(const QSet<int>& ids, const model::Slab& model);
    bool changeSlabs(const QSet<int>& ids, const std::function<void(model::Slab&)>& change);
    bool removeSlabs(const QSet<int>& ids);
    // Sapatas isoladas. Criar calcula a estrutura, se preciso, e escolhe as medidas; sem
    // nós, em todos os apoios possíveis e ainda sem sapata. As medidas nunca mudam
    // sozinhas depois: só ao editar ou pedir para redimensionar.
    // Sapata de divisa: data.partner = 0 busca o pilar interno a partir do lado da divisa
    // (0 = −X, 1 = +X, 2 = −Y, 3 = +Y); sem nodes, vale para os pilares mais próximos dela.
    int createFootings(const model::Footing& data, const QSet<int>& nodes = {}, int limitSide = 0);
    // Vigas baldrame entre fundações vizinhas, com a parede (N/m) em cima; devolve quantas.
    int createGroundBeams(double width, double height, int material, double wall, double cover, const QSet<int>& nodes = {});
    bool changeFootings(const QSet<int>& ids, const std::function<void(model::Footing&)>& change);
    // anyPiles: nos blocos, escolhe também o número de estacas.
    bool resizeFootings(const QSet<int>& ids, bool anyPiles = false);
    bool removeFootings(const QSet<int>& ids);
    const std::map<int, foundations::FootingDesign>& footingDesigns() const;
    // Escadas: encaixa uma em cada vão, partindo do lado dado, com degraus e espessura
    // propostos; beams cria a viga do patamar que faltar. Devolve quantas criou.
    int createStairs(const model::Stair& data, const std::vector<stairs::Bay>& bays, int side, bool beams);
    bool putStair(model::Stair stair, int* created = nullptr);
    bool changeStairs(const QSet<int>& ids, const std::function<void(model::Stair&)>& change);
    bool addLandingBeam(int stair);
    bool putElevator(const model::Elevator& elevator, int* created = nullptr);
    bool changeElevators(const QSet<int>& ids, const std::function<void(model::Elevator&)>& change);
    bool removeStairs(const QSet<int>& ids);  // elevadores: números negativos
    const std::vector<stairs::StairDesign>& stairDesigns() const;
    const std::vector<stairs::ElevatorCheck>& elevatorChecks() const;
    // Muros de arrimo, reservatórios e consolos. Com id 0, cria.
    bool putWork(model::Work work, int* created = nullptr);
    bool removeWorks(const QSet<int>& ids);
    const std::vector<works::WorkDesign>& workDesigns() const;
    // Como ficaria a peça, sem gravar nada no projeto.
    works::WorkDesign tryWork(model::Work work) const;
    // As menores medidas que atendem; falso se nenhuma atende.
    bool suggestWork(model::Work& work) const;
    // Grupos de exibição. Ocultar não muda o cálculo; o que está oculto também não é
    // selecionado. A visibilidade não é gravada no projeto. Uma peça pode estar em vários grupos:
    // some se algum deles estiver oculto. O que não tem grupo fica no padrão do seu tipo, com
    // estes números negativos.
    static constexpr int kBeams = -1, kColumns = -2, kBraces = -3, kSlabs = -4, kFootings = -5, kStairs = -6, kWorks = -7;
    int kindOf(int element) const;                 // viga, pilar ou inclinada
    // Um conjunto de peças com nome: os do usuário e os que o programa mantém sozinho, por tipo,
    // por pavimento e por seção.
    struct Pieces {
        QSet<int> bars, slabs, footings, stairs;  // escadas; poços com número negativo
        QSet<int> works;                          // muros, reservatórios e consolos
        qsizetype count() const { return bars.size() + slabs.size() + footings.size() + stairs.size() + works.size(); }
    };
    enum class Family { Kind, Floor, Section, Own };
    struct GroupView {
        QString key, name;  // a chave não muda com o nome
        Family family = Family::Own;
        int id = 0;         // Own: o grupo; Kind: kBeams...
        Pieces pieces;
    };
    const std::vector<GroupView>& groupViews() const;
    // Grupos de mesma família se somam; de famílias diferentes, vale o que está em todas:
    // V20x40 + V20x50 + cota 3 = as vigas dessas duas seções naquele piso.
    Pieces cross(const QStringList& keys) const;
    bool selectPieces(const Pieces& pieces);  // as barras; sem elas, as lajes, sapatas ou escadas
    // O que está oculto: grupos e tipos inteiros, conjuntos automáticos e "ver só estes".
    struct Visibility {
        QSet<int> groups, kinds;
        QSet<QString> views;
        QStringList only;
        bool operator==(const Visibility&) const = default;
    };
    const Visibility& visibility() const { return visibility_; }
    void setVisibility(Visibility wanted);
    bool viewShown(const GroupView& view) const;
    void setViewShown(const GroupView& view, bool shown);
    void showOnly(const QStringList& keys);
    // Liga e desliga um tipo inteiro, qualquer que seja o grupo.
    bool kindShown(int kind) const { return !visibility_.kinds.contains(kind); }
    void setKindShown(int kind, bool shown);
    bool hidingAny() const { return !(visibility_ == Visibility{}); }
    void showEverything() { setVisibility({}); }
    // Barras, lajes, sapatas ou escadas selecionadas: põe num grupo ou tira dele, sem mexer nos
    // outros; assignGroup deixa só nele (0: em nenhum).
    bool joinGroup(int group, bool in = true);
    bool assignGroup(int group);
    int putGroup(int id, const QString& name);  // devolve o id; 0 se recusado
    int groupWith(const QString& name, const QSet<int>& elements);  // cria e põe as barras, num passo só
    bool removeGroup(int id);
    bool setGroup(const QSet<int>& elements, int group);
    void setHiddenGroups(QSet<int> hidden) {
        auto wanted = visibility_;
        wanted.groups = std::move(hidden);
        setVisibility(std::move(wanted));
    }
    const QSet<int>& hiddenGroups() const { return visibility_.groups; }
    bool elementShown(int id) const;
    bool nodeShown(int id) const;  // tem alguma barra visível, ou nenhuma barra
    bool slabShown(const model::Slab& slab) const;
    bool footingShown(const model::Footing& footing) const;
    bool workShown(int id) const;
    bool stairShown(int id) const;  // escada; poço de elevador com número negativo
    // Plantas de arquitetura em DXF, atrás do desenho 3D. Só referência: não mudam o cálculo.
    struct UnderlayPlan {
        drawing::Plan plan;
        std::optional<drawing::PlanSnap> snap;
        QString error;  // por que não abriu
    };
    const std::vector<drawing::Underlay>& underlays() const { return project_.underlays; }
    const UnderlayPlan& underlayPlan(std::size_t index) const;  // lê o arquivo na primeira vez
    int addUnderlay(const QString& path, std::optional<double> level);  // posição na lista; -1 se recusada
    bool changeUnderlay(std::size_t index, const std::function<void(drawing::Underlay&)>& change);
    bool replaceUnderlayFile(std::size_t index, const QString& path);
    void removeUnderlay(std::size_t index);
    // Ponto notável de uma planta visível nesta cota, perto de (x, y).
    struct PlanHit {
        double x = 0, y = 0;
        drawing::PlanSnap::Kind kind = drawing::PlanSnap::Kind::End;
    };
    std::optional<PlanHit> planPoint(double x, double y, double level, double radius) const;
    // Vento e paredes: criam cargas comuns, que o usuário vê e pode editar. Refazer
    // troca só as que o programa criou.
    const actions::WindSettings& windSettings() const { return project_.wind; }
    // Preços e barra comercial do projeto. Não mexem na estrutura nem nos resultados.
    const concrete::Purchase& purchase() const { return project_.purchase; }
    bool setPurchase(const concrete::Purchase& purchase);
    concrete::Takeoff takeoff() const;
    // Força normal de serviço no pé de cada pilar apoiado, por nó: a maior e a menor (N).
    std::map<int, std::array<double, 2>> columnFeet() const;
    // Plano de corte do aço do quantitativo; guardado até algo mudar, porque demora.
    const std::vector<concrete::CutGroup>& cutting(const concrete::Takeoff& takeoff) const;
    const metal::Shop& shop() const;  // tesouras, peças e plano de corte dos perfis; vazio antes de calcular
    bool applyWind(const actions::WindSettings& settings);
    bool removeWind();
    bool applyWalls(const QSet<int>& beams, const actions::WallSettings& settings);
    bool removeWalls(const QSet<int>& beams);
    // A carga entra no que a tela mostra agora. Do vento criado pelo programa, os
    // sentidos − só aparecem na sua combinação: são o espelho dos +.
    bool loadShown(const model::Load& load) const;
    // Cálculo das lajes do modelo atual, guardado até o modelo mudar.
    const std::vector<slabs::SlabDesign>& slabDesigns() const;
    // O que o vento faz nas lajes lisas, com elas no pórtico; vazio antes de calcular.
    std::vector<slabs::Swing> slabSwings() const;
    // Preenchido pelo cálculo quando as cargas passam da crítica de flambagem.
    const std::optional<solver::Stability>& overload() const { return overload_; }

    void reset();
    bool open(const QString& path);
    bool openCopy(const QString& path);  // como projeto novo, sem arquivo
    bool save(const QString& path);
    // Cópia em outro arquivo, sem mudar o nome do projeto nem a situação de "não salvo".
    bool writeCopy(const QString& path) const;
    // Abre uma cópia de recuperação no lugar do projeto original (vazio: nunca salvo), ainda por salvar.
    bool recover(const QString& copy, const QString& original);
    // Projeto novo, ainda por salvar, com a estrutura de um arquivo do Robot (.rtd ou .rtb). O que
    // veio e o que não veio ficam em notes e warnings.
    std::optional<persistence::RobotImport> importRobot(const QString& path);

    // Perguntas ao usuário; os testes substituem.
    std::function<bool(const QString&)> confirm = [](const QString&) { return true; };

    void restoreWind(const actions::WindSettings& settings);
    void restore(const model::StructuralModel& m);  // usado pelo desfazer
    // Cópia de trabalho do estudo de custo: abre este projeto, sem arquivo nem histórico.
    void adopt(const persistence::Project& project);
    const persistence::Project& project() const { return project_; }
    // A solução de um estudo que partiu de "from", num passo só de desfazer.
    bool applyStudy(const model::StructuralModel& from, const model::StructuralModel& to);
    // A cobertura montada a partir deste projeto (RoofMaker), com o vento e as combinações dela, num passo só de desfazer.
    // Galpão montado até a 0.63.0: quanto falta de pilar entre o apoio, no chão, e o topo da sapata; 0 se está certo.
    foundations::Gap buriedGap() const;
    // Desce os apoios até o topo das sapatas, refaz o vento e as sapatas. Um Ctrl+Z desfaz tudo.
    bool lowerSupports();
    bool adoptRoof(const persistence::Project& made);
    // Dimensiona com outra seção e os esforços do último cálculo; stretch corrige a flecha
    // elástica (inércia de agora / a nova).
    concrete::Design tryBeam(const model::StructuralModel& m, const concrete::BeamDetail& detail, double stretch) const {
        return designWith(m, detail, stretch);
    }
    concrete::ColumnDesign tryColumn(const model::StructuralModel& m, const concrete::BeamDetail& detail) const {
        return columnWith(m, detail);
    }

    // Pilares de baixo a cima. O número de um pilar é o da barra mais baixa dele.
    const std::vector<building::ColumnLine>& columnLines() const;
    // Fachada, canto, junto ao elevador ou interno, e o alinhamento sugerido, na mesma ordem.
    const std::vector<building::Position>& columnPositions() const;
    const building::ColumnLine* columnLine(int bar) const;  // o que tem esta barra
    // A seção do trecho que passa na cota, em cada pilar; 0 = a do trecho de baixo. carry: os de cima
    // que tinham a mesma seção acompanham (e ficam vinculados); senão, só este trecho muda.
    bool setStretch(const QSet<int>& columns, double z, int section, bool carry = true);
    // Vincular só liga o que já é igual ao de baixo: nada muda na estrutura.
    bool linkColumns(const QSet<int>& columns, bool link);
    // Alinhamento do pilar inteiro, em planta (x para a direita, y para cima, −1 a 1).
    bool alignColumns(const std::map<int, std::array<int, 2>>& wanted);
    // Pavimento-tipo: os pisos dados ficam iguais ao modelo e passam a mudar juntos.
    int makeFloorType(double from, const std::vector<double>& to, const QString& name = {});  // 0 se recusado
    bool detachFloor(double z);
    bool changeFloorType(int id, const std::function<void(model::FloorType&)>& change);  // nome e armadura
    bool removeFloorType(int id);

signals:
    void changed();
    void selectionChanged();
    void resultsChanged();
    void analysisChanged();
    void pasteChanged();
    void snapChanged();
    void message(const QString& text);
    void visibilityChanged();
    void underlaysChanged();

private:
    QElapsedTimer clock_;
    int calculations_ = 0;
    std::optional<model::Slab> slabTemplate_;
    // Pilares vinculados e pavimentos-tipo acompanham a mudança no mesmo passo. solution: as seções
    // já vêm escolhidas uma a uma (estudo, sugestão), e pilar nenhum segue o de baixo.
    bool commit(const model::StructuralModel& next, const QString& text, bool solution = false);
    template <class R> struct Borrowed;  // esforços dos pisos iguais, com os números deste
    template <class R> Borrowed<R> borrow(const model::StructuralModel& m, const concrete::BeamDetail& detail,
                                          const std::vector<concrete::LoadCase<R>>& cases, const concrete::ServiceLoads<R>& service) const;
    void evenTwins();  // o mesmo limite de barras por camada em todos os pisos iguais
    bool refuse(const std::string& reason);
    template <class R> std::vector<concrete::LoadCase<R>> designCases() const;
    template <class R> concrete::ServiceLoads<R> serviceLoads() const;
    // Se as barras não passam entre as do pilar, procura outro arranjo que passe.
    concrete::Design fitted(const concrete::BeamDetail& detail) const;
    // Com as outras vigas já prontas: refaz a viga onde as barras delas a empurram para fora do lugar.
    concrete::Design settled(const concrete::BeamDetail& detail, concrete::Design design) const;
    void settleBeams();
    concrete::Design designWith(const model::StructuralModel& m, const concrete::BeamDetail& detail,
                                double stretch = 1, std::array<int, 2> most = {},
                                const std::vector<concrete::Crossing>& pushed = {}) const;
    // Escolhe as medidas de cada uma e iguala as parecidas. found: as que acharam medida que atende. Falso se pararam no meio.
    bool fitJoints(std::vector<model::Joint>& wanted, std::vector<char>& found, const std::function<bool(int, int)>& progress) const;
    // Estribos que as ligações de aço pedem no topo dos pilares: nó -> m². Lido antes de detalhar, porque os pilares são feitos ao mesmo tempo.
    std::map<int, double> topTies_;
    std::map<int, double> topTies() const;
    concrete::ColumnDesign columnWith(const model::StructuralModel& m, const concrete::BeamDetail& detail) const;
    void mergeBeamDeflections();  // a flecha das vigas detalhadas passa a ser a do detalhamento
    // Refaz o cálculo depois de gravar ou remover um detalhamento: os esforços não
    // mudam, então os outros detalhamentos são reaproveitados.
    void analyzeAgain(const model::StructuralModel& before, std::map<int, concrete::Design> beams,
                      std::map<int, concrete::ColumnDesign> columns);
    bool analyzeKeeping(std::map<int, concrete::Design> beams, std::map<int, concrete::ColumnDesign> columns);
    std::string designBlocked() const;  // combinação última sem resultado
    void discardResults();

    persistence::Project project_;
    std::optional<model::Fragment> clipboard_;
    std::optional<Pasting> pasting_;
    bool startMotion(Pasting::Mode mode);
    bool finishPaste(model::StructuralModel next, const model::PasteReport& report, const QString& name);
    model::Fragment carried_;  // a seleção que está sendo espelhada ou girada
    view::SnapChoice snapChoice_;
    std::optional<solver::Results> results_;
    std::optional<solver::Results3d> spatial_;
    std::optional<solver::Stability> overload_;
    std::optional<solver::Combined> combined_;
    // Os dois últimos cálculos, para o montador não refazer o que acabou de fazer. Desligado no uso comum: seria memória à toa.
    struct Memory {
        model::StructuralModel model;
        solver::Options options;
        solver::Combined combined;
    };
    bool remember_ = false;
    mutable std::vector<Memory> memory_;
    solver::Combined combine(const model::StructuralModel& m) const;
    int shown_ = kCharacteristic;
    std::optional<solver::Vibration> vibration_;
    std::map<int, concrete::Design> designs_;
    std::map<int, concrete::ColumnDesign> columns_;
    mutable std::optional<std::vector<slabs::SlabDesign>> floors_;
    mutable std::optional<std::vector<stairs::StairDesign>> stairDesigns_;
    mutable std::optional<std::vector<stairs::ElevatorCheck>> elevatorChecks_;
    struct KeptWorks {
        std::map<int, model::Work> works;
        std::map<int, model::Material> materials;
        works::Factors factors;
        std::vector<works::WorkDesign> designs;
    };
    mutable std::optional<KeptWorks> workDesigns_;
    mutable std::optional<std::vector<metal::MemberDesign>> steelDesigns_;
    mutable std::map<int, std::size_t> steelIndex_;
    mutable std::optional<joints::Ends> jointEnds_;
    mutable std::optional<std::vector<joints::JointDesign>> jointDesigns_;
    const joints::Ends& jointEnds() const;
    works::Factors workFactors() const;
    void forgetFloors();
    foundations::Loads footingLoads(int node, int column) const;
    // Solo elástico: as medidas mudam as reações. Recalcula e aumenta as que deixarem de
    // atender, até estabilizar.
    void settleFootings(const QSet<int>& ids);
    mutable std::optional<std::map<int, foundations::FootingDesign>> footingDesigns_;
    void reveal(const model::StructuralModel& before);
    void findUnderlays();  // ao abrir: a pasta pode ter mudado de lugar
    mutable std::map<std::string, std::shared_ptr<UnderlayPlan>> plans_;  // pelo caminho
    bool changeGroups(const std::function<void(int& group, std::vector<int>& more)>& change, const QString& text);
    const Pieces& hidden() const;  // o que não aparece, com a visibilidade de agora
    Visibility visibility_;
    mutable std::optional<Pieces> hidden_;
    mutable std::optional<std::vector<building::ColumnLine>> lines_;
    mutable std::optional<std::vector<building::Position>> positions_;
    mutable std::optional<std::vector<GroupView>> views_;
    mutable std::optional<QSet<int>> shownNodes_;  // só com algum grupo oculto
    QUndoStack undo_;
    QSet<int> nodes_, elements_, loads_, supports_, slabs_, footings_, stairs_, works_;
    QString path_;
    bool settingsModified_ = false;
    mutable std::vector<concrete::CutGroup> cuts_;
    mutable std::optional<metal::Shop> shop_;
    mutable double shopStock_ = 0;
    mutable std::vector<std::tuple<std::string, int, double, int, int, double, double>> cutsOf_;  // de que lista
    mutable double cutsStock_ = 0;
};
}
