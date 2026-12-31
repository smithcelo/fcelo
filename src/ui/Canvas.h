#pragma once
#include "core/results/Intensity.h"
#include "visualization/Diagram.h"
#include "ui/Document.h"
#include "visualization/Camera.h"
#include "visualization/Coordinates.h"

#include <QWidget>
#include <optional>
#include <vector>

namespace viga::ui {
// Área de desenho: converte cliques em operações do documento.
class Canvas : public QWidget {
    Q_OBJECT
public:
    enum class Tool { Select, AddNode, AddElement, AddSupport, AddHinge, AddForce, AddMoment, AddDistributed, AddSlab };

    explicit Canvas(Document* document, QWidget* parent = nullptr);

    const view::Camera& camera() const { return camera_; }
    Tool tool() const { return tool_; }
    void setTool(Tool tool);
    // Vista: estrutura (editável), DEC ou DMF (somente leitura).
    Plot plot() const { return plot_; }
    void setPlot(Plot plot);
    void setDiagramScale(double scale);
    void setBucklingMode(int mode);
    // Setas e valores das reações na vista da estrutura.
    bool showReactions() const { return showReactions_; }
    void setShowReactions(bool show);
    // Números sobre os diagramas e marcas do que não passou.
    bool showValues() const { return showValues_; }
    void setShowValues(bool show) {
        showValues_ = show;
        update();
    }
    bool showAlerts() const { return showAlerts_; }
    void setShowAlerts(bool show) {
        showAlerts_ = show;
        update();
    }
    // Só barras, nós e apoios: nada de cargas, reações ou avisos.
    bool skeleton() const { return skeleton_; }
    void setSkeleton(bool on) {
        skeleton_ = on;
        update();
    }
    // Desenha em outro lugar, na resolução dele (figuras do memorial).
    void paintScene(QPainter& p);
    // Avisos, cada tipo com sua cor: flambagem, tensão e flecha.
    enum class Alert { Buckling, Stress, Deflection };
    static QColor alertColor(Alert type);
    QString alertBanner(Alert type) const;  // frase da faixa; vazia sem aviso
    struct AlertBox {
        Alert type;
        QStringList lines;  // "máximo permitido" e "atuante"
        QRectF box;         // na tela
        QPointF anchor;     // ponto da barra a que a caixa se refere
        QString bar;        // "E3", ou "E3–E4" num vão de vários elementos
    };
    QList<AlertBox> alertBoxes() const;
    // Textos "atuante / permitido" das vigas detalhadas, nos diagramas DEC e DMF.
    struct Capacity {
        QString text;
        QPointF at;       // centro do texto
        double ratio = 0;
    };
    QList<Capacity> capacityLabels() const;
    // Situação de cada barra na vista de detalhamento ("V1 · 87%", "sem detalhamento").
    QList<std::pair<QString, QPointF>> detailLabels() const;
    DiagramLayout diagram() const;
    void zoom(double factor);
    // Opções das ferramentas, definidas pela barra.
    model::Support supportType = model::kPinned;
    std::optional<double> loadValue;  // SI, com sinal; vazio se o campo é inválido
    std::optional<double> loadValueEnd;  // distribuída: intensidade no fim
    model::LoadDirection loadDirection = model::LoadDirection::Y;
    model::MomentAxis loadAxis = model::MomentAxis::Front;
    model::Action loadAction = model::Action::Permanent;
    // Área clicável da carga na tela (usada nos testes).
    QRectF loadArea(int id) const;
    void fitToModel();
    // Escala de cores pela solicitação nas barras ainda sem detalhamento.
    // Maior solicitação de cada barra em relação à maior da estrutura (0 a 1),
    // como colorida no diagrama mostrado. Vazio fora de DEC, DMF e DEN.
    std::map<int, double> stressShares() const;
    static QColor stressColor(double share);
    static QString stressLegend(const solver::Intensity& intensity, solver::Stressor what, double largest);
    // Seleção por janela entre dois pontos da tela (arraste com o botão esquerdo).
    void selectWindow(QPointF from, QPointF to, bool additive);
    // Rótulos desenhados (N1, E1...) e sua posição na tela.
    QList<std::pair<QString, QPointF>> labels() const;

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    bool event(QEvent* event) override;

signals:
    void cursorMoved(double x, double y);
    void pasteTyped(const QString& text);  // número digitado durante a colagem

private:
    model::Point gridPoint(QPointF screen) const;  // posição livre, com snap
    view::SnapView snapView() const;
    // O que o cursor pega: nó, ponto exato de uma barra, ou a posição livre, alinhada ou na grade.
    view::Placed snapped(QPointF screen, const std::optional<model::Point3>& from = {}) const;
    void drawCursor(QPainter& p) const;
    void drawAxes(QPainter& p) const;
    model::Point placement(QPointF screen) const;  // nó próximo, sobre a barra ou na grade
    QRectF footingArea(const model::Footing& footing) const;
    QPointF nodeOnScreen(int node) const;
    std::optional<int> nodeUnder(QPointF screen, double radius = 8) const;  // só o que está à vista
    std::optional<int> elementUnder(QPointF screen, double radius = 6) const;
    bool detailShown(const std::vector<int>& elements) const;
    void drawAlerts(QPainter& p) const;
    void drawCapacity(QPainter& p, double pixels) const;
    void drawCapacityText(QPainter& p) const;
    void drawDetailStatus(QPainter& p) const;
    QColor detailColor(int element) const;
    std::vector<Alert> alertsOf(int element) const;

    void pointPaste(QPointF screen);
    void drawStress(QPainter& p, double pixels) const;
    double largestStress(const solver::Intensity& intensity) const;
    bool stressStyled(int element) const;  // recebe a cor relativa (e não a do detalhamento)

    Document* document_;
    std::optional<QPointF> windowFrom_;  // início de uma possível janela de seleção
    bool windowing_ = false;
    std::optional<model::Point> first_;  // início da carga distribuída
    view::Camera camera_;
    Tool tool_ = Tool::Select;
    Plot plot_ = Plot::Structure;
    double diagramScale_ = 1;
    int bucklingMode_ = 0;
    bool showReactions_ = true, skeleton_ = false;
    bool showValues_ = true, showAlerts_ = true;
    bool fitted_ = false;  // vista enquadrada e não mexida: acompanha o tamanho da área
    std::optional<int> firstNode_;      // criação de elemento
    std::optional<model::Point3> firstPoint_;  // idem, começando num ponto de outra barra
    std::optional<QPointF> panFrom_;    // arraste da vista
    std::optional<QPointF> cursor_;
};
}
