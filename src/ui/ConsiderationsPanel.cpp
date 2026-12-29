#include "ui/ConsiderationsPanel.h"
#include "core/units/Number.h"
#include "ui/Document.h"

#include <QCheckBox>
#include <QComboBox>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <cmath>

namespace viga::ui {
namespace {
QLabel* note(const QString& text) {
    auto* label = new QLabel(text);
    label->setWordWrap(true);
    label->setStyleSheet("color:#5a6475; margin:0 0 6px 2px;");
    return label;
}
}

ConsiderationsPanel::ConsiderationsPanel(Document* document, Hooks hooks, QWidget* parent)
    : QWidget(parent), document_(document), hooks_(std::move(hooks)) {
    auto* all = new QVBoxLayout(this);
    all->addWidget(note(tr("O que o cálculo leva em conta neste projeto. Ao mudar, o que já estava calculado é "
                           "calculado de novo.")));
    QVBoxLayout* box = nullptr;
    const auto group = [&](const QString& title) {
        auto* frame = new QGroupBox(title);
        box = new QVBoxLayout(frame);
        box->setSpacing(2);
        all->addWidget(frame);
    };
    const auto check = [&](const char* name, const QString& text, const QString& why,
                           bool solver::Options::*field) {
        auto* c = new QCheckBox(text);
        c->setObjectName(name);
        box->addWidget(c);
        if (!why.isEmpty()) box->addWidget(note(why));
        connect(c, &QCheckBox::clicked, this, [this, field](bool on) {
            hooks_.change([field, on](solver::Options& o) { o.*field = on; });
            refresh();
        });
        return c;
    };
    const auto button = [&](const char* name, const QString& text, const char* action) {
        auto* b = new QPushButton(text);
        b->setObjectName(name);
        b->setAutoDefault(false);
        box->addWidget(b, 0, Qt::AlignLeft);
        connect(b, &QPushButton::clicked, this, [this, action] { hooks_.run(action); });
        return b;
    };

    group(tr("Solo e fundações"));
    soil_ = check("considerSoil", tr("Recalque do solo nas sapatas"), {}, &solver::Options::soil);
    soilHint_ = note({});
    soilHint_->setObjectName("considerSoilHint");
    box->addWidget(soilHint_);
    footings_ = button("considerSoilEdit", tr("Informar o kv nas sapatas..."), "actionFootings");

    group(tr("Cargas"));
    weight_ = check("considerSelfWeight", tr("Peso próprio"), tr("Barras, lajes e escadas."),
                    &solver::Options::selfWeight);
    combinations_ = new QCheckBox(tr("Combinações de ações"));
    combinations_->setObjectName("considerCombinations");
    box->addWidget(combinations_);
    box->addWidget(note(tr("NBR 8681 e NBR 6118. Desligado: todas as cargas atuam juntas, sem coeficientes.")));
    connect(combinations_, &QCheckBox::clicked, this, [this](bool on) {
        hooks_.change([on](solver::Options& o) { o.combinations.enabled = on; });
        refresh();
    });
    alternate_ = new QCheckBox(tr("Sobrecarga alternada entre vãos"));
    alternate_->setObjectName("considerAlternate");
    box->addWidget(alternate_);
    connect(alternate_, &QCheckBox::clicked, this, [this](bool on) {
        hooks_.change([on](solver::Options& o) { o.combinations.alternate = on; });
        refresh();
    });
    button("considerCombinationsOpen", tr("Coeficientes..."), "actionCombinations");

    group(tr("Lajes"));
    diaphragm_ = check("considerDiaphragm", tr("Lajes travam os pisos (3D)"),
                       tr("Diafragma rígido: os nós do piso se movem juntos."), &solver::Options::diaphragm);
    mesh_ = check("considerMesh", tr("Todas as lajes por malha"),
                  tr("Placa sobre vigas que cedem. Desligado: a malha só entra onde é preciso."),
                  &solver::Options::slabMesh);
    edges_ = check("considerEdgeSteel", tr("Armadura nas bordas das lajes"),
                   tr("Negativa mínima onde não há laje vizinha."), &solver::Options::slabEdgeSteel);

    group(tr("Vigas e pilares"));
    width_ = check("considerColumnWidth", tr("Largura dos pilares"),
                   tr("O momento das vigas é tomado na face do pilar."), &solver::Options::rigidJoints);
    joints_ = note({});
    box->addWidget(joints_);
    button("considerJoints", tr("Ligações viga-pilar..."), "actionJoints");
    torsion_ = note({});
    box->addWidget(torsion_);
    button("considerTorsion", tr("Rigidez à torção..."), "actionTorsionStiffness");

    group(tr("Análise"));
    type_ = new QComboBox;
    type_->setObjectName("considerType");
    type_->addItem(tr("Linear (1ª ordem)"), static_cast<int>(solver::AnalysisType::Linear));
    type_->addItem(tr("Segunda ordem (P-Delta)"), static_cast<int>(solver::AnalysisType::PDelta));
    type_->addItem(tr("Grandes deslocamentos"), static_cast<int>(solver::AnalysisType::LargeDisplacement));
    type_->addItem(tr("Flambagem"), static_cast<int>(solver::AnalysisType::Buckling));
    box->addWidget(type_);
    connect(type_, &QComboBox::activated, this, [this](int index) {
        hooks_.analysis(static_cast<solver::AnalysisType>(type_->itemData(index).toInt()));
        refresh();
    });
    physical_ = check("considerPhysical", tr("Concreto fissurado (rigidez reduzida)"),
                      tr("Não linearidade física aproximada, NBR 6118, 15.7.3."),
                      &solver::Options::physicalNonlinearity);
    auto* limit = new QHBoxLayout;
    limit->addWidget(new QLabel(tr("Flecha máxima: L/")));
    deflection_ = new QLineEdit;
    deflection_->setObjectName("considerDeflection");
    deflection_->setMaximumWidth(64);
    deflection_->setToolTip(tr("Vazio: não verificar."));
    limit->addWidget(deflection_);
    limit->addStretch(1);
    box->addLayout(limit);
    connect(deflection_, &QLineEdit::editingFinished, this, [this] {
        const QString text = deflection_->text().trimmed();
        const auto value = text.isEmpty() ? std::optional<double>(0) : units::parseDecimal(text.toStdString());
        if (value && (*value == 0 || (*value >= 1 && *value <= 1e5)))
            hooks_.change([v = *value](solver::Options& o) { o.deflectionRatio = v; });
        refresh();
    });
    button("considerImperfections", tr("Imperfeições e opções..."), "actionAnalysisOptions");
    all->addStretch(1);

    connect(document_, &Document::changed, this, [this] { refresh(); });
    connect(document_, &Document::analysisChanged, this, [this] { refresh(); });
    refresh();
}

void ConsiderationsPanel::refresh() {
    const auto& o = document_->analysisOptions();
    soil_->setChecked(o.soil);
    weight_->setChecked(o.selfWeight);
    combinations_->setChecked(o.combinations.enabled);
    alternate_->setChecked(o.combinations.alternate);
    alternate_->setEnabled(o.combinations.enabled);
    diaphragm_->setChecked(o.diaphragm);
    mesh_->setChecked(o.slabMesh);
    edges_->setChecked(o.slabEdgeSteel);
    width_->setChecked(o.rigidJoints);
    physical_->setChecked(o.physicalNonlinearity);
    int sprung = 0;
    for (const auto& [id, f] : document_->model().footings())
        sprung += f.kind == model::FootingKind::Isolated && f.subgrade > 0;
    soilHint_->setText(
        (o.soil ? tr("Ligado: sapata isolada com kv vira mola, e o recalque entra nos esforços.")
                : tr("Desligado: o prédio é calculado com apoios que não cedem.")) +
        " " +
        (sprung ? tr("Sapatas isoladas com kv: %1.").arg(sprung) : tr("Nenhuma sapata isolada tem kv informado.")) +
        " " + tr("Radier e sapata corrida usam o kv nos dois casos."));
    footings_->setEnabled(o.soil);
    joints_->setText(o.jointReduction > 0
                         ? tr("Ligações viga-pilar: flexíveis (mola do pilar ÷ %1).")
                               .arg(QString::number(o.jointReduction, 'g', 4).replace('.', ','))
                         : tr("Ligações viga-pilar: rígidas."));
    torsion_->setText(tr("Rigidez à torção: %1%.").arg(std::lround(100 * o.torsionStiffness)));
    type_->setCurrentIndex(type_->findData(static_cast<int>(o.type)));
    if (!deflection_->hasFocus() || !deflection_->isModified())
        deflection_->setText(o.deflectionRatio > 0
                                 ? QString::number(o.deflectionRatio, 'g', 6).replace('.', ',')
                                 : QString());
}
}
