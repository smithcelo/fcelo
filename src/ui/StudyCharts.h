#pragma once
#include <QString>
#include <QStringList>
#include <QWidget>
#include <vector>

// Gráficos do estudo de custo: barras empilhadas e linha com pontos. O valor aparece ao passar o mouse.
namespace viga::ui {
class StackedBars : public QWidget {
public:
    struct Row {
        QString label;
        std::vector<double> values;
        QString end;           // escrito depois da barra
        bool spaced = false;   // começa um grupo
        bool faded = false;    // situação de comparação
    };
    explicit StackedBars(QStringList series, QWidget* parent = nullptr);
    void setRows(std::vector<Row> rows);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent*) override;
    bool event(QEvent* e) override;

private:
    int rowTop(std::size_t row) const;
    QStringList series_;
    std::vector<Row> rows_;
    std::vector<std::pair<QRectF, QString>> hits_;
};

class PointsLine : public QWidget {
public:
    explicit PointsLine(QWidget* parent = nullptr);
    // step: patamares (o valor vale até o próximo). mark: ponto destacado, −1 = nenhum.
    void setPoints(std::vector<std::pair<double, double>> points, const QString& across, bool step, int mark = -1);
    QSize sizeHint() const override { return {420, 230}; }
    QSize minimumSizeHint() const override { return {280, 170}; }

protected:
    void paintEvent(QPaintEvent*) override;
    bool event(QEvent* e) override;

private:
    std::vector<std::pair<double, double>> points_;
    QString across_;
    bool step_ = false;
    int mark_ = -1;
    std::vector<QPointF> at_;
};

QString reais(double value);  // "R$ 240.246"
}
