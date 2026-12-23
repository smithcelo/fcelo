#pragma once
#include "ui/Canvas3D.h"

#include <QWidget>
#include <array>
#include <utility>
#include <vector>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QSlider;

namespace viga::ui {
// Vista 3D completa: botões de vista, filtro por plano, desenho e barra de coordenadas.
class View3D : public QWidget {
    Q_OBJECT
public:
    explicit View3D(Document* document, QWidget* parent = nullptr);
    Canvas3D* canvas() { return canvas_; }
    void reset();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void refresh();
    bool commit(int field);
    void type(const QString& text);
    void chooseShow();
    void fillLevels();
    void applyLevel();

    Document* document_;
    Canvas3D* canvas_;
    std::array<QLineEdit*, Canvas3D::kFields> edits_{};
    std::array<QCheckBox*, Canvas3D::kFields> checks_{};
    QCheckBox* relative_ = nullptr;
    QComboBox* show_ = nullptr;
    QComboBox* level_ = nullptr;
    QWidget* coordinates_ = nullptr;
    std::vector<std::pair<unsigned, QCheckBox*>> diagramBoxes_;
    QCheckBox* deformed_ = nullptr;
    QSlider* scale_ = nullptr;
};
}
