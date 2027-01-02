#include "ui/MainWindow.h"
#include "ui/PasteBar.h"
#include "ui/SnapButton.h"

#include "BuildInfo.h"
#include "core/units/Number.h"
#include "core/foundations/FootingDesign.h"
#include "ui/ConsiderationsPanel.h"
#include "ui/ResultsTable.h"
#include "ui/Session.h"
#include "ui/Changes.h"
#include "ui/ColumnDialog.h"
#include "ui/DetailDialog.h"
#include "ui/GroupPanel.h"
#include "ui/ColumnLinesDialog.h"
#include "ui/FloorTypeDialog.h"
#include "ui/UnderlayDialog.h"
#include "ui/FootingDialog.h"
#include "ui/GroundBeamDialog.h"
#include "ui/HotkeyDialog.h"
#include "ui/Hotkeys.h"
#include "ui/CalcSummary.h"
#include "ui/Pending.h"
#include "core/concrete/Reference.h"
#include "ui/MaterialList.h"
#include "ui/PurchaseDialog.h"
#include "ui/SheetExport.h"
#include "ui/SizingDialog.h"
#include "ui/StudyDialog.h"
#include "ui/ActionDialogs.h"
#include "ui/AnalysisDialog.h"
#include "ui/AuditDialog.h"
#include "ui/LibraryDialog.h"
#include "ui/PropertiesPanel.h"
#include "ui/Report.h"
#include "ui/ResultsText.h"
#include "ui/RoofDialog.h"
#include "ui/SlabDialog.h"
#include "ui/StairDialog.h"
#include "ui/JointDialog.h"
#include "ui/SteelDialog.h"
#include "ui/WorkDialog.h"

#include <QVBoxLayout>
#include <QAbstractButton>
#include <QAction>
#include <QActionGroup>
#include <QCheckBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QDialogButtonBox>
#include <QDialog>
#include <QCloseEvent>
#include <QComboBox>
#include <QDockWidget>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QGuiApplication>
#include <QFileInfo>
#include <QLabel>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenuBar>
#include <QApplication>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QSlider>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabWidget>
#include <QTextBrowser>
#include <QTextEdit>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QTabBar>
#include <QMenu>
#include <QTimer>
#include <QDir>

// Fora do namespace: exigência do Q_INIT_RESOURCE em biblioteca estática.
static void loadResources() { Q_INIT_RESOURCE(app); }

namespace viga::ui {
// A biblioteca gravada quando o programa se chamava AnaliseDeVigas é copiada
// para a pasta nova; a antiga fica como está.
static void keepOldLibrary(const QString& data) {
    const QString old = QDir(data).absoluteFilePath("../AnaliseDeVigas/biblioteca.viga");
    const QString now = data + "/biblioteca.viga";
    if (QFileInfo::exists(now) || !QFileInfo::exists(old)) return;
    QDir().mkpath(data);
    QFile::copy(old, now);
}

// Muda quando os painéis mudam: um leiaute antigo não é aplicado sobre os novos.
static constexpr int kLayout = 42;

MainWindow::MainWindow(QString auditDir, QWidget* parent)
    : QMainWindow(parent), auditDir_(std::move(auditDir)),
      document_(new Document(this)), canvas_(new Canvas(document_)), view3d_(new View3D(document_)) {
    loadResources();
    setWindowIcon(QIcon(":/app.png"));
    resize(1100, 700);
    const QString data = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (!data.isEmpty()) {
        document_->libraryPath = data + "/biblioteca.viga";
        keepOldLibrary(data);
    }
    // A faixa de aviso fica acima do desenho, sem encobrir nada.
    auto* central = new QWidget;
    auto* stack = new QVBoxLayout(central);
    stack->setContentsMargins(0, 0, 0, 0);
    stack->setSpacing(0);
    const std::pair<Canvas::Alert, const char*> alerts[] = {{Canvas::Alert::Buckling, "overloadBanner"},
                                                            {Canvas::Alert::Stress, "stressBanner"},
                                                            {Canvas::Alert::Deflection, "deflectionBanner"}};
    for (const auto& [type, name] : alerts) {
        auto* label = new QLabel;
        label->setObjectName(name);
        label->setWordWrap(true);
        label->setAlignment(Qt::AlignCenter);
        label->setStyleSheet(QString("background:%1; color:white; font-weight:bold; padding:3px;")
                                 .arg(Canvas::alertColor(type).name()));
        label->hide();
        stack->addWidget(label);
        banners_[static_cast<int>(type)] = label;
    }
    hiddenBanner_ = new QLabel(tr("Avisos ocultos: há barras que não passam (a aba Resultados lista quais)."));
    hiddenBanner_->setObjectName("hiddenAlertsBanner");
    hiddenBanner_->setAlignment(Qt::AlignCenter);
    hiddenBanner_->setStyleSheet("color:#6b4a80; padding:1px;");
    hiddenBanner_->hide();
    stack->addWidget(hiddenBanner_);
    spatialBanner_ = new QLabel(tr("Estrutura 3D. Depois de calcular, marque N, V, T ou M para ver os diagramas e "
                                   "passe o mouse numa barra para ler os esforços no ponto."));
    spatialBanner_->setObjectName("spatialBanner");
    spatialBanner_->setWordWrap(true);
    spatialBanner_->setAlignment(Qt::AlignCenter);
    spatialBanner_->setStyleSheet("background:#4a5568; color:white; padding:3px;");
    spatialBanner_->hide();
    stack->addWidget(spatialBanner_);
    groupBanner_ = new QLabel;
    groupBanner_->setObjectName("hiddenGroupsBanner");
    groupBanner_->setWordWrap(true);
    groupBanner_->setAlignment(Qt::AlignCenter);
    groupBanner_->setStyleSheet("background:#eef3fb; color:#23406b; padding:2px;");
    groupBanner_->hide();
    connect(groupBanner_, &QLabel::linkActivated, this, [this] { document_->showEverything(); });
    stack->addWidget(groupBanner_);
    // Um painel solto por engano (clique duplo no título) fica por cima do desenho e esconde o pé dele.
    looseBanner_ = new QLabel;
    looseBanner_->setObjectName("looseDockBanner");
    looseBanner_->setWordWrap(true);
    looseBanner_->setAlignment(Qt::AlignCenter);
    looseBanner_->setStyleSheet("background:#fdf3d7; color:#5a4408; padding:3px;");
    looseBanner_->hide();
    connect(looseBanner_, &QLabel::linkActivated, this, [this] {
        for (auto* dock : findChildren<QDockWidget*>())
            if (covering(dock)) dock->setFloating(false);
        updateLoose();
    });
    stack->addWidget(looseBanner_);
    // O que os diagramas mostram; só aparece depois de calcular com combinações. Fica
    // junto do desenho, e não nas barras, que em tela estreita escondem o fim.
    shownBar_ = new QWidget;
    auto* shownLine = new QHBoxLayout(shownBar_);
    shownLine->setContentsMargins(6, 2, 6, 2);
    shownBox_ = new QComboBox;
    shownBox_->setObjectName("shownCombination");
    shownBox_->setMinimumContentsLength(34);
    shownBox_->setMaxVisibleItems(30);
    shownBox_->setToolTip(tr("Combinação mostrada na tela, nos diagramas e nos resultados. O dimensionamento usa sempre "
                             "todas as combinações últimas."));
    shownLine->addWidget(new QLabel(tr("Combinação na tela:")));
    shownLine->addWidget(shownBox_);
    shownLine->addStretch(1);
    shownBar_->hide();
    stack->addWidget(shownBar_);
    connect(shownBox_, &QComboBox::activated, this, [this](int index) {
        if (!document_->showCombination(shownBox_->itemData(index).toInt())) updateShown();
    });
    pasteBar_ = new PasteBar(document_);
    stack->addWidget(pasteBar_);
    views_ = new QStackedWidget;
    views_->addWidget(canvas_);
    views_->addWidget(view3d_);
    stack->addWidget(views_, 1);
    setCentralWidget(central);

    auto* properties = new QDockWidget(tr("Propriedades"), this);
    properties->setObjectName("propertiesDock");
    panel_ = new PropertiesPanel(document_);
    connect(panel_, &PropertiesPanel::detailRequested, this, [this] { openDetail(); }, Qt::QueuedConnection);
    connect(panel_, &PropertiesPanel::slabsRequested, this, [this] { openSlabs(); }, Qt::QueuedConnection);
    connect(panel_, &PropertiesPanel::footingsRequested, this, [this] { openFootings(); }, Qt::QueuedConnection);
    connect(panel_, &PropertiesPanel::worksRequested, this, [this] { openWorks(); }, Qt::QueuedConnection);
    connect(panel_, &PropertiesPanel::stairsRequested, this, [this] { openStairs(); }, Qt::QueuedConnection);
    view3d_->canvas()->setOptions(canvas_);
    connect(panel_, &PropertiesPanel::newSupportChanged, this,
            [this](const model::Support& support) { canvas_->supportType = support; });
    auto* scroll = new QScrollArea;  // o painel pode ser mais alto que a janela
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setMinimumWidth(312);
    scroll->setWidget(panel_);
    properties->setWidget(scroll);
    addDockWidget(Qt::RightDockWidgetArea, properties);
    groupDock_ = new QDockWidget(tr("Grupos"), this);
    groupDock_->setObjectName("groupsDock");
    groups_ = new GroupPanel(document_);
    groups_->setObjectName("groupPanel");
    groupDock_->setWidget(groups_);
    addDockWidget(Qt::RightDockWidgetArea, groupDock_);
    tabifyDockWidget(properties, groupDock_);
    properties->raise();
    considerationsDock_ = new QDockWidget(tr("Considerações"), this);
    considerationsDock_->setObjectName("considerationsDock");
    auto* considerations = new ConsiderationsPanel(
        document_, {[this](const std::function<void(solver::Options&)>& edit) { changeOptions(edit); },
                    [this](solver::AnalysisType type) { chooseAnalysis(type); },
                    [this](const char* name) {
                        if (auto* a = findChild<QAction*>(name)) a->trigger();
                    }});
    considerations->setObjectName("considerations");
    auto* sheet = new QScrollArea;
    sheet->setWidgetResizable(true);
    sheet->setFrameShape(QFrame::NoFrame);
    sheet->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    sheet->setWidget(considerations);
    considerationsDock_->setWidget(sheet);
    addDockWidget(Qt::RightDockWidgetArea, considerationsDock_);
    tabifyDockWidget(groupDock_, considerationsDock_);
    properties->raise();
    connect(panel_, &PropertiesPanel::newGroupRequested, this, [this] {
        groupDock_->show();
        groupDock_->raise();
        groups_->createGroup();
    }, Qt::QueuedConnection);
    connect(document_, &Document::visibilityChanged, this, &MainWindow::updateGroupBanner);
    connect(document_, &Document::changed, this, &MainWindow::updateGroupBanner);
    connect(document_, &Document::selectionChanged, this, [this, properties] {
        const bool chosen = !document_->selectedElements().isEmpty() || !document_->selectedNodes().isEmpty();
        if (chosen && properties->isHidden())
            statusBar()->showMessage(tr("O painel de propriedades está fechado: tecle F4 para mudar seção, material ou apoio."), 8000);
    });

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
    table_ = new ResultsTable(document_, [this](const Pending& item) { goToPending(item); });
    table_->setObjectName("tableTab");
    bottom_->addTab(table_, tr("Tabela"));
    // A tabela só é montada quando está à vista.
    const auto fillTable = [this] {
        if (bottom_->currentWidget() == table_) table_->refresh();
    };
    connect(document_, &Document::resultsChanged, this, fillTable);
    connect(document_, &Document::changed, this, fillTable);
    connect(bottom_, &QTabWidget::currentChanged, this, fillTable);
    pending_ = new PendingPanel(document_);
    bottom_->addTab(pending_, tr("O que falta"));
    connect(pending_, &PendingPanel::countChanged, this, [this](int fails, int others) {
        bottom_->setTabText(bottom_->indexOf(pending_), fails + others ? tr("O que falta (%1)").arg(fails + others) : tr("O que falta"));
    });
    connect(pending_, &PendingPanel::goTo, this, &MainWindow::goToPending);
    connect(pending_, &PendingPanel::open, this, &MainWindow::openPending);
    takeoff_ = new QTextBrowser;
    takeoff_->setObjectName("takeoff");
    bottom_->addTab(takeoff_, tr("Quantitativo de materiais"));
    cutting_ = new QTextBrowser;
    cutting_->setObjectName("cutting");
    bottom_->addTab(cutting_, tr("Corte do aço"));
    for (auto* view : {takeoff_, cutting_}) {
        view->setOpenLinks(false);  // os atalhos abrem a janela de preços
        connect(view, &QTextBrowser::anchorClicked, this, [this](const QUrl& link) {
            if (link.toString() == "lista") return void(exportMaterials());
            if (link.toString() != "paredes") return openPurchase();
            auto p = document_->purchase();
            p.typedWalls = !p.typedWalls;
            document_->setPurchase(p);
        });
    }
    auto* lower = new QWidget;
    auto* stacked = new QVBoxLayout(lower);
    stacked->setContentsMargins(0, 0, 0, 0), stacked->setSpacing(0);
    summary_ = new CalcSummary(document_);
    connect(summary_, &QPushButton::clicked, this, [this] { bottom_->setCurrentWidget(pending_); });
    stacked->addWidget(summary_), stacked->addWidget(bottom_, 1);
    messages->setWidget(lower);
    addDockWidget(Qt::BottomDockWidgetArea, messages);
    watchDocks();
    resizeDocks({messages}, {170}, Qt::Vertical);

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
    connect(document_, &Document::resultsChanged, pending_, &PendingPanel::refresh);
    connect(document_, &Document::changed, pending_, &PendingPanel::refresh);
    // Depois da lista, que já traz tudo verificado.
    for (auto signal : {&Document::resultsChanged, &Document::changed}) connect(document_, signal, this, [this] { summary_->refresh(pending_->items()); });
    connect(document_, &Document::analysisChanged, this, &MainWindow::syncAnalysis);
    connect(document_, &Document::changed, this, &MainWindow::updateState);
    connect(document_, &Document::changed, this, &MainWindow::reportProblems);
    connect(document_, &Document::changed, this, &MainWindow::showTakeoff);
    connect(document_, &Document::resultsChanged, this, &MainWindow::showTakeoff);
    connect(bottom_, &QTabWidget::currentChanged, this, &MainWindow::showTakeoff);

    showTakeoff();
    buildActions();
    connect(pasteBar_, &PasteBar::done, this, [this] { focusDrawing(); });
    connect(view3d_->canvas(), &Canvas3D::pasteTyped, pasteBar_, &PasteBar::type);
    connect(canvas_, &Canvas::pasteTyped, pasteBar_, &PasteBar::type);

    auto* position = new QLabel;
    position->setObjectName("cursorPosition");
    statusBar()->addPermanentWidget(position);
    connect(canvas_, &Canvas::cursorMoved, position, [position](double x, double y) {
        position->setText(QString("X = %1 m   Z = %2 m").arg(x, 0, 'f', 2).arg(y, 0, 'f', 2).replace('.', ','));
    });
    connect(view3d_->canvas(), &Canvas3D::cursorMoved, position, [position](double x, double y, double z) {
        position->setText(QString("X = %1 m   Y = %2 m   Z = %3 m")
                              .arg(x, 0, 'f', 2).arg(y, 0, 'f', 2).arg(z, 0, 'f', 2).replace('.', ','));
    });
    connect(document_, &Document::changed, this, [this] { adaptToModel(false); });
    // Os botões DEC, DMF e DEN acompanham o que está marcado na vista 3D.
    connect(view3d_->canvas(), &Canvas3D::diagramsChanged, this, [this] {
        if (view3d_->canvas()->diagrams()) hideShape();  // diagramas e modo não se misturam
        if (view3d_->canvas()->diagrams() || view3d_->canvas()->showDeformed()) leaveSkeleton();
        if (!document_->model().spatial()) return;
        const unsigned shown = view3d_->canvas()->diagrams();
        const Plot plot = shown == Canvas3D::ShearForce      ? Plot::Shear
                          : shown == Canvas3D::BendingMoment ? Plot::Moment
                          : shown == Canvas3D::AxialForce    ? Plot::Axial
                          : !shown && view3d_->canvas()->showDeformed() ? Plot::Deformed
                                                             : Plot::Structure;
        plotActions_[static_cast<int>(plot)]->setChecked(true);
    });
    buildButtonCommands();
    hotkeys_ = new Hotkeys(this);  // por último: conhece todas as ações
    statusBar()->showMessage(tr("Roda do mouse: zoom. Botão direito ou do meio: mover a vista."));
    updateState();
}

void MainWindow::startMotion(bool mirror) {
    // A ferramenta de seleção cancela o que estiver em andamento, sem perder o que foi selecionado.
    findChild<QAction*>("toolSelect")->trigger();
    if (!spatialView()) showPlot(Plot::Structure);
    if (mirror ? document_->startMirror() : document_->startTurn()) focusDrawing();
}

void MainWindow::startPaste() {
    if (!document_->hasClipboard()) {
        document_->startPaste();  // só para avisar que não há nada copiado
        return;
    }
    findChild<QAction*>("toolSelect")->trigger();  // cancela o que estiver em andamento
    if (!spatialView()) showPlot(Plot::Structure);
    document_->startPaste();
    focusDrawing();
}

void MainWindow::focusDrawing() {
    if (spatialView()) view3d_->canvas()->setFocus();
    else canvas_->setFocus();
}

void MainWindow::buildActions() {
    const auto action = [this](const QString& text, const char* name, const QList<QKeySequence>& keys,
                               std::function<void()> run) {
        auto* a = new QAction(text, this);
        a->setObjectName(name);
        a->setShortcuts(keys);
        connect(a, &QAction::triggered, this, [run] { run(); });
        addAction(a);  // o atalho vale mesmo com a barra da etapa escondida
        return a;
    };
    const auto discardOk = [this] { return !document_->isModified() || confirmDiscard(); };

    auto* file = menuBar()->addMenu(tr("&Arquivo"));
    file->addAction(action(tr("&Novo"), "actionNew", {QKeySequence(Qt::CTRL | Qt::Key_N)}, [this, discardOk] {
        if (!discardOk()) return;
        document_->reset();
        adaptToModel(true);
    }));
    file->addAction(action(tr("&Abrir..."), "actionOpen", {QKeySequence(Qt::CTRL | Qt::Key_O)}, [this, discardOk] {
        if (!discardOk()) return;
        // Começa na pasta do último projeto.
        const QStringList recent = session_ ? session_->recent() : QStringList();
        const QString from = recent.isEmpty() ? QString() : QFileInfo(recent.first()).absolutePath();
        const QString path = QFileDialog::getOpenFileName(this, tr("Abrir projeto"), from,
                                                          tr("Projeto (*.viga);;Robot (*.rtd *.rtb)"));
        if (path.endsWith(".rtd", Qt::CaseInsensitive) || path.endsWith(".rtb", Qt::CaseInsensitive)) importRobot(path);
        else if (!path.isEmpty()) openProject(path);
    }));
    recentMenu_ = file->addMenu(tr("Abrir &recentes"));
    recentMenu_->setObjectName("recentMenu");
    recentMenu_->setEnabled(false);
    connect(recentMenu_, &QMenu::aboutToShow, this, [this] { fillRecent(); });
    examplesFolder_ = QCoreApplication::applicationDirPath() + "/exemplos";
    exampleMenu_ = file->addMenu(tr("Abrir &exemplo"));
    exampleMenu_->setObjectName("exampleMenu");
    exampleMenu_->setToolTipsVisible(true);
    connect(exampleMenu_, &QMenu::aboutToShow, this, [this] { fillExamples(); });
    file->addAction(action(tr("&Importar do Robot..."), "actionImportRobot", {}, [this, discardOk] {
        if (discardOk()) importRobot();
    }));
    file->addAction(action(tr("Planta de &fundo (DXF)..."), "actionUnderlay", {}, [this] {
        auto* dialog = showUnderlays();
        if (document_->underlays().empty()) dialog->add();
    }));
    file->addAction(action(tr("&Salvar"), "actionSave", {QKeySequence(Qt::CTRL | Qt::Key_S)},
                           [this] { saveProject(false); }));
    file->addAction(action(tr("Salvar &como..."), "actionSaveAs", {}, [this] { saveProject(true); }));
    file->addSeparator();
    file->addAction(action(tr("Exportar &memorial de cálculo (PDF)..."), "actionReport", {},
                           [this] { exportReport(); }));
    file->addAction(action(tr("Exportar pranchas de armação (DXF ou PDF)..."), "actionSheets", {},
                           [this] { exportSheets(); }));
    file->addAction(action(tr("Exportar &lista de materiais e custos (Excel ou PDF)..."), "actionMaterials", {},
                           [this] { exportMaterials(); }));
    file->addAction(action(tr("Exportar resultados para &planilha (CSV)..."), "actionCsv", {},
                           [this] { exportCsv(); }));
    file->addSeparator();
    file->addAction(action(tr("Sai&r"), "actionQuit", {QKeySequence(Qt::CTRL | Qt::Key_Q)}, [this] { close(); }));

    auto* edit = menuBar()->addMenu(tr("&Editar"));
    auto* undo = document_->undoStack()->createUndoAction(this, tr("Desfazer"));
    undo->setObjectName("actionUndo");
    undo->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Z));
    addAction(undo);
    auto* redo = document_->undoStack()->createRedoAction(this, tr("Refazer"));
    redo->setObjectName("actionRedo");
    redo->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_Y), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z)});
    addAction(redo);
    auto* remove = action(tr("Excluir"), "actionDelete", {QKeySequence(Qt::Key_Delete)},
                          [this] { document_->deleteSelection(); });
    // Texto fixo na barra, com o atalho; o menu mostra a ação a desfazer.
    undo->setIconText(tr("Desfazer (Ctrl+Z)"));
    redo->setIconText(tr("Refazer (Ctrl+Y)"));
    remove->setIconText(tr("Excluir (Del)"));
    edit->addActions({undo, redo, remove});
    edit->addSeparator();
    auto* copy = action(tr("Copiar"), "actionCopy", {QKeySequence(Qt::CTRL | Qt::Key_C)},
                        [this] { document_->copySelection(); });
    copy->setIconText(tr("Copiar (Ctrl+C)"));
    auto* paste = action(tr("Colar"), "actionPaste", {QKeySequence(Qt::CTRL | Qt::Key_V)}, [this] { startPaste(); });
    paste->setIconText(tr("Colar (Ctrl+V)"));
    auto* mirror = action(tr("Espelhar"), "actionMirror", {QKeySequence(Qt::CTRL | Qt::Key_E)}, [this] { startMotion(true); });
    mirror->setToolTip(tr("Copia o que está selecionado para o outro lado de um eixo, sem apagar o original."));
    auto* spin = action(tr("Girar cópia"), "actionTurn", {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_E)}, [this] { startMotion(false); });
    spin->setToolTip(tr("Copia o que está selecionado girando em torno de um ponto, sem apagar o original."));
    edit->addActions({copy, paste, mirror, spin});
    edit->addSeparator();
    edit->addAction(action(tr("Selecionar tudo"), "actionSelectAll", {QKeySequence(Qt::CTRL | Qt::Key_A)},
                           [this] {
                               if (!spatialView()) showPlot(Plot::Structure);
                               document_->selectElements();
                               // Tudo mesmo: também os nós e os apoios, para copiar ou excluir.
                               QSet<int> nodes, supports;
                               for (const auto& [id, n] : document_->model().nodes())
                                   if (document_->nodeShown(id)) nodes.insert(id);
                               for (const auto& [id, s] : document_->model().supports())
                                   if (document_->nodeShown(id)) supports.insert(id);
                               document_->select(nodes, document_->selectedElements(), {}, supports);
                           }));
    edit->addAction(action(tr("Selecionar as vigas"), "actionSelectBeams",
                           {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_V)}, [this] {
        if (!spatialView()) showPlot(Plot::Structure);
        document_->selectElements(false);
    }));
    edit->addAction(action(tr("Selecionar os pilares"), "actionSelectColumns",
                           {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_P)}, [this] {
        if (!spatialView()) showPlot(Plot::Structure);
        document_->selectElements(true);
    }));
    edit->addSeparator();
    auto* turn = action(tr("Girar apoio 90°"), "actionRotateSupport", {QKeySequence(Qt::Key_G)}, [this] {
        if (!spatialView()) showPlot(Plot::Structure);
        document_->rotateSupports(document_->selectedSupports() + document_->selectedNodes());
    });
    turn->setIconText(tr("Girar apoio (G)"));
    edit->addAction(turn);
    edit->addSeparator();
    edit->addAction(action(tr("Buscar peça ou comando..."), "actionSearch", {QKeySequence(Qt::CTRL | Qt::Key_F)},
                           [this] { search_->open(); }));

    auto* view = menuBar()->addMenu(tr("E&xibir"));
    auto* zoomIn = action(tr("Ampliar"), "actionZoomIn", {QKeySequence(Qt::CTRL | Qt::Key_Plus),
                          QKeySequence(Qt::CTRL | Qt::Key_Equal)}, [this] {
        if (spatialView()) view3d_->canvas()->zoom(1.25);
        else canvas_->zoom(1.25);
    });
    auto* zoomOut = action(tr("Reduzir"), "actionZoomOut", {QKeySequence(Qt::CTRL | Qt::Key_Minus)},
                           [this] {
        if (spatialView()) view3d_->canvas()->zoom(0.8);
        else canvas_->zoom(0.8);
    });
    auto* fit = action(tr("Enquadrar"), "actionFit", {QKeySequence(Qt::Key_F)}, [this] {
        if (spatialView()) view3d_->canvas()->fit();
        else canvas_->fitToModel();
    });
    fit->setIconText(tr("Enquadrar (F)"));  // texto do botão na barra
    auto* reactions = action(tr("Mostrar reações de apoio"), "actionReactions", {QKeySequence(Qt::Key_V)}, [] {});
    reactions->setIconText(tr("Reações (V)"));
    reactions->setCheckable(true);
    reactions->setChecked(true);
    connect(reactions, &QAction::toggled, this, [this](bool on) {
        canvas_->setShowReactions(on);
        view3d_->canvas()->setShowReactions(on);
    });
    spatialAction_ = action(tr("Vista 3D"), "actionView3d", {QKeySequence(Qt::Key_T)}, [] {});
    spatialAction_->setIconText(tr("Vista 3D (T)"));
    spatialAction_->setCheckable(true);
    // O usuário escolheu: projeto novo ou plano abre nesta vista.
    connect(spatialAction_, &QAction::toggled, this, [this](bool on) {
        flatForPlot_ = false;
        if (setSpatialView(on)) preferSpatial_ = on;
    });
    view->addAction(spatialAction_);
    view->addSeparator();
    view->addActions({zoomIn, zoomOut, fit});
    view->addSeparator();
    view->addAction(reactions);
    auto* values = action(tr("Mostrar valores nos diagramas"), "actionValues", {}, [] {});
    values->setIconText(tr("Valores"));
    values->setToolTip(tr("Desligado: os diagramas aparecem só com as formas e as cores, sem números."));
    values->setCheckable(true);
    values->setChecked(true);
    connect(values, &QAction::toggled, this, [this](bool on) {
        canvas_->setShowValues(on);
        view3d_->canvas()->setShowValues(on);
    });
    auto* warnings = action(tr("Mostrar avisos do que não passou"), "actionAlerts", {}, [] {});
    warnings->setIconText(tr("Avisos"));
    warnings->setToolTip(tr("Desligado: sem faixas, barras destacadas e caixas de tensão, flecha ou flambagem."));
    warnings->setCheckable(true);
    warnings->setChecked(true);
    connect(warnings, &QAction::toggled, this, [this](bool on) {
        canvas_->setShowAlerts(on);
        view3d_->canvas()->setShowAlerts(on);
        showBanners();
    });
    skeletonAction_ = action(tr("Só o esqueleto da estrutura"), "actionSkeleton", {QKeySequence(Qt::Key_K)}, [] {});
    skeletonAction_->setIconText(tr("Esqueleto (K)"));
    skeletonAction_->setToolTip(tr("Só barras, nós e apoios: sem deformada, diagramas, cargas, reações, cores ou avisos. "
                                   "De novo, volta ao que estava."));
    skeletonAction_->setCheckable(true);
    connect(skeletonAction_, &QAction::toggled, this, [this](bool on) { setSkeleton(on); });
    view->addActions({values, warnings, skeletonAction_});
    view->addSeparator();
    // Os painéis fechados no X voltam por aqui, pelo botão da primeira barra ou por F4.
    auto* properties = findChild<QDockWidget*>("propertiesDock");
    propertiesAction_ = action(tr("Painel de propriedades"), "actionProperties", {QKeySequence(Qt::Key_F4)}, [] {});
    propertiesAction_->setIconText(tr("Propriedades (F4)"));
    propertiesAction_->setToolTip(tr("Abre ou fecha o painel da direita: seção, material, apoio e cargas do que está selecionado."));
    propertiesAction_->setCheckable(true);
    propertiesAction_->setChecked(true);
    connect(propertiesAction_, &QAction::triggered, this, [this, properties](bool on) {
        properties->setVisible(on);
        if (on) properties->raise();
        propertiesAction_->setChecked(on);
    });
    // Atrás da aba Grupos também conta como fechado: o botão traz para a frente.
    connect(properties, &QDockWidget::visibilityChanged, propertiesAction_, &QAction::setChecked);
    auto* bottom = findChild<QDockWidget*>("messagesDock")->toggleViewAction();
    bottom->setObjectName("actionMessages");
    addAction(bottom);
    bottom->setText(tr("Painel de mensagens e resultados"));
    view->addActions({propertiesAction_, bottom});
    view->addAction(action(tr("Tabela de resultados"), "actionResultsTable", {}, [this] {
        findChild<QDockWidget*>("messagesDock")->show();
        bottom_->setCurrentWidget(table_);
    }));
    view->addAction(action(tr("Restaurar os painéis"), "actionResetLayout", {}, [this] { resetLayout(); }));
    view->addAction(action(tr("Grupos de barras..."), "actionGroups", {QKeySequence(Qt::CTRL | Qt::Key_G)}, [this] {
        groupDock_->show();
        groupDock_->raise();
    }));
    const std::tuple<const char*, QString, int> kinds[] = {
        {"actionShowBeams", tr("Mostrar vigas"), Document::kBeams},
        {"actionShowColumns", tr("Mostrar pilares"), Document::kColumns},
        {"actionShowSlabs", tr("Mostrar lajes"), Document::kSlabs},
        {"actionShowFootings", tr("Mostrar sapatas"), Document::kFootings},
        {"actionShowStairs", tr("Mostrar escadas e elevadores"), Document::kStairs},
        {"actionShowWorks", tr("Mostrar muros, reservatórios e consolos"), Document::kWorks}};
    for (const auto& [name, text, kind] : kinds) {
        auto* show = action(text, name, {}, [] {});
        show->setCheckable(true);
        show->setChecked(true);
        connect(show, &QAction::triggered, this, [this, kind = kind](bool on) { document_->setKindShown(kind, on); });
        connect(document_, &Document::visibilityChanged, show,
                [this, show, kind = kind] { show->setChecked(document_->kindShown(kind)); });
        view->addAction(show);
    }
    auto* solid = action(tr("Ver com a seção real (3D)"), "actionSolids", {QKeySequence(Qt::Key_W)}, [] {});
    solid->setIconText(tr("Seção real (W)"));
    solid->setCheckable(true);
    solid->setToolTip(tr("Vigas, pilares, lajes, sapatas e escadas com volume, na vista 3D. Cada tipo liga e desliga na barra "
                         "da vista 3D."));
    connect(solid, &QAction::triggered, this, [this](bool on) {
        if (on) leaveSkeleton();
        if (on && !spatialView()) setSpatialView(true);
        view3d_->toggleSolids(on);
    });
    connect(view3d_, &View3D::solidsChanged, solid, [solid](unsigned solids) { solid->setChecked(solids != 0); });
    view->addAction(solid);
    view->addAction(action(tr("Mostrar todos os grupos"), "actionShowAllGroups", {},
                           [this] { document_->showEverything(); }));

    auto* props = menuBar()->addMenu(tr("&Propriedades"));
    const auto library = [this](LibraryDialog::Kind kind) {
        auto* dialog = new LibraryDialog(document_, kind, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->open();
    };
    props->addAction(action(tr("&Materiais..."), "actionLibraryMaterials", {},
                            [library] { library(LibraryDialog::Kind::Materials); }));
    props->addAction(action(tr("&Seções..."), "actionSections", {},
                            [library] { library(LibraryDialog::Kind::Sections); }));

    auto* calculate = action(tr("Calcular"), "actionAnalyze", {QKeySequence(Qt::Key_F5)},
                             [this] { this->calculate(); });
    calculate->setIconText(tr("Calcular (F5)"));
    auto* analyzeMenu = menuBar()->addMenu(tr("A&nalisar"));
    analyzeMenu->addAction(calculate);
    analyzeMenu->addAction(action(tr("Considerações do cálculo"), "actionConsiderations", {}, [this] {
        considerationsDock_->show();
        considerationsDock_->raise();
    }));
    auto* detail = action(tr("Detalhar viga ou pilar..."), "actionDetail", {QKeySequence(Qt::Key_D)},
                          [this] { openDetail(); });
    detail->setIconText(tr("Detalhar (D)"));
    analyzeMenu->addAction(detail);
    auto* all = action(tr("Detalhar tudo"), "actionDetailAll", {QKeySequence(Qt::Key_F6)}, [this] { detailAll(); });
    all->setIconText(tr("Detalhar tudo (F6)"));
    all->setToolTip(tr("Detalha todas as vigas e pilares de concreto com os esforços atuais (F6). Ctrl+Z desfaz."));
    analyzeMenu->addAction(all);
    auto* floors = action(tr("Lajes..."), "actionSlabs", {QKeySequence(Qt::Key_L)}, [this] { openSlabs(); });
    floors->setIconText(tr("Lajes (L)"));
    analyzeMenu->addAction(floors);
    auto* footings = action(tr("Sapatas e blocos sobre estacas..."), "actionFootings", {QKeySequence(Qt::Key_B)}, [this] { openFootings(); });
    footings->setIconText(tr("Fundações (B)"));
    analyzeMenu->addAction(footings);
    auto* lower = action(tr("Descer os apoios até as sapatas"), "actionLowerSupports", {}, [this] { document_->lowerSupports(); });
    lower->setToolTip(tr("Para galpão em que o apoio ficou no nível do chão, com a sapata mais funda: acrescenta o trecho enterrado do pilar, refaz o vento e as sapatas. Ctrl+Z desfaz."));
    analyzeMenu->addAction(lower);
    connect(analyzeMenu, &QMenu::aboutToShow, lower, [this, lower] { lower->setEnabled(!document_->buriedGap().footings.empty()); });
    connect(analyzeMenu, &QMenu::aboutToHide, lower, [lower] { lower->setEnabled(true); }, Qt::QueuedConnection);  // pela tecla, o comando explica
    analyzeMenu->addAction(action(tr("Vigas baldrame..."), "actionGroundBeams", {}, [this] {
        auto* dialog = new GroundBeamDialog(document_, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->open();
    }));
    auto* stairs = action(tr("Escadas e elevadores..."), "actionStairs", {QKeySequence(Qt::Key_U)}, [this] { openStairs(); });
    stairs->setIconText(tr("Escadas (U)"));
    analyzeMenu->addAction(stairs);
    analyzeMenu->addAction(action(tr("Barras de aço (NBR 8800)..."), "actionSteel", {QKeySequence(Qt::CTRL | Qt::Key_B)}, [this] { openSteel(); }));
    analyzeMenu->addAction(action(tr("Ligações metálicas (NBR 8800)..."), "actionJointsSteel", {QKeySequence(Qt::CTRL | Qt::Key_L)}, [this] { openSteelJoints(); }));
    auto* again = action(tr("Refazer ligações que não atendem"), "actionRedoJoints", {}, [this] {
        QProgressDialog progress(tr("Calculando as ligações..."), tr("Parar"), 0, 0, this);
        progress.setWindowModality(Qt::WindowModal);
        progress.setMinimumDuration(400);
        document_->redoJoints([&](int done, int total) {
            progress.setMaximum(total), progress.setValue(done);
            QApplication::processEvents();
            return !progress.wasCanceled();
        });
    });
    again->setToolTip(tr("Procura medidas novas só para as ligações de aço que falham, e para as iguais a elas. As outras não mudam. Ctrl+Z desfaz."));
    analyzeMenu->addAction(again);
    analyzeMenu->addAction(action(tr("Montar cobertura com tesouras..."), "actionRoof", {}, [this] {
        auto* dialog = new RoofDialog(document_, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        connect(dialog, &RoofDialog::created, this, [this] {
            setSpatialView(true);
            view3d_->canvas()->reset();
        });
        dialog->open();
    }));
    analyzeMenu->addAction(action(tr("Muros de arrimo, reservatórios e consolos..."), "actionWorks", {QKeySequence(Qt::CTRL | Qt::Key_U)}, [this] { openWorks(); }));
    analyzeMenu->addAction(action(tr("Pilares do térreo ao topo..."), "actionColumnLines", {}, [this] { showColumnLines(); }));
    analyzeMenu->addAction(action(tr("Pavimento-tipo..."), "actionFloorType", {}, [this] { showFloorTypes(); }));
    analyzeMenu->addAction(action(tr("Sugerir seções e padronizar..."), "actionSizing",
                                  {QKeySequence(Qt::CTRL | Qt::Key_D)}, [this] { openSizing(); }));
    analyzeMenu->addAction(action(tr("Otimizar o custo do prédio..."), "actionStudy",
                                  {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_D)}, [this] {
        auto* dialog = new StudyDialog(document_, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->open();
    }));
    analyzeMenu->addAction(action(tr("Preços e barra comercial..."), "actionPurchase", {}, [this] { openPurchase(); }));
    auto* wind = action(tr("Vento (NBR 6123)..."), "actionWind", {}, [this] {
        auto* dialog = new WindDialog(document_, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->open();
    });
    auto* walls = action(tr("Paredes sobre vigas..."), "actionWalls", {}, [this] { openWalls(); });
    auto* combinations = action(tr("Ações e combinações..."), "actionCombinations", {QKeySequence(Qt::Key_F7)}, [this] {
        auto* dialog = new CombinationDialog(document_, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->open();
    });
    combinations->setIconText(tr("Combinações (F7)"));
    wind->setIconText(tr("Vento"));
    walls->setIconText(tr("Paredes"));
    analyzeMenu->addSeparator();
    analyzeMenu->addActions({combinations, wind, walls});
    analyzeMenu->addSeparator();
    analyzeMenu->addAction(action(tr("Frequências naturais..."), "actionVibration", {Qt::Key_F9},
                                  [this] { askVibration(); }));
    analyzeMenu->addSeparator();
    const std::tuple<QString, const char*, solver::AnalysisType> types[] = {
        {tr("Linear"), "analysisLinear", solver::AnalysisType::Linear},
        {tr("Segunda ordem (P-Delta)"), "analysisPDelta", solver::AnalysisType::PDelta},
        {tr("Grandes deslocamentos"), "analysisLarge", solver::AnalysisType::LargeDisplacement},
        {tr("Flambagem"), "analysisBuckling", solver::AnalysisType::Buckling}};
    analysisBox_ = new QComboBox;
    analysisBox_->setObjectName("analysisType");
    analysisBox_->setToolTip(tr("Tipo de análise"));
    auto* typeGroup = new QActionGroup(this);
    for (const auto& [text, name, type] : types) {
        auto* a = action(text, name, {}, [this, type = type] { chooseAnalysis(type); });
        a->setCheckable(true);
        typeGroup->addAction(a);
        analyzeMenu->addAction(a);
        analysisActions_ << a;
        analysisBox_->addItem(text, static_cast<int>(type));
    }
    connect(analysisBox_, &QComboBox::activated, this, [this](int index) {
        chooseAnalysis(static_cast<solver::AnalysisType>(analysisBox_->itemData(index).toInt()));
    });
    analyzeMenu->addSeparator();
    analyzeMenu->addAction(action(tr("Imperfeições e opções..."), "actionAnalysisOptions", {}, [this] {
        auto* dialog = new AnalysisDialog(document_, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->open();
    }));
    analyzeMenu->addAction(action(tr("Rigidez à torção (3D)..."), "actionTorsionStiffness", {},
                                  [this] { askTorsionStiffness(); }));
    analyzeMenu->addAction(action(tr("O que falta para aprovar"), "actionPending", {QKeySequence(Qt::Key_F8)}, [this] {
        findChild<QDockWidget*>("messagesDock")->show();
        bottom_->setCurrentWidget(pending_);
    }));
    auto* reduceTorsion = action(tr("Reduzir a torção de compatibilidade (3D)..."), "actionReduceTorsion", {},
                                 [this] { offerTorsionReduction(document_, this); });
    reduceTorsion->setToolTip(tr("Confere se alguma viga depende da torção para o equilíbrio e, se nenhuma depender, "
                                 "reduz a rigidez à torção e recalcula."));
    analyzeMenu->addAction(reduceTorsion);
    auto* joints = action(tr("Ligações viga-pilar..."), "actionJoints", {}, [this] { askJoints(); });
    joints->setToolTip(tr("Ligações rígidas ou flexibilizadas, no prédio todo de uma vez."));
    analyzeMenu->addAction(joints);
    diaphragmAction_ = action(tr("Lajes como diafragma rígido (3D)"), "actionDiaphragm", {}, [] {});
    diaphragmAction_->setCheckable(true);
    diaphragmAction_->setToolTip(tr("Os nós de cada piso com lajes se movem juntos no plano horizontal: a laje "
                                    "distribui o vento entre os pórticos."));
    connect(diaphragmAction_, &QAction::triggered, this, [this](bool on) { setDiaphragm(on); });
    analyzeMenu->addAction(diaphragmAction_);
    meshAction_ = action(tr("Todas as lajes por malha"), "actionSlabMesh", {}, [] {});
    meshAction_->setCheckable(true);
    meshAction_->setToolTip(tr("Placa sobre vigas que cedem, no lugar das charneiras plásticas. Pisos com laje em balanço, em L, com "
                               "abertura ou borda sem viga usam a malha de qualquer jeito."));
    connect(meshAction_, &QAction::triggered, this, [this](bool on) {
        const Plot plot = currentPlot();
        document_->setSlabMesh(on);
        if (document_->solved()) showPlot(plot);
    });
    analyzeMenu->addAction(meshAction_);
    widthAction_ = action(tr("Largura dos pilares nas vigas"), "actionColumnWidth", {}, [] {});
    widthAction_->setCheckable(true);
    widthAction_->setToolTip(tr("O encontro de viga e pilar vira um trecho rígido (NBR 6118, 14.6.2.1) e a armadura de cima das "
                                "vigas é calculada com o momento na face do pilar, não no eixo dele."));
    connect(widthAction_, &QAction::triggered, this, [this](bool on) {
        const Plot plot = currentPlot();
        document_->setRigidJoints(on);
        if (document_->solved()) showPlot(plot);
    });
    analyzeMenu->addAction(widthAction_);
    auto* changes = action(tr("O que mudou na armação..."), "actionChanges", {}, [this] { showChanges(); });
    changes->setToolTip(tr("As peças detalhadas em que as regras de armação desta versão mudam o resultado, e por quê."));
    analyzeMenu->addAction(changes);
    syncAnalysis();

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
    plot(tr("DEN (4)"), "plotAxial", Qt::Key_4, Plot::Axial);
    plot(tr("Elástica (5)"), "plotDeformed", Qt::Key_5, Plot::Deformed);
    plot(tr("Rotações (6)"), "plotRotation", Qt::Key_6, Plot::Rotation);
    plot(tr("Flambagem (7)"), "plotBuckling", Qt::Key_7, Plot::Buckling);
    plot(tr("Detalhamento (8)"), "plotDetailing", Qt::Key_8, Plot::Detailing);
    view->addSeparator();
    view->addActions(plots->actions());

    auto* help = menuBar()->addMenu(tr("A&juda"));
    auto* audit = action(tr("Estado da auditoria"), "actionAudit", {}, [this] {
        auto* dialog = new AuditDialog(auditDir_, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->open();
    });
    auto* keys = action(tr("Hotkeys..."), "actionHotkeys", {QKeySequence(Qt::Key_F1)}, [this] { showHotkeys(); });
    keys->setToolTip(tr("Todos os comandos, por grupo, com a tecla de cada um. Dá para trocar e criar teclas."));
    help->addAction(keys);
    help->addAction(audit);
    help->addAction(action(tr("Sobre"), "actionAbout", {}, [this] {
        auto* box = new QMessageBox(QMessageBox::Information, tr("Sobre"),
            tr("SIGMA %1\nAnálise de vigas e pórticos\n\nUsa a biblioteca Qt %2 sob a licença LGPL v3.\n"
               "Textos das licenças na pasta \"licencas\".").arg(build::kVersion, qVersion()),
            QMessageBox::Ok, this);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->open();
    }));

    auto* tools = new QActionGroup(this);
    const auto tool = [&](const QString& text, const char* name, Qt::Key key, Canvas::Tool t) {
        auto* a = action(text, name, {QKeySequence(key)}, [this, t] {
            if (t == Canvas::Tool::AddSlab && !spatialView()) setSpatialView(true);
            canvas_->setTool(t);
            view3d_->canvas()->setTool(t);
            if (spatialView()) view3d_->canvas()->setFocus();
        });
        a->setCheckable(true);
        tools->addAction(a);
        return a;
    };
    tool(tr("Selecionar (S)"), "toolSelect", Qt::Key_S, Canvas::Tool::Select)->setChecked(true);
    tool(tr("Nó (N)"), "toolNode", Qt::Key_N, Canvas::Tool::AddNode);
    tool(tr("Elemento (E)"), "toolElement", Qt::Key_E, Canvas::Tool::AddElement);
    tool(tr("Laje livre (C)"), "toolSlab", Qt::Key_C, Canvas::Tool::AddSlab)
        ->setToolTip(tr("Desenhar uma laje de qualquer contorno: em L, em balanço, com borda sem viga. Dentro de outra laje, abre um vão. (C)"));
    tool(tr("Apoio (A)"), "toolSupport", Qt::Key_A, Canvas::Tool::AddSupport);
    tool(tr("Rótula (R)"), "toolHinge", Qt::Key_R, Canvas::Tool::AddHinge);
    tool(tr("Força (P)"), "toolForce", Qt::Key_P, Canvas::Tool::AddForce);
    tool(tr("Momento (M)"), "toolMoment", Qt::Key_M, Canvas::Tool::AddMoment);
    tool(tr("Distribuída (Q)"), "toolDistributed", Qt::Key_Q, Canvas::Tool::AddDistributed);

    // Na barra, o nome curto; o nome inteiro e o atalho aparecem ao parar o mouse.
    const auto brief = [this](const char* name, const QString& text) {
        auto* a = findChild<QAction*>(name);
        QString tip = a->toolTip();
        if (!a->shortcut().isEmpty() && !tip.contains('('))
            tip += " (" + a->shortcut().toString(QKeySequence::NativeText) + ")";
        a->setToolTip(tip);
        a->setIconText(text);
    };
    const std::pair<const char*, QString> names[] = {
        {"toolSelect", tr("Selecionar")}, {"toolNode", tr("Nó")}, {"toolElement", tr("Elemento")},
        {"toolSlab", tr("Laje livre")}, {"toolSupport", tr("Apoio")}, {"toolHinge", tr("Rótula")},
        {"toolForce", tr("Força")}, {"toolMoment", tr("Momento")}, {"toolDistributed", tr("Distribuída")},
        {"actionRotateSupport", tr("Girar apoio")}, {"actionCopy", tr("Copiar")}, {"actionPaste", tr("Colar")},
        {"actionMirror", tr("Espelhar")}, {"actionTurn", tr("Girar cópia")},
        {"actionLibraryMaterials", tr("Materiais")}, {"actionSections", tr("Seções")},
        {"actionGroups", tr("Grupos")}, {"actionSlabs", tr("Lajes")}, {"actionStairs", tr("Escadas")}, {"actionWorks", tr("Muros e outros")}, {"actionRoof", tr("Cobertura")}, {"actionSteel", tr("Barras de aço")}, {"actionJointsSteel", tr("Ligações de aço")}, {"actionUnderlay", tr("Planta")},
        {"actionColumnLines", tr("Pilares")}, {"actionFloorType", tr("Pavimento-tipo")},
        {"actionConsiderations", tr("Considerações")}, {"actionVibration", tr("Frequências")},
        {"actionJoints", tr("Ligações")}, {"actionReduceTorsion", tr("Torção")},
        {"actionAnalysisOptions", tr("Imperfeições")}, {"actionPending", tr("O que falta")},
        {"actionDetail", tr("Detalhar")}, {"actionDetailAll", tr("Detalhar tudo")},
        {"actionFootings", tr("Fundações")}, {"actionGroundBeams", tr("Baldrames")},
        {"actionSizing", tr("Sugerir seções")}, {"actionStudy", tr("Otimizar custo")},
        {"actionChanges", tr("O que mudou")}, {"actionReport", tr("Memorial (PDF)")},
        {"actionSheets", tr("Pranchas")}, {"actionMaterials", tr("Materiais e custos")},
        {"actionCsv", tr("Planilha (CSV)")}, {"actionPurchase", tr("Preços")}, {"actionSave", tr("Salvar")},
        {"actionSaveAs", tr("Salvar como")}, {"actionSkeleton", tr("Esqueleto")},
        {"actionSolids", tr("Seção real")}, {"actionReactions", tr("Reações")},
        {"actionResultsTable", tr("Tabela")}};
    for (const auto& [name, text] : names) brief(name, text);

    // Barra de cima: uma aba por etapa do projeto; embaixo, só os botões da etapa.
    const auto bar = [this](const char* name, const QString& title) {
        auto* b = new QToolBar(title, this);
        b->setObjectName(name);
        b->setMovable(false);
        b->toggleViewAction()->setVisible(false);  // quem escolhe a barra são as abas
        addToolBar(b);
        return b;
    };
    auto* toolbar = bar("mainToolBar", tr("Etapas"));
    tabs_ = new QTabBar;
    tabs_->setObjectName("stageTabs");
    tabs_->setExpanding(false);
    tabs_->setDrawBase(false);
    tabs_->setFocusPolicy(Qt::NoFocus);
    tabs_->setStyleSheet("QTabBar::tab { padding: 5px 16px; border: 0; border-bottom: 3px solid transparent; }"
                         "QTabBar::tab:hover { background: #e6edf8; }"
                         "QTabBar::tab:selected { border-bottom: 3px solid #2563c9; color: #14438c; "
                         "background: #dbe7fa; }");
    for (const QString& name : {tr("Modelar"), tr("Cargas"), tr("Calcular"), tr("Resultados"), tr("Dimensionar"),
                                tr("Entregar")})
        tabs_->addTab(name);
    toolbar->addWidget(tabs_);
    auto* room = new QWidget;
    room->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolbar->addWidget(room);
    toolbar->addActions({spatialAction_, fit, calculate, propertiesAction_});

    addToolBarBreak();
    const std::pair<const char*, QString> stageNames[] = {
        {"stageModel", tr("Modelar")},   {"stageLoads", tr("Cargas")},       {"stageCalc", tr("Calcular")},
        {"stageResults", tr("Resultados")}, {"stageDesign", tr("Dimensionar")}, {"stageDeliver", tr("Entregar")}};
    for (std::size_t i = 0; i < stages_.size(); ++i) stages_[i] = bar(stageNames[i].first, stageNames[i].second);
    // nullptr: separador.
    const auto fill = [this](Stage stage, std::initializer_list<const char*> actions) {
        auto* to = stages_[static_cast<std::size_t>(stage)];
        for (const char* name : actions)
            if (name) to->addAction(findChild<QAction*>(name));
            else to->addSeparator();
    };
    fill(Stage::Model, {"toolSelect", "toolNode", "toolElement", "toolSlab", nullptr, "toolSupport", "toolHinge",
                        "actionRotateSupport", nullptr, "actionDelete", "actionCopy", "actionPaste", "actionMirror", nullptr,
                        "actionLibraryMaterials", "actionSections", "actionGroups", "actionSlabs", "actionStairs", "actionWorks", "actionRoof",
                        "actionColumnLines", "actionFloorType", "actionUnderlay"});
    fill(Stage::Loads, {"toolSelect", "toolForce", "toolMoment", "toolDistributed", nullptr, "actionDelete", nullptr});
    fill(Stage::Calculate, {"actionConsiderations", "actionAnalyze"});
    fill(Stage::Results, {"plotStructure", "plotShear", "plotMoment", "plotAxial", "plotDeformed", "plotRotation",
                          "plotBuckling", nullptr, "actionReactions", "actionValues", "actionAlerts",
                          "actionSkeleton", "actionSolids", nullptr, "actionResultsTable"});
    fill(Stage::Design, {"actionDetail", "actionDetailAll", "actionSlabs", "actionFootings", "actionGroundBeams",
                         "actionStairs", "actionWorks", "actionSteel", "actionJointsSteel", nullptr, "actionSizing", "actionStudy", nullptr, "actionPending",
                         "actionChanges", "plotDetailing"});
    fill(Stage::Deliver, {"actionReport", "actionSheets", "actionMaterials", "actionCsv", "actionPurchase", nullptr,
                          "actionSave", "actionSaveAs"});

    weightBox_ = new QCheckBox(tr("Peso próprio"));
    weightBox_->setObjectName("selfWeight");
    weightBox_->setToolTip(tr("Soma o peso das barras (peso específico do material × área) às cargas."));
    auto* loads = stages_[static_cast<std::size_t>(Stage::Loads)];
    loads->addWidget(weightBox_);
    loads->addActions({walls, wind, combinations});

    auto* calc = stages_[static_cast<std::size_t>(Stage::Calculate)];
    calc->addWidget(analysisBox_);
    calc->addSeparator();
    deflectionEdit_ = new QLineEdit;
    deflectionEdit_->setObjectName("deflectionRatio");
    deflectionEdit_->setMaximumWidth(56);
    deflectionEdit_->setToolTip(tr("Aviso quando a flecha passa do vão dividido por este número. "
                                   "Vazio: não verificar."));
    calc->addWidget(new QLabel(tr(" Flecha máx.: L/")));
    calc->addWidget(deflectionEdit_);
    connect(deflectionEdit_, &QLineEdit::editingFinished, this, [this] { applyDeflectionLimit(); });
    calc->addSeparator();
    fill(Stage::Calculate, {"actionPending", nullptr, "actionVibration", "actionJoints", "actionReduceTorsion",
                            "actionAnalysisOptions"});

    // O encaixe e a grade valem em qualquer etapa: ficam no rodapé.
    statusBar()->addPermanentWidget(new SnapButton(document_));
    snapBox_ = new QCheckBox(tr("Grade (m):"));
    snapBox_->setObjectName("snapEnabled");
    snapBox_->setToolTip(tr("Longe de tudo, o cursor anda de passo em passo."));
    spacingBox_ = new QComboBox;
    spacingBox_->setObjectName("gridSpacing");
    spacingBox_->setEditable(true);
    spacingBox_->setInsertPolicy(QComboBox::NoInsert);
    spacingBox_->addItems({"1", "0,5", "0,25", "0,1"});
    statusBar()->addPermanentWidget(snapBox_);
    statusBar()->addPermanentWidget(spacingBox_);

    // Terceira barra, só quando há o que mostrar: a carga que se está lançando, o modo ou a escala.
    addToolBarBreak();
    contextBar_ = bar("contextToolBar", tr("Opções"));
    auto* slider = new QSlider(Qt::Horizontal);
    slider->setObjectName("diagramScale");
    slider->setRange(25, 300);
    slider->setValue(100);
    slider->setMaximumWidth(160);
    scaleOptions_ = {contextBar_->addWidget(new QLabel(tr("  Escala do diagrama: "))),
                     contextBar_->addWidget(slider)};
    for (auto* a : scaleOptions_) a->setVisible(false);
    connect(slider, &QSlider::valueChanged, this, [this](int v) { canvas_->setDiagramScale(v / 100.0); });
    modeBox_ = new QComboBox;
    modeBox_->setObjectName("bucklingMode");
    modeBox_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    modeOptions_ = {contextBar_->addWidget(modeBox_)};
    for (auto* a : modeOptions_) a->setVisible(false);
    connect(modeBox_, &QComboBox::currentIndexChanged, this, [this](int index) { showMode(index); });
    animateBox_ = new QCheckBox(tr("Animar"));
    animateBox_->setObjectName("animateMode");
    animateBox_->setChecked(true);
    animateOption_ = contextBar_->addWidget(animateBox_);
    animateOption_->setVisible(false);
    connect(animateBox_, &QCheckBox::toggled, this,
            [this](bool on) { view3d_->canvas()->setAnimated(on); });
    loadOptions_ = {};
    loadEdit_ = new QLineEdit("10");
    loadEdit_->setObjectName("newLoadValue");
    loadEdit_->setMaximumWidth(70);
    endEdit_ = new QLineEdit;
    endEdit_->setObjectName("newLoadEnd");
    endEdit_->setMaximumWidth(70);
    endEdit_->setPlaceholderText(tr("igual"));
    endEdit_->setToolTip(tr("Valor no fim da carga distribuída. Vazio: uniforme. Zero: triangular."));
    senseBox_ = new QComboBox;
    senseBox_->setObjectName("newLoadSense");
    senseBox_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    axisBox_ = new QComboBox;
    axisBox_->setObjectName("newLoadAxis");
    auto* unit = new QLabel;
    unit->setObjectName("newLoadUnit");
    loadOptions_ << contextBar_->addWidget(new QLabel(tr(" Valor: "))) << contextBar_->addWidget(loadEdit_);
    endOptions_ = {contextBar_->addWidget(new QLabel(tr(" a "))), contextBar_->addWidget(endEdit_)};
    unitLabel_ = contextBar_->addWidget(unit);
    axisOptions_ = {contextBar_->addWidget(axisBox_)};
    actionBox_ = new QComboBox;
    actionBox_->setObjectName("newLoadAction");
    actionBox_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    actionBox_->setToolTip(tr("Natureza da carga: decide em que combinações ela entra."));
    fillActions(actionBox_, false);
    loadOptions_ << unitLabel_ << contextBar_->addWidget(senseBox_) << contextBar_->addWidget(actionBox_);
    connect(weightBox_, &QCheckBox::toggled, this, [this](bool on) { setSelfWeight(on); });
    for (auto* a : contextBar_->actions()) connect(a, &QAction::changed, this, [this] { syncContext(); });
    syncAnalysis();

    // Desfazer, refazer e a busca ficam na linha dos menus, sempre à mão.
    auto* corner = new QWidget;
    auto* line = new QHBoxLayout(corner);
    line->setContentsMargins(0, 0, 6, 0);
    line->setSpacing(2);
    for (auto* a : {undo, redo}) {
        auto* button = new QToolButton;
        button->setDefaultAction(a);
        button->setToolButtonStyle(Qt::ToolButtonTextOnly);
        button->setAutoRaise(true);
        line->addWidget(button);
    }
    search_ = new SearchBox([this] { return searchEntries(); }, [this] { focusDrawing(); });
    line->addWidget(search_);
    menuBar()->setCornerWidget(corner);

    // A ferramenta ou o diagrama escolhido leva à sua aba (Selecionar e Estrutura ficam onde estão).
    const auto leads = [this](std::initializer_list<const char*> actions, Stage stage) {
        for (const char* name : actions)
            connect(findChild<QAction*>(name), &QAction::triggered, this, [this, stage] { showStage(stage); });
    };
    leads({"toolNode", "toolElement", "toolSlab", "toolSupport", "toolHinge", "actionRotateSupport"}, Stage::Model);
    leads({"toolForce", "toolMoment", "toolDistributed"}, Stage::Loads);
    leads({"plotShear", "plotMoment", "plotAxial", "plotDeformed", "plotRotation", "plotBuckling"}, Stage::Results);
    leads({"plotDetailing"}, Stage::Design);
    connect(tabs_, &QTabBar::currentChanged, this, [this](int at) { showStage(static_cast<Stage>(at)); });
    showStage(Stage::Model);
    syncContext();
    // Escolher uma ferramenta de desenho volta para a estrutura.
    connect(tools, &QActionGroup::triggered, this, [this] {
        document_->cancelPaste();
        if (!spatialView()) showPlot(Plot::Structure);
    });
    for (auto* box : {senseBox_, axisBox_, actionBox_})
        connect(box, &QComboBox::currentIndexChanged, this, [this] { updateToolOptions(); });
    for (auto* edit : {loadEdit_, endEdit_})
        connect(edit, &QLineEdit::textChanged, this, [this] { updateToolOptions(); });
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

MainWindow::Stage MainWindow::stage() const { return static_cast<Stage>(tabs_->currentIndex()); }

void MainWindow::showStage(Stage stage) {
    const int at = static_cast<int>(stage);
    {
        const QSignalBlocker block(tabs_);
        tabs_->setCurrentIndex(at);
    }
    for (std::size_t i = 0; i < stages_.size(); ++i) stages_[i]->setVisible(static_cast<int>(i) == at);
}

void MainWindow::syncContext() {
    const auto all = contextBar_->actions();
    contextBar_->setVisible(std::any_of(all.begin(), all.end(), [](const QAction* a) { return a->isVisible(); }));
}

std::vector<SearchBox::Entry> MainWindow::searchEntries() {
    std::vector<SearchBox::Entry> out;
    const auto& m = document_->model();
    const auto piece = [&](const QString& name, Pending::Target target, int id) {
        out.push_back({name, [this, target, id] {
                           Pending item;
                           item.target = target;
                           item.ids = {id};
                           goToPending(item);
                       }});
    };
    for (const auto& [id, e] : m.elements())
        piece(QString::fromStdString(m.elementName(id)), Pending::Target::Bars, id);
    for (const auto& [id, s] : m.slabs()) piece(QString("L%1").arg(id), Pending::Target::Slabs, id);
    for (const auto& [id, f] : m.footings())
        piece(QString::fromStdString(foundations::nameOf(f)), Pending::Target::Footings, id);
    for (const auto& [id, s] : m.stairs()) piece(QString("ESC%1").arg(id), Pending::Target::Stairs, id);
    for (const auto& [id, e] : m.elevators()) piece(QString("EL%1").arg(id), Pending::Target::Stairs, -id);
    for (const auto& [id, w] : m.works()) piece(QString::fromStdString(model::workName(w)), Pending::Target::Works, id);
    for (const auto& [id, j] : m.joints()) piece(QString::fromStdString(model::jointName(j)), Pending::Target::Joints, id);
    for (const auto& [id, n] : m.nodes()) piece(QString("N%1").arg(id), Pending::Target::Nodes, id);
    for (auto* a : actions()) {
        const QString name = a->objectName();
        if (!a->isEnabled() || name == "actionSearch" || name == "actionUndo" || name == "actionRedo") continue;
        QString text = a->text();
        text.remove('&');
        if (text.endsWith("...")) text.chop(3);
        out.push_back({text, [a] { a->trigger(); }});
    }
    return out;
}

void MainWindow::fillExamples() {
    exampleMenu_->clear();
    struct Known {
        const char *file, *label, *tip;
    };
    static const Known kBuildings[] = {
        {"creche_cei_10_salas", QT_TR_NOOP("Escola: creche CEI, 10 salas"), QT_TR_NOOP("Concreto armado: pilares, vigas, lajes, escada e elevador.")},
        {"museu_projeto_da_faculdade", QT_TR_NOOP("Museu: projeto da faculdade"), QT_TR_NOOP("Concreto armado, como foi lançado no trabalho.")},
        {"museu_versao_do_claude", QT_TR_NOOP("Museu: versão do Claude"), QT_TR_NOOP("O mesmo museu com outra estrutura, para comparar.")},
        {"piso_misto", QT_TR_NOOP("Piso misto de aço e concreto"), ""},
        {"portico_simples", QT_TR_NOOP("Pórtico simples"), ""},
        {"predio_3_pavimentos", QT_TR_NOOP("Prédio de 3 pavimentos, no plano"), ""},
        {"predio_3d", QT_TR_NOOP("Prédio em 3D"), ""},
        {"viga_com_rotula_e_cargas", QT_TR_NOOP("Viga com rótula e cargas"), ""},
        {"viga_de_concreto_detalhada", QT_TR_NOOP("Viga de concreto detalhada"), ""},
    };
    static const Known kSheds[] = {
        {"cobertura_com_tesouras", QT_TR_NOOP("Cobertura com tesouras"), ""},
        {"galpao_tercas_dobradas", QT_TR_NOOP("Galpão com terças dobradas"), ""},
        {"galpao_escoras_e_beiral", QT_TR_NOOP("Galpão de aço com escoras e beiral"), ""},
        {"galpao_de_aco", QT_TR_NOOP("Galpão de aço em perfil W"), ""},
        {"galpao_fechado_com_portao", QT_TR_NOOP("Galpão fechado, com portão"), ""},
        {"galpao_todo_em_aco", QT_TR_NOOP("Galpão todo em aço"), ""},
    };
    const QDir folder(examplesFolder_);
    auto files = folder.entryList({"*.viga"}, QDir::Files, QDir::Name | QDir::IgnoreCase);
    const auto add = [&](QMenu* menu, const QString& file, QString label, const QString& tip) {
        auto* a = menu->addAction(label.replace('&', "&&"));
        a->setObjectName("example_" + QFileInfo(file).completeBaseName());
        a->setToolTip(tip);
        // Na fila: abrir pode refazer os menus.
        connect(a, &QAction::triggered, this, [this, path = folder.filePath(file)] {
            if (!document_->isModified() || confirmDiscard()) openExample(path);
        }, Qt::QueuedConnection);
    };
    const auto group = [&](const auto& list) {
        bool any = false;
        for (const auto& known : list)
            if (const QString file = QString(known.file) + ".viga"; files.removeAll(file)) add(exampleMenu_, file, tr(known.label), *known.tip ? tr(known.tip) : QString()), any = true;
        if (any) exampleMenu_->addSeparator();
    };
    group(kBuildings), group(kSheds);
    if (!files.isEmpty()) {
        auto* beams = exampleMenu_->addMenu(tr("Vigas de referência"));
        for (const auto& file : files) add(beams, file, QFileInfo(file).completeBaseName().replace('_', ' '), {});
    }
    if (exampleMenu_->isEmpty()) exampleMenu_->addAction(tr("A pasta \"exemplos\" não está ao lado do programa"))->setEnabled(false);
}

void MainWindow::fillRecent() {
    recentMenu_->clear();
    const QStringList recent = session_ ? session_->recent() : QStringList();
    recentMenu_->setEnabled(!recent.isEmpty());
    int at = 0;
    for (const QString& path : recent) {
        const QFileInfo file(path);
        QString label = QString("%1  —  %2").arg(file.fileName(), QDir::toNativeSeparators(file.absolutePath()));
        label.replace('&', "&&");
        auto* a = recentMenu_->addAction(QString("&%1  %2").arg(at + 1).arg(label));
        a->setObjectName(QString("recent%1").arg(at++));
        // Na fila: abrir refaz este menu.
        connect(a, &QAction::triggered, this, [this, path] {
            if (document_->isModified() && !confirmDiscard()) return;
            if (!QFileInfo::exists(path)) {
                session_->forget(path);
                emit document_->message(tr("O arquivo %1 não está mais lá; saiu da lista de recentes.")
                                            .arg(QDir::toNativeSeparators(path)));
                return;
            }
            openProject(path);
        }, Qt::QueuedConnection);
    }
}

void MainWindow::remembered(const QString& path) {
    if (!session_ || path.isEmpty()) return;
    session_->remember(path);
    recentMenu_->setEnabled(true);
}

void MainWindow::buildButtonCommands() {
    // Cada um aperta o botão ou a caixa que já existe na tela: o efeito é o mesmo do clique.
    const auto press = [this](const char* name, const QString& text, const char* button, bool spatial, const QKeySequence& key = {}) {
        auto* target = findChild<QAbstractButton*>(button);
        if (!target) return;
        auto* a = new QAction(text, this);
        a->setObjectName(name);
        if (!key.isEmpty()) a->setShortcut(key);
        connect(a, &QAction::triggered, this, [this, target, spatial] {
            if (spatial && !spatialView() && !setSpatialView(true)) return;
            if (target->isEnabled()) target->click();
            else emit document_->message(tr("Esse comando não se aplica agora."));
        });
        addAction(a);
    };
    press("snapToggle", tr("Snap: ligar ou desligar"), "snapButton", false, QKeySequence(Qt::Key_F3));
    press("snapAllOn", tr("Snap: ligar tudo"), "snapAll", false);
    press("snapAllOff", tr("Snap: desligar tudo"), "snapNone", false);
    press("snapNode", tr("Snap: nó"), "snap1", false);
    press("snapMiddle", tr("Snap: meio da barra"), "snap2", false);
    press("snapCross", tr("Snap: interseção"), "snap4", false);
    press("snapCentre", tr("Snap: centro"), "snap8", false);
    press("snapSquare", tr("Snap: perpendicular"), "snap16", false);
    press("snapAligned", tr("Snap: alinhado com um nó"), "snap32", false);
    press("snapAlong", tr("Snap: sobre a barra"), "snap64", false);
    press("snapPlan", tr("Snap: ponta de linha da planta"), "snap128", false);
    press("snapGridToggle", tr("Snap: grade"), "snapGrid", false);
    press("viewIso", tr("Vista isométrica (3D)"), "view3dIso", true);
    press("viewTop", tr("Vista de topo (3D)"), "view3dTop", true);
    press("viewFront", tr("Vista de frente (3D)"), "view3dFront", true);
    press("viewSide", tr("Vista lateral (3D)"), "view3dSide", true);
    press("viewLoads", tr("Mostrar cargas (3D)"), "view3dLoads", true);
    press("viewDeformed", tr("Mostrar a deformada (3D)"), "view3dDeformed", true);
    press("viewStressColors", tr("Cores pela solicitação (3D)"), "view3dStressColors", true);
    press("viewSolidBeams", tr("Seção real só das vigas (3D)"), "solidBeams", true);
    press("viewSolidColumns", tr("Seção real só dos pilares (3D)"), "solidColumns", true);
    press("viewSolidSlabs", tr("Seção real só das lajes (3D)"), "solidSlabs", true);
    press("viewSolidFootings", tr("Seção real só das sapatas (3D)"), "solidFootings", true);
    press("viewSolidStairs", tr("Seção real só das escadas (3D)"), "solidStairs", true);
    press("viewSolidWorks", tr("Seção real só de muros e outros (3D)"), "solidWorks", true);
    press("view3dAxial", tr("Diagrama de força normal (3D)"), "view3dDiagramN", true);
    press("view3dShear", tr("Diagrama de força cortante (3D)"), "view3dDiagramV", true);
    press("view3dTorsion", tr("Diagrama de torção (3D)"), "view3dDiagramT", true);
    press("view3dBending", tr("Diagrama de momento fletor (3D)"), "view3dDiagramM", true);
    press("loadSelfWeight", tr("Somar o peso próprio"), "selfWeight", false);
    press("calcCombinations", tr("Calcular com combinações de ações"), "considerCombinations", false);
    press("calcAlternate", tr("Sobrecarga alternada entre vãos"), "considerAlternate", false);
    press("calcSoil", tr("Recalque do solo nas sapatas"), "considerSoil", false);
    press("calcShared", tr("Prédio e fundação juntos"), "considerShared", false);
    press("calcStrain", tr("Temperatura e retração"), "considerStrain", false);
    press("calcSlabFrames", tr("Laje lisa ajuda contra o vento (3D)"), "considerSlabFrames", false);
    press("calcEdgeSteel", tr("Armadura nas bordas das lajes"), "considerEdgeSteel", false);
    press("calcSlabFlange", tr("Laje como mesa das vigas (T)"), "considerSlabFlange", false);
    press("calcCracked", tr("Concreto fissurado, com rigidez reduzida"), "considerPhysical", false);
}

HotkeyDialog* MainWindow::showHotkeys() {
    auto* dialog = findChild<HotkeyDialog*>("hotkeyDialog");
    if (!dialog) {
        dialog = new HotkeyDialog(hotkeys_, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
    }
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
    return dialog;
}

void MainWindow::enableSession(const QString& dir) {
    if (session_ || dir.isEmpty()) return;
    QDir().mkpath(dir);
    session_ = new Session(dir, document_, this);
    auto& saved = session_->settings();
    if (const auto geometry = saved.value("window/geometry").toByteArray(); !geometry.isEmpty())
        restoreGeometry(geometry);
    if (const auto state = saved.value("window/state").toByteArray(); !state.isEmpty())
        restoreState(state, kLayout);
    showStage(static_cast<Stage>(std::clamp(saved.value("window/stage", 0).toInt(), 0, 5)));
    syncContext();
    view::SnapChoice snaps;
    hotkeys_->attach(&saved);
    snaps.on = saved.value("drawing/snap", snaps.on).toBool();
    snaps.kinds = saved.value("drawing/snapKinds", snaps.kinds).toUInt() & view::SnapChoice{}.kinds;
    document_->setSnapChoice(snaps);
    preferSpatial_ = saved.value("window/spatial", true).toBool();
    if (!document_->model().spatial()) setSpatialView(preferSpatial_);
    recentMenu_->setEnabled(!session_->recent().isEmpty());
    QTimer::singleShot(0, this, [this] { offerRecovery(); });
}

void MainWindow::offerRecovery() {
    const auto found = session_->orphans();
    if (found.empty()) return;
    const Session::Recovery item = found.front();
    const QString what = item.original.isEmpty()
                             ? tr("um projeto que nunca foi salvo")
                             : tr("o projeto %1").arg(QFileInfo(item.original).fileName());
    auto* box = new QMessageBox(
        QMessageBox::Question, tr("Recuperar trabalho"),
        tr("O SIGMA não foi fechado normalmente. Há uma cópia de %1, com alterações que não foram salvas, "
           "de %2.\n\nRecuperar abre essa cópia. O seu arquivo só muda quando você salvar.")
            .arg(what, item.when.toString("dd/MM/yyyy HH:mm")),
        QMessageBox::NoButton, this);
    box->setObjectName("recoveryBox");
    box->setAttribute(Qt::WA_DeleteOnClose);
    auto* recover = box->addButton(tr("Recuperar"), QMessageBox::AcceptRole);
    recover->setObjectName("recoveryAccept");
    auto* discard = box->addButton(tr("Descartar"), QMessageBox::DestructiveRole);
    discard->setObjectName("recoveryDiscard");
    box->addButton(tr("Depois"), QMessageBox::RejectRole)->setObjectName("recoveryLater");
    connect(recover, &QPushButton::clicked, this, [this, item] {
        if (document_->isModified() && !confirmDiscard()) return;
        if (!document_->recover(item.file, item.original)) return;
        adaptToModel(true);
        canvas_->fitToModel();
        view3d_->canvas()->fit();
        // A cópia antiga só sai depois que a nova está gravada.
        session_->keep();
        if (QFileInfo::exists(session_->copyFile())) Session::erase(item);
        emit document_->message(tr("Trabalho recuperado. Salve (Ctrl+S) para gravar no arquivo."));
    });
    connect(discard, &QPushButton::clicked, this, [this, item] {
        Session::erase(item);
        QTimer::singleShot(0, this, [this] { offerRecovery(); });  // pode haver outra
    });
    box->open();
}

bool MainWindow::covering(const QDockWidget* dock) const {
    if (!dock->isFloating() || !dock->isVisible() || !views_) return false;
    const QRect drawing(views_->mapToGlobal(QPoint(0, 0)), views_->size());
    return dock->frameGeometry().intersects(drawing);
}

void MainWindow::updateLoose() {
    QStringList names;
    for (const auto* dock : findChildren<QDockWidget*>())
        if (covering(dock)) names << dock->windowTitle();
    looseBanner_->setText(names.size() == 1 ? tr("O painel \"%1\" está solto, em cima do desenho. <a href=\"dock\">Encaixar</a>").arg(names.front())
                                            : tr("Painéis soltos em cima do desenho: %1. <a href=\"dock\">Encaixar</a>").arg(names.join(", ")));
    looseBanner_->setVisible(!names.isEmpty());
}

void MainWindow::watchDocks() {
    auto* settle = new QTimer(this);  // o painel sendo arrastado manda dezenas de avisos
    settle->setSingleShot(true);
    settle->setInterval(150);
    connect(settle, &QTimer::timeout, this, &MainWindow::updateLoose);
    for (auto* dock : findChildren<QDockWidget*>()) {
        connect(dock, &QDockWidget::topLevelChanged, settle, [settle] { settle->start(); });
        connect(dock, &QDockWidget::visibilityChanged, settle, [settle] { settle->start(); });
        dock->installEventFilter(this);
    }
    looseTimer_ = settle;
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    if (looseTimer_ && (event->type() == QEvent::Move || event->type() == QEvent::Resize) && qobject_cast<QDockWidget*>(watched)) looseTimer_->start();
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::resetLayout() {
    auto* properties = findChild<QDockWidget*>("propertiesDock");
    auto* messages = findChild<QDockWidget*>("messagesDock");
    for (auto* dock : {properties, groupDock_, considerationsDock_, messages}) dock->setFloating(false);
    addDockWidget(Qt::RightDockWidgetArea, properties);
    addDockWidget(Qt::RightDockWidgetArea, groupDock_);
    addDockWidget(Qt::RightDockWidgetArea, considerationsDock_);
    tabifyDockWidget(properties, groupDock_);
    tabifyDockWidget(groupDock_, considerationsDock_);
    addDockWidget(Qt::BottomDockWidgetArea, messages);
    for (auto* dock : {properties, groupDock_, considerationsDock_, messages}) dock->show();
    properties->raise();
    resizeDocks({properties}, {330}, Qt::Horizontal);
    resizeDocks({messages}, {170}, Qt::Vertical);
}

void MainWindow::changeOptions(const std::function<void(solver::Options&)>& edit) {
    auto options = document_->analysisOptions();
    edit(options);
    if (options == document_->analysisOptions()) return;
    const bool had = document_->solved() || document_->overload().has_value();
    const Plot plot = currentPlot();
    document_->setAnalysisOptions(options);
    if (had && document_->analyze()) showPlot(plot);
}

void MainWindow::calculate() {
    if (!document_->analyze()) return;
    if (const auto& spatial = document_->spatialResults()) {
        setSpatialView(true);
        if (!spatial->modes.empty()) showSpatialPlot(Plot::Buckling);
        return;
    }
    // Na análise de flambagem, o que se quer ver é o modo.
    if (!document_->results()->modes.empty()) showPlot(Plot::Buckling);
}

void MainWindow::applyDeflectionLimit() {
    const QString text = deflectionEdit_->text().trimmed();
    const auto value = text.isEmpty() ? std::optional<double>(0) : units::parseDecimal(text.toStdString());
    if (!value || (*value != 0 && (*value < 1 || *value > 1e5))) {
        emit document_->message(tr("Limite de flecha: informe um número a partir de 1 (L/250), ou deixe vazio."));
        syncAnalysis();
        return;
    }
    auto options = document_->analysisOptions();
    if (options.deflectionRatio == *value) return;
    const bool had = document_->solved() || document_->overload().has_value();
    const Plot plot = currentPlot();
    options.deflectionRatio = *value;
    document_->setAnalysisOptions(options);
    // Quem já tinha calculado vê o efeito na hora.
    if (had && document_->analyze()) showPlot(plot);
}

void MainWindow::setSelfWeight(bool on) {
    changeOptions([on](solver::Options& o) { o.selfWeight = on; });
}

void MainWindow::setDiaphragm(bool on) {
    changeOptions([on](solver::Options& o) { o.diaphragm = on; });
}

void MainWindow::openDetail() {
    const auto& bars = document_->selectedElements();
    if (!bars.isEmpty() && std::all_of(bars.begin(), bars.end(), [&](int id) { return metal::isSteel(document_->model(), id); })) return openSteel();
    const auto& m = document_->model();
    std::vector<int> elements(document_->selectedElements().begin(), document_->selectedElements().end());
    // Uma barra só, já detalhada, abre a viga (ou o pilar) inteira.
    if (elements.size() == 1 && m.detailOf(elements.front()))
        elements = m.details().at(m.detailOf(elements.front())).elements;
    const auto refuse = [this](const QString& why) {
        emit document_->message(why);
        auto* box = new QMessageBox(QMessageBox::Information, tr("Detalhamento"), why, QMessageBox::Ok, this);
        box->setObjectName("detailRefused");
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->open();
    };
    const auto upright = std::count_if(elements.begin(), elements.end(), [&](int id) { return m.vertical(id); });
    const bool column = upright > 0;
    if (column && upright != static_cast<long>(elements.size()))
        return refuse(tr("Selecione só vigas ou só pilares: cada um tem o seu detalhamento."));
    // Um pilar escolhido por uma barra só vem inteiro, da base ao topo.
    if (column && elements.size() == 1 && !m.detailOf(elements.front()))
        elements = concrete::columnThrough(m, elements.front());
    const std::string error = column ? concrete::checkColumn(m, elements) : concrete::checkBeam(m, elements);
    if (!error.empty()) return refuse(QString::fromStdString(error));
    if (!document_->solved() && !document_->analyze())
        return refuse(tr("A estrutura precisa calcular antes de detalhar. Veja a aba Mensagens."));
    QDialog* dialog = nullptr;
    if (column) {
        dialog = new ColumnDialog(document_, elements, this);
        dialog->setObjectName("columnDialog");
    } else {
        dialog = new DetailDialog(document_, elements, this);
        dialog->setObjectName("detailDialog");
    }
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->open();
}

void MainWindow::detailAll() {
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const auto done = document_->detailAll();
    QApplication::restoreOverrideCursor();
    QString text;
    if (!done) {
        text = tr("Não foi possível calcular a estrutura, então nada foi detalhado. Veja a aba Mensagens.");
    } else if (!done->total && done->skipped.empty()) {
        text = tr("Não há vigas nem pilares para detalhar.");
    } else {
        QStringList lines;
        lines << tr("Detalhados agora: %1 viga(s) e %2 pilar(es). No projeto: %3 detalhamento(s), com os esforços atuais.")
                     .arg(done->beams).arg(done->columns).arg(done->total);
        if (done->extended)
            lines << tr("%1 detalhamento(s) já gravado(s) receberam barras emendadas.").arg(done->extended);
        if (done->automatic)
            lines << tr("%1 tinham bitola escolhida por você que não passava: ficou a automática.").arg(done->automatic);
        if (done->kept) lines << tr("%1 mantêm a bitola que você escolheu.").arg(done->kept);
        lines << (done->failing ? tr("%1 NÃO atendem: veja \"O que falta para aprovar\" (F8).").arg(done->failing)
                                : tr("Todos atendem."));
        if (!done->skipped.empty()) {
            constexpr std::size_t kShown = 8;
            const std::vector<int> first(done->skipped.begin(),
                                         done->skipped.begin() + std::min(kShown, done->skipped.size()));
            QString names = QString::fromStdString(document_->model().elementNames(first));
            if (done->skipped.size() > kShown) names += tr(" e mais %1").arg(done->skipped.size() - kShown);
            lines << tr("%1 barra(s) ficaram sem detalhamento (%2). Motivo da primeira: %3")
                         .arg(done->skipped.size()).arg(names, QString::fromStdString(done->why));
        }
        text = lines.join("\n\n");
    }
    emit document_->message(QString(text).replace("\n\n", " "));
    auto* box = new QMessageBox(QMessageBox::Information, tr("Detalhar tudo"), text, QMessageBox::Ok, this);
    box->setObjectName("detailAllSummary");
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->open();
}

void MainWindow::openSlabs() {
    auto* dialog = new SlabDialog(document_, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->open();
}

void MainWindow::openSizing() {
    auto* dialog = new SizingDialog(document_, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->open();
}

void MainWindow::openFootings() {
    auto* dialog = new FootingDialog(document_, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->open();
}

void MainWindow::openSteelJoints(int id) {
    auto* dialog = new JointDialog(document_, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->open();
    if (id) dialog->show(id);
}

void MainWindow::openSteel() {
    auto* dialog = new SteelDialog(document_, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->open();
}

void MainWindow::openWorks() {
    auto* dialog = new WorkDialog(document_, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    // As peças só aparecem na vista 3D.
    connect(dialog, &QDialog::finished, this, [this] {
        if (document_->selectedWorks().isEmpty() || spatialView()) return;
        setSpatialView(true);
        view3d_->canvas()->fit();
    });
    dialog->open();
}

void MainWindow::openStairs() {
    auto* dialog = new StairDialog(document_, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->open();
}

Plot MainWindow::currentPlot() const {
    for (int i = 0; i < 8; ++i)
        if (plotActions_[i] && plotActions_[i]->isChecked()) return static_cast<Plot>(i);
    return canvas_->plot();
}

void MainWindow::chooseAnalysis(solver::AnalysisType type) {
    const Plot plot = currentPlot();
    const bool had = document_->solved();
    auto options = document_->analysisOptions();
    if (options.type == type) return;
    options.type = type;
    document_->setAnalysisOptions(options);
    if (!had || !document_->analyze()) return;
    const bool modes = (document_->results() && !document_->results()->modes.empty()) ||
                       (document_->spatialResults() && !document_->spatialResults()->modes.empty());
    showPlot(modes ? Plot::Buckling : plot == Plot::Buckling ? Plot::Structure : plot);
}

void MainWindow::askTorsionStiffness() {
    auto* dialog = new QInputDialog(this);
    dialog->setObjectName("torsionStiffnessDialog");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Rigidez à torção (3D)"));
    dialog->setLabelText(tr("Parte da rigidez à torção considerada no cálculo, em %.\n"
                            "100%: seção íntegra. Um valor baixo, como 15%, representa a fissuração e só vale\n"
                            "para torção de compatibilidade: confira o item na NBR 6118 antes de usar."));
    dialog->setInputMode(QInputDialog::IntInput);
    dialog->setIntRange(1, 100);
    dialog->setIntValue(static_cast<int>(std::lround(100 * document_->analysisOptions().torsionStiffness)));
    connect(dialog, &QInputDialog::intValueSelected, this, [this](int percent) {
        auto options = document_->analysisOptions();
        const double value = percent / 100.0;
        if (options.torsionStiffness == value) return;
        const bool had = document_->solved();
        options.torsionStiffness = value;
        document_->setAnalysisOptions(options);
        if (had) document_->analyze();
    });
    dialog->open();
}

void MainWindow::askJoints() {
    const double current = document_->analysisOptions().jointReduction;
    std::vector<double> values{0, 1, 2, 3, 4};
    if (std::find(values.begin(), values.end(), current) == values.end()) values.push_back(current);
    std::sort(values.begin(), values.end());
    QStringList items;
    for (double v : values)
        items << (v > 0 ? tr("Flexíveis: mola do pilar ÷ %1").arg(QString::number(v, 'g', 4).replace('.', ','))
                        : tr("Rígidas (padrão)"));
    auto* dialog = new QInputDialog(this);
    dialog->setObjectName("jointsDialog");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Ligações viga-pilar"));
    dialog->setLabelText(tr("Vale para todas as pontas em que uma linha de vigas de concreto termina num pilar.\n"
                            "Flexível: o pilar recebe menos momento, e o vão da viga recebe mais. O prédio também\n"
                            "fica mais flexível. A mola é 4EI/ℓ do pilar dividida pelo número escolhido.\n"
                            "A NBR 6118 não fixa esse número: a escolha é do projetista."));
    dialog->setComboBoxItems(items);
    dialog->setOkButtonText(tr("Aplicar"));
    dialog->setCancelButtonText(tr("Cancelar"));
    dialog->setTextValue(items[static_cast<int>(std::find(values.begin(), values.end(), current) - values.begin())]);
    connect(dialog, &QInputDialog::textValueSelected, this, [this, items, values](const QString& text) {
        const auto at = items.indexOf(text);
        if (at < 0) return;
        auto options = document_->analysisOptions();
        if (options.jointReduction == values[static_cast<std::size_t>(at)]) return;
        const bool had = document_->solved();
        options.jointReduction = values[static_cast<std::size_t>(at)];
        document_->setAnalysisOptions(options);
        if (had) document_->analyze();
    });
    dialog->open();
}

void MainWindow::syncAnalysis() {
    const int type = static_cast<int>(document_->analysisOptions().type);
    if (analysisBox_) analysisBox_->setCurrentIndex(analysisBox_->findData(type));
    if (type < analysisActions_.size()) analysisActions_[type]->setChecked(true);
    if (weightBox_) {
        const QSignalBlocker block(weightBox_);
        weightBox_->setChecked(document_->analysisOptions().selfWeight);
    }
    if (diaphragmAction_) diaphragmAction_->setChecked(document_->analysisOptions().diaphragm);
    if (meshAction_) meshAction_->setChecked(document_->analysisOptions().slabMesh);
    if (widthAction_) widthAction_->setChecked(document_->analysisOptions().rigidJoints);
    if (deflectionEdit_) {
        const double ratio = document_->analysisOptions().deflectionRatio;
        deflectionEdit_->setText(ratio > 0 ? QString::number(ratio, 'g', 6).replace('.', ',') : QString());
    }
}

void MainWindow::updateModes() {
    const QSignalBlocker block(modeBox_);
    const auto comma = [](double v, int places) { return QString::number(v, 'f', places).replace('.', ','); };
    modeBox_->clear();
    if (showingVibration_ && document_->vibration()) {
        const auto& modes = document_->vibration()->modes;
        for (std::size_t i = 0; i < modes.size(); ++i)
            modeBox_->addItem(tr("Modo %1: f = %2 Hz").arg(i + 1).arg(comma(modes[i].frequency, 2)));
    } else {
        std::vector<double> factors;
        if (const auto& results = document_->results())
            for (const auto& mode : results->modes) factors.push_back(mode.factor);
        if (const auto& spatial = document_->spatialResults())
            for (const auto& mode : spatial->modes) factors.push_back(mode.factor);
        for (std::size_t i = 0; i < factors.size(); ++i)
            modeBox_->addItem(tr("Modo %1: λ = %2").arg(i + 1).arg(comma(factors[i], 3)));
    }
    canvas_->setBucklingMode(0);
}

void MainWindow::showMode(int index) {
    index = std::max(index, 0);
    const auto comma = [](double v, int places) { return QString::number(v, 'f', places).replace('.', ','); };
    Canvas3D* view = view3d_->canvas();
    const auto at = static_cast<std::size_t>(index);
    const auto& vibration = document_->vibration();
    const auto& spatial = document_->spatialResults();
    if (showingVibration_ && vibration && at < vibration->modes.size()) {
        const auto& mode = vibration->modes[at];
        view->setShape(mode.pieces, tr("Vibração, modo %1: f = %2 Hz (a forma não tem escala)")
                                        .arg(index + 1).arg(comma(mode.frequency, 2)));
    } else if (spatial && at < spatial->modes.size() && currentPlot() == Plot::Buckling) {
        const auto& mode = spatial->modes[at];
        view->setShape(mode.pieces, tr("Flambagem, modo %1: λ = %2 (a forma não tem escala)")
                                        .arg(index + 1).arg(comma(mode.factor, 3)));
    } else {
        canvas_->setBucklingMode(index);
        return;
    }
    view->setAnimated(animateBox_->isChecked());
}

void MainWindow::hideShape() {
    if (!showingVibration_ && !view3d_->canvas()->showingShape()) return;
    showingVibration_ = false;
    view3d_->canvas()->setShape({});
    animateOption_->setVisible(false);
    for (auto* a : modeOptions_) a->setVisible(false);
}

void MainWindow::setSkeleton(bool on) {
    const Plot back = std::exchange(beforeSkeleton_, on ? canvas_->plot() : Plot::Structure);
    if (on && canvas_->plot() != Plot::Structure) showPlot(Plot::Structure);
    canvas_->setSkeleton(on);
    view3d_->canvas()->setSkeleton(on);
    showBanners();
    if (!on && back != Plot::Structure && !spatialView()) showPlot(back);
}

void MainWindow::leaveSkeleton() {
    beforeSkeleton_ = Plot::Structure;
    if (skeletonAction_) skeletonAction_->setChecked(false);
}

void MainWindow::updateGroupBanner() {
    int bars = 0, slabs = 0, footings = 0, stairs = 0, works = 0;
    if (document_->hidingAny()) {
        const auto& m = document_->model();
        for (const auto& [id, e] : m.elements()) bars += !document_->elementShown(id);
        for (const auto& [id, slab] : m.slabs()) slabs += !document_->slabShown(slab);
        for (const auto& [id, footing] : m.footings()) footings += !document_->footingShown(footing);
        for (const auto& [id, stair] : m.stairs()) stairs += !document_->stairShown(id);
        for (const auto& [id, elevator] : m.elevators()) stairs += !document_->stairShown(-id);
        for (const auto& [id, w] : m.works()) works += !document_->workShown(id);
    }
    QStringList parts;
    if (bars) parts << tr("%1 barra(s)").arg(bars);
    if (slabs) parts << tr("%1 laje(s)").arg(slabs);
    if (footings) parts << tr("%1 sapata(s)").arg(footings);
    if (stairs) parts << tr("%1 escada(s) ou elevador(es)").arg(stairs);
    if (works) parts << tr("%1 muro(s), reservatório(s) ou consolo(s)").arg(works);
    groupBanner_->setVisible(!parts.isEmpty());
    if (!parts.isEmpty())
        groupBanner_->setText(tr("Fora do desenho: %1. Continuam no cálculo. <a href=\"tudo\">Mostrar tudo</a>")
                                  .arg(parts.join(", ")));
}

void MainWindow::askVibration() {
    auto* dialog = new QDialog(this);
    dialog->setObjectName("vibrationDialog");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Frequências naturais"));
    auto* layout = new QVBoxLayout(dialog);
    auto* hint = new QLabel(tr("Vibração livre, sem amortecimento. O peso próprio das barras sempre conta como "
                               "massa; das cargas, só as verticais para baixo."));
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto* form = new QFormLayout;
    layout->addLayout(form);
    auto* modes = new QSpinBox;
    modes->setObjectName("vibrationModes");
    modes->setRange(1, 30);
    modes->setValue(vibration_.modes);
    auto* share = new QSpinBox;
    share->setObjectName("vibrationLoadShare");
    share->setRange(0, 100);
    share->setSuffix(" %");
    share->setValue(static_cast<int>(std::lround(100 * vibration_.loadsAsMass)));
    form->addRow(tr("Número de modos"), modes);
    form->addRow(tr("Parte das cargas que vira massa"), share);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("Cancelar"));
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, this, [this, dialog, modes, share] {
        vibration_.modes = modes->value();
        vibration_.loadsAsMass = share->value() / 100.0;
        dialog->accept();
        showVibration(vibration_);
    });
    dialog->resize(420, dialog->sizeHint().height());
    dialog->open();
}

void MainWindow::showVibration(const solver::VibrationSettings& settings) {
    hideShape();
    if (!document_->vibrate(settings)) return;
    leaveSkeleton();
    showPlot(Plot::Structure);
    setSpatialView(true);
    Canvas3D* view = view3d_->canvas();
    view->setDiagrams(0);
    // Estrutura plana: vista de frente, como no desenho 2D.
    if (!document_->model().spatial()) view->setPreset(view::Preset::Front);
    showingVibration_ = true;
    updateModes();
    for (auto* a : modeOptions_) a->setVisible(true);
    animateOption_->setVisible(true);
    showMode(0);
    showStage(Stage::Results);
    bottom_->setCurrentWidget(results_);
}

bool MainWindow::spatialView() const { return views_->currentWidget() == view3d_; }

bool MainWindow::setSpatialView(bool on) {
    const auto check = [this](bool value) {
        const QSignalBlocker block(spatialAction_);
        spatialAction_->setChecked(value);
    };
    if (!on && document_->model().spatial()) {
        check(true);
        emit document_->message(tr("Esta estrutura é 3D e só pode ser vista na vista 3D."));
        return false;
    }
    check(on);
    if (!on) hideShape();
    if (on == spatialView()) return true;
    if (on) {
        // Diagramas são do desenho 2D.
        if (canvas_->plot() != Plot::Structure) showPlot(Plot::Structure);
        views_->setCurrentWidget(view3d_);
        view3d_->canvas()->setTool(canvas_->tool());
        view3d_->canvas()->fit();
        view3d_->canvas()->setFocus();
        statusBar()->showMessage(tr("Botão direito: girar · meio: mover · roda: zoom · X, Y, Z: travar"));
    } else {
        views_->setCurrentWidget(canvas_);
        canvas_->fitToModel();
        statusBar()->showMessage(tr("Roda do mouse: zoom. Botão direito ou do meio: mover a vista."));
    }
    // Travas do apoio e direções de carga mudam com a vista.
    panel_->setSpatial(on);
    updateToolOptions();
    return true;
}

void MainWindow::adaptToModel(bool loaded) {
    const bool planar = !document_->model().spatial();
    spatialBanner_->setVisible(!planar);
    // Os diagramas sobre a vista 3D são só das estruturas 3D.
    if (planar) view3d_->canvas()->setDiagrams(0);
    if (loaded) {
        view3d_->reset();
        view3d_->canvas()->setTool(canvas_->tool());
    }
    if (!planar && !spatialView()) setSpatialView(true);
    else if (loaded && planar) setSpatialView(preferSpatial_);
    if (loaded) flatForPlot_ = false;
}

bool MainWindow::showSpatialPlot(Plot plot) {
    const auto keep = [this](Plot value) { plotActions_[static_cast<int>(value)]->setChecked(true); };
    if (plot == Plot::Rotation || plot == Plot::Detailing) {
        emit document_->message(plot == Plot::Rotation
                                    ? tr("Em 3D, os giros dos nós estão na aba Resultados.")
                                    : tr("Em 3D, o detalhamento aparece nas cores das vigas: selecione a viga e "
                                         "tecle D para detalhar."));
        keep(Plot::Structure);
        return false;
    }
    setSpatialView(true);
    if (plot == Plot::Buckling) {
        if (!document_->spatialResults() || document_->spatialResults()->modes.empty()) {
            // Os modos só existem na análise de flambagem.
            const auto previous = document_->analysisOptions();
            auto options = previous;
            options.type = solver::AnalysisType::Buckling;
            document_->setAnalysisOptions(options);
            if (!document_->spatialResults() && !document_->analyze()) {
                document_->setAnalysisOptions(previous);
                keep(Plot::Structure);
                return false;
            }
        }
        view3d_->canvas()->setDiagrams(0);
        keep(Plot::Buckling);
        updateModes();
        for (auto* a : modeOptions_) a->setVisible(true);
        animateOption_->setVisible(true);
        showMode(0);
        return true;
    }
    const unsigned diagrams = plot == Plot::Shear    ? Canvas3D::ShearForce
                              : plot == Plot::Moment ? Canvas3D::BendingMoment
                              : plot == Plot::Axial  ? Canvas3D::AxialForce
                                                     : 0;
    if (plot != Plot::Structure && !document_->spatialResults() && !document_->analyze()) {
        keep(Plot::Structure);
        return false;
    }
    if (plot != Plot::Structure) findChild<QAction*>("toolSelect")->trigger();
    view3d_->canvas()->setDiagrams(diagrams);
    // Em "Estrutura" fica só a estrutura: a deformada é da vista Elástica.
    if (!diagrams) view3d_->canvas()->setShowDeformed(plot == Plot::Deformed);
    keep(plot);
    return true;
}

bool MainWindow::showPlot(Plot plot) {
    hideShape();
    if (plot != Plot::Structure) leaveSkeleton();
    // Estrutura 3D: os resultados aparecem na própria vista 3D.
    if (document_->model().spatial()) return showSpatialPlot(plot);
    // Os diagramas de uma estrutura plana são do desenho 2D; ao sair deles, volta-se à vista 3D.
    if (spatialView() && plot != Plot::Structure) setSpatialView(false), flatForPlot_ = true;
    if (plot == Plot::Buckling && (!document_->results() || document_->results()->modes.empty())) {
        // Os modos só existem na análise de flambagem.
        const auto previous = document_->analysisOptions();
        auto options = previous;
        options.type = solver::AnalysisType::Buckling;
        document_->setAnalysisOptions(options);
        // Sem modos (nada comprimido, por exemplo), o tipo de análise volta a ser o anterior.
        if (!document_->results() && !document_->analyze()) {
            document_->setAnalysisOptions(previous);
            return false;
        }
    }
    const bool drawing = plot == Plot::Structure || plot == Plot::Detailing;  // não exigem cálculo
    const bool available = drawing || document_->results() || document_->analyze();
    if (!available) plot = Plot::Structure;
    if (plot != Plot::Structure) {
        canvas_->setTool(Canvas::Tool::Select);
        findChild<QAction*>("toolSelect")->setChecked(true);
        updateToolOptions();
    }
    canvas_->setPlot(plot);
    plotActions_[static_cast<int>(plot)]->setChecked(true);
    for (auto* a : scaleOptions_) a->setVisible(plot != Plot::Structure && plot != Plot::Detailing);
    for (auto* a : modeOptions_) a->setVisible(plot == Plot::Buckling);
    if (plot == Plot::Structure && std::exchange(flatForPlot_, false)) setSpatialView(true);
    return available;
}

void MainWindow::showTakeoff() {
    const auto set = [](QTextBrowser* view, const QString& html) {
        if (view->property("shownHtml").toString() == html) return;  // mantém a rolagem
        view->setProperty("shownHtml", html);
        view->setHtml(html);
    };
    const auto takeoff = document_->takeoff();
    // O plano de corte pode demorar: só com uma das duas abas à vista.
    const bool wanted = bottom_->currentWidget() == takeoff_ || bottom_->currentWidget() == cutting_;
    static const std::vector<concrete::CutGroup> none;
    if (wanted) QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const auto& cuts = wanted ? document_->cutting(takeoff) : none;
    if (wanted) QGuiApplication::restoreOverrideCursor();
    set(takeoff_, (wanted ? budgetHtml(*document_) : QString()) +
                      takeoffHtml(document_->model(), takeoff, concrete::completed(document_->purchase(), takeoff, document_->model()), cuts, true));
    if (wanted) {
        const QString profiles = shopHtml(document_->shop(), document_->purchase().profileStock);
        set(cutting_, cuts.empty() && !profiles.isEmpty() ? profiles : cuttingHtml(cuts, document_->purchase(), true) + profiles);
    }
}

void MainWindow::goToPending(const Pending& item) {
    const auto& m = document_->model();
    if (item.target == Pending::Target::None || item.ids.isEmpty()) return;
    // A peça pode ter saído do projeto entre a lista e o clique.
    std::vector<model::Point3> points;
    const auto node = [&](int id) {
        if (m.nodes().count(id)) points.push_back(m.point3d(id));
    };
    bool hidden = false;
    for (const int id : item.ids) {
        switch (item.target) {
        case Pending::Target::Bars:
            if (!m.elements().count(id)) break;
            node(m.elements().at(id).start), node(m.elements().at(id).end);
            hidden = hidden || !document_->elementShown(id);
            break;
        case Pending::Target::Nodes: node(id), hidden = hidden || !document_->nodeShown(id); break;
        case Pending::Target::Slabs:
            if (!m.slabs().count(id)) break;
            if (const auto shape = slabs::region(m, m.slabs().at(id)))
                for (const auto& q : shape->outline) points.push_back({q[0], q[1], shape->z});
            hidden = hidden || !document_->slabShown(m.slabs().at(id));
            break;
        case Pending::Target::Footings:
            if (!m.footings().count(id)) break;
            node(m.footings().at(id).node), hidden = hidden || !document_->footingShown(m.footings().at(id));
            break;
        case Pending::Target::Joints:
            if (m.joints().count(id)) node(m.joints().at(id).node);
            break;
        case Pending::Target::Works:
            if (!m.works().count(id)) break;
            for (const auto& face : view::workSolid(m, m.works().at(id)).faces) points.insert(points.end(), face.corners.begin(), face.corners.end());
            hidden = hidden || !document_->workShown(id);
            break;
        case Pending::Target::Stairs:
            if (id > 0 && m.stairs().count(id)) node(m.stairs().at(id).node), hidden = hidden || !document_->stairShown(id);
            if (id < 0 && m.elevators().count(-id))
                for (const int corner : m.elevators().at(-id).corners) node(corner);
            break;
        default: break;
        }
    }
    if (points.empty()) return;
    if (hidden) document_->showEverything();
    leaveSkeleton();
    if (spatialView() || m.spatial() || item.target == Pending::Target::Works) {
        setSpatialView(true);
        view3d_->showAll();
        view3d_->canvas()->focusOn(points);
    } else if (currentPlot() == Plot::Structure) {
        canvas_->fitToModel();
    }
    switch (item.target) {
    case Pending::Target::Bars: document_->select({}, item.ids); break;
    case Pending::Target::Nodes: document_->select(item.ids, {}); break;
    case Pending::Target::Slabs: document_->selectSlabs(item.ids); break;
    case Pending::Target::Footings: document_->selectFootings(item.ids); break;
    case Pending::Target::Stairs: document_->selectStairs(item.ids); break;
    case Pending::Target::Works: document_->selectWorks(item.ids); break;
    case Pending::Target::Joints: {
        QSet<int> nodes;
        for (int id : item.ids)
            if (m.joints().count(id)) nodes << m.joints().at(id).node;
        document_->select(nodes, {});
        break;
    }
    default: break;
    }
}

void MainWindow::openPending(const Pending& item) {
    goToPending(item);
    const auto& m = document_->model();
    switch (item.target) {
    case Pending::Target::Bars: {
        // Várias peças de uma vez não cabem num detalhamento: a lista delas está em Sugerir seções.
        bool one = !item.ids.isEmpty();
        const int detail = one ? m.detailOf(*item.ids.begin()) : 0;
        for (const int id : item.ids) one = one && m.detailOf(id) == detail;
        if (std::all_of(item.ids.begin(), item.ids.end(), [&](int id) { return metal::isSteel(m, id); }) && !item.ids.isEmpty()) openSteel();
        else if (one && (detail || item.ids.size() == 1)) openDetail();
        else openSizing();
        break;
    }
    case Pending::Target::Slabs: openSlabs(); break;
    case Pending::Target::Footings: openFootings(); break;
    case Pending::Target::Stairs: openStairs(); break;
    case Pending::Target::Works: openWorks(); break;
    case Pending::Target::Joints: openSteelJoints(item.ids.isEmpty() ? 0 : *item.ids.begin()); break;
    default: break;
    }
}

void MainWindow::openPurchase() {
    auto* dialog = new PurchaseDialog(document_, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->open();
}

// As faixas de aviso; com os avisos desligados, só uma linha discreta lembra
// que há o que conferir.
void MainWindow::showBanners() {
    for (int i = 0; i < 3; ++i) {
        const QString text = canvas_->alertBanner(static_cast<Canvas::Alert>(i));
        banners_[i]->setText(text);
        banners_[i]->setVisible(!text.isEmpty());
    }
    hiddenBanner_->setVisible((!canvas_->showAlerts() || canvas_->skeleton()) && (document_->overload() || !document_->stressWarnings().empty() ||
                                                          !document_->deflectionWarnings().empty()));
}

void MainWindow::openWalls() {
    QSet<int> beams;
    for (int id : document_->selectedElements())
        if (document_->model().level(id)) beams.insert(id);
    if (beams.isEmpty()) {
        const QString why = tr("Selecione as vigas que recebem a parede e abra de novo.");
        emit document_->message(why);
        auto* box = new QMessageBox(QMessageBox::Information, tr("Paredes"), why, QMessageBox::Ok, this);
        box->setObjectName("wallsRefused");
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->open();
        return;
    }
    auto* dialog = new WallDialog(document_, beams, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->open();
}

void MainWindow::updateShown() {
    const auto& all = document_->combined();
    shownBar_->setVisible(all.has_value());
    if (!all) return;
    const QSignalBlocker block(shownBox_);
    shownBox_->clear();
    const auto text = [](const solver::Combination& c) {
        return QString::fromStdString(c.name() + ": " + c.formula());
    };
    shownBox_->addItem(text(all->base), Document::kCharacteristic);
    if (!all->envelope.high.empty()) shownBox_->addItem(tr("Envoltória ELU"), Document::kEnvelope);
    for (std::size_t i = 0; i < all->list.size(); ++i) shownBox_->addItem(text(all->list[i]), static_cast<int>(i));
    shownBox_->setCurrentIndex(std::max(0, shownBox_->findData(document_->shownCombination())));
}

void MainWindow::showChanges() {
    if (!document_->solved() && !document_->analyze()) return;
    auto* dialog = new ChangesDialog(*document_, this);
    connect(dialog, &ChangesDialog::goTo, this, [this](int detail) {
        if (detail < 0) return document_->selectSlabs({-detail});
        const auto found = document_->model().details().find(detail);
        if (found == document_->model().details().end()) return;
        document_->select({}, QSet<int>(found->second.elements.begin(), found->second.elements.end()));
    });
    dialog->show();
}

void MainWindow::showResults() {
    // Projeto de regras anteriores: na primeira vez que é calculado, diz o que mudou.
    if (document_->solved() && document_->project().rules < persistence::kDetailingRules &&
        !(document_->model().details().empty() && document_->model().slabs().empty()) &&
        warned_ != document_->filePath()) {
        warned_ = document_->filePath();
        QTimer::singleShot(0, this, [this] {
            if (document_->solved() && !changesOf(*document_, document_->project().rules).empty()) showChanges();
        });
    }
    updateShown();
    updateModes();
    // Sem resultados não há diagrama.
    if (!document_->results() && canvas_->plot() != Plot::Structure && canvas_->plot() != Plot::Detailing)
        showPlot(Plot::Structure);
    // Um novo cálculo troca os modos desenhados; uma edição os apaga.
    if (view3d_->canvas()->showingShape()) {
        const bool kept = showingVibration_ ? document_->vibration().has_value()
                                            : document_->spatialResults() &&
                                                  !document_->spatialResults()->modes.empty();
        if (kept) showMode(0);
        else {
            hideShape();
            if (currentPlot() == Plot::Buckling) plotActions_[0]->setChecked(true);
        }
    }
    const auto& overload = document_->overload();
    showBanners();
    const auto& all = document_->combined();
    const QString warning = (overload ? overloadHtml(document_->model(), *overload) : QString()) +
                            (all && document_->solved()
                                 ? combinationsHtml(document_->model(), *all, document_->shownCombination())
                                 : QString());
    if (const auto& results = document_->results()) {
        results_->setHtml(warning + detailsHtml(document_->model(), document_->designs()) +
                          columnsHtml(document_->model(), document_->columnDesigns()) +
                          slabsHtml(document_->slabDesigns()) +
                          stairsHtml(document_->model(), document_->stairDesigns(), document_->elevatorChecks()) +
                          worksHtml(document_->model(), document_->workDesigns()) + steelHtml(document_->steelDesigns()) + jointsHtml(document_->jointDesigns()) +
                          footingsHtml(document_->model(), document_->footingDesigns()) + resultsHtml(document_->model(), *results));
        // Quem está conferindo o quantitativo continua nele.
        if (bottom_->currentWidget() != takeoff_ && bottom_->currentWidget() != cutting_)
            bottom_->setCurrentWidget(results_);
    } else if (const auto& spatial = document_->spatialResults()) {
        results_->setHtml(warning + detailsHtml(document_->model(), document_->designs()) +
                          columnsHtml(document_->model(), document_->columnDesigns()) +
                          slabsHtml(document_->slabDesigns()) +
                          stairsHtml(document_->model(), document_->stairDesigns(), document_->elevatorChecks()) +
                          worksHtml(document_->model(), document_->workDesigns()) + steelHtml(document_->steelDesigns()) + jointsHtml(document_->jointDesigns()) +
                          footingsHtml(document_->model(), document_->footingDesigns()) + spatialResultsHtml(document_->model(), *spatial));
        if (bottom_->currentWidget() != takeoff_ && bottom_->currentWidget() != cutting_)
            bottom_->setCurrentWidget(results_);
    } else if (overload) {
        // A análise de segunda ordem não chega a resultados, mas o aviso vale.
        results_->setHtml(warning);
        bottom_->setCurrentWidget(results_);
    } else if (!results_->toPlainText().isEmpty()) {
        results_->setPlainText(tr("O modelo mudou ou não pôde ser calculado. Use Calcular (F5)."));
    }
    if (const auto& vibration = document_->vibration()) {
        const QString table = vibrationHtml(*vibration);
        results_->setHtml(document_->solved() ? table + results_->toHtml() : table);
    }
}

void MainWindow::updateToolOptions() {
    const auto tool = canvas_->tool();
    const bool load = tool == Canvas::Tool::AddForce || tool == Canvas::Tool::AddMoment ||
                      tool == Canvas::Tool::AddDistributed;
    if (load) leaveSkeleton();  // quem lança uma carga precisa vê-la
    // O apoio é configurado no painel da direita.
    if (tool == Canvas::Tool::AddSupport) document_->clearSelection();
    panel_->setSupportTool(tool == Canvas::Tool::AddSupport);
    const bool moment = tool == Canvas::Tool::AddMoment;
    const bool spread = tool == Canvas::Tool::AddDistributed;
    for (auto* a : loadOptions_) a->setVisible(load);
    for (auto* a : endOptions_) a->setVisible(spread);
    // Em 3D há mais direções e o momento tem eixo.
    const bool space = spatialView();
    for (auto* a : axisOptions_) a->setVisible(load && (!moment || space));

    // Direções disponíveis dependem do tipo de carga e da vista. Para o momento,
    // a lista é de eixos (e só existe em 3D).
    const QString list = moment ? "axes" : QString("%1%2").arg(spread ? 4 : 3).arg(space ? " 3d" : "");
    if (axisBox_->property("list").toString() != list) {
        const QSignalBlocker block(axisBox_);
        const int chosen = axisBox_->currentData().toInt();
        const bool wasAxes = axisBox_->property("list").toString() == "axes";
        axisBox_->setProperty("list", list);
        axisBox_->clear();
        if (moment) {
            axisBox_->addItem(tr("Em torno de Y (de frente)"), static_cast<int>(model::MomentAxis::Front));
            axisBox_->addItem(tr("Em torno de X"), static_cast<int>(model::MomentAxis::X));
            axisBox_->addItem(tr("Em torno de Z"), static_cast<int>(model::MomentAxis::Z));
        } else {
            axisBox_->addItem(tr("Vertical (Z)"), static_cast<int>(model::LoadDirection::Y));
            axisBox_->addItem(tr("Horizontal (X)"), static_cast<int>(model::LoadDirection::X));
            if (space) axisBox_->addItem(tr("Horizontal (Y)"), static_cast<int>(model::LoadDirection::Depth));
            axisBox_->addItem(tr("Perpendicular à barra"), static_cast<int>(model::LoadDirection::Local));
            if (spread)
                axisBox_->addItem(tr("Vertical por metro horizontal"),
                                  static_cast<int>(model::LoadDirection::ProjectedY));
        }
        axisBox_->setCurrentIndex(wasAxes || moment ? 0 : std::max(0, axisBox_->findData(chosen)));
    }
    const auto axis = moment ? model::LoadDirection::Y
                             : static_cast<model::LoadDirection>(axisBox_->currentData().toInt());
    const auto turn = moment && space ? static_cast<model::MomentAxis>(axisBox_->currentData().toInt())
                                      : model::MomentAxis::Front;
    canvas_->loadAxis = turn;

    // E o sentido, da direção.
    const QString kind = moment ? (turn == model::MomentAxis::Front ? "moment" : "turn")
                         : axis == model::LoadDirection::X     ? "x"
                         : axis == model::LoadDirection::Depth ? "depth"
                         : axis == model::LoadDirection::Local ? "local"
                                                               : "y";
    if (senseBox_->property("kind").toString() != kind) {
        const QSignalBlocker block(senseBox_);
        senseBox_->setProperty("kind", kind);
        senseBox_->clear();
        if (kind == "moment") {
            senseBox_->addItem(tr("Anti-horário"), true);
            senseBox_->addItem(tr("Horário"), false);
        } else if (kind == "turn") {
            senseBox_->addItem(tr("Positivo (mão direita)"), true);
            senseBox_->addItem(tr("Negativo"), false);
        } else if (kind == "x") {
            senseBox_->addItem(tr("Para a direita"), true);
            senseBox_->addItem(tr("Para a esquerda"), false);
        } else if (kind == "depth") {
            senseBox_->addItem(tr("No sentido de +Y"), true);
            senseBox_->addItem(tr("No sentido de −Y"), false);
        } else if (kind == "local") {
            senseBox_->addItem(tr("Sentido −y da barra"), false);
            senseBox_->addItem(tr("Sentido +y da barra"), true);
        } else {
            senseBox_->addItem(tr("Para baixo"), false);
            senseBox_->addItem(tr("Para cima"), true);
        }
    }
    qobject_cast<QLabel*>(static_cast<QToolBar*>(unitLabel_->parent())->widgetForAction(unitLabel_))
        ->setText(moment ? " kN·m " : spread ? " kN/m " : " kN ");

    const double sign = senseBox_->currentData().toBool() ? 1 : -1;
    const auto v = units::parseDecimal(loadEdit_->text().toStdString());
    const bool hasEnd = spread && !endEdit_->text().trimmed().isEmpty();
    const auto end = hasEnd ? units::parseDecimal(endEdit_->text().toStdString()) : std::nullopt;
    if (actionBox_->property("space").toBool() != space) {
        const QSignalBlocker block(actionBox_);
        const int chosen = actionBox_->currentData().toInt();
        fillActions(actionBox_, space);
        actionBox_->setProperty("space", space);
        actionBox_->setCurrentIndex(std::max(0, actionBox_->findData(chosen)));
    }
    canvas_->loadAction = static_cast<model::Action>(actionBox_->currentData().toInt());
    canvas_->loadValue.reset();
    canvas_->loadValueEnd.reset();
    canvas_->loadDirection = axis;
    // Uma das pontas pode ser zero (carga triangular), não as duas.
    const bool valid = v && *v >= 0 && (!hasEnd || (end && *end >= 0)) && (*v > 0 || (hasEnd && *end > 0));
    if (valid) {
        canvas_->loadValue = sign * units::fromKilo(*v);
        if (hasEnd) canvas_->loadValueEnd = sign * units::fromKilo(*end);
    }
}

// Avisa uma vez cada situação que impedirá a análise.
void MainWindow::reportProblems() {
    QStringList now;
    for (const auto& text : document_->model().diagnose()) now << QString::fromStdString(text);
    for (const auto& text : now)
        if (!problems_.contains(text)) emit document_->message(tr("Atenção: %1").arg(text));
    problems_ = now;
}

bool MainWindow::openExample(const QString& path) {
    if (!document_->openCopy(path)) return false;
    adaptToModel(true);
    canvas_->fitToModel();
    view3d_->canvas()->fit();
    emit document_->message(tr("Exemplo aberto como cópia, sem nome. Ao salvar, escolha onde guardar: o exemplo não muda."));
    return true;
}

bool MainWindow::openProject(const QString& path) {
    if (!document_->open(path)) return false;
    remembered(path);
    adaptToModel(true);
    canvas_->fitToModel();
    view3d_->canvas()->fit();
    return true;
}

ColumnLinesDialog* MainWindow::showColumnLines() {
    if (!spatialView()) spatialAction_->trigger();
    auto* dialog = findChild<ColumnLinesDialog*>("columnLinesDialog");
    if (!dialog) dialog = new ColumnLinesDialog(document_, view3d_, this);
    dialog->show();
    dialog->raise();
    return dialog;
}

FloorTypeDialog* MainWindow::showFloorTypes() {
    auto* dialog = findChild<FloorTypeDialog*>("floorTypeDialog");
    if (!dialog) dialog = new FloorTypeDialog(document_, this);
    dialog->show();
    dialog->raise();
    return dialog;
}

UnderlayDialog* MainWindow::showUnderlays() {
    if (!spatialView()) spatialAction_->trigger();
    auto* dialog = findChild<UnderlayDialog*>("underlayDialog");
    if (!dialog) dialog = new UnderlayDialog(document_, view3d_, this);
    dialog->show();
    dialog->raise();
    return dialog;
}

bool MainWindow::importRobot(QString path) {
    if (path.isEmpty())
        path = QFileDialog::getOpenFileName(this, tr("Importar do Robot"), {}, tr("Robot (*.rtd *.rtb)"));
    if (path.isEmpty()) return false;
    const QString name = QFileInfo(path).fileName();
    QString refusal;
    const auto listen = connect(document_, &Document::message, this, [&refusal](const QString& text) { refusal = text; });
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const auto imported = document_->importRobot(path);
    QGuiApplication::restoreOverrideCursor();
    disconnect(listen);
    const auto show = [this](QMessageBox::Icon icon, const QString& text, const QString& more, const char* object) {
        auto* box = new QMessageBox(icon, tr("Importar do Robot"), text, QMessageBox::Ok, this);
        box->setTextFormat(Qt::RichText);
        box->setInformativeText(more);
        box->setObjectName(object);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->open();
    };
    if (!imported) {
        show(QMessageBox::Warning, tr("Não foi possível importar %1.").arg(name.toHtmlEscaped()), refusal.toHtmlEscaped(), "robotRefused");
        return false;
    }
    adaptToModel(true);
    canvas_->fitToModel();
    view3d_->canvas()->fit();

    const auto listed = [this](const std::vector<std::string>& lines) {
        QString out = "<ul>";
        for (const auto& line : lines) {
            const QString text = QString::fromStdString(line);
            out += "<li>" + text.toHtmlEscaped() + "</li>";
            emit document_->message(text);
        }
        return out + "</ul>";
    };
    QString more = "<p><b>" + tr("O que veio") + "</b></p>" + listed(imported->notes);
    if (!imported->warnings.empty()) more += "<p><b>" + tr("Confira") + "</b></p>" + listed(imported->warnings);
    // Os nomes mudam (V1, P1...): a correspondência fica nas mensagens, para comparar os resultados.
    QStringList names;
    for (const auto& [id, number] : imported->bars)
        names << tr("%1 = %2").arg(QString::fromStdString(document_->model().elementName(id))).arg(number);
    emit document_->message(tr("Nome no SIGMA = número da barra no Robot: %1.").arg(names.join(", ")));
    more += "<p>" + tr("Os nós têm o mesmo número do Robot. Os nomes das barras mudam: a lista está na aba Mensagens.") + "</p>";
    show(imported->warnings.empty() ? QMessageBox::Information : QMessageBox::Warning,
         tr("<b>%1</b> virou um projeto novo. Salve (Ctrl+S) para guardar.").arg(name.toHtmlEscaped()), more, "robotSummary");
    return true;
}

namespace {
// Nome sugerido: o do projeto, com a nova extensão.
QString beside(const QString& project, const QString& suffix) {
    if (project.isEmpty()) return "estrutura" + suffix;
    const QFileInfo info(project);
    return info.dir().filePath(info.completeBaseName() + suffix);
}
}

bool MainWindow::exportReport(QString path) {
    const auto refuse = [this](const QString& why) {
        emit document_->message(why);
        auto* box = new QMessageBox(QMessageBox::Information, tr("Exportar"), why, QMessageBox::Ok, this);
        box->setObjectName("exportRefused");
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->open();
        return false;
    };
    if (!document_->solved() && !document_->analyze())
        return refuse(tr("A estrutura precisa calcular antes. Veja a aba Mensagens."));
    if (path.isEmpty())
        path = QFileDialog::getSaveFileName(this, tr("Memorial de cálculo"),
                                            beside(document_->filePath(), " - memorial.pdf"), tr("PDF (*.pdf)"));
    if (path.isEmpty()) return false;
    if (!path.endsWith(".pdf", Qt::CaseInsensitive)) path += ".pdf";
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const QString error = writeReport(*document_, path);
    QGuiApplication::restoreOverrideCursor();
    if (!error.isEmpty()) return refuse(error);
    emit document_->message(tr("Memorial gravado em %1.").arg(QDir::toNativeSeparators(path)));
    return true;
}

bool MainWindow::exportMaterials(QString path) {
    const auto refuse = [this](const QString& why) {
        emit document_->message(why);
        auto* box = new QMessageBox(QMessageBox::Information, tr("Lista de materiais e custos"), why, QMessageBox::Ok, this);
        box->setObjectName("exportRefused");
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->open();
        return false;
    };
    if (!document_->solved() && !document_->analyze())
        return refuse(tr("A estrutura precisa calcular antes. Veja a aba Mensagens."));
    QString filter;
    if (path.isEmpty())
        path = QFileDialog::getSaveFileName(this, tr("Lista de materiais e custos"), beside(document_->filePath(), " - materiais.xlsx"),
                                            tr("Excel (*.xlsx);;PDF (*.pdf)"), &filter);
    if (path.isEmpty()) return false;
    if (!path.endsWith(".pdf", Qt::CaseInsensitive) && !path.endsWith(".xlsx", Qt::CaseInsensitive))
        path += filter.startsWith("PDF") ? ".pdf" : ".xlsx";
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const QString error = writeMaterials(*document_, path);
    QGuiApplication::restoreOverrideCursor();
    if (!error.isEmpty()) return refuse(error);
    const int missing = materialBill(*document_).unpriced;
    emit document_->message(tr("Lista de materiais gravada em %1.").arg(QDir::toNativeSeparators(path)) +
                            (missing ? tr(" Faltam %1 preço(s): o total sai sem eles. Informe em Analisar > Preços e barra comercial.").arg(missing) : QString()));
    return true;
}

bool MainWindow::exportCsv(QString path) {
    const auto refuse = [this](const QString& why) {
        emit document_->message(why);
        auto* box = new QMessageBox(QMessageBox::Information, tr("Exportar"), why, QMessageBox::Ok, this);
        box->setObjectName("exportRefused");
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->open();
        return false;
    };
    if (!document_->solved() && !document_->analyze())
        return refuse(tr("A estrutura precisa calcular antes. Veja a aba Mensagens."));
    if (path.isEmpty())
        path = QFileDialog::getSaveFileName(this, tr("Resultados em planilha"),
                                            beside(document_->filePath(), " - resultados.csv"), tr("CSV (*.csv)"));
    if (path.isEmpty()) return false;
    if (!path.endsWith(".csv", Qt::CaseInsensitive)) path += ".csv";
    const QString error = writeCsv(*document_, path);
    if (!error.isEmpty()) return refuse(error);
    emit document_->message(tr("Resultados gravados em %1.").arg(QDir::toNativeSeparators(path)));
    return true;
}

bool MainWindow::exportSheets(QString path) {
    const auto refuse = [this](const QString& why) {
        emit document_->message(why);
        auto* box = new QMessageBox(QMessageBox::Information, tr("Exportar"), why, QMessageBox::Ok, this);
        box->setObjectName("exportRefused");
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->open();
        return false;
    };
    if (!document_->solved() && !document_->analyze())
        return refuse(tr("A estrutura precisa calcular antes. Veja a aba Mensagens."));
    const auto takeoff = document_->takeoff();
    if (takeoff.pieces.empty() && sheetsOf(*document_).empty())
        return refuse(tr("Ainda não há armadura para desenhar: detalhe as vigas e os pilares (D), crie as lajes (L), as "
                         "sapatas (B) ou as escadas (U). Só entra nas pranchas o que atende."));
    if (path.isEmpty())
        path = QFileDialog::getSaveFileName(this, tr("Pranchas de armação"),
                                            beside(document_->filePath(), " - armação.dxf"),
                                            tr("Desenho DXF (*.dxf);;PDF em tamanho real (*.pdf)"));
    if (path.isEmpty()) return false;
    if (!path.endsWith(".dxf", Qt::CaseInsensitive) && !path.endsWith(".pdf", Qt::CaseInsensitive)) path += ".dxf";
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    int count = 0;
    const QString error = writeSheets(*document_, path, &count);
    QGuiApplication::restoreOverrideCursor();
    if (!error.isEmpty()) return refuse(error);
    QString text = tr("%1 prancha(s) gravada(s) em %2.").arg(count).arg(QDir::toNativeSeparators(path));
    // O que não atende fica de fora: precisa ser dito.
    QStringList missing;
    const auto names = [&](const std::vector<int>& ids) {
        for (int id : ids)
            missing << QString::fromStdString(document_->model().elementNames(document_->model().details().at(id).elements));
    };
    names(takeoff.failing), names(takeoff.pending);
    for (int id : takeoff.slabsFailing) missing << QString("L%1").arg(id);
    for (int id : takeoff.footingsFailing) missing << QString::fromStdString(foundations::nameOf(document_->model().footings().at(id)));
    for (int id : takeoff.stairsFailing) missing << QString("ESC%1").arg(id);
    for (const auto& name : takeoff.worksFailing) missing << QString::fromStdString(name);
    if (!missing.isEmpty()) text += " " + tr("FORA das pranchas, por não atender: %1.").arg(missing.join("; "));
    for (const auto& note : document_->shop().notes)
        if (note.find("de fora") != std::string::npos) text += " " + tr("Fabricação do aço: %1").arg(QString::fromStdString(note));
    if (takeoff.undetailedBeams + takeoff.columns)
        text += " " + tr("Há %1 barra(s) sem detalhamento, que não aparecem.").arg(takeoff.undetailedBeams + takeoff.columns);
    emit document_->message(text);
    return true;
}

bool MainWindow::saveProject(bool askPath) {
    QString path = document_->filePath();
    if (askPath || path.isEmpty()) {
        path = QFileDialog::getSaveFileName(this, tr("Salvar projeto"), {}, tr("Projeto (*.viga)"));
        if (path.isEmpty()) return false;
        if (!path.endsWith(".viga", Qt::CaseInsensitive)) path += ".viga";
    }
    if (!document_->save(path)) return false;
    remembered(path);
    return true;
}

void MainWindow::updateState() {
    const QString name = document_->filePath().isEmpty() ? tr("sem nome")
                                                         : QFileInfo(document_->filePath()).fileName();
    setWindowTitle(tr("SIGMA %1 — %2%3")
                       .arg(build::kVersion, name, document_->isModified() ? "*" : ""));
    if (!snapBox_) return;
    const QSignalBlocker a(snapBox_), b(spacingBox_), c(spacingBox_->lineEdit());
    snapBox_->setChecked(document_->snap().enabled);
    spacingBox_->setEditText(QString::fromStdString(units::formatDecimal(document_->snap().spacing)));
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (document_->isModified() && !confirmDiscard()) return event->ignore();
    if (session_) {
        auto& saved = session_->settings();
        saved.setValue("window/geometry", saveGeometry());
        saved.setValue("window/state", saveState(kLayout));
        saved.setValue("window/stage", static_cast<int>(stage()));
        saved.setValue("window/spatial", preferSpatial_);
        saved.setValue("drawing/snap", document_->snapChoice().on);
        saved.setValue("drawing/snapKinds", document_->snapChoice().kinds);
        saved.sync();
        session_->drop();  // fechou como devia: a cópia de recuperação não é mais necessária
    }
    event->accept();
}
}
