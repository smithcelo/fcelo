#pragma once
#include "ui/Canvas.h"
#include "ui/View3D.h"
#include "ui/Document.h"
#include "ui/SearchBox.h"

#include <QMainWindow>
#include <array>
#include <functional>

class QLabel;
class QDockWidget;
class QCheckBox;
class QComboBox;
class QStackedWidget;
class QTabWidget;
class QTextEdit;
class QTextBrowser;
class QLineEdit;
class QMenu;
class QTabBar;
class QToolBar;
class QTimer;

namespace viga::ui {
class ConsiderationsPanel;
class ResultsTable;
class Session;
class PropertiesPanel;
class GroupPanel;
class PasteBar;
class CalcSummary;
class PendingPanel;
struct Pending;
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    // auditDir: pasta "audit" que acompanha o executável.
    explicit MainWindow(QString auditDir, QWidget* parent = nullptr);

    Document* document() { return document_; }
    Canvas* canvas() { return canvas_; }
    View3D* view3d() { return view3d_; }
    // Alterna entre o desenho 2D e a vista 3D; estrutura 3D só tem a 3D.
    bool spatialView() const;
    bool setSpatialView(bool on);
    bool openProject(const QString& path);
    // Abre um dos projetos da pasta exemplos como cópia sem nome: salvar pede outro lugar, e o exemplo fica como veio.
    bool openExample(const QString& path);
    void setExamplesFolder(const QString& folder) { examplesFolder_ = folder; }
    // Abre um arquivo do Robot como projeto novo e mostra o que veio e o que falta conferir.
    bool importRobot(QString path = {});
    // Planta de arquitetura em DXF atrás do desenho 3D; devolve a janela dela.
    class UnderlayDialog* showUnderlays();
    // A seção e o alinhamento de cada pilar, de baixo a cima; e os pisos que se repetem.
    class ColumnLinesDialog* showColumnLines();
    class FloorTypeDialog* showFloorTypes();
    // Memorial (PDF) e resultados (CSV). Sem caminho, pergunta onde gravar.
    bool exportReport(QString path = {});
    bool exportCsv(QString path = {});
    bool exportMaterials(QString path = {});  // .xlsx ou .pdf, pela extensão
    // Pranchas de armação em DXF ou PDF, conforme a extensão.
    bool exportSheets(QString path = {});
    // Calcula se preciso; devolve false (e fica na estrutura) se não houver resultado.
    bool showPlot(Plot plot);
    // Pergunta se pode descartar alterações não salvas; os testes substituem.
    std::function<bool()> confirmDiscard;
    // As abas da barra de cima, na ordem em que o projeto anda.
    enum class Stage { Model, Loads, Calculate, Results, Design, Deliver };
    Stage stage() const;
    void showStage(Stage stage);
    // Liga a memória do programa na pasta: recentes, janela e cópia de recuperação.
    void enableSession(const QString& dir);
    Session* session() { return session_; }
    class Hotkeys* hotkeys() { return hotkeys_; }
    class HotkeyDialog* showHotkeys();

protected:
    void closeEvent(QCloseEvent*) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    bool showSpatialPlot(Plot plot);
    void buildActions();
    void buildButtonCommands();  // comandos dos botões e caixas que não estão nos menus
    // Muda opções do cálculo; se já havia resultado, calcula de novo e mantém a vista.
    void changeOptions(const std::function<void(solver::Options&)>& edit);
    void syncContext();  // a terceira barra aparece só com o que mostrar
    std::vector<SearchBox::Entry> searchEntries();
    void fillRecent();
    void fillExamples();
    void remembered(const QString& path);
    void offerRecovery();
    void resetLayout();
    void watchDocks();   // avisa quando um painel solto cobre o desenho
    void updateLoose();
    bool covering(const QDockWidget* dock) const;
    bool saveProject(bool askPath);
    void updateState();
    void updateToolOptions();
    void reportProblems();
    void showResults();
    void showBanners();
    void showTakeoff();
    // Seleciona e enquadra a peça de uma pendência; ligando de volta o que estiver oculto.
    void goToPending(const Pending& item);
    void openPending(const Pending& item);
    void openPurchase();
    void calculate();
    // Troca o tipo de análise; se havia resultados, recalcula e mantém a vista.
    void applyDeflectionLimit();
    void setSelfWeight(bool on);
    void setDiaphragm(bool on);
    void openDetail();
    void detailAll();  // F6: todas as vigas e pilares de uma vez
    void openSlabs();
    void openFootings();
    void openStairs();
    void openWorks();
    void openSteel();
    void openSteelJoints(int id = 0);
    void openSizing();
    void openWalls();
    void updateShown();  // lista do que mostrar: característico, envoltória, combinações
    void chooseAnalysis(solver::AnalysisType type);
    void askTorsionStiffness();
    void askJoints();
    void syncAnalysis();
    void updateModes();
    // Modos de flambagem e de vibração, desenhados na vista 3D.
    void showMode(int index);
    void hideShape();
    void setSkeleton(bool on);
    void leaveSkeleton();  // outra vista foi pedida
    void updateGroupBanner();
    void askVibration();
    void showVibration(const solver::VibrationSettings& settings);
    Plot currentPlot() const;
    void startPaste();
    void startMotion(bool mirror);
    void focusDrawing();
    // Projeto novo ou aberto, e modelo que ganhou ou perdeu a terceira dimensão.
    void adaptToModel(bool loaded);

    QString auditDir_;
    Document* document_;
    Canvas* canvas_;
    View3D* view3d_;
    QStackedWidget* views_ = nullptr;
    QLabel* hiddenBanner_ = nullptr;
    QLabel* spatialBanner_ = nullptr;
    QLabel* looseBanner_ = nullptr;
    QTimer* looseTimer_ = nullptr;
    QLabel* groupBanner_ = nullptr;  // há grupos ocultos
    GroupPanel* groups_ = nullptr;
    QDockWidget* groupDock_ = nullptr;
    QAction* skeletonAction_ = nullptr;
    QAction* propertiesAction_ = nullptr;
    Plot beforeSkeleton_ = Plot::Structure;  // no desenho 2D, para onde voltar
    PasteBar* pasteBar_ = nullptr;
    bool preferSpatial_ = false;  // a última vista que o usuário escolheu
    bool flatForPlot_ = false;    // saiu do 3D só para mostrar um diagrama
    QAction* spatialAction_ = nullptr;
    QLabel* banners_[3] = {};  // flambagem, tensão, flecha
    QLineEdit* deflectionEdit_ = nullptr;
    QCheckBox* snapBox_ = nullptr;
    QCheckBox* weightBox_ = nullptr;
    QAction* diaphragmAction_ = nullptr;
    QAction* meshAction_ = nullptr;
    QAction* widthAction_ = nullptr;
    QString warned_;  // projeto cujas mudanças de armação já foram mostradas
    void showChanges();
    QComboBox* spacingBox_ = nullptr;
    // Opções da ferramenta ativa.
    PropertiesPanel* panel_ = nullptr;
    QComboBox* senseBox_ = nullptr;
    QLineEdit* loadEdit_ = nullptr;
    QList<QAction*> loadOptions_, endOptions_, axisOptions_;
    QComboBox* axisBox_ = nullptr;
    QComboBox* actionBox_ = nullptr;
    QComboBox* shownBox_ = nullptr;
    QWidget* shownBar_ = nullptr;
    QLineEdit* endEdit_ = nullptr;
    QAction* unitLabel_ = nullptr;
    QStringList problems_;
    QTabWidget* bottom_ = nullptr;
    CalcSummary* summary_ = nullptr;
    QTextEdit* results_ = nullptr;
    QTextBrowser* takeoff_ = nullptr;
    QTextBrowser* cutting_ = nullptr;
    PendingPanel* pending_ = nullptr;
    QAction* plotActions_[8] = {};
    QComboBox* analysisBox_ = nullptr;
    QList<QAction*> analysisActions_;
    QComboBox* modeBox_ = nullptr;
    QList<QAction*> modeOptions_;
    QCheckBox* animateBox_ = nullptr;
    QAction* animateOption_ = nullptr;
    bool showingVibration_ = false;
    solver::VibrationSettings vibration_;
    QList<QAction*> scaleOptions_;
    QTabBar* tabs_ = nullptr;
    std::array<QToolBar*, 6> stages_{};
    QToolBar* contextBar_ = nullptr;
    QDockWidget* considerationsDock_ = nullptr;
    ResultsTable* table_ = nullptr;
    SearchBox* search_ = nullptr;
    Session* session_ = nullptr;
    QMenu* recentMenu_ = nullptr;
    Hotkeys* hotkeys_ = nullptr;
    QMenu* exampleMenu_ = nullptr;
    QString examplesFolder_;  // ao lado do programa
};
}
