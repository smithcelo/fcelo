#pragma once
#include "core/drawing/Drawing.h"
#include "core/foundations/FootingDesign.h"
#include "ui/Document.h"

#include <QDialog>
#include <QSet>
#include <QWidget>
#include <optional>

class QCheckBox;
class QComboBox;
class QFormLayout;
class QPushButton;
class QTabWidget;
class QLabel;
class QLineEdit;
class QTableWidget;
class QTextEdit;

namespace viga::ui {
class BeamElevation;
class DrawingView;
// Planta com as tensões no solo e as barras, e corte com as medidas.
class FootingDrawing : public QWidget {
    Q_OBJECT
public:
    explicit FootingDrawing(QWidget* parent = nullptr);
    void show(const model::StructuralModel& m, const model::Footing& footing, const foundations::FootingDesign& design);
    void clear();

protected:
    void paintEvent(QPaintEvent*) override;

private:
    void drawPlan(QPainter& p, const QRectF& area) const;
    void drawSection(QPainter& p, const QRectF& area) const;
    // Divisa, associada e bloco sobre estacas.
    void drawLayout(QPainter& p, const QRectF& area) const;
    void drawAlong(QPainter& p, const QRectF& area) const;
    // Sapata corrida: tensão e recalque ao longo dela. Radier: mapa de tensões ou de recalques.
    void drawProfile(QPainter& p, const QRectF& area) const;
    void drawMap(QPainter& p, const QRectF& area, bool pressure) const;
    foundations::Layout layout_;
    std::optional<model::Footing> footing_;
    foundations::FootingDesign design_;
};

// Criar, dimensionar, alterar e excluir sapatas. Toda alteração vale no projeto na
// hora (Ctrl+Z desfaz).
class FootingDialog : public QDialog {
    Q_OBJECT
public:
    explicit FootingDialog(Document* document, QWidget* parent = nullptr);
    int current() const { return current_; }
    QSet<int> marked() const;
    void select(int id);

private:
    bool readForm(model::Footing& footing, bool sizes);
    void showKind();  // só os campos do tipo escolhido
    model::FootingKind kind() const;
    void loadForm(const model::Footing& footing);
    void refresh();
    void showCurrent();

    Document* document_;
    QSet<int> nodes_;  // apoios selecionados ao abrir
    int current_ = 0;
    bool filling_ = false;
    QComboBox *material_, *phi_, *kind_, *limitSide_, *way_, *column_, *other_, *piles_, *sheet_;
    QCheckBox *sloped_, *atLimit_, *turned_;
    QLineEdit *gap_, *added_, *pile_, *pileLoad_, *spacing_, *margin_, *beamWidth_, *beamHeight_;
    QFormLayout *form_, *sizes_;
    QPushButton* create_;
    QTabWidget* drawings_;
    BeamElevation* girder_;
    DrawingView* steel_;                    // armadura do radier e da sapata corrida
    std::vector<drawing::Drawing> sheets_;
    QLineEdit *soil_, *depth_, *friction_, *backfill_, *cover_, *subgrade_, *a_, *b_, *h_;
    QLabel* soilOff_;
    void syncSoil();
    QTableWidget* table_;
    FootingDrawing* drawing_;
    QTextEdit* report_;
    QLabel* status_;
};
}
