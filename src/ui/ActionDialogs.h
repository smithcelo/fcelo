#pragma once
#include "ui/Document.h"

#include <QDialog>
#include <functional>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QFormLayout;
class QLineEdit;
class QTableWidget;
class QTextEdit;

namespace viga::ui {

// Testa se a torção é só de compatibilidade e, se for, oferece reduzir a rigidez a 15% ou
// desprezar a torção, e recalcula. Se alguma viga depender da torção para o equilíbrio, avisa quais e não reduz.
void offerTorsionReduction(Document* document, QWidget* parent, std::function<void()> done = {});

// Lista das naturezas de carga; as do vento em Y só no 3D.
void fillActions(QComboBox* box, bool spatial);

// Coeficientes das combinações e a lista das que o projeto pede.
class CombinationDialog : public QDialog {
    Q_OBJECT
public:
    explicit CombinationDialog(Document* document, QWidget* parent = nullptr);

private:
    std::optional<solver::CombinationOptions> read(QString* problem) const;
    void refresh();
    void chooseUse(int index);
    void apply();

    Document* document_;
    QCheckBox* enabled_;
    QCheckBox* alternate_;
    std::vector<solver::Pattern> patterns_;
    QComboBox* use_;
    std::vector<std::pair<QLineEdit*, double solver::CombinationOptions::*>> fields_;
    QTableWidget* table_;
    QLabel* error_;
    std::array<bool, model::kActions> present_{};
};

// Vento pela NBR 6123: dados, forças por nível e criação das cargas.
class WindDialog : public QDialog {
    Q_OBJECT
public:
    explicit WindDialog(Document* document, QWidget* parent = nullptr);

private:
    std::optional<actions::WindSettings> read(QString* problem) const;
    void refresh();
    void apply();

    Document* document_;
    QLineEdit *v0_, *s1_, *dragX_, *dragY_, *influence_ = nullptr, *facade_ = nullptr;
    QComboBox *category_, *s3_;
    QComboBox *building_, *openings_, *face_;  // galpão: tipo, aberturas e a face da dominante
    QLineEdit *ratio_, *insideHigh_, *insideLow_;
    QLineEdit* below_;
    QCheckBox* peaks_;
    QFormLayout* form_;
    std::array<QCheckBox*, 4> directions_{};
    QTextEdit* report_;
    QLabel* status_;
};

// Peso das paredes sobre as vigas selecionadas.
class WallDialog : public QDialog {
    Q_OBJECT
public:
    WallDialog(Document* document, QSet<int> beams, QWidget* parent = nullptr);

private:
    std::optional<actions::WallSettings> read(QString* problem) const;
    void refresh();

    Document* document_;
    QSet<int> beams_;
    QComboBox *masonry_, *finish_;
    QLineEdit *weight_, *height_, *openings_;
    QLabel* status_;
};
}
