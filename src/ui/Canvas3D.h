#pragma once
#include "core/results/Intensity.h"
#include "core/slabs/Slabs.h"
#include "ui/Canvas.h"
#include "visualization/Coordinates.h"
#include "visualization/Raster.h"
#include "visualization/Solids.h"

#include <QFont>
#include <QHash>
#include <QPixmap>
#include <QPainterPath>
#include <QWidget>
#include <array>
#include <functional>
#include <optional>
#include <set>
#include <unordered_map>
#include <utility>

class QTimer;

namespace viga::ui {
// Desenho em 3D: vistas, seleção e criação de nós e barras com coordenadas travadas.
class Canvas3D : public QWidget {
    Q_OBJECT
public:
    static constexpr double kNodePx = 10;  // raio de captura de um nó
    // Campos da barra de coordenadas.
    enum Field { X, Y, Z, Length, Angle, Slope, kFields };
    // O que aparece na vista. O cálculo é sempre o da estrutura toda.
    enum class Show { All, Plan, ElevationY, ElevationX, Isolated };
    // Esforços desenhados sobre a estrutura depois do cálculo 3D (combináveis).
    enum Diagram { AxialForce = 1, ShearForce = 2, TorsionMoment = 4, BendingMoment = 8 };

    explicit Canvas3D(Document* document, QWidget* parent = nullptr);

    const view::Camera3D& camera() const { return camera_; }
    void setTool(Canvas::Tool tool);
    Canvas::Tool tool() const { return tool_; }

    // Valores como digitados: m ou graus; X, Y e Z viram deslocamentos se relativo.
    std::optional<double> lock(Field field) const { return locks_[field]; }
    // keep = false: o valor digitado vale só para o próximo ponto.
    void setLock(Field field, std::optional<double> value, bool keep = true);
    bool kept(Field field) const { return locks_[field] && !once_[field]; }  // fixo até destravar
    void toggleLock(Field field);  // trava no valor atual ou destrava
    bool relative() const { return relative_; }
    void setRelative(bool on);
    // Valor mostrado no campo: o travado ou o do ponto sob o mouse.
    std::optional<double> shown(Field field) const;
    std::optional<model::Point3> start() const { return start_; }  // início da barra em desenho
    const std::vector<model::Point3>& slabPath() const { return path_; }
    std::optional<view::Placed> current() const;                   // onde o próximo clique cairia
    // Apoio e carga a criar: os mesmos valores das ferramentas do desenho 2D.
    void setOptions(const Canvas* options) { options_ = options; }
    void setShowReactions(bool on);
    bool showDeformed() const { return showDeformed_; }
    void setShowDeformed(bool on);
    double deformedScale() const;  // quanto a deformada é ampliada
    unsigned diagrams() const { return diagrams_; }
    void setDiagrams(unsigned diagrams);
    void setDiagramScale(double factor);
    bool stressColors() const { return stressColors_; }
    void setStressColors(bool on) {
        stressColors_ = on;
        redraw();
    }
    // Números sobre os diagramas e avisos do que não passou.
    bool showValues() const { return showValues_; }
    void setShowValues(bool on) {
        showValues_ = on;
        redraw();
    }
    bool showAlerts() const { return showAlerts_; }
    void setShowAlerts(bool on) {
        showAlerts_ = on;
        redraw();
    }
    // Só barras, nós e apoios: nada de resultados, cargas, avisos ou cores.
    bool skeleton() const { return skeleton_; }
    void setSkeleton(bool on) {
        skeleton_ = on;
        redraw();
    }
    // Tipos de peça desenhados com a seção real, e não só o eixo (combináveis). No esqueleto e
    // nas formas de flambagem e vibração valem os eixos.
    enum Solids { SolidBeams = 1, SolidColumns = 2, SolidSlabs = 4, SolidFootings = 8, SolidStairs = 16, SolidWorks = 32, AllSolids = 63 };
    unsigned solids() const { return solids_; }
    // Girando, arrastando ou aproximando uma estrutura grande: o quadro sai sem cargas nem textos.
    bool lightFrame() const;
    void setSolids(unsigned solids);
    // Pede um clique sobre a planta de fundo (escala, posição), numa cota. Esc desiste (vazio).
    using Pick = std::function<void(std::optional<model::Point3>)>;
    void pickPoint(double level, Pick done);
    void stopPicking();
    bool picking() const { return static_cast<bool>(pick_); }
    double workingLevel() const { return through().z; }  // onde aparecem as plantas de "todos os pisos"
    const view::SolidImage& solidImage() const { return solidImage_; }  // do último desenho
    // Desenha a cena em outro lugar, na resolução dele (figuras do memorial).
    void paintScene(QPainter& p);
    int sceneRenders() const { return renders_; }  // quantas vezes a imagem guardada foi refeita
    double motionDetail() const { return motion_; }
    int sceneBakes() const { return bakes_; }      // quantas vezes o que não depende da câmera foi refeito
    // Forma de um modo (flambagem ou vibração) no lugar dos resultados; vazia:
    // volta ao normal. Com animação, a forma vai e volta.
    void setShape(std::vector<solver::Piece3d> shape, const QString& title = {});
    bool showingShape() const { return !shape_.empty(); }
    QString shapeTitle() const { return title_; }
    void setAnimated(bool on);
    bool animated() const;
    double phase() const { return phase_; }
    int hiddenLabels() const { return hidden_; }  // valores sem espaço no último desenho
    QStringList shownLabels() const { return labels_; }  // valores escritos no último desenho
    QStringList readout() const { return readout_; }     // esforços no ponto sob o mouse
    QList<std::pair<int, QRectF>> loadAreas() const { return loadAreas_; }  // onde clicar em cada carga
    bool objectSnap() const;  // F3, comum às duas vistas
    void setObjectSnap(bool on);
    // Seleção por janela entre dois pontos da tela (arraste com o botão esquerdo).
    void selectWindow(QPointF from, QPointF to, bool additive);
    bool confirm();                                                // Enter
    void cancel();                                                 // Esc

    Show show() const { return show_; }
    double level() const { return level_; }
    void setShow(Show show, double level = 0);
    bool visibleNode(int id) const;
    bool visibleElement(int id) const;
    // Pilares que atravessam a cota da planta: onde desenhar o quadrado.
    QList<std::pair<int, model::Point3>> columnMarks() const;

    void setPreset(view::Preset preset);
    bool showLoads() const { return showLoads_; }
    void setShowLoads(bool on);
    void fit();
    // Enquadra estes pontos, sem chegar perto demais: o entorno continua à vista.
    void focusOn(const std::vector<model::Point3>& points);
    void zoom(double factor);
    void reset();  // projeto novo ou aberto
    QPointF screenOf(model::Point3 p) const { return camera_.toScreen(p); }
    // Face alinhada de cada pilar, enquanto a janela dos pilares está aberta: a de agora, cheia, e a
    // sugerida, tracejada, quando não é a mesma. Lados em planta, de −1 a 1.
    struct FaceMark {
        double x = 0, y = 0, z0 = 0, z1 = 0;
        double halfX = 0, halfY = 0;
        std::array<int, 2> now{}, advised{};
        bool doubt = false, chosen = false;
    };
    void setFaceMarks(std::vector<FaceMark> marks);
    const std::vector<FaceMark>& faceMarks() const { return faceMarks_; }

signals:
    void stateChanged();
    void typed(const QString& text);  // digitação sobre o desenho vai para um campo
    void confirmRequested();
    void cursorMoved(double x, double y, double z);
    void diagramsChanged();
    void pasteTyped(const QString& text);  // número digitado durante a colagem

protected:
    void changeEvent(QEvent* event) override;
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void keyPressEvent(QKeyEvent*) override;

private:
    model::Point3 reference() const;  // base das coordenadas relativas
    view::Locks absoluteLocks() const;
    view::Placed placeAt(QPointF screen) const;
    model::Point3 through() const;
    void act(model::Point3 at);
    void addCorner(model::Point3 at);  // ferramenta de laje
    void closeSlab();
    bool drawing() const {
        return tool_ == Canvas::Tool::AddNode || tool_ == Canvas::Tool::AddElement || tool_ == Canvas::Tool::AddSlab;
    }
    bool inView(const model::Slab& slab) const;
    void click(QPointF screen, Qt::KeyboardModifiers modifiers);
    std::optional<int> nodeUnder(QPointF screen, double radius) const;
    std::optional<int> elementUnder(QPointF screen, double radius) const;
    void pointPaste(QPointF screen);
    void place(QPointF screen);  // ferramentas de apoio, rótula e carga
    bool loadTool() const;
    std::vector<model::Point3> visiblePoints() const;
    void changed();  // redesenha e atualiza os campos
    // A estrutura e os resultados ficam guardados numa imagem: mover o mouse só
    // redesenha o que o acompanha. redraw() descarta a imagem.
    void redraw();
    void moved();     // só a câmera mudou: o que foi preparado continua valendo
    void relooked();  // só a seleção mudou
    void drawScene(QPainter& p);
    // Prepara, uma vez, tudo o que não depende de onde se olha: cores, diagramas e volumes, no espaço. Girar só
    // projeta e pinta.
    void bake();
    void bakeCurves();
    void bakeDeformed();
    bool fast(const QPainter& p) const;
    void bakeSolids();
    std::uint32_t solidColour(const view::SolidItem& item) const;
    void stamp(QPainter& p, view::Raster& raster) const;  // passa a imagem pronta para o desenho
    void drawScenery(view::Raster& raster) const;         // quadro em movimento: lajes e barras
    void prepareDiagrams() const;  // escalas e eixos usados por todos os diagramas
    void releaseTyped();
    void follow(model::Point3 at);
    view::SnapView snapView() const;
    // Um ponto de barra. anywhere: em qualquer lugar dela, mesmo com esse encaixe desligado (cargas).
    std::optional<view::Placed> onBar(QPointF screen, const view::Locks& locks, bool anywhere = false) const;
    std::optional<view::Placed> onObject(QPointF screen, const view::Locks& locks) const;  // nó ou barra
    void settle(view::Placed& at, const view::Locks& locks) const;  // alinhamento e grade
    view::Placed aimAt(QPointF screen) const;

    void drawGrid(QPainter& p) const;
    void drawUnderlays(QPainter& p) const;
    void drawFaceMarks(QPainter& p) const;
    std::vector<FaceMark> faceMarks_;
    std::optional<view::Placed> onPlan(QPointF screen, double level) const;
    Pick pick_;
    double pickLevel_ = 0;
    void drawSlabs(QPainter& p) const;
    void drawFootings(QPainter& p) const;
    void drawSolids(QPainter& p) const;
    // O que está sob o ponto, entre as peças desenhadas com volume.
    const view::SolidItem* solidUnder(QPointF screen) const { return solidImage_.empty() ? nullptr : solidImage_.at(screen); }
    // Com volume, a bolinha do nó só aparece quando serve para algo.
    bool nodeDrawn(int id) const;
    struct BarLook {
        QColor colour;
        double width = 3;
        bool plain = true;  // sem cor de resultado, aviso ou seleção
    };
    const BarLook& lookOf(int element) const;
    BarLook computeLook(int element) const;
    std::optional<QColor> warningColour(int element) const;
    void drawWorks(QPainter& p) const;   // muros, reservatórios e consolos
    void drawStairs(QPainter& p) const;  // escadas e poços de elevador
    bool inView(int node) const;  // no plano ou trecho mostrado, sem contar os grupos
    // Laje ou sapata sob o clique: só quando não há mais nada ali.
    bool pickPanel(QPointF screen, bool additive);
    struct Panel {
        int id = 0;
        QPainterPath area;
        double depth = 0;
    };
    mutable std::vector<Panel> slabAreas_, footingAreas_, stairAreas_, workAreas_;
    void drawStructure(QPainter& p) const;
    void drawColumnMarks(QPainter& p) const;
    // quick: em movimento, só as setas, sem textos.
    void drawLoads(QPainter& p, view::Raster* quick = nullptr) const;
    void drawAxes(QPainter& p) const;
    void drawCursor(QPainter& p) const;
    void drawSupports(QPainter& p) const;
    void drawResults(QPainter& p, view::Raster* quick = nullptr) const;  // deformada
    void drawShape(QPainter& p) const;      // modo de flambagem ou de vibração
    void drawReactions(QPainter& p, view::Raster* quick = nullptr) const;
    void drawDiagrams(QPainter& p) const;      // as formas, atrás da estrutura
    void drawCurves(view::Raster& raster) const;
    void drawDiagramValues(QPainter& p) const;
    void drawLabels(QPainter& p) const;
    void drawLegend(QPainter& p) const;
    void reserveLegend(QPainter& p) const;  // nenhum rótulo sobre a legenda
    std::vector<std::pair<QColor, QString>> legend() const;
    void drawReadout(QPainter& p) const;
    // Deslocamento na tela de um valor de esforço, a partir do eixo da barra.
    QPointF diagramOffset(int element, int effort, double value) const;
    std::vector<solver::Member3d> shownMembers() const;
    double diagramLength(int effort) const;  // metros por unidade de esforço
    // Escreve perto do ponto, onde não cubra outro texto; sem lugar, devolve falso
    // (salvo "always"). "used" recebe a caixa escolhida ou a preferida.
    bool label(QPainter& p, QPointF anchor, const QString& text, bool always, QRectF* used = nullptr) const;
    // Escala de cores pela solicitação (flexão, cortante, normal e torção).
    struct ColorScale {
        solver::Intensity intensity;
        solver::Stressor what;
        double largest = 0;
    };
    void prepareColors();
    solver::Stressor barStressor() const;
    double shareAt(solver::Stressor what, const solver::Piece3d& piece, double s) const;
    void drawAlerts(QPainter& p) const;
    // Viga detalhada: a cor passa a ser o aproveitamento (atuante/permitido).
    const concrete::Design* designOf(int element, double* offset = nullptr) const;
    // Aproveitamento do pilar detalhado nesta barra; -1 sem detalhamento calculado.
    double columnUse(int element) const;
    void drawColourKey(QPainter& p, double y) const;
    void drawTarget(QPainter& p) const;

    Document* document_;
    std::optional<QPointF> windowFrom_;  // início de uma possível janela de seleção
    bool windowing_ = false;
    mutable QList<std::pair<int, QRectF>> supportAreas_;  // refeitas a cada desenho
    view::Camera3D camera_;
    Canvas::Tool tool_ = Canvas::Tool::Select;
    std::array<std::optional<double>, kFields> locks_;
    std::array<bool, kFields> once_{};
    bool automaticZ_ = true;  // o Z = 0 inicial, que o usuário não digitou
    bool relative_ = false;
    std::optional<model::Point3> start_, last_;
    std::vector<model::Point3> path_;  // cantos da laje em desenho
    Show show_ = Show::All;
    double level_ = 0;
    QSet<int> isolatedNodes_, isolatedElements_;
    QTimer* settle_ = nullptr;  // corre enquanto a roda do mouse gira
    std::optional<QPointF> cursor_, pan_, orbit_;
    QPointF pressed_;
    bool fitted_ = true;
    bool hovering_ = false;
    bool showLoads_ = true;
    bool showReactions_ = true, showDeformed_ = false, skeleton_ = false;
    const Canvas* options_ = nullptr;
    mutable QList<std::pair<int, QRectF>> loadAreas_;  // refeitas a cada desenho
    mutable QList<QRectF> written_;                    // textos já no desenho
    struct Label {
        QPointF anchor;
        QRectF box;
        QString text;
        QColor color;
    };
    mutable std::vector<Label> queued_;
    bool vacant(const QRectF& box) const;
    mutable std::unordered_map<int, std::vector<int>> near_;  // posições em written_, por quadrado da tela
    mutable qsizetype placed_ = 0;
    mutable QHash<QString, QRectF> textSizes_;
    mutable QFont textFont_;
    mutable QStringList labels_, readout_;
    mutable int hidden_ = 0;
    unsigned diagrams_ = 0;
    double diagramFactor_ = 1;
    bool stressColors_ = true;
    bool showValues_ = true, showAlerts_ = true;
    unsigned solids_ = 0;
    mutable view::SolidImage solidImage_;
    mutable std::set<int> solidBars_;  // desenhadas com volume no último desenho
    std::vector<solver::Piece3d> shape_;
    QString title_;
    QTimer* animation_ = nullptr;
    double phase_ = 0;
    QPixmap scene_;
    bool sceneStale_ = true;
    int renders_ = 0;
    mutable std::array<double, 6> lengths_{};  // metros por unidade de cada esforço
    mutable std::map<int, std::array<model::Point3, 2>> axes_;  // eixos y e z de cada barra
    // O que bake() deixa pronto.
    struct Curve {
        model::Point3 start, step;  // eixo da barra: começo do trecho e 1/16 dele
        model::Point3 way, bar;     // eixo em que o valor aparece; a barra inteira, para o rebatimento
        std::array<double, 17> reach{};  // metros no espaço, com sinal
        struct Run {
            int from = 0, to = 16;
            std::uint32_t colour = 0;
        };
        std::vector<Run> runs;
        std::uint32_t ink = 0;
        bool dash = false;
        void place(const view::Camera3D& camera, QPointF (&base)[17], QPointF (&tip)[17]) const;
    };
    struct SlabInk {
        int id = 0;
        std::vector<std::vector<model::Point3>> loops;  // o contorno e as aberturas
        model::Point3 middle;
        slabs::Rect widest;
        std::array<bool, 4> sides{};
        double z = 0;
        bool bad = false;
    };
    struct Bake {
        std::vector<Curve> curves;
        std::vector<SlabInk> slabs;
        std::vector<view::Solid> solids;
        std::vector<int> nodes;  // com a bolinha desenhada
        std::vector<solver::Member3d> members;
        std::unordered_map<int, QColor> warnings;
        std::unordered_map<int, BarLook> looks;
        double deformed = 0;
        std::vector<std::array<model::Point3, 17>> moved;  // a deformada, já ampliada
    };
    Bake bake_;
    bool dataStale_ = true, looksStale_ = true;
    int bakes_ = 0;
    double motion_ = 1;  // resolução dos quadros em movimento: cai se o computador não acompanha
    mutable view::Raster raster_;
    std::vector<ColorScale> colors_;
    std::map<int, double> barShares_;
};
}
