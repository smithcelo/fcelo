#pragma once
#include "ui/Document.h"

#include <QWidget>

namespace viga::ui {
class PropertiesPanel : public QWidget {
    Q_OBJECT
public:
    explicit PropertiesPanel(Document* document, QWidget* parent = nullptr);
    void refresh();

private:
    Document* document_;
    QWidget* content_ = nullptr;
};
}
