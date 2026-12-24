#pragma once
#include "core/concrete/Column.h"

#include <QStringList>
#include <QWidget>

// Desenhos do detalhamento de pilar: a seção com as barras e estribos de um
// lance e o diagrama de interação Mh × Mb na normal do caso crítico.
namespace viga::ui {

class ColumnSectionDrawing : public QWidget {
    Q_OBJECT
public:
    explicit ColumnSectionDrawing(QWidget* parent = nullptr);
    // direction: a que eixo da estrutura a altura h corresponde.
    void setLance(const concrete::Lance& lance, double cover, const QString& direction);
    void clear();
    QStringList lines() const;  // o texto abaixo do desenho
    int barsShown() const;

protected:
    void paintEvent(QPaintEvent*) override;

private:
    concrete::Lance lance_;
    double cover_ = 0;
    QString direction_;
};

class InteractionDrawing : public QWidget {
    Q_OBJECT
public:
    explicit InteractionDrawing(QWidget* parent = nullptr);
    void setLance(const concrete::Params& params, const concrete::Lance& lance, double cover);
    void clear();
    int demandPoints() const { return static_cast<int>(cases_.size()); }
    double normal() const { return n_; }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    std::vector<std::array<double, 2>> contour_;
    std::vector<concrete::ColumnCase> cases_;  // os de mesma normal do crítico
    double n_ = 0;
    concrete::ColumnShape shape_ = concrete::ColumnShape::Rectangle;
    int critical_ = 0;
};
}
