#pragma once
#include <QFrame>
#include <QScrollArea>

namespace viga::ui {
// Barra de rolagem quando o conteúdo é maior que o espaço; se couber, ele ocupa tudo.
inline QScrollArea* scrollable(QWidget* content, bool sideways = true, QSize least = {}) {
    auto* out = new QScrollArea;
    out->setWidgetResizable(true);
    out->setFrameShape(QFrame::NoFrame);
    if (!sideways) out->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    out->setWidget(content);
    if (least.isValid()) out->setMinimumSize(least);
    return out;
}
}
