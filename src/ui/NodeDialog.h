#pragma once
#include "core/concrete/Node.h"
#include "core/drawing/Drawing.h"

#include <QDialog>
#include <QStringList>
#include <QWidget>
#include <functional>

class QComboBox;
class QTabWidget;

namespace viga::ui {
// Um desenho técnico na tela, enquadrado; a roda do mouse amplia.
class DrawingView : public QWidget {
    Q_OBJECT
public:
    explicit DrawingView(QWidget* parent = nullptr);
    void setDrawing(drawing::Drawing drawing);
    const drawing::Drawing& shown() const { return drawing_; }

protected:
    void paintEvent(QPaintEvent*) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;

private:
    drawing::Drawing drawing_;
    double zoom_ = 1;
    QPointF pan_, last_;
};

// As barras de um nó no espaço. Arrastar gira; a roda amplia; o botão direito move.
class CageView : public QWidget {
    Q_OBJECT
public:
    explicit CageView(QWidget* parent = nullptr);
    void setCage(concrete::NodeCage cage);
    const concrete::NodeCage& shown() const { return cage_; }
    void setStirrups(bool on);

protected:
    void paintEvent(QPaintEvent*) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;

private:
    concrete::NodeCage cage_;
    double turn_ = 0.65, tilt_ = 0.45, zoom_ = 1, size_ = 1;
    std::array<double, 3> centre_{};
    bool stirrups_ = true;
    QPointF pan_, last_;
};

// Ligações de uma peça: uma lista e o desenho da escolhida.
class NodeDialog : public QDialog {
    Q_OBJECT
public:
    NodeDialog(const QString& title, const QStringList& names, std::function<drawing::Drawing(int)> draw, QWidget* parent = nullptr);
    DrawingView* view() const { return view_; }
    // Acrescenta a aba com as barras no espaço.
    void setCages(std::function<concrete::NodeCage(int)> cage);

private:
    QComboBox* list_;
    DrawingView* view_;
    QTabWidget* tabs_;
};
}
