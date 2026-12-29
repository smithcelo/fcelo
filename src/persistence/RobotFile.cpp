#include "persistence/RobotFile.h"
#include "core/sections/Shapes.h"
#include "core/units/Number.h"
#include "persistence/CompoundFile.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <numbers>
#include <optional>
#include <regex>
#include <set>
#include <stdexcept>

namespace viga::persistence {
namespace {
using model::NodeId;
using model::Point3;
using Bytes = std::vector<std::uint8_t>;

template <class T> T number(const Bytes& b, std::size_t at) {
    T out{};
    if (at + sizeof(T) <= b.size()) std::memcpy(&out, b.data() + at, sizeof(T));
    return out;
}

// Uma tabela do Robot: 32 bytes de cabeçalho (tamanho da linha no 2º, linhas no 8º) e as linhas.
// A tabela irmã ".SBI", quando existe, tem um bit por linha: 1 = linha livre, com lixo dentro.
class Table {
public:
    Table() = default;
    Table(const CompoundFile& file, const std::string& path) {
        if (!file.has(path)) return;
        load(file.read(path), data_, width_, rows_);
        Bytes marks;
        std::size_t width = 0, rows = 0;
        if (file.has(path + ".SBI")) load(file.read(path + ".SBI"), marks, width, rows);
        if (width == 4) free_ = std::move(marks);
    }
    std::size_t size() const { return rows_; }
    std::size_t width() const { return width_; }
    bool used(std::size_t row) const {
        return row < rows_ && !(row / 8 < free_.size() && (free_[row / 8] >> (row % 8) & 1));
    }
    template <class T> T at(std::size_t row, std::size_t column) const {
        return row < rows_ && (column + 1) * sizeof(T) <= width_ ? number<T>(data_, row * width_ + column * sizeof(T)) : T{};
    }
    Bytes row(std::size_t r) const {
        if (r >= rows_) return {};
        const auto from = data_.begin() + static_cast<std::ptrdiff_t>(r * width_);
        return {from, from + static_cast<std::ptrdiff_t>(width_)};
    }

private:
    static void load(const Bytes& raw, Bytes& data, std::size_t& width, std::size_t& rows) {
        if (raw.size() < 32 || number<std::uint16_t>(raw, 0) != 0x32 || number<std::uint16_t>(raw, 4) != 0x20) return;
        width = number<std::uint16_t>(raw, 2);
        rows = number<std::uint32_t>(raw, 8);
        if (!width || rows > (raw.size() - 32) / width)
            throw std::runtime_error("O arquivo do Robot tem uma tabela em formato desconhecido (outra versão do programa?).");
        data.assign(raw.begin() + 32, raw.begin() + 32 + static_cast<std::ptrdiff_t>(width * rows));
    }
    Bytes data_, free_;
    std::size_t width_ = 0, rows_ = 0;
};

// Textos de tamanho variável: a tabela "ATR" diz onde começa (a partir de 1) e quantos bytes tem
// cada um, dentro da "NAM", em UTF-16.
std::vector<std::string> texts(const CompoundFile& file, const std::string& path) {
    std::vector<std::string> out;
    if (!file.has(path + "NAM")) return out;
    const Table where(file, path + "ATR");
    const Bytes raw = file.read(path + "NAM");
    for (std::size_t i = 0; i < where.size(); ++i) {
        std::string text;
        const std::int64_t from = std::int64_t{where.at<std::int32_t>(i, 1)} + 31, bytes = where.at<std::int32_t>(i, 2);
        if (where.width() == 16 && from >= 32 && bytes > 0 && from + bytes <= static_cast<std::int64_t>(raw.size()))
            for (std::int64_t at = from; at + 1 < from + bytes; at += 2) {
                const auto c = number<std::uint16_t>(raw, static_cast<std::size_t>(at));
                if (c < 0x20) continue;
                if (c < 0x80) text += static_cast<char>(c);
                else if (c < 0x800) text += static_cast<char>(0xC0 | (c >> 6)), text += static_cast<char>(0x80 | (c & 0x3F));
                else text += static_cast<char>(0xE0 | (c >> 12)), text += static_cast<char>(0x80 | ((c >> 6) & 0x3F)),
                     text += static_cast<char>(0x80 | (c & 0x3F));
            }
        while (!text.empty() && text.back() == ' ') text.pop_back();
        out.push_back(text);
    }
    return out;
}

bool alike(double a, double b, double tolerance = 1e-4) { return std::abs(a - b) <= tolerance * std::max(std::abs(a), std::abs(b)); }

std::string centimetres(double metres) { return units::formatDecimal(std::round(metres * 1e6) / 1e4); }

std::string count(std::size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

std::string listed(const std::set<int>& numbers) {
    std::string out;
    std::size_t shown = 0;
    for (int n : numbers) {
        if (shown == 12) return out + " e mais " + std::to_string(numbers.size() - shown);
        out += (shown++ ? ", " : "") + std::to_string(n);
    }
    return out;
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
    return s;
}

double distance(const Point3& a, const Point3& b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z); }

// "30x40" no nome de uma seção que não tem essas medidas engana quem lê.
bool misleading(const std::string& name, double b, double h) {
    static const std::regex pattern(R"((\d+(?:[.,]\d+)?)\s*[xX]\s*(\d+(?:[.,]\d+)?))");
    std::smatch m;
    if (!std::regex_search(name, m, pattern)) return false;
    const double p = units::parseDecimal(m[1]).value_or(0), q = units::parseDecimal(m[2]).value_or(0);
    for (const double unit : {1.0, 1e-2, 1e-3})  // m, cm ou mm
        if ((alike(p * unit, b, 1e-3) && alike(q * unit, h, 1e-3)) || (alike(p * unit, h, 1e-3) && alike(q * unit, b, 1e-3)))
            return false;
    return true;
}
}

RobotImport importRobot(Bytes bytes) {
    const CompoundFile file(std::move(bytes));
    // A pasta da estrutura e a das bibliotecas (seções, materiais, apoios) mudam de nome entre
    // o .rtd e o .rtb: valem pelo que têm dentro.
    std::string frame, library;
    for (const auto& path : file.paths()) {
        const auto ends = [&path](const char* tail) { return path.ends_with(tail); };
        if (ends("/NDCOR")) frame = path.substr(0, path.size() - 5);
        if (ends("/LBREC")) library = path.substr(0, path.size() - 5);
    }
    if (frame.empty()) throw std::runtime_error("Este arquivo não tem uma estrutura do Robot.");
    const auto table = [&](const char* name) { return Table(file, frame + name); };
    const auto shelf = [&](const char* name) { return library.empty() ? Table() : Table(file, library + name); };

    RobotImport out;

    // --- Nós. As barras e os apoios apontam a linha do nó (a partir de 1), não o número dele.
    const Table numbers = table("NDNUM"), places = table("NDCOR");
    if (places.width() != 24 || numbers.width() != 4 || numbers.size() != places.size())
        throw std::runtime_error("A tabela de nós do Robot está em um formato desconhecido (outra versão do programa?).");
    std::map<int, NodeId> nodeAt;  // linha -> número
    std::map<NodeId, Point3> points;
    std::set<int> merged;
    for (std::size_t i = 0; i < places.size(); ++i) {
        if (!numbers.used(i)) continue;
        const int id = numbers.at<std::int32_t>(i, 0);
        const Point3 p{places.at<double>(i, 0), places.at<double>(i, 1), places.at<double>(i, 2)};
        if (id <= 0 || !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) ||
            std::max({std::abs(p.x), std::abs(p.y), std::abs(p.z)}) > model::kMaxCoordinate)
            throw std::runtime_error("O nó " + std::to_string(id) + " do arquivo do Robot tem posição inválida.");
        const auto same = std::find_if(points.begin(), points.end(), [&p](const auto& q) { return distance(q.second, p) <= 2 * model::kCoincidence; });
        if (same != points.end()) {
            nodeAt[static_cast<int>(i) + 1] = same->first;
            merged.insert(id);
        } else {
            nodeAt[static_cast<int>(i) + 1] = id;
            points[id] = p;
        }
    }
    if (points.empty()) throw std::runtime_error("O arquivo do Robot não tem nós.");
    if (!merged.empty()) out.warnings.push_back("Nós na mesma posição de outros foram unidos a eles: " + listed(merged) +
                                                ". Se eram uma articulação ou uma junta, refaça no SIGMA.");

    // --- Materiais.
    std::map<int, int> materials, sections;  // linha do Robot (a partir de 1) -> item do SIGMA
    const Table physical = shelf("MADAT");
    const auto shortNames = texts(file, library + "MSNe"), longNames = texts(file, library + "MSNu");
    const auto materialOf = [&](int row) {
        if (const auto known = materials.find(row); known != materials.end()) return known->second;
        model::Material m;
        const std::size_t r = static_cast<std::size_t>(std::max(row, 1)) - 1;
        m.e = physical.at<double>(r, 0);
        if (row < 1 || physical.width() != 48 || !physical.used(r) || !std::isfinite(m.e) || m.e <= 0) return materials[row] = 0;
        for (const auto* names : {&longNames, &shortNames})
            if (m.name.empty() && r < names->size()) m.name = (*names)[r];
        if (m.name.empty()) m.name = "Material " + std::to_string(row) + " do Robot";
        m.poisson = physical.at<double>(r, 2);
        m.unitWeight = physical.at<double>(r, 4);
        if (!(m.poisson > 0 && m.poisson < 0.5)) m.poisson = 0;
        if (!(m.unitWeight > 0 && m.unitWeight < 1e6)) m.unitWeight = 0;
        const double strength = physical.at<double>(r, 5);
        std::string about = "E = " + units::formatDecimal(m.e / 1e9) + " GPa, " + units::formatDecimal(m.unitWeight / 1e3) + " kN/m³";
        if (m.e < 60e9 && m.unitWeight > 15e3 && strength >= 8e6 && strength <= 100e6) {
            const double fck = strength / 1e6;
            m.strengthCompression = strength;
            // A resistência à tração não vem no arquivo: é a da NBR 6118, como nos concretos prontos.
            m.strengthTension = (fck <= 50 ? 0.3 * std::cbrt(fck * fck) : 2.12 * std::log(1 + 0.11 * fck)) * 1e6;
            about += ", fck " + units::formatDecimal(fck) + " MPa";
        } else if (m.e > 150e9 && strength >= 100e6 && strength <= 1500e6) {
            m.strengthCompression = m.strengthTension = strength;
            about += ", fy " + units::formatDecimal(strength / 1e6) + " MPa";
        } else {
            out.warnings.push_back("Material \"" + m.name + "\": a resistência não foi reconhecida. Informe em Propriedades > Materiais.");
        }
        int id = 0;
        if (const auto why = out.model.putMaterial(m, &id)) {
            m.name += " (" + std::to_string(row) + ")";
            if (out.model.putMaterial(m, &id)) return materials[row] = 0;
        }
        out.notes.push_back("Material " + m.name + ": " + about + ".");
        return materials[row] = id;
    };

    // --- Seções. A barra aponta uma linha de SBREC da estrutura, que aponta uma etiqueta, que
    // aponta a seção na biblioteca.
    const auto labels = texts(file, library + "Lnm");
    const Table labelRow = shelf("LBREC"), sectionLabel = table("SBREC.LBL"), shape = shelf("SBMEC"), sectionMaterial = shelf("SBRC1");
    std::map<int, int> sectionMaterials;
    const auto sectionOf = [&](int row) {
        if (const auto known = sections.find(row); known != sections.end()) return known->second;
        const int label = row >= 1 ? sectionLabel.at<std::int32_t>(static_cast<std::size_t>(row) - 1, 0) : 0;
        const int entry = label >= 1 ? labelRow.at<std::int32_t>(static_cast<std::size_t>(label) - 1, 0) : 0;
        const std::size_t r = static_cast<std::size_t>(std::max(entry, 1)) - 1;
        const double area = shape.at<double>(r, 0), torsion = shape.at<double>(r, 3), strong = shape.at<double>(r, 4),
                     weak = shape.at<double>(r, 5), b = shape.at<double>(r, 6), h = shape.at<double>(r, 7);
        if (entry < 1 || shape.width() != 128 || !shape.used(r) || !(area > 0) || !(strong > 0) || !std::isfinite(area + strong + weak + torsion + b + h))
            return sections[row] = 0;
        model::Section s;
        s.name = static_cast<std::size_t>(label) <= labels.size() ? labels[static_cast<std::size_t>(label) - 1] : "";
        if (s.name.empty()) s.name = "Seção " + std::to_string(row) + " do Robot";
        const std::string original = s.name;
        s.dimensionUnit = "cm";
        std::string about;
        // A forma é reconhecida pela área e pelas inércias que o próprio Robot calculou.
        if (b > 0 && h > 0 && alike(area, b * h) && alike(strong, b * h * h * h / 12) && alike(weak, h * b * b * b / 12)) {
            b == h ? (s.shape = "square", s.dimensions = {b}) : (s.shape = "rectangle", s.dimensions = {b, h});
            about = centimetres(b) + " × " + centimetres(h) + " cm";
            if (misleading(original, b, h)) {
                out.warnings.push_back("A seção \"" + original + "\" mede " + about + " (base × altura) no Robot, diferente do que o nome dá a "
                                       "entender. Vieram as medidas, com que o Robot calcula. Confira qual das duas você queria.");
                s.name += " (" + centimetres(b) + "x" + centimetres(h) + ")";
            }
        } else if (b > 0 && alike(b, h) && alike(area, std::numbers::pi * b * b / 4, 5e-3) && alike(strong, std::numbers::pi * b * b * b * b / 64, 1e-2)) {
            s.shape = "circle", s.dimensions = {b};
            about = "circular, diâmetro " + centimetres(b) + " cm";
        } else {
            s.shape = "custom", s.dimensions.clear();
            s.area = area, s.inertia = strong, s.inertiaWeak = std::max(weak, 0.0), s.torsion = std::max(torsion, 0.0);
            about = "A = " + units::formatDecimal(area * 1e4) + " cm², I = " + units::formatDecimal(strong * 1e8) + " cm⁴";
            out.warnings.push_back("A seção \"" + original + "\" não é retangular nem circular: veio com a área e as inércias, sem o desenho. O cálculo "
                                   "funciona; para detalhar, escolha a forma em Propriedades > Seções.");
        }
        if (s.shape != "custom") {
            const auto p = sections::compute(s.shape, s.dimensions);
            if (!p) return sections[row] = 0;
            s.area = p->area, s.inertia = p->inertia;
        }
        int id = 0;
        if (out.model.putSection(s, &id)) {
            s.name += " (" + std::to_string(row) + ")";
            if (out.model.putSection(s, &id)) return sections[row] = 0;
        }
        sectionMaterials[row] = sectionMaterial.at<std::int32_t>(r, 2);
        out.notes.push_back("Seção " + original + ": " + about + ".");
        return sections[row] = id;
    };

    // --- Barras. Uma barra que passa por nós aparece inteira e também em pedaços: aqui cada uma é
    // cortada nos nós por onde passa, e o que se repete entra uma vez só, com o número da maior.
    const Table bar = table("ELNUM"), ends = table("ELDAT"), kind = table("ELTYP"), property = table("ELA01"), angle = table("ELANG");
    if (bar.size() && (ends.width() != 8 || kind.width() != 2 || ends.size() != bar.size() || kind.size() != bar.size() || property.size() != bar.size()))
        throw std::runtime_error("A tabela de barras do Robot está em um formato desconhecido (outra versão do programa?).");
    struct Bar {
        int number, row;
        NodeId a, b;
        double length;
    };
    // O número que se vê na tela do Robot é o do objeto; a barra que nasceu de outra guarda um interno.
    std::map<int, int> shown;  // linha da barra -> número na tela
    const Table object = table("OFDAT/OBNUM"), objectKind = table("OFDAT/OBTYP"), objectBar = table("OFDAT/OBA00");
    for (std::size_t i = 0; i < object.size(); ++i)
        if (object.used(i) && objectKind.at<std::int16_t>(i, 0) == 7 && object.at<std::int32_t>(i, 0) > 0)
            shown[objectBar.at<std::int32_t>(i, 0) - 1] = object.at<std::int32_t>(i, 0);
    std::vector<Bar> bars;
    std::set<int> others, turned, extras;
    std::vector<Table> attributes;
    for (const char* name : {"ELA00", "ELA04", "ELA05", "ELA06", "ELA07", "ELA08"}) attributes.push_back(table(name));
    for (std::size_t i = 0; i < bar.size(); ++i) {
        const int type = kind.at<std::int16_t>(i, 0), row = static_cast<int>(i);
        const int n = shown.count(row) ? shown.at(row) : bar.at<std::int32_t>(i, 0);
        if (!bar.used(i) || type == 1000) continue;  // livre ou excluída
        if (type != 0) {
            others.insert(n);
            continue;
        }
        const auto a = nodeAt.find(ends.at<std::int32_t>(i, 0)), b = nodeAt.find(ends.at<std::int32_t>(i, 1));
        if (a == nodeAt.end() || b == nodeAt.end() || a->second == b->second)
            throw std::runtime_error("A barra " + std::to_string(n) + " do arquivo do Robot não liga dois nós.");
        bars.push_back({n, row, a->second, b->second, distance(points.at(a->second), points.at(b->second))});
        if (angle.at<double>(i, 0) != 0) turned.insert(n);
        for (const auto& t : attributes)
            if (t.at<std::int32_t>(i, 0) != 0) extras.insert(n);
    }
    if (bars.empty()) throw std::runtime_error("O arquivo do Robot não tem barras.");
    std::stable_sort(bars.begin(), bars.end(), [](const Bar& a, const Bar& b) {
        return std::abs(a.length - b.length) > model::kCoincidence ? a.length > b.length : a.number < b.number;
    });

    struct Piece {
        int number, row;
        double at;
        NodeId a, b;
    };
    std::vector<Piece> pieces;
    std::set<std::pair<NodeId, NodeId>> taken;
    std::set<int> whole;
    for (const auto& [n, row, a, b, length] : bars) {
        const Point3 p = points.at(a), q = points.at(b);
        std::vector<std::pair<double, NodeId>> stops;
        for (const auto& [id, at] : points) {
            const double t = ((at.x - p.x) * (q.x - p.x) + (at.y - p.y) * (q.y - p.y) + (at.z - p.z) * (q.z - p.z)) / length;
            const Point3 foot{p.x + (q.x - p.x) * t / length, p.y + (q.y - p.y) * t / length, p.z + (q.z - p.z) * t / length};
            if (id == a || id == b || (t > 0 && t < length && distance(foot, at) <= 2 * model::kCoincidence)) stops.push_back({id == b ? length : id == a ? 0 : t, id});
        }
        std::sort(stops.begin(), stops.end());
        for (std::size_t i = 0; i + 1 < stops.size(); ++i)
            if (taken.insert(std::minmax(stops[i].second, stops[i + 1].second)).second) {
                pieces.push_back({n, row, stops[i].first, stops[i].second, stops[i + 1].second});
                whole.insert(n);
            }
    }
    std::sort(pieces.begin(), pieces.end(), [](const Piece& a, const Piece& b) { return a.number != b.number ? a.number < b.number : a.at < b.at; });

    std::set<NodeId> touched;
    for (const auto& piece : pieces) touched.insert({piece.a, piece.b});
    std::set<int> loose;
    for (const auto& [id, p] : points) {
        if (!touched.count(id)) loose.insert(id);
        else out.model.insertNode({id, p.x, p.z, p.y});
    }
    if (!loose.empty()) out.warnings.push_back("Nós sem nenhuma barra não vieram: " + listed(loose) + ".");
    std::set<int> bare;
    int next = 0;
    for (const auto& piece : pieces) {
        model::Element e;
        e.id = ++next, e.start = piece.a, e.end = piece.b;
        const Point3 p = points.at(e.start), q = points.at(e.end);
        const bool sameX = std::abs(p.x - q.x) <= model::kCoincidence, sameY = std::abs(p.y - q.y) <= model::kCoincidence;
        if (!(!sameX ? p.x < q.x : !sameY ? p.y < q.y : p.z < q.z)) std::swap(e.start, e.end);
        const int row = property.at<std::int32_t>(static_cast<std::size_t>(piece.row), 0);
        e.section = sectionOf(row);
        if (e.section) e.material = materialOf(sectionMaterials[row]);
        if (!e.section || !e.material) bare.insert(piece.number);
        out.model.insertElement(e);
        out.bars[e.id] = piece.number;
    }
    if (!bare.empty())
        out.warnings.push_back("Barras sem seção ou material reconhecido: " + listed(bare) + ". Defina no painel Propriedades.");
    if (!turned.empty())
        out.warnings.push_back("Barras com a seção girada no Robot (ângulo gama): " + listed(turned) +
                               ". O giro não foi trazido: ajuste \"Girar seção\" no painel Propriedades.");
    if (!extras.empty())
        out.warnings.push_back("Barras com outras características no Robot (rótula na ponta, excentricidade, barra só tracionada...): " +
                               listed(extras) + ". Elas não foram lidas: confira.");
    if (!others.empty())
        out.warnings.push_back(count(others.size(), "elemento não é barra (laje, parede ou sólido) e não veio.",
                                     "elementos não são barras (lajes, paredes ou sólidos) e não vieram."));

    // --- Apoios.
    const Table supported = table("SUREC"), supportLabel = table("SUREC.LBL"), flags = shelf("SUFLG"), springs = shelf("SUELA"), slope = shelf("SUANG"),
                damping = shelf("SURC1");
    bool planar = std::all_of(points.begin(), points.end(), [](const auto& p) { return std::abs(p.second.y) <= model::kCoincidence; });
    const auto blank = [](const Bytes& b) { return std::all_of(b.begin(), b.end(), [](std::uint8_t v) { return v == 0; }); };
    std::map<std::string, std::set<int>> assumed;  // apoio cujo tipo foi suposto
    std::size_t supports = 0;
    for (std::size_t i = 0; i < supported.size(); ++i) {
        if (!supported.used(i)) continue;
        const auto node = nodeAt.find(supported.at<std::int32_t>(i, 0));
        if (node == nodeAt.end() || !touched.count(node->second)) continue;
        const int label = supportLabel.at<std::int32_t>(i, 0);
        const int entry = label >= 1 ? labelRow.at<std::int32_t>(static_cast<std::size_t>(label) - 1, 0) : 0;
        const std::size_t r = static_cast<std::size_t>(std::max(entry, 1)) - 1;
        const std::string name = label >= 1 && static_cast<std::size_t>(label) <= labels.size() ? labels[static_cast<std::size_t>(label) - 1] : "";
        // 0x4100, sem molas nem inclinação, é o engaste: conferido com as reações do Robot.
        const bool fixed = entry >= 1 && flags.used(r) && flags.at<std::uint16_t>(r, 0) == 0x4100 && blank(springs.row(r)) && blank(slope.row(r)) &&
                           blank(damping.row(r));
        const std::string plain = lower(name);
        const auto says = [&plain](std::initializer_list<const char*> words) {
            return std::any_of(words.begin(), words.end(), [&plain](const char* w) { return plain.find(w) != std::string::npos; });
        };
        const bool pinned = !fixed && says({"rotul", "rótul", "articul", "pinned", "hinged"});
        if (!fixed) assumed[name + (pinned ? "\" como articulado" : "\" como engaste")].insert(node->second);
        out.model.insertSupport(node->second, planar ? (pinned ? model::kPinned : model::kFixed) : (pinned ? model::kPinned3d : model::kFixed3d));
        ++supports;
    }
    for (const auto& [what, nodes] : assumed)
        out.warnings.push_back("Ainda não sei ler todos os tipos de apoio do Robot. Entrou o apoio \"" + what + ", nos nós " + listed(nodes) +
                               ": confira no painel Propriedades.");
    if (!supports) out.warnings.push_back("Nenhum apoio veio do arquivo.");

    // --- Cargas. Só o peso próprio da estrutura toda é reconhecido; os outros tipos viram aviso.
    const Table loadKind = table("LDTYP"), cases = table("LDNUM"), values = table("LDREC");
    std::size_t unread = 0;
    for (std::size_t i = 0; i < loadKind.size(); ++i) {
        if (!loadKind.used(i) || cases.used(i)) continue;  // livre, ou a linha do próprio caso de carga
        const bool weight = loadKind.at<std::int16_t>(i, 0) == 7 && values.width() == 128 && values.at<double>(i, 0) == 0 &&
                            values.at<double>(i, 1) == 0 && values.at<double>(i, 2) == -1 && values.at<double>(i, 3) == 1 &&
                            values.at<double>(i, 15) == 1;
        if (weight && !out.selfWeight) out.selfWeight = true;
        else ++unread;
    }
    if (unread)
        out.warnings.push_back(count(unread, "carga do Robot não foi trazida.", "cargas do Robot não foram trazidas.") +
                               " Por enquanto só o peso próprio vem; lance as outras no SIGMA antes de comparar.");
    if (!out.selfWeight) out.notes.push_back("Sem peso próprio no Robot: ele ficou desligado aqui também.");
    else out.notes.push_back("Peso próprio da estrutura: ligado.");

    const auto problems = out.model.validate();
    if (!problems.empty()) throw std::runtime_error("A estrutura do Robot não pôde ser montada: " + problems.front());
    out.notes.insert(out.notes.begin(), count(out.model.nodes().size(), "nó", "nós") + ", " + count(whole.size(), "barra", "barras") + " (" +
                                            count(pieces.size(), "trecho entre nós", "trechos entre nós") + ") e " + count(supports, "apoio", "apoios") + ".");
    return out;
}

RobotImport importRobot(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error("Não foi possível abrir o arquivo.");
    in.seekg(0, std::ios::end);
    if (in.tellg() > std::streamoff{1} << 30) throw std::runtime_error("O arquivo passa de 1 GB: grande demais para importar.");
    in.seekg(0);
    return importRobot(Bytes(std::istreambuf_iterator<char>(in), {}));
}
}
