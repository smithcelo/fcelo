#include "ui/NodeDialog.h"

#include "ui/SheetExport.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QTabBar>
#include <QTabWidget>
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

CageView::CageView(QWidget* parent) : QWidget(parent) {
    setObjectName("cageView");
    setMinimumSize(360, 320);
    setCursor(Qt::OpenHandCursor);
}

void CageView::setCage(concrete::NodeCage cage) {
    cage_ = std::move(cage);
    std::array<double, 3> low{1e9, 1e9, 1e9}, high{-1e9, -1e9, -1e9};
    const auto take = [&](const std::array<double, 3>& q) {
        for (std::size_t i = 0; i < 3; ++i) low[i] = std::min(low[i], q[i]), high[i] = std::max(high[i], q[i]);
    };
    for (const auto& edge : cage_.concrete)
        for (const auto& q : edge) take(q);
    for (const auto& bar : cage_.bars)
        for (const auto& q : bar.points) take(q);
    size_ = 0.1;
    if (low[0] < high[0] || low[2] < high[2])
        for (std::size_t i = 0; i < 3; ++i) centre_[i] = (low[i] + high[i]) / 2, size_ = std::max(size_, high[i] - low[i]);
    update();
}

void CageView::setStirrups(bool on) { stirrups_ = on, update(); }

void CageView::paintEvent(QPaintEvent*) {
    using Kind = concrete::CageBar::Kind;
    QPainter p(this);
    p.fillRect(rect(), Qt::white);
    p.setRenderHint(QPainter::Antialiasing);
    const double unit = zoom_ * std::min(width(), height()) / (1.35 * size_);
    const double ct = std::cos(turn_), st = std::sin(turn_), ci = std::cos(tilt_), si = std::sin(tilt_);
    const QPointF middle = QPointF(width() / 2.0, height() / 2.0) + pan_;
    // Na tela e a profundidade (maior: mais perto).
    const auto project = [&](const std::array<double, 3>& q) {
        const double x = q[0] - centre_[0], y = q[1] - centre_[1], z = q[2] - centre_[2];
        const double right = x * ct + y * st, away = -x * st + y * ct;
        return std::pair{middle + QPointF(right * unit, -(z * ci + away * si) * unit), z * si - away * ci};
    };
    p.setPen(QPen(QColor(190, 190, 190), 1));
    for (const auto& edge : cage_.concrete)
        for (std::size_t i = 1; i < edge.size(); ++i) p.drawLine(project(edge[i - 1]).first, project(edge[i]).first);
    struct Stroke {
        double depth;
        QPointF a, b;
        double diameter;
        QColor colour;
    };
    std::vector<Stroke> strokes;
    for (const auto& bar : cage_.bars) {
        const bool thin = bar.kind == Kind::Tie || bar.kind == Kind::Stirrup;
        if (thin && !stirrups_) continue;
        const QColor colour = bar.kind == Kind::Column    ? QColor(40, 40, 40)
                              : bar.kind == Kind::Starter ? QColor(130, 60, 170)
                              : bar.kind == Kind::Top     ? QColor(200, 30, 30)
                              : bar.kind == Kind::Bottom  ? QColor(30, 90, 200)
                              : bar.kind == Kind::Hairpin ? QColor(220, 130, 0)
                                                          : QColor(60, 150, 90);
        const auto segment = [&](const std::array<double, 3>& a, const std::array<double, 3>& b) {
            // Em pedaços curtos, para a ordem de desenho acertar onde as barras se cruzam.
            const double length = std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
            const int parts = std::max(1, static_cast<int>(std::ceil(length / 0.08)));
            auto before = project(a);
            for (int k = 1; k <= parts; ++k) {
                const double t = static_cast<double>(k) / parts;
                const auto now = project({a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t});
                strokes.push_back({(before.second + now.second) / 2, before.first, now.first, bar.diameter, colour});
                before = now;
            }
        };
        for (std::size_t i = 1; i < bar.points.size(); ++i) segment(bar.points[i - 1], bar.points[i]);
        if (bar.closed && bar.points.size() > 2) segment(bar.points.back(), bar.points.front());
    }
    std::stable_sort(strokes.begin(), strokes.end(), [](const Stroke& a, const Stroke& b) { return a.depth < b.depth; });
    for (const auto& s : strokes) {
        const double wide = std::max(1.2, s.diameter * unit);
        // Contorno claro: separa a barra da frente da que passa atrás.
        p.setPen(QPen(Qt::white, wide + 2, Qt::SolidLine, Qt::FlatCap)), p.drawLine(s.a, s.b);
        p.setPen(QPen(s.colour, wide, Qt::SolidLine, Qt::RoundCap)), p.drawLine(s.a, s.b);
    }
    // Legenda.
    const std::pair<QString, QColor> names[] = {{tr("pilar"), QColor(40, 40, 40)}, {tr("vigas, em cima"), QColor(200, 30, 30)}, {tr("vigas, embaixo"), QColor(30, 90, 200)}, {tr("estribos"), QColor(60, 150, 90)}};
    double x = 10;
    for (const auto& [text, colour] : names) {
        p.setPen(QPen(colour, 4)), p.drawLine(QPointF(x, 14), QPointF(x + 18, 14));
        p.setPen(QColor(60, 60, 60)), p.drawText(QPointF(x + 24, 18), text);
        x += 40 + p.fontMetrics().horizontalAdvance(text);
    }
    if (cage_.bars.empty()) p.drawText(rect(), Qt::AlignCenter, tr("Sem barras detalhadas neste nó."));
}

void CageView::wheelEvent(QWheelEvent* event) {
    zoom_ = std::clamp(zoom_ * std::pow(1.0015, event->angleDelta().y()), 0.5, 12.0);
    update();
}

void CageView::mousePressEvent(QMouseEvent* event) { last_ = event->position(); }

void CageView::mouseMoveEvent(QMouseEvent* event) {
    const QPointF moved = event->position() - last_;
    last_ = event->position();
    if (event->buttons() & Qt::LeftButton) turn_ += moved.x() * 0.01, tilt_ = std::clamp(tilt_ + moved.y() * 0.01, -1.5, 1.5);
    else if (event->buttons() & (Qt::RightButton | Qt::MiddleButton)) pan_ += moved;
    else return;
    update();
}

void CageView::mouseDoubleClickEvent(QMouseEvent*) {
    turn_ = 0.65, tilt_ = 0.45, zoom_ = 1, pan_ = {};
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
    tabs_ = new QTabWidget;
    tabs_->setObjectName("nodeTabs");
    auto* page = new QWidget;
    auto* inside = new QVBoxLayout(page);
    inside->setContentsMargins(0, 0, 0, 0);
    inside->addWidget(view_, 1), inside->addWidget(hint);
    tabs_->addTab(page, tr("Corte e planta"));
    tabs_->tabBar()->hide();
    layout->addWidget(tabs_, 1);
    layout->addWidget(buttons);
    const auto show = [this, draw = std::move(draw)](int index) {
        if (index >= 0) view_->setDrawing(draw(index));
    };
    connect(list_, &QComboBox::currentIndexChanged, this, show);
    show(names.isEmpty() ? -1 : 0);
}

void NodeDialog::setCages(std::function<concrete::NodeCage(int)> cage) {
    auto* page = new QWidget;
    auto* box = new QVBoxLayout(page);
    box->setContentsMargins(0, 0, 0, 0);
    auto* view = new CageView;
    auto* ties = new QCheckBox(tr("Mostrar os estribos"));
    ties->setObjectName("cageStirrups");
    ties->setChecked(true);
    connect(ties, &QCheckBox::toggled, view, &CageView::setStirrups);
    box->addWidget(view, 1);
    box->addWidget(ties);
    box->addWidget(new QLabel(tr("Arrastar gira, a roda do mouse amplia, o botão direito move e o duplo clique volta ao começo.")));
    tabs_->addTab(page, tr("Todas as barras em 3D"));
    tabs_->tabBar()->show();
    const auto show = [view, cage = std::move(cage)](int index) {
        if (index >= 0) view->setCage(cage(index));
    };
    connect(list_, &QComboBox::currentIndexChanged, this, show);
    show(list_->currentIndex());
}
}
