#include "ui/StudyCharts.h"

#include <QHelpEvent>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>
#include <algorithm>
#include <cmath>

namespace viga::ui {
namespace {
constexpr int kBar = 18, kRow = 24, kGap = 10, kLegend = 28;

bool dark(const QWidget* w) { return w->palette().color(QPalette::Window).lightness() < 128; }
// Azul, laranja e verde-água: distinguíveis também por quem não vê bem as cores.
QColor tint(const QWidget* w, std::size_t i) {
    static const QColor light[] = {"#257de0", "#f47230", "#00b894"}, night[] = {"#338ced", "#e76624", "#00a888"};
    return dark(w) ? night[i % 3] : light[i % 3];
}
QColor quiet(const QWidget* w) { return dark(w) ? QColor("#9c9c9c") : QColor("#666666"); }
QColor grid(const QWidget* w) { return dark(w) ? QColor("#383838") : QColor("#e2e2e2"); }
}

QString reais(double value) {
    static const QLocale br(QLocale::Portuguese, QLocale::Brazil);
    return "R$ " + br.toString(std::round(value), 'f', 0);
}

StackedBars::StackedBars(QStringList series, QWidget* parent) : QWidget(parent), series_(std::move(series)) {
    setMouseTracking(true);
}

void StackedBars::setRows(std::vector<Row> rows) {
    rows_ = std::move(rows);
    hits_.clear();
    setMinimumHeight(minimumSizeHint().height());
    updateGeometry();
    update();
}

int StackedBars::rowTop(std::size_t row) const {
    int y = series_.size() > 1 ? kLegend : 4;
    for (std::size_t i = 0; i < row; ++i) y += kRow;
    for (std::size_t i = 1; i <= row && i < rows_.size(); ++i) y += rows_[i].spaced ? kGap : 0;
    return y;
}

QSize StackedBars::sizeHint() const { return {620, minimumSizeHint().height()}; }
QSize StackedBars::minimumSizeHint() const { return {360, rows_.empty() ? 60 : rowTop(rows_.size() - 1) + kRow + 6}; }

void StackedBars::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QFontMetrics fm(font());
    hits_.clear();
    if (rows_.empty()) return;
    int left = 0, right = 0;
    double most = 0;
    for (const auto& r : rows_) {
        left = std::max(left, fm.horizontalAdvance(r.label));
        right = std::max(right, fm.horizontalAdvance(r.end));
        double sum = 0;
        for (double v : r.values) sum += v;
        most = std::max(most, sum);
    }
    left += 12, right += 14;
    if (series_.size() > 1) {
        int x = left;
        for (int i = 0; i < series_.size(); ++i) {
            p.setPen(Qt::NoPen);
            p.setBrush(tint(this, static_cast<std::size_t>(i)));
            p.drawRoundedRect(QRectF(x, 6, 11, 11), 2, 2);
            p.setPen(quiet(this));
            p.drawText(x + 16, 6 + fm.ascent() - 1, series_[i]);
            x += 16 + fm.horizontalAdvance(series_[i]) + 18;
        }
    }
    const double wide = std::max(20.0, double(width() - left - right));
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        const auto& r = rows_[i];
        const int y = rowTop(i);
        p.setPen(r.faded ? quiet(this) : palette().color(QPalette::WindowText));
        p.drawText(QRect(0, y, left - 10, kBar), Qt::AlignRight | Qt::AlignVCenter, r.label);
        double x = left;
        std::size_t last = 0;
        for (std::size_t k = 0; k < r.values.size(); ++k)
            if (r.values[k] > 0) last = k;
        for (std::size_t k = 0; k < r.values.size(); ++k) {
            const double w = most > 0 ? r.values[k] / most * wide : 0;
            if (w <= 0) continue;
            const QRectF bar(x, y, std::max(1.0, w - (k == last ? 0 : 2)), kBar);
            QColor color = tint(this, k);
            if (r.faded) color.setAlphaF(0.55f);
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            if (k == last && w > 8) {
                // Só a ponta é arredondada: a base fica reta no eixo.
                QPainterPath path;
                path.setFillRule(Qt::WindingFill);
                path.addRoundedRect(bar, 4, 4);
                path.addRect(bar.adjusted(0, 0, -5, 0));
                p.drawPath(path.simplified());
            } else {
                p.drawRect(bar);
            }
            const QString name = static_cast<int>(k) < series_.size() ? series_[static_cast<int>(k)] : QString();
            hits_.emplace_back(bar.adjusted(0, -3, 2, 3), r.label + (name.isEmpty() ? QString() : " · " + name) + ": " + reais(r.values[k]));
            x += w;
        }
        p.setPen(r.faded ? quiet(this) : palette().color(QPalette::WindowText));
        p.drawText(QRect(static_cast<int>(x) + 8, y, right + 40, kBar), Qt::AlignLeft | Qt::AlignVCenter, r.end);
    }
}

bool StackedBars::event(QEvent* e) {
    if (e->type() == QEvent::ToolTip) {
        const auto* help = static_cast<QHelpEvent*>(e);
        for (const auto& [area, text] : hits_)
            if (area.contains(help->pos())) {
                QToolTip::showText(help->globalPos(), text, this);
                return true;
            }
        QToolTip::hideText();
        return true;
    }
    return QWidget::event(e);
}

PointsLine::PointsLine(QWidget* parent) : QWidget(parent) { setMouseTracking(true); }

void PointsLine::setPoints(std::vector<std::pair<double, double>> points, const QString& across, bool step, int mark) {
    points_ = std::move(points), across_ = across, step_ = step, mark_ = mark;
    update();
}

void PointsLine::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    at_.clear();
    if (points_.empty()) return;
    const QFontMetrics fm(font());
    double low = points_[0].second, high = low, first = points_.front().first, last = points_.back().first;
    for (const auto& [x, y] : points_) low = std::min(low, y), high = std::max(high, y);
    if (high - low < 1e-9 * std::abs(high) + 1e-9) low -= 1, high += 1;
    if (last - first < 1e-9) first -= 1, last += 1;
    // Marcas redondas no eixo dos custos.
    double tick = std::pow(10, std::floor(std::log10(high - low)));
    for (double k : {5.0, 2.0})
        if ((high - low) / tick < 3) tick /= k == 5.0 ? 2 : 2.5;
    low = std::floor(low / tick) * tick, high = std::ceil(high / tick) * tick;
    int left = 0;
    for (double v = low; v <= high + tick / 2; v += tick) left = std::max(left, fm.horizontalAdvance(reais(v)));
    const QRectF area(left + 10, 8, std::max(20, width() - left - 26), std::max(20, height() - 8 - 2 * fm.height() - 12));
    const auto place = [&](double x, double y) {
        return QPointF(area.left() + (x - first) / (last - first) * area.width(), area.bottom() - (y - low) / (high - low) * area.height());
    };
    for (double v = low; v <= high + tick / 2; v += tick) {
        const double y = place(first, v).y();
        p.setPen(QPen(grid(this), 1));
        p.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
        p.setPen(quiet(this));
        p.drawText(QRectF(0, y - fm.height() / 2.0, left + 4, fm.height()), Qt::AlignRight | Qt::AlignVCenter, reais(v));
    }
    QPainterPath line;
    for (std::size_t i = 0; i < points_.size(); ++i) {
        const QPointF q = place(points_[i].first, points_[i].second);
        if (!i) line.moveTo(q);
        else {
            if (step_) line.lineTo(q.x(), at_.back().y());
            line.lineTo(q);
        }
        at_.push_back(q);
    }
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(tint(this, 0), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(line);
    p.setPen(quiet(this));
    double used = -1e9;
    if (!step_) {
        for (std::size_t i = 0; i < points_.size(); ++i) {
            const bool marked = static_cast<int>(i) == mark_;
            p.setPen(QPen(palette().color(QPalette::Window), 2));
            p.setBrush(marked ? tint(this, 1) : tint(this, 0));
            p.drawEllipse(at_[i], marked ? 6.5 : 5, marked ? 6.5 : 5);
            const QString text = QString::number(points_[i].first);
            const double half = fm.horizontalAdvance(text) / 2.0;
            if (at_[i].x() - half < used + 6) continue;
            p.setPen(quiet(this));
            p.drawText(QPointF(at_[i].x() - half, area.bottom() + fm.height() + 2), text);
            used = at_[i].x() + half;
        }
    } else {
        for (double x : {first, last}) {
            const QString text = QString::number(std::lround(x));
            p.drawText(QPointF(place(x, low).x() - (x == last ? fm.horizontalAdvance(text) : 0), area.bottom() + fm.height() + 2), text);
        }
    }
    p.setPen(quiet(this));
    p.drawText(QRectF(area.left(), area.bottom() + fm.height() + 6, area.width(), fm.height() + 4), Qt::AlignCenter, across_);
}

bool PointsLine::event(QEvent* e) {
    if (e->type() == QEvent::ToolTip && !at_.empty()) {
        const auto* help = static_cast<QHelpEvent*>(e);
        std::size_t best = 0;
        for (std::size_t i = 1; i < at_.size(); ++i)
            if (std::abs(at_[i].x() - help->pos().x()) < std::abs(at_[best].x() - help->pos().x())) best = i;
        if (std::abs(at_[best].x() - help->pos().x()) < 40)
            QToolTip::showText(help->globalPos(), QString("%1 %2: %3").arg(points_[best].first).arg(across_, reais(points_[best].second)), this);
        else QToolTip::hideText();
        return true;
    }
    return QWidget::event(e);
}
}
