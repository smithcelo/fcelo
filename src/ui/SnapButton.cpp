#include "ui/SnapButton.h"

#include "ui/SnapMark.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QWidgetAction>

namespace viga::ui {
SnapButton::SnapButton(Document* document, QWidget* parent) : QToolButton(parent), document_(document) {
    setObjectName("snapButton");
    setText(tr("Snap"));
    setCheckable(true);
    setAutoRaise(true);
    setFocusPolicy(Qt::NoFocus);
    setPopupMode(QToolButton::MenuButtonPopup);
    setToolTip(tr("Prende o cursor em nós, meios, interseções... Clique para ligar ou desligar (F3); a seta escolhe quais."));
    // O atalho do próprio botão responde com atraso, depois de "apertá-lo".
    connect(new QShortcut(Qt::Key_F3, this), &QShortcut::activated, this, &QAbstractButton::click);
    auto* menu = new QMenu(this);
    auto* panel = new QWidget;
    auto* column = new QVBoxLayout(panel);
    column->setContentsMargins(10, 8, 10, 8);
    column->setSpacing(5);
    auto* row = new QHBoxLayout;
    for (const bool on : {true, false}) {
        auto* button = new QPushButton(on ? tr("Ligar tudo") : tr("Desligar tudo"));
        button->setObjectName(on ? "snapAll" : "snapNone");
        button->setAutoDefault(false);
        row->addWidget(button);
        connect(button, &QPushButton::clicked, this, [this, on] { all(on); });
    }
    column->addLayout(row);
    for (const view::Snap kind : view::kSnaps) {
        auto* box = new QCheckBox(snapName(kind));
        box->setObjectName(QString("snap%1").arg(static_cast<unsigned>(kind)));
        box->setIcon(snapIcon(kind));
        box->setIconSize({24, 24});
        box->setToolTip(snapHelp(kind));
        column->addWidget(box);
        boxes_.push_back({kind, box});
        connect(box, &QCheckBox::clicked, this, [this, kind](bool on) {
            auto choice = document_->snapChoice();
            const auto bit = static_cast<unsigned>(kind);
            // Marcar um item com tudo desligado liga só ele.
            if (on && !choice.on) choice.kinds = 0;
            choice.kinds = on ? choice.kinds | bit : choice.kinds & ~bit;
            choice.on = choice.kinds != 0;
            document_->setSnapChoice(choice);
        });
    }
    grid_ = new QCheckBox(tr("Grade"));
    grid_->setObjectName("snapGrid");
    grid_->setToolTip(tr("Longe de tudo, o cursor anda de passo em passo. O passo fica ao lado, no rodapé."));
    column->addSpacing(4);
    column->addWidget(grid_);
    connect(grid_, &QCheckBox::clicked, this, [this](bool on) { document_->setSnap(on, document_->snap().spacing); });
    auto* holder = new QWidgetAction(menu);
    holder->setDefaultWidget(panel);
    menu->addAction(holder);
    setMenu(menu);
    connect(this, &QToolButton::clicked, this, [this](bool on) {
        auto choice = document_->snapChoice();
        choice.on = on;
        if (on && !choice.kinds) choice.kinds = view::SnapChoice{}.kinds;
        document_->setSnapChoice(choice);
    });
    connect(menu, &QMenu::aboutToShow, this, &SnapButton::refresh);
    connect(document_, &Document::snapChanged, this, &SnapButton::refresh);
    connect(document_, &Document::changed, this, &SnapButton::refresh);
    refresh();
}

void SnapButton::all(bool on) {
    document_->setSnap(on, document_->snap().spacing);
    // Desligar tudo guarda a escolha: F3 volta a ela.
    auto choice = document_->snapChoice();
    choice.on = on;
    if (on) choice.kinds = view::SnapChoice{}.kinds;
    document_->setSnapChoice(choice);
    refresh();
}

void SnapButton::refresh() {
    const auto& choice = document_->snapChoice();
    setChecked(choice.on);
    for (const auto& [kind, box] : boxes_) {
        const QSignalBlocker block(box);
        box->setChecked(choice.has(kind));
    }
    const QSignalBlocker block(grid_);
    grid_->setChecked(document_->snap().enabled);
}
}
