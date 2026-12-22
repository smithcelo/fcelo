#pragma once
#include "ui/Canvas.h"
#include "ui/Document.h"

#include <QMainWindow>
#include <functional>

class QCheckBox;
class QComboBox;
class QTabWidget;
class QTextEdit;
class QLineEdit;

namespace viga::ui {
class PropertiesPanel;
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    // auditDir: pasta "audit" que acompanha o executável.
    explicit MainWindow(QString auditDir, QWidget* parent = nullptr);

    Document* document() { return document_; }
    Canvas* canvas() { return canvas_; }
    bool openProject(const QString& path);
    // Calcula se preciso; devolve false (e fica na estrutura) se não houver resultado.
    bool showPlot(Plot plot);
    // Pergunta se pode descartar alterações não salvas; os testes substituem.
    std::function<bool()> confirmDiscard;

protected:
    void closeEvent(QCloseEvent*) override;

private:
    void buildActions();
    bool saveProject(bool askPath);
    void updateState();
    void updateToolOptions();
    void reportProblems();
    void showResults();

    QString auditDir_;
    Document* document_;
    Canvas* canvas_;
    QCheckBox* snapBox_ = nullptr;
    QComboBox* spacingBox_ = nullptr;
    // Opções da ferramenta ativa.
    PropertiesPanel* panel_ = nullptr;
    QComboBox* senseBox_ = nullptr;
    QLineEdit* loadEdit_ = nullptr;
    QList<QAction*> loadOptions_, endOptions_, axisOptions_;
    QComboBox* axisBox_ = nullptr;
    QLineEdit* endEdit_ = nullptr;
    QAction* unitLabel_ = nullptr;
    QStringList problems_;
    QTabWidget* bottom_ = nullptr;
    QTextEdit* results_ = nullptr;
    QAction* plotActions_[6] = {};
    QList<QAction*> scaleOptions_;
};
}
