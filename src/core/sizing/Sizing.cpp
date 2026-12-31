#include "core/sizing/Sizing.h"

#include "core/concrete/Column.h"
#include "core/concrete/Design.h"
#include "core/concrete/Reference.h"
#include "core/materials/Presets.h"
#include "core/slabs/Ribs.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace viga::sizing {
namespace {
using model::ElementId;
using model::StructuralModel;
constexpr double kNever = std::numeric_limits<double>::infinity();

bool shapeOf(const StructuralModel& m, ElementId id, Shape& out) {
    const auto& e = m.elements().at(id);
    const auto section = m.sections().find(e.section);
    const auto material = m.materials().find(e.material);
    if (section == m.sections().end() || material == m.materials().end()) return false;
    const auto& s = section->second;
    const double fck = material->second.strengthCompression;
    if (!model::looksConcrete(material->second) || fck < 20e6 - 1 || fck > 50e6 + 1 || s.dimensions.empty()) return false;
    if (s.shape == "square") out = {s.dimensions[0], s.dimensions[0]};
    else if (s.shape == "rectangle" && s.dimensions.size() > 1) out = {s.dimensions[0], s.dimensions[1]};
    else return false;
    return true;
}

// A viga inteira: segue pelas barras alinhadas, de mesma seção e material, sem dono.
std::vector<ElementId> line(const StructuralModel& m, ElementId first, const std::set<ElementId>& taken) {
    const auto& own = m.elements().at(first);
    std::vector<ElementId> out{first};
    for (const bool forward : {true, false}) {
        ElementId from = first;
        for (;;) {
            const auto& e = m.elements().at(from);
            const auto node = forward ? e.end : e.start;
            ElementId next = 0;
            for (ElementId id : m.elementsOf(node)) {
                if (id == from || taken.count(id) || !m.level(id) || m.detailOf(id)) continue;
                const auto& o = m.elements().at(id);
                if ((forward ? o.start : o.end) != node || o.section != own.section || o.material != own.material) continue;
                std::vector<ElementId> pair{from, id};
                if (concrete::checkBeam(m, pair).empty()) next = id;
            }
            if (!next) break;
            out.push_back(next);
            from = next;
        }
    }
    return out;
}
}

std::vector<Member> members(const StructuralModel& m, bool columns, const std::set<int>& bars, std::vector<int>* skipped) {
    std::vector<Member> out;
    std::set<ElementId> taken;
    for (const auto& [id, e] : m.elements()) {
        if (taken.count(id) || !(columns ? m.vertical(id) : m.level(id))) continue;
        Member member;
        if (const int detail = m.detailOf(id)) member.detail = m.details().at(detail);
        else if (columns) member.detail.elements = concrete::columnThrough(m, id);
        else member.detail.elements = line(m, id, taken);
        auto& elements = member.detail.elements;
        if (elements.empty()) elements = {id};
        taken.insert(elements.begin(), elements.end());
        if (!bars.empty() && std::none_of(elements.begin(), elements.end(), [&](int own) { return bars.count(own); }))
            continue;
        const std::string wrong = columns ? concrete::checkColumn(m, elements) : concrete::checkBeam(m, elements);
        if (!wrong.empty() || !shapeOf(m, elements.front(), member.current)) {
            if (skipped) skipped->insert(skipped->end(), elements.begin(), elements.end());
            continue;
        }
        if (!member.detail.id) member.detail.params.fck = m.materials().at(e.material).strengthCompression;
        member.detail.column = columns;
        bool known = true;
        for (int own : elements) {
            Shape shape;
            known = known && shapeOf(m, own, shape);
            member.mixed = member.mixed || shape != member.current;
            Member part;
            part.length = m.length(own);
            const auto use = consumption(part, shape, columns, 0);
            member.now.concrete += use.concrete, member.now.form += use.form;
            member.length += part.length;
        }
        if (!known) {
            if (skipped) skipped->insert(skipped->end(), elements.begin(), elements.end());
            continue;
        }
        out.push_back(std::move(member));
    }
    return out;
}

namespace {
// Por que a barra não pode entrar num detalhamento automático; vazio se pode.
std::string unfit(const StructuralModel& m, ElementId id) {
    const auto material = m.materials().find(m.elements().at(id).material);
    if (material == m.materials().end()) return "sem material";
    const double fck = material->second.strengthCompression;
    if (!model::looksConcrete(material->second)) return "o material não é concreto com resistências informadas";
    if (fck < 20e6 - 1 || fck > 50e6 + 1) return "o concreto está fora de C20 a C50";
    return {};
}
}

std::vector<concrete::BeamDetail> toDetail(const StructuralModel& m, std::vector<int>* skipped, std::string* why) {
    std::vector<concrete::BeamDetail> out;
    std::set<ElementId> taken;
    for (const auto& [id, detail] : m.details()) taken.insert(detail.elements.begin(), detail.elements.end());
    const auto check = [&](bool column, std::vector<ElementId>& elements) {
        return column ? concrete::checkColumn(m, elements) : concrete::checkBeam(m, elements);
    };
    const auto fck = [&](const std::vector<ElementId>& elements) {
        double least = 50e6;
        for (ElementId id : elements)
            least = std::min(least, m.materials().at(m.elements().at(id).material).strengthCompression);
        return std::max(least, 20e6);
    };
    // Primeiro, a barra nova emendada numa viga ou pilar já gravado passa a fazer parte dele.
    for (const auto& [number, stored] : m.details()) {
        auto detail = stored;
        for (bool grown = true; grown;) {
            grown = false;
            for (const auto& [id, e] : m.elements()) {
                if (taken.count(id) || !(detail.column ? m.vertical(id) : m.level(id)) || !unfit(m, id).empty()) continue;
                const auto touches = [&, &e = e](int own) {
                    const auto& o = m.elements().at(own);
                    return e.start == o.start || e.start == o.end || e.end == o.start || e.end == o.end;
                };
                if (std::none_of(detail.elements.begin(), detail.elements.end(), touches)) continue;
                if (!detail.column && e.material != m.elements().at(detail.elements.front()).material) continue;
                auto trial = detail.elements;
                trial.push_back(id);
                if (!check(detail.column, trial).empty()) continue;
                detail.elements = trial;
                taken.insert(id);
                grown = true;
            }
        }
        if (detail.elements.size() != stored.elements.size()) out.push_back(std::move(detail));
    }
    // Depois, as que faltam: os pilares antes das vigas.
    for (const bool column : {true, false})
        for (const auto& [id, e] : m.elements()) {
            if (taken.count(id) || !(column ? m.vertical(id) : m.level(id))) continue;
            // A barra de aço em cima do pilar de concreto fica de fora sozinha, sem levar o pilar junto.
            if (const auto other = unfit(m, id); !other.empty()) {
                taken.insert(id);
                if (skipped) skipped->push_back(id);
                if (why && why->empty()) *why = other;
                continue;
            }
            concrete::BeamDetail detail;
            detail.column = column;
            detail.elements = column ? concrete::columnThrough(m, id) : line(m, id, taken);
            if (std::find(detail.elements.begin(), detail.elements.end(), id) == detail.elements.end())
                detail.elements = {id};
            std::erase_if(detail.elements, [&](ElementId own) { return own != id && taken.count(own); });
            taken.insert(detail.elements.begin(), detail.elements.end());
            std::string wrong;
            for (ElementId own : detail.elements)
                if (wrong.empty()) wrong = unfit(m, own);
            if (wrong.empty()) wrong = check(column, detail.elements);
            if (!wrong.empty()) {
                if (skipped) skipped->insert(skipped->end(), detail.elements.begin(), detail.elements.end());
                if (why && why->empty()) *why = wrong;
                continue;
            }
            detail.params.fck = fck(detail.elements);
            out.push_back(std::move(detail));
        }
    for (const auto& [id, e] : m.elements())
        if (!taken.count(id)) {
            if (skipped) skipped->push_back(id);
            if (why && why->empty()) *why = "barra inclinada não é detalhada";
        }
    return out;
}

std::vector<Shape> usualShapes(bool columns, double width) {
    std::vector<Shape> out;
    if (columns) {
        std::vector<int> sides{20, 25, 30, 40, 50, 60};
        for (int b : sides)
            for (int h : {20, 25, 30, 40, 50, 60, 70, 80})
                if (h >= b && h <= 4 * b) out.push_back({b / 100.0, h / 100.0});
        for (int h : {30, 40, 50}) out.push_back({0.14, h / 100.0}), out.push_back({0.15, h / 100.0});
    } else {
        for (int b : {14, 15, 20, 25, 30})
            for (int h : {30, 35, 40, 45, 50, 55, 60, 70, 80})
                if (h >= b) out.push_back({b / 100.0, h / 100.0});
    }
    if (width > 0) {
        // As mesmas alturas, na largura pedida.
        std::set<int> heights;
        for (const auto& s : out) heights.insert(static_cast<int>(std::lround(s.h * 100)));
        out.clear();
        for (int h : heights)
            if (h / 100.0 >= std::min(width, 0.8) - 1e-9) out.push_back({width, h / 100.0});
    }
    return out;
}

Consumption consumption(const Member& member, const Shape& s, bool column, double steel) {
    // Fôrma: três faces nas vigas (o topo é livre) e quatro nos pilares.
    const double sides = column ? 2 * (s.b + s.h) : s.b + 2 * s.h;
    return {s.b * s.h * member.length, steel, sides * member.length};
}

bool hasShape(const StructuralModel& m, int bar, const Shape& shape) {
    Shape own;
    return shapeOf(m, bar, own) && std::abs(own.b - shape.b) < 1e-6 && std::abs(own.h - shape.h) < 1e-6;
}

int sectionFor(StructuralModel& m, const Shape& shape) {
    const bool square = std::abs(shape.b - shape.h) < 1e-6;
    const auto same = [](double a, double b) { return std::abs(a - b) < 1e-6; };
    for (const auto& [id, s] : m.sections()) {
        if (s.dimensions.empty()) continue;
        if (square && s.shape == "square" && same(s.dimensions[0], shape.b)) return id;
        if (s.shape == "rectangle" && s.dimensions.size() > 1 && same(s.dimensions[0], shape.b) &&
            same(s.dimensions[1], shape.h))
            return id;
    }
    const auto text = [](double v) {
        const double cm = std::round(v * 1000) / 10;
        std::string out = std::to_string(static_cast<int>(cm));
        if (std::abs(cm - std::floor(cm)) > 0.05) out += "," + std::to_string(static_cast<int>(std::lround(cm * 10)) % 10);
        return out;
    };
    const std::string base = std::string(square ? "Quadrada " : "Retangular ") + text(shape.b) + "x" + text(shape.h) + " cm";
    model::Section made{0, base, 0, 0, "cm2", "cm4", square ? "square" : "rectangle",
                        square ? std::vector<double>{shape.b} : std::vector<double>{shape.b, shape.h}, "cm"};
    int id = 0;
    for (int copy = 2; m.putSection(made, &id) && copy < 50; ++copy) made.name = base + " (" + std::to_string(copy) + ")";
    return id;
}

StructuralModel withShape(const StructuralModel& m, const std::vector<int>& bars, const Shape& shape) {
    StructuralModel out = m;
    const int section = sectionFor(out, shape);
    if (section) out.assign(bars, std::nullopt, section);
    return out;
}

std::vector<int> choose(const std::vector<Member>& members, const Prices& prices, int types) {
    std::vector<int> out(members.size(), -1);
    // Sem limite: a mais barata de cada uma. No empate, fica a atual, que vem primeiro.
    std::vector<std::size_t> solvable;
    for (std::size_t i = 0; i < members.size(); ++i) {
        double best = std::numeric_limits<double>::max();
        for (std::size_t t = 0; t < members[i].trials.size(); ++t) {
            const auto& trial = members[i].trials[t];
            if (const double cost = trial.use.cost(prices); trial.ok && cost < best * (1 - 1e-9))
                best = cost, out[i] = static_cast<int>(t);
        }
        if (out[i] >= 0) solvable.push_back(i);
    }
    if (types <= 0 || solvable.empty()) return out;

    std::vector<Shape> shapes;
    for (std::size_t i : solvable)
        for (const auto& t : members[i].trials)
            if (t.ok && std::find(shapes.begin(), shapes.end(), t.shape) == shapes.end()) shapes.push_back(t.shape);
    const std::size_t n = solvable.size(), kinds = shapes.size();
    std::vector<std::vector<double>> cost(kinds, std::vector<double>(n, kNever));
    std::vector<std::vector<int>> trial(kinds, std::vector<int>(n, -1));
    for (std::size_t j = 0; j < n; ++j) {
        const auto& own = members[solvable[j]].trials;
        for (std::size_t t = 0; t < own.size(); ++t) {
            if (!own[t].ok) continue;
            const auto k = static_cast<std::size_t>(std::find(shapes.begin(), shapes.end(), own[t].shape) - shapes.begin());
            if (const double value = own[t].use.cost(prices); value < cost[k][j]) cost[k][j] = value, trial[k][j] = static_cast<int>(t);
        }
    }
    // Todas as combinações de até "types" seções. Vale primeiro atender mais peças e,
    // entre as que atendem as mesmas, o menor custo.
    std::vector<std::size_t> picked, best;
    double least = kNever;
    int covered = -1;
    const auto visit = [&](const auto& self, std::size_t from, const std::vector<double>& now) -> void {
        if (!picked.empty()) {
            int count = 0;
            double sum = 0;
            for (double v : now)
                if (v < kNever) ++count, sum += v;
            if (count > covered || (count == covered && sum < least * (1 - 1e-12))) covered = count, least = sum, best = picked;
        }
        if (static_cast<int>(picked.size()) == types) return;
        for (std::size_t k = from; k < kinds; ++k) {
            std::vector<double> next(n);
            for (std::size_t j = 0; j < n; ++j) next[j] = std::min(now[j], cost[k][j]);
            picked.push_back(k);
            self(self, k + 1, next);
            picked.pop_back();
        }
    };
    visit(visit, 0, std::vector<double>(n, kNever));
    for (std::size_t j = 0; j < n; ++j) {
        double lowest = kNever;
        int& mine = out[solvable[j]];
        mine = -1;
        for (std::size_t k : best)
            if (cost[k][j] < lowest) lowest = cost[k][j], mine = trial[k][j];
    }
    return out;
}

namespace {
struct Two {
    std::size_t first = 0;
    double best = kNever, next = kNever;
};
}

std::vector<Few> fewTypes(const std::vector<Member>& members, const Prices& prices) {
    std::vector<std::size_t> who;
    std::vector<Shape> shapes;
    for (std::size_t i = 0; i < members.size(); ++i) {
        bool any = false;
        for (const auto& t : members[i].trials)
            if (t.ok) {
                any = true;
                if (std::find(shapes.begin(), shapes.end(), t.shape) == shapes.end()) shapes.push_back(t.shape);
            }
        if (any) who.push_back(i);
    }
    const std::size_t n = who.size();
    if (!n) return {};
    std::vector<std::vector<double>> cost(shapes.size(), std::vector<double>(n, kNever));
    std::vector<std::vector<int>> trial(shapes.size(), std::vector<int>(n, -1));
    for (std::size_t j = 0; j < n; ++j) {
        const auto& own = members[who[j]].trials;
        for (std::size_t t = 0; t < own.size(); ++t) {
            if (!own[t].ok) continue;
            const auto k = static_cast<std::size_t>(std::find(shapes.begin(), shapes.end(), own[t].shape) - shapes.begin());
            if (const double c = own[t].use.cost(prices); c < cost[k][j]) cost[k][j] = c, trial[k][j] = static_cast<int>(t);
        }
    }
    std::vector<std::size_t> kinds(shapes.size());
    for (std::size_t k = 0; k < kinds.size(); ++k) kinds[k] = k;
    // Para cada peça, a mais barata do conjunto e a segunda.
    const auto twoOf = [&](const std::vector<std::size_t>& set) {
        std::vector<Two> out(n);
        for (std::size_t k : set)
            for (std::size_t j = 0; j < n; ++j) {
                auto& t = out[j];
                if (cost[k][j] < t.best) t.next = t.best, t.best = cost[k][j], t.first = k;
                else if (cost[k][j] < t.next) t.next = cost[k][j];
            }
        return out;
    };
    const auto totalOf = [&](const std::vector<Two>& two) {
        double sum = 0;
        for (const auto& t : two) sum += t.best;
        return sum;
    };
    std::vector<Few> out;
    const auto keep = [&] {
        const auto two = twoOf(kinds);
        std::set<std::size_t> used;
        for (const auto& t : two) used.insert(t.first);
        kinds.assign(used.begin(), used.end());
        Few f{static_cast<int>(kinds.size()), totalOf(two), std::vector<int>(members.size(), -1)};
        for (std::size_t j = 0; j < n; ++j) f.picks[who[j]] = trial[two[j].first][j];
        out.push_back(std::move(f));
    };
    keep();
    while (kinds.size() > 1) {
        // Sem uma: quem a usava passa para a segunda melhor.
        const auto two = twoOf(kinds);
        double least = kNever;
        std::size_t worst = 0;
        for (std::size_t a = 0; a < kinds.size(); ++a) {
            double sum = 0;
            for (const auto& t : two) sum += t.first == kinds[a] ? t.next : t.best;
            if (sum < least) least = sum, worst = a;
        }
        // Se nenhuma puder sair, uma de fora ainda pode cobrir as de duas.
        std::vector<std::size_t> next = kinds;
        if (least < kNever) {
            next.erase(next.begin() + static_cast<std::ptrdiff_t>(worst));
        } else {
            for (std::size_t a = 0; a < kinds.size() && !(least < kNever); ++a)
                for (std::size_t b = a + 1; b < kinds.size() && !(least < kNever); ++b)
                    for (std::size_t k = 0; k < shapes.size() && !(least < kNever); ++k) {
                        if (std::find(kinds.begin(), kinds.end(), k) != kinds.end()) continue;
                        std::vector<std::size_t> other{k};
                        for (std::size_t c = 0; c < kinds.size(); ++c)
                            if (c != a && c != b) other.push_back(kinds[c]);
                        if (const double sum = totalOf(twoOf(other)); sum < kNever) least = sum, next = other;
                    }
            if (!(least < kNever)) break;
        }
        kinds = next;
        for (bool better = true; better;) {
            better = false;
            const auto now = twoOf(kinds);
            double best = totalOf(now) * (1 - 1e-12);
            std::pair<std::size_t, std::size_t> swap{0, 0};
            for (std::size_t a = 0; a < kinds.size(); ++a)
                for (std::size_t k = 0; k < shapes.size(); ++k) {
                    if (std::find(kinds.begin(), kinds.end(), k) != kinds.end()) continue;
                    double sum = 0;
                    for (std::size_t j = 0; j < n && sum < best; ++j)
                        sum += std::min(now[j].first == kinds[a] ? now[j].next : now[j].best, cost[k][j]);
                    if (sum < best) best = sum, swap = {a, k}, better = true;
                }
            if (better) kinds[swap.first] = swap.second;
        }
        keep();
    }
    return out;
}

std::map<int, model::Footing> standardFootings(const StructuralModel& m, const std::set<int>& ids, int types,
                                               const std::function<foundations::Loads(int footing)>& loads,
                                               std::string* error) {
    struct Item {
        model::Footing footing;
        foundations::Loads loads;
        bool turned = false;  // o lado maior está em Y
        double a = 0, b = 0, h = 0;
    };
    std::vector<Item> items;
    for (const auto& [id, f] : m.footings()) {
        if ((!ids.empty() && !ids.count(id)) || f.kind != model::FootingKind::Isolated) continue;
        Item item;
        item.loads = loads(id);
        std::string why;
        const auto sized = foundations::sizeFooting(m, f, item.loads, &why);
        if (!sized) {
            if (error) *error = "S" + std::to_string(id) + ": " + why;
            return {};
        }
        item.footing = *sized;
        item.turned = sized->b > sized->a + 1e-9;
        item.a = std::max(sized->a, sized->b), item.b = std::min(sized->a, sized->b), item.h = sized->h;
        items.push_back(std::move(item));
    }
    const std::size_t n = items.size();
    if (!n) return {};
    std::sort(items.begin(), items.end(), [](const Item& p, const Item& q) {
        return p.a * p.b != q.a * q.b ? p.a * p.b < q.a * q.b : p.footing.id < q.footing.id;
    });
    // Grupos seguidos na ordem da área, com o menor volume total (programação dinâmica).
    const auto limit = types <= 0 ? n : std::min<std::size_t>(n, static_cast<std::size_t>(types));
    std::vector<std::vector<double>> best(limit + 1, std::vector<double>(n + 1, 1e300));
    std::vector<std::vector<std::size_t>> cut(limit + 1, std::vector<std::size_t>(n + 1, 0));
    best[0][0] = 0;
    for (std::size_t k = 1; k <= limit; ++k)
        for (std::size_t end = 1; end <= n; ++end) {
            double a = 0, b = 0, h = 0;
            for (std::size_t start = end; start-- > 0;) {
                a = std::max(a, items[start].a), b = std::max(b, items[start].b), h = std::max(h, items[start].h);
                const double volume = best[k - 1][start] + static_cast<double>(end - start) * a * b * h;
                if (volume < best[k][end] - 1e-12) best[k][end] = volume, cut[k][end] = start;
            }
        }
    std::size_t used = 1;
    for (std::size_t k = 2; k <= limit; ++k)
        if (best[k][n] < best[used][n] - 1e-9) used = k;
    std::map<int, model::Footing> out;
    for (std::size_t k = used, end = n; k > 0; --k) {
        const std::size_t start = cut[k][end];
        double a = 0, b = 0, h = 0;
        for (std::size_t i = start; i < end; ++i)
            a = std::max(a, items[i].a), b = std::max(b, items[i].b), h = std::max(h, items[i].h);
        // A medida comum pode pedir mais altura (sapata rígida) ou lado, pelo peso maior.
        bool fits = false;
        for (int step = 0; step < 60 && !fits; ++step) {
            fits = true;
            bool side = false;
            for (std::size_t i = start; i < end; ++i) {
                auto& f = items[i].footing;
                f.a = items[i].turned ? b : a, f.b = items[i].turned ? a : b, f.h = h;
                f.depth = std::max(m.footings().at(f.id).depth, h);
                const auto design = foundations::designFooting(m, f, items[i].loads);
                if (design.ok()) continue;
                fits = false;
                side = side || design.peak > f.soil * (1 + 1e-6) || design.share < 2.0 / 3 - 1e-6;
            }
            if (fits) break;
            if (side) a += 0.05, b += 0.05;
            else h += 0.05;
        }
        if (!fits) {
            if (error) *error = "Não há medida comum que atenda a todas: use mais tipos.";
            return {};
        }
        for (std::size_t i = start; i < end; ++i) out[items[i].footing.id] = items[i].footing;
        end = start;
    }
    return out;
}

StartingPrices startingPrices(const model::StructuralModel& m, const concrete::Purchase& purchase, const concrete::Takeoff& takeoff) {
    StartingPrices out;
    if (*concrete::regionName(purchase.region)) out.region = purchase.region;
    const auto asC = [](int fck) {
        for (const auto& preset : model::presetMaterials())
            if (std::abs(preset.strengthCompression - fck * 1e6) < 1) return preset.name;
        return std::string();
    };
    const auto placed = [&](const std::string& name) -> std::optional<double> {
        const auto q = concrete::quoteFor(purchase, name, m);
        if (!q.price) return {};
        out.own = out.own || q.own || q.ownWork;
        return *q.price + q.work.value_or(0);
    };
    // Quanto custa subir a classe: a média da tabela entre C25 e C40.
    if (!out.region.empty())
        if (const auto low = concrete::referenceFor(out.region, asC(25), m), high = concrete::referenceFor(out.region, asC(40), m); low && high)
            out.classStep = std::round(100 * (high->price - low->price) / 3) / 100;
    // O concreto mais usado no projeto dá o preço, levado para o C25; sem nenhum, o C25 da tabela.
    const concrete::MaterialVolume* most = nullptr;
    for (const auto& item : takeoff.materials) {
        const auto found = m.materials().find(item.material);
        if (found != m.materials().end() && model::looksConcrete(found->second) && (!most || item.volume > most->volume)) most = &item;
    }
    if (most) {
        const double fck = m.materials().at(most->material).strengthCompression / 1e6;
        if (const auto price = placed(most->name)) out.prices.concrete = std::max(0.0, *price - out.classStep * (fck - 25) / 5);
    } else if (const auto price = placed(asC(25))) {
        out.prices.concrete = *price;
    }
    double mass = 0, money = 0;
    const auto steel = [&](const concrete::SteelKey& key, double kilos) {
        const auto q = concrete::quoteSteel(purchase, key);
        if (!q.price) return;
        out.own = out.own || q.own || q.ownWork;
        mass += kilos, money += kilos * (*q.price + q.work.value_or(0));
    };
    for (const auto& item : takeoff.steel) steel(concrete::steelKey(item.diameter, item.grade), item.mass);
    if (!(mass > 0)) steel(concrete::steelKey(0.010, 500), 1);  // ainda sem armadura: uma bitola comum
    if (mass > 0) out.prices.steel = money / mass;
    if (const auto price = placed(concrete::kFormNames[1])) out.prices.form = *price;
    if (const auto price = placed(concrete::kFormNames[2])) out.prices.columnForm = *price;
    if (const auto price = placed(concrete::kFormNames[0])) out.prices.slabForm = *price;
    if (const auto price = placed(concrete::kFormNames[3])) out.prices.footingForm = *price;
    if (const auto price = placed(slabs::fillerName(150))) out.filler = *price;
    const auto cents = [](double& v) { v = v < 0 ? v : std::round(v * 100) / 100; };
    for (double* v : {&out.prices.concrete, &out.prices.steel, &out.prices.form, &out.prices.columnForm, &out.prices.slabForm, &out.prices.footingForm, &out.filler}) cents(*v);
    return out;
}
}
