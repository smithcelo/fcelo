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

namespace viga::ui {
PasteBar::PasteBar(Document* document, QWidget* parent) : QWidget(parent), document_(document) {
    setObjectName("pasteBar");
    setAttribute(Qt::WA_StyledBackground);
    setStyleSheet("QWidget#pasteBar { background:#e3eefc; }");
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(8, 3, 8, 3);
    auto* title = new QLabel(tr("<b>Colar</b>: clique no destino ou tecle Enter."));
    row->addWidget(title);
    row->addSpacing(12);
    row->addWidget(new QLabel(tr("Direção:")));
    axis_ = new QComboBox;
    axis_->setObjectName("pasteAxis");
    axis_->addItems({tr("Um eixo (automático)"), tr("Só X"), tr("Só Y"), tr("Só Z (vertical)"), tr("Livre")});
    axis_->setFocusPolicy(Qt::NoFocus);
    row->addWidget(axis_);
    row->addWidget(new QLabel(tr("Distância (m):")));
    distance_ = new QLineEdit;
    distance_->setObjectName("pasteDistance");
    distance_->setMaximumWidth(80);
    distance_->setPlaceholderText(tr("mouse"));
    row->addWidget(distance_);
    row->addWidget(new QLabel(tr("Cópias:")));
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
    auto* yes = new QPushButton(tr("Colar (Enter)"));
    yes->setObjectName("pasteConfirm");
    auto* no = new QPushButton(tr("Cancelar (Esc)"));
    no->setObjectName("pasteCancel");
    for (QPushButton* button : {yes, no}) {
        button->setFocusPolicy(Qt::NoFocus);
        button->setAutoDefault(false);
        row->addWidget(button);
    }

    connect(axis_, &QComboBox::activated, this, [this](int i) {
        document_->editPaste([i](Pasting& p) { p.axis = static_cast<Pasting::Axis>(i); });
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
    if (!pasting) return;
    const QSignalBlocker a(axis_), c(copies_);
    axis_->setCurrentIndex(static_cast<int>(pasting->axis));
    copies_->setValue(pasting->copies);
    loads_->setChecked(pasting->options.loads);
    supports_->setChecked(pasting->options.supports);
    if (!pasting->distance && !distance_->hasFocus()) distance_->clear();
}
}
