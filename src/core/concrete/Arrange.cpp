#include "core/concrete/Arrange.h"

#include "core/concrete/Formulas.h"

#include <algorithm>
#include <cmath>

namespace viga::concrete {
namespace {
constexpr double kSame = 1e-9;

struct Row {
    std::vector<Slot> bars;  // cantos, depois aos pares para dentro
    std::vector<int> units;   // tamanho de cada par
    bool tight = false;
};

// Uma camada na alma: diameters traz os cantos e depois as de dentro. Vazia se não couber.
Row rowOf(const BarSpace& s, const std::vector<double>& diameters) {
    Row out;
    const int n = static_cast<int>(diameters.size());
    const double from = s.cover + s.stirrup, free = s.bw - 2 * from;
    double sum = 0, thickest = 0;
    for (double d : diameters) sum += d, thickest = std::max(thickest, d);
    if (n == 1) {
        if (sum > free + kSame) return out;
        out.bars.push_back({diameters[0], from + diameters[0] / 2});
        out.units = {1};
        return out;
    }
    const double gap = s.clear(thickest), equal = (free - sum) / (n - 1), wide = std::max(gap, s.passage);
    if (equal < gap - kSame) return out;
    out.tight = n == 2 && equal < s.passage - kSame;
    // Sem espaço igual para o vibrador, as barras se encostam nos lados e deixam o vão no meio.
    const double apart = n == 2 || equal >= wide - kSame ? equal : gap;
    if (free - sum - (n - 2) * apart < (n == 2 ? gap : wide) - kSame) return {};
    double left = from, right = s.bw - from;
    std::vector<double> at(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        const double d = diameters[static_cast<std::size_t>(i)];
        if (i % 2 == 0) at[static_cast<std::size_t>(i)] = left + d / 2, left += d + apart;
        else at[static_cast<std::size_t>(i)] = right - d / 2, right -= d + apart;
    }
    for (int i = 0; i < n; ++i) out.bars.push_back({diameters[static_cast<std::size_t>(i)], at[static_cast<std::size_t>(i)]});
    for (int i = 0; i < n; i += 2) out.units.push_back(std::min(2, n - i));
    return out;
}

// Junta as camadas: a primeira como row; as outras, no prumo dela, a partir das pernas.
BarPattern stack(const BarSpace& s, const Row& row, const std::vector<int>& above, double thin) {
    BarPattern out;
    out.tight = row.tight;
    double level = s.cover + s.stirrup, thickest = 0;
    const auto unit = [&](const std::vector<Slot>& bars, int layer) {
        for (Slot slot : bars) {
            slot.layer = layer, slot.edge = level + slot.diameter / 2;
            out.edge += barArea(slot.diameter) * slot.edge;
            out.area += barArea(slot.diameter);
            thickest = std::max(thickest, slot.diameter);
            out.bars.push_back(slot);
        }
        out.count.push_back(static_cast<int>(out.bars.size())), out.reach.push_back(out.area);
    };
    std::size_t next = 0;
    for (int size : row.units) {
        unit({row.bars.begin() + static_cast<std::ptrdiff_t>(next), row.bars.begin() + static_cast<std::ptrdiff_t>(next) + size}, 1);
        next += static_cast<std::size_t>(size);
    }
    out.layers = 1;
    for (int n : above) {
        level += thickest + s.between(std::max(thickest, thin)), thickest = 0;
        ++out.layers;
        for (int i = 0; i < n; i += 2) {
            std::vector<Slot> pair;
            for (int k = i; k < std::min(i + 2, n); ++k) {
                Slot slot = row.bars[static_cast<std::size_t>(k)];
                // Nas pernas do estribo a barra encosta nele, qualquer que seja a bitola.
                if (k < 2) slot.across = k == 0 ? s.cover + s.stirrup + thin / 2 : s.bw - s.cover - s.stirrup - thin / 2;
                slot.diameter = thin;
                pair.push_back(slot);
            }
            unit(pair, out.layers);
        }
    }
    if (out.area > 0) out.edge /= out.area;
    return out;
}

// Acrescenta à primeira camada barras na mesa, fora da alma.
void spread(const BarSpace& s, Row& row, double diameter, int n) {
    const int sides = (n + 1) / 2;
    for (int i = 0; i < n; ++i) {
        const double out = (i / 2 + 1) * (s.outstand - s.cover + s.stirrup) / (sides + 0.5);
        row.bars.push_back({diameter, i % 2 == 0 ? -out : s.bw + out, 0, 1, false});
    }
    for (int i = 0; i < n; i += 2) row.units.push_back(std::min(2, n - i));
}

int outsidePerSide(const BarSpace& s, double diameter) {
    if (!(s.outstand > 0)) return 0;
    return std::max(0, static_cast<int>(std::floor((s.outstand - s.cover + s.stirrup) / (diameter + s.clear(diameter)) + 1e-9)));
}
}

double BarSpace::clear(double diameter) const { return std::max({0.02, diameter, 1.2 * aggregate}); }
double BarSpace::between(double diameter) const { return std::max({0.02, diameter, 0.5 * aggregate}); }

int barsInRow(const BarSpace& space, double diameter) {
    int n = 1;
    while (n < (space.most > 0 ? space.most : 40) && !rowOf(space, std::vector<double>(static_cast<std::size_t>(n) + 1, diameter)).bars.empty()) ++n;
    return n;
}

std::vector<BarPattern> patternsOf(const BarSpace& space, double diameter, int n) {
    const int web = barsInRow(space, diameter);
    if (web < 2 || n < 1) return {};
    const int first = web + 2 * outsidePerSide(space, diameter);
    std::vector<std::vector<int>> rows;
    if (n <= first) {
        rows = {{n}};
    } else if (n <= first + web) {
        const int rest = n - first;
        // Uma barra só na 2ª camada: melhor tirar uma da primeira e amarrar as duas nas pernas.
        if (rest == 1 && first - 1 >= 2) rows.push_back({first - 1, 2});
        rows.push_back({first, rest});
    } else if (n <= first + 2 * web) {
        const int rest = n - first - web;
        if (rest == 1 && web - 1 >= 2) rows.push_back({first, web - 1, 2});
        rows.push_back({first, web, rest});
    }
    std::vector<BarPattern> out;
    for (const auto& split : rows) {
        const int inside = std::min(split[0], web);
        Row row = rowOf(space, std::vector<double>(static_cast<std::size_t>(inside), diameter));
        if (row.bars.empty()) continue;
        if (split[0] > inside) spread(space, row, diameter, split[0] - inside);
        out.push_back(stack(space, row, {split.begin() + 1, split.end()}, diameter));
    }
    return out;
}

std::vector<BarPattern> mixedPatterns(const BarSpace& space, double thick, double thin) {
    std::vector<BarPattern> out;
    // Grossas nos cantos e finas entre elas.
    for (int inside = 1; inside < (space.most > 0 ? space.most - 1 : 40); ++inside) {
        std::vector<double> diameters{thick, thick};
        diameters.insert(diameters.end(), static_cast<std::size_t>(inside), thin);
        const Row row = rowOf(space, diameters);
        if (row.bars.empty()) break;
        out.push_back(stack(space, row, {}, thin));
    }
    // Grossas na primeira camada e finas na segunda.
    const int web = barsInRow(space, thick);
    for (int first = 2; first <= web; ++first) {
        const Row row = rowOf(space, std::vector<double>(static_cast<std::size_t>(first), thick));
        for (int second = 2; second <= first; ++second) out.push_back(stack(space, row, {second}, thin));
    }
    std::stable_sort(out.begin(), out.end(), [](const BarPattern& a, const BarPattern& b) { return a.area < b.area - 1e-12; });
    return out;
}
}
