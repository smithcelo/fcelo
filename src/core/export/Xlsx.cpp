#include "core/export/Xlsx.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>

namespace viga::xlsx {
namespace {
std::string escaped(const std::string& text) {
    std::string out;
    for (const char c : text) switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default: if (static_cast<unsigned char>(c) >= 0x20 || c == '\n' || c == '\t') out += c;
        }
    return out;
}

// Sempre com ponto decimal, qualquer que seja o idioma do Windows.
std::string plain(double v) {
    if (!std::isfinite(v)) return "0";
    char text[64];
    std::snprintf(text, sizeof text, "%.10g", v);
    std::string out = text;
    for (char& c : out)
        if (c == ',') c = '.';
    return out;
}

constexpr int kLooks = 9, kFormats = 6, kIndents = 5;
// Um estilo para cada combinação de aparência, formato e recuo.
int styleOf(const Cell& c) {
    return static_cast<int>(c.look) * kFormats * kIndents + static_cast<int>(c.format) * kIndents + std::min(c.indent, kIndents - 1);
}

std::string styles() {
    struct Dress { const char* font; const char* fill; bool line; };
    static constexpr std::array<Dress, kLooks> dress{{{"0", "0", true}, {"1", "0", false}, {"2", "0", false}, {"3", "2", true}, {"3", "3", true},
                                                      {"4", "4", true}, {"4", "0", true}, {"5", "5", true}, {"6", "0", false}}};
    static constexpr std::array<int, kFormats> codes{0, 164, 4, 165, 166, 3};
    std::string out = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<styleSheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">"
        "<numFmts count=\"3\"><numFmt numFmtId=\"164\" formatCode=\"&quot;R$&quot;\\ #,##0.00\"/><numFmt numFmtId=\"165\" formatCode=\"#,##0.000\"/>"
        "<numFmt numFmtId=\"166\" formatCode=\"#,##0.0\"/></numFmts>"
        "<fonts count=\"7\"><font><sz val=\"11\"/><name val=\"Calibri\"/></font>"
        "<font><b/><sz val=\"16\"/><color rgb=\"FF05203F\"/><name val=\"Calibri\"/></font>"
        "<font><i/><sz val=\"10\"/><color rgb=\"FF5A6270\"/><name val=\"Calibri\"/></font>"
        "<font><b/><sz val=\"11\"/><color rgb=\"FFFFFFFF\"/><name val=\"Calibri\"/></font>"
        "<font><b/><sz val=\"11\"/><name val=\"Calibri\"/></font>"
        "<font><sz val=\"11\"/><color rgb=\"FF0000FF\"/><name val=\"Calibri\"/></font>"
        "<font><b/><sz val=\"11\"/><color rgb=\"FFC81E1E\"/><name val=\"Calibri\"/></font></fonts>"
        "<fills count=\"6\"><fill><patternFill patternType=\"none\"/></fill><fill><patternFill patternType=\"gray125\"/></fill>";
    for (const char* colour : {"FF3C5573", "FF05203F", "FFDCE6F1", "FFFFF8DC"})
        out += std::string("<fill><patternFill patternType=\"solid\"><fgColor rgb=\"") + colour + "\"/><bgColor indexed=\"64\"/></patternFill></fill>";
    out += "</fills><borders count=\"2\"><border><left/><right/><top/><bottom/><diagonal/></border>"
           "<border><left/><right/><top/><bottom style=\"thin\"><color rgb=\"FFD0D5DD\"/></bottom><diagonal/></border></borders>"
           "<cellStyleXfs count=\"1\"><xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\"/></cellStyleXfs><cellXfs count=\"" +
           std::to_string(kLooks * kFormats * kIndents) + "\">";
    for (int look = 0; look < kLooks; ++look)
        for (int format = 0; format < kFormats; ++format)
            for (int indent = 0; indent < kIndents; ++indent) {
                const auto& d = dress[static_cast<std::size_t>(look)];
                out += "<xf numFmtId=\"" + std::to_string(codes[static_cast<std::size_t>(format)]) + "\" fontId=\"" + d.font + "\" fillId=\"" + d.fill +
                       "\" borderId=\"" + (d.line ? "1" : "0") + "\" xfId=\"0\" applyNumberFormat=\"1\" applyFont=\"1\" applyFill=\"1\" applyBorder=\"1\" applyAlignment=\"1\">"
                       "<alignment vertical=\"center\"" + std::string(look == 2 || look == 8 ? " wrapText=\"1\"" : "") + (look == 3 && format ? std::string(" horizontal=\"right\"") : indent ? " horizontal=\"left\" indent=\"" + std::to_string(indent) + "\"" : std::string()) + "/></xf>";
            }
    return out + "</cellXfs><cellStyles count=\"1\"><cellStyle name=\"Normal\" xfId=\"0\" builtinId=\"0\"/></cellStyles></styleSheet>";
}

// Quantas linhas de texto cabem na largura da tabela (em caracteres, com folga).
int linesOf(const Row& row, double across) {
    const auto& text = row.cells.empty() ? std::string() : row.cells.front().text;
    const auto letters = std::count_if(text.begin(), text.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; });
    return std::max(1, static_cast<int>(std::ceil(static_cast<double>(letters) / std::max(10.0, 0.95 * across))));
}

std::string sheetXml(const Sheet& sheet) {
    int deepest = 0;
    for (const auto& row : sheet.rows) deepest = std::max(deepest, row.level);
    std::string out = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">"
        // O total de cada grupo fica em cima dele, e o botão de abrir também.
        "<sheetPr><outlinePr summaryBelow=\"0\"/><pageSetUpPr fitToPage=\"1\"/></sheetPr><sheetViews><sheetView workbookViewId=\"0\" showGridLines=\"0\">";
    if (sheet.frozen > 0)
        out += "<pane ySplit=\"" + std::to_string(sheet.frozen) + "\" topLeftCell=\"" + address(sheet.frozen + 1, 1) + "\" activePane=\"bottomLeft\" state=\"frozen\"/>";
    out += "</sheetView></sheetViews><sheetFormatPr defaultRowHeight=\"15\"" + (deepest ? " outlineLevelRow=\"" + std::to_string(deepest) + "\"" : std::string()) + "/><cols>";
    for (std::size_t i = 0; i < sheet.widths.size(); ++i)
        out += "<col min=\"" + std::to_string(i + 1) + "\" max=\"" + std::to_string(i + 1) + "\" width=\"" + plain(sheet.widths[i]) + "\" customWidth=\"1\"/>";
    double across = 0;
    std::string merged;
    int merges = 0;
    for (const double w : sheet.widths) across += w;
    out += "</cols><sheetData>";
    for (std::size_t r = 0; r < sheet.rows.size(); ++r) {
        const auto& row = sheet.rows[r];
        const int number = static_cast<int>(r) + 1;
        out += "<row r=\"" + std::to_string(number) + "\"" + (row.level ? " outlineLevel=\"" + std::to_string(row.level) + "\"" : std::string()) +
               (row.wide ? " ht=\"" + std::to_string(15 * linesOf(row, across)) + "\" customHeight=\"1\"" : std::string()) + (row.closed ? " hidden=\"1\"" : "") + (!row.closed && r + 1 < sheet.rows.size() && sheet.rows[r + 1].closed ? " collapsed=\"1\"" : "") + ">";
        if (row.wide && sheet.widths.size() > 1) {
            merged += "<mergeCell ref=\"" + address(number, 1) + ":" + address(number, static_cast<int>(sheet.widths.size())) + "\"/>";
            ++merges;
        }
        for (std::size_t c = 0; c < row.cells.size(); ++c) {
            const Cell& cell = row.cells[c];
            const std::string head = "<c r=\"" + address(number, static_cast<int>(c) + 1) + "\" s=\"" + std::to_string(styleOf(cell)) + "\"";
            if (!cell.formula.empty() && !cell.number) out += head + " t=\"str\"><f>" + escaped(cell.formula) + "</f><v>" + escaped(cell.text) + "</v></c>";
            else if (!cell.formula.empty()) out += head + "><f>" + escaped(cell.formula) + "</f><v>" + plain(cell.number.value_or(0)) + "</v></c>";
            else if (cell.number) out += head + "><v>" + plain(*cell.number) + "</v></c>";
            else if (cell.text.empty()) out += head + "/>";
            else out += head + " t=\"inlineStr\"><is><t xml:space=\"preserve\">" + escaped(cell.text) + "</t></is></c>";
        }
        out += "</row>";
    }
    if (merges) merged = "<mergeCells count=\"" + std::to_string(merges) + "\">" + merged + "</mergeCells>";
    return out + "</sheetData>" + merged + "<pageMargins left=\"0.5\" right=\"0.5\" top=\"0.6\" bottom=\"0.6\" header=\"0.3\" footer=\"0.3\"/>"
                 "<pageSetup paperSize=\"9\" orientation=\"portrait\" fitToWidth=\"1\" fitToHeight=\"0\"/></worksheet>";
}

// ---------------------------------------------------------------- zip sem compressão
std::uint32_t crc(const std::string& data) {
    static const auto table = [] {
        std::array<std::uint32_t, 256> t{};
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    std::uint32_t c = 0xFFFFFFFFu;
    for (const char b : data) c = table[(c ^ static_cast<unsigned char>(b)) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

std::string zip(const std::vector<std::pair<std::string, std::string>>& files) {
    std::string out, index;
    const auto put = [](std::string& to, std::uint32_t v, int bytes) {
        for (int i = 0; i < bytes; ++i) to += static_cast<char>((v >> (8 * i)) & 0xFF);
    };
    for (const auto& [name, data] : files) {
        const auto offset = static_cast<std::uint32_t>(out.size());
        std::string common;
        put(common, 20, 2), put(common, 0x0800, 2), put(common, 0, 2);   // versão, nomes em UTF-8, sem compressão
        put(common, 0, 2), put(common, 0x21, 2);                          // 1/1/1980: o mesmo projeto dá o mesmo arquivo
        put(common, crc(data), 4), put(common, static_cast<std::uint32_t>(data.size()), 4), put(common, static_cast<std::uint32_t>(data.size()), 4);
        put(common, static_cast<std::uint32_t>(name.size()), 2), put(common, 0, 2);
        put(out, 0x04034b50, 4), out += common + name + data;
        put(index, 0x02014b50, 4), put(index, 20, 2), index += common;
        put(index, 0, 2), put(index, 0, 2), put(index, 0, 2), put(index, 0, 4), put(index, offset, 4), index += name;
    }
    const auto start = static_cast<std::uint32_t>(out.size());
    out += index;
    put(out, 0x06054b50, 4), put(out, 0, 4);
    put(out, static_cast<std::uint32_t>(files.size()), 2), put(out, static_cast<std::uint32_t>(files.size()), 2);
    put(out, static_cast<std::uint32_t>(index.size()), 4), put(out, start, 4), put(out, 0, 2);
    return out;
}
}

Cell words(std::string text, Look look, int indent) {
    Cell c;
    c.text = std::move(text), c.look = look, c.indent = indent;
    return c;
}
Cell value(double v, Format format, Look look) {
    Cell c;
    c.number = v, c.format = format, c.look = look;
    return c;
}
Cell calc(std::string formula, double v, Format format, Look look) {
    Cell c = value(v, format, look);
    c.formula = std::move(formula);
    return c;
}

std::string address(int row, int column) {
    std::string letters;
    for (int c = column; c > 0; c = (c - 1) / 26) letters.insert(letters.begin(), static_cast<char>('A' + (c - 1) % 26));
    return letters + std::to_string(row);
}

std::string build(const std::vector<Sheet>& sheets, const std::string& title) {
    const std::string head = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n";
    std::string types = head + "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\"><Default Extension=\"rels\" "
        "ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/><Default Extension=\"xml\" ContentType=\"application/xml\"/>"
        "<Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/>"
        "<Override PartName=\"/xl/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml\"/>"
        "<Override PartName=\"/docProps/core.xml\" ContentType=\"application/vnd.openxmlformats-package.core-properties+xml\"/>";
    std::string book = head + "<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" "
        "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\"><sheets>";
    std::string links = head + "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">";
    std::vector<std::pair<std::string, std::string>> parts;
    for (std::size_t i = 0; i < sheets.size(); ++i) {
        const std::string n = std::to_string(i + 1);
        types += "<Override PartName=\"/xl/worksheets/sheet" + n + ".xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/>";
        book += "<sheet name=\"" + escaped(sheets[i].name) + "\" sheetId=\"" + n + "\" r:id=\"rId" + n + "\"/>";
        links += "<Relationship Id=\"rId" + n + "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet" + n + ".xml\"/>";
        parts.push_back({"xl/worksheets/sheet" + n + ".xml", sheetXml(sheets[i])});
    }
    types += "</Types>";
    book += "</sheets><calcPr calcId=\"191029\" fullCalcOnLoad=\"1\"/></workbook>";
    links += "<Relationship Id=\"rId" + std::to_string(sheets.size() + 1) + "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"styles.xml\"/></Relationships>";
    const std::string root = head + "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/>"
        "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/package/2006/relationships/metadata/core-properties\" Target=\"docProps/core.xml\"/></Relationships>";
    const std::string core = head + "<cp:coreProperties xmlns:cp=\"http://schemas.openxmlformats.org/package/2006/metadata/core-properties\" "
        "xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:title>" + escaped(title) + "</dc:title><dc:creator>SIGMA</dc:creator></cp:coreProperties>";
    std::vector<std::pair<std::string, std::string>> files{{"[Content_Types].xml", types}, {"_rels/.rels", root}, {"docProps/core.xml", core},
                                                           {"xl/workbook.xml", book}, {"xl/_rels/workbook.xml.rels", links}, {"xl/styles.xml", styles()}};
    files.insert(files.end(), parts.begin(), parts.end());
    return zip(files);
}
}
