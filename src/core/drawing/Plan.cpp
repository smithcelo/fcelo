#include "core/drawing/Plan.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <limits>
#include <map>
#include <numbers>
#include <stdexcept>
#include <string_view>

namespace viga::drawing {
namespace {
constexpr std::size_t kMostPoints = 3'000'000;  // além disto o desenho não ajuda e trava a tela
constexpr double kPi = std::numbers::pi;

struct Pair {
    int code = 0;
    std::string_view value;
    double number() const {
        const std::string text(value);
        const double v = std::strtod(text.c_str(), nullptr);
        return std::isfinite(v) ? v : 0;
    }
    int integer() const { return static_cast<int>(std::clamp(number(), -2e9, 2e9)); }
};
struct Entity {
    std::string_view type;
    std::vector<Pair> pairs;
    std::vector<Entity> parts;  // vértices de POLYLINE
    double real(int code, double fallback = 0) const {
        for (const auto& p : pairs)
            if (p.code == code) return p.number();
        return fallback;
    }
    int whole(int code, int fallback = 0) const {
        for (const auto& p : pairs)
            if (p.code == code) return p.integer();
        return fallback;
    }
    std::string_view text(int code) const {
        for (const auto& p : pairs)
            if (p.code == code) return p.value;
        return {};
    }
};
struct Block {
    PlanPoint base{};
    std::vector<Entity> entities;
};

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

void append(std::string& out, unsigned c) {
    if (c < 0x80) out += static_cast<char>(c);
    else if (c < 0x800) out += static_cast<char>(0xC0 | (c >> 6)), out += static_cast<char>(0x80 | (c & 0x3F));
    else if (c < 0x10000)
        out += static_cast<char>(0xE0 | (c >> 12)), out += static_cast<char>(0x80 | ((c >> 6) & 0x3F)), out += static_cast<char>(0x80 | (c & 0x3F));
}

bool validUtf8(std::string_view s) {
    for (std::size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        const std::size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
        if (!n || i + n > s.size()) return false;
        for (std::size_t k = 1; k < n; ++k)
            if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return false;
        i += n;
    }
    return true;
}

// Até o AutoCAD 2006 o texto vinha na página de código do Windows; depois, em UTF-8. \U+00E7 vale nos dois.
std::string utf8(std::string_view s) {
    std::string out;
    const bool ready = validUtf8(s);
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s.substr(i, 3) == "\\U+" && i + 7 <= s.size()) {
            append(out, static_cast<unsigned>(std::strtoul(std::string(s.substr(i + 3, 4)).c_str(), nullptr, 16)));
            i += 6;
        } else if (ready) out += s[i];
        else append(out, static_cast<unsigned char>(s[i]));
    }
    return out;
}

// Tira os códigos de formato de MTEXT e de TEXT.
std::string plain(std::string_view s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const char c = s[i], next = i + 1 < s.size() ? s[i + 1] : '\0';
        if (c == '{' || c == '}') continue;
        if (c == '%' && next == '%' && i + 2 < s.size()) {
            const char kind = s[i + 2];
            if (kind == 'd' || kind == 'D') out += "°";
            else if (kind == 'c' || kind == 'C') out += "⌀";
            else if (kind == 'p' || kind == 'P') out += "±";
            i += 2;
            continue;
        }
        if (c != '\\' || !next) {
            out += c;
            continue;
        }
        ++i;
        if (next == 'P' || next == 'p' || next == '~') {
            out += ' ';
            if (next == 'p') i = std::min(s.find(';', i), s.size());
        } else if (next == '\\' || next == '{' || next == '}') out += next;
        else if (next == 'S') {  // fração
            const auto end = std::min(s.find(';', i), s.size());
            const auto body = s.substr(i + 1, end > i ? end - i - 1 : 0);
            const auto bar = body.find_first_of("^#/");
            const auto top = trimmed(body.substr(0, bar)), low = bar == std::string_view::npos ? std::string_view() : trimmed(body.substr(bar + 1));
            out += top;
            if (!low.empty()) (out += top.empty() ? "" : "/") += low;
            i = end;
        } else if (std::string_view("ACFfHQTWX").find(next) != std::string_view::npos && next != 'X') i = std::min(s.find(';', i), s.size());
    }
    const auto text = trimmed(out);
    return std::string(text);
}

// Plano: x' = a x + c y + e; y' = b x + d y + f.
struct Move {
    double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
    PlanPoint operator()(PlanPoint p) const { return {a * p[0] + c * p[1] + e, b * p[0] + d * p[1] + f}; }
    Move operator*(const Move& in) const {
        return {a * in.a + c * in.b, b * in.a + d * in.b, a * in.c + c * in.d, b * in.c + d * in.d, a * in.e + c * in.f + e, b * in.e + d * in.f + f};
    }
    double scale() const { return std::sqrt(std::abs(a * d - b * c)); }
};

class Reader {
public:
    explicit Reader(const std::string& content) : text_(content) {}
    Plan read();

private:
    bool next(Pair& out);
    std::vector<Entity> entities(std::string_view stop, std::string_view& ended);
    int layerOf(std::string_view name);
    void add(const Entity& e, const Move& move, int inherited, int depth);
    void line(std::vector<PlanPoint> points, const Move& move, int layer, bool closed = false);
    static std::vector<PlanPoint> arc(PlanPoint centre, double radius, double from, double sweep);
    static void bulge(std::vector<PlanPoint>& out, PlanPoint a, PlanPoint b, double bulge);
    static std::vector<PlanPoint> spline(const Entity& e);

    std::string_view text_;
    std::size_t at_ = 0;
    std::optional<Pair> back_;
    std::map<std::string, Block, std::less<>> blocks_;
    std::map<std::string, int, std::less<>> layers_;
    std::size_t points_ = 0, inserted_ = 0;
    Plan plan_;
};

bool Reader::next(Pair& out) {
    if (back_) {
        out = *back_;
        back_.reset();
        return true;
    }
    const auto line = [this](std::string_view& into) {
        if (at_ >= text_.size()) return false;
        const auto end = std::min(text_.find('\n', at_), text_.size());
        into = text_.substr(at_, end - at_);
        at_ = end + 1;
        return true;
    };
    std::string_view code;
    if (!line(code) || !line(out.value)) return false;
    code = trimmed(code);
    char* end = nullptr;
    const std::string digits(code);
    const long value = std::strtol(digits.c_str(), &end, 10);
    if (end == digits.c_str() || *end) throw std::runtime_error("O arquivo DXF está danificado ou não é um DXF em texto.");
    out.code = static_cast<int>(value);
    if (!out.value.empty() && out.value.back() == '\r') out.value.remove_suffix(1);
    if (out.code < 1 || out.code > 9) out.value = trimmed(out.value);
    return true;
}

// As entidades até ENDSEC ou ENDBLK; ended diz qual.
std::vector<Entity> Reader::entities(std::string_view stop, std::string_view& ended) {
    std::vector<Entity> out;
    Pair p;
    Entity* open = nullptr;
    bool inPolyline = false;
    while (next(p)) {
        if (p.code != 0) {
            if (open) open->pairs.push_back(p);
            continue;
        }
        if (p.value == stop || p.value == "ENDSEC" || p.value == "EOF") {
            ended = p.value;
            return out;
        }
        if (inPolyline && p.value == "VERTEX") {
            out.back().parts.push_back({p.value, {}, {}});
            open = &out.back().parts.back();
            continue;
        }
        if (p.value == "SEQEND") {
            inPolyline = false, open = nullptr;
            continue;
        }
        out.push_back({p.value, {}, {}});
        open = &out.back();
        inPolyline = p.value == "POLYLINE";
    }
    ended = "EOF";
    return out;
}

int Reader::layerOf(std::string_view name) {
    if (name.empty()) name = "0";
    if (const auto found = layers_.find(name); found != layers_.end()) return found->second;
    const int id = static_cast<int>(plan_.layers.size());
    plan_.layers.push_back({utf8(name), true, 0});
    layers_.emplace(std::string(name), id);
    return id;
}

std::vector<PlanPoint> Reader::arc(PlanPoint centre, double radius, double from, double sweep) {
    const int steps = std::clamp(static_cast<int>(std::ceil(std::abs(sweep) / (kPi / 24))), 2, 96);
    std::vector<PlanPoint> out;
    for (int i = 0; i <= steps; ++i) {
        const double t = from + sweep * i / steps;
        out.push_back({centre[0] + radius * std::cos(t), centre[1] + radius * std::sin(t)});
    }
    return out;
}

// Trecho curvo de polilinha: bulge = tangente de um quarto do ângulo.
void Reader::bulge(std::vector<PlanPoint>& out, PlanPoint a, PlanPoint b, double k) {
    const double dx = b[0] - a[0], dy = b[1] - a[1], chord = std::hypot(dx, dy);
    if (std::abs(k) < 1e-9 || !(chord > 0) || std::abs(k) > 1e6) {
        out.push_back(b);
        return;
    }
    const double sweep = 4 * std::atan(k), radius = chord / (2 * std::sin(sweep / 2)), up = radius * std::cos(sweep / 2);
    const PlanPoint centre{(a[0] + b[0]) / 2 - up * dy / chord, (a[1] + b[1]) / 2 + up * dx / chord};
    const auto points = arc(centre, std::abs(radius), std::atan2(a[1] - centre[1], a[0] - centre[0]), sweep);
    out.insert(out.end(), points.begin() + 1, points.end() - 1);
    out.push_back(b);
}

std::vector<PlanPoint> Reader::spline(const Entity& e) {
    std::vector<double> knots;
    std::vector<PlanPoint> control, through;
    std::vector<double> weights;
    for (const auto& p : e.pairs) {
        if (p.code == 40) knots.push_back(p.number());
        if (p.code == 41) weights.push_back(p.number());
        if (p.code == 10) control.push_back({p.number(), 0});
        if (p.code == 20 && !control.empty()) control.back()[1] = p.number();
        if (p.code == 11) through.push_back({p.number(), 0});
        if (p.code == 21 && !through.empty()) through.back()[1] = p.number();
    }
    const int degree = e.whole(71, 3);
    const std::size_t n = control.size();
    if (degree < 1 || degree > 10 || n < static_cast<std::size_t>(degree) + 1 || knots.size() != n + static_cast<std::size_t>(degree) + 1)
        return through.size() > 1 ? through : control;
    if (weights.size() != n) weights.assign(n, 1);
    const auto d = static_cast<std::size_t>(degree);
    std::vector<PlanPoint> out;
    const int steps = std::clamp(static_cast<int>(n) * 6, 12, 400);
    for (int i = 0; i <= steps; ++i) {  // de Boor
        const double t = knots[d] + (knots[n] - knots[d]) * i / steps;
        std::size_t k = d;
        while (k + 1 < n && t >= knots[k + 1]) ++k;
        std::vector<std::array<double, 3>> q;
        for (std::size_t j = 0; j <= d; ++j) {
            const double w = weights[j + k - d];
            q.push_back({control[j + k - d][0] * w, control[j + k - d][1] * w, w});
        }
        for (std::size_t r = 1; r <= d; ++r)
            for (std::size_t j = d; j >= r; --j) {
                const double low = knots[j + k - d], span = knots[j + 1 + k - r] - low, s = span > 0 ? (t - low) / span : 0;
                for (int c = 0; c < 3; ++c) q[j][static_cast<std::size_t>(c)] = (1 - s) * q[j - 1][static_cast<std::size_t>(c)] + s * q[j][static_cast<std::size_t>(c)];
            }
        if (q[d][2] != 0) out.push_back({q[d][0] / q[d][2], q[d][1] / q[d][2]});
    }
    return out;
}

void Reader::line(std::vector<PlanPoint> points, const Move& move, int layer, bool closed) {
    if (points.size() < 2) return;
    if (points_ + points.size() > kMostPoints) {
        plan_.cut = true;
        return;
    }
    for (auto& p : points) {
        p = move(p);
        if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || std::abs(p[0]) > 1e12 || std::abs(p[1]) > 1e12) return;
    }
    points_ += points.size();
    ++plan_.layers[static_cast<std::size_t>(layer)].items;
    plan_.lines.push_back({layer, closed, std::move(points)});
}

void Reader::add(const Entity& e, const Move& outer, int inherited, int depth) {
    if (e.whole(67) == 1 || e.whole(60) == 1 || plan_.cut) return;  // espaço do papel; invisível
    // Dentro de um bloco, a camada 0 é a da inserção.
    const auto name = e.text(8);
    const int layer = inherited >= 0 && (name.empty() || name == "0") ? inherited : layerOf(name);
    // Objetos desenhados "pelo avesso" (extrusão −Z) têm o X espelhado.
    Move move = outer;
    if (e.real(230, 1) < 0 && e.type != "LINE" && e.type != "ELLIPSE" && e.type != "SPLINE" && e.type != "MTEXT") move = outer * Move{-1, 0, 0, 1, 0, 0};
    const PlanPoint at{e.real(10), e.real(20)};
    const auto radians = [](double degrees) { return degrees * kPi / 180; };
    if (e.type == "LINE") line({at, {e.real(11), e.real(21)}}, move, layer);
    else if (e.type == "LWPOLYLINE") {
        std::vector<PlanPoint> corners;
        std::vector<double> bends;
        for (const auto& p : e.pairs) {
            if (p.code == 10) corners.push_back({p.number(), 0}), bends.push_back(0);
            if (p.code == 20 && !corners.empty()) corners.back()[1] = p.number();
            if (p.code == 42 && !bends.empty()) bends.back() = p.number();
        }
        if (corners.size() < 2) return;
        const bool closed = e.whole(70) & 1;
        std::vector<PlanPoint> out{corners.front()};
        for (std::size_t i = 0; i + 1 < corners.size(); ++i) bulge(out, corners[i], corners[i + 1], bends[i]);
        if (closed) bulge(out, corners.back(), corners.front(), bends.back());
        line(std::move(out), move, layer, closed);
    } else if (e.type == "POLYLINE") {
        const int flags = e.whole(70);
        if (flags & (16 | 64)) return;  // malhas 3D
        std::vector<PlanPoint> out;
        PlanPoint previous{}, first{};
        double bend = 0;
        for (const auto& v : e.parts) {
            if (v.whole(70) & 16) continue;  // ponto de controle de curva
            const PlanPoint p{v.real(10), v.real(20)};
            if (out.empty()) out.push_back(p), first = p;
            else bulge(out, previous, p, bend);
            previous = p, bend = v.real(42);
        }
        if (out.empty()) return;
        if (flags & 1) bulge(out, previous, first, bend);
        line(std::move(out), move, layer, flags & 1);
    } else if (e.type == "CIRCLE" || e.type == "ARC") {
        const double radius = std::abs(e.real(40));
        double from = 0, sweep = 2 * kPi;
        if (e.type == "ARC") {
            from = radians(e.real(50)), sweep = std::fmod(radians(e.real(51)) - from, 2 * kPi);
            if (sweep <= 0) sweep += 2 * kPi;
        }
        line(arc(at, radius, from, sweep), move, layer, e.type == "CIRCLE");
        plan_.centres.push_back(move(at));
    } else if (e.type == "ELLIPSE") {
        const double mx = e.real(11), my = e.real(21), ratio = e.real(40, 1) * (e.real(230, 1) < 0 ? -1 : 1);
        double from = e.real(41, 0), to = e.real(42, 2 * kPi);
        if (to <= from) to += 2 * kPi;
        std::vector<PlanPoint> out;
        const int steps = std::clamp(static_cast<int>((to - from) / (kPi / 32)), 8, 96);
        for (int i = 0; i <= steps; ++i) {
            const double t = from + (to - from) * i / steps, c = std::cos(t), s = std::sin(t) * ratio;
            out.push_back({at[0] + mx * c - my * s, at[1] + my * c + mx * s});
        }
        line(std::move(out), move, layer);
    } else if (e.type == "SPLINE") line(spline(e), move, layer);
    else if (e.type == "SOLID" || e.type == "TRACE" || e.type == "3DFACE") {
        const PlanPoint b{e.real(11), e.real(21)}, c{e.real(12), e.real(22)}, d{e.real(13, c[0]), e.real(23, c[1])};
        // Em SOLID o 3º e o 4º cantos vêm trocados.
        if (e.type == "3DFACE") line({at, b, c, d, at}, move, layer, true);
        else line({at, b, d, c, at}, move, layer, true);
    } else if (e.type == "TEXT" || e.type == "MTEXT" || e.type == "ATTRIB") {  // ATTRIB: o nome do eixo na bolinha
        if (e.type == "ATTRIB" && (e.whole(70) & 1)) return;  // atributo invisível
        std::string all;
        for (const auto& p : e.pairs)
            if (p.code == 3) all += p.value;
        all += e.text(1);
        PlanText t{layer, at, e.real(40) * outer.scale(), radians(e.real(50)), plain(utf8(all))};
        // O texto é desenhado a partir do canto de baixo, à esquerda. O AutoCAD grava esse canto mesmo no
        // texto centrado; outros programas só o ponto do alinhamento, e aí a largura é estimada.
        double left = 0, down = 0;
        if (e.type == "MTEXT") {
            if (e.real(11) != 0 || e.real(21) != 0) t.angle = std::atan2(e.real(21), e.real(11));
            const int place = std::clamp(e.whole(71, 1), 1, 9) - 1;
            left = place % 3 / 2.0, down = 1 - place / 3 / 2.0;
        } else if (const int across = e.whole(72), up = e.whole(e.type == "TEXT" ? 73 : 74); across || up) {
            const PlanPoint anchor{e.real(11), e.real(21)};
            const bool same = std::hypot(anchor[0] - at[0], anchor[1] - at[1]) < 1e-3 * e.real(40);
            if (same || (at[0] == 0 && at[1] == 0)) {
                t.at = anchor;
                left = across == 2 ? 1 : across == 1 || across == 4 ? 0.5 : 0;
                down = up == 3 ? 1 : up == 2 || across == 4 ? 0.5 : 0;
            }
        }
        const auto letters = std::count_if(t.text.begin(), t.text.end(), [](char c) { return (c & 0xC0) != 0x80; });
        const double dx = -left * 0.6 * static_cast<double>(letters) * e.real(40), dy = -down * e.real(40);
        t.at = {t.at[0] + dx * std::cos(t.angle) - dy * std::sin(t.angle), t.at[1] + dx * std::sin(t.angle) + dy * std::cos(t.angle)};
        const PlanPoint start = move(t.at), along = move({t.at[0] + std::cos(t.angle), t.at[1] + std::sin(t.angle)});
        t.at = start, t.angle = std::atan2(along[1] - start[1], along[0] - start[0]);
        if (!t.text.empty() && t.height > 0 && std::isfinite(start[0]) && std::isfinite(start[1]) && plan_.texts.size() < 50000) {
            ++plan_.layers[static_cast<std::size_t>(layer)].items;
            plan_.texts.push_back(std::move(t));
        }
    } else if (e.type == "INSERT" || e.type.ends_with("DIMENSION")) {
        const auto found = blocks_.find(e.text(2));
        if (found == blocks_.end() || depth > 12 || ++inserted_ > 400000) return;
        if (e.type != "INSERT") {  // a cota já vem desenhada, no lugar
            for (const auto& part : found->second.entities) add(part, outer, layer, depth + 1);
            return;
        }
        const double sx = e.real(41, 1), sy = e.real(42, 1), turn = radians(e.real(50)), c = std::cos(turn), s = std::sin(turn);
        const int columns = std::clamp(e.whole(70, 1), 1, 1000), rows = std::clamp(e.whole(71, 1), 1, 1000);
        const PlanPoint base = found->second.base;
        for (int row = 0; row < rows && !plan_.cut; ++row)
            for (int column = 0; column < columns && !plan_.cut; ++column) {
                const double ox = column * e.real(44), oy = row * e.real(45);
                const Move place{c * sx, s * sx, -s * sy, c * sy, at[0] + c * ox - s * oy, at[1] + s * ox + c * oy};
                const Move whole = move * place * Move{1, 0, 0, 1, -base[0], -base[1]};
                for (const auto& part : found->second.entities) add(part, whole, layer, depth + 1);
            }
    }
}

Plan Reader::read() {
    constexpr std::string_view binary = "AutoCAD Binary DXF";
    if (text_.substr(0, binary.size()) == binary)
        throw std::runtime_error("Este DXF é binário. No programa de desenho, salve de novo como DXF em texto (ASCII).");
    if (text_.substr(0, 4) == "AC10")
        throw std::runtime_error("Este arquivo é um DWG. No programa de desenho, use Salvar como e escolha DXF.");
    if (text_.substr(0, 3) == "\xEF\xBB\xBF") text_.remove_prefix(3);
    Pair p;
    std::vector<Entity> model;
    std::map<std::string, bool, std::less<>> hidden;
    int declared = 0;
    bool sections = false;
    while (next(p)) {
        if (p.code == 0 && p.value == "EOF") break;
        if (p.code != 0 || p.value != "SECTION") continue;
        if (!next(p)) break;
        sections = true;
        if (p.value == "HEADER") {
            std::string_view variable;
            while (next(p) && !(p.code == 0 && p.value == "ENDSEC")) {
                if (p.code == 9) variable = trimmed(p.value);
                else if (variable == "$INSUNITS" && p.code == 70) declared = p.integer();
            }
        } else if (p.value == "TABLES") {
            std::string_view ended;
            for (const auto& e : entities("ENDSEC", ended))
                if (e.type == "LAYER") hidden[std::string(e.text(2))] = e.whole(62, 7) < 0 || (e.whole(70) & 1);
        } else if (p.value == "BLOCKS") {
            while (next(p) && !(p.code == 0 && p.value == "ENDSEC")) {
                if (p.code != 0 || p.value != "BLOCK") continue;
                Entity head;
                while (next(p) && p.code != 0) head.pairs.push_back(p);
                back_ = p;
                Block block;
                block.base = {head.real(10), head.real(20)};
                std::string_view ended;
                block.entities = entities("ENDBLK", ended);
                blocks_.insert_or_assign(std::string(head.text(2)), std::move(block));
                if (ended == "ENDSEC") break;
            }
        } else if (p.value == "ENTITIES") {
            std::string_view ended;
            model = entities("ENDSEC", ended);
        }
    }
    if (!sections) throw std::runtime_error("Este arquivo não é um DXF.");
    for (const auto& e : model) add(e, {}, -1, 0);
    if (plan_.lines.empty()) throw std::runtime_error("O DXF não tem linhas no espaço do modelo.");
    for (auto& [name, id] : layers_)
        if (const auto found = hidden.find(name); found != hidden.end()) plan_.layers[static_cast<std::size_t>(id)].shown = !found->second;

    // Um rabisco esquecido longe não pode decidir o tamanho: a caixa ignora 1% dos pontos de cada lado
    // quando eles estão muito fora do resto.
    std::vector<double> xs, ys;
    for (const bool any : {false, true}) {
        for (const auto& l : plan_.lines)
            if (any || plan_.layers[static_cast<std::size_t>(l.layer)].shown)
                for (const auto& q : l.points) xs.push_back(q[0]), ys.push_back(q[1]);
        if (!xs.empty()) break;
    }
    const auto range = [](std::vector<double>& v) {
        std::sort(v.begin(), v.end());
        const std::size_t trim = v.size() / 100;
        double low = v.front(), high = v.back();
        const double inner = v[v.size() - 1 - trim] - v[trim];
        if (v[trim] - low > inner) low = v[trim];
        if (high - v[v.size() - 1 - trim] > inner) high = v[v.size() - 1 - trim];
        return std::pair(low, high);
    };
    std::tie(plan_.low[0], plan_.high[0]) = range(xs), std::tie(plan_.low[1], plan_.high[1]) = range(ys);

    // A unidade declarada só vale se der o tamanho de um prédio. Polegadas e pés não contam: é o que o
    // modelo padrão do AutoCAD em inglês grava, qualquer que seja a unidade em que se desenhou.
    const double size = std::max(plan_.high[0] - plan_.low[0], plan_.high[1] - plan_.low[1]);
    const auto building = [size](double metres) { return size * metres >= 3 && size * metres <= 400; };
    const std::map<int, double> units{{4, 0.001}, {5, 0.01}, {6, 1}, {14, 0.1}};
    if (const auto found = units.find(declared); found != units.end() && building(found->second)) plan_.metres = found->second;
    else {
        plan_.guessed = true;
        // Entre metro, centímetro e milímetro, a que deixa o desenho mais perto do tamanho de um prédio comum.
        double best = std::numeric_limits<double>::infinity();
        for (const double metres : {1.0, 0.01, 0.001})
            if (const double off = std::abs(std::log(std::max(size, 1e-9) * metres / 25)); off < best) best = off, plan_.metres = metres;
    }
    return std::move(plan_);
}
}

Plan readPlan(const std::string& content) { return Reader(content).read(); }

std::string unitName(double metres) {
    const std::pair<double, const char*> names[] = {{0.001, "mm"}, {0.01, "cm"}, {0.1, "dm"}, {1, "m"}, {0.0254, "pol"}, {0.3048, "pés"}};
    for (const auto& [value, name] : names)
        if (std::abs(metres / value - 1) < 1e-6) return name;
    return "";
}

long long PlanSnap::cell(double x, double y) const {
    const auto index = [this](double d) { return static_cast<long long>(std::clamp(std::floor(d / size_), -1e9, 1e9)); };
    return index(x - plan_.low[0]) * 1'000'003LL + index(y - plan_.low[1]);
}

PlanSnap::PlanSnap(const Plan& plan, double small) : plan_(plan) {
    const double span = std::max({plan.high[0] - plan.low[0], plan.high[1] - plan.low[1], 1e-9});
    size_ = span / 200;
    for (const auto& l : plan.lines) {
        for (std::size_t i = 0; i + 1 < l.points.size(); ++i) segments_.push_back({l.points[i], l.points[i + 1], l.layer});
        // Pilar: retângulo pequeno e fechado (marcado como tal ou com a ponta sobre o começo).
        const bool shut = std::hypot(l.points.front()[0] - l.points.back()[0], l.points.front()[1] - l.points.back()[1]) < 1e-6 * span;
        if (l.points.size() != 5 || !shut) continue;
        const auto& p = l.points;
        const double u = std::hypot(p[1][0] - p[0][0], p[1][1] - p[0][1]), v = std::hypot(p[2][0] - p[1][0], p[2][1] - p[1][1]);
        const double skew = std::hypot(p[0][0] + p[2][0] - p[1][0] - p[3][0], p[0][1] + p[2][1] - p[1][1] - p[3][1]);
        if (std::max(u, v) <= small && skew < 0.02 * std::max(u, v) && std::min(u, v) > 0.02 * std::max(u, v))
            centres_.push_back({{(p[0][0] + p[2][0]) / 2, (p[0][1] + p[2][1]) / 2}, l.layer});
    }
    for (const auto& c : plan.centres)
        if (std::isfinite(c[0]) && std::isfinite(c[1])) centres_.push_back({c, -1});
    for (std::size_t i = 0; i < segments_.size(); ++i) {
        const auto& s = segments_[i];
        // Fora da caixa não há o que apontar; e uma linha absurda não pode encher a memória.
        const double length = std::hypot(s.b[0] - s.a[0], s.b[1] - s.a[1]);
        const int steps = static_cast<int>(std::min(std::ceil(length / (size_ / 2)), 4000.0));
        long long last = std::numeric_limits<long long>::min();
        for (int k = 0; k <= steps; ++k) {
            const double t = steps ? static_cast<double>(k) / steps : 0;
            const long long c = cell(s.a[0] + t * (s.b[0] - s.a[0]), s.a[1] + t * (s.b[1] - s.a[1]));
            if (c != last) cells_[c].push_back(static_cast<int>(i)), last = c;
        }
    }
    for (std::size_t i = 0; i < centres_.size(); ++i) middles_[cell(centres_[i].at[0], centres_[i].at[1])].push_back(static_cast<int>(i));
}

std::optional<PlanSnap::Hit> PlanSnap::nearest(PlanPoint p, double radius, const std::set<std::string>& hidden) const {
    std::vector<char> off(plan_.layers.size(), 0);
    for (std::size_t i = 0; i < off.size(); ++i) off[i] = hidden.count(plan_.layers[i].name) > 0;
    // Longe demais no zoom, "perto" seria a planta inteira: não gruda em nada.
    const int reach = static_cast<int>(std::ceil(radius / size_)) + 1;
    if (reach > 12) return {};
    std::vector<int> near;
    std::optional<Hit> best;
    double closest = radius;
    const auto offer = [&](PlanPoint q, Kind kind) {
        // Empate técnico: o centro e o cruzamento dizem mais que uma ponta qualquer.
        const double d = std::hypot(q[0] - p[0], q[1] - p[1]) * (kind == Kind::Centre ? 0.9 : kind == Kind::Crossing ? 0.98 : 1);
        if (d < closest) closest = d, best = Hit{q, kind};
    };
    for (int i = -reach; i <= reach; ++i)
        for (int j = -reach; j <= reach; ++j) {
            const long long c = cell(p[0] + i * size_, p[1] + j * size_);
            if (const auto found = cells_.find(c); found != cells_.end())
                for (int id : found->second) {
                    const auto& s = segments_[static_cast<std::size_t>(id)];
                    if (off[static_cast<std::size_t>(s.layer)]) continue;
                    offer(s.a, Kind::End), offer(s.b, Kind::End);
                    // Só as linhas que passam pelo círculo do cursor podem se cruzar nele.
                    const double dx = s.b[0] - s.a[0], dy = s.b[1] - s.a[1], length = dx * dx + dy * dy;
                    const double t = length > 0 ? std::clamp(((p[0] - s.a[0]) * dx + (p[1] - s.a[1]) * dy) / length, 0.0, 1.0) : 0;
                    if (std::hypot(s.a[0] + t * dx - p[0], s.a[1] + t * dy - p[1]) <= radius) near.push_back(id);
                }
            if (const auto found = middles_.find(c); found != middles_.end())
                for (int id : found->second) {
                    const auto& m = centres_[static_cast<std::size_t>(id)];
                    if (m.layer < 0 || !off[static_cast<std::size_t>(m.layer)]) offer(m.at, Kind::Centre);
                }
        }
    std::sort(near.begin(), near.end());
    near.erase(std::unique(near.begin(), near.end()), near.end());
    if (near.size() > 200) return best;  // hachura: cruzamentos demais para significar algo
    for (std::size_t i = 0; i < near.size(); ++i)
        for (std::size_t j = i + 1; j < near.size(); ++j) {
            const auto &s = segments_[static_cast<std::size_t>(near[i])], &r = segments_[static_cast<std::size_t>(near[j])];
            const double ux = s.b[0] - s.a[0], uy = s.b[1] - s.a[1], vx = r.b[0] - r.a[0], vy = r.b[1] - r.a[1], cross = ux * vy - uy * vx;
            if (std::abs(cross) <= 1e-9 * std::hypot(ux, uy) * std::hypot(vx, vy)) continue;
            const double wx = r.a[0] - s.a[0], wy = r.a[1] - s.a[1], t = (wx * vy - wy * vx) / cross, w = (wx * uy - wy * ux) / cross;
            if (t >= -1e-9 && t <= 1 + 1e-9 && w >= -1e-9 && w <= 1 + 1e-9) offer({s.a[0] + t * ux, s.a[1] + t * uy}, Kind::Crossing);
        }
    return best;
}
}
