#include "ui/View3D.h"

#include "core/units/Number.h"

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <cmath>
#include <set>

namespace viga::ui {
namespace {
QString live(double v) {
    QString text = QString::number(std::abs(v) < 0.005 ? 0.0 : v, 'f', 2);
    return text.replace('.', ',');
}
QString exact(double v) { return QString::fromStdString(units::formatDecimal(v)); }
}

View3D::View3D(Document* document, QWidget* parent) : QWidget(parent), document_(document) {
    canvas_ = new Canvas3D(document);
    canvas_->setObjectName("canvas3d");
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);

    // Uma fileira só: vistas, o que mostrar e diagramas. O resto fica no menu "Exibir", que
    // continua aberto enquanto se marcam as caixas.
    auto* top = new QHBoxLayout;
    top->setContentsMargins(4, 2, 4, 0);
    top->setSpacing(4);
    auto* extras = new QWidget;
    auto* options = new QVBoxLayout(extras);
    options->setContentsMargins(12, 10, 12, 10);
    const auto section = [&](const QString& title) {
        auto* box = new QGroupBox(title);
        auto* grid = new QGridLayout(box);
        grid->setHorizontalSpacing(16);
        options->addWidget(box);
        return grid;
    };
    auto* drawn = section(tr("No desenho"));
    auto* shownKinds = section(tr("Peças"));
    auto* solidKinds = section(tr("Com a seção real"));
    auto* diagramLook = section(tr("Diagramas e cores"));
    const std::tuple<const char*, QString, view::Preset> presets[] = {
        {"view3dIso", tr("Isométrica"), view::Preset::Isometric},
        {"view3dTop", tr("Topo"), view::Preset::Top},
        {"view3dFront", tr("Frente"), view::Preset::Front},
        {"view3dSide", tr("Lateral"), view::Preset::Side}};
    for (const auto& [name, text, preset] : presets) {
        auto* button = new QPushButton(text);
        button->setObjectName(name);
        button->setFocusPolicy(Qt::NoFocus);
        // Só a largura do texto: o estilo do Windows daria 75 pontos ou mais a cada um.
        button->setFixedWidth(button->fontMetrics().horizontalAdvance(text) + 18);
        connect(button, &QPushButton::clicked, this, [this, preset = preset] { canvas_->setPreset(preset); });
        top->addWidget(button);
    }
    top->addSpacing(8);
    show_ = new QComboBox;
    show_->setObjectName("view3dShow");
    show_->addItems({tr("Estrutura inteira"), tr("Planta na cota Z"), tr("Elevação no plano Y"),
                     tr("Elevação no plano X"), tr("Só a seleção")});
    show_->setToolTip(tr("O que mostrar: tudo, um piso, uma elevação ou só o que está selecionado."));
    top->addWidget(show_);
    level_ = new QComboBox;
    level_->setObjectName("view3dLevel");
    level_->setEditable(true);
    level_->setInsertPolicy(QComboBox::NoInsert);
    level_->setMinimumWidth(80);
    level_->setToolTip(tr("Cota ou posição do plano, em metros."));
    top->addWidget(level_);
    auto* loads = new QCheckBox(tr("Cargas"));
    loads->setObjectName("view3dLoads");
    loads->setFocusPolicy(Qt::NoFocus);
    loads->setChecked(true);
    connect(loads, &QCheckBox::toggled, this, [this](bool on) { canvas_->setShowLoads(on); });
    drawn->addWidget(loads, 0, 0);
    auto* snap = new QCheckBox(tr("Snap em objetos (F3)"));
    snap->setObjectName("view3dObjectSnap");
    snap->setFocusPolicy(Qt::NoFocus);
    snap->setChecked(true);
    snap->setShortcut(Qt::Key_F3);
    snap->setToolTip(tr("Apontar para um nó ou barra vale mais que a cota Z. As outras travas continuam valendo."));
    connect(snap, &QCheckBox::toggled, this, [this](bool on) { canvas_->setObjectSnap(on); });
    drawn->addWidget(snap, 1, 0, 1, 2);
    auto* deformed = deformed_ = new QCheckBox(tr("Deformada"));
    deformed->setObjectName("view3dDeformed");
    deformed->setFocusPolicy(Qt::NoFocus);
    deformed->setToolTip(tr("Aparece depois de Calcular (F5)."));
    connect(deformed, &QCheckBox::clicked, this, [this](bool on) { canvas_->setShowDeformed(on); });
    drawn->addWidget(deformed, 0, 1);

    // O que desenhar sobre a estrutura depois de calcular.
    top->addSpacing(8);
    const std::tuple<const char*, QString, unsigned, const char*, QString> kinds[] = {
        {"view3dDiagramN", tr("N"), Canvas3D::AxialForce, "#007d87", tr("Força normal. Positivo é tração.")},
        {"view3dDiagramV", tr("V"), Canvas3D::ShearForce, "#1e5fc8", tr("Força cortante, Vy e Vz.")},
        {"view3dDiagramT", tr("T"), Canvas3D::TorsionMoment, "#a56900", tr("Momento de torção.")},
        {"view3dDiagramM", tr("M"), Canvas3D::BendingMoment, "#af1e82",
         tr("Momento fletor, Mz e My, no lado tracionado.")}};
    for (const auto& [name, text, bit, color, tip] : kinds) {
        auto* box = new QCheckBox(text);
        box->setObjectName(name);
        box->setFocusPolicy(Qt::NoFocus);
        box->setStyleSheet(QString("QCheckBox:enabled { color: %1; font-weight: bold; }").arg(color));
        box->setToolTip(tip);
        top->addWidget(box);
        diagramBoxes_.push_back({bit, box});
        connect(box, &QCheckBox::clicked, this, [this, bit = bit](bool on) {
            // Marcar já calcula, como os botões DEC e DMF no desenho 2D.
            if (on && !document_->spatialResults() && !document_->analyze()) {
                refresh();
                return;
            }
            canvas_->setDiagrams(on ? canvas_->diagrams() | bit : canvas_->diagrams() & ~bit);
            refresh();
        });
    }
    auto* colours = new QCheckBox(tr("Cores pela solicitação"));
    colours->setObjectName("view3dStressColors");
    colours->setChecked(true);
    colours->setFocusPolicy(Qt::NoFocus);
    colours->setToolTip(tr("Colore as barras pela solicitação, em relação à mais solicitada."));
    connect(colours, &QCheckBox::toggled, this, [this](bool on) { canvas_->setStressColors(on); });
    diagramLook->addWidget(colours, 0, 0, 1, 2);
    scale_ = new QSlider(Qt::Horizontal);
    scale_->setObjectName("view3dDiagramScale");
    scale_->setRange(25, 300);
    scale_->setValue(100);
    scale_->setFocusPolicy(Qt::NoFocus);
    connect(scale_, &QSlider::valueChanged, this, [this](int value) { canvas_->setDiagramScale(value / 100.0); });
    diagramLook->addWidget(new QLabel(tr("Tamanho dos diagramas")), 1, 0);
    diagramLook->addWidget(scale_, 1, 1);
    const std::tuple<const char*, QString, int> kindsShown[] = {{"showBeams", tr("Vigas"), Document::kBeams},
                                                                {"showColumns", tr("Pilares"), Document::kColumns},
                                                                {"showSlabs", tr("Lajes"), Document::kSlabs},
                                                                {"showFootings", tr("Sapatas"), Document::kFootings},
                                                                {"showStairs", tr("Escadas"), Document::kStairs}};
    for (const auto& [name, text, kind] : kindsShown) {
        auto* box = new QCheckBox(text);
        box->setObjectName(name);
        box->setFocusPolicy(Qt::NoFocus);
        box->setChecked(true);
        box->setToolTip(tr("Mostra ou tira do desenho, em qualquer grupo. O cálculo não muda."));
        const int place = shownKinds->count();
        shownKinds->addWidget(box, place / 3, place % 3);
        connect(box, &QCheckBox::clicked, this, [this, kind = kind](bool on) { document_->setKindShown(kind, on); });
        connect(document_, &Document::visibilityChanged, box,
                [this, box, kind = kind] { box->setChecked(document_->kindShown(kind)); });
    }
    // Que tipos aparecem com a seção real.
    solid_ = new QCheckBox(tr("Seção real (W)"));
    solid_->setObjectName("solidAll");
    solid_->setFocusPolicy(Qt::NoFocus);
    solid_->setToolTip(tr("Desenha as peças com volume, nas medidas da seção. Só o desenho muda, não o cálculo."));
    connect(solid_, &QCheckBox::clicked, this, [this](bool on) { toggleSolids(on); });
    top->addSpacing(8);
    top->addWidget(solid_);
    const std::tuple<const char*, QString, unsigned> parts[] = {{"solidBeams", tr("Vigas"), Canvas3D::SolidBeams},
                                                                {"solidColumns", tr("Pilares"), Canvas3D::SolidColumns},
                                                                {"solidSlabs", tr("Lajes"), Canvas3D::SolidSlabs},
                                                                {"solidFootings", tr("Sapatas"), Canvas3D::SolidFootings},
                                                                {"solidStairs", tr("Escadas"), Canvas3D::SolidStairs},
                                                                {"solidWorks", tr("Muros e outros"), Canvas3D::SolidWorks}};
    for (const auto& [name, text, bit] : parts) {
        auto* box = new QCheckBox(text);
        box->setObjectName(name);
        box->setFocusPolicy(Qt::NoFocus);
        box->setToolTip(tr("Marcado: com a seção real. Desmarcado: só o eixo ou o contorno."));
        const int place = solidKinds->count();
        solidKinds->addWidget(box, place / 3, place % 3);
        solidBoxes_.push_back({bit, box});
        connect(box, &QCheckBox::clicked, this,
                [this, bit = bit](bool on) { setSolids(on ? canvas_->solids() | bit : canvas_->solids() & ~bit); });
    }
    auto* more = new QToolButton;
    more->setObjectName("view3dMore");
    more->setText(tr("Exibir"));
    more->setToolTip(tr("Cargas, deformada, tipos de peça, seção real por tipo, cores e tamanho dos diagramas."));
    more->setPopupMode(QToolButton::InstantPopup);
    more->setFocusPolicy(Qt::NoFocus);
    auto* menu = new QMenu(more);
    auto* holder = new QWidgetAction(menu);
    holder->setDefaultWidget(extras);
    menu->addAction(holder);
    more->setMenu(menu);
    top->addWidget(more);
    top->addStretch();
    layout->addLayout(top);
    layout->addWidget(canvas_, 1);

    coordinates_ = new QWidget;
    coordinates_->setObjectName("view3dCoordinates");
    auto* bar = new QGridLayout(coordinates_);
    bar->setContentsMargins(4, 0, 4, 4);
    bar->setHorizontalSpacing(4);
    bar->setVerticalSpacing(2);
    const char* names[] = {"X", "Y", "Z", "Length", "Angle", "Slope"};
    const QString labels[] = {tr("X (m)"), tr("Y (m)"), tr("Z (m)"), tr("L (m)"), tr("Ângulo (°)"), tr("Inclin. (°)")};
    for (int i = 0; i < Canvas3D::kFields; ++i) {
        auto* label = new QLabel(labels[i]);
        label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        edits_[i] = new QLineEdit;
        edits_[i]->setObjectName(QString("coord%1").arg(names[i]));
        edits_[i]->setMaximumWidth(90);
        edits_[i]->installEventFilter(this);
        checks_[i] = new QCheckBox(tr("travar"));
        checks_[i]->setToolTip(tr("Marcado: o valor fica até você destravar. Só digitado: vale para o próximo ponto."));
        checks_[i]->setObjectName(QString("coordLock%1").arg(names[i]));
        checks_[i]->setFocusPolicy(Qt::NoFocus);
        bar->addWidget(label, i / 3, (i % 3) * 3);
        bar->addWidget(edits_[i], i / 3, (i % 3) * 3 + 1);
        bar->addWidget(checks_[i], i / 3, (i % 3) * 3 + 2);
        connect(edits_[i], &QLineEdit::textEdited, this, [this, i] { edits_[i]->setProperty("dirty", true); });
        connect(edits_[i], &QLineEdit::editingFinished, this, [this, i] { commit(i); });
        connect(edits_[i], &QLineEdit::returnPressed, this, [this, i] {
            if (!commit(i)) return;
            canvas_->confirm();
            canvas_->setFocus();
            refresh();
        });
        connect(checks_[i], &QCheckBox::clicked, this, [this, i](bool on) {
            const auto field = static_cast<Canvas3D::Field>(i);
            if (!on) {
                canvas_->setLock(field, std::nullopt);
            } else {
                if (edits_[i]->property("dirty").toBool()) commit(i);
                if (const auto value = canvas_->lock(field)) canvas_->setLock(field, value);
                else canvas_->toggleLock(field);
            }
            refresh();
        });
    }
    relative_ = new QCheckBox(tr("Relativo (@)"));
    relative_->setObjectName("coordRelative");
    relative_->setFocusPolicy(Qt::NoFocus);
    relative_->setToolTip(tr("X, Y e Z contam a partir do início da barra ou do último nó criado."));
    bar->addWidget(relative_, 0, 9);
    connect(relative_, &QCheckBox::clicked, this, [this](bool on) { canvas_->setRelative(on); });
    bar->setColumnStretch(10, 1);
    layout->addWidget(coordinates_);

    connect(canvas_, &Canvas3D::stateChanged, this, &View3D::refresh);
    connect(canvas_, &Canvas3D::diagramsChanged, this, &View3D::refresh);
    connect(document_, &Document::changed, this, &View3D::refresh);
    connect(canvas_, &Canvas3D::typed, this, &View3D::type);
    connect(canvas_, &Canvas3D::confirmRequested, this, [this] {
        canvas_->confirm();
        refresh();
    });
    connect(show_, &QComboBox::activated, this, [this] { chooseShow(); });
    connect(level_, &QComboBox::textActivated, this, [this] { applyLevel(); });
    connect(level_->lineEdit(), &QLineEdit::returnPressed, this, [this] { applyLevel(); });
    connect(document_, &Document::changed, this, &View3D::fillLevels);
    fillLevels();
    refresh();
}

void View3D::setSolids(unsigned solids) {
    canvas_->setSolids(solids);
    solid_->setTristate(solids && solids != Canvas3D::AllSolids);
    solid_->setCheckState(!solids ? Qt::Unchecked : solids == Canvas3D::AllSolids ? Qt::Checked : Qt::PartiallyChecked);
    for (const auto& [bit, box] : solidBoxes_) box->setChecked(solids & bit);
    emit solidsChanged(solids);
}

void View3D::showAll() {
    if (show_->currentIndex() == 0) return;
    show_->setCurrentIndex(0);
    chooseShow();
}

void View3D::reset() {
    canvas_->reset();
    show_->setCurrentIndex(0);
    for (auto* edit : edits_) edit->setProperty("dirty", false);
    fillLevels();
    refresh();
}

void View3D::refresh() {
    const bool drawing = canvas_->tool() == Canvas::Tool::AddElement || canvas_->tool() == Canvas::Tool::AddSlab;
    for (int i = 0; i < Canvas3D::kFields; ++i) {
        const auto field = static_cast<Canvas3D::Field>(i);
        const auto lock = canvas_->lock(field);
        const bool polar = i >= Canvas3D::Length;
        edits_[i]->setEnabled(!polar || drawing);
        checks_[i]->setEnabled(!polar || drawing);
        const QSignalBlocker block(checks_[i]);
        checks_[i]->setChecked(canvas_->kept(field));
        const QString style = lock ? "QLineEdit { background: #fff3c4; font-weight: bold; }" : "";
        if (edits_[i]->styleSheet() != style) edits_[i]->setStyleSheet(style);
        // Não atropela o que está sendo digitado.
        if (edits_[i]->hasFocus() && edits_[i]->property("dirty").toBool()) continue;
        const auto value = lock ? lock : canvas_->shown(field);
        const QString text = !value ? QString() : lock ? exact(*value) : live(*value);
        if (edits_[i]->text() != text) edits_[i]->setText(text);
    }
    const QSignalBlocker block(relative_);
    relative_->setChecked(canvas_->relative());
    const bool spatial = document_->model().spatial();
    for (const auto& [bit, box] : diagramBoxes_) {
        box->setEnabled(spatial);
        box->setChecked(canvas_->diagrams() & bit);
    }
    scale_->setEnabled(spatial && canvas_->diagrams());
    deformed_->setChecked(canvas_->showDeformed());
    // Quem está lendo diagramas não precisa das coordenadas: o desenho ganha o espaço.
    coordinates_->setVisible(!(spatial && canvas_->diagrams() && canvas_->tool() == Canvas::Tool::Select));
    if (show_->currentIndex() != static_cast<int>(canvas_->show())) {
        show_->setCurrentIndex(static_cast<int>(canvas_->show()));
        fillLevels();
    }
}

bool View3D::commit(int i) {
    QLineEdit* edit = edits_[i];
    if (!edit->property("dirty").toBool()) return true;
    edit->setProperty("dirty", false);
    const auto field = static_cast<Canvas3D::Field>(i);
    QString text = edit->text().trimmed();
    // "@2" num campo liga o modo relativo, como no AutoCAD.
    if (text.startsWith('@')) {
        canvas_->setRelative(true);
        text = text.mid(1).trimmed();
    }
    if (text.isEmpty()) {
        canvas_->setLock(field, std::nullopt);
        return true;
    }
    const auto value = units::parseDecimal(text.toStdString());
    const bool valid = value && !(field == Canvas3D::Length && !(*value > 0)) &&
                       !(field == Canvas3D::Slope && std::abs(*value) > 90);
    if (!valid) {
        emit document_->message(field == Canvas3D::Length ? tr("O comprimento deve ser maior que zero.")
                                : field == Canvas3D::Slope && value ? tr("A inclinação vai de −90° a 90°.")
                                                                    : tr("Número inválido: %1").arg(text));
        refresh();
        return false;
    }
    // A cota digitada fica; o resto vale para um ponto, salvo se marcado "travar".
    canvas_->setLock(field, *value, field == Canvas3D::Z || canvas_->kept(field));
    return true;
}

void View3D::type(const QString& text) {
    const bool drawing = (canvas_->tool() == Canvas::Tool::AddElement || canvas_->tool() == Canvas::Tool::AddSlab) && canvas_->start();
    int target = drawing && !canvas_->lock(Canvas3D::Length) ? Canvas3D::Length : -1;
    for (int i = Canvas3D::X; target < 0 && i <= Canvas3D::Z; ++i)
        if (!canvas_->lock(static_cast<Canvas3D::Field>(i))) target = i;
    if (target < 0) target = Canvas3D::X;
    QLineEdit* edit = edits_[target];
    edit->setFocus();
    if (text.isEmpty()) {
        edit->selectAll();
        return;
    }
    edit->setText(text);
    edit->setProperty("dirty", true);
}

bool View3D::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() != QEvent::KeyPress) return QWidget::eventFilter(watched, event);
    const auto* key = static_cast<QKeyEvent*>(event);
    if (key->modifiers() & (Qt::ControlModifier | Qt::AltModifier)) return QWidget::eventFilter(watched, event);
    int field = -1;
    for (int i = 0; i < Canvas3D::kFields; ++i)
        if (edits_[i] == watched) field = i;
    if (field < 0) return QWidget::eventFilter(watched, event);
    const int k = key->key();
    if (k == Qt::Key_X || k == Qt::Key_Y || k == Qt::Key_Z) {
        const int axis = k == Qt::Key_X ? Canvas3D::X : k == Qt::Key_Y ? Canvas3D::Y : Canvas3D::Z;
        commit(field);
        canvas_->toggleLock(static_cast<Canvas3D::Field>(axis));
        refresh();
        return true;
    }
    if (k == Qt::Key_Escape) {
        edits_[field]->setProperty("dirty", false);
        canvas_->setFocus();
        canvas_->cancel();
        return true;
    }
    return QWidget::eventFilter(watched, event);
}

void View3D::chooseShow() {
    const auto show = static_cast<Canvas3D::Show>(show_->currentIndex());
    const auto& m = document_->model();
    double level = 0;
    if (show == Canvas3D::Show::Plan || show == Canvas3D::Show::ElevationY || show == Canvas3D::Show::ElevationX) {
        const auto of = [&](int id) {
            const auto p = m.point3d(id);
            return show == Canvas3D::Show::Plan ? p.z : show == Canvas3D::Show::ElevationY ? p.y : p.x;
        };
        // O plano do nó selecionado; sem seleção, o pavimento mais alto ou o primeiro eixo.
        if (document_->selectedNodes().size() == 1) {
            level = of(*document_->selectedNodes().begin());
        } else {
            bool first = true;
            for (const auto& [id, n] : m.nodes()) {
                if (first || (show == Canvas3D::Show::Plan ? of(id) > level : of(id) < level)) level = of(id);
                first = false;
            }
        }
    }
    canvas_->setShow(show, level);
    show_->setCurrentIndex(static_cast<int>(canvas_->show()));
    fillLevels();
    canvas_->setFocus();
}

void View3D::applyLevel() {
    const auto value = units::parseDecimal(level_->currentText().toStdString());
    if (!value) {
        emit document_->message(tr("Cota inválida: %1").arg(level_->currentText()));
        fillLevels();
        return;
    }
    if (canvas_->level() != *value) canvas_->setShow(canvas_->show(), *value);
    fillLevels();
    canvas_->setFocus();
}

void View3D::fillLevels() {
    const auto show = canvas_->show();
    const bool plane = show == Canvas3D::Show::Plan || show == Canvas3D::Show::ElevationX ||
                       show == Canvas3D::Show::ElevationY;
    level_->setEnabled(plane);
    level_->setVisible(plane);
    const QSignalBlocker block(level_);
    level_->clear();
    if (!plane) return;
    std::set<double> values;
    for (const auto& [id, n] : document_->model().nodes()) {
        const auto p = document_->model().point3d(id);
        values.insert(show == Canvas3D::Show::Plan ? p.z : show == Canvas3D::Show::ElevationY ? p.y : p.x);
    }
    for (double v : values) level_->addItem(exact(v));
    level_->setEditText(exact(canvas_->level()));
}
}
