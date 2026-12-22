#include "ui/MainWindow.h"

#include "BuildInfo.h"
#include "ui/AuditDialog.h"

#include <QAction>
#include <QCoreApplication>
#include <QDockWidget>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QStatusBar>
#include <QToolBar>

namespace viga::ui {
MainWindow::MainWindow(QString auditDir, QWidget* parent)
    : QMainWindow(parent), auditDir_(std::move(auditDir)) {
    setWindowTitle(tr("Análise de Vigas %1").arg(build::kVersion));
    resize(1100, 700);

    auto* canvas = new QLabel(tr("Área de desenho\n(nós e elementos chegam no Marco 2)"));
    canvas->setObjectName("drawingArea");
    canvas->setAlignment(Qt::AlignCenter);
    canvas->setStyleSheet("background: white; color: #555;");
    setCentralWidget(canvas);

    auto* properties = new QDockWidget(tr("Propriedades"), this);
    properties->setObjectName("propertiesDock");
    auto* empty = new QLabel(tr("Nada selecionado"));
    empty->setAlignment(Qt::AlignTop | Qt::AlignHCenter);
    empty->setMinimumWidth(220);
    properties->setWidget(empty);
    addDockWidget(Qt::RightDockWidgetArea, properties);

    auto* messages = new QDockWidget(tr("Mensagens e resultados"), this);
    messages->setObjectName("messagesDock");
    auto* log = new QPlainTextEdit;
    log->setObjectName("messages");
    log->setReadOnly(true);
    log->setPlainText(tr("Versão %1, commit %2")
                          .arg(build::kVersion, QString::fromLatin1(build::kCommit).left(10)));
    log->setMaximumHeight(140);
    messages->setWidget(log);
    addDockWidget(Qt::BottomDockWidgetArea, messages);

    auto* quit = new QAction(tr("Sair"), this);
    quit->setObjectName("actionQuit");
    quit->setShortcut(QKeySequence::Quit);
    connect(quit, &QAction::triggered, this, &QWidget::close);

    auto* audit = new QAction(tr("Estado da auditoria"), this);
    audit->setObjectName("actionAudit");
    connect(audit, &QAction::triggered, this, [this] {
        auto* dialog = new AuditDialog(auditDir_, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->open();
    });

    auto* about = new QAction(tr("Sobre"), this);
    about->setObjectName("actionAbout");
    connect(about, &QAction::triggered, this, [this] {
        auto* box = new QMessageBox(QMessageBox::Information, tr("Sobre"),
            tr("Análise de Vigas %1\n\nUsa a biblioteca Qt %2 sob a licença LGPL v3.\n"
               "Textos das licenças na pasta \"licencas\".").arg(build::kVersion, qVersion()),
            QMessageBox::Ok, this);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->open();
    });

    menuBar()->addMenu(tr("&Arquivo"))->addAction(quit);
    auto* help = menuBar()->addMenu(tr("A&juda"));
    help->addAction(audit);
    help->addAction(about);

    auto* toolbar = addToolBar(tr("Principal"));
    toolbar->setObjectName("mainToolBar");
    toolbar->addAction(audit);

    statusBar()->showMessage(tr("Pronto"));
}
}
