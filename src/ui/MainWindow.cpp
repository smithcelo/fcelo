#include "ui/MainWindow.h"

#include "BuildInfo.h"
#include "core/units/Number.h"
#include "ui/AuditDialog.h"
#include "ui/LibraryDialog.h"
#include "ui/PropertiesPanel.h"
#include "ui/ResultsText.h"

#include <QAction>
#include <QActionGroup>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QSlider>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabWidget>
#include <QTextEdit>
#include <QToolBar>

namespace viga::ui {
MainWindow::MainWindow(QString auditDir, QWidget* parent)
    : QMainWindow(parent), auditDir_(std::move(auditDir)),
      document_(new Document(this)), canvas_(new Canvas(document_)) {
    resize(1100, 700);
    const QString data = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (!data.isEmpty()) document_->libraryPath = data + "/biblioteca.viga";
    setCentralWidget(canvas_);

    auto* properties = new QDockWidget(tr("Propriedades"), this);
    properties->setObjectName("propertiesDock");
    properties->setWidget(new PropertiesPanel(document_));
    addDockWidget(Qt::RightDockWidgetArea, properties);

    auto* messages = new QDockWidget(tr("Mensagens e resultados"), this);
    messages->setObjectName("messagesDock");
    auto* log = new QPlainTextEdit;
    log->setObjectName("messages");
    log->setReadOnly(true);
    log->setPlainText(tr("Versão %1, commit %2")
                          .arg(build::kVersion, QString::fromLatin1(build::kCommit).left(10)));
    bottom_ = new QTabWidget;
    bottom_->setObjectName("bottomTabs");
    results_ = new QTextEdit;
    results_->setObjectName("results");
    results_->setReadOnly(true);
    bottom_->addTab(log, tr("Mensagens"));
    bottom_->addTab(results_, tr("Resultados"));
    messages->setWidget(bottom_);
    addDockWidget(Qt::BottomDockWidgetArea, messages);
    resizeDocks({messages}, {220}, Qt::Vertical);

    document_->confirm = [this](const QString& question) {
        return QMessageBox::question(this, tr("Confirmar"), question) == QMessageBox::Yes;
    };
    confirmDiscard = [this] {
        return QMessageBox::question(this, tr("Alterações não salvas"),
                                     tr("Descartar as alterações que não foram salvas?"),
                                     QMessageBox::Discard | QMessageBox::Cancel,
                                     QMessageBox::Cancel) == QMessageBox::Discard;
    };
    connect(document_, &Document::message, this, [this, log](const QString& text) {
        log->appendPlainText(text);
        bottom_->setCurrentIndex(0);  // uma mensagem nova não pode ficar escondida
    });
    connect(document_, &Document::resultsChanged, this, &MainWindow::showResults);
    connect(document_, &Document::changed, this, &MainWindow::updateState);
    connect(document_, &Document::changed, this, &MainWindow::reportProblems);

    buildActions();

    auto* position = new QLabel;
    position->setObjectName("cursorPosition");
    statusBar()->addPermanentWidget(position);
    connect(canvas_, &Canvas::cursorMoved, position, [position](double x) {
        position->setText(QString("X = %1 m").arg(x, 0, 'f', 2).replace('.', ','));
    });
    statusBar()->showMessage(tr("Roda do mouse: zoom. Botão direito ou do meio: mover a vista."));
    updateState();
}

void MainWindow::buildActions() {
    const auto action = [this](const QString& text, const char* name, const QList<QKeySequence>& keys,
                               std::function<void()> run) {
        auto* a = new QAction(text, this);
        a->setObjectName(name);
        a->setShortcuts(keys);
        connect(a, &QAction::triggered, this, [run] { run(); });
        return a;
    };
    const auto discardOk = [this] { return !document_->isModified() || confirmDiscard(); };

    auto* file = menuBar()->addMenu(tr("&Arquivo"));
    file->addAction(action(tr("&Novo"), "actionNew", {QKeySequence(Qt::CTRL | Qt::Key_N)}, [this, discardOk] {
        if (discardOk()) document_->reset();
    }));
    file->addAction(action(tr("&Abrir..."), "actionOpen", {QKeySequence(Qt::CTRL | Qt::Key_O)}, [this, discardOk] {
        if (!discardOk()) return;
        const QString path = QFileDialog::getOpenFileName(this, tr("Abrir projeto"), {}, tr("Projeto (*.viga)"));
        if (!path.isEmpty() && openProject(path)) return;
    }));
    file->addAction(action(tr("&Salvar"), "actionSave", {QKeySequence(Qt::CTRL | Qt::Key_S)},
                           [this] { saveProject(false); }));
    file->addAction(action(tr("Salvar &como..."), "actionSaveAs", {}, [this] { saveProject(true); }));
    file->addSeparator();
    file->addAction(action(tr("Sai&r"), "actionQuit", {QKeySequence(Qt::CTRL | Qt::Key_Q)}, [this] { close(); }));

    auto* edit = menuBar()->addMenu(tr("&Editar"));
    auto* undo = document_->undoStack()->createUndoAction(this, tr("Desfazer"));
    undo->setObjectName("actionUndo");
    undo->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Z));
    auto* redo = document_->undoStack()->createRedoAction(this, tr("Refazer"));
    redo->setObjectName("actionRedo");
    redo->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_Y), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z)});
    auto* remove = action(tr("Excluir"), "actionDelete", {QKeySequence(Qt::Key_Delete)},
                          [this] { document_->deleteSelection(); });
    // Texto fixo na barra, com o atalho; o menu mostra a ação a desfazer.
    undo->setIconText(tr("Desfazer (Ctrl+Z)"));
    redo->setIconText(tr("Refazer (Ctrl+Y)"));
    remove->setIconText(tr("Excluir (Del)"));
    edit->addActions({undo, redo, remove});

    auto* view = menuBar()->addMenu(tr("E&xibir"));
    auto* zoomIn = action(tr("Ampliar"), "actionZoomIn", {QKeySequence(Qt::CTRL | Qt::Key_Plus),
                          QKeySequence(Qt::CTRL | Qt::Key_Equal)}, [this] { canvas_->zoom(1.25); });
    auto* zoomOut = action(tr("Reduzir"), "actionZoomOut", {QKeySequence(Qt::CTRL | Qt::Key_Minus)},
                           [this] { canvas_->zoom(0.8); });
    auto* fit = action(tr("Enquadrar"), "actionFit", {QKeySequence(Qt::Key_F)}, [this] { canvas_->fitToModel(); });
    fit->setIconText(tr("Enquadrar (F)"));  // texto do botão na barra
    view->addActions({zoomIn, zoomOut, fit});

    auto* props = menuBar()->addMenu(tr("&Propriedades"));
    const auto library = [this](LibraryDialog::Kind kind) {
        auto* dialog = new LibraryDialog(document_, kind, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->open();
    };
    props->addAction(action(tr("&Materiais..."), "actionMaterials", {},
                            [library] { library(LibraryDialog::Kind::Materials); }));
    props->addAction(action(tr("&Seções..."), "actionSections", {},
                            [library] { library(LibraryDialog::Kind::Sections); }));

    auto* calculate = action(tr("Calcular"), "actionAnalyze", {QKeySequence(Qt::Key_F5)},
                             [this] { document_->analyze(); });
    calculate->setIconText(tr("Calcular (F5)"));
    menuBar()->addMenu(tr("A&nalisar"))->addAction(calculate);

    auto* plots = new QActionGroup(this);
    const auto plot = [&](const QString& text, const char* name, Qt::Key key, Plot value) {
        auto* a = action(text, name, {QKeySequence(key)}, [this, value] { showPlot(value); });
        a->setCheckable(true);
        plots->addAction(a);
        plotActions_[static_cast<int>(value)] = a;
        return a;
    };
    plot(tr("Estrutura (1)"), "plotStructure", Qt::Key_1, Plot::Structure)->setChecked(true);
    plot(tr("DEC (2)"), "plotShear", Qt::Key_2, Plot::Shear);
    plot(tr("DMF (3)"), "plotMoment", Qt::Key_3, Plot::Moment);
    view->addSeparator();
    view->addActions(plots->actions());

    auto* help = menuBar()->addMenu(tr("A&juda"));
    auto* audit = action(tr("Estado da auditoria"), "actionAudit", {}, [this] {
        auto* dialog = new AuditDialog(auditDir_, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->open();
    });
    help->addAction(audit);
    help->addAction(action(tr("Sobre"), "actionAbout", {}, [this] {
        auto* box = new QMessageBox(QMessageBox::Information, tr("Sobre"),
            tr("Análise de Vigas %1\n\nUsa a biblioteca Qt %2 sob a licença LGPL v3.\n"
               "Textos das licenças na pasta \"licencas\".").arg(build::kVersion, qVersion()),
            QMessageBox::Ok, this);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->open();
    }));

    auto* toolbar = addToolBar(tr("Principal"));
    toolbar->setObjectName("mainToolBar");
    auto* tools = new QActionGroup(this);
    const auto tool = [&](const QString& text, const char* name, Qt::Key key, Canvas::Tool t) {
        auto* a = action(text, name, {QKeySequence(key)}, [this, t] { canvas_->setTool(t); });
        a->setCheckable(true);
        tools->addAction(a);
        toolbar->addAction(a);
        return a;
    };
    tool(tr("Selecionar (S)"), "toolSelect", Qt::Key_S, Canvas::Tool::Select)->setChecked(true);
    tool(tr("Nó (N)"), "toolNode", Qt::Key_N, Canvas::Tool::AddNode);
    tool(tr("Elemento (E)"), "toolElement", Qt::Key_E, Canvas::Tool::AddElement);
    toolbar->addSeparator();
    tool(tr("Apoio (A)"), "toolSupport", Qt::Key_A, Canvas::Tool::AddSupport);
    tool(tr("Rótula (R)"), "toolHinge", Qt::Key_R, Canvas::Tool::AddHinge);
    tool(tr("Força (P)"), "toolForce", Qt::Key_P, Canvas::Tool::AddForce);
    tool(tr("Momento (M)"), "toolMoment", Qt::Key_M, Canvas::Tool::AddMoment);
    tool(tr("Distribuída (Q)"), "toolDistributed", Qt::Key_Q, Canvas::Tool::AddDistributed);

    toolbar->addSeparator();
    toolbar->addAction(calculate);
    toolbar->addSeparator();
    toolbar->addActions(plots->actions());

    addToolBarBreak();
    toolbar = addToolBar(tr("Edição"));
    toolbar->setObjectName("editToolBar");
    toolbar->addActions({undo, redo, remove});
    toolbar->addSeparator();
    toolbar->addAction(fit);
    toolbar->addSeparator();

    snapBox_ = new QCheckBox(tr("Snap"));
    snapBox_->setObjectName("snapEnabled");
    spacingBox_ = new QComboBox;
    spacingBox_->setObjectName("gridSpacing");
    spacingBox_->setEditable(true);
    spacingBox_->setInsertPolicy(QComboBox::NoInsert);
    spacingBox_->addItems({"1", "0,5", "0,25", "0,1"});
    toolbar->addWidget(snapBox_);
    toolbar->addWidget(new QLabel(tr("  Grade (m): ")));
    toolbar->addWidget(spacingBox_);
    toolbar->addSeparator();

    supportBox_ = new QComboBox;
    supportBox_->setObjectName("supportType");
    supportBox_->addItems({tr("Móvel"), tr("Articulado"), tr("Engaste"), tr("Guiado")});
    supportBox_->setCurrentIndex(1);
    supportOptions_ = {toolbar->addWidget(new QLabel(tr("  Tipo de apoio: "))), toolbar->addWidget(supportBox_)};
    loadEdit_ = new QLineEdit("10");
    loadEdit_->setObjectName("newLoadValue");
    loadEdit_->setMaximumWidth(80);
    senseBox_ = new QComboBox;
    senseBox_->setObjectName("newLoadSense");
    auto* unit = new QLabel;
    unit->setObjectName("newLoadUnit");
    loadOptions_ = {toolbar->addWidget(new QLabel(tr("  Valor: "))), toolbar->addWidget(loadEdit_),
                    toolbar->addWidget(unit), toolbar->addWidget(senseBox_)};
    unitLabel_ = loadOptions_[2];
    auto* slider = new QSlider(Qt::Horizontal);
    slider->setObjectName("diagramScale");
    slider->setRange(25, 300);
    slider->setValue(100);
    slider->setMaximumWidth(160);
    scaleOptions_ = {toolbar->addSeparator(), toolbar->addWidget(new QLabel(tr("  Escala do diagrama: "))),
                     toolbar->addWidget(slider)};
    for (auto* a : scaleOptions_) a->setVisible(false);
    connect(slider, &QSlider::valueChanged, this, [this](int v) { canvas_->setDiagramScale(v / 100.0); });
    // Escolher uma ferramenta de desenho volta para a estrutura.
    connect(tools, &QActionGroup::triggered, this, [this] { showPlot(Plot::Structure); });
    connect(supportBox_, &QComboBox::currentIndexChanged, this, [this] { updateToolOptions(); });
    connect(senseBox_, &QComboBox::currentIndexChanged, this, [this] { updateToolOptions(); });
    connect(loadEdit_, &QLineEdit::textChanged, this, [this] { updateToolOptions(); });
    connect(tools, &QActionGroup::triggered, this, [this] { updateToolOptions(); });
    updateToolOptions();

    connect(snapBox_, &QCheckBox::toggled, this,
            [this](bool on) { document_->setSnap(on, document_->snap().spacing); });
    const auto applySpacing = [this] {
        const auto v = units::parseDecimal(spacingBox_->currentText().toStdString());
        if (v && *v > 0) document_->setSnap(document_->snap().enabled, *v);
        else {
            emit document_->message(tr("Espaçamento de grade inválido."));
            updateState();
        }
    };
    connect(spacingBox_, &QComboBox::textActivated, this, applySpacing);
    connect(spacingBox_->lineEdit(), &QLineEdit::editingFinished, this, applySpacing);
}

bool MainWindow::showPlot(Plot plot) {
    const bool available = plot == Plot::Structure || document_->results() || document_->analyze();
    if (!available) plot = Plot::Structure;
    if (plot != Plot::Structure) {
        canvas_->setTool(Canvas::Tool::Select);
        findChild<QAction*>("toolSelect")->setChecked(true);
        updateToolOptions();
    }
    canvas_->setPlot(plot);
    plotActions_[static_cast<int>(plot)]->setChecked(true);
    for (auto* a : scaleOptions_) a->setVisible(plot != Plot::Structure);
    return available;
}

void MainWindow::showResults() {
    // Sem resultados não há diagrama.
    if (!document_->results() && canvas_->plot() != Plot::Structure) showPlot(Plot::Structure);
    if (const auto& results = document_->results()) {
        results_->setHtml(resultsHtml(*results));
        bottom_->setCurrentWidget(results_);
    } else if (!results_->toPlainText().isEmpty()) {
        results_->setPlainText(tr("O modelo mudou ou não pôde ser calculado. Use Calcular (F5)."));
    }
}

void MainWindow::updateToolOptions() {
    const auto tool = canvas_->tool();
    const bool load = tool == Canvas::Tool::AddForce || tool == Canvas::Tool::AddMoment ||
                      tool == Canvas::Tool::AddDistributed;
    for (auto* a : supportOptions_) a->setVisible(tool == Canvas::Tool::AddSupport);
    for (auto* a : loadOptions_) a->setVisible(load);

    const model::Support types[] = {model::kRoller, model::kPinned, model::kFixed, model::kGuided};
    canvas_->supportType = types[supportBox_->currentIndex()];

    // As opções de sentido dependem do tipo de carga.
    const bool moment = tool == Canvas::Tool::AddMoment;
    if (senseBox_->count() == 0 || senseBox_->itemData(0).toBool() != moment) {
        const QSignalBlocker block(senseBox_);
        senseBox_->clear();
        if (moment) {
            senseBox_->addItem(tr("Anti-horário"), true);
            senseBox_->addItem(tr("Horário"), false);
        } else {
            senseBox_->addItem(tr("Para baixo"), false);
            senseBox_->addItem(tr("Para cima"), true);
        }
    }
    qobject_cast<QLabel*>(static_cast<QToolBar*>(unitLabel_->parent())->widgetForAction(unitLabel_))
        ->setText(moment ? " kN·m " : tool == Canvas::Tool::AddDistributed ? " kN/m " : " kN ");

    const auto v = units::parseDecimal(loadEdit_->text().toStdString());
    if (v && *v > 0) canvas_->loadValue = (senseBox_->currentData().toBool() ? 1 : -1) * *v * 1000;
    else canvas_->loadValue.reset();
}

// Avisa uma vez cada situação que impedirá a análise.
void MainWindow::reportProblems() {
    QStringList now;
    for (const auto& text : document_->model().diagnose()) now << QString::fromStdString(text);
    for (const auto& text : now)
        if (!problems_.contains(text)) emit document_->message(tr("Atenção: %1").arg(text));
    problems_ = now;
}

bool MainWindow::openProject(const QString& path) {
    if (!document_->open(path)) return false;
    canvas_->fitToModel();
    return true;
}

bool MainWindow::saveProject(bool askPath) {
    QString path = document_->filePath();
    if (askPath || path.isEmpty()) {
        path = QFileDialog::getSaveFileName(this, tr("Salvar projeto"), {}, tr("Projeto (*.viga)"));
        if (path.isEmpty()) return false;
        if (!path.endsWith(".viga", Qt::CaseInsensitive)) path += ".viga";
    }
    return document_->save(path);
}

void MainWindow::updateState() {
    const QString name = document_->filePath().isEmpty() ? tr("sem nome")
                                                         : QFileInfo(document_->filePath()).fileName();
    setWindowTitle(tr("Análise de Vigas %1 — %2%3")
                       .arg(build::kVersion, name, document_->isModified() ? "*" : ""));
    if (!snapBox_) return;
    const QSignalBlocker a(snapBox_), b(spacingBox_), c(spacingBox_->lineEdit());
    snapBox_->setChecked(document_->snap().enabled);
    spacingBox_->setEditText(QString::fromStdString(units::formatDecimal(document_->snap().spacing)));
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (!document_->isModified() || confirmDiscard()) event->accept();
    else event->ignore();
}
}
