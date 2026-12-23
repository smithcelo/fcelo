#include "ui/AnalysisDialog.h"

#include "core/units/Number.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace viga::ui {

AnalysisDialog::AnalysisDialog(Document* document, QWidget* parent) : QDialog(parent), document_(document) {
    setWindowTitle(tr("Imperfeições e opções de análise"));
    const auto& options = document_->analysisOptions();
    auto* layout = new QVBoxLayout(this);
    auto* hint = new QLabel(tr("As imperfeições valem para as análises P-Delta e de grandes deslocamentos. "
                               "Campo vazio significa estrutura perfeita."));
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto* form = new QFormLayout;
    layout->addLayout(form);

    plumb_ = new QLineEdit;
    plumb_->setObjectName("plumbInverse");
    plumb_->setPlaceholderText(tr("ex.: 200 para 1/200"));
    if (options.plumb > 0) plumb_->setText(QString::fromStdString(units::formatDecimal(1 / options.plumb)));
    bow_ = new QLineEdit;
    bow_->setObjectName("bowAmplitude");
    bow_->setPlaceholderText(tr("maior afastamento, em mm"));
    if (options.bow > 0) bow_->setText(QString::fromStdString(units::formatDecimal(units::toMilli(options.bow))));
    steps_ = new QSpinBox;
    steps_->setObjectName("loadSteps");
    steps_->setRange(1, 1000);
    steps_->setValue(options.steps);

    plumbAxis_ = new QComboBox;
    plumbAxis_->setObjectName("plumbAxis");
    plumbAxis_->addItems({tr("X"), tr("Y")});
    plumbAxis_->setCurrentIndex(options.plumbAxis);
    plumbAxis_->setEnabled(document_->model().spatial());
    gammaF_ = new QLineEdit(QString::fromStdString(units::formatDecimal(options.gammaF)));
    gammaF_->setObjectName("gammaF");

    form->addRow(tr("Desaprumo global, 1 /"), plumb_);
    form->addRow(tr("Direção do desaprumo (3D)"), plumbAxis_);
    form->addRow(tr("Imperfeição com a forma do 1º modo (mm)"), bow_);
    form->addRow(tr("Incrementos de carga (grandes deslocamentos)"), steps_);
    form->addRow(tr("Coeficiente das cargas no γz"), gammaF_);

    physical_ = new QCheckBox(tr("Não linearidade física (NBR 6118): reduzir o EI do concreto"));
    physical_->setObjectName("physicalNonlinearity");
    physical_->setToolTip(tr("Aproximação do item 15.7.3: EI × 0,8 nos pilares e × 0,4 nas demais barras de "
                             "concreto, na análise toda."));
    physical_->setChecked(options.physicalNonlinearity);
    layout->addWidget(physical_);

    cantilever_ = new QCheckBox(tr("Flecha em balanço: usar o dobro do comprimento como vão (NBR 6118)"));
    cantilever_->setObjectName("cantileverDouble");
    cantilever_->setChecked(options.cantileverDouble);
    layout->addWidget(cantilever_);

    error_ = new QLabel;
    error_->setObjectName("analysisError");
    error_->setStyleSheet("color: #b02020");
    layout->addWidget(error_);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("Cancelar"));
    connect(buttons, &QDialogButtonBox::accepted, this, &AnalysisDialog::apply);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
    resize(470, sizeHint().height());
}

void AnalysisDialog::apply() {
    const auto number = [](const QLineEdit* edit) {
        return edit->text().trimmed().isEmpty() ? std::optional<double>(0)
                                                : units::parseDecimal(edit->text().toStdString());
    };
    const auto plumb = number(plumb_), bow = number(bow_);
    if (!plumb || (*plumb != 0 && *plumb < 10)) {
        error_->setText(tr("No desaprumo, informe um número a partir de 10 (1/10), ou deixe vazio."));
        return;
    }
    if (!bow || *bow < 0) {
        error_->setText(tr("A imperfeição em mm não pode ser negativa."));
        return;
    }
    const auto gammaF = units::parseDecimal(gammaF_->text().trimmed().toStdString());
    if (!gammaF || *gammaF < 1 || *gammaF > 3) {
        error_->setText(tr("No coeficiente do γz, informe um número de 1 a 3 (o usual é 1,4)."));
        return;
    }
    auto options = document_->analysisOptions();
    options.plumbAxis = plumbAxis_->currentIndex();
    options.physicalNonlinearity = physical_->isChecked();
    options.gammaF = *gammaF;
    options.plumb = *plumb > 0 ? 1 / *plumb : 0;
    options.bow = units::fromMilli(*bow);
    options.steps = steps_->value();
    options.cantileverDouble = cantilever_->isChecked();
    document_->setAnalysisOptions(options);
    accept();
}
}
