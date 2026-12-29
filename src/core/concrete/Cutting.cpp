#include "core/concrete/Cutting.h"

#include "core/concrete/Formulas.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <random>

namespace viga::concrete {
namespace {
using Counts = std::vector<int>;  // quantos cortes de cada medida

struct Problem {
    int stock = 0;
    std::vector<int> length;  // decrescente
    std::size_t size() const { return length.size(); }
    int used(const Counts& c) const {
        int sum = 0;
        for (std::size_t i = 0; i < size(); ++i) sum += c[i] * length[i];
        return sum;
    }
};

// Quanto ainda se pode procurar, em contas feitas e não em segundos: assim o plano é o mesmo
// em qualquer computador, rápido ou lento, e em todas as vezes.
struct Budget {
    long long left = 0;
    void spend(std::size_t work) { left -= static_cast<long long>(work); }
    bool over() const { return left <= 0; }
};
// Por volta de 1,5 s num computador comum, para cada bitola.
constexpr long long kWork = 1'500'000'000;

// O corte de maior valor em uma barra, sem passar da demanda de cada medida (mochila).
double bestPattern(const Problem& p, const Counts& demand, const std::vector<double>& value, Counts& out, Budget& budget) {
    struct Lot { std::size_t item; int count; };
    std::vector<Lot> lots;
    for (std::size_t i = 0; i < p.size(); ++i) {
        if (value[i] <= 1e-12) continue;
        int left = std::min(demand[i], p.stock / p.length[i]);
        for (int k = 1; left > 0; k *= 2) {
            const int n = std::min(k, left);
            lots.push_back({i, n});
            left -= n;
        }
    }
    const auto width = static_cast<std::size_t>(p.stock) + 1;
    budget.spend(lots.size() * width);
    std::vector<double> best(width, 0);
    std::vector<char> taken(lots.size() * width, 0);
    for (std::size_t j = 0; j < lots.size(); ++j) {
        const int weight = lots[j].count * p.length[lots[j].item];
        const double worth = lots[j].count * value[lots[j].item];
        for (int c = p.stock; c >= weight; --c) {
            const double candidate = best[static_cast<std::size_t>(c - weight)] + worth;
            if (candidate > best[static_cast<std::size_t>(c)] + 1e-13)
                best[static_cast<std::size_t>(c)] = candidate, taken[j * width + static_cast<std::size_t>(c)] = 1;
        }
    }
    out.assign(p.size(), 0);
    int c = p.stock;
    for (std::size_t j = lots.size(); j-- > 0;)
        if (taken[j * width + static_cast<std::size_t>(c)])
            out[lots[j].item] += lots[j].count, c -= lots[j].count * p.length[lots[j].item];
    return best.back();
}

struct Relaxed {
    std::vector<std::pair<Counts, double>> patterns;
    double bound = 0;  // limite inferior válido mesmo se parar antes do ótimo
};

// Relaxação linear por geração de colunas: simplex revisado com a inversa da base.
Relaxed relax(const Problem& whole, const Counts& demand, Budget& budget) {
    // Só as medidas ainda pedidas.
    std::vector<std::size_t> active;
    for (std::size_t i = 0; i < whole.size(); ++i)
        if (demand[i] > 0) active.push_back(i);
    Problem p{whole.stock, {}};
    Counts need;
    for (std::size_t i : active) p.length.push_back(whole.length[i]), need.push_back(demand[i]);
    const std::size_t m = p.size();
    std::vector<Counts> basis(m, Counts(m, 0));
    std::vector<double> x(m), inverse(m * m, 0);
    for (std::size_t i = 0; i < m; ++i) {
        const int fit = std::min(need[i], p.stock / p.length[i]);
        basis[i][i] = fit;
        x[i] = static_cast<double>(need[i]) / fit;
        inverse[i * m + i] = 1.0 / fit;
    }
    Relaxed out;
    std::vector<double> dual(m), column(m);
    for (int round = 0; round < 20000; ++round) {
        std::fill(dual.begin(), dual.end(), 0.0);
        for (std::size_t r = 0; r < m; ++r)
            for (std::size_t c = 0; c < m; ++c) dual[c] += inverse[r * m + c];
        Counts entering;
        const double value = bestPattern(p, need, dual, entering, budget);
        // Limite de Farley: preços divididos pelo maior valor de uma barra são viáveis no dual.
        double priced = 0;
        for (std::size_t i = 0; i < m; ++i) priced += std::max(dual[i], 0.0) * need[i];
        if (value > 0) out.bound = std::max(out.bound, priced / std::max(value, 1.0));
        if (value <= 1 + 1e-9 || budget.over()) break;
        for (std::size_t r = 0; r < m; ++r) {
            column[r] = 0;
            for (std::size_t c = 0; c < m; ++c) column[r] += inverse[r * m + c] * entering[c];
        }
        std::size_t leaving = m;
        double step = 0;
        for (std::size_t r = 0; r < m; ++r)
            if (column[r] > 1e-9 && (leaving == m || x[r] / column[r] < step - 1e-12)) leaving = r, step = x[r] / column[r];
        if (leaving == m) break;
        for (std::size_t r = 0; r < m; ++r) x[r] = std::max(0.0, x[r] - step * column[r]);
        x[leaving] = step;
        const double pivot = column[leaving];
        for (std::size_t c = 0; c < m; ++c) inverse[leaving * m + c] /= pivot;
        for (std::size_t r = 0; r < m; ++r) {
            if (r == leaving || column[r] == 0) continue;
            const double factor = column[r];
            for (std::size_t c = 0; c < m; ++c) inverse[r * m + c] -= factor * inverse[leaving * m + c];
        }
        basis[leaving] = std::move(entering);
    }
    for (std::size_t r = 0; r < m; ++r) {
        if (x[r] <= 1e-9) continue;
        Counts full(whole.size(), 0);
        for (std::size_t i = 0; i < m; ++i) full[active[i]] = basis[r][i];
        out.patterns.emplace_back(std::move(full), x[r]);
    }
    return out;
}

bool finished(const Counts& demand) {
    return std::all_of(demand.begin(), demand.end(), [](int n) { return n <= 0; });
}

using Bars = std::vector<Counts>;

// A barra mais cheia que as medidas restantes permitem, uma de cada vez; no empate, as
// mais compridas. Com weights, embaralha as preferências.
Bars fill(const Problem& p, Counts demand, Budget& budget, const std::vector<double>* weights = nullptr) {
    Bars out;
    std::vector<double> value(p.size());
    for (std::size_t i = 0; i < p.size(); ++i) {
        const double size = static_cast<double>(p.length[i]) / p.stock;
        value[i] = weights ? size * (*weights)[i] : size * (1 + 1e-4 * size);
    }
    while (!finished(demand)) {
        Counts bar;
        bestPattern(p, demand, value, bar, budget);
        int times = 1 << 30;
        for (std::size_t i = 0; i < p.size(); ++i)
            if (bar[i]) times = std::min(times, demand[i] / bar[i]);
        for (int t = 0; t < std::max(times, 1); ++t) out.push_back(bar);
        for (std::size_t i = 0; i < p.size(); ++i) demand[i] -= std::max(times, 1) * bar[i];
    }
    return out;
}

// A maior primeiro, na barra mais cheia em que couber.
Bars bestFit(const Problem& p, const Counts& demand) {
    Bars out;
    std::vector<int> room;
    for (std::size_t i = 0; i < p.size(); ++i)
        for (int n = 0; n < demand[i]; ++n) {
            std::size_t chosen = out.size();
            for (std::size_t b = 0; b < out.size(); ++b)
                if (room[b] >= p.length[i] && (chosen == out.size() || room[b] < room[chosen])) chosen = b;
            if (chosen == out.size()) out.emplace_back(p.size(), 0), room.push_back(p.stock);
            ++out[chosen][i], room[chosen] -= p.length[i];
        }
    return out;
}

// Mergulho: fica com a parte inteira da relaxação e resolve de novo o que falta; quando
// nada é inteiro, arredonda para cima o corte mais usado.
Bars dive(const Problem& p, Counts demand, Relaxed relaxed, Budget& budget) {
    Bars out;
    while (!finished(demand)) {
        if (relaxed.patterns.empty()) relaxed = relax(p, demand, budget);
        std::sort(relaxed.patterns.begin(), relaxed.patterns.end(), [](const auto& a, const auto& b) {
            return a.second - std::floor(a.second) > b.second - std::floor(b.second);
        });
        bool any = false;
        const auto take = [&](const Counts& pattern) {
            // Corta só o que ainda falta.
            Counts bar(p.size(), 0);
            bool useful = false;
            for (std::size_t i = 0; i < p.size(); ++i)
                bar[i] = std::min(pattern[i], demand[i]), useful = useful || bar[i] > 0;
            if (!useful) return;
            for (std::size_t i = 0; i < p.size(); ++i) demand[i] -= bar[i];
            out.push_back(std::move(bar));
            any = true;
        };
        for (const auto& [pattern, times] : relaxed.patterns)
            for (int t = 0; t < static_cast<int>(std::floor(times + 1e-7)); ++t) take(pattern);
        if (!any) take(relaxed.patterns.front().first);
        relaxed.patterns.clear();
        if (budget.over()) {
            for (auto& bar : fill(p, demand, budget)) out.push_back(std::move(bar));
            break;
        }
    }
    return out;
}

// Entre planos com as mesmas barras, vale o que junta a sobra em poucas pontas compridas.
double concentration(const Problem& p, const Bars& bars) {
    double sum = 0;
    for (const auto& bar : bars) {
        const double left = p.stock - p.used(bar);
        sum += left * left;
    }
    return sum;
}

// Troca de lugar o que couber, para esvaziar as barras mais vazias e encher as outras.
void gather(const Problem& p, Bars& bars, Budget& budget) {
    std::vector<int> room;
    for (const auto& bar : bars) room.push_back(p.stock - p.used(bar));
    std::vector<std::size_t> order(bars.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return room[a] > room[b]; });
    if (order.size() > 400) order.resize(400);
    for (std::size_t source : order)
        for (std::size_t i = 0; i < p.size(); ++i)
            while (bars[source][i] > 0) {
                std::size_t target = bars.size();
                budget.spend(bars.size());
                for (std::size_t b = 0; b < bars.size(); ++b)
                    if (b != source && room[b] >= p.length[i] && room[b] <= room[source] &&
                        (target == bars.size() || room[b] < room[target]))
                        target = b;
                if (target == bars.size()) break;
                --bars[source][i], ++bars[target][i];
                room[source] += p.length[i], room[target] -= p.length[i];
            }
    std::erase_if(bars, [](const Counts& bar) { return finished(bar); });
}
}

long long CutPlan::used() const { return static_cast<long long>(stock) * bars - left(); }

long long CutPlan::left() const {
    long long out = 0;
    for (const auto& pattern : patterns) out += static_cast<long long>(pattern.left) * pattern.times;
    return out;
}

CutPlan planCuts(const std::vector<Cut>& cuts, int stock) {
    CutPlan out;
    out.stock = stock;
    std::map<int, int, std::greater<>> merged;
    for (const auto& cut : cuts)
        if (cut.quantity > 0 && cut.length > 0 && cut.length <= stock) merged[cut.length] += cut.quantity;
    if (merged.empty()) return out;
    Problem p{stock, {}};
    Counts demand;
    long long total = 0;
    for (const auto& [length, quantity] : merged)
        p.length.push_back(length), demand.push_back(quantity), total += static_cast<long long>(length) * quantity;

    Budget budget{kWork};
    const Relaxed relaxed = relax(p, demand, budget);
    // Duas medidas acima da metade não dividem a mesma barra.
    int large = 0;
    for (std::size_t i = 0; i < p.size(); ++i)
        if (2 * p.length[i] > stock) large += demand[i];
    out.bound = std::max({static_cast<int>(std::ceil(relaxed.bound - 1e-6)), large,
                          static_cast<int>((total + stock - 1) / stock)});

    Bars best = dive(p, demand, relaxed, budget);
    const auto consider = [&](Bars bars) {
        gather(p, bars, budget);
        if (bars.size() < best.size() ||
            (bars.size() == best.size() && concentration(p, bars) > concentration(p, best)))
            best = std::move(bars);
    };
    gather(p, best, budget);
    consider(fill(p, demand, budget));
    if (std::accumulate(demand.begin(), demand.end(), 0LL) < 20000) consider(bestFit(p, demand));
    // Se ainda não chegou ao limite, insiste no que a parte inteira da relaxação deixa.
    if (static_cast<int>(best.size()) > out.bound) {
        Bars kept;
        Counts rest = demand;
        for (const auto& [pattern, times] : relaxed.patterns)
            for (int t = 0; t < static_cast<int>(std::floor(times + 1e-7)); ++t) {
                bool fits = true;
                for (std::size_t i = 0; i < p.size(); ++i) fits = fits && pattern[i] <= rest[i];
                if (!fits) break;
                for (std::size_t i = 0; i < p.size(); ++i) rest[i] -= pattern[i];
                kept.push_back(pattern);
            }
        std::mt19937 random(1);  // sempre a mesma sequência
        std::vector<double> weights(p.size());
        for (int attempt = 0; attempt < 400 && static_cast<int>(best.size()) > out.bound && !budget.over();
             ++attempt) {
            for (auto& w : weights) w = 1 + 0.25 * static_cast<double>(random() % 1000) / 1000 / (1 + attempt % 7);
            // Às vezes desmancha também parte do que era inteiro.
            Bars bars = kept;
            Counts open = rest;
            const std::size_t undo = std::min<std::size_t>(bars.size(), static_cast<std::size_t>(attempt % 5) * 2);
            for (std::size_t k = 0; k < undo; ++k) {
                const std::size_t at = random() % bars.size();
                for (std::size_t i = 0; i < p.size(); ++i) open[i] += bars[at][i];
                bars.erase(bars.begin() + static_cast<std::ptrdiff_t>(at));
            }
            for (auto& bar : fill(p, open, budget, &weights)) bars.push_back(std::move(bar));
            consider(std::move(bars));
        }
    }

    out.bars = static_cast<int>(best.size());
    std::map<Counts, int> same;
    for (const auto& bar : best) ++same[bar];
    for (const auto& [bar, times] : same) {
        Pattern pattern;
        pattern.times = times;
        pattern.left = stock - p.used(bar);
        for (std::size_t i = 0; i < p.size(); ++i)
            if (bar[i]) pattern.cuts.push_back({p.length[i], bar[i]});
        out.patterns.push_back(std::move(pattern));
    }
    std::stable_sort(out.patterns.begin(), out.patterns.end(), [](const Pattern& a, const Pattern& b) {
        return a.times != b.times ? a.times > b.times : a.left < b.left;
    });
    return out;
}

std::vector<int> pieces(const Piece& piece, int stock) {
    const auto up = [](double metres) { return static_cast<int>(std::ceil(metres * 100 - 1e-6)); };
    const int length = up(piece.length), lap = std::min(up(piece.lap), stock / 2);
    if (length <= stock) return {length};
    const int step = stock - lap, whole = (length - stock + step - 1) / step;
    std::vector<int> out(static_cast<std::size_t>(whole), stock);
    out.push_back(length - whole * step);
    return out;
}

std::vector<CutGroup> cutting(const std::vector<Piece>& schedule, double stock) {
    const int bar = static_cast<int>(std::lround(stock * 100));
    struct Collected {
        std::map<int, CutLine, std::greater<>> lines[2];
        double net = 0, diameter = 0;
        int spliced = 0;
    };
    std::map<std::pair<long, int>, Collected> groups;
    for (const auto& piece : schedule) {
        auto& group = groups[{std::lround(piece.diameter * 1e4), piece.grade}];
        group.diameter = piece.diameter;
        group.net += piece.mass();
        const auto parts = pieces(piece, bar);
        if (parts.size() > 1) group.spliced += piece.quantity;
        const std::string mark = piece.place + " N" + std::to_string(piece.number);
        for (int length : parts) {
            auto& line = group.lines[piece.stirrup()][length];
            line.length = length, line.stirrup = piece.stirrup();
            line.quantity += piece.quantity;
            if (std::find(line.marks.begin(), line.marks.end(), mark) == line.marks.end()) line.marks.push_back(mark);
        }
    }
    std::vector<CutGroup> out;
    for (auto& [key, group] : groups) {
        CutGroup item;
        item.diameter = group.diameter, item.grade = key.second;
        item.spliced = group.spliced, item.netMass = group.net;
        std::vector<Cut> cuts;
        for (int k : {0, 1})
            for (auto& [length, line] : group.lines[k]) {
                cuts.push_back({length, line.quantity});
                (k ? item.stirrups : item.bars).push_back(std::move(line));
            }
        item.plan = planCuts(cuts, bar);
        item.boughtMass = item.plan.bars * stock * barMass(item.diameter);
        out.push_back(std::move(item));
    }
    return out;
}
}
