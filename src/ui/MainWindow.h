#pragma once
#include "ui/Canvas.h"
#include "ui/View3D.h"
#include "ui/Document.h"

#include <QMainWindow>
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

namespace viga::ui {
class PropertiesPanel;
class GroupPanel;
class PasteBar;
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

protected:
    void closeEvent(QCloseEvent*) override;

private:
    bool showSpatialPlot(Plot plot);
    void buildActions();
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
    QLabel* groupBanner_ = nullptr;  // há grupos ocultos
    GroupPanel* groups_ = nullptr;
    QDockWidget* groupDock_ = nullptr;
    QAction* skeletonAction_ = nullptr;
    QAction* propertiesAction_ = nullptr;
    Plot beforeSkeleton_ = Plot::Structure;  // no desenho 2D, para onde voltar
    PasteBar* pasteBar_ = nullptr;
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
};
}
