#include "ui/GroundBeamDialog.h"

#include "core/units/Number.h"
#include "ui/PresetItems.h"

#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace viga::ui {
GroundBeamDialog::GroundBeamDialog(Document* document, QWidget* parent)
    : QDialog(parent), document_(document), nodes_(document->selectedNodes() + document->selectedSupports()) {
    setObjectName("groundBeamDialog");
    setWindowTitle(tr("Vigas baldrame"));
    const auto& m = document->model();
    nodes_.removeIf([&](int id) { return !m.supports().count(id); });
    const auto spans = foundations::groundSpans(m, {nodes_.begin(), nodes_.end()});
    auto* intro = new QLabel(tr("Liga cada fundação à vizinha alinhada em X e em Y, no nível dos apoios. %1")
                                 .arg(spans.empty() ? tr("Não há vão livre para ligar.") : tr("Vãos sem viga: %1.").arg(spans.size())));
    intro->setWordWrap(true);
    auto* form = new QFormLayout;
    material_ = new QComboBox;
    material_->setObjectName("groundMaterial");
    addConcretes(material_, m);
    form->addRow(tr("Concreto"), material_);
    const auto field = [&](QLineEdit*& edit, const char* name, const QString& label, const char* value, const QString& tip = {}) {
        edit = new QLineEdit(value);
        edit->setObjectName(name);
        edit->setMaximumWidth(80);
        edit->setToolTip(tip);
        form->addRow(label, edit);
    };
    field(width_, "groundWidth", tr("Largura (cm)"), "20");
    field(height_, "groundHeight", tr("Altura (cm)"), "40");
    field(cover_, "groundCover", tr("Cobrimento (cm)"), "4", tr("Contra o solo, 4 cm ou mais; confira a classe de agressividade."));
    field(wallHeight_, "groundWallHeight", tr("Parede em cima: altura (m)"), "0", tr("0 = sem parede."));
    field(thickness_, "groundWallThickness", tr("Parede: espessura (cm)"), "15");
    field(weight_, "groundWallWeight", tr("Parede: peso (kN/m³)"), "13", tr("Com revestimento. Bloco cerâmico furado: 13. Bloco de concreto: 14. Tijolo maciço: 18."));
    auto* note = new QLabel(tr("Entram como barras comuns: levam a parede e o peso próprio até as fundações, já saem detalhadas e travam "
                               "umas nas outras contra o deslizamento. Com o apoio engastado, o momento do pilar continua indo para a "
                               "fundação; para a baldrame receber esse momento, solte o giro do apoio."));
    note->setWordWrap(true);
    status_ = new QLabel;
    status_->setObjectName("groundStatus");
    status_->setWordWrap(true);
    auto* make = new QPushButton(tr("Criar vigas"));
    make->setObjectName("groundCreate");
    make->setEnabled(!spans.empty());
    auto* close = new QPushButton(tr("Fechar"));
    connect(make, &QPushButton::clicked, this, [this] { create(); });
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    buttons->addWidget(make);
    buttons->addWidget(close);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(intro);
    layout->addLayout(form);
    layout->addWidget(note);
    layout->addWidget(status_);
    layout->addLayout(buttons);
    resize(440, sizeHint().height());
}

void GroundBeamDialog::create() {
    double v[6] = {};
    int i = 0;
    for (auto* edit : {width_, height_, cover_, wallHeight_, thickness_, weight_}) {
        const auto value = units::parseDecimal(edit->text().toStdString());
        if (!value || *value < 0) {
            status_->setText(tr("\"%1\" não é um valor válido.").arg(edit->text()));
            return;
        }
        v[i++] = *value;
    }
    if (material_->currentIndex() < 0 || v[0] < 12 || v[1] < 20) {
        status_->setText(tr("Escolha o concreto, uma largura de 12 cm ou mais e uma altura de 20 cm ou mais."));
        return;
    }
    const double wall = v[3] * v[4] / 100 * v[5] * 1000;
    if (document_->createGroundBeams(v[0] / 100, v[1] / 100, material_->currentData().toInt(), wall, v[2] / 100, nodes_)) accept();
    else status_->setText(tr("Nenhuma viga criada: veja o motivo na aba Mensagens."));
}
}
