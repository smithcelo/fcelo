#pragma once
#include "visualization/Diagram.h"
#include "ui/Document.h"
#include "visualization/Camera.h"

#include <QWidget>
#include <optional>

namespace viga::ui {
// Área de desenho: converte cliques em operações do documento.
class Canvas : public QWidget {
    Q_OBJECT
public:
    enum class Tool { Select, AddNode, AddElement, AddSupport, AddHinge, AddForce, AddMoment, AddDistributed };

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
    // Aviso de carga acima da crítica: frase da faixa e texto junto às barras.
    QString overloadBanner() const;
    QList<std::pair<QString, QPointF>> overloadLabels() const;
    DiagramLayout diagram() const;
    void zoom(double factor);
    // Opções das ferramentas, definidas pela barra.
    model::Support supportType = model::kPinned;
    std::optional<double> loadValue;  // SI, com sinal; vazio se o campo é inválido
    std::optional<double> loadValueEnd;  // distribuída: intensidade no fim
    model::LoadDirection loadDirection = model::LoadDirection::Y;
    // Área clicável da carga na tela (usada nos testes).
    QRectF loadArea(int id) const;
    void fitToModel();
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

signals:
    void cursorMoved(double x, double y);

private:
    model::Point gridPoint(QPointF screen) const;  // posição livre, com snap
    model::Point placement(QPointF screen) const;  // nó próximo, sobre a barra ou na grade
    QPointF nodeOnScreen(int node) const;
    void drawOverload(QPainter& p) const;

    Document* document_;
    std::optional<model::Point> first_;  // início da carga distribuída
    view::Camera camera_;
    Tool tool_ = Tool::Select;
    Plot plot_ = Plot::Structure;
    double diagramScale_ = 1;
    int bucklingMode_ = 0;
    bool showReactions_ = true;
    std::optional<int> firstNode_;      // criação de elemento
    std::optional<QPointF> panFrom_;    // arraste da vista
    std::optional<QPointF> cursor_;
};
}
