#include "ui/ConsiderationsPanel.h"
#include "core/building/Length.h"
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
    shared_ = check("considerShared", tr("Prédio e fundação juntos"), {}, &solver::Options::soilShared);
    shared_->setToolTip(tr("O radier e a sapata corrida entram no cálculo do prédio: onde o solo cede mais, a carga passa para os pilares vizinhos."));
    sharedHint_ = note({});
    sharedHint_->setObjectName("considerSharedHint");
    box->addWidget(sharedHint_);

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
    strain_ = new QCheckBox(tr("Temperatura e retração"));
    strain_->setObjectName("considerStrain");
    box->addWidget(strain_);
    strainHint_ = note({});
    strainHint_->setObjectName("considerStrainHint");
    box->addWidget(strainHint_);
    connect(strain_, &QCheckBox::clicked, this, [this](bool on) {
        hooks_.change([on](solver::Options& o) { o.strain.enabled = on; });
        refresh();
    });
    const auto field = [&](const char* name, const QString& before, const QString& after, const QString& tip, double top, auto set) {
        auto* row = new QHBoxLayout;
        row->addWidget(new QLabel(before));
        auto* edit = new QLineEdit;
        edit->setObjectName(name);
        edit->setMaximumWidth(64);
        edit->setToolTip(tip);
        row->addWidget(edit);
        row->addWidget(new QLabel(after));
        row->addStretch(1);
        box->addLayout(row);
        connect(edit, &QLineEdit::editingFinished, this, [this, edit, top, set] {
            if (const auto value = units::parseDecimal(edit->text().trimmed().toStdString()); value && *value >= 0 && *value <= top)
                hooks_.change([v = *value, set](solver::Options& o) { set(o.strain, v); });
            edit->setModified(false);
            refresh();
        });
        return edit;
    };
    heat_ = field("considerHeat", tr("Temperatura: ±"), tr("°C"),
                  tr("NBR 6118, 11.4.2.1: 10 a 15 °C em peças de até 50 cm; 5 a 10 °C em peças maciças de mais de 70 cm."), 60,
                  [](solver::StrainOptions& s, double v) { s.rise = s.fall = v; });
    shrinkage_ = field("considerShrinkage", tr("Retração:"), tr("× 10⁻⁵"), tr("Encurtamento final do concreto: 15 × 10⁻⁵ é como uma queda de 15 °C."), 100,
                       [](solver::StrainOptions& s, double v) { s.shrinkage = v * 1e-5; });

    group(tr("Lajes"));
    diaphragm_ = check("considerDiaphragm", tr("Lajes travam os pisos (3D)"),
                       tr("Diafragma rígido: os nós do piso se movem juntos."), &solver::Options::diaphragm);
    mesh_ = check("considerMesh", tr("Todas as lajes por malha"),
                  tr("Placa sobre vigas que cedem. Desligado: a malha só entra onde é preciso."),
                  &solver::Options::slabMesh);
    frames_ = check("considerSlabFrames", tr("Laje lisa ajuda contra o vento (3D)"), {}, &solver::Options::slabFrames);
    framesHint_ = note({});
    framesHint_->setObjectName("considerSlabFramesHint");
    box->addWidget(framesHint_);
    edges_ = check("considerEdgeSteel", tr("Armadura nas bordas das lajes"),
                   tr("Negativa mínima onde não há laje vizinha."), &solver::Options::slabEdgeSteel);

    group(tr("Vigas e pilares"));
    width_ = check("considerColumnWidth", tr("Largura dos pilares"),
                   tr("O momento das vigas é tomado na face do pilar."), &solver::Options::rigidJoints);
    tee_ = new QCheckBox(tr("Laje como mesa das vigas (T)"));
    tee_->setObjectName("considerSlabFlange");
    tee_->setToolTip(tr("Muda todas as vigas retangulares detalhadas. Uma por uma: na janela da viga (D)."));
    box->addWidget(tee_);
    box->addWidget(note(tr("A laje ajuda na compressão e na flecha (NBR 6118, 14.6.2.2). Os esforços não mudam.")));
    connect(tee_, &QCheckBox::clicked, this, [this](bool on) {
        document_->setSlabFlanges(on);
        refresh();
    });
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
    const auto& details = document_->model().details();
    tee_->setChecked(std::any_of(details.begin(), details.end(), [](const auto& d) { return d.second.params.slabFlange; }));
    physical_->setChecked(o.physicalNonlinearity);
    int sprung = 0;
    for (const auto& [id, f] : document_->model().footings())
        sprung += f.kind == model::FootingKind::Isolated && f.subgrade > 0;
    soilHint_->setText(
        (o.soil ? tr("Ligado: sapata isolada com kv vira mola, e o recalque entra nos esforços.")
                : tr("Desligado: o prédio é calculado com apoios que não cedem.")) +
        " " +
        (sprung ? tr("Sapatas isoladas com kv: %1.").arg(sprung) : tr("Nenhuma sapata isolada tem kv informado.")));
    shared_->setChecked(o.soilShared);
    int elastic = 0;
    for (const auto& [id, f] : document_->model().footings()) elastic += f.elastic();
    sharedHint_->setText((o.soilShared ? tr("Ligado: o recalque do radier e da sapata corrida volta para vigas e pilares.")
                                       : tr("Desligado: o radier e a sapata corrida são calculados à parte, com o kv deles.")) +
                         " " + (elastic ? tr("Neste projeto: %1.").arg(elastic) : tr("Este projeto não tem nenhum dos dois.")));
    frames_->setChecked(o.slabFrames);
    framesHint_->setText(o.slabFrames ? tr("Ligado: a laje entre pilares sem viga trabalha com 0,3 EI e é armada para isso.")
                                      : tr("Desligado: só pilares e vigas seguram o vento."));
    strain_->setChecked(o.strain.enabled);
    strain_->setEnabled(o.combinations.enabled);
    heat_->setEnabled(o.combinations.enabled && o.strain.enabled), shrinkage_->setEnabled(o.combinations.enabled && o.strain.enabled);
    const auto show = [](QLineEdit* edit, double value) {
        if (!edit->hasFocus() || !edit->isModified()) edit->setText(QString::number(value, 'g', 4).replace('.', ','));
    };
    show(heat_, std::max(o.strain.rise, o.strain.fall)), show(shrinkage_, o.strain.shrinkage * 1e5);
    const auto longest = building::longestFloor(document_->model());
    strainHint_->setText(
        !o.combinations.enabled ? tr("Só com as combinações de ações ligadas.")
        : longest.length > building::kJointFree + 1e-6 && !o.strain.enabled
            ? tr("O maior piso tem %1 m sem junta: acima de 30 m, ligue ou divida com uma junta.").arg(std::lround(longest.length))
            : tr("O piso encurta e alonga, e puxa os pilares das pontas. Importa acima de 30 m sem junta; o maior piso tem %1 m.").arg(std::lround(longest.length)));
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
