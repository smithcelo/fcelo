#pragma once
#include "core/drawing/Drawing.h"

#include <QDialog>
#include <QStringList>
#include <QWidget>
#include <functional>

class QComboBox;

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

// Ligações de uma peça: uma lista e o desenho da escolhida.
class NodeDialog : public QDialog {
    Q_OBJECT
public:
    NodeDialog(const QString& title, const QStringList& names, std::function<drawing::Drawing(int)> draw, QWidget* parent = nullptr);
    DrawingView* view() const { return view_; }

private:
    QComboBox* list_;
    DrawingView* view_;
};
}
