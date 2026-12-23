#pragma once
#include "core/foundations/FootingDesign.h"
#include "ui/Document.h"

#include <QDialog>
#include <QSet>
#include <QWidget>
#include <optional>

class QComboBox;
class QLabel;
class QLineEdit;
class QTableWidget;
class QTextEdit;

namespace viga::ui {
// Planta com as tensões no solo e as barras, e corte com as medidas.
class FootingDrawing : public QWidget {
    Q_OBJECT
public:
    explicit FootingDrawing(QWidget* parent = nullptr);
    void show(const model::Footing& footing, const foundations::FootingDesign& design);
    void clear();

protected:
    void paintEvent(QPaintEvent*) override;

private:
    void drawPlan(QPainter& p, const QRectF& area) const;
    void drawSection(QPainter& p, const QRectF& area) const;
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
    void loadForm(const model::Footing& footing);
    void refresh();
    void showCurrent();

    Document* document_;
    QSet<int> nodes_;  // apoios selecionados ao abrir
    int current_ = 0;
    bool filling_ = false;
    QComboBox *material_, *phi_;
    QLineEdit *soil_, *depth_, *friction_, *backfill_, *cover_, *subgrade_, *a_, *b_, *h_;
    QTableWidget* table_;
    FootingDrawing* drawing_;
    QTextEdit* report_;
    QLabel* status_;
};
}
