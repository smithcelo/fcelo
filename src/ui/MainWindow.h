#pragma once
#include <QCoreApplication>
#include <QMainWindow>

namespace viga::ui {
class MainWindow : public QMainWindow {
    Q_DECLARE_TR_FUNCTIONS(viga::ui::MainWindow)
public:
    // auditDir: pasta "audit" que acompanha o executável.
    explicit MainWindow(QString auditDir, QWidget* parent = nullptr);

private:
    QString auditDir_;
};
}
