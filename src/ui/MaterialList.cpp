#include "ui/MaterialList.h"

#include "BuildInfo.h"
#include "core/concrete/Formulas.h"
#include "core/export/Xlsx.h"
#include "ui/Report.h"
#include "ui/ResultsText.h"

#include <QDate>
#include <QFileInfo>
#include <QSaveFile>
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <set>

namespace viga::ui {
namespace {
using concrete::Bill;
using concrete::BillItem;
using concrete::BillKind;
using concrete::BillPart;

QString decimal(double v, int places) {
    QString text = QString::number(std::abs(v), 'f', places).replace('.', ',');
    const int whole = places ? static_cast<int>(text.indexOf(',')) : static_cast<int>(text.size());
    for (int i = whole - 3; i > 0; i -= 3) text.insert(i, '.');
    return (v < 0 && text.count('0') + text.count(',') + text.count('.') < text.size() ? "−" : "") + text;
}
std::string utf(const QString& s) { return s.toStdString(); }
QString length(int cm) { return decimal(cm / 100.0, 2) + " m"; }

// Linhas da lista detalhada: elemento, material, classe e, se a classe se divide, cada item dela.
struct Node {
    int level = 0;
    QString label;
    const BillItem* item = nullptr;    // folha
    std::vector<int> below;            // índices das linhas filhas
    std::vector<const BillItem*> all;  // tudo o que há dentro
};
std::vector<Node> tree(const Bill& bill) {
    std::vector<Node> out;
    const auto add = [&](int parent, int level, const QString& label) {
        out.push_back({level, label, nullptr, {}, {}});
        const int at = static_cast<int>(out.size()) - 1;
        if (parent >= 0) out[static_cast<std::size_t>(parent)].below.push_back(at);
        return at;
    };
    for (std::size_t i = 0; i < bill.items.size();) {
        const auto part = bill.items[i].part;
        const int top = add(-1, 0, concrete::billPartName(part));
        while (i < bill.items.size() && bill.items[i].part == part) {
            const auto kind = bill.items[i].kind;
            const int material = add(top, 1, concrete::billKindName(kind));
            if (kind == BillKind::Form) {  // uma linha só: não há o que abrir
                out[static_cast<std::size_t>(material)].item = &bill.items[i++];
                continue;
            }
            while (i < bill.items.size() && bill.items[i].part == part && bill.items[i].kind == kind) {
                const std::string grade = bill.items[i].grade;
                std::size_t end = i;
                while (end < bill.items.size() && bill.items[end].part == part && bill.items[end].kind == kind && bill.items[end].grade == grade) ++end;
                const bool single = end == i + 1 && bill.items[i].name == grade;
                const int group = add(material, 2, QString::fromStdString(grade));
                if (single) out[static_cast<std::size_t>(group)].item = &bill.items[i];
                else
                    for (std::size_t k = i; k < end; ++k) out[static_cast<std::size_t>(add(group, 3, QString::fromStdString(bill.items[k].name)))].item = &bill.items[k];
                i = end;
            }
        }
    }
    for (std::size_t k = out.size(); k-- > 0;) {
        auto& node = out[k];
        if (node.item) node.all = {node.item};
        for (int child : node.below) node.all.insert(node.all.end(), out[static_cast<std::size_t>(child)].all.begin(), out[static_cast<std::size_t>(child)].all.end());
    }
    return out;
}

double sum(const std::vector<const BillItem*>& items, const std::function<double(const BillItem&)>& of) {
    double out = 0;
    for (const auto* i : items) out += of(*i);
    return out;
}
double costOf(const std::vector<const BillItem*>& items) {
    return sum(items, [](const BillItem& i) { return i.cost().value_or(0); });
}
bool lacking(const std::vector<const BillItem*>& items) {
    return std::any_of(items.begin(), items.end(), [](const BillItem* i) { return !i->price; });
}
// Quantidade de um grupo na unidade em que ele se soma; aço sempre em kg. Vazia se não dá para somar.
struct Amount {
    double value = 0;
    std::string unit;
};
Amount amountOf(const std::vector<const BillItem*>& items) {
    if (items.empty()) return {};
    const bool steel = std::all_of(items.begin(), items.end(), [](const BillItem* i) { return i->kind == BillKind::Steel; });
    if (steel) return {sum(items, [](const BillItem& i) { return i.mass; }), "kg"};
    for (const auto* i : items)
        if (i->unit != items.front()->unit || i->kind != items.front()->kind) return {};
    return {sum(items, [](const BillItem& i) { return i.quantity; }), items.front()->unit};
}
std::vector<const BillItem*> pick(const Bill& bill, const std::function<bool(const BillItem&)>& want) {
    std::vector<const BillItem*> out;
    for (const auto& i : bill.items)
        if (want(i)) out.push_back(&i);
    return out;
}
// Classes de um material, na ordem da lista.
std::vector<std::string> gradesOf(const Bill& bill, BillKind kind) {
    std::vector<std::string> out;
    for (const auto& i : bill.items)
        if (i.kind == kind && !std::count(out.begin(), out.end(), i.grade)) out.push_back(i.grade);
    std::sort(out.begin(), out.end());
    return out;
}
constexpr BillKind kKinds[] = {BillKind::Concrete, BillKind::Steel, BillKind::Masonry, BillKind::Form, BillKind::Other};
constexpr BillPart kParts[] = {BillPart::Slabs, BillPart::Beams, BillPart::Columns, BillPart::Foundations, BillPart::Stairs, BillPart::Walls};

// O que a lista não cobre, para ninguém confundir o total com o da obra inteira.
QStringList warnings(const Document& doc, const Bill& bill) {
    const auto& m = doc.model();
    const auto t = doc.takeoff();
    QStringList out, missing;
    for (const auto* list : {&t.failing, &t.pending})
        for (int id : *list) missing << QString::fromStdString(m.elementNames(m.details().at(id).elements));
    for (int id : t.slabsFailing) missing << QString("L%1").arg(id);
    for (int id : t.footingsFailing) missing << QString::fromStdString(foundations::nameOf(m.footings().at(id)));
    for (int id : t.stairsFailing) missing << QString("ESC%1").arg(id);
    if (!missing.isEmpty()) out << "Falta o aço das peças que não atendem ou não foram calculadas: " + missing.join("; ") + ".";
    if (t.undetailedBeams + t.columns)
        out << QString("Falta o aço de %1 barra(s) sem detalhamento: aperte F6 para detalhar todas.").arg(t.undetailedBeams + t.columns);
    if (t.incomplete) out << QString("%1 barra(s) sem material ou seção ficaram de fora.").arg(t.incomplete);
    if (bill.unknownWalls)
        out << QString("%1 parede(s) lançada(s) antes da versão 0.40 ficaram de fora, porque o tipo delas não foi gravado: aplique-as de novo em "
                       "Analisar > Paredes sobre vigas.").arg(bill.unknownWalls);
    return out;
}
const char* const kBasis =
    "Quantidades do quantitativo do SIGMA. Concreto: vigas e pilares de eixo a eixo, e lajes até o eixo das vigas, sem descontar onde se cruzam. Aço: barras "
    "inteiras, com as sobras do corte, divididas entre os elementos na proporção da massa (por isso há frações de barra em cada um). Fôrma: área de contato, sem reaproveitamento; nas vigas, fundo e duas "
    "laterais inteiras. Não entram mão de obra, escavação, lastro, impermeabilização, revestimento nem acabamento.";
}

Bill materialBill(const Document& doc) {
    const auto t = doc.takeoff();
    return concrete::billOf(doc.model(), t, doc.cutting(t), doc.purchase(), doc.slabDesigns(), doc.footingDesigns(), doc.stairDesigns());
}

std::string materialsXlsx(const Document& doc) {
    using namespace xlsx;
    const Bill bill = materialBill(doc);
    const auto nodes = tree(bill);
    const std::string stock = utf(decimal(bill.stock, bill.stock == std::floor(bill.stock) ? 0 : 1));

    // Preços: um por item que se compra. As outras abas buscam daqui.
    Sheet prices{"Preços", {66, 12, 16}, {}, 3};
    prices.rows.push_back({{words("Preços", Look::Title)}});
    prices.rows.push_back({{words("Mude os preços nas células amarelas: o resto da planilha se atualiza.", Look::Note)}});
    prices.rows.push_back({{words("Item", Look::Head), words("Unidade", Look::Head), Cell{"Preço", {}, {}, Look::Head, Format::Money}}});
    std::map<std::string, int> priceRow;
    const auto keyOf = [](const BillItem& i) { return i.diameter > 0 ? i.name + " " + i.grade : i.name; };
    for (const BillKind kind : kKinds)
        for (const auto& i : bill.items) {
            if (i.kind != kind || priceRow.count(keyOf(i))) continue;
            Cell cell = words({}, Look::Input);
            cell.format = Format::Money, cell.number = i.price;
            prices.rows.push_back({{words(keyOf(i)), words("R$/" + i.unit), cell}});
            priceRow[keyOf(i)] = static_cast<int>(prices.rows.size());
        }
    const std::string priceList = "'Preços'!$C$4:$C$" + std::to_string(std::max<std::size_t>(4, prices.rows.size()));

    // Detalhe: cada elemento, aberto até a bitola.
    Sheet detail{"Detalhe", {64, 14, 8, 15, 18, 16, 14, 18}, {}, 3};
    detail.rows.push_back({{words("Detalhe por elemento", Look::Title)}});
    detail.rows.push_back({{words("Clique nos sinais de + à esquerda (ou em 1, 2, 3 e 4 no alto) para abrir cada grupo.", Look::Note)}});
    const auto head = [](const char* text) { return Cell{text, {}, {}, Look::Head, Format::Money}; };
    detail.rows.push_back({{words("Item", Look::Head), head("Quantidade"), words("Un.", Look::Head), head("Preço"), head("Custo"), head("Comprimento (m)"),
                            head(("Barras de " + stock + " m").c_str()), head("Massa sem perda (kg)")}});
    const int first = static_cast<int>(detail.rows.size()) + 1;
    for (std::size_t k = 0; k < nodes.size(); ++k) {
        const Node& n = nodes[k];
        const int row = first + static_cast<int>(k);
        const Look look = n.level == 0 ? Look::Total : n.level == 1 ? Look::Group : n.level == 2 && !n.item ? Look::Sub : Look::Plain;
        const auto childSum = [&](int column) {
            std::string out;
            for (int child : n.below) out += (out.empty() ? "" : "+") + address(first + child, column);
            return out;
        };
        const Amount amount = n.item ? Amount{n.item->quantity, n.item->unit} : n.level == 0 ? Amount{} : amountOf(n.all);
        Row line;
        line.level = n.level, line.closed = n.level >= 2;
        line.cells.push_back(words(utf(n.label), look, n.level));
        const auto blank = [&] { return words({}, look); };
        // Treliças e conectores se compram por metro ou unidade: o grupo soma kg, e a conta não sai das linhas de baixo.
        const bool plainSum = std::all_of(n.below.begin(), n.below.end(), [&](int child) {
            const auto& c = nodes[static_cast<std::size_t>(child)];
            return !c.item || c.item->unit == amount.unit;
        });
        line.cells.push_back(amount.unit.empty()     ? blank()
                             : n.item || !plainSum   ? value(amount.value, Format::Two, look)
                                                     : calc(childSum(2), amount.value, Format::Two, look));
        line.cells.push_back(words(amount.unit, look));
        line.cells.push_back(n.item ? calc("'Preços'!$C$" + std::to_string(priceRow.at(keyOf(*n.item))), n.item->price.value_or(0), Format::Money, look) : blank());
        line.cells.push_back(n.item ? calc(address(row, 2) + "*" + address(row, 4), n.item->cost().value_or(0), Format::Money, look)
                                    : calc(childSum(5), costOf(n.all), Format::Money, look));
        const bool steel = n.level > 0 && std::all_of(n.all.begin(), n.all.end(), [](const BillItem* i) { return i->kind == BillKind::Steel; });
        if (steel) {
            const double metres = sum(n.all, [](const BillItem& i) { return i.length; }), bars = sum(n.all, [](const BillItem& i) { return i.bars; });
            line.cells.push_back(metres > 0 ? value(metres, Format::One, look) : blank());
            line.cells.push_back(bars > 0 ? value(bars, Format::One, look) : blank());
            line.cells.push_back(value(sum(n.all, [](const BillItem& i) { return i.net; }), Format::One, look));
        } else {
            for (int i = 0; i < 3; ++i) line.cells.push_back(blank());
        }
        detail.rows.push_back(std::move(line));
    }

    // Resumo: o total, por elemento e por material.
    Sheet brief{"Resumo", {62, 15, 15, 15, 15, 20, 10}, {}, 0};
    brief.rows.push_back({{words("Lista de materiais e custos", Look::Title)}});
    const QString project = doc.filePath().isEmpty() ? QString("Projeto sem nome") : QFileInfo(doc.filePath()).completeBaseName();
    brief.rows.push_back({{words(utf(project + " · " + QDate::currentDate().toString("dd/MM/yyyy") + " · SIGMA " + QString::fromUtf8(build::kVersion)), Look::Note)}});
    const auto refs = [&](const std::function<bool(const Node&)>& want, int column) {
        std::string out;
        for (std::size_t k = 0; k < nodes.size(); ++k)
            if (want(nodes[k])) out += (out.empty() ? "" : "+") + std::string("Detalhe!") + address(first + static_cast<int>(k), column);
        return out;
    };
    const auto topLine = [](const Node& n) { return n.level == 0; };
    Row total;
    total.cells = {words("CUSTO TOTAL DA OBRA", Look::Total)};
    for (int i = 0; i < 4; ++i) total.cells.push_back(words({}, Look::Total));
    const std::string all = refs(topLine, 5);
    total.cells.push_back(all.empty() ? value(0, Format::Money, Look::Total) : calc(all, bill.total, Format::Money, Look::Total));
    total.cells.push_back(words({}, Look::Total));
    brief.rows.push_back({});
    brief.rows.push_back(total);
    const std::string totalCell = "$F$4";
    Cell warn = words(bill.unpriced ? "Faltam " + std::to_string(bill.unpriced) + " preço(s) na aba Preços: o total está sem eles." : "", Look::Warning);
    warn.formula = "IF(COUNTBLANK(" + priceList + ")>0,\"Faltam \"&COUNTBLANK(" + priceList + ")&\" preço(s) na aba Preços: o total está sem eles.\",\"\")";
    if (!bill.items.empty()) {
        Row line;
        line.wide = true, line.cells = {warn};
        brief.rows.push_back(std::move(line));
    }
    const auto shareOf = [&](double cost, int row, Look look) {
        Cell c = calc("IF(" + totalCell + ">0,100*" + address(row, 6) + "/" + totalCell + ",0)", bill.total > 0 ? 100 * cost / bill.total : 0, Format::One, look);
        return c;
    };
    brief.rows.push_back({});
    brief.rows.push_back({{words("Por elemento", Look::Head), head("Concreto (m³)"), head("Aço (kg)"), head("Fôrma (m²)"), head("Alvenaria (m²)"), head("Custo"), head("%")}});
    for (const BillPart part : kParts) {
        const auto own = pick(bill, [&](const BillItem& i) { return i.part == part; });
        if (own.empty()) continue;
        const int row = static_cast<int>(brief.rows.size()) + 1;
        Row line;
        line.cells.push_back(words(concrete::billPartName(part), Look::Sub));
        for (const BillKind kind : {BillKind::Concrete, BillKind::Steel, BillKind::Form, BillKind::Masonry}) {
            const auto some = pick(bill, [&](const BillItem& i) { return i.part == part && i.kind == kind; });
            line.cells.push_back(some.empty() ? words({}) : value(amountOf(some).value, kind == BillKind::Concrete ? Format::Two : Format::One));
        }
        const QString label = concrete::billPartName(part);
        line.cells.push_back(calc(refs([&](const Node& n) { return n.level == 0 && n.label == label; }, 5), costOf(own), Format::Money, Look::Sub));
        line.cells.push_back(shareOf(costOf(own), row, Look::Plain));
        brief.rows.push_back(std::move(line));
    }
    brief.rows.push_back({});
    brief.rows.push_back({{words("Por material", Look::Head), head("Quantidade"), words("Un.", Look::Head), words({}, Look::Head), words({}, Look::Head), head("Custo"), head("%")}});
    // Só as linhas de baixo somam: as folhas da classe, em qualquer elemento.
    const auto leaves = [&](BillKind kind, const std::string& grade) {
        return refs([&](const Node& n) { return n.item && n.item->kind == kind && (grade.empty() || n.item->grade == grade); }, 5);
    };
    for (const BillKind kind : kKinds) {
        const auto own = pick(bill, [&](const BillItem& i) { return i.kind == kind; });
        if (own.empty()) continue;
        const auto line = [&](const std::string& label, const std::vector<const BillItem*>& some, const std::string& grade, Look look, int indent) {
            const int row = static_cast<int>(brief.rows.size()) + 1;
            const Amount amount = amountOf(some);
            Row out;
            out.level = 0;
            out.cells = {words(label, look, indent), amount.unit.empty() ? words({}, look) : value(amount.value, Format::Two, look), words(amount.unit, look),
                         words({}, look), words({}, look), calc(leaves(kind, grade), costOf(some), Format::Money, look), shareOf(costOf(some), row, look)};
            brief.rows.push_back(std::move(out));
        };
        line(concrete::billKindName(kind), own, {}, Look::Group, 0);
        const auto grades = gradesOf(bill, kind);
        if (kind == BillKind::Form) continue;
        for (const auto& grade : grades) line(grade, pick(bill, [&](const BillItem& i) { return i.kind == kind && i.grade == grade; }), grade, Look::Plain, 1);
    }
    brief.rows.push_back({});
    const auto across = [&](Cell cell) {
        Row out;
        out.wide = true, out.cells = {std::move(cell)};
        brief.rows.push_back(std::move(out));
    };
    for (const auto& text : warnings(doc, bill)) across(words(utf(text), Look::Warning));
    across(words(kBasis, Look::Note));

    // Aço: categoria, bitola e, em cada uma, os comprimentos.
    Sheet steel{"Aço", {30, 14, 18, 16, 18, 20, 15, 18}, {}, 3};
    steel.rows.push_back({{words("Aço por bitola e comprimento", Look::Title)}});
    steel.rows.push_back({{words("Clique no + de cada bitola para ver as barras por comprimento de corte.", Look::Note)}});
    steel.rows.push_back({{words("Aço", Look::Head), head("Peças"), head("Comprimento (m)"), head("Massa (kg)"), head(("Barras de " + stock + " m").c_str()), head("Massa a comprar (kg)"),
                           head("Preço/kg"), head("Custo")}});
    std::set<int> categories;
    for (const auto& l : bill.lengths) categories.insert(l.steel);
    for (const int category : categories) {
        const std::size_t at = steel.rows.size();
        steel.rows.emplace_back();
        std::array<std::string, 7> refsOf;
        std::array<double, 7> sums{};
        std::vector<double> diameters;
        for (const auto& l : bill.lengths)
            if (l.steel == category && (diameters.empty() || std::abs(diameters.back() - l.diameter) > 1e-6)) diameters.push_back(l.diameter);
        for (const double phi : diameters) {
            const auto own = pick(bill, [&](const BillItem& i) { return i.steel == category && std::abs(i.diameter - phi) < 1e-6; });
            if (own.empty()) continue;
            const int row = static_cast<int>(steel.rows.size()) + 1;
            int count = 0, bars = 0;
            for (const auto& l : bill.lengths)
                if (l.steel == category && std::abs(l.diameter - phi) < 1e-6) count += l.quantity;
            for (const auto& b : bill.bought)
                if (b.steel == category && std::abs(b.diameter - phi) < 1e-6) bars = b.bars;
            const double metres = sum(own, [](const BillItem& i) { return i.length; }), net = sum(own, [](const BillItem& i) { return i.net; }),
                         buy = sum(own, [](const BillItem& i) { return i.quantity; });
            Row line;
            line.level = 1;
            line.cells = {words(own.front()->name, Look::Group, 1), value(count, Format::Integer, Look::Group), value(metres, Format::One, Look::Group), value(net, Format::One, Look::Group),
                          value(bars, Format::Integer, Look::Group), value(buy, Format::One, Look::Group),
                          calc("'Preços'!$C$" + std::to_string(priceRow.at(keyOf(*own.front()))), own.front()->price.value_or(0), Format::Money, Look::Group),
                          calc(address(row, 6) + "*" + address(row, 7), costOf(own), Format::Money, Look::Group)};
            steel.rows.push_back(std::move(line));
            const std::array<double, 7> values{static_cast<double>(count), metres, net, static_cast<double>(bars), buy, 0, costOf(own)};
            for (std::size_t c = 0; c < 7; ++c) refsOf[c] += (refsOf[c].empty() ? "" : "+") + address(row, static_cast<int>(c) + 2), sums[c] += values[c];
            for (const auto& l : bill.lengths) {
                if (l.steel != category || std::abs(l.diameter - phi) > 1e-6) continue;
                Row one;
                one.level = 2, one.closed = true;
                one.cells = {words(utf(length(l.length)), Look::Plain, 2), value(l.quantity, Format::Integer), value(l.quantity * l.length / 100.0, Format::One), value(l.mass, Format::One),
                             words({}), words({}), words({}), words({})};
                steel.rows.push_back(std::move(one));
            }
        }
        Row& line = steel.rows[at];
        line.cells = {words("CA-" + std::to_string(category / 10), Look::Total)};
        for (std::size_t c = 0; c < 7; ++c)
            line.cells.push_back(c == 5 ? words({}, Look::Total)
                                        : calc(refsOf[c], sums[c], c == 6 ? Format::Money : c == 0 || c == 3 ? Format::Integer : Format::One, Look::Total));
    }
    std::vector<Sheet> sheets{brief, detail};
    if (!categories.empty()) sheets.push_back(steel);
    sheets.push_back(prices);
    return xlsx::build(sheets, "Lista de materiais e custos");
}

QString materialsHtml(const Document& doc) {
    const Bill bill = materialBill(doc);
    const auto cell = [](const QString& text, bool right, const QString& style = {}) {
        return QString("<td align='%1' style='%2'>%3</td>").arg(right ? "right" : "left", style, text);
    };
    const auto row = [&](const QStringList& cells, const QString& style = {}, int indent = 0) {
        QString out = "<tr>";
        for (int i = 0; i < cells.size(); ++i) {
            const bool unit = i > 0 && !cells[i].isEmpty() && !cells[i].at(0).isDigit() && !cells[i].startsWith("R$") && cells[i] != QString("—") && cells[i].size() <= 3;
            out += cell((i ? QString() : QString("&nbsp;").repeated(4 * indent)) + cells[i], i > 0 && !unit, style);
        }
        return out + "</tr>";
    };
    const auto open = [&](const QStringList& heads) {
        QString out = "<table width='100%' border='0' cellspacing='0' cellpadding='3'><tr>";
        for (int i = 0; i < heads.size(); ++i)
            out += QString("<th align='%1' style='background-color:#3c5573;color:#ffffff'>%2</th>").arg(i && heads[i] != "Un." ? "right" : "left", heads[i]);
        return out + "</tr>";
    };
    const auto cost = [](const std::vector<const BillItem*>& items) {
        const double v = costOf(items);
        const bool part = lacking(items);
        return v > 0 || !part ? "R$ " + money(v) + (part ? "*" : "") : QString("—");
    };
    const auto share = [&](const std::vector<const BillItem*>& items) { return bill.total > 0 ? decimal(100 * costOf(items) / bill.total, 1) : QString("—"); };
    const auto amount = [](const std::vector<const BillItem*>& items) {
        const Amount a = amountOf(items);
        return a.unit.empty() ? std::pair{QString(), QString()} : std::pair{decimal(a.value, a.unit == "m³" ? 2 : 1), QString::fromStdString(a.unit)};
    };
    const QString dark = "background-color:#05203f;color:#ffffff;font-weight:bold", light = "background-color:#dce6f1;font-weight:bold", bold = "font-weight:bold";
    const QString project = doc.filePath().isEmpty() ? QString("Projeto sem nome") : QFileInfo(doc.filePath()).completeBaseName().toHtmlEscaped();

    QString out = "<h1>Lista de materiais e custos</h1><p>" + project + " · " + QDate::currentDate().toString("dd/MM/yyyy") + " · SIGMA " + QString::fromUtf8(build::kVersion) + "</p>";
    if (bill.items.empty()) return out + "<p>Não há materiais: desenhe a estrutura e defina materiais e seções.</p>";
    out += "<table width='100%' cellspacing='0' cellpadding='8'><tr><td style='background-color:#05203f;color:#ffffff;font-size:14pt;font-weight:bold'>Custo total da obra</td>"
           "<td align='right' style='background-color:#05203f;color:#ffffff;font-size:14pt;font-weight:bold'>" +
           (bill.total > 0 ? "R$ " + money(bill.total) : QString("sem preços")) + "</td></tr></table>";
    if (bill.unpriced)
        out += QString("<p style='color:#c81e1e'><b>Faltam %1 preço(s): o total está sem eles (itens com — ou *).</b></p>").arg(bill.unpriced);
    for (const auto& text : warnings(doc, bill)) out += "<p style='color:#c81e1e'><b>" + text.toHtmlEscaped() + "</b></p>";

    out += "<h2>Por elemento</h2>" + open({"Elemento", "Concreto (m³)", "Aço (kg)", "Fôrma (m²)", "Alvenaria (m²)", "Custo", "%"});
    for (const BillPart part : kParts) {
        const auto own = pick(bill, [&](const BillItem& i) { return i.part == part; });
        if (own.empty()) continue;
        QStringList cells{concrete::billPartName(part)};
        for (const BillKind kind : {BillKind::Concrete, BillKind::Steel, BillKind::Form, BillKind::Masonry}) {
            const auto some = pick(bill, [&](const BillItem& i) { return i.part == part && i.kind == kind; });
            cells << (some.empty() ? QString("—") : decimal(amountOf(some).value, kind == BillKind::Concrete ? 2 : 1));
        }
        out += row(cells << cost(own) << share(own));
    }
    out += "</table><h2>Por material</h2>" + open({"Material", "Quantidade", "Un.", "Custo", "%"});
    for (const BillKind kind : kKinds) {
        const auto own = pick(bill, [&](const BillItem& i) { return i.kind == kind; });
        if (own.empty()) continue;
        const auto [q, unit] = amount(own);
        out += row({concrete::billKindName(kind), q, unit, cost(own), share(own)}, light);
        if (kind == BillKind::Form) continue;
        for (const auto& grade : gradesOf(bill, kind)) {
            const auto some = pick(bill, [&](const BillItem& i) { return i.kind == kind && i.grade == grade; });
            const auto [each, of] = amount(some);
            out += row({QString::fromStdString(grade).toHtmlEscaped(), each, of, cost(some), share(some)}, {}, 1);
        }
    }
    const QString bars = "Barras de " + decimal(bill.stock, bill.stock == std::floor(bill.stock) ? 0 : 1) + " m";
    out += "</table><h2>Detalhe por elemento</h2>" + open({"Item", "Quantidade", "Un.", "Comprimento (m)", bars, "Preço", "Custo"});
    for (const Node& n : tree(bill)) {
        const auto [q, unit] = n.level == 0 ? std::pair{QString(), QString()} : n.item ? std::pair{decimal(n.item->quantity, n.item->unit == "m³" ? 2 : 1), QString::fromStdString(n.item->unit)} : amount(n.all);
        const double metres = sum(n.all, [](const BillItem& i) { return i.length; }), count = sum(n.all, [](const BillItem& i) { return i.bars; });
        out += row({n.label.toHtmlEscaped(), q, unit, n.level > 0 && metres > 0 ? decimal(metres, 1) : QString(), n.level > 0 && count > 0 ? decimal(count, 1) : QString(),
                    n.item ? n.item->price ? "R$ " + money(*n.item->price) : QString("—") : QString(), cost(n.all)},
                   n.level == 0 ? dark : n.level == 1 ? light : n.level == 2 && !n.item ? bold : QString(), n.level);
    }
    out += "</table>";
    if (!bill.lengths.empty()) {
        out += "<h2 style='page-break-before:always'>Aço por bitola e comprimento</h2>" + open({"Barra", "Peças", "Comprimento (m)", "Massa (kg)", bars});
        double phi = 0;
        int category = 0;
        for (const auto& l : bill.lengths) {
            if (std::abs(l.diameter - phi) > 1e-6 || l.steel != category) {
                phi = l.diameter, category = l.steel;
                double metres = 0, mass = 0;
                int count = 0, whole = 0;
                for (const auto& o : bill.lengths)
                    if (o.steel == category && std::abs(o.diameter - phi) < 1e-6) count += o.quantity, metres += o.quantity * o.length / 100.0, mass += o.mass;
                for (const auto& b : bill.bought)
                    if (b.steel == category && std::abs(b.diameter - phi) < 1e-6) whole = b.bars;
                out += row({steelName(phi, category), decimal(count, 0), decimal(metres, 1), decimal(mass, 1), decimal(whole, 0)}, light);
            }
            out += row({length(l.length), decimal(l.quantity, 0), decimal(l.quantity * l.length / 100.0, 1), decimal(l.mass, 1), QString()}, {}, 1);
        }
        out += "</table><p><i>Comprimento de corte de cada peça, arredondado para o centímetro de cima, sem os traspasses das barras maiores que a comercial.</i></p>";
    }
    return out + "<p><i>" + QString::fromUtf8(kBasis) + " Os preços são os informados no projeto.</i></p>";
}

QString writeMaterials(const Document& doc, const QString& path) {
    if (path.endsWith(".pdf", Qt::CaseInsensitive)) return writePdf(path, "Lista de materiais e custos", {}, [&](int) { return materialsHtml(doc); });
    const std::string data = materialsXlsx(doc);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data.data(), static_cast<qint64>(data.size())) != static_cast<qint64>(data.size()) || !file.commit())
        return "Não foi possível gravar o arquivo (ele pode estar aberto no Excel): " + file.errorString();
    return {};
}
}
