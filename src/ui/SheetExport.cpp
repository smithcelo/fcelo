#include "ui/SheetExport.h"

#include "BuildInfo.h"
#include "core/drawing/Sheets.h"

#include <QFileInfo>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QPdfWriter>
#include <QSaveFile>
#include <sstream>

namespace viga::ui {
namespace {
constexpr double kPaper = 5;  // unidades do desenho por milímetro de papel

struct Ink { QColor color; double width; };  // largura em mm
Ink ink(drawing::Layer layer) {
    switch (layer) {
    case drawing::Layer::Concrete: return {Qt::black, 0.30};
    case drawing::Layer::Steel: return {QColor(180, 30, 20), 0.40};
    case drawing::Layer::Stirrup: return {QColor(20, 110, 60), 0.18};
    case drawing::Layer::Dimension: return {QColor(90, 90, 90), 0.13};
    case drawing::Layer::Axis: return {QColor(30, 70, 160), 0.18};
    case drawing::Layer::Frame: return {Qt::black, 0.50};
    default: return {Qt::black, 0.15};
    }
}
}

std::vector<drawing::Sheet> sheetsOf(const Document& document) {
    const auto takeoff = document.takeoff();
    drawing::SheetData data;
    data.model = &document.model();
    data.beams = &document.designs(), data.columns = &document.columnDesigns();
    data.slabs = &document.slabDesigns(), data.footings = &document.footingDesigns();
    data.stairs = &document.stairDesigns();
    data.works = &document.workDesigns(), data.joints = &document.jointDesigns(), data.steel = &document.steelDesigns();
    data.pieces = &takeoff.pieces;
    data.shop = &document.shop();
    // As cargas de serviço que chegam às fundações, sem o peso delas.
    const auto feet = document.columnFeet();
    if (!feet.empty()) data.feet = &feet;
    data.project = QFileInfo(document.filePath()).completeBaseName().toStdString();
    data.version = build::kVersion;
    data.stock = document.purchase().stock;
    return drawing::reinforcementSheets(data);
}

void paintSheet(QPainter& p, const drawing::Sheet& sheet, double pixels) {
    const double unit = pixels / kPaper;
    const auto at = [&](drawing::Point q) { return QPointF(q.x * unit, (sheet.height - q.y) * unit); };
    const auto pen = [&](drawing::Layer layer) {
        const Ink style = ink(layer);
        return QPen(style.color, style.width * pixels, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin);
    };
    p.setBrush(Qt::NoBrush);
    for (const auto& path : sheet.drawing.paths) {
        QPolygonF line;
        for (const auto& q : path.points) line << at(q);
        QPen own = pen(path.layer);
        if (path.dashed) own.setDashPattern({2.4 * pixels / own.widthF(), 1.6 * pixels / own.widthF()});
        p.setPen(own);
        path.closed ? p.drawPolygon(line) : p.drawPolyline(line);
    }
    for (const auto& c : sheet.drawing.circles) {
        p.setPen(c.filled ? QPen(Qt::NoPen) : pen(c.layer));
        p.setBrush(c.filled ? QBrush(ink(c.layer).color) : QBrush(Qt::NoBrush));
        p.drawEllipse(at(c.center), c.radius * unit, c.radius * unit);
    }
    for (const auto& t : sheet.drawing.texts) {
        QFont font("Arial");
        font.setStyleHint(QFont::SansSerif);
        font.setPixelSize(100);
        // Composto grande e reduzido: a altura das maiúsculas sai exata em qualquer resolução.
        const QFontMetricsF metrics(font);
        const double scale = t.height * unit / metrics.capHeight();
        const QString text = QString::fromStdString(t.text);
        const double w = metrics.horizontalAdvance(text);
        p.save();
        p.translate(at(t.at));
        p.rotate(-t.angle);
        p.scale(scale, scale);
        p.setFont(font);
        p.setPen(ink(t.layer).color);
        p.drawText(QPointF(t.align == drawing::Align::Left ? 0 : t.align == drawing::Align::Center ? -w / 2 : -w, 0), text);
        p.restore();
    }
}

QString writeSheets(const Document& document, const QString& path, int* count) {
    const auto sheets = sheetsOf(document);
    if (count) *count = static_cast<int>(sheets.size());
    if (sheets.empty()) return "Não há o que desenhar: detalhe as peças de concreto ou calcule a estrutura de aço.";
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return "Não foi possível gravar o arquivo: " + file.errorString();
    if (path.endsWith(".pdf", Qt::CaseInsensitive)) {
        QPdfWriter pdf(&file);
        pdf.setResolution(300);
        pdf.setTitle("Pranchas de armação");
        pdf.setCreator(QString("SIGMA ") + QString::fromUtf8(build::kVersion));
        const auto paper = [&](const drawing::Sheet& sheet) {
            const QSizeF size(sheet.width / kPaper, sheet.height / kPaper);
            pdf.setPageLayout(QPageLayout(QPageSize(size, QPageSize::Millimeter, {}, QPageSize::ExactMatch), QPageLayout::Portrait, {}));
        };
        paper(sheets.front());
        QPainter p(&pdf);
        for (std::size_t i = 0; i < sheets.size(); ++i) {
            if (i) paper(sheets[i]), pdf.newPage();
            paintSheet(p, sheets[i], pdf.resolution() / 25.4);
        }
    } else {
        std::ostringstream text;
        drawing::writeDxf(text, sheets);
        const std::string bytes = text.str();
        file.write(bytes.data(), static_cast<qint64>(bytes.size()));
    }
    if (!file.commit()) return "Não foi possível gravar o arquivo: " + file.errorString();
    return {};
}
}
