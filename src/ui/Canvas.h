#pragma once
#include "ui/Document.h"
#include "visualization/Camera.h"

#include <QWidget>
#include <optional>

namespace viga::ui {
// Área de desenho: converte cliques em operações do documento.
class Canvas : public QWidget {
    Q_OBJECT
public:
    enum class Tool { Select, AddNode, AddElement };

    explicit Canvas(Document* document, QWidget* parent = nullptr);

    const view::Camera& camera() const { return camera_; }
    Tool tool() const { return tool_; }
    void setTool(Tool tool);
    void zoom(double factor);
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
    void cursorMoved(double x);

private:
    Document* document_;
    view::Camera camera_;
    Tool tool_ = Tool::Select;
    std::optional<int> firstNode_;      // criação de elemento
    std::optional<QPointF> panFrom_;    // arraste da vista
    std::optional<QPointF> cursor_;
};
}
