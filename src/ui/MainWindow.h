#pragma once
#include "ui/Canvas.h"
#include "ui/Document.h"

#include <QMainWindow>
#include <functional>

class QCheckBox;
class QComboBox;

namespace viga::ui {
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    // auditDir: pasta "audit" que acompanha o executável.
    explicit MainWindow(QString auditDir, QWidget* parent = nullptr);

    Document* document() { return document_; }
    Canvas* canvas() { return canvas_; }
    bool openProject(const QString& path);
    // Pergunta se pode descartar alterações não salvas; os testes substituem.
    std::function<bool()> confirmDiscard;

protected:
    void closeEvent(QCloseEvent*) override;

private:
    void buildActions();
    bool saveProject(bool askPath);
    void updateState();

    QString auditDir_;
    Document* document_;
    Canvas* canvas_;
    QCheckBox* snapBox_ = nullptr;
    QComboBox* spacingBox_ = nullptr;
};
}
