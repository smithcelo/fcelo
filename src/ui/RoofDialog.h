#pragma once
#include "ui/RoofMaker.h"

#include <QDialog>
#include <optional>

class QCheckBox;
class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

namespace viga::ui {
class Document;

// A tesoura vista de frente e o telhado visto de cima, com as medidas gerais.
class RoofPreview : public QWidget {
public:
    explicit RoofPreview(QWidget* parent = nullptr);
    void show(const building::TrussRoofPlan& plan, bool valid);
    using QWidget::show;

protected:
    void paintEvent(QPaintEvent*) override;

private:
    building::TrussRoofPlan plan_;
    building::TrussRoofSketch sketch_;
    bool valid_ = false;
};

// Cobertura com tesouras: das medidas gerais à estrutura com vento, perfis e ligações, num passo só de desfazer.
class RoofDialog : public QDialog {
    Q_OBJECT
public:
    explicit RoofDialog(Document* document, QWidget* parent = nullptr);
    // Os campos de agora; vazio, com o motivo, se algum não servir.
    std::optional<RoofRequest> read(QString* problem = nullptr) const;
    const std::optional<RoofOutcome>& outcome() const { return outcome_; }

signals:
    void created();

private:
    void refresh();
    void build();

    Document* document_;
    QFormLayout* form_ = nullptr;
    QComboBox *shape_, *web_, *under_ = nullptr, *feet_ = nullptr, *gate_, *category_, *openings_;
    QLineEdit *span_, *bay_, *slope_, *end_, *level_, *columnB_, *columnH_, *eave_, *verge_, *girtGap_, *wall_, *gateWidth_, *gateHeight_, *soil_, *depth_, *dead_, *live_, *v0_, *x_, *y_;
    QSpinBox *bays_, *panels_, *gables_;
    QCheckBox *wind_, *stays_ = nullptr, *knees_, *joints_, *footings_, *cladding_;
    RoofPreview* preview_;
    QLabel* status_;
    QPushButton* make_ = nullptr;
    bool ownPanels_ = false, ownGables_ = false;  // o usuário mexeu nas divisões e nos pilares de oitão
    std::optional<RoofOutcome> outcome_;
};
}
