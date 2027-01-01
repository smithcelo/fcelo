#include "core/drawing/ShopSheet.h"

#include "core/drawing/Pen.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace viga::drawing {
using namespace pen;
namespace {
using metal::ShopLine;
using metal::ShopPoint;

std::string whole(double metres) { return std::to_string(std::lround(metres * 1000)); }

struct Column {
    std::string head;
    double width;
    Align align = Align::Center;
};
// Tabela com título, na origem e para baixo. Quebra em mais de uma quando passa de `most` linhas.
std::vector<Drawing> table(const std::string& title, const std::vector<Column>& columns, const std::vector<std::vector<std::string>>& rows, std::size_t most = 60) {
    constexpr double kRow = mm(5);
    double total = 0;
    for (const auto& c : columns) total += c.width;
    std::vector<Drawing> out;
    for (std::size_t from = 0; from < rows.size() || out.empty(); from += most) {
        Drawing d;
        double y = 0;
        write(d, {total / 2, mm(1.5)}, title + (from ? " (cont.)" : ""), kNormal, Align::Center, 0, Layer::Table);
        const auto line = [&](const std::vector<std::string>& cells) {
            double x = 0;
            for (std::size_t c = 0; c < columns.size(); ++c) {
                const auto& column = columns[c];
                const double at = column.align == Align::Left ? x + mm(1.5) : column.align == Align::Right ? x + column.width - mm(1.5) : x + column.width / 2;
                if (c < cells.size()) write(d, {at, y - kRow + mm(1.4)}, cells[c], kSmall, column.align, 0, Layer::Table);
                x += column.width;
            }
            y -= kRow;
            d.line(Layer::Table, {0, y}, {total, y});
        };
        d.line(Layer::Table, {0, 0}, {total, 0});
        std::vector<std::string> heads;
        for (const auto& c : columns) heads.push_back(c.head);
        line(heads);
        for (std::size_t i = from; i < std::min(rows.size(), from + most); ++i) line(rows[i]);
        double x = 0;
        d.line(Layer::Table, {0, 0}, {0, y});
        for (const auto& c : columns) x += c.width, d.line(Layer::Table, {x, 0}, {x, y});
        out.push_back(std::move(d));
        if (rows.empty()) break;
    }
    return out;
}
double wide(const std::vector<std::vector<std::string>>& rows, std::size_t column, double least) {
    double out = least;
    for (const auto& r : rows)
        if (column < r.size()) out = std::max(out, textWidth(r[column], kSmall) + mm(3));
    return out;
}
std::string joined(const std::vector<std::string>& list, const char* between) {
    std::string out;
    for (const auto& s : list) out += (out.empty() ? "" : between) + s;
    return out;
}
std::vector<std::string> folded(const std::string& text, std::size_t most) {
    std::vector<std::string> out{""};
    std::string word;
    std::istringstream in(text);
    while (in >> word) {
        if (!out.back().empty() && out.back().size() + word.size() + 1 > most) out.push_back("");
        out.back() += (out.back().empty() ? "" : " ") + word;
    }
    return out;
}
}

int trussScale(const metal::ShopTruss& t) { return t.span > 16 ? 50 : 25; }

Drawing trussDrawing(const metal::ShopTruss& t) {
    Drawing d;
    const double zoom = 50.0 / trussScale(t);
    const auto at = [&](const ShopPoint& p) { return Point{cm(p.x) * zoom, cm(p.y) * zoom}; };
    // As barras: as duas bordas do perfil e, junto da alma, a espessura dela, escondida quando está atrás do banzo.
    const double ring = mm(2.4);
    for (const bool chord : {false, true})
        for (const auto& l : t.lines) {
            if (l.chord != chord) continue;
            const auto edge = [&](double s) {
                return std::pair{at({l.a.x + l.open.x * s, l.a.y + l.open.y * s}), at({l.b.x + l.open.x * s, l.b.y + l.open.y * s})};
            };
            const auto [a0, b0] = edge(-l.back);
            const auto [a1, b1] = edge(l.front);
            d.paths.push_back({Layer::Concrete, {a0, b0, b1, a1}, true, false});
            const auto [a2, b2] = edge(-l.back + l.sheet);
            d.line(Layer::Stirrup, a2, b2, true);
            // Emendas: um traço que passa das bordas.
            const double length = std::hypot(l.b.x - l.a.x, l.b.y - l.a.y);
            double from = 0;
            auto stops = l.joints;
            stops.push_back(length);
            for (std::size_t i = 0; i < stops.size(); ++i) {
                const auto along = [&](double s, double off) {
                    const double k = s / length;
                    return Point{at({l.a.x + (l.b.x - l.a.x) * k, 0}).x + l.open.x * off, at({0, l.a.y + (l.b.y - l.a.y) * k}).y + l.open.y * off};
                };
                if (i + 1 < stops.size()) {
                    const double back = cm(l.back) * zoom + mm(2.5), front = cm(l.front) * zoom + mm(1.5);
                    d.line(Layer::Steel, along(stops[i], -back), along(stops[i], front));
                    write(d, along(stops[i], -back - mm(l.open.y > 0 ? 2.8 : 0.8)), "emenda", kSmall, Align::Center, 0, Layer::Steel);
                }
                if (l.joints.empty()) break;
                write(d, along((from + stops[i]) / 2, -cm(l.back) * zoom - mm(l.open.y > 0 ? 6.4 : 4.4)), whole(stops[i] - from), kSmall, Align::Center, 0, Layer::Dimension);
                from = stops[i];
            }
        }
    // Número da posição, num círculo sobre a barra; no banzo, para fora dele.
    for (const auto& l : t.lines) {
        const Point a = at(l.a), b = at(l.b);
        Point c{a.x + (b.x - a.x) * 0.5, a.y + (b.y - a.y) * 0.5};
        if (l.chord) {
            c = {a.x + (b.x - a.x) * 0.42, a.y + (b.y - a.y) * 0.42};
            const double off = cm(l.back) * zoom + ring + mm(1.2);
            d.line(Layer::Dimension, c, {c.x - l.open.x * off, c.y - l.open.y * off});
            c = {c.x - l.open.x * (off + ring), c.y - l.open.y * (off + ring)};
        }
        // Fundo limpo não existe no DXF: o círculo vai ao lado da barra quando ela é mais fina que ele.
        if (!l.chord) {
            const double off = cm(l.front) * zoom + ring + mm(0.6);
            c = {c.x + l.open.x * off, c.y + l.open.y * off};
        }
        d.circles.push_back({Layer::Text, c, ring, false});
        write(d, {c.x, c.y - kSmall / 2}, t.pieces[static_cast<std::size_t>(l.piece)].mark, kSmall, Align::Center);
    }
    // Ligações, no nó.
    double low = 0, high = 0;
    for (const auto& n : t.nodes) low = std::min(low, at(n.at).y), high = std::max(high, at(n.at).y);
    std::map<long, std::pair<double, double>> columns;  // menor e maior altura em cada x
    for (const auto& n : t.nodes) {
        const Point c = at(n.at);
        const auto [it, fresh] = columns.emplace(std::lround(n.at.x * 1000), std::pair{c.y, c.y});
        it->second.first = std::min(it->second.first, c.y), it->second.second = std::max(it->second.second, c.y);
    }
    for (const auto& n : t.nodes) {
        const Point c = at(n.at);
        d.circles.push_back({Layer::Axis, c, mm(0.5), true});
        if (n.links.empty()) continue;
        const bool upper = c.y > (columns.at(std::lround(n.at.x * 1000)).first + columns.at(std::lround(n.at.x * 1000)).second) / 2;
        double y = upper ? c.y + mm(9.5) : c.y - mm(11.5);
        for (const auto& name : n.links) write(d, {c.x, y}, name, kSmall, Align::Center, 0, Layer::Axis), y += upper ? mm(3) : -mm(3);
    }
    // Cotas: de nó a nó embaixo, o vão, e as alturas nos lados e no meio.
    const auto lower = [&] {
        std::vector<double> xs;
        for (const auto& [x, span] : columns) xs.push_back(x / 1000.0);
        return xs;
    }();
    std::size_t most = 0;
    for (const auto& n : t.nodes) most = std::max(most, n.links.size());
    const double row = low - mm(14) - mm(3) * static_cast<double>(most);
    for (std::size_t i = 0; i + 1 < lower.size(); ++i) dimension(d, {cm(lower[i]) * zoom, row}, {cm(lower[i + 1]) * zoom, row}, whole(lower[i + 1] - lower[i]));
    if (lower.size() > 2) dimension(d, {cm(lower.front()) * zoom, row - mm(6)}, {cm(lower.back()) * zoom, row - mm(6)}, whole(lower.back() - lower.front()));
    const auto rise = [&](std::size_t i, double x, double side) {
        const auto [a, b] = columns.at(std::lround(lower[i] * 1000));
        if (b - a > mm(3)) dimension(d, {x, a}, {x, b}, whole((b - a) / zoom / 100), side);
    };
    if (!lower.empty()) {
        rise(0, cm(lower.front()) * zoom - mm(9), 1);
        rise(lower.size() - 1, cm(lower.back()) * zoom + mm(9), -1);
        if (lower.size() > 3 && lower.size() % 2) {
            const auto [a0, b0] = columns.at(std::lround(lower.front() * 1000));
            const auto [a1, b1] = columns.at(std::lround(lower[lower.size() / 2] * 1000));
            if (std::abs((b1 - a1) - (b0 - a0)) > mm(0.5)) rise(lower.size() / 2, cm(lower[lower.size() / 2]) * zoom - mm(4), 1);
        }
    }
    // Título.
    const Box box = d.bounds();
    double y = box.y1 + mm(5);
    write(d, {box.x0, y}, "Escala 1:" + std::to_string(trussScale(t)) + ", em mm. Barras vistas de lado; ligações da tesoura em " + t.places.front() + ". Massa de uma: " + decimal(t.mass, 1) + " kg, sem as chapas.", kSmall);
    y += mm(4);
    auto places = folded(joined(t.places, "; "), 110);
    for (std::size_t i = places.size(); i-- > 0; y += mm(4)) write(d, {box.x0, y}, places[i], kSmall);
    write(d, {box.x0, y + mm(1.5)}, t.mark + " (" + std::to_string(t.count) + "×)", kTitle);
    return d;
}

Drawing trussTable(const metal::ShopTruss& t) {
    std::vector<std::vector<std::string>> rows;
    double mass = 0;
    for (const auto& p : t.pieces) {
        std::string cut = p.ends;
        if (!p.segments.empty()) {
            std::vector<std::string> parts;
            for (int s : p.segments) parts.push_back(std::to_string(s));
            cut += (cut.empty() ? "" : "; ") + joined(parts, " + ");
        }
        rows.push_back({p.mark, p.profile, std::to_string(p.length), std::to_string(p.each), std::to_string(p.total), decimal(p.mass, 2), decimal(p.mass * p.total, 1), cut});
        mass += p.mass * p.total;
    }
    rows.push_back({"", "Total", "", "", "", "", decimal(mass, 1), ""});
    Drawing d = table(t.mark + ": POSIÇÕES", {{"Pos.", mm(11)}, {"Perfil", wide(rows, 1, mm(40)), Align::Left}, {"C (mm)", mm(15)}, {"Por tesoura", mm(19)}, {"Total", mm(12)}, {"kg/peça", mm(15)}, {"kg", mm(16)}, {"Pontas e emendas", wide(rows, 7, mm(30)), Align::Left}}, rows, 400).front();
    const Box box = d.bounds();
    write(d, {0, box.y0 - mm(4)}, "Cortes no esquadro, a não ser onde a tabela diz. Aço: " + t.pieces.front().material + ".", kSmall, Align::Left, 0, Layer::Table);
    write(d, {0, box.y0 - mm(8)}, "As barras chegam ao banzo um pouco afastadas do nó: a medida está no desenho da ligação.", kSmall, Align::Left, 0, Layer::Table);
    return d;
}

std::vector<Drawing> shopTables(const metal::Shop& shop) {
    std::vector<Drawing> out;
    const auto add = [&](std::vector<Drawing> list) {
        for (auto& d : list) out.push_back(std::move(d));
    };
    if (!shop.loose.empty()) {
        std::vector<std::vector<std::string>> rows;
        double mass = 0;
        for (const auto& p : shop.loose) {
            const std::string kind = p.mark.substr(0, 2) == "TE" ? "terça" : p.mark.substr(0, 2) == "MF" ? "mão-francesa" : p.mark.substr(0, 2) == "CV" ? "contraventamento" : p.mark.substr(0, 2) == "LO" ? "longarina" : p.mark.substr(0, 2) == "CR" ? "corrente" : p.mark.substr(0, 2) == "ES" ? "escora" : "barra";
            rows.push_back({p.mark, kind, p.profile, std::to_string(p.length), std::to_string(p.total), decimal(p.mass, 2), decimal(p.mass * p.total, 1)});
            mass += p.mass * p.total;
        }
        rows.push_back({"", "", "Total", "", "", "", decimal(mass, 1)});
        add(table("PEÇAS SOLTAS", {{"Marca", mm(13)}, {"Peça", mm(30), Align::Left}, {"Perfil", wide(rows, 2, mm(40)), Align::Left}, {"C (mm)", mm(15)}, {"Quant.", mm(14)}, {"kg/peça", mm(15)}, {"kg", mm(16)}}, rows));
    }
    if (!shop.cuts.empty()) {
        std::vector<std::vector<std::string>> rows;
        double net = 0, bought = 0;
        for (const auto& c : shop.cuts) {
            rows.push_back({c.profile, decimal(c.stock / 1000.0, 2), std::to_string(c.plan.bars), decimal(c.net, 1), decimal(c.bought, 1), decimal(c.bought > 0 ? 100 * (1 - c.net / c.bought) : 0, 1)});
            net += c.net, bought += c.bought;
        }
        rows.push_back({"Total", "", "", decimal(net, 1), decimal(bought, 1), decimal(bought > 0 ? 100 * (1 - net / bought) : 0, 1)});
        add(table("PERFIS A COMPRAR", {{"Perfil", wide(rows, 0, mm(40)), Align::Left}, {"Barra (m)", mm(16)}, {"Barras", mm(14)}, {"kg na obra", mm(18)}, {"kg comprados", mm(22)}, {"Sobra (%)", mm(16)}}, rows));
        rows.clear();
        for (const auto& c : shop.cuts)
            for (const auto& p : c.plan.patterns) {
                std::vector<std::string> cuts;
                for (const auto& cut : p.cuts) cuts.push_back((cut.quantity > 1 ? std::to_string(cut.quantity) + " × " : "") + std::to_string(cut.length));
                rows.push_back({c.profile, std::to_string(p.times), joined(cuts, " + "), std::to_string(p.left)});
            }
        add(table("PLANO DE CORTE", {{"Perfil", wide(rows, 0, mm(40)), Align::Left}, {"Barras", mm(14)}, {"Em cada barra (mm)", wide(rows, 2, mm(50)), Align::Left}, {"Sobra (mm)", mm(18)}}, rows));
    }
    if (!out.empty()) {
        Drawing d;
        double y = 0;
        auto notes = shop.notes;
        notes.push_back("Plano de corte com " + std::to_string(metal::kSaw) + " mm perdidos em cada corte.");
        write(d, {0, y}, "OBSERVAÇÕES", kNormal, Align::Left, 0, Layer::Table);
        for (std::size_t i = 0; i < notes.size(); ++i) {
            const auto lines = folded(std::to_string(i + 1) + ". " + notes[i], 90);
            for (const auto& l : lines) y -= mm(4), write(d, {0, y}, l, kSmall, Align::Left, 0, Layer::Table);
        }
        out.push_back(std::move(d));
    }
    return out;
}
}
