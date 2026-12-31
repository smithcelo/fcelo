#include "ui/PasteBar.h"

#include "core/units/Number.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSpinBox>
#include <algorithm>

namespace viga::ui {
PasteBar::PasteBar(Document* document, QWidget* parent) : QWidget(parent), document_(document) {
    setObjectName("pasteBar");
    setAttribute(Qt::WA_StyledBackground);
    setStyleSheet("QWidget#pasteBar { background:#e3eefc; }");
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(8, 3, 8, 3);
    title_ = new QLabel;
    title_->setObjectName("pasteTitle");
    row->addWidget(title_);
    row->addSpacing(12);
    row->addWidget(axisLabel_ = new QLabel);
    axis_ = new QComboBox;
    axis_->setObjectName("pasteAxis");
    axis_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    axis_->setFocusPolicy(Qt::NoFocus);
    row->addWidget(axis_);
    row->addWidget(distanceLabel_ = new QLabel);
    distance_ = new QLineEdit;
    distance_->setObjectName("pasteDistance");
    distance_->setMaximumWidth(80);
    distance_->setPlaceholderText(tr("mouse"));
    row->addWidget(distance_);
    row->addWidget(copiesLabel_ = new QLabel(tr("Cópias:")));
    copies_ = new QSpinBox;
    copies_->setObjectName("pasteCopies");
    copies_->setRange(1, 50);
    row->addWidget(copies_);
    loads_ = new QCheckBox(tr("Cargas"));
    loads_->setObjectName("pasteLoads");
    supports_ = new QCheckBox(tr("Apoios"));
    supports_->setObjectName("pasteSupports");
    for (QCheckBox* box : {loads_, supports_}) {
        box->setFocusPolicy(Qt::NoFocus);
        row->addWidget(box);
    }
    row->addStretch();
    auto* yes = yes_ = new QPushButton;
    yes->setObjectName("pasteConfirm");
    auto* no = new QPushButton(tr("Cancelar (Esc)"));
    no->setObjectName("pasteCancel");
    for (QPushButton* button : {yes, no}) {
        button->setFocusPolicy(Qt::NoFocus);
        button->setAutoDefault(false);
        row->addWidget(button);
    }

    connect(axis_, &QComboBox::activated, this, [this](int i) {
        const auto axis = static_cast<Pasting::Axis>(axis_->itemData(i).toInt());
        document_->editPaste([axis](Pasting& p) { p.axis = axis; });
    });
    connect(distance_, &QLineEdit::textEdited, this, [this](const QString& text) {
        const auto value = units::parseDecimal(text.trimmed().toStdString());
        document_->editPaste([&](Pasting& p) { p.distance = value; });
    });
    connect(distance_, &QLineEdit::returnPressed, this, [this] { confirm(); });
    connect(copies_, &QSpinBox::valueChanged, this, [this](int n) {
        document_->editPaste([n](Pasting& p) { p.copies = n; });
    });
    connect(loads_, &QCheckBox::clicked, this, [this](bool on) {
        document_->editPaste([on](Pasting& p) { p.options.loads = on; });
    });
    connect(supports_, &QCheckBox::clicked, this, [this](bool on) {
        document_->editPaste([on](Pasting& p) { p.options.supports = on; });
    });
    connect(yes, &QPushButton::clicked, this, [this] { confirm(); });
    connect(no, &QPushButton::clicked, this, [this] {
        document_->cancelPaste();
        emit done();
    });
    auto* escape = new QShortcut(Qt::Key_Escape, this);
    escape->setContext(Qt::WidgetWithChildrenShortcut);
    connect(escape, &QShortcut::activated, no, &QPushButton::click);

    connect(document_, &Document::pasteChanged, this, &PasteBar::refresh);
    refresh();
}

void PasteBar::offer(Pasting::Mode mode) {
    mode_ = mode;
    using Axis = Pasting::Axis;
    const QSignalBlocker block(axis_);
    axis_->clear();
    const auto add = [this](const QString& text, Axis axis) { axis_->addItem(text, static_cast<int>(axis)); };
    const bool flat = !document_->model().spatial();
    if (mode == Pasting::Mode::Move) {
        title_->setText(tr("<b>Colar</b>: clique no destino ou tecle Enter."));
        axisLabel_->setText(tr("Direção:"));
        distanceLabel_->setText(tr("Distância (m):"));
        add(tr("Um eixo (automático)"), Axis::Auto), add(tr("Só X"), Axis::X), add(tr("Só Y"), Axis::Y);
        add(tr("Só Z (vertical)"), Axis::Z), add(tr("Livre"), Axis::Free);
        yes_->setText(tr("Colar (Enter)"));
    } else if (mode == Pasting::Mode::Mirror) {
        axisLabel_->setText(tr("Lado:"));
        distanceLabel_->setText(tr("Eixo em (m):"));
        add(tr("O do mouse"), Axis::Auto), add(tr("Direita/esquerda (X)"), Axis::X);
        if (!flat) add(tr("Frente/fundo (Y)"), Axis::Y);
        add(flat ? tr("Cima/baixo") : tr("Cima/baixo (Z)"), Axis::Z), add(tr("Eixo inclinado"), Axis::Free);
        yes_->setText(tr("Espelhar (Enter)"));
    } else {
        axisLabel_->setText(tr("Giro:"));
        distanceLabel_->setText(tr("Ângulo (°):"));
        add(tr("No plano da vista"), Axis::Auto);
        if (!flat) add(tr("Em planta"), Axis::Z), add(tr("De frente"), Axis::Y), add(tr("De lado"), Axis::X);
        yes_->setText(tr("Girar (Enter)"));
    }
    const bool one = mode == Pasting::Mode::Mirror;
    copies_->setVisible(!one), copiesLabel_->setVisible(!one);
    distance_->clear();
}

void PasteBar::type(const QString& text) {
    distance_->setFocus();
    distance_->setText(text);
    const auto value = units::parseDecimal(text.toStdString());
    document_->editPaste([&](Pasting& p) { p.distance = value; });
}

void PasteBar::confirm() {
    // Enter na caixa de cópias ainda não confirmada.
    copies_->interpretText();
    if (document_->confirmPaste()) emit done();
}

void PasteBar::refresh() {
    const auto& pasting = document_->pasting();
    setVisible(pasting.has_value());
    if (!pasting) {
        mode_.reset();
        return;
    }
    if (mode_ != pasting->mode) offer(pasting->mode);
    if (pasting->mode == Pasting::Mode::Mirror)
        title_->setText(!pasting->pivot && !pasting->motion() ? tr("<b>Espelhar</b>: clique no ponto do eixo.")
                        : pasting->axis == Pasting::Axis::Free ? tr("<b>Espelhar</b>: clique no segundo ponto do eixo.")
                                                               : tr("<b>Espelhar</b>: leve o mouse para o lado da cópia e clique."));
    else if (pasting->mode == Pasting::Mode::Turn)
        title_->setText(!pasting->pivot ? tr("<b>Girar cópia</b>: clique no centro do giro.") : tr("<b>Girar cópia</b>: gire o mouse ou digite o ângulo, e clique."));
    // Inclinado: o eixo é dado por dois pontos, e não por uma posição.
    distance_->setEnabled(pasting->mode != Pasting::Mode::Mirror || pasting->axis != Pasting::Axis::Free);
    const QSignalBlocker a(axis_), c(copies_);
    axis_->setCurrentIndex(std::max(0, axis_->findData(static_cast<int>(pasting->axis))));
    copies_->setValue(pasting->copies);
    loads_->setChecked(pasting->options.loads);
    supports_->setChecked(pasting->options.supports);
    if (!pasting->distance && !distance_->hasFocus()) distance_->clear();
}
}
