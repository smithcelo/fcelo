#include "ui/FrameDialog.h"

#include "core/units/Number.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QVBoxLayout>

namespace viga::ui {

std::optional<std::vector<double>> FrameDialog::parseList(const QString& text) {
    std::vector<double> out;
    for (const QString& item : text.split(';', Qt::SkipEmptyParts)) {
        const QStringList parts = item.trimmed().split(QRegularExpression("\\s*[x×]\\s*"));
        if (parts.size() > 2) return std::nullopt;
        int times = 1;
        if (parts.size() == 2) {
            bool ok = false;
            times = parts.first().toInt(&ok);
            if (!ok || times < 1 || times > 100) return std::nullopt;
        }
        const auto value = units::parseDecimal(parts.last().trimmed().toStdString());
        if (!value) return std::nullopt;
        out.insert(out.end(), times, *value);
        if (out.size() > 100) return std::nullopt;
    }
    if (out.empty()) return std::nullopt;
    return out;
}

FrameDialog::FrameDialog(Document* document, QWidget* parent) : QDialog(parent), document_(document) {
    setWindowTitle(tr("Gerar pórtico"));
    auto* layout = new QVBoxLayout(this);
    auto* hint = new QLabel(tr("Separe as medidas com ponto e vírgula, da esquerda para a direita e de baixo "
                               "para cima. \"3x5\" vale três medidas de 5 m."));
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto* form = new QFormLayout;
    layout->addLayout(form);

    const auto field = [](const char* name, const QString& text) {
        auto* edit = new QLineEdit(text);
        edit->setObjectName(name);
        return edit;
    };
    spans_ = field("frameSpans", "2x5");
    heights_ = field("frameHeights", "2x3");
    beamLoad_ = field("frameBeamLoad", "20");
    floorForce_ = field("frameFloorForce", "10");

    base_ = new QComboBox;
    base_->setObjectName("frameBase");
    base_->addItem(tr("Engastada"), 0);
    base_->addItem(tr("Articulada"), 1);

    const auto list = [](const char* name, const auto& library) {
        auto* box = new QComboBox;
        box->setObjectName(name);
        for (const auto& [id, item] : library) box->addItem(QString::fromStdString(item.name), id);
        box->addItem(QObject::tr("Definir depois"), 0);
        return box;
    };
    const auto& model = document_->model();
    material_ = list("frameMaterial", model.materials());
    column_ = list("frameColumn", model.sections());
    beam_ = list("frameBeam", model.sections());

    form->addRow(tr("Vãos (m)"), spans_);
    form->addRow(tr("Alturas dos pavimentos (m)"), heights_);
    form->addRow(tr("Base dos pilares"), base_);
    form->addRow(tr("Material"), material_);
    form->addRow(tr("Seção dos pilares"), column_);
    form->addRow(tr("Seção das vigas"), beam_);
    form->addRow(tr("Carga nas vigas, para baixo (kN/m)"), beamLoad_);
    form->addRow(tr("Força lateral por pavimento, para a direita (kN)"), floorForce_);

    error_ = new QLabel;
    error_->setObjectName("frameError");
    error_->setStyleSheet("color: #b02020");
    error_->setWordWrap(true);
    layout->addWidget(error_);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Gerar"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("Cancelar"));
    connect(buttons, &QDialogButtonBox::accepted, this, &FrameDialog::generate);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
    resize(470, sizeHint().height());
}

void FrameDialog::generate() {
    const auto spans = parseList(spans_->text()), heights = parseList(heights_->text());
    const auto number = [](const QLineEdit* edit) {
        return edit->text().trimmed().isEmpty() ? std::optional<double>(0)
                                                : units::parseDecimal(edit->text().toStdString());
    };
    const auto load = number(beamLoad_), force = number(floorForce_);
    if (!spans || !heights) {
        error_->setText(tr("Confira os vãos e as alturas: use números separados por ponto e vírgula."));
        return;
    }
    if (!load || !force) {
        error_->setText(tr("Confira os valores das cargas."));
        return;
    }
    model::FrameSpec spec;
    spec.spans = *spans;
    spec.heights = *heights;
    spec.base = base_->currentData().toInt() ? model::kPinned : model::kFixed;
    spec.material = material_->currentData().toInt();
    spec.columnSection = column_->currentData().toInt();
    spec.beamSection = beam_->currentData().toInt();
    spec.beamLoad = units::fromKilo(*load);
    spec.floorForce = units::fromKilo(*force);
    // A recusa do modelo aparece aqui, sem fechar a janela.
    auto trial = document_->model();
    if (const auto why = model::buildFrame(trial, spec)) {
        error_->setText(QString::fromStdString(*why));
        return;
    }
    if (!document_->generateFrame(spec)) return;
    accept();
    emit generated();
}
}
