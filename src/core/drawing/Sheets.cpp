#include "core/drawing/Sheets.h"

#include "core/drawing/CompositeSheet.h"
#include "core/drawing/ShopSheet.h"
#include "core/drawing/JointSheet.h"

#include "core/works/Fields.h"

#include "core/drawing/Location.h"
#include "core/drawing/Nodes.h"
#include "core/drawing/Pen.h"
#include "core/drawing/PunchingSheet.h"

#include "core/concrete/Cutting.h"
#include "core/concrete/Formulas.h"
#include "core/solver/Joints.h"
#include "core/solver/Spatial.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <numbers>
#include <set>
#include <sstream>

namespace viga::drawing {
namespace {
using namespace pen;
using concrete::BarUse;
using concrete::Owner;
using concrete::Piece;

// O corte é arredondado para cima, como no plano de corte.
std::string cutLength(double metres) { return std::to_string(static_cast<int>(std::ceil(metres * 100 - 1e-6))); }
std::string label(const Piece& p) {
    return "N" + std::to_string(p.number) + " " + std::to_string(p.quantity) + " " + phi(p.diameter) + " C=" + cutLength(p.length);
}
// Barra maior que a comercial: o traspasse vai escrito junto.
std::string label(const Piece& p, double stock) {
    return label(p) + (p.length > stock + 1e-9 ? " (emendar, traspasse " + centimetres(p.lap) + ")" : "");
}
std::string spaced(const Piece& p) {
    std::string out = "N" + std::to_string(p.number) + " " + std::to_string(p.quantity) + " " + phi(p.diameter);
    if (p.perRib > 0) out += " (" + std::to_string(p.perRib) + " por nervura)";
    else if (p.use == BarUse::SlabBracing) out += " (nervuras de travamento)";
    else if (p.spacing > 0) out += " c/" + centimetres(p.spacing);
    return out + " C=" + cutLength(p.length);
}

// Estribo fechado, com os dois ganchos num canto e os lados escritos.
Drawing stirrupShape(double a, double b, const std::string& text) {
    Drawing d;
    if (!(b > 0)) {  // circular, de diâmetro a
        const double r = cm(a) * kZoom / 2;
        d.circles.push_back({Layer::Stirrup, {r, r}, r, false});
        for (double turn : {0.75, 0.9}) d.line(Layer::Stirrup, {r, 2 * r}, {r + mm(3) * std::cos(-turn * 1.9), 2 * r + mm(3) * std::sin(-turn * 1.9)});
        write(d, {r, 2 * r + mm(1)}, "Ø " + centimetres(a), kSmall, Align::Center, 0, Layer::Dimension);
        write(d, {0, -mm(4)}, text, kSmall);
        return d;
    }
    const double w = cm(a) * kZoom, h = cm(b) * kZoom, hook = std::min({mm(3), w / 2, h / 2});
    d.rectangle(Layer::Stirrup, 0, 0, w, h);
    d.line(Layer::Stirrup, {0, h}, {hook, h - 0.6 * hook});
    d.line(Layer::Stirrup, {0, h}, {0.6 * hook, h - hook});
    write(d, {w / 2, h + mm(1)}, centimetres(a), kSmall, Align::Center, 0, Layer::Dimension);
    write(d, {-mm(1), h / 2}, centimetres(b), kSmall, Align::Center, 90, Layer::Dimension);
    write(d, {0, -mm(4)}, text, kSmall);
    return d;
}
Drawing tieShape(double straight, const std::string& text) {
    Drawing d;
    const double w = cm(straight) * kZoom, hook = mm(3);
    d.paths.push_back({Layer::Stirrup, {{0.7 * hook, -hook}, {0, 0}, {w, 0}, {w - 0.7 * hook, -hook}}, false, false});
    write(d, {w / 2, mm(1)}, centimetres(straight), kSmall, Align::Center, 0, Layer::Dimension);
    write(d, {0, -hook - mm(3)}, text, kSmall);
    return d;
}

// Título de um grupo de peças iguais, em linhas de no máximo "wide" letras.
std::vector<std::string> wrap(const std::vector<std::string>& names, std::size_t wide) {
    std::vector<std::string> out{""};
    for (std::size_t i = 0; i < names.size(); ++i) {
        const std::string next = (i ? " = " : "") + names[i];
        if (!out.back().empty() && out.back().size() + next.size() > wide) out.push_back("");
        out.back() += next;
    }
    if (names.size() > 1) out.back() += " (" + std::to_string(names.size()) + "×)";
    return out;
}

// Peças iguais num desenho só: a relação de aço multiplica pelo número delas.
struct Group {
    std::vector<int> ids;
    std::vector<std::string> names;
    std::vector<Piece> pieces;  // da primeira
};

struct Row {
    std::string title;  // cabeçalho de grupo, se não vazio
    std::string cells[5];
};

struct Totals {
    std::map<std::pair<long, int>, std::pair<double, double>> list;  // comprimento e massa
    void add(const Piece& p, int times) {
        auto& item = list[{std::lround(p.diameter * 1e4), p.grade}];
        item.first += times * p.quantity * (p.length + p.splices * p.lap), item.second += times * p.mass();
    }
};

class Kind {
public:
    Kind(const SheetData& data, std::string title) : data_(data), title_(std::move(title)) {}

    // A linha da escala no carimbo, se não for a das armações.
    void scale(std::string text, std::string unit) { scale_ = std::move(text), unit_ = std::move(unit); }
    void block(Drawing d) { blocks_.push_back(std::move(d)); }
    void list(const Group& group) {
        for (const auto& line : wrap(group.names, 38)) rows_.push_back({line, {}});
        const int times = static_cast<int>(group.ids.size());
        // Uma linha por número: nos pilares, lances iguais se somam.
        std::map<int, std::pair<Piece, int>> unique;
        for (const auto& p : group.pieces) {
            unique.emplace(p.number, std::pair{p, 0}).first->second.second += p.quantity * times;
            totals_.add(p, times);
        }
        for (const auto& [number, entry] : unique) {
            const auto& [p, count] = entry;
            const auto cuts = concrete::pieces(p, static_cast<int>(std::lround(data_.stock * 100)));
            const int length = static_cast<int>(std::ceil(p.length * 100 - 1e-6));
            rows_.push_back({"", {"N" + std::to_string(number), phi(p.diameter), std::to_string(count),
                                  std::to_string(length) + (cuts.size() > 1 ? "*" : ""),
                                  std::to_string(static_cast<long long>(count) * length)}});
            if (cuts.size() > 1) spliced_ = true;
        }
    }

    // Na menor folha em que tudo cabe; se nem na A1, em várias A1.
    void compose(std::vector<Sheet>& out) {
        if (blocks_.empty()) return;
        if (!rows_.empty()) tables();
        for (const auto& [width, height] : {std::pair{420.0, 297.0}, std::pair{594.0, 420.0}, std::pair{841.0, 594.0}})
            if (place(mm(width), mm(height), width > 800, out)) return;
    }

private:
    // Distribui os blocos da esquerda para a direita e de cima para baixo. several: aceita
    // mais de uma folha, e folhas maiores que o formato.
    bool place(double kWidth, double kHeight, bool several, std::vector<Sheet>& out) const {
        constexpr double kLeft = mm(25), kEdge = mm(10), kGap = mm(12);
        constexpr double kStampWidth = mm(175), kStampHeight = mm(48);
        std::vector<std::vector<std::pair<const Drawing*, Point>>> pages;
        std::vector<std::pair<double, double>> sizes;
        double x = 0, top = 0, shelf = 0;
        const auto open = [&] {
            pages.emplace_back(), sizes.emplace_back(kWidth, kHeight);
            x = kLeft + mm(5), top = kHeight - kEdge - mm(5), shelf = 0;
        };
        open();
        for (const auto& block : blocks_) {
            const Box box = block.bounds();
            const double w = box.width(), h = box.height();
            const auto fits = [&] {
                const double floor = top - h;
                if (floor < kEdge + mm(5)) return false;
                const double right = floor < kEdge + kStampHeight + kGap ? kWidth - kEdge - kStampWidth - kGap
                                                                         : kWidth - kEdge - mm(5);
                return x + w <= right;
            };
            if (!fits()) {
                x = kLeft + mm(5), top -= shelf + kGap, shelf = 0;
                if (!fits()) {
                    if (!several) return false;
                    if (!pages.back().empty()) open();
                    if (!fits()) {
                        // Maior que a folha: ela cresce para esta peça.
                        auto& size = sizes.back();
                        size.first = std::max(size.first, x + w + mm(5) + kEdge);
                        const double needed = h + kStampHeight + kGap + 2 * kEdge + mm(10);
                        if (needed > size.second) top += needed - size.second, size.second = needed;
                        pages.back().emplace_back(&block, Point{x - box.x0, top - box.y1});
                        open();
                        continue;
                    }
                }
            }
            pages.back().emplace_back(&block, Point{x - box.x0, top - box.y1});
            x += w + kGap, shelf = std::max(shelf, h);
        }
        if (pages.back().empty()) pages.pop_back(), sizes.pop_back();
        for (std::size_t i = 0; i < pages.size(); ++i) {
            Sheet sheet;
            sheet.title = title_ + (pages.size() > 1 ? " " + std::to_string(i + 1) : "");
            sheet.width = sizes[i].first, sheet.height = sizes[i].second;
            for (const auto& [block, at] : pages[i]) sheet.drawing.add(*block, at);
            sheet.drawing.rectangle(Layer::Frame, 0, 0, sheet.width, sheet.height);
            sheet.drawing.rectangle(Layer::Frame, kLeft, kEdge, sheet.width - kEdge, sheet.height - kEdge);
            stamp(sheet, sheet.width - kEdge - kStampWidth, kEdge, kStampWidth, kStampHeight);
            out.push_back(std::move(sheet));
        }
        return true;
    }

    void stamp(Sheet& sheet, double x, double y, double w, double h) const {
        Drawing& d = sheet.drawing;
        d.rectangle(Layer::Frame, x, y, x + w, y + h);
        const auto line = [&](double fromTop, const std::string& text, double height) {
            write(d, {x + mm(4), y + h - mm(fromTop)}, text, height, Align::Left, 0, Layer::Frame);
        };
        line(8, sheet.title, kTitle);
        line(15, "Projeto: " + (data_.project.empty() ? std::string("sem nome") : data_.project), kNormal);
        line(21, scale_, kSmall);
        line(26, unit_, kSmall);
        if (!rows_.empty()) line(31, "Estribos e ganchos: comprimentos de corte já com as dobras.", kSmall);
        line(36, "Desenho gerado pelo SIGMA " + data_.version + ". Conferir antes de executar:", kSmall);
        line(41, "a responsabilidade é do engenheiro que assinar o projeto.", kSmall);
        write(d, {x + w - mm(4), y + h - mm(8)}, "Folha", kNormal, Align::Right, 0, Layer::Frame);
    }

    void tables() {
        constexpr double kRow = mm(5);
        constexpr double widths[] = {mm(12), mm(14), mm(16), mm(20), mm(24)};
        constexpr int kMost = 62;
        double total = 0;
        for (double w : widths) total += w;
        for (std::size_t from = 0; from < rows_.size();) {
            // Um cabeçalho não fica sozinho no pé da tabela.
            std::size_t to = std::min(rows_.size(), from + kMost);
            while (to < rows_.size() && to > from + 1 && !rows_[to - 1].title.empty()) --to;
            Drawing d;
            double y = 0;
            write(d, {total / 2, y + mm(1.5)}, from ? "RELAÇÃO DO AÇO (cont.)" : "RELAÇÃO DO AÇO", kNormal, Align::Center, 0, Layer::Table);
            const auto rule = [&] { d.line(Layer::Table, {0, y}, {total, y}); };
            const auto cells = [&](const std::string* text) {
                double x = 0;
                for (std::size_t c = 0; c < 5; ++c) {
                    write(d, {x + widths[c] / 2, y - kRow + mm(1.4)}, text[c], kSmall, Align::Center, 0, Layer::Table);
                    x += widths[c];
                }
                y -= kRow;
                rule();
            };
            const double start = y;
            rule();
            const std::string head[] = {"Pos.", "φ (mm)", "Quant.", "Unit. (cm)", "Total (cm)"};
            cells(head);
            for (std::size_t i = from; i < to; ++i) {
                if (rows_[i].title.empty()) {
                    cells(rows_[i].cells);
                } else {
                    write(d, {mm(1.5), y - kRow + mm(1.4)}, rows_[i].title, kSmall, Align::Left, 0, Layer::Table);
                    y -= kRow;
                    rule();
                }
            }
            for (double x : {0.0, total}) d.line(Layer::Table, {x, start}, {x, y});
            if (spliced_ && to == rows_.size())
                write(d, {0, y - mm(4)}, "* maior que a barra de " + plain(data_.stock) + " m: emendar por traspasse.", kSmall, Align::Left, 0, Layer::Table);
            blocks_.push_back(std::move(d));
            from = to;
        }
        Drawing d;
        constexpr double sizes[] = {mm(16), mm(16), mm(26), mm(24)};
        double wide = 0, y = 0, mass = 0;
        for (double w : sizes) wide += w;
        write(d, {wide / 2, mm(1.5)}, "RESUMO DO AÇO", kNormal, Align::Center, 0, Layer::Table);
        d.line(Layer::Table, {0, 0}, {wide, 0});
        const auto line = [&](const std::vector<std::string>& text) {
            double x = 0;
            for (std::size_t c = 0; c < text.size(); ++c) {
                write(d, {x + sizes[c] / 2, y - kRow + mm(1.4)}, text[c], kSmall, Align::Center, 0, Layer::Table);
                x += sizes[c];
            }
            y -= kRow;
            d.line(Layer::Table, {0, y}, {wide, y});
        };
        line({"Aço", "φ (mm)", "Compr. (m)", "Massa (kg)"});
        for (const auto& [key, value] : totals_.list) {
            line({"CA-" + std::to_string(key.second / 10), plain(static_cast<double>(key.first) / 10), decimal(value.first, 1), decimal(value.second, 1)});
            mass += value.second;
        }
        line({"Total", "", "", decimal(mass, 1)});
        for (double x : {0.0, wide}) d.line(Layer::Table, {x, 0}, {x, y});
        write(d, {0, y - mm(4)}, "Sem perdas de corte.", kSmall, Align::Left, 0, Layer::Table);
        blocks_.push_back(std::move(d));
    }

    const SheetData& data_;
    std::string title_;
    std::string scale_ = "Escala 1:50; cortes, estribos e sapatas em 1:25. Medidas em cm.", unit_ = "1 unidade do desenho = 1 cm (nos detalhes 1:25, meio cm).";
    std::vector<Drawing> blocks_;
    std::vector<Row> rows_;
    Totals totals_;
    bool spliced_ = false;
};

std::string fckText(double fck) { return "fck " + plain(fck / 1e6) + " MPa"; }

// ---------------------------------------------------------------- vigas

Drawing beamSection(const concrete::Design& d, const concrete::Params& p, double x, const std::string& name) {
    Drawing out;
    const double box = cm(d.boxWidth()) * kZoom, h = cm(d.height) * kZoom, web = cm(d.width) * kZoom, left = (box - web) / 2;
    if (d.flangeWidth > d.width) {
        const double hf = cm(d.flangeThickness) * kZoom, y = d.flangeTop ? h - hf : hf;
        if (d.flangeTop)
            out.paths.push_back({Layer::Concrete, {{left, 0}, {left + web, 0}, {left + web, y}, {box, y}, {box, h}, {0, h}, {0, y}, {left, y}}, true, false});
        else
            out.paths.push_back({Layer::Concrete, {{0, 0}, {box, 0}, {box, y}, {left + web, y}, {left + web, h}, {left, h}, {left, y}, {0, y}}, true, false});
    } else {
        out.rectangle(Layer::Concrete, 0, 0, box, h);
    }
    const double inset = cm(p.cover + d.phiStirrup / 2) * kZoom;
    out.rectangle(Layer::Stirrup, left + inset, inset, left + web - inset, h - inset);
    std::map<int, std::pair<int, Point>> seen;  // número -> quantas e onde
    for (const auto* bar : d.barsAt(x)) {
        const Point at{cm(bar->across) * kZoom, cm(bar->height) * kZoom};
        out.circles.push_back({Layer::Steel, at, std::max(cm(bar->diameter) * kZoom / 2, mm(0.4)), true});
        auto& item = seen[bar->position];
        ++item.first, item.second = {std::max(item.first == 1 ? at.x : item.second.x, at.x), at.y};
    }
    // Rótulos à direita, afastados o bastante para não se cobrirem.
    std::vector<std::pair<double, std::string>> labels;
    for (const auto& [number, item] : seen) {
        const auto position = std::find_if(d.positions.begin(), d.positions.end(), [n = number](const auto& q) { return q.number == n; });
        labels.emplace_back(item.second.y, std::to_string(item.first) + " N" + std::to_string(number) +
                                               (position == d.positions.end() ? "" : " " + phi(position->diameter)));
    }
    std::sort(labels.begin(), labels.end());
    double last = -1e30;
    for (auto& [y, text] : labels) {
        const double at = std::max(y - kSmall / 2, last + mm(3));
        write(out, {box + mm(2), at}, text, kSmall);
        last = at;
    }
    dimension(out, {0, -mm(4)}, {box, -mm(4)}, centimetres(d.boxWidth()), -1);
    dimension(out, {-mm(4), 0}, {-mm(4), h}, centimetres(d.height));
    write(out, {box / 2, -mm(12)}, "CORTE " + name + "-" + name, kSmall, Align::Center);
    return out;
}

Drawing beamBlock(const SheetData& data, const Group& group, const concrete::Design& d, const concrete::Params& params) {
    Drawing out;
    const double L = cm(d.length), h = cm(d.height);
    const Piece *stirrup = nullptr, *flange = nullptr;
    std::map<BarUse, std::vector<const Piece*>> rows;
    for (const auto& p : group.pieces) {
        if (p.use == BarUse::Stirrup) stirrup = &p;
        else if (p.use == BarUse::FlangeTie) flange = &p;
        else rows[p.use].push_back(&p);
    }
    // Barras fora da viga, na posição em que ficam, com os ganchos.
    const auto bars = [&](const std::vector<const Piece*>& list, double& y, double step, double hookSide) {
        for (const Piece* p : list) {
            const auto position = std::find_if(d.positions.begin(), d.positions.end(), [&](const auto& q) { return q.number == p->number; });
            if (position == d.positions.end()) continue;
            const double x0 = cm(position->x0), x1 = cm(position->x1);
            Path path{Layer::Steel, {}, false, false};
            const double hook = mm(3) * hookSide;
            if (p->hook0 > 0) path.points.push_back({x0, y + hook});
            path.points.push_back({x0, y}), path.points.push_back({x1, y});
            if (p->hook1 > 0) path.points.push_back({x1, y + hook});
            out.paths.push_back(std::move(path));
            write(out, {(x0 + x1) / 2, y + mm(0.8)}, label(*p, data.stock), kSmall, Align::Center);
            const double middle = y + (hook > 0 ? mm(0.5) : -mm(2.5));
            if (p->hook0 > 0) write(out, {x0 - mm(0.8), middle}, centimetres(p->hook0), kSmall, Align::Right, 0, Layer::Dimension);
            if (p->hook1 > 0) write(out, {x1 + mm(0.8), middle}, centimetres(p->hook1), kSmall, Align::Left, 0, Layer::Dimension);
            y += step;
        }
    };
    double above = h + mm(9);
    bars(rows[BarUse::Top], above, mm(7), -1);

    out.rectangle(Layer::Concrete, 0, 0, L, h);
    if (d.flangeWidth > d.width) {
        const double y = d.flangeTop ? h - cm(d.flangeThickness) : cm(d.flangeThickness);
        out.line(Layer::Concrete, {0, y}, {L, y});
    }
    for (std::size_t k = 0; k < d.supports.size(); ++k) {
        const double s = cm(d.supports[k]), t = mm(3);
        if (k < d.holders.size() && d.holders[k].kind != concrete::SupportKind::Point) {
            // O pilar ou a viga que segura, com a largura real.
            const auto& holder = d.holders[k];
            const double x0 = s - cm(holder.before), x1 = s + cm(holder.after);
            if (holder.kind == concrete::SupportKind::Column) {
                const double low = -mm(3), high = h + mm(3);
                for (double x : {x0, x1}) out.line(Layer::Concrete, {x, low}, {x, high}, true);
            } else {
                const double top = h + cm(params.drop - holder.drop);
                out.paths.push_back({Layer::Concrete, {{x0, top - cm(holder.height)}, {x1, top - cm(holder.height)}, {x1, top}, {x0, top}}, true, true});
            }
            continue;
        }
        out.paths.push_back({Layer::Axis, {{s, 0}, {s - 0.7 * t, -t}, {s + 0.7 * t, -t}}, true, false});
    }
    const double cover = cm(params.cover);
    const double zoneY = -mm(6), spanY = -mm(14);
    for (const auto& z : d.zones) {
        const double x0 = cm(z.x0), x1 = cm(z.x1), step = cm(z.spacing);
        for (double x = x0 + step / 2; x < x1; x += step) out.line(Layer::Stirrup, {x, cover}, {x, h - cover});
        dimension(out, {x0, zoneY}, {x1, zoneY}, phi(d.phiStirrup) + " c/" + centimetres(z.spacing) + " (" + centimetres(z.x1 - z.x0) + ")", -1);
    }
    for (const auto& hanging : d.hangings) {
        const double x0 = cm(hanging.x0), x1 = cm(hanging.x1);
        for (int i = 0; i < hanging.count; ++i) {
            const double x = x0 + (x1 - x0) * (i + 0.5) / hanging.count;
            out.line(Layer::Steel, {x, cover}, {x, h - cover}, true);
        }
        write(out, {(x0 + x1) / 2, h + mm(1.5)}, "+" + std::to_string(hanging.count * std::max(1, d.legs / 2)) + " " + phi(d.phiStirrup) + " suspensão",
              kSmall, Align::Center);
    }
    std::vector<double> marks{0};
    for (double x : d.supports) marks.push_back(cm(x));
    marks.push_back(L);
    std::sort(marks.begin(), marks.end());
    for (std::size_t i = 1; i < marks.size(); ++i)
        if (marks[i] - marks[i - 1] > 1) dimension(out, {marks[i - 1], spanY}, {marks[i], spanY}, plain(marks[i] - marks[i - 1]), -1);
    double below = -mm(25);
    bars(rows[BarUse::Bottom], below, -mm(7), 1);
    bars(rows[BarUse::Skin], below, -mm(7), 0);
    bars(rows[BarUse::Flange], below, -mm(7), 0);
    for (const Piece* p : rows[BarUse::Hairpin]) {
        write(out, {0, below}, label(*p) + ": grampo(s) no apoio extremo, pernas de " + centimetres(p->hook0), kSmall);
        below -= mm(4.5);
    }
    if (flange) write(out, {0, below}, spaced(*flange) + ": transversais da mesa, retas com ganchos", kSmall);

    // Cortes onde o momento é maior para cada lado.
    double positive = 0, negative = 0, xp = d.length / 2, xn = -1;
    for (const auto& s : d.stations) {
        if (s.mdMax > positive) positive = s.mdMax, xp = s.x;
        if (-s.mdMin > negative && s.steelTop > 0) negative = -s.mdMin, xn = s.x;
    }
    std::vector<double> cuts{xp};
    if (xn >= 0 && std::abs(xn - xp) > 0.1 && negative > 0.05 * positive) cuts.push_back(xn);
    std::sort(cuts.begin(), cuts.end());
    double x = L + mm(18);
    for (std::size_t i = 0; i < cuts.size(); ++i) {
        const std::string name(1, static_cast<char>('A' + i));
        const double at = std::clamp(cm(cuts[i]), mm(1), std::max(mm(1), L - mm(1)));
        for (const auto& [from, to] : {std::pair{h + mm(1), h + mm(5)}, std::pair{-mm(1), -mm(4)}}) out.line(Layer::Axis, {at, from}, {at, to});
        write(out, {at + mm(0.8), h + mm(3)}, name, kSmall, Align::Left, 0, Layer::Axis);
        const Drawing section = beamSection(d, params, cuts[i], name);
        const Box box = section.bounds();
        out.add(section, {x - box.x0, 0});
        x += box.width() + mm(8);
    }
    if (stirrup) {
        const Drawing shape = stirrupShape(stirrup->side0, stirrup->side1, label(*stirrup));
        out.add(shape, {x - shape.bounds().x0, 0});
    }
    // Título em cima de tudo.
    const Box box = out.bounds();
    double y = box.y1 + mm(4);
    const auto lines = wrap(group.names, 60);
    write(out, {0, y}, centimetres(d.boxWidth()) + " × " + centimetres(d.height) + " cm, " + fckText(params.fck) + ", cobrimento " +
                           centimetres(params.cover) + " cm", kSmall);
    y += mm(5);
    for (std::size_t i = lines.size(); i-- > 0; y += mm(5.5)) write(out, {0, y}, lines[i], kTitle);
    return out;
}

// ---------------------------------------------------------------- pilares

bool sameLance(const concrete::Lance& a, const concrete::Lance& b) {
    const auto near = [](double x, double y) { return std::abs(x - y) < 1e-6; };
    return a.shape == b.shape && near(a.t, b.t) && near(a.b, b.b) && near(a.h, b.h) && near(a.length(), b.length()) && a.barsB == b.barsB && a.barsH == b.barsH &&
           near(a.phi, b.phi) && near(a.phiStirrup, b.phiStirrup) && near(a.spacing, b.spacing) && near(a.lap, b.lap) &&
           near(a.barLength, b.barLength) && near(a.closeBase, b.closeBase) && near(a.closeTop, b.closeTop) && a.groups.size() == b.groups.size() &&
           std::equal(a.groups.begin(), a.groups.end(), b.groups.begin(), [&](const auto& x, const auto& y) { return x.fate == y.fate && x.count == y.count && near(x.length(), y.length()); });
}

Drawing lanceBlock(const SheetData& data, const Group& group, std::size_t first, std::size_t last) {
    const auto& d = data.columns->at(group.ids.front());
    const auto& params = data.model->details().at(group.ids.front()).params;
    const auto& l = d.lances[first];
    std::map<BarUse, std::vector<const Piece*>> pieces;
    for (const auto& p : group.pieces)
        if (p.part == static_cast<int>(first)) pieces[p.use].push_back(&p);
    Drawing out;
    // Elevação pela maior face.
    const double side = cm(std::max(l.b, l.h)), H = cm(l.length()), inset = cm(d.cover + l.phiStirrup + l.phi / 2), cover = cm(d.cover);
    out.rectangle(Layer::Concrete, 0, 0, side, H);
    for (double y = cm(l.closeBase > 0 ? l.closeSpacing : l.spacing) / 2; y < H;) {
        out.line(Layer::Stirrup, {cover, y}, {side - cover, y});
        y += cm(y < cm(l.closeBase) || y > H - cm(l.closeTop) ? l.closeSpacing : l.spacing);
    }
    // As barras que param no piso aparecem com gancho; as que seguem, com o traspasse.
    const bool goes = std::any_of(l.groups.begin(), l.groups.end(), [](const auto& g) { return g.fate == concrete::BarFate::Straight || g.fate == concrete::BarFate::Crank; });
    const bool stops = std::any_of(l.groups.begin(), l.groups.end(), [](const auto& g) { return g.fate == concrete::BarFate::Stop || g.fate == concrete::BarFate::End; });
    for (double x : {inset, side - inset}) {
        const bool up = goes && (!stops || x < side / 2);
        Path bar{Layer::Steel, {{x, 0}, {x, up ? H + cm(l.lap) : H - cover}}, false, false};
        if (!up) bar.points.push_back({x < side / 2 ? x + mm(3) : x - mm(3), H - cover});
        out.paths.push_back(std::move(bar));
    }
    dimension(out, {-mm(4), 0}, {-mm(4), H}, plain(H));
    if (goes && l.lap > 0) dimension(out, {-mm(4), H}, {-mm(4), H + cm(l.lap)}, centimetres(l.lap));
    std::string ties = phi(l.phiStirrup) + " c/" + centimetres(l.spacing);
    if (l.closeBase + l.closeTop > 0)
        ties += ", c/" + centimetres(l.closeSpacing) + (l.closeBase > 0 ? " no pé (" + centimetres(l.closeBase) + ")" : "") + (l.closeTop > 0 ? " no topo (" + centimetres(l.closeTop) + ")" : "");
    write(out, {side + mm(4), H / 2}, ties, kSmall, Align::Center, 90);
    double column = side + mm(8.5);
    for (const BarUse use : {BarUse::Main, BarUse::Starter})
        for (const Piece* p : pieces[use]) {
            const std::string what = use == BarUse::Starter ? " (arranques)" : p->offset > 0 ? " (desviam)" : stops && goes && p->hook1 > 0 ? " (param)" : "";
            write(out, {column, H / 2}, label(*p, data.stock) + what, kSmall, Align::Center, 90);
            column += mm(4);
        }
    // Corte, com a largura b na horizontal.
    Drawing cut;
    const double b = cm(l.b) * kZoom, h = cm(l.h) * kZoom, edge = cm(d.cover + l.phiStirrup / 2) * kZoom;
    // Origem da seção (centro de gravidade) no desenho.
    double z0 = b / 2, y0 = h / 2;
    const auto at = [&](double z, double y) { return Point{z0 + cm(z) * kZoom, y0 + cm(y) * kZoom}; };
    if (l.shape == concrete::ColumnShape::Circle) {
        cut.circles.push_back({Layer::Concrete, {b / 2, b / 2}, b / 2, false});
        cut.circles.push_back({Layer::Stirrup, {b / 2, b / 2}, b / 2 - edge, false});
    } else if (l.shape == concrete::ColumnShape::Angle) {
        const auto whole = concrete::sectionOf(l, d.cover);
        z0 = -cm(whole.outline.front()[0]) * kZoom, y0 = -cm(whole.outline.front()[1]) * kZoom;
        Path outer{Layer::Concrete, {}, true, false};
        for (const auto& corner : whole.outline) outer.points.push_back(at(corner[0], corner[1]));
        cut.paths.push_back(std::move(outer));
        const double t = cm(l.t) * kZoom;
        cut.rectangle(Layer::Stirrup, edge, edge, t - edge, h - edge);
        cut.rectangle(Layer::Stirrup, edge, edge, b - edge, t - edge);
    } else {
        cut.rectangle(Layer::Concrete, 0, 0, b, h);
        cut.rectangle(Layer::Stirrup, edge, edge, b - edge, h - edge);
    }
    for (const auto& tie : concrete::tiesOf(l, d.cover)) cut.line(Layer::Stirrup, at(tie[0][0], tie[0][1]), at(tie[1][0], tie[1][1]));
    for (const auto& bar : concrete::barsOf(l, d.cover))
        cut.circles.push_back({Layer::Steel, at(bar.z, bar.y), std::max(cm(l.phi) * kZoom / 2, mm(0.4)), true});
    dimension(cut, {0, -mm(4)}, {b, -mm(4)}, centimetres(l.b), -1);
    dimension(cut, {-mm(4), 0}, {-mm(4), h}, centimetres(l.h));
    write(cut, {b / 2, -mm(12)}, std::to_string(l.bars()) + " " + phi(l.phi), kSmall, Align::Center);
    double x = column + mm(8.5), base = mm(14);
    out.add(cut, {x, base});
    x += std::max(b, mm(12)) + mm(14);
    double top = base;  // os estribos lado a lado e os ganchos em cima
    const double left = x;
    for (const Piece* p : pieces[BarUse::Stirrup]) {
        const Drawing shape = stirrupShape(p->side0, p->side1, label(*p));
        out.add(shape, {x, base});
        x += shape.bounds().x1 + mm(8);
        top = std::max(top, base + shape.bounds().y1);
    }
    for (const Piece* tie : pieces[BarUse::Tie]) {
        out.add(tieShape(tie->straight, label(*tie)), {left, top + mm(9)});
        top += mm(14);
    }
    const Box box = out.bounds();
    double y = box.y1 + mm(4);
    const auto lines = wrap(group.names, 34);
    const std::string which = d.lances.size() == 1 ? std::string()
                              : first == last      ? "Lance " + std::to_string(first + 1) + ", "
                                                   : "Lances " + std::to_string(first + 1) + " a " + std::to_string(last + 1) + ", ";
    write(out, {0, y}, "Cobrimento " + centimetres(d.cover) + " cm, " + fckText(params.fck), kSmall);
    write(out, {0, y + mm(4)}, which + "cotas " + decimal(l.z0, 2) + " a " + decimal(d.lances[last].z1, 2) + " m", kSmall);
    y += mm(9);
    for (std::size_t i = lines.size(); i-- > 0; y += mm(5.5)) write(out, {0, y}, lines[i], kTitle);
    return out;
}

// ---------------------------------------------------------------- lajes

// Contorno das vigas e dos pilares de um piso, em planta.
void outline(const model::StructuralModel& m, double z, Drawing& d) {
    const auto size = [&](int id, double& b, double& h) {
        const auto found = m.sections().find(m.elements().at(id).section);
        if (found == m.sections().end() || found->second.dimensions.empty()) return false;
        const auto& s = found->second;
        // Na planta interessa a largura; nas seções T, a alma.
        b = s.shape == "t" || s.shape == "t_inverted" ? s.dimensions.at(2) : s.dimensions[0];
        h = s.shape == "rectangle" || s.shape == "l" ? s.dimensions.at(1) : s.dimensions[0];
        if (s.shape == "l") std::swap(b, h);  // medidas do L: altura, largura, espessura
        return true;
    };
    const auto shifts = solver::columnShifts(m);
    for (const auto& [id, e] : m.elements()) {
        auto a = m.point3d(e.start), b = m.point3d(e.end);
        if (const auto found = shifts.find(id); found != shifts.end())
            for (auto* p : {&a, &b}) p->x += found->second[0], p->y += found->second[1];
        double width = 0, height = 0;
        if (!size(id, width, height)) continue;
        if (m.level(id) && std::abs(a.z - z) < 1e-4) {
            const double length = std::hypot(b.x - a.x, b.y - a.y), nx = -(b.y - a.y) / length, ny = (b.x - a.x) / length;
            for (double side : {-0.5, 0.5})
                d.line(Layer::Concrete, {cm(a.x + side * width * nx), cm(a.y + side * width * ny)}, {cm(b.x + side * width * nx), cm(b.y + side * width * ny)});
        } else if (m.vertical(id) && std::abs(std::max(a.z, b.z) - z) < 1e-4) {
            const auto axis = solver::localAxes(m, id).y;  // direção da altura h
            const auto& section = m.sections().at(e.section);
            if (section.shape == "circle") {
                d.circles.push_back({Layer::Concrete, {cm(a.x), cm(a.y)}, cm(width / 2), false});
                continue;
            }
            if (section.shape == "l") {
                const auto across = solver::localAxes(m, id).z;
                Path path{Layer::Concrete, {}, true, false};
                for (const auto& p : concrete::angleSection(section.dimensions[1], section.dimensions[0], section.dimensions[2]).outline)
                    path.points.push_back({cm(a.x + across.x * p[0] + axis.x * p[1]), cm(a.y + across.y * p[0] + axis.y * p[1])});
                d.paths.push_back(std::move(path));
                continue;
            }
            const double ux = axis.x * height / 2, uy = axis.y * height / 2, vx = -axis.y * width / 2, vy = axis.x * width / 2;
            d.paths.push_back({Layer::Concrete,
                               {{cm(a.x - ux - vx), cm(a.y - uy - vy)}, {cm(a.x + ux - vx), cm(a.y + uy - vy)},
                                {cm(a.x + ux + vx), cm(a.y + uy + vy)}, {cm(a.x - ux + vx), cm(a.y - uy + vy)}}, true, false});
        }
    }
}

// Uma barra desenhada, e a faixa em que ela se repete, com um ponto no cruzamento.
void spread(Drawing& d, bool alongX, double at, double from, double to, double hook0, double hook1, double range0, double range1,
            const std::string& text, double where = 0.5, double share = 0.12) {
    const auto point = [&](double along, double across) { return alongX ? Point{along, across} : Point{across, along}; };
    Path bar{Layer::Steel, {}, false, false};
    const double side = mm(2) * (alongX ? -1 : 1);
    if (hook0 > 0) bar.points.push_back(point(from, at + side));
    bar.points.push_back(point(from, at)), bar.points.push_back(point(to, at));
    if (hook1 > 0) bar.points.push_back(point(to, at + side));
    d.paths.push_back(std::move(bar));
    const double cross = from + share * (to - from);
    d.line(Layer::Dimension, point(cross, range0), point(cross, range1));
    for (double end : {range0, range1}) d.line(Layer::Dimension, point(cross - mm(1), end), point(cross + mm(1), end));
    d.circles.push_back({Layer::Dimension, point(cross, at), mm(0.8), false});
    // Fora do cruzamento com a barra da outra direção.
    const Point middle = point(from + where * (to - from), at);
    if (alongX) write(d, {middle.x, middle.y + mm(0.8)}, text, kSmall, Align::Center);
    else write(d, {middle.x - mm(0.8), middle.y}, text, kSmall, Align::Center, 90);
}

// O texto cabe ali sem encostar nos que já estão no desenho?
bool roomFor(const Drawing& d, Point at, const std::string& text, double angle) {
    const auto box = [](Point p, const std::string& t, double height, Align align, double turned) {
        const double length = 0.58 * height * static_cast<double>(t.size());
        const double from = align == Align::Center ? -length / 2 : align == Align::Right ? -length : 0;
        return turned > 1 ? Box{p.x - height, p.y + from, p.x, p.y + from + length} : Box{p.x + from, p.y, p.x + from + length, p.y + height};
    };
    const Box own = box(at, text, kSmall, Align::Center, angle);
    return std::none_of(d.texts.begin(), d.texts.end(), [&](const auto& t) {
        const Box o = box(t.at, t.text, t.height, t.align, t.angle);
        return own.x0 < o.x1 + mm(0.5) && own.x1 > o.x0 - mm(0.5) && own.y0 < o.y1 + mm(0.5) && own.y1 > o.y0 - mm(0.5);
    });
}

// Barra de uma faixa, com o texto no primeiro lugar livre.
void spreadFree(Drawing& d, bool alongX, double u0, double u1, double hook0, double hook1, double v0, double v1, const std::string& text) {
    for (const double across : {alongX ? 0.38 : 0.30, 0.52, 0.66, 0.24, 0.80, 0.12, 0.90})
        for (const double where : {0.60, 0.40, 0.76, 0.26}) {
            const double at = v0 + across * (v1 - v0), along = u0 + where * (u1 - u0);
            const Point p = alongX ? Point{along, at + mm(0.8)} : Point{at - mm(0.8), along};
            if (roomFor(d, p, text, alongX ? 0 : 90)) return spread(d, alongX, at, u0, u1, hook0, hook1, v0, v1, text, where);
        }
    spread(d, alongX, v0 + (alongX ? 0.38 : 0.30) * (v1 - v0), u0, u1, hook0, hook1, v0, v1, text, 0.60);
}

void slabSheets(const SheetData& data, Kind& kind) {
    std::map<long, std::vector<const slabs::SlabDesign*>> floors;
    for (const auto& s : *data.slabs)
        if (s.ok()) floors[std::lround(s.rect.z * 1000)].push_back(&s);
    for (const auto& [level, list] : floors) {
        const double z = static_cast<double>(level) / 1000;
        Drawing bottom, top, topY;
        for (Drawing* d : {&bottom, &top, &topY}) outline(*data.model, z, *d);
        // Laje lisa tem barras de cima nas duas direções sobre cada pilar: um desenho para cada direção.
        const bool split = std::any_of(list.begin(), list.end(), [](const auto* s) { return !s->columns.empty(); });
        bool upper = false;
        for (const auto* s : list) {
            const auto& r = s->rect;
            const double x0 = cm(r.x0), x1 = cm(r.x1), y0 = cm(r.y0), y1 = cm(r.y1), w = x1 - x0, h = y1 - y0;
            Group group{{s->id}, {"L" + std::to_string(s->id)}, {}};
            if (s->meshed)
                for (Drawing* d : {&bottom, &top, &topY}) {
                    const auto loop = [&](const std::vector<model::PlanPoint>& points) {
                        Path path{Layer::Concrete, {}, true, false};
                        for (const auto& q : points) path.points.push_back({cm(q[0]), cm(q[1])});
                        d->paths.push_back(std::move(path));
                    };
                    loop(s->region.outline);
                    for (const auto& hole : s->region.holes) {
                        loop(hole);
                        const slabs::Rect r = slabs::Region{s->region.z, hole, {}}.box();
                        d->line(Layer::Concrete, {cm(r.x0), cm(r.y0)}, {cm(r.x1), cm(r.y1)});
                        d->line(Layer::Concrete, {cm(r.x0), cm(r.y1)}, {cm(r.x1), cm(r.y0)});
                    }
                }
            for (Drawing* d : {&bottom, &top, &topY}) {
                write(*d, {x0 + 0.60 * w, y0 + 0.72 * h}, "L" + std::to_string(s->id), kTitle, Align::Center);
                write(*d, {x0 + 0.60 * w, y0 + 0.72 * h - mm(4)}, "h=" + centimetres(s->h) + (s->ribbed() ? " (" + centimetres(s->h - s->ribs.section.hf) + "+" + centimetres(s->ribs.section.hf) + ")" : std::string()),
                      kSmall, Align::Center);
                if (s->ribbed()) {
                    write(*d, {x0 + 0.60 * w, y0 + 0.72 * h - mm(8)}, "nervuras " + centimetres(s->ribs.section.bw) + " c/" + centimetres(s->ribs.section.s), kSmall, Align::Center);
                    double line = mm(12);
                    if (s->ribs.trussLength > 0) write(*d, {x0 + 0.60 * w, y0 + 0.72 * h - line}, s->ribs.truss.name, kSmall, Align::Center), line += mm(4);
                    if (const double solid = data.model->slabs().at(s->id).ribs.solid; solid > 0)
                        write(*d, {x0 + 0.60 * w, y0 + 0.72 * h - line}, "faixa maciça de " + centimetres(solid) + " nos apoios", kSmall, Align::Center);
                    // Seta de duas pontas no sentido das nervuras.
                    const Point c{x0 + 0.60 * w, y0 + 0.72 * h + mm(13)};
                    for (const bool alongX : {true, false}) {
                        if (!(alongX ? s->ribs.ways.x : s->ribs.ways.y)) continue;
                        const auto at = [&](double a, double b) { return alongX ? Point{c.x + a, c.y + b} : Point{c.x + b, c.y + a}; };
                        d->line(Layer::Dimension, at(-mm(7), 0), at(mm(7), 0));
                        for (double end : {-1.0, 1.0})
                            for (double b : {-1.0, 1.0}) d->line(Layer::Dimension, at(end * mm(7), 0), at(end * mm(5.5), b * mm(0.9)));
                    }
                }
            }
            for (const auto& p : *data.pieces) {
                if (p.owner != Owner::Slab || p.id != s->id) continue;
                group.pieces.push_back(p);
                const double half = cm(p.straight) / 2;
                const std::string own = "L" + std::to_string(s->id) + " " + spaced(p);
                if (p.placed) {
                    const bool below = p.use == BarUse::SlabBottomX || p.use == BarUse::SlabBottomY || p.use == BarUse::SlabOpening || p.use == BarUse::SlabBracing || p.use == BarUse::SlabIntegrity;
                    if (p.use == BarUse::SlabTension) {
                        // Cobre a laje inteira, nas duas faces: só o rótulo, no pé dela, nos dois desenhos.
                        const std::string text = own + (p.alongX ? " X" : " Y") + (s->ribbed() ? " (corridas, na capa)" : p.layers == 2 ? " (corridas, metade em cada face)" : " (corridas)");
                        upper = true;
                        if (p.layers == 2) write(bottom, {cm(p.x0) + mm(4), cm(p.y0) + mm(p.alongX ? 13.5 : 10)}, text, kSmall);
                        write(top, {cm(p.x0) + mm(4), cm(p.y0) + mm(p.alongX ? 13.5 : 10)}, text, kSmall);
                        continue;
                    }
                    if (p.use == BarUse::SlabIntegrity) continue;  // nos detalhes da punção, com o número
                    Drawing& d = below ? bottom : split && !p.alongX ? topY : top;
                    upper = upper || !below;
                    const double u0 = cm(p.alongX ? p.x0 : p.y0), u1 = cm(p.alongX ? p.x1 : p.y1), v0 = cm(p.alongX ? p.y0 : p.x0), v1 = cm(p.alongX ? p.y1 : p.x1);
                    if (p.use == BarUse::SlabCorner || p.use == BarUse::SlabOpening) {
                        if (p.use == BarUse::SlabCorner)
                            top.paths.push_back({Layer::Steel, {{cm(p.x0), cm(p.y0)}, {cm(p.x1), cm(p.y0)}, {cm(p.x1), cm(p.y1)}, {cm(p.x0), cm(p.y1)}}, true, true});
                        write(d, {(cm(p.x0) + cm(p.x1)) / 2, cm(p.y1) + mm(p.alongX ? 1 : 4.5)}, own + (p.alongX ? " X" : " Y"), kSmall, Align::Center);
                    } else if (p.use == BarUse::SlabDistribution) {
                        double at = v0 + 0.8 * (v1 - v0);
                        for (const double share : {0.8, 0.9, 0.7, 0.2, 0.1, 0.55}) {
                            const double here = v0 + share * (v1 - v0);
                            if (roomFor(top, p.alongX ? Point{u0 + 0.76 * (u1 - u0), here + mm(0.8)} : Point{here - mm(0.8), u0 + 0.74 * (u1 - u0)}, own, p.alongX ? 0 : 90)) {
                                at = here;
                                break;
                            }
                        }
                        if (p.alongX) top.line(Layer::Steel, {u0, at}, {u1, at}, true), write(top, {u0 + 0.76 * (u1 - u0), at + mm(0.8)}, own, kSmall, Align::Center);
                        else top.line(Layer::Steel, {at, u0}, {at, u1}, true), write(top, {at - mm(0.8), u0 + 0.74 * (u1 - u0)}, own, kSmall, Align::Center, 90);
                    } else if (p.use == BarUse::SlabTopping) {
                        // A tela cobre a laje inteira: só o rótulo, no alto dela.
                        write(top, {cm(p.x0) + mm(4), cm(p.y1) - mm(p.alongX ? 9 : 12.5)}, own + (p.alongX ? " X" : " Y") + " (tela da capa)", kSmall);
                    } else {
                        spreadFree(d, p.alongX, (u0 + u1) / 2 - half, (u0 + u1) / 2 + half, p.hook0, p.hook1, v0, v1, below ? spaced(p) : own);
                    }
                    continue;
                }
                switch (p.use) {
                case BarUse::SlabBottomX: spread(bottom, true, y0 + 0.38 * h, (x0 + x1) / 2 - half, (x0 + x1) / 2 + half, 0, 0, y0, y1, spaced(p), 0.60); break;
                case BarUse::SlabBottomY: spread(bottom, false, x0 + 0.30 * w, (y0 + y1) / 2 - half, (y0 + y1) / 2 + half, 0, 0, x0, x1, spaced(p), 0.70); break;
                case BarUse::SlabTop: {
                    upper = true;
                    const bool alongX = p.edge % 2 == 1;  // cruza um lado paralelo a Y
                    const double at = p.edge == 0 ? y0 : p.edge == 1 ? x1 : p.edge == 2 ? y1 : x0;
                    const bool inward = !p.other, before = p.edge == 1 || p.edge == 2;  // a laje fica antes do lado
                    const double from = inward ? (before ? at - 2 * half : at) : at - half;
                    spread(top, alongX, alongX ? y0 + 0.45 * h : x0 + 0.42 * w, from, from + 2 * half, p.hook0, p.hook1,
                           alongX ? y0 : x0, alongX ? y1 : x1, own);
                    break;
                }
                case BarUse::SlabDistribution: {
                    // Paralela ao apoio, amarrando as barras de cima: só o rótulo e um traço.
                    upper = true;
                    const bool alongX = p.edge % 2 == 0;
                    const double inside = mm(6), at = p.edge == 0 ? y0 + inside : p.edge == 1 ? x1 - inside : p.edge == 2 ? y1 - inside : x0 + inside;
                    if (alongX) {
                        top.line(Layer::Steel, {x0, at}, {x1, at}, true);
                        write(top, {x0 + 0.76 * w, at + mm(0.8)}, own, kSmall, Align::Center);
                    } else {
                        top.line(Layer::Steel, {at, y0}, {at, y1}, true);
                        write(top, {at - mm(0.8), y0 + 0.74 * h}, own, kSmall, Align::Center, 90);
                    }
                    break;
                }
                case BarUse::SlabCorner: {
                    upper = true;
                    // Malha nos cantos em que os dois lados são só apoiados.
                    const double side = cm(p.straight);
                    const bool corners[4] = {!s->continuous[0] && !s->continuous[3], !s->continuous[0] && !s->continuous[1],
                                             !s->continuous[2] && !s->continuous[1], !s->continuous[2] && !s->continuous[3]};
                    const Point at[4] = {{x0, y0}, {x1 - side, y0}, {x1 - side, y1 - side}, {x0, y1 - side}};
                    bool named = false;
                    for (int c = 0; c < 4; ++c) {
                        if (!corners[c]) continue;
                        top.paths.push_back({Layer::Steel, {{at[c].x, at[c].y}, {at[c].x + side, at[c].y}, {at[c].x + side, at[c].y + side}, {at[c].x, at[c].y + side}}, true, true});
                        if (named) continue;
                        named = true;
                        const bool left = c == 0 || c == 3;
                        const double x = left ? at[c].x + side + mm(1) : at[c].x - mm(1);
                        const Align align = left ? Align::Left : Align::Right;
                        write(top, {x, at[c].y + side / 2}, own, kSmall, align);
                        write(top, {x, at[c].y + side / 2 - mm(3.5)}, "malha nos cantos", kSmall, align);
                    }
                    break;
                }
                default: break;
                }
            }
            kind.list(group);
        }
        const std::string where = "Piso na cota " + decimal(z, 2) + " m";
        const auto finish = [&](Drawing& d, const std::string& title) {
            const Box box = d.bounds();
            write(d, {box.x0, box.y1 + mm(9)}, title, kTitle);
            write(d, {box.x0, box.y1 + mm(4)}, where + ", " + fckText(list.front()->fck), kSmall);
            kind.block(d);
        };
        finish(bottom, "ARMADURA INFERIOR");
        if (upper) finish(top, split ? "ARMADURA SUPERIOR, DIREÇÃO X" : "ARMADURA SUPERIOR");
        if (upper && split) finish(topY, "ARMADURA SUPERIOR, DIREÇÃO Y");
        // Punção: um desenho para cada tipo de pilar.
        std::map<std::string, std::pair<Drawing, std::vector<std::string>>> kinds;
        std::vector<std::string> order;
        for (const auto* s : list)
            for (const auto& c : s->columns) {
                const std::string name = data.model->elementName(c.element);
                Drawing block = punchingDrawing(c, s->id, *data.pieces, name);
                std::ostringstream key;
                for (const auto& p : block.paths)
                    for (const auto& q : p.points) key << std::lround(q.x) << ' ' << std::lround(q.y) << ' ';
                for (const auto& q : block.circles) key << std::lround(q.center.x) << ' ' << std::lround(q.center.y) << ' ';
                for (const auto& t : block.texts)
                    if (!t.text.starts_with("Força") && !t.text.starts_with("Punção")) key << t.text;
                const auto [at, fresh] = kinds.try_emplace(key.str());
                if (fresh) {
                    std::erase_if(block.texts, [](const Text& t) { return t.text.starts_with("Punção"); });
                    at->second.first = std::move(block), order.push_back(at->first);
                }
                at->second.second.push_back(name);
            }
        for (const auto& key : order) {
            auto& [block, names] = kinds.at(key);
            if (names.size() > 1) std::erase_if(block.texts, [](const Text& t) { return t.text.starts_with("Força"); });
            const Box box = block.bounds();
            double y = box.y1 + mm(4);
            names.front() = "Punção: " + names.front();
            const auto lines = wrap(names, 40);
            for (std::size_t i = lines.size(); i-- > 0; y += mm(5.5)) write(block, {box.x0, y}, lines[i], kTitle);
            write(block, {box.x0, y}, where, kSmall);
            kind.block(std::move(block));
        }
    }
}

// ---------------------------------------------------------------- sapatas

// Quanto o pilar aparece acima da fundação nos cortes, com os arranques (m).
double riseOf(const foundations::FootingDesign& d) {
    double up = 0.12;
    for (const auto& s : d.starters) up = std::max(up, s.up + 0.10);
    return up;
}
// Os arranques e os pilares no corte paralelo a X e, em planta, as barras. top: da base ao topo da
// fundação; from e to: as faces dela; x: posição no papel, a partir do nó; y0: a base.
void starterSection(Drawing& out, const foundations::FootingDesign& d, double top, double from, double to, double cover,
                    const std::function<double(double)>& x, double k) {
    for (const auto& s : d.starters) {
        double low = 1e30, high = -1e30;
        std::set<long> drawn;
        for (const auto& q : s.places) low = std::min(low, q[0]), high = std::max(high, q[0]);
        const double foot = top - s.down;
        for (const auto& q : s.places) {
            if (!drawn.insert(std::lround(q[0] * 1000)).second) continue;
            // O pé vira para fora; na borda da sapata, para dentro.
            double side = q[0] < (low + high) / 2 - 1e-6 ? -1 : 1;
            if (q[0] + side * s.leg < from + cover || q[0] + side * s.leg > to - cover) side = -side;
            out.paths.push_back({Layer::Steel, {{x(q[0] + side * s.leg), foot * k}, {x(q[0]), foot * k}, {x(q[0]), (top + s.up) * k}}, false, false});
        }
        const double step = s.stirrups > 1 ? std::min(s.spacing, (s.down - 0.10) / (s.stirrups - 1)) : 0;
        for (int i = 0; i < s.stirrups; ++i) {
            const double z = (top - 0.05 - i * step) * k;
            out.line(Layer::Stirrup, {x(low) - mm(0.4), z}, {x(high) + mm(0.4), z});
        }
        dimension(out, {x(high) + mm(7), top * k}, {x(high) + mm(7), (top + s.up) * k}, centimetres(s.up), -1);
    }
}
// Faces do pilar, da fundação até a interrupção.
void stub(Drawing& out, double x0, double x1, double bottom, double head) {
    for (double x : {x0, x1}) out.line(Layer::Concrete, {x, bottom}, {x, head});
    broken(out, {x0, head}, {x1, head});
}
// O que são as posições dos arranques, embaixo do corte.
void starterNotes(Drawing& out, const Group& group, const foundations::FootingDesign& d, double& y) {
    // Dois pilares com arranques iguais: uma linha, com a soma.
    std::map<int, Piece> own;
    for (const auto& p : group.pieces)
        if (p.use == BarUse::Starter || p.use == BarUse::Stirrup)
            if (const auto [at, fresh] = own.emplace(p.number, p); !fresh) at->second.quantity += p.quantity;
    for (const auto& [number, p] : own) {
        y -= mm(4);
        write(out, {0, y}, spaced(p) + (p.use == BarUse::Starter ? ": arranques, pé de " + centimetres(p.hook0) : ": estribos dos arranques, dentro da fundação"), kSmall);
    }
    if (d.starters.empty()) write(out, {0, y -= mm(4)}, "Arranques: detalhe o pilar para saírem aqui.", kSmall);
}

// Bloco sobre estacas: planta com as estacas e os tirantes, corte e a lista do que vai em cada lugar.
Drawing capBlock(const SheetData& data, const Group& group, const foundations::FootingDesign& d, const model::Footing& f) {
    Drawing out;
    const auto plan = foundations::layoutOf(*data.model, f);
    double x0 = 0, x1 = 0, y0 = 0, y1 = 0;
    for (const auto& q : plan.outline) x0 = std::min(x0, q[0]), x1 = std::max(x1, q[0]), y0 = std::min(y0, q[1]), y1 = std::max(y1, q[1]);
    const double k = kZoom * 100, h = f.h * k, up = h + riseOf(d) * k + mm(18) - y0 * k + f.pileEmbed * k, cover = f.cover;
    const auto at = [&](double x, double y) { return Point{(x - x0) * k, up + y * k}; };
    Path outer{Layer::Concrete, {}, true, false};
    for (const auto& q : plan.outline) outer.points.push_back(at(q[0], q[1]));
    out.paths.push_back(std::move(outer));
    for (const auto& q : plan.piles) out.circles.push_back({Layer::Axis, at(q[0], q[1]), f.pileDiameter / 2 * k, false});
    const Point a = at(-d.ap / 2, -d.bp / 2), b = at(d.ap / 2, d.bp / 2);
    out.rectangle(Layer::Concrete, a.x, a.y, b.x, b.y);
    for (const auto& s : d.starters)
        for (const auto& q : s.places) out.circles.push_back({Layer::Steel, at(q[0], q[1]), std::max(s.diameter / 2 * k, mm(0.4)), true});
    const std::size_t ring = plan.piles.size() == 5 ? 4 : plan.piles.size();
    const foundations::CapBar* tie = nullptr;
    for (const auto& bar : d.bars)
        if (bar.use == foundations::CapUse::Tie) tie = &bar;
    if (tie && ring > 1) {
        const int sides = ring == 2 ? 1 : static_cast<int>(ring), each = tie->quantity / sides;
        for (int i = 0; i < sides; ++i) {
            const auto &p = plan.piles[static_cast<std::size_t>(i)], &q = plan.piles[(static_cast<std::size_t>(i) + 1) % ring];
            const double length = std::hypot(q[0] - p[0], q[1] - p[1]), ux = (q[0] - p[0]) / length, uy = (q[1] - p[1]) / length;
            const double over = (tie->straight - length) / 2;
            for (int j = 0; j < each; ++j) {
                const double side = (j - (each - 1) / 2.0) * tie->spacing;
                out.line(Layer::Steel, at(p[0] - ux * over - uy * side, p[1] - uy * over + ux * side), at(q[0] + ux * over - uy * side, q[1] + uy * over + ux * side));
            }
        }
    }
    const double top = up + y1 * k + mm(4), left = -mm(4);
    dimension(out, {0, top}, {(x1 - x0) * k, top}, centimetres(x1 - x0));
    dimension(out, {left, up + y0 * k}, {left, up + y1 * k}, centimetres(y1 - y0));
    if (plan.piles.size() > 1)
        dimension(out, {at(plan.piles[0][0], 0).x, top + mm(6)}, {at(plan.piles[f.turned && ring == 2 ? 0 : 1][0], 0).x, top + mm(6)},
                  centimetres(std::abs(plan.piles[1][0] - plan.piles[0][0])));
    // Corte paralelo a X.
    const double wide = (x1 - x0) * k, base = f.pileEmbed * k;
    out.rectangle(Layer::Concrete, 0, 0, wide, h);
    for (const auto& q : plan.piles)
        for (double side : {-0.5, 0.5}) {
            const double x = (q[0] - x0 + side * f.pileDiameter) * k;
            out.line(Layer::Axis, {x, -mm(5)}, {x, base});
        }
    stub(out, (-x0 - d.ap / 2) * k, (-x0 + d.ap / 2) * k, h, h + riseOf(d) * k);
    starterSection(out, d, f.h, x0, x1, cover, [&](double x) { return (x - x0) * k; }, k);
    if (tie) {
        const double c = cover * k, z = std::max(base, c) + tie->diameter / 2 * k, hook = tie->hook * k;
        out.paths.push_back({Layer::Steel, {{c, z + hook}, {c, z}, {wide - c, z}, {wide - c, z + hook}}, false, false});
        out.paths.push_back({Layer::Stirrup, {{c, h - c - mm(4)}, {c, h - c}, {wide - c, h - c}, {wide - c, h - c - mm(4)}}, false, false});
    }
    dimension(out, {left, 0}, {left, h}, centimetres(f.h));
    write(out, {wide / 2, -mm(9)}, "Corte (base " + centimetres(f.depth) + " cm abaixo do terreno, estaca " + centimetres(f.pileEmbed) + " cm dentro)", kSmall, Align::Center);
    // O que vai em cada lugar.
    double y = -mm(14);
    for (std::size_t i = 0; i < group.pieces.size() && i < d.bars.size(); ++i, y -= mm(4)) {
        const auto& p = group.pieces[i];
        write(out, {0, y}, spaced(p) + ": " + d.bars[i].place, kSmall);
        std::string shape;
        if (p.side1 > 0) shape = centimetres(p.side0) + " × " + centimetres(p.side1) + ", pontas de " + centimetres(p.hook0);
        else if (p.hook0 > 0) shape = "reta de " + centimetres(p.straight) + ", dobras de " + centimetres(p.hook0);
        if (!shape.empty()) write(out, {mm(4), y -= mm(3.2)}, "(" + shape + ")", kSmall, Align::Left, 0, Layer::Dimension);
    }
    y += mm(4);
    starterNotes(out, group, d, y);
    y = out.bounds().y1 + mm(4);
    write(out, {0, y}, "Pilar " + centimetres(d.ap) + " × " + centimetres(d.bp) + ", " + fckText(d.fck) + ", cobrimento " + centimetres(f.cover) + " cm", kSmall);
    write(out, {0, y + mm(4)}, std::to_string(f.piles) + " estaca(s) φ" + centimetres(f.pileDiameter) + " cm para " + plain(f.pileLoad / 1000) + " kN", kSmall);
    y += mm(9);
    const auto lines = wrap(group.names, 34);
    for (std::size_t i = lines.size(); i-- > 0; y += mm(5.5)) write(out, {0, y}, lines[i], kTitle);
    return out;
}

Drawing footingBlock(const SheetData& data, const Group& group) {
    const auto& d = data.footings->at(group.ids.front());
    const auto& f = data.model->footings().at(group.ids.front());
    if (f.kind == model::FootingKind::PileCap) return capBlock(data, group, d, f);
    Drawing out;
    const auto place = foundations::layoutOf(*data.model, f);
    const double a = cm(f.a) * kZoom, b = cm(f.b) * kZoom, h = cm(f.h) * kZoom, ap = cm(d.ap) * kZoom, bp = cm(d.bp) * kZoom,
                 cover = cm(f.cover) * kZoom;
    const Piece *px = nullptr, *py = nullptr;
    for (const auto& p : group.pieces)
        if (p.use == BarUse::FootingX) px = &p;
        else if (p.use == BarUse::FootingY) py = &p;
    // Planta.
    const double k = kZoom * 100, head = place.height + riseOf(d);
    const double plan = head * k + mm(18);
    out.rectangle(Layer::Concrete, 0, plan, a, plan + b);
    // Os pilares e a viga, com a origem no nó.
    const double ox = a / 2 - cm(place.cx) * kZoom, oy = plan + b / 2 - cm(place.cy) * kZoom;
    out.rectangle(Layer::Concrete, ox - ap / 2, oy - bp / 2, ox + ap / 2, oy + bp / 2);
    const bool sloped = f.sloped && place.edge < f.h - 1e-6;
    const double seatA = cm(place.topA) * kZoom, seatB = cm(place.topB) * kZoom, edge = cm(place.edge) * kZoom;
    if (sloped) {
        out.rectangle(Layer::Concrete, ox - seatA / 2, oy - seatB / 2, ox + seatA / 2, oy + seatB / 2);
        for (const double u : {-1.0, 1.0})
            for (const double v : {-1.0, 1.0})
                out.line(Layer::Concrete, {ox + u * a / 2, oy + v * b / 2}, {ox + u * seatA / 2, oy + v * seatB / 2});
    }
    for (const auto& s : d.starters)
        for (const auto& q : s.places) out.circles.push_back({Layer::Steel, {ox + q[0] * k, oy + q[1] * k}, std::max(s.diameter / 2 * k, mm(0.4)), true});
    double lowest = plan, highest = plan + b, rightmost = a;
    if (place.beam) {
        const double half = cm(f.beamWidth) * kZoom / 2, t0 = cm(place.sign * place.from) * kZoom, t1 = cm(place.sign * place.to) * kZoom,
                     far = cm(place.sign * place.distance) * kZoom, ap2 = cm(place.ap2) * kZoom, bp2 = cm(place.bp2) * kZoom;
        const double u0 = std::min(t0, t1), u1 = std::max(t0, t1);
        if (place.alongX) {
            out.rectangle(Layer::Concrete, ox + u0, oy - half, ox + u1, oy + half);
            out.rectangle(Layer::Concrete, ox + far - ap2 / 2, oy - bp2 / 2, ox + far + ap2 / 2, oy + bp2 / 2);
            dimension(out, {ox, highest + mm(10)}, {ox + far, highest + mm(10)}, centimetres(place.distance));
            rightmost = std::max({rightmost, ox + u1, ox + far + ap2 / 2});
        } else {
            out.rectangle(Layer::Concrete, ox - half, oy + u0, ox + half, oy + u1);
            out.rectangle(Layer::Concrete, ox - ap2 / 2, oy + far - bp2 / 2, ox + ap2 / 2, oy + far + bp2 / 2);
            dimension(out, {-mm(10), oy}, {-mm(10), oy + far}, centimetres(place.distance));
            lowest = std::min(lowest, oy + u0), highest = std::max(highest, oy + u1);
        }
        if (f.kind == model::FootingKind::Boundary || f.atLimit) {
            if (place.alongX) out.line(Layer::Axis, {ox + t0, plan - mm(3)}, {ox + t0, plan + b + mm(3)}, true);
            else out.line(Layer::Axis, {-mm(3), oy + t0}, {a + mm(3), oy + t0}, true);
        }
    }
    if (px)
        for (int i = 0; i < px->quantity; ++i) {
            const double y = plan + cover + (b - 2 * cover) * (px->quantity > 1 ? static_cast<double>(i) / (px->quantity - 1) : 0.5);
            out.line(Layer::Steel, {cover, y}, {a - cover, y});
        }
    if (py)
        for (int i = 0; i < py->quantity; ++i) {
            const double x = cover + (a - 2 * cover) * (py->quantity > 1 ? static_cast<double>(i) / (py->quantity - 1) : 0.5);
            out.line(Layer::Stirrup, {x, plan + cover}, {x, plan + b - cover});
        }
    dimension(out, {0, plan + b + mm(4)}, {a, plan + b + mm(4)}, centimetres(f.a));
    dimension(out, {-mm(4), plan}, {-mm(4), plan + b}, centimetres(f.b));
    if (px) write(out, {a / 2, plan - mm(4)}, spaced(*px) + " (X)", kSmall, Align::Center);
    if (py) write(out, {rightmost + mm(4), plan + b / 2}, spaced(*py) + " (Y)", kSmall, Align::Center, 90);
    // Corte paralelo a X.
    if (sloped) out.paths.push_back({Layer::Concrete, {{0, 0}, {a, 0}, {a, edge}, {a / 2 + seatA / 2, h}, {a / 2 - seatA / 2, h}, {0, edge}}, true, false});
    else out.rectangle(Layer::Concrete, 0, 0, a, h);
    if (place.beam && !place.alongX) {  // a viga em corte, em cima da aba
        const double half = cm(f.beamWidth) * kZoom / 2, H = cm(f.beamHeight) * kZoom;
        if (H > h + 1) out.rectangle(Layer::Concrete, a / 2 - half, h, a / 2 + half, H);
    } else if (place.beam) {  // a viga ao longo do corte, até onde vai a sapata
        const double H = cm(f.beamHeight) * kZoom, t0 = ox + cm(place.sign * place.from) * kZoom, t1 = ox + cm(place.sign * place.to) * kZoom;
        const double u0 = std::max(0.0, std::min(t0, t1)), u1 = std::min(a, std::max(t0, t1));
        if (H > h + 1 && u1 > u0) out.rectangle(Layer::Concrete, u0, h, u1, H);
    }
    stub(out, ox - ap / 2, ox + ap / 2, place.height * k, head * k);
    if (f.kind == model::FootingKind::Combined && place.alongX) {
        const double far = ox + cm(place.sign * place.distance) * kZoom, wide = cm(place.ap2) * kZoom;
        stub(out, far - wide / 2, far + wide / 2, place.height * k, head * k);
    }
    starterSection(out, d, place.height, -ox / k, (a - ox) / k, f.cover, [&](double x) { return ox + x * k; }, k);
    if (px) {
        const double hook = cm(px->hook0) * kZoom;
        out.paths.push_back({Layer::Steel, {{cover, cover + hook}, {cover, cover}, {a - cover, cover}, {a - cover, cover + hook}}, false, false});
    }
    if (py)
        for (int i = 0; i < py->quantity; ++i) {
            const double r = std::max(cm(py->diameter) * kZoom / 2, mm(0.4));
            out.circles.push_back({Layer::Steel, {cover + (a - 2 * cover) * (py->quantity > 1 ? static_cast<double>(i) / (py->quantity - 1) : 0.5), cover + 2 * r}, r, true});
        }
    dimension(out, {-mm(4), 0}, {-mm(4), h}, centimetres(f.h));
    if (sloped) dimension(out, {a + mm(4), 0}, {a + mm(4), edge}, centimetres(place.edge), -1);
    write(out, {a / 2, -mm(4)}, "Corte (assentamento " + centimetres(f.depth) + " cm abaixo do terreno)", kSmall, Align::Center);
    double foot = -mm(4);
    starterNotes(out, group, d, foot);
    double y = out.bounds().y1 + mm(4);
    write(out, {0, y}, "Pilar " + centimetres(d.ap) + " × " + centimetres(d.bp) + ", " + fckText(d.fck) + ", cobrimento " + centimetres(f.cover) + " cm", kSmall);
    write(out, {0, y + mm(4)}, "Tensão no solo até " + plain(f.soil / 1000) + " kPa" +
                                   (place.beam ? ", viga de " + centimetres(f.beamWidth) + " × " + centimetres(f.beamHeight) + " ao lado" : std::string()), kSmall);
    y += mm(9);
    const auto lines = wrap(group.names, 34);
    for (std::size_t i = lines.size(); i-- > 0; y += mm(5.5)) write(out, {0, y}, lines[i], kTitle);
    return out;
}

// ---------------------------------------------------------------- sapata corrida e radier

// Os pilares de uma fundação, com o nome ao lado: zoom do desenho e origem no nó.
void pillarsOf(Drawing& out, const model::StructuralModel& m, const foundations::Layout& plan, double k, bool named) {
    for (const auto& q : plan.pillars) {
        if (q.round) {
            out.circles.push_back({Layer::Concrete, {q.x * k, q.y * k}, q.ap / std::sqrt(std::numbers::pi) * k, false});
        } else {
            out.rectangle(Layer::Concrete, (q.x - q.ap / 2) * k, (q.y - q.bp / 2) * k, (q.x + q.ap / 2) * k, (q.y + q.bp / 2) * k);
            out.line(Layer::Concrete, {(q.x - q.ap / 2) * k, (q.y - q.bp / 2) * k}, {(q.x + q.ap / 2) * k, (q.y + q.bp / 2) * k});
        }
        if (named) write(out, {(q.x + q.ap / 2) * k + mm(1), (q.y + q.bp / 2) * k + mm(1)}, m.elementName(q.column), kNormal);
    }
}

// Cotas em cadeia: da borda aos eixos dos pilares e à outra borda, e a total.
void chain(Drawing& out, std::vector<double> marks, double from, double to, double at, bool vertical, double k, double away) {
    std::sort(marks.begin(), marks.end());
    std::vector<double> stops{from};
    for (double v : marks)
        if (v - stops.back() > 0.02) stops.push_back(v);
    if (to - stops.back() > 0.02) stops.push_back(to);
    const auto point = [&](double along, double across) { return vertical ? Point{across, along} : Point{along, across}; };
    for (std::size_t i = 1; i < stops.size() && stops.size() > 2; ++i)
        dimension(out, point(stops[i - 1] * k, at + away * mm(6)), point(stops[i] * k, at + away * mm(6)), centimetres(stops[i] - stops[i - 1]));
    dimension(out, point(from * k, at + away * mm(12)), point(to * k, at + away * mm(12)), centimetres(to - from));
}

// Planta de uma face; way −1 junta as duas direções.
Drawing raftPlan(const model::StructuralModel& m, const model::Footing& f, const foundations::FootingDesign& d, const foundations::Layout& plan,
                 const std::vector<Piece>& pieces, int face, int way) {
    Drawing out;
    const double x0 = plan.cx - f.a / 2, x1 = plan.cx + f.a / 2, y0 = plan.cy - f.b / 2, y1 = plan.cy + f.b / 2;
    constexpr double k = 100;
    out.rectangle(Layer::Concrete, x0 * k, y0 * k, x1 * k, y1 * k);
    pillarsOf(out, m, plan, k, true);
    std::vector<double> marksX, marksY;
    for (const auto& q : plan.pillars) marksX.push_back(q.x), marksY.push_back(q.y);
    chain(out, marksX, x0, x1, y0 * k, false, k, -1);
    chain(out, marksY, y0, y1, x0 * k, true, k, -1);
    const BarUse whole = face ? BarUse::RaftTop : BarUse::RaftBottom, extra = face ? BarUse::RaftTopExtra : BarUse::RaftBottomExtra;
    bool reinforced = false;
    std::vector<std::array<double, 3>> drawn;  // posição e extensão das barras já desenhadas
    for (const BarUse use : {extra, whole})  // os reforços têm menos lugares para o texto
        for (const auto& p : pieces) {
            if (p.use != use || (way >= 0 && p.alongX != (way == 0))) continue;
            reinforced = reinforced || use == extra;
            const double u0 = p.alongX ? p.x0 : p.y0, u1 = p.alongX ? p.x1 : p.y1, v0 = p.alongX ? p.y0 : p.x0, v1 = p.alongX ? p.y1 : p.x1;
            const double from = ((u0 + u1) / 2 - p.straight / 2) * k, to = ((u0 + u1) / 2 + p.straight / 2) * k, share = use == extra ? 0.12 : 0.05;
            // Longe dos pilares, dos nomes deles e das barras já desenhadas; sem lugar, no meio.
            double best = (v0 + v1) / 2 * k, where = 0.5, least = 1e30;
            for (int i = 1; i < 24; ++i)
                for (const double along : {0.60, 0.40, 0.75, 0.25}) {
                    const double at = (v0 + (v1 - v0) * i / 24) * k, u = from + along * (to - from);
                    double cost = std::abs(i / 24.0 - 0.4);
                    for (const auto& [line, a, b] : drawn)
                        if (std::abs(line - at) < mm(5) && a < to && b > from) cost += 10;
                    for (const auto& q : plan.pillars) {
                        const double cu = (p.alongX ? q.x : q.y) * k, cv = (p.alongX ? q.y : q.x) * k, side = (p.alongX ? q.bp : q.ap) / 2 * k;
                        if (cu > from - mm(3) && cu < to + mm(3) && at > cv - side - mm(1) && at < cv + side + mm(5)) cost += 5;
                    }
                    if (!roomFor(out, p.alongX ? Point{u, at + mm(0.8)} : Point{at - mm(0.8), u}, spaced(p), p.alongX ? 0 : 90)) cost += 20;
                    if (cost < least - 1e-9) least = cost, best = at, where = along;
                }
            drawn.push_back({best, from, to});
            spread(out, p.alongX, best, from, to, p.hook0, p.hook1, v0 * k, v1 * k, spaced(p), where, share);
        }
    const Box box = out.bounds();
    double y = box.y1 + mm(4);
    if (reinforced) write(out, {box.x0, y}, "Reforços: uma barra em cada vão da malha, na mesma camada", kSmall), y += mm(4);
    write(out, {box.x0, y}, "h = " + centimetres(f.h) + " cm, " + fckText(d.fck) + ", cobrimento " + centimetres(f.cover) + " cm, base " + centimetres(f.depth) +
                                " cm abaixo do terreno, tensão no solo até " + plain(f.soil / 1000) + " kPa", kSmall);
    y += mm(5);
    write(out, {box.x0, y}, foundations::nameOf(f) + ": ARMADURA " + (face ? "SUPERIOR" : "INFERIOR") + (way < 0 ? "" : way ? ", DIREÇÃO Y" : ", DIREÇÃO X"), kTitle);
    return out;
}

// Corte num pilar do radier, paralelo a X: malhas, borda (se perto) e arranques.
Drawing raftSection(const foundations::FootingDesign& d, const model::Footing& f, const foundations::Layout& plan, std::size_t index,
                    const std::vector<Piece>& pieces, std::string* key) {
    Drawing out;
    constexpr double k = kZoom * 100;
    const auto& q = plan.pillars[index];
    const double reach = q.ap / 2 + std::max(0.90, 1.2 * f.h);
    const double low = plan.cx - f.a / 2 - q.x, high = low + f.a;
    const double left = std::max(low, -reach), right = std::min(high, reach);
    const bool edge0 = low > -reach, edge1 = high < reach;
    const auto& mesh = d.raft->mesh;
    foundations::FootingDesign one;
    for (const auto& s : d.starters)
        if (s.node == q.node) {
            one.starters.push_back(s);
            for (auto& p : one.starters.back().places) p[0] -= q.x, p[1] -= q.y;
        }
    const double h = f.h * k, head = (f.h + riseOf(one)) * k;
    out.line(Layer::Concrete, {left * k, 0}, {right * k, 0});
    out.line(Layer::Concrete, {left * k, h}, {-q.ap / 2 * k, h}), out.line(Layer::Concrete, {q.ap / 2 * k, h}, {right * k, h});
    for (const auto& [at, edge] : {std::pair{left, edge0}, std::pair{right, edge1}}) {
        if (edge) out.line(Layer::Concrete, {at * k, 0}, {at * k, h});
        else broken(out, {at * k, 0}, {at * k, h});
    }
    stub(out, -q.ap / 2 * k, q.ap / 2 * k, h, head);
    for (std::size_t face = 0; face < 2; ++face) {
        const auto &x = mesh[face][0], &y = mesh[face][1];
        const double sign = face ? -1 : 1, at = (face ? f.h - f.cover : f.cover) * k + sign * mm(0.4);
        Path bar{Layer::Steel, {}, false, false};
        const double from = (left + (edge0 ? f.cover : 0)) * k, to = (right - (edge1 ? f.cover : 0)) * k;
        if (edge0) bar.points.push_back({from, at + sign * x.hook * k});
        bar.points.push_back({from, at}), bar.points.push_back({to, at});
        if (edge1) bar.points.push_back({to, at + sign * x.hook * k});
        out.paths.push_back(std::move(bar));
        for (double t = std::ceil(left / y.spacing) * y.spacing; t < right - 0.02; t += y.spacing)
            if (t > left + 0.02) out.circles.push_back({Layer::Steel, {t * k, at + sign * mm(0.9)}, mm(0.4), true});
    }
    starterSection(out, one, f.h, left, right, f.cover, [](double x) { return x * k; }, k);
    dimension(out, {-q.ap / 2 * k, head + mm(2)}, {q.ap / 2 * k, head + mm(2)}, centimetres(q.ap));
    dimension(out, {left * k - mm(4), 0}, {left * k - mm(4), h}, centimetres(f.h));
    if (edge0) dimension(out, {left * k, -mm(3)}, {-q.ap / 2 * k, -mm(3)}, centimetres(-q.ap / 2 - left), -1);
    if (edge1) dimension(out, {q.ap / 2 * k, -mm(3)}, {right * k, -mm(3)}, centimetres(right - q.ap / 2), -1);
    double y = -mm(edge0 || edge1 ? 10 : 6);
    // As posições dos arranques deste pilar.
    for (const auto& s : one.starters) {
        const auto note = [&](BarUse use, int count, double diameter, double length) {
            for (const auto& p : pieces)
                if (p.use == use && p.quantity == count && std::abs(p.diameter - diameter) < 1e-6 && std::abs(p.length - length) < 1e-4) {
                    write(out, {left * k, y}, spaced(p) + (use == BarUse::Starter ? ": arranques, pé de " + centimetres(p.hook0) : ": estribos dos arranques, dentro do radier"), kSmall);
                    y -= mm(4);
                    return;
                }
        };
        note(BarUse::Starter, s.bars, s.diameter, s.length());
        for (const auto& loop : s.loops) note(BarUse::Stirrup, s.stirrups, s.phiStirrup, loop.length);
    }
    if (one.starters.empty()) write(out, {left * k, y}, "Arranques: detalhe o pilar para saírem aqui.", kSmall);
    std::ostringstream own;
    for (const auto& p : out.paths)
        for (const auto& c : p.points) own << std::lround(c.x) << ' ' << std::lround(c.y) << ' ';
    for (const auto& t : out.texts) own << t.text;
    own << std::lround(q.bp * 1000) << q.round;
    *key = own.str();
    write(out, {left * k, out.bounds().y1 + mm(3)}, "Pilar " + (q.round ? "φ" + centimetres(q.ap * 2 / std::sqrt(std::numbers::pi)) : centimetres(q.ap) + " × " + centimetres(q.bp)) + " cm, corte paralelo a X", kSmall);
    return out;
}

// Junta os desenhos iguais, com os nomes de todos no título.
class Same {
public:
    void add(const std::string& key, Drawing block, const std::string& name) {
        const auto [at, fresh] = kinds_.try_emplace(key);
        if (fresh) at->second.first = std::move(block), order_.push_back(key);
        at->second.second.push_back(name);
    }
    void finish(std::vector<Drawing>& out, const std::string& title) {
        for (const auto& key : order_) {
            auto& [block, names] = kinds_.at(key);
            const Box box = block.bounds();
            double y = box.y1 + mm(4);
            names.front() = title + names.front();
            const auto lines = wrap(names, 40);
            for (std::size_t i = lines.size(); i-- > 0; y += mm(5.5)) write(block, {box.x0, y}, lines[i], kTitle);
            out.push_back(std::move(block));
        }
    }

private:
    std::map<std::string, std::pair<Drawing, std::vector<std::string>>> kinds_;
    std::vector<std::string> order_;
};

// ---------------------------------------------------------------- escadas

// Ferro dobrado: o contorno com o comprimento de cada trecho.
void bent(Drawing& out, const std::vector<stairs::Point2>& path, Point origin, const std::string& text) {
    Path bar{Layer::Steel, {}, false, false};
    for (const auto& q : path) bar.points.push_back({origin.x + cm(q.x) * kZoom, origin.y + cm(q.z) * kZoom});
    double low = 1e30, left = 1e30;
    for (std::size_t i = 0; i < bar.points.size(); ++i) {
        low = std::min(low, bar.points[i].y), left = std::min(left, bar.points[i].x);
        if (!i) continue;
        const Point a = bar.points[i - 1], b = bar.points[i];
        const double length = std::hypot(path[i].x - path[i - 1].x, path[i].z - path[i - 1].z);
        if (length < 0.02) continue;
        const Point middle{(a.x + b.x) / 2, (a.y + b.y) / 2};
        const bool upright = std::abs(a.x - b.x) < 1e-6;
        // Sempre legível da esquerda para a direita.
        const double angle = upright ? 90 : std::atan((b.y - a.y) / (b.x - a.x)) * 180 / 3.14159265358979;
        const bool first = i == 1;
        if (upright) write(out, {middle.x + (first ? -mm(0.8) : mm(2.8)), middle.y}, centimetres(length), kSmall, Align::Center, 90, Layer::Dimension);
        else {
            const double r = angle * 3.14159265358979 / 180;
            write(out, {middle.x - std::sin(r) * mm(0.8), middle.y + std::cos(r) * mm(0.8)}, centimetres(length), kSmall, Align::Center, angle, Layer::Dimension);
        }
    }
    out.paths.push_back(std::move(bar));
    write(out, {left, low - mm(3.6)}, text, kSmall);
}

// O mesmo em 1:50, com as medidas de shape.
void bentAs(Drawing& out, const std::vector<stairs::Point2>& path, Point origin, const std::vector<works::Point>& shape) {
    Path bar{Layer::Steel, {}, false, false};
    for (const auto& q : path) bar.points.push_back({origin.x + cm(q.x) * kZoom, origin.y + cm(q.z) * kZoom});
    for (std::size_t i = 1; i < bar.points.size(); ++i) {
        const Point a = bar.points[i - 1], b = bar.points[i];
        const double length = std::hypot(shape[i].x - shape[i - 1].x, shape[i].y - shape[i - 1].y);
        if (length < 0.02) continue;
        const Point middle{(a.x + b.x) / 2, (a.y + b.y) / 2};
        if (std::abs(b.y - a.y) > std::abs(b.x - a.x)) write(out, {middle.x + (i == 1 ? -mm(0.8) : mm(2.8)), middle.y}, centimetres(length), kSmall, Align::Center, 90, Layer::Dimension);
        // Trecho curto na ponta de baixo: o número vai por fora, longe do da perna.
        else write(out, {middle.x, middle.y + (i == 1 && std::abs(b.x - a.x) < mm(6) ? -mm(2.6) : mm(0.8))}, centimetres(length), kSmall, Align::Center, 0, Layer::Dimension);
    }
    out.paths.push_back(std::move(bar));
}

Drawing stairPlan(const stairs::StairDesign& d) {
    Drawing out;
    double x0 = 1e30, y0 = 1e30, x1 = -1e30, y1 = -1e30;
    for (const auto& p : d.plan.panels)
        x0 = std::min(x0, p.x0), y0 = std::min(y0, p.y0), x1 = std::max(x1, p.x1), y1 = std::max(y1, p.y1);
    const auto at = [&](double x, double y) { return Point{cm(x - x0), cm(y - y0)}; };
    for (const auto& p : d.plan.panels) {
        const Point a = at(p.x0, p.y0), b = at(p.x1, p.y1);
        out.rectangle(Layer::Concrete, a.x, a.y, b.x, b.y);
        const Point c{(a.x + b.x) / 2, (a.y + b.y) / 2};
        const bool alongX = p.direction % 2 == 0;
        if (p.direction < 0) {
            write(out, {c.x, c.y + mm(1.5)}, (p.z0 >= 0 ? "+" : "") + decimal(p.z0, 2), kSmall, Align::Center);
            write(out, {c.x, c.y - mm(3)}, "h=" + centimetres(d.h), kSmall, Align::Center);
        }
        for (int i = 1; i < p.treads; ++i) {
            const double t = static_cast<double>(i) / p.treads;
            if (alongX) out.line(Layer::Dimension, {a.x + t * (b.x - a.x), a.y}, {a.x + t * (b.x - a.x), b.y});
            else out.line(Layer::Dimension, {a.x, a.y + t * (b.y - a.y)}, {b.x, a.y + t * (b.y - a.y)});
        }
        if (p.direction >= 0) {
            // Seta de subida.
            const double sx = p.direction == 0 ? 1 : p.direction == 2 ? -1 : 0, sy = p.direction == 1 ? 1 : p.direction == 3 ? -1 : 0;
            const double reach = 0.42 * (alongX ? b.x - a.x : b.y - a.y);
            const Point tail{c.x - sx * reach, c.y - sy * reach}, tip{c.x + sx * reach, c.y + sy * reach};
            out.line(Layer::Axis, tail, tip);
            for (int side : {-1, 1})
                out.line(Layer::Axis, tip, {tip.x - mm(2) * sx + side * mm(1) * sy, tip.y - mm(2) * sy + side * mm(1) * sx});
            out.circles.push_back({Layer::Axis, tail, mm(0.8), false});
            write(out, alongX ? Point{tail.x + sx * mm(3), tail.y + mm(1)} : Point{tail.x + mm(1.5), tail.y + sy * mm(3)}, "S", kSmall, Align::Center, 0, Layer::Axis);
        }
        // Cotas só por fora: cada trecho no lado do contorno em que encosta.
        const double bottom = at(x0, y0).y - mm(4), top = at(x1, y1).y + mm(4), left = at(x0, y0).x - mm(4), right = at(x1, y1).x + mm(4);
        if (p.y0 < y0 + 1e-6) dimension(out, {a.x, bottom}, {b.x, bottom}, centimetres(p.x1 - p.x0));
        else if (p.y1 > y1 - 1e-6) dimension(out, {a.x, top}, {b.x, top}, centimetres(p.x1 - p.x0));
        if (p.x0 < x0 + 1e-6) dimension(out, {left, a.y}, {left, b.y}, centimetres(p.y1 - p.y0));
        else if (p.x1 > x1 - 1e-6) dimension(out, {right, a.y}, {right, b.y}, centimetres(p.y1 - p.y0), -1);
    }
    // Linhas de apoio.
    for (const auto& strip : d.plan.strips)
        for (bool start : {true, false}) {
            if (start ? strip.fromLanding || strip.fromGround : strip.toLanding) continue;
            const auto& s = start ? strip.from : strip.to;
            const Point a = s.alongX ? at(s.from, s.at) : at(s.at, s.from), b = s.alongX ? at(s.to, s.at) : at(s.at, s.to);
            out.line(Layer::Stirrup, a, b, true);
        }
    const Box box = out.bounds();
    write(out, {box.x0, box.y1 + mm(3)}, "Planta (1:50): tracejado = eixo das vigas de apoio", kSmall);
    return out;
}

Drawing stairSection(const stairs::StairDesign& d, std::size_t index, const std::vector<Piece>& pieces, double stock) {
    Drawing out;
    const auto& strip = d.plan.strips[index];
    const auto shape = stairs::outline(d.plan, strip, d.h);
    const double base = shape.bottom.front().z;
    const auto at = [&](const stairs::Point2& q) { return Point{cm(q.x) * kZoom, cm(q.z - base) * kZoom}; };
    Path edge{Layer::Concrete, {}, true, false};
    for (const auto& q : shape.top) edge.points.push_back(at(q));
    for (std::size_t i = shape.bottom.size(); i-- > 0;) edge.points.push_back(at(shape.bottom[i]));
    out.paths.push_back(std::move(edge));
    // As relações das barras seguem a ordem do cálculo.
    std::vector<const Piece*> own;
    for (const auto& p : pieces)
        if (p.owner == Owner::Stair && p.part == static_cast<int>(index)) own.push_back(&p);
    std::vector<std::pair<const stairs::StairBar*, const Piece*>> list;
    std::size_t next = 0;
    for (const auto& bar : d.bars)
        if (bar.strip == static_cast<int>(index) && next < own.size()) list.emplace_back(&bar, own[next++]);
    std::string tied;
    for (const auto& [bar, piece] : list) {
        if (bar->path.empty()) {
            tied = "Distribuição: " + spaced(*piece);
            continue;
        }
        Path line{bar->use == stairs::StairBarUse::Top ? Layer::Stirrup : Layer::Steel, {}, false, false};
        for (const auto& q : bar->path) line.points.push_back(at(q));
        out.paths.push_back(std::move(line));
        // As de distribuição, em corte, sobre as de baixo.
        if (bar->use == stairs::StairBarUse::Top) continue;
        const Piece* across = nullptr;
        for (const auto& [other, p] : list)
            if (other->use == stairs::StairBarUse::Distribution) across = p;
        if (!across || !(across->spacing > 0)) continue;
        for (std::size_t i = 1; i < bar->path.size(); ++i) {
            const auto a = bar->path[i - 1], b = bar->path[i];
            const double length = std::hypot(b.x - a.x, b.z - a.z);
            if (length < across->spacing || std::abs(b.x - a.x) < 1e-6) continue;
            for (double s = across->spacing / 2; s < length; s += across->spacing) {
                const double off = (bar->diameter + across->diameter) / 2, nx = -(b.z - a.z) / length, nz = (b.x - a.x) / length;
                const stairs::Point2 q{a.x + (b.x - a.x) * s / length + nx * off, a.z + (b.z - a.z) * s / length + nz * off};
                out.circles.push_back({Layer::Steel, at(q), mm(0.35), true});
            }
        }
    }
    // Apoios, cotas de nível e medidas.
    double x = 0;
    for (const auto& p : strip.parts) {
        const double y = -mm(14);
        dimension(out, {cm(x) * kZoom, y}, {cm(x + p.length) * kZoom, y},
                  p.flight ? centimetres(p.length) + " (" + std::to_string(static_cast<int>(std::lround((p.z1 - p.z0) / d.plan.riser)) - 1) + " pisos)"
                           : centimetres(p.length));
        if (p.landing)
            write(out, {cm(x + p.length / 2) * kZoom, at({0, p.z0}).y + mm(1.2)}, "Patamar " + decimal(p.z0, 2), kSmall, Align::Center);
        x += p.length;
    }
    for (bool start : {true, false}) {
        const auto& top = start ? shape.top.front() : shape.top.back();
        const Point q = at(top);
        const bool rests = start ? strip.fromLanding : strip.toLanding;
        const std::string what = rests ? "no patamar" : start && strip.fromGround ? "no solo" : "viga";
        out.line(Layer::Axis, {q.x, q.y + mm(4)}, {q.x, at(start ? shape.bottom.front() : shape.bottom.back()).y - mm(6)}, true);
        write(out, {q.x + (start ? -mm(1) : mm(1)), q.y + mm(4.5)}, decimal(start ? strip.parts.front().z0 : strip.parts.back().z1, 2) + " (" + what + ")", kSmall,
              start ? Align::Left : Align::Right, 0, Layer::Axis);
    }
    write(out, {0, out.bounds().y1 + mm(3)}, (d.plan.strips.size() > 1 ? strip.name : std::string("Corte")) + ": largura " + centimetres(strip.width) + ", h = " + centimetres(d.h) +
              ", degraus " + centimetres(d.plan.riser) + " × " + centimetres(strip.parts.empty() ? 0 : [&] {
                  for (const auto& p : strip.parts)
                      if (p.flight) return p.length / std::max(1.0, std::round((p.z1 - p.z0) / d.plan.riser) - 1);
                  return 0.0;
              }()), kNormal);
    // Barras soltas, uma embaixo da outra.
    double y = -mm(20);
    for (const auto& [bar, piece] : list) {
        if (bar->path.empty()) continue;
        double high = -1e30, low = 1e30;
        for (const auto& q : bar->path) high = std::max(high, q.z), low = std::min(low, q.z);
        y -= cm(high - low) * kZoom + mm(4);
        std::string text = "N" + std::to_string(piece->number) + " " + std::to_string(piece->quantity) + " " + phi(piece->diameter) + " c/" +
                           centimetres(piece->spacing) + " C=" + cutLength(piece->length);
        if (piece->length > stock + 1e-9) text += " (emendar, traspasse " + centimetres(piece->lap) + ")";
        if (bar->use == stairs::StairBarUse::Top) text += ", em cima no apoio";
        bent(out, bar->path, {0, y - cm(low) * kZoom}, text);
        y -= mm(5);
    }
    if (!tied.empty()) write(out, {0, y - mm(3)}, tied, kSmall);
    return out;
}

// ---------------------------------------------------------------- agrupamento

// Junta as peças de mesma chave, na ordem em que aparecem.
template <class Key>
std::vector<Group> gather(const SheetData& data, Owner owner, const Key& keyOf) {
    std::vector<Group> out;
    std::map<std::string, std::size_t> seen;
    std::map<int, std::vector<Piece>> own;
    std::vector<int> order;
    for (const auto& p : *data.pieces) {
        if (p.owner != owner) continue;
        if (!own.count(p.id)) order.push_back(p.id);
        own[p.id].push_back(p);
    }
    for (int id : order) {
        std::ostringstream key;
        key.precision(9);
        keyOf(id, key);
        for (const auto& p : own[id])
            key << '|' << p.part << ' ' << p.number << ' ' << static_cast<int>(p.use) << ' ' << std::lround(p.diameter * 1e5) << ' '
                << p.quantity << ' ' << std::lround(p.length * 1e4) << ' ' << std::lround(p.spacing * 1e4);
        const auto [at, fresh] = seen.emplace(key.str(), out.size());
        if (fresh) out.push_back({{}, {}, own[id]});
        out[at->second].ids.push_back(id);
        out[at->second].names.push_back(own[id].front().place);
    }
    return out;
}
long tenth(double metres) { return std::lround(metres * 1000); }
}

std::vector<Drawing> raftDrawings(const model::StructuralModel& m, const foundations::FootingDesign& d, const std::vector<Piece>& pieces) {
    std::vector<Drawing> out;
    if (!d.raft || !d.errors.empty() || !m.footings().count(d.id)) return out;
    const auto& f = m.footings().at(d.id);
    const auto plan = foundations::layoutOf(m, f);
    std::vector<Piece> own;
    for (const auto& p : pieces)
        if (p.owner == Owner::Footing && p.id == d.id) own.push_back(p);
    for (int face = 0; face < 2; ++face) {
        const bool split = std::any_of(d.raft->patches.begin(), d.raft->patches.end(), [&](const auto& p) { return p.face == face; });
        if (!split) out.push_back(raftPlan(m, f, d, plan, own, face, -1));
        else
            for (int way = 0; way < 2; ++way) out.push_back(raftPlan(m, f, d, plan, own, face, way));
    }
    Same sections, punched;
    for (std::size_t i = 0; i < plan.pillars.size(); ++i) {
        const std::string name = m.elementName(plan.pillars[i].column);
        std::string key;
        Drawing block = raftSection(d, f, plan, i, own, &key);
        sections.add(key, std::move(block), name);
        if (i >= d.raft->columns.size() || !d.raft->columns[i].result.studs.layers) continue;
        const auto& c = d.raft->columns[i];
        slabs::SlabColumn column;
        column.input = c.input, column.result = c.result, column.studs = c.studs, column.critical = c.critical, column.outer = c.outer;
        block = punchingDrawing(column, 0, {}, name, true);
        std::erase_if(block.texts, [](const Text& t) { return t.text.starts_with("Punção") || t.text.starts_with("Força"); });
        std::ostringstream shape;
        for (const auto& q : block.circles) shape << std::lround(q.center.x) << ' ' << std::lround(q.center.y) << ' ';
        for (const auto& t : block.texts) shape << t.text;
        punched.add(shape.str(), std::move(block), name);
    }
    sections.finish(out, foundations::nameOf(f) + ", pilares ");
    punched.finish(out, foundations::nameOf(f) + ", punção: ");
    return out;
}

Drawing stripDrawing(const model::StructuralModel& m, const foundations::FootingDesign& d, const std::vector<Piece>& pieces) {
    Drawing out;
    if (!d.errors.empty() || !m.footings().count(d.id)) return out;
    const auto& f = m.footings().at(d.id);
    const auto plan = foundations::layoutOf(m, f);
    const double x0 = plan.cx - f.a / 2, x1 = plan.cx + f.a / 2, y0 = plan.cy - f.b / 2, y1 = plan.cy + f.b / 2;
    // Corte transversal, em 1:25, com a origem no eixo da viga.
    constexpr double z = kZoom * 100;
    const double wide = plan.alongX ? f.b : f.a, half = wide / 2 * z, rib = f.beamWidth / 2 * z, h = f.h * z, H = f.beamHeight * z, cover = f.cover * z;
    const auto& pillar = plan.pillars.front();
    const double column = (plan.alongX ? pillar.bp : pillar.ap) / 2 * z;
    const Piece *main = nullptr, *spread_ = nullptr;
    for (const auto& p : pieces) {
        if (p.owner != Owner::Footing || p.id != d.id || p.part == 1) continue;
        if (p.use == BarUse::FootingX) (plan.alongX ? spread_ : main) = &p;
        if (p.use == BarUse::FootingY) (plan.alongX ? main : spread_) = &p;
    }
    // Os arranques vistos de lado: as posições na direção transversal.
    foundations::FootingDesign one;
    for (const auto& s : d.starters)
        if (s.node == pillar.node) {
            one.starters.push_back(s);
            for (auto& q : one.starters.back().places) q = plan.alongX ? std::array{q[1], q[0]} : q;
        }
    const double head = H + riseOf(one) * z;
    out.paths.push_back({Layer::Concrete, {{-rib, H}, {-rib, h}, {-half, h}, {-half, 0}, {half, 0}, {half, h}, {rib, h}, {rib, H}}, false, false});
    out.line(Layer::Concrete, {-rib, H}, {-column, H}), out.line(Layer::Concrete, {column, H}, {rib, H});
    stub(out, -column, column, H, head);
    if (main) {
        const double hook = main->hook0 * z;
        out.paths.push_back({Layer::Steel, {{-half + cover, cover + hook}, {-half + cover, cover}, {half - cover, cover}, {half - cover, cover + hook}}, false, false});
    }
    if (spread_)
        for (int i = 0; i < spread_->quantity; ++i)
            out.circles.push_back({Layer::Steel, {-half + cover + (2 * half - 2 * cover) * i / std::max(1, spread_->quantity - 1), cover + mm(0.9)}, mm(0.4), true});
    out.paths.push_back({Layer::Stirrup, {{-rib + cover, cover + mm(1.6)}, {rib - cover, cover + mm(1.6)}, {rib - cover, H - cover}, {-rib + cover, H - cover}}, true, false});
    starterSection(out, one, f.beamHeight, -wide / 2, wide / 2, f.cover, [](double x) { return x * z; }, z);
    dimension(out, {-half - mm(4), 0}, {-half - mm(4), h}, centimetres(f.h));
    dimension(out, {-half - mm(10), 0}, {-half - mm(10), H}, centimetres(f.beamHeight));
    dimension(out, {-half, -mm(3)}, {half, -mm(3)}, centimetres(wide), -1);
    dimension(out, {-rib, head + mm(3)}, {rib, head + mm(3)}, centimetres(f.beamWidth));
    write(out, {0, -mm(11)}, "Corte transversal (1:25), assentamento " + centimetres(f.depth) + " cm abaixo do terreno", kSmall, Align::Center);
    double foot = -mm(12);
    Group group{{d.id}, {}, {}};
    for (const auto& p : pieces)
        if (p.owner == Owner::Footing && p.id == d.id && p.part != 1) group.pieces.push_back(p);
    Drawing notes;
    starterNotes(notes, group, d, foot);
    out.add(notes, {-half, 0});
    // Planta, em 1:50, ao lado do corte se a sapata for paralela a Y, e em cima dele se for a X.
    Drawing top;
    constexpr double k = 100;
    top.rectangle(Layer::Concrete, x0 * k, y0 * k, x1 * k, y1 * k);
    const double r = f.beamWidth / 2 * k;
    if (plan.alongX) top.line(Layer::Concrete, {x0 * k, -r}, {x1 * k, -r}), top.line(Layer::Concrete, {x0 * k, r}, {x1 * k, r});
    else top.line(Layer::Concrete, {-r, y0 * k}, {-r, y1 * k}), top.line(Layer::Concrete, {r, y0 * k}, {r, y1 * k});
    pillarsOf(top, m, plan, k, true);
    std::vector<double> marks;
    for (const auto& q : plan.pillars) marks.push_back(plan.alongX ? q.x : q.y);
    if (plan.alongX) chain(top, marks, x0, x1, y0 * k, false, k, -1), dimension(top, {x0 * k - mm(5), y0 * k}, {x0 * k - mm(5), y1 * k}, centimetres(f.b));
    else chain(top, marks, y0, y1, x0 * k, true, k, -1), dimension(top, {x0 * k, y1 * k + mm(4)}, {x1 * k, y1 * k + mm(4)}, centimetres(f.a));
    for (const Piece* p : {main, spread_}) {
        if (!p) continue;
        const bool alongX = p == main ? !plan.alongX : plan.alongX;
        const double u0 = (alongX ? x0 : y0) + f.cover, u1 = (alongX ? x1 : y1) - f.cover, v0 = alongX ? y0 : x0, v1 = alongX ? y1 : x1;
        // O texto da barra curta vai para fora da planta: não cabe nela.
        if (p == main) {
            const double at = v0 + 0.5 * f.beamWidth + 0.15;
            const auto point = [&](double u, double v) { return alongX ? Point{u * k, v * k} : Point{v * k, u * k}; };
            top.line(Layer::Steel, point(u0, at), point(u1, at));
            const Point end = point(u1, at);
            write(top, alongX ? Point{end.x + mm(6), end.y - mm(1)} : Point{end.x, end.y + mm(5)}, spaced(*p), kSmall, Align::Left);
        } else {
            spread(top, alongX, (v0 + 0.14 * (v1 - v0)) * k, u0 * k, u1 * k, p->hook0, p->hook1, v0 * k, v1 * k, spaced(*p), 0.55);
        }
    }
    const Box cut = out.bounds(), own = top.bounds();
    if (plan.alongX) out.add(top, {cut.x0 - own.x0, cut.y1 + mm(12) - own.y0});
    else out.add(top, {cut.x1 + mm(16) - own.x0, cut.y0 - own.y0});
    const Box box = out.bounds();
    write(out, {box.x0, box.y1 + mm(4)}, "Viga de " + centimetres(f.beamWidth) + " × " + centimetres(f.beamHeight) + " ao lado, " + fckText(d.fck) + ", cobrimento " + centimetres(f.cover) +
                                             " cm, tensão no solo até " + plain(f.soil / 1000) + " kPa. Planta em 1:50", kSmall);
    return out;
}

Drawing stairDrawing(const stairs::StairDesign& design, const std::vector<Piece>& pieces, double stock) {
    Drawing out;
    if (!design.errors.empty()) return out;
    // Da esquerda para a direita, com os títulos alinhados em cima.
    double x = 0;
    const auto place = [&](const Drawing& part) {
        const Box box = part.bounds();
        out.add(part, {x - box.x0, -box.y1});
        x += box.width() + mm(14);
    };
    place(stairPlan(design));
    for (std::size_t i = 0; i < design.plan.strips.size(); ++i) place(stairSection(design, i, pieces, stock));
    return out;
}

// ---------------------------------------------------------------- muros, reservatórios e consolos

Drawing workDrawing(const works::WorkDesign& d, const std::vector<Piece>& pieces, double stock) {
    Drawing out;
    if (!d.errors.empty()) return out;
    std::vector<const Piece*> own;  // na ordem das barras do cálculo
    for (const auto& p : pieces)
        if (p.owner == Owner::Work && p.id == d.id) own.push_back(&p);
    if (own.size() != d.bars.size()) own.clear();
    double x = 0;
    const auto place = [&](const Drawing& part) {
        const Box box = part.bounds();
        out.add(part, {x - box.x0, -box.y1});
        x += box.width() + mm(14);
    };
    for (std::size_t i = 0; i < d.views.size(); ++i) {
        const auto& view = d.views[i];
        double low = 1e30, high = -1e30, left = 1e30, right = -1e30;
        for (const auto& line : view.outlines)
            for (const auto& q : line) low = std::min(low, q.y), high = std::max(high, q.y), left = std::min(left, q.x), right = std::max(right, q.x);
        // Acima de 6 m, em 1:50 para caber na folha.
        const double zoom = std::max(right - left, high - low) > 6 ? 1 : kZoom;
        const auto at = [&](const works::Point& q) { return Point{cm(q.x) * zoom, cm(q.y) * zoom}; };
        const auto path = [&](Layer layer, const std::vector<works::Point>& points, bool closed, bool dashed) {
            Path line{layer, {}, closed, dashed};
            for (const auto& q : points) line.points.push_back(at(q));
            return line;
        };
        Drawing part;
        for (const auto& line : view.outlines) part.paths.push_back(path(Layer::Concrete, line, true, false));
        for (const auto& line : view.ground) part.paths.push_back(path(Layer::Axis, line, false, true));
        for (const auto& line : view.water) part.paths.push_back(path(Layer::Dimension, line, false, true));
        for (std::size_t k = 0; k < d.bars.size(); ++k) {
            const auto& bar = d.bars[k];
            const bool main = bar.view == static_cast<int>(i);
            if (!main && bar.also != static_cast<int>(i)) continue;
            const auto& lines = main ? bar.lines : bar.alsoLines;
            for (const auto& line : lines) part.paths.push_back(path(Layer::Steel, line, false, false));
            if (main)
                for (const auto& q : bar.dots) part.circles.push_back({Layer::Steel, at(q), mm(0.4), true});
            if (own.empty()) continue;
            // Chamada com o número, para fora do concreto pelo lado mais perto. As vizinhas saem de alturas diferentes.
            works::Point from;
            bool upright = false;
            double longest = 1e9;
            const double step = 0.22 + 0.11 * static_cast<double>(k % 6);
            if (!lines.empty()) {
                const auto& line = lines.front();
                longest = -1;
                for (std::size_t j = 1; j < line.size(); ++j) {
                    const auto &a = line[j - 1], &b = line[j];
                    const double length = std::hypot(b.x - a.x, b.y - a.y);
                    if (length <= longest) continue;
                    longest = length, upright = std::abs(b.y - a.y) > std::abs(b.x - a.x);
                    from = {a.x + step * (b.x - a.x), a.y + step * (b.y - a.y)};
                }
            } else if (main && !bar.dots.empty()) {
                from = bar.dots[std::min(bar.dots.size() - 1, static_cast<std::size_t>(step * static_cast<double>(bar.dots.size())))];
                upright = std::abs(bar.dots.back().y - bar.dots.front().y) > std::abs(bar.dots.back().x - bar.dots.front().x);
            } else {
                continue;
            }
            const auto solid = [&](const works::Point& p) {
                bool in = false;
                for (const auto& line : view.outlines)
                    for (std::size_t a = 0, b = line.size() - 1; a < line.size(); b = a++)
                        if ((line[a].y > p.y) != (line[b].y > p.y) && p.x < (line[b].x - line[a].x) * (p.y - line[a].y) / (line[b].y - line[a].y) + line[a].x) in = !in;
                return in;
            };
            double way = 0, reach = 1e9;
            for (double s : {1.0, -1.0}) {
                double t = 0.01;
                while (t < 20 && solid(upright ? works::Point{from.x + s * t, from.y} : works::Point{from.x, from.y + s * t})) t += 0.01;
                if (t < reach - 1e-6) reach = t, way = s;
            }
            const double leader = cm(reach) * zoom + mm(1.5) + (longest * zoom < 2 && k % 2 ? mm(2.8) : 0);  // peça pequena: alterna
            const Point tail = at(from), tip = upright ? Point{tail.x + way * leader, tail.y} : Point{tail.x, tail.y + way * leader};
            part.line(Layer::Axis, tail, tip);
            const std::string name = "N" + std::to_string(own[k]->number);
            if (upright) write(part, {tip.x + way * mm(0.8), tip.y - mm(0.9)}, name, kSmall, way > 0 ? Align::Left : Align::Right);
            else write(part, {tip.x, tip.y + (way > 0 ? mm(0.8) : -mm(2.6))}, name, kSmall, Align::Center);
        }
        for (const auto& s : view.sizes) dimension(part, at(s.a), at(s.b), s.text, s.side);
        for (const auto& l : view.labels) write(part, at(l.at), l.text, kSmall, Align::Center);
        const Box box = part.bounds();
        write(part, {box.x0, box.y1 + mm(4)}, view.title + (zoom > 1 ? " (1:25)" : " (1:50)"), kNormal);
        place(part);
    }
    // As barras soltas, em colunas; as retas só no texto.
    Drawing list;
    double y = 0, column = 0, widest = 0;
    write(list, {0, mm(5)}, "Barras (1:50)", kNormal);
    for (std::size_t k = 0; k < own.size(); ++k) {
        const auto& bar = d.bars[k];
        const Piece& p = *own[k];
        // Iguais repetem o número: uma linha só, com a soma.
        int quantity = 0;
        bool shownBefore = false;
        for (std::size_t j = 0; j < own.size(); ++j)
            if (own[j]->number == p.number) quantity += own[j]->quantity, shownBefore = shownBefore || j < k;
        if (shownBefore) continue;
        std::string text = "N" + std::to_string(p.number) + " " + std::to_string(quantity) + " " + phi(p.diameter) +
                           (p.spacing > 0 ? " c/" + centimetres(p.spacing) : std::string()) + " C=" + cutLength(p.length);
        if (p.length > stock + 1e-9) text += " (emendar, traspasse " + centimetres(p.lap) + ")";
        double high = 0, low = 0, wide = 0;
        for (const auto& q : bar.shape) high = std::max(high, q.y), low = std::min(low, q.y), wide = std::max(wide, q.x);
        const bool shown = bar.shape.size() > 2;
        const double tall = shown ? cm(high - low) + mm(5) : 0;
        if (y - tall - mm(12) < -mm(230) && y < 0) y = 0, column += widest + mm(12), widest = 0;
        y -= tall;
        if (shown) {
            std::vector<stairs::Point2> path;
            double left = 1e30;
            for (const auto& q : bar.shape) left = std::min(left, q.x);
            for (const auto& q : bar.shape) path.push_back({(q.x - left) / kZoom, (q.y - low) / kZoom});
            bentAs(list, path, {column + mm(4), y}, bar.shape);
            widest = std::max(widest, cm(wide - left) + mm(8));
        }
        write(list, {column, y - mm(4)}, text, kSmall);
        write(list, {column, y - mm(7.5)}, bar.label, kSmall);
        widest = std::max(widest, mm(1.55) * static_cast<double>(std::max(text.size(), bar.label.size())));
        y -= mm(12);
    }
    if (!own.empty()) place(list);
    return out;
}

std::vector<Sheet> reinforcementSheets(const SheetData& data) {
    std::vector<Sheet> out;
    const auto& m = *data.model;
    if (auto location = locationPlan(data); !location.blocks.empty()) {
        Kind kind(data, m.footings().empty() ? "LOCAÇÃO DOS PILARES" : "LOCAÇÃO DOS PILARES E FUNDAÇÕES");
        kind.scale("Escala 1:" + std::to_string(location.scale) + ". Medidas em cm.",
                   "1 unidade do desenho = " + std::to_string(location.scale / 50) + " cm.");
        for (auto& block : location.blocks) kind.block(std::move(block));
        kind.compose(out);
    }
    {
        Kind kind(data, "ARMAÇÃO DAS VIGAS");
        for (const auto& group : gather(data, Owner::Beam, [&](int id, std::ostream& key) {
                 const auto& d = data.beams->at(id);
                 const auto& p = m.details().at(id).params;
                 key << tenth(d.length) << ' ' << tenth(d.width) << ' ' << tenth(d.height) << ' ' << tenth(d.boxWidth()) << ' '
                     << d.flangeTop << ' ' << tenth(p.cover) << ' ' << p.fck;
                 for (const auto& q : d.positions) key << ' ' << tenth(q.x0) << ' ' << tenth(q.x1);
                 for (const auto& z : d.zones) key << " z" << tenth(z.x0) << ' ' << tenth(z.x1) << ' ' << tenth(z.spacing);
                 for (const auto& h : d.hangings) key << " h" << tenth(h.x) << ' ' << h.count;
                 for (double x : d.supports) key << " s" << tenth(x);
                 for (const auto& s : d.holders) key << " a" << static_cast<int>(s.kind) << ' ' << tenth(s.before) << ' ' << tenth(s.after) << ' ' << tenth(s.height) << ' ' << tenth(s.drop);
                 key << ' ' << tenth(p.drop);
             })) {
            kind.block(beamBlock(data, group, data.beams->at(group.ids.front()), m.details().at(group.ids.front()).params));
            kind.list(group);
        }
        kind.compose(out);
    }
    {
        Kind kind(data, "ARMAÇÃO DOS PILARES");
        for (const auto& group : gather(data, Owner::Column, [&](int id, std::ostream& key) {
                 const auto& d = data.columns->at(id);
                 key << tenth(d.cover) << ' ' << m.details().at(id).params.fck;
                 for (const auto& l : d.lances)
                     key << " l" << tenth(l.z0) << ' ' << tenth(l.b) << ' ' << tenth(l.h) << ' ' << static_cast<int>(l.shape) << ' ' << tenth(l.t) << ' ' << l.barsB << ' ' << l.barsH << ' '
                         << tenth(l.spacing) << ' ' << tenth(l.lap) << ' ' << tenth(l.closeBase) << ' ' << tenth(l.closeTop);
                 key << " f" << d.alignB << d.alignH;
             })) {
            const auto& lances = data.columns->at(group.ids.front()).lances;
            for (std::size_t first = 0; first < lances.size();) {
                std::size_t last = first;
                while (last + 1 < lances.size() && sameLance(lances[first], lances[last + 1])) ++last;
                kind.block(lanceBlock(data, group, first, last));
                first = last + 1;
            }
            for (const auto& t : data.columns->at(group.ids.front()).transitions) {
                Drawing block = transitionDrawing(data.columns->at(group.ids.front()), t);
                const Box box = block.bounds();
                double y = box.y1 + mm(4);
                const auto lines = wrap(group.names, 50);
                for (std::size_t i = lines.size(); i-- > 0; y += mm(5.5)) write(block, {box.x0, y}, lines[i], kTitle);
                kind.block(std::move(block));
            }
            kind.list(group);
        }
        kind.compose(out);
    }
    {
        // Os nós em que a viga termina: é onde as barras precisam caber. Iguais saem uma vez.
        Kind kind(data, "DETALHES DOS NÓS");
        const NodeData nodes{data.model, data.beams, data.columns};
        std::map<std::string, std::pair<Drawing, std::vector<std::string>>> unique;
        std::vector<std::string> order;
        for (const auto& [id, d] : *data.beams) {
            if (!d.ok() || !m.details().count(id)) continue;
            for (std::size_t k = 0; k < d.holders.size(); ++k) {
                const auto& s = d.holders[k];
                if (s.kind == concrete::SupportKind::Point || (s.x > 1e-6 && s.x < d.length - 1e-6)) continue;
                Drawing block = nodeDrawing(nodes, id, k);
                const std::string name = nodeName(nodes, id, k);
                std::ostringstream key;
                for (const auto& p : block.paths)
                    for (const auto& q : p.points) key << std::lround(q.x) << ' ' << std::lround(q.y) << ' ';
                const auto passes = [](const Text& t) { return t.text.starts_with("As barras de cima passam por"); };
                const auto shears = [](const Text& t) { return t.text.starts_with("Cortante no nó"); };
                for (const auto& t : block.texts) {
                    if (t.text.starts_with('N') || t.text.starts_with("Em")) key << t.text;
                    if (passes(t)) key << t.text.find("por cima");
                }
                std::erase_if(block.texts, [&](const Text& t) { return t.text == name; });
                const auto [at, fresh] = unique.try_emplace(key.str());
                if (fresh) {
                    at->second.first = std::move(block), order.push_back(at->first);
                } else {
                    // Num desenho para vários nós, o texto vale para todos: sem o nome da outra viga e
                    // com o maior cortante.
                    const auto force = [](const std::string& text) { return std::atof(text.substr(text.find("): ") + 3).c_str()); };
                    for (auto& kept : at->second.first.texts)
                        for (const auto& t : block.texts) {
                            if (passes(kept) && passes(t) && kept.text != t.text) {
                                const auto from = kept.text.find(" das da "), to = kept.text.find(": descem");
                                kept.text = kept.text.substr(0, from) + " das da outra viga" + (to == std::string::npos ? "." : kept.text.substr(to));
                            }
                            if (shears(kept) && shears(t) && force(t.text) > force(kept.text)) kept.text = t.text;
                        }
                }
                at->second.second.push_back(name);
            }
        }
        for (const auto& key : order) {
            auto& [block, names] = unique.at(key);
            const Box box = block.bounds();
            double y = box.y1 + mm(3);
            const auto lines = wrap(names, 40);
            for (std::size_t i = lines.size(); i-- > 0; y += mm(5.5)) write(block, {box.x0, y}, lines[i], kTitle);
            kind.block(std::move(block));
        }
        kind.compose(out);
    }
    {
        Kind kind(data, "ARMAÇÃO DAS LAJES");
        slabSheets(data, kind);
        kind.compose(out);
    }
    {
        Kind kind(data, std::any_of(m.footings().begin(), m.footings().end(), [](const auto& f) { return f.second.kind != model::FootingKind::Isolated; })
                            ? "ARMAÇÃO DAS FUNDAÇÕES" : "ARMAÇÃO DAS SAPATAS");
        for (const auto& group : gather(data, Owner::Footing, [&](int id, std::ostream& key) {
                 const auto& f = m.footings().at(id);
                 const auto& d = data.footings->at(id);
                 key << tenth(f.a) << ' ' << tenth(f.b) << ' ' << tenth(f.h) << ' ' << tenth(f.depth) << ' ' << tenth(f.cover) << ' '
                     << tenth(d.ap) << ' ' << tenth(d.bp) << ' ' << d.fck << ' ' << f.soil;
                 if (f.sloped) key << " s";
                 if (f.kind == model::FootingKind::Raft) key << " r" << id;  // cada um tem a sua planta
                 if (f.kind == model::FootingKind::Isolated) return;
                 const auto place = foundations::layoutOf(m, f);
                 for (const auto& q : place.outline) key << ' ' << tenth(q[0]) << ' ' << tenth(q[1]);
                 for (const auto& q : place.pillars) key << " p" << tenth(q.x) << ' ' << tenth(q.y) << ' ' << tenth(q.ap) << ' ' << tenth(q.bp);
                 for (const auto& q : place.piles) key << " e" << tenth(q[0]) << ' ' << tenth(q[1]);
                 key << " k" << static_cast<int>(f.kind) << ' ' << tenth(f.beamWidth) << ' ' << tenth(f.beamHeight) << ' ' << tenth(place.distance)
                     << ' ' << place.alongX << place.sign << ' ' << tenth(f.pileDiameter) << ' ' << f.pileLoad;
             })) {
            // A viga da sapata de divisa ou associada tem desenho e lista próprios.
            Group slab = group, girder = group;
            std::erase_if(slab.pieces, [](const Piece& p) { return p.part == 1; });
            std::erase_if(girder.pieces, [](const Piece& p) { return p.part != 1; });
            const auto& d = data.footings->at(group.ids.front());
            if (d.raft) {
                for (auto& block : raftDrawings(m, d, *data.pieces)) kind.block(std::move(block));
            } else if (d.kind == model::FootingKind::Strip) {
                Drawing block = stripDrawing(m, d, slab.pieces);
                const Box box = block.bounds();
                double y = box.y1 + mm(4);
                const auto lines = wrap(group.names, 40);
                for (std::size_t i = lines.size(); i-- > 0; y += mm(5.5)) write(block, {box.x0, y}, lines[i], kTitle);
                kind.block(std::move(block));
            } else {
                kind.block(footingBlock(data, slab));
            }
            kind.list(slab);
            if (girder.pieces.empty() || !d.beam) continue;
            for (auto& name : girder.names) name = "Viga da " + name;
            kind.block(beamBlock(data, girder, *d.beam, d.beamParams));
            kind.list(girder);
        }
        kind.compose(out);
    }
    if (data.stairs) {
        Kind kind(data, "ARMAÇÃO DAS ESCADAS");
        const auto of = [&](int id) {
            return std::find_if(data.stairs->begin(), data.stairs->end(), [id](const auto& d) { return d.id == id; });
        };
        // Escadas iguais em pisos iguais saem num desenho só.
        for (const auto& group : gather(data, Owner::Stair, [&](int id, std::ostream& key) {
                 const auto& d = *of(id);
                 const auto& s = m.stairs().at(id);
                 key << tenth(d.h) << ' ' << d.fck << ' ' << tenth(s.cover) << ' ' << static_cast<int>(s.shape) << ' ' << s.left << ' '
                     << s.direction << ' ' << s.carrier << ' ' << s.ground << ' ' << tenth(s.rise) << ' ' << s.risers1 << ' ' << s.risers2;
                 for (double v : {s.tread, s.start, s.end, s.width1, s.width2, s.landing, s.gap}) key << ' ' << tenth(v);
             })) {
            const auto& d = *of(group.ids.front());
            Drawing block = stairDrawing(d, group.pieces, data.stock);
            double y = block.bounds().y1 + mm(5);
            const double left = block.bounds().x0;
            write(block, {left, y}, fckText(d.fck) + ", cobrimento " + centimetres(m.stairs().at(d.id).cover) + " cm" +
                      (group.ids.size() > 1 ? ", cotas da primeira" : ""), kSmall);
            y += mm(5);
            const auto lines = wrap(group.names, 60);
            for (std::size_t i = lines.size(); i-- > 0; y += mm(5.5)) write(block, {left, y}, lines[i], kTitle);
            kind.block(block);
            kind.list(group);
        }
        kind.compose(out);
    }
    if (data.works) {
        Kind kind(data, "ARMAÇÃO DE MUROS, RESERVATÓRIOS E CONSOLOS");
        const auto of = [&](int id) {
            return std::find_if(data.works->begin(), data.works->end(), [id](const auto& d) { return d.id == id; });
        };
        for (const auto& group : gather(data, Owner::Work, [&](int id, std::ostream& key) {
                 auto work = m.works().at(id);
                 key << static_cast<int>(work.kind()) << ' ' << of(id)->fck << ' ' << tenth(work.cover);
                 for (const auto& field : works::fieldsOf(work))
                     std::visit([&](auto* value) { key << ' ' << *value; }, field.at);
             })) {
            const auto& d = *of(group.ids.front());
            Drawing block = workDrawing(d, group.pieces, data.stock);
            double y = block.bounds().y1 + mm(5);
            const double left = block.bounds().x0;
            write(block, {left, y}, fckText(d.fck) + ", cobrimento " + centimetres(m.works().at(d.id).cover) + " cm", kSmall);
            y += mm(5);
            const auto lines = wrap(group.names, 60);
            for (std::size_t i = lines.size(); i-- > 0; y += mm(5.5)) write(block, {left, y}, lines[i], kTitle);
            kind.block(block);
            kind.list(group);
        }
        kind.compose(out);
    }
    if (data.steel) {
        Kind kind(data, "VIGAS MISTAS");
        kind.scale("Escalas indicadas em cada vista. Medidas em mm; na viga ao comprido e na costura, em cm.", "Desenho ampliado: use as cotas escritas.");
        const auto of = [&](int id) { return std::find_if(data.steel->begin(), data.steel->end(), [id](const auto& d) { return d.elements.front() == id; }); };
        for (const auto& group : gather(data, Owner::Mixed, [&](int id, std::ostream& key) {
                 const auto& c = *of(id)->composite;
                 key << of(id)->section << ' ' << c.studs << ' ' << c.rows << ' ' << tenth(c.spacing) << ' ' << tenth(c.stud) << ' ' << tenth(c.height) << ' ' << tenth(c.span) << ' ' << tenth(c.camber) << ' '
                     << tenth(c.section.tc) << ' ' << tenth(c.section.hf) << ' ' << c.slab.freeLeft << c.slab.freeRight << ' ' << tenth(c.slab.left) << ' ' << tenth(c.slab.right);
             })) {
            const auto& d = *of(group.ids.front());
            Drawing block = compositeDrawing(d);
            double y = block.bounds().y1 + mm(5);
            const double x = block.bounds().x0;
            write(block, {x, y}, d.section + ", " + d.material + "; laje " + fckText(d.composite->section.fck) + (d.composite->wetMoment > 0 ? "; sem escora" : "; escorada até a cura"), kSmall);
            y += mm(5);
            const auto lines = wrap(group.names, 60);
            for (std::size_t i = lines.size(); i-- > 0; y += mm(5.5)) write(block, {x, y}, lines[i], kTitle);
            kind.block(block);
            kind.list(group);
        }
        kind.compose(out);
    }
    if (data.shop && !data.shop->empty()) {
        if (!data.shop->trusses.empty()) {
            Kind kind(data, "FABRICAÇÃO DAS TESOURAS");
            kind.scale("Escalas indicadas em cada vista. Medidas em mm.", "Desenho ampliado: use as cotas escritas.");
            for (const auto& t : data.shop->trusses) kind.block(trussDrawing(t)), kind.block(trussTable(t));
            kind.compose(out);
        }
        Kind kind(data, "LISTA DE CORTES DOS PERFIS");
        kind.scale("Sem escala. Comprimentos em mm.", "");
        for (auto& block : shopTables(*data.shop)) kind.block(std::move(block));
        kind.compose(out);
    }
    if (data.joints && !data.joints->empty()) {
        Kind kind(data, "LIGAÇÕES METÁLICAS");
        kind.scale("Escalas indicadas em cada vista. Medidas em mm.", "Desenho ampliado: use as cotas escritas.");
        // Uma vez só as de peças e medidas iguais.
        std::vector<std::pair<std::string, std::vector<const joints::JointDesign*>>> groups;
        for (const auto& d : *data.joints) {
            if (!d.ok()) continue;
            std::ostringstream key;
            key << static_cast<int>(d.kind);
            for (const auto& p : d.parts) key << '|' << p.name << ' ' << p.quantity;
            for (const auto& v : d.views)
                for (const auto& s : v.sizes) key << '/' << s.text;
            const auto at = std::find_if(groups.begin(), groups.end(), [&](const auto& g) { return g.first == key.str(); });
            if (at == groups.end()) groups.push_back({key.str(), {&d}});
            else at->second.push_back(&d);
        }
        for (const auto& [key, group] : groups) {
            const auto& d = *group.front();
            Drawing block = jointDrawing(d);
            const Box box = block.bounds();
            double low = box.y0 - mm(6);
            for (const auto& p : d.parts) {
                const std::string amount = p.kind == joints::Part::Kind::Weld ? decimal(p.quantity, 2) + " m" : std::to_string(static_cast<int>(std::lround(p.quantity))) + " ×";
                write(block, {box.x0, low}, std::to_string(p.position) + ": " + amount + " " + p.name + (p.kind == joints::Part::Kind::Bolt ? std::string() : ", " + p.material) + ", " + decimal(p.mass, 1) + " kg", kSmall);
                low -= mm(3.6);
            }
            double y = box.y1 + mm(5);
            std::vector<std::string> names;
            for (const auto* other : group) names.push_back(other->name);
            write(block, {box.x0, y}, std::string(joints::kindName(d.kind)) + ": " + d.place + (group.size() > 1 ? " e iguais" : ""), kNormal);
            y += mm(5);
            const auto lines = wrap(names, 60);
            for (std::size_t i = lines.size(); i-- > 0; y += mm(5.5)) write(block, {box.x0, y}, lines[i], kTitle);
            kind.block(block);
        }
        kind.compose(out);
    }
    // A numeração só se sabe com todas prontas.
    for (std::size_t i = 0; i < out.size(); ++i)
        for (auto& text : out[i].drawing.texts)
            if (text.layer == Layer::Frame && text.text == "Folha")
                text.text = "Folha " + std::to_string(i + 1) + "/" + std::to_string(out.size());
    return out;
}
}
