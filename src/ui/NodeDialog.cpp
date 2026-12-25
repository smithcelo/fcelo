#include "ui/NodeDialog.h"

#include "ui/SheetExport.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace viga::ui {
DrawingView::DrawingView(QWidget* parent) : QWidget(parent) {
    setObjectName("drawingView");
    setMinimumSize(360, 320);
    setCursor(Qt::OpenHandCursor);
}

void DrawingView::setDrawing(drawing::Drawing drawing) {
    drawing_ = std::move(drawing);
    zoom_ = 1, pan_ = {};
    update();
}

void DrawingView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), Qt::white);
    const drawing::Box box = drawing_.bounds();
    if (box.empty()) {
        p.drawText(rect(), Qt::AlignCenter, tr("Sem desenho para esta ligação."));
        return;
    }
    p.setRenderHint(QPainter::Antialiasing);
    constexpr double kMargin = 10;  // unidades do desenho
    drawing::Sheet sheet;
    sheet.width = box.width() + 2 * kMargin, sheet.height = box.height() + 2 * kMargin;
    sheet.drawing.add(drawing_, {kMargin - box.x0, kMargin - box.y0});
    const double unit = zoom_ * std::min(width() / sheet.width, height() / sheet.height);  // pontos por unidade
    p.translate(QPointF(width() / 2.0, height() / 2.0) + pan_ - QPointF(sheet.width * unit / 2, sheet.height * unit / 2));
    paintSheet(p, sheet, unit * 5);
}

void DrawingView::wheelEvent(QWheelEvent* event) {
    const double factor = std::pow(1.0015, event->angleDelta().y()), next = std::clamp(zoom_ * factor, 1.0, 12.0);
    const QPointF from = event->position() - QPointF(width() / 2.0, height() / 2.0);
    pan_ = from - (from - pan_) * (next / zoom_);
    zoom_ = next;
    if (zoom_ <= 1) pan_ = {};
    update();
    event->accept();
}

void DrawingView::mousePressEvent(QMouseEvent* event) { last_ = event->position(); }

void DrawingView::mouseMoveEvent(QMouseEvent* event) {
    if (!(event->buttons() & Qt::LeftButton)) return;
    pan_ += event->position() - last_, last_ = event->position();
    update();
}

void DrawingView::mouseDoubleClickEvent(QMouseEvent*) {
    zoom_ = 1, pan_ = {};
    update();
}

NodeDialog::NodeDialog(const QString& title, const QStringList& names, std::function<drawing::Drawing(int)> draw, QWidget* parent)
    : QDialog(parent) {
    setObjectName("nodeDialog");
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(title);
    QSize size(900, 760);
    if (const auto* display = screen()) size = size.boundedTo(display->availableGeometry().size() - QSize(40, 60));
    resize(size);
    setWindowFlag(Qt::WindowMaximizeButtonHint);
    list_ = new QComboBox;
    list_->setObjectName("nodeList");
    list_->addItems(names);
    view_ = new DrawingView;
    auto* hint = new QLabel(tr("Roda do mouse amplia, arrastar move e o duplo clique volta ao desenho inteiro."));
    auto* buttons = new QDialogButtonBox;
    buttons->addButton(tr("Fechar"), QDialogButtonBox::RejectRole);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(list_);
    layout->addWidget(view_, 1);
    layout->addWidget(hint);
    layout->addWidget(buttons);
    const auto show = [this, draw = std::move(draw)](int index) {
        if (index >= 0) view_->setDrawing(draw(index));
    };
    connect(list_, &QComboBox::currentIndexChanged, this, show);
    show(names.isEmpty() ? -1 : 0);
}
}
