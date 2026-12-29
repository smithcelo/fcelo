#pragma once
#include "core/slabs/SlabDesign.h"
#include "ui/Document.h"

#include <QDialog>
#include <QPainterPath>
#include <QSet>
#include <QWidget>
#include <array>
#include <functional>
#include <map>
#include <optional>

class QCheckBox;
class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QTableWidget;
class QTextEdit;

namespace viga::ui {
// Planta de um piso com as lajes: situação ou mapa de flecha e momentos.
class SlabPlanDrawing : public QWidget {
    Q_OBJECT
public:
    enum class Quantity { Situation, Deflection, Mx, My, Mxy };
    explicit SlabPlanDrawing(QWidget* parent = nullptr);
    void show(const model::StructuralModel& model, const std::vector<slabs::SlabDesign>& floors, double level,
              Quantity quantity, const QSet<int>& marked);
    // Laje sob o ponto da tela; 0 fora delas.
    int slabAt(const QPointF& point) const;
    std::function<void(int)> picked;
    QList<int> shown() const;

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;

private:
    QPointF screenPoint(double x, double y) const;
    QRectF screenRect(const slabs::Rect& r) const;
    QPainterPath outline(const slabs::Region& region) const;

    std::vector<slabs::SlabDesign> floors_;  // só as do piso mostrado
    Quantity quantity_ = Quantity::Situation;
    QSet<int> marked_;
    std::map<int, std::array<bool, 4>> sides_;  // onde cada laje se apoia
    double x0_ = 0, x1_ = 1, y0_ = 0, y1_ = 1;
};

// Criar, alterar e excluir lajes, com o cálculo de cada uma. Toda alteração vale
// no projeto na hora (Ctrl+Z desfaz).
class SlabDialog : public QDialog {
    Q_OBJECT
public:
    explicit SlabDialog(Document* document, QWidget* parent = nullptr);
    int current() const { return current_; }
    QSet<int> marked() const;
    void select(int id);

private:
    std::optional<model::Slab> readForm();
    void loadForm(const model::Slab& slab);
    void showKind();  // só as linhas do tipo escolhido
    void refresh();
    void showCurrent();

    Document* document_;
    // Barras e nós selecionados ao abrir: onde "Criar" procura os vãos.
    QSet<int> elements_, nodes_;
    int current_ = 0;
    bool filling_ = false;
    QComboBox *material_, *psi_, *phi_, *quantity_;
    QLineEdit *thickness_, *finishes_, *live_, *cover_, *edge_, *beyond_;
    QCheckBox *irregular_, *mesh_, *edges_, *continuous_;
    QFormLayout* form_;
    // Só nas treliçadas e nervuradas.
    QComboBox *kind_, *bearing_, *preset_, *way_, *filler_, *truss_;
    QLineEdit *ribWidth_, *ribSpacing_, *topping_, *solid_, *camber_;
    QTableWidget* table_;
    SlabPlanDrawing* plan_;
    QTextEdit* report_;
    QLabel* status_;
};
}
