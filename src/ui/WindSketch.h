#pragma once
#include "core/actions/ShedWind.h"

#include <QImage>
#include <QString>

// O vento num galpão, para a janela e o memorial: desenho com os coeficientes externos e o cálculo.
namespace viga::ui {
QImage shedWindImage(const actions::ShedWind& wind, int width);
QString shedWindHtml(const actions::ShedWind& wind, const actions::WindSettings& settings);
}
