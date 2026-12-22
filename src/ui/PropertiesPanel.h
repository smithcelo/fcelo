#pragma once
#include "ui/Document.h"

#include <QWidget>

namespace viga::ui {
class PropertiesPanel : public QWidget {
    Q_OBJECT
public:
    explicit PropertiesPanel(Document* document, QWidget* parent = nullptr);
    void refresh();
    // Com a ferramenta de apoio ativa, o painel configura o próximo apoio.
    void setSupportTool(bool active);
    model::Support newSupport() const { return newSupport_; }

signals:
    void detailRequested();
    void newSupportChanged(const viga::model::Support& support);

private:
    Document* document_;
    QWidget* content_ = nullptr;
    bool supportTool_ = false;
    model::Support newSupport_ = model::kPinned;
};
}
