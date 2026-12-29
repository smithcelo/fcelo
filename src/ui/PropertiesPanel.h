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
    model::Support newSupport() const { return spatial_ ? newSupport3d_ : newSupport_; }
    // Na vista 3D o apoio tem seis travas e as cargas, três direções.
    void setSpatial(bool spatial);

signals:
    void newGroupRequested();
    void detailRequested();
    void slabsRequested();
    void footingsRequested();
    void worksRequested();
    void stairsRequested();
    void newSupportChanged(const viga::model::Support& support);

private:
    Document* document_;
    QWidget* content_ = nullptr;
    bool supportTool_ = false, spatial_ = false;
    model::Support newSupport_ = model::kPinned, newSupport3d_ = model::kFixed3d;
};
}
