#pragma once
#include <QWidget>
#include <string>
#include <vector>

namespace viga::ui {
// Desenho em escala da seção, para identificar cada medida.
class SectionPreview : public QWidget {
public:
    explicit SectionPreview(QWidget* parent = nullptr);
    // Medidas impossíveis ou incompletas: desenha proporções ilustrativas.
    void setShape(const std::string& shape, std::vector<double> dimensions);

protected:
    void paintEvent(QPaintEvent*) override;

private:
    std::string shape_ = "custom";
    std::vector<double> d_;
};
}
