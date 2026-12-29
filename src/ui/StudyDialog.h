#pragma once
#include "ui/CostStudy.h"
#include "ui/StudyCharts.h"

#include <QDialog>
#include <atomic>
#include <future>
#include <memory>
#include <mutex>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QTableWidget;
class QTabWidget;
class QTimer;

namespace viga::ui {
class Document;

// O relatório do estudo, para o PDF; as figuras entram como em reportHtml.
QString studyHtml(const StudyResult& r, const StudySettings& s, const QString& project, int width);

// Otimizar o custo do prédio inteiro. O estudo roda à parte, numa cópia: a janela continua
// respondendo e o projeto só muda em "Aplicar ao projeto".
class StudyDialog : public QDialog {
    Q_OBJECT
public:
    explicit StudyDialog(Document* document, QWidget* parent = nullptr);
    ~StudyDialog() override;
    const StudyResult* result() const { return result_ ? &*result_ : nullptr; }
    bool running() const { return future_.valid(); }
    bool savePdf(const QString& path);  // sem perguntar o nome; os testes usam

protected:
    void reject() override;

private:
    struct Shared {  // entre a janela e o estudo
        std::atomic<bool> stop{false};
        std::mutex lock;
        std::string stage;
        double best = 0;
        bool failing = false;
    };
    bool readSettings();
    void start();
    void poll();
    void present(const StudyResult& r);
    void apply();
    void busy(bool on);

    Document* document_;
    StudySettings settings_;
    std::optional<StudyResult> result_;
    std::future<StudyResult> future_;
    std::shared_ptr<Shared> shared_;
    QTimer* timer_;
    QCheckBox *beams_, *columns_, *slabs_, *footings_, *beamWidth_, *columnWidth_, *stepped_;
    QLineEdit *concrete_, *step_, *steel_, *form_, *columnForm_, *slabForm_, *footingForm_, *filler_, *maxBeam_, *minSlab_, *minutes_;
    QComboBox *beamTypes_, *columnTypes_;
    std::vector<QCheckBox*> classes_;
    QWidget* choices_;
    QPushButton *run_, *stop_, *apply_, *pdf_;
    QLabel *headline_, *status_, *notes_;
    QProgressBar* bar_;
    QTabWidget* tabs_;
    StackedBars *parts_, *grades_;
    PointsLine *beamKinds_, *columnKinds_, *history_;
    QTableWidget *amounts_, *pieces_, *scenarios_, *remaining_;
};
}
