#include "core/steel/ColdFormed.h"

#include "core/steel/FiniteStrip.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <mutex>
#include <numbers>

namespace viga::metal::cold {
namespace {
using sections::Folded;
constexpr double kPi = std::numbers::pi, kNu = 0.3, kNone = 1e30;
double square(double v) { return v * v; }
double cube(double v) { return v * v * v; }

// A linha média com os cantos vivos: um pouco mais flexível que a dobrada, e por isso a favor da segurança.
Strips stripsOf(const Folded& f, std::vector<char>& folds) {
    Strips out;
    out.thickness = f.t;
    const double e = f.t / 2, top = f.h / 2 - e, right = f.lip > 0 ? f.b - e : f.b, tip = f.h / 2 - f.lip;
    const double over = f.zed ? 2 * e - right : right;  // a mesa de cima do Z vai para o outro lado
    std::vector<std::array<double, 2>> corners{{right, -top}, {e, -top}, {e, top}, {over, top}};
    std::vector<int> pieces{4, 8, 4};
    if (f.lip > 0) corners.insert(corners.begin(), {right, -tip}), corners.push_back({over, tip}), pieces.insert(pieces.begin(), 2), pieces.push_back(2);
    for (std::size_t i = 0; i < pieces.size(); ++i)
        for (int k = 0; k < pieces[i]; ++k) {
            const double z = double(k) / pieces[i];
            out.nodes.push_back({corners[i][0] + (corners[i + 1][0] - corners[i][0]) * z, corners[i][1] + (corners[i + 1][1] - corners[i][1]) * z});
            folds.push_back(k == 0 && i > 0);
        }
    out.nodes.push_back(corners.back()), folds.push_back(0);
    return out;
}

// Flambagem por distorção: a mesa e o enrijecedor giram em torno da dobra com a alma, que os segura como mola
// (expressões fechadas de Schafer, no apêndice da AISI S100). Tensão e meia onda.
std::pair<double, double> distortional(const Folded& f, bool bending) {
    const double t = f.t, h = f.h - t, b = f.b - t, d = f.lip - t / 2, sum = b + d, bent = 1 - kNu * kNu;
    const double area = sum * t, j = sum * cube(t) / 3;
    const double ix = t * (square(t * b) + 4 * b * cube(d) + t * t * b * d + square(d * d)) / (12 * sum), iy = t * (square(b * b) + 4 * d * cube(b)) / (12 * sum), ixy = t * square(b * d) / (4 * sum);
    const double x0 = b * b / (2 * sum), hx = -(b * b + 2 * d * b) / (2 * sum), y0 = -d * d / (2 * sum), arm = x0 - hx, slope = ixy / iy;
    const double warping = square(arm) * (ix - ixy * slope);
    const double length = std::pow((bending ? 4 : 6) * square(kPi * kPi) * h * bent / cube(t) * warping + (bending ? square(kPi * kPi) * square(h * h) / 720 : 0), 0.25), k = kPi / length;
    const double flange = square(k * k) * kModulus * warping + k * k * kShearModulus * j;
    const double flangeLoad = k * k * (area * (square(arm * slope) - 2 * y0 * arm * slope + hx * hx + y0 * y0) + ix + iy);
    double web = 0, webLoad = 0;
    if (!bending) web = kModulus * cube(t) / (6 * h * bent), webLoad = k * k * t * cube(h) / 60;
    else {
        const double r = square(length / h), pi2 = kPi * kPi;  // tensão que troca de sinal na alma (ξ = 2)
        web = kModulus * cube(t) / (12 * bent) * (3 / h + k * k * 19 * h / 60 + square(k * k) * cube(h) / 240);
        webLoad = h * t * pi2 / 13440 * ((62160 - 45360) * r + 448 * pi2 + 50 * pi2 * pi2 / r) / (pi2 * pi2 + 28 * pi2 * r + 420 * r * r);
    }
    return {(flange + web) / (flangeLoad + webLoad), length};
}

// stress: em cada nó, com 1 Pa na fibra mais comprimida.
Buckling bucklingOf(const Folded& f, Strips strips, const std::vector<char>& folds, int closed) {
    constexpr double kCeiling = 1e13;
    Buckling out;
    // Local: as dobras não saem do lugar, só as chapas ondulam.
    Strips pinned = strips;
    pinned.fixedX = pinned.fixedY = folds;
    out.local = kCeiling;
    for (double l = 0.3 * std::min(f.b, f.h); l < 3 * f.h; l *= 1.1)
        if (const double v = bucklingFactor(pinned, l, out.local); v < out.local) out.local = v, out.localWave = l;
    if (!(f.lip > 0)) return out;
    // Por distorção: o vale da curva com tudo solto, em meias ondas mais compridas que a da local, e a expressão
    // fechada. Vale o menor, porque nem sempre a curva tem o segundo vale.
    double before = kNone, last = kNone, at = 0;
    for (double l = 1.25 * out.localWave / 1.1; l < 14 * f.h; l *= 1.1) {
        const double v = bucklingFactor(strips, l, kCeiling);
        if (before > last && last < v && before < kNone) {
            out.distortional = last, out.distortionalWave = at;
            break;
        }
        before = last, last = v, at = l;
    }
    if (closed) {
        const auto [stress, length] = distortional(f, closed == 2);
        if (!(out.distortional > 0) || stress < out.distortional) out.distortional = stress, out.distortionalWave = length;
    }
    return out;
}

double globalShare(double slender) { return slender <= 1.5 ? std::pow(0.658, slender * slender) : 0.877 / square(slender); }
double localShare(double slender) { return slender <= 0.776 ? 1 : (1 - 0.15 / std::pow(slender, 0.8)) / std::pow(slender, 0.8); }
double lateralShare(double slender) { return slender <= 0.6 ? 1 : slender < 1.336 ? 1.11 * (1 - 0.278 * square(slender)) : 1 / square(slender); }

// Do momento que o tombamento deixa ao que a flambagem local e a distorção deixam.
Capacity bent(double yield, double critical, const Buckling& b, double modulus) {
    Capacity out;
    const double lateral = std::sqrt(yield / critical), global = lateralShare(lateral) * yield;
    const double local = std::sqrt(global / (b.local * modulus)), withLocal = localShare(local) * global;
    out.steps = {{"Momento de escoamento W·fy (N·m)", yield}};
    if (critical < kNone) out.steps.insert(out.steps.end(), {{"Momento crítico do tombamento (N·m)", critical}, {"Esbeltez do tombamento λ0", lateral}, {"Momento com o tombamento (N·m)", global}});
    out.steps.insert(out.steps.end(), {{"Momento crítico da flambagem local (N·m)", b.local * modulus}, {"Esbeltez local λℓ", local}, {"Momento com a flambagem local (N·m)", withLocal}});
    double least = withLocal;
    out.mode = local > 0.776 ? (lateral > 0.6 ? "tombamento lateral, com flambagem local" : "flambagem local") : lateral > 0.6 ? "tombamento lateral (FLT)" : "escoamento";
    if (b.distortional > 0) {
        const double slender = std::sqrt(yield / (b.distortional * modulus)), value = slender <= 0.673 ? yield : (1 - 0.22 / slender) * yield / slender;
        out.steps.emplace_back("Momento crítico da distorção (N·m)", b.distortional * modulus), out.steps.emplace_back("Esbeltez distorcional λdist", slender);
        out.steps.emplace_back("Momento com a distorção (N·m)", value);
        if (value < least) least = value, out.mode = "flambagem por distorção";
    }
    out.value = least / kGammaBend;
    return out;
}
double euler(double inertia, double length) { return length > 1e-6 ? kPi * kPi * kModulus * inertia / square(length) : kNone; }
double polarOf(const Profile& p) { return (p.ix + p.iy) / p.area + p.x0 * p.x0; }

Capacity sheared(double count, double h, double t, double kv, double fy) {
    Capacity out;
    const double slender = h / t, base = std::sqrt(kModulus * kv / fy);
    const double each = slender <= 1.08 * base ? 0.6 * fy * h * t : slender <= 1.4 * base ? 0.65 * t * t * std::sqrt(kv * fy * kModulus) : 0.905 * kModulus * kv * cube(t) / h;
    out.mode = slender <= 1.08 * base ? "escoamento por cisalhamento" : "flambagem por cisalhamento";
    out.value = count * each / kGammaBend;
    out.steps = {{"Esbeltez da parede h/t", slender}, {"Resistência característica (N)", count * each}};
    return out;
}
}

const Elastic& elasticOf(const Folded& f) {
    static std::mutex guard;
    static std::map<std::array<long, 5>, Elastic> known;
    const auto key = [](double v) { return std::lround(v * 1e7); };
    const std::array<long, 5> id{key(f.h), key(f.b), key(f.lip), key(f.t), f.zed};
    {
        const std::lock_guard lock(guard);
        if (const auto found = known.find(id); found != known.end()) return found->second;
    }
    std::vector<char> folds;
    Strips strips = stripsOf(f, folds);
    const double centre = sections::propertiesOf(f).centre;
    const auto loaded = [&](auto stress) {
        strips.stress.clear();
        for (const auto& n : strips.nodes) strips.stress.push_back(stress(n[0], n[1]));
        return strips;
    };
    Elastic out;
    out.push = bucklingOf(f, loaded([](double, double) { return 1.0; }), folds, 1);
    out.strong = bucklingOf(f, loaded([&](double, double y) { return y / (f.h / 2); }), folds, 2);
    out.lips = bucklingOf(f, loaded([&](double x, double) { return (x - centre) / (f.b - centre); }), folds, 0);
    // No Z, um lado e o outro são iguais: a ponta de uma mesa é comprimida, e a da outra, tracionada.
    out.web = f.zed ? out.lips : bucklingOf(f, loaded([&](double x, double) { return (centre - x) / centre; }), folds, 0);
    const std::lock_guard lock(guard);
    return known.emplace(id, out).first->second;
}

Folded foldedOf(const Profile& p) { return {p.d, p.bf, p.lip, p.tw, p.zed}; }

Capacity compression(const Profile& p, const Steel& s, double lx, double ly, double lz) {
    Capacity out;
    const auto& b = elasticOf(foldedOf(p)).push;
    const double yield = p.area * s.fy, polar = polarOf(p), nex = euler(p.ix, lx), nez = (euler(p.cw, lz) + kShearModulus * p.j) / polar;
    double ney = euler(p.iy, ly);
    // Em torno de x, a flexão vem junto com a torção.
    double both = std::min(nex, nez);
    if (p.zed) {
        // Dois eixos de flambagem amarrados pelo produto de inércia; a torção vai sozinha.
        both = nez;
        if (nex < 1e29 && ney < 1e29) {
            const double mixed = kPi * kPi * kModulus * p.ixy / (lx * ly);
            ney = (nex + ney) / 2 - std::hypot((nex - ney) / 2, mixed);
        }
    } else if (nex < 1e29 && nez < 1e29) {
        const double h = 1 - p.x0 * p.x0 / polar, sum = nex + nez;
        both = sum / (2 * h) * (1 - std::sqrt(std::max(0.0, 1 - 4 * nex * nez * h / (sum * sum))));
    }
    const double critical = std::min(ney, both);
    out.mode = ney < both ? (p.zed ? "flambagem no eixo fraco inclinado" : "flambagem em torno de y") : p.zed ? "flambagem por torção" : "flambagem por flexo-torção";
    if (nex < 1e29) out.steps.emplace_back("Força crítica Nex (N)", nex);
    if (ney < 1e29) out.steps.emplace_back(p.zed ? "Força crítica no eixo inclinado (N)" : "Força crítica Ney (N)", ney);
    if (nez < 1e29) out.steps.emplace_back("Força crítica de torção Nez (N)", nez);
    if (nez < 1e29 && !p.zed) out.steps.emplace_back("Força crítica de flexo-torção Nexz (N)", both);
    const double slender = std::sqrt(yield / critical), global = globalShare(slender) * yield;
    const double local = std::sqrt(global / (b.local * p.area)), withLocal = localShare(local) * global;
    out.steps.emplace_back("Esbeltez reduzida λ0", slender), out.steps.emplace_back("Força com a flambagem global (N)", global);
    out.steps.emplace_back("Força crítica da flambagem local (N)", b.local * p.area), out.steps.emplace_back("Esbeltez local λℓ", local);
    out.steps.emplace_back("Força com a flambagem local (N)", withLocal);
    double least = withLocal;
    if (local > 0.776) out.mode += ", com flambagem local";
    if (b.distortional > 0) {
        const double force = b.distortional * p.area, ratio = std::sqrt(yield / force), value = ratio <= 0.561 ? yield : (1 - 0.25 / std::pow(ratio, 1.2)) * yield / std::pow(ratio, 1.2);
        out.steps.emplace_back("Força crítica da distorção (N)", force), out.steps.emplace_back("Esbeltez distorcional λdist", ratio), out.steps.emplace_back("Força com a distorção (N)", value);
        if (value < least) least = value, out.mode = "flambagem por distorção";
    }
    out.value = least / kGammaPush, out.error = outOfRange(p);
    return out;
}

Capacity bendingStrong(const Profile& p, const Steel& s, double lb, double cb) {
    double critical = kNone;
    if (lb > 1e-6) critical = (p.zed ? 0.5 : 1) * cb * std::sqrt(polarOf(p)) * std::sqrt(euler(p.iy, lb) * (euler(p.cw, lb) + kShearModulus * p.j) / polarOf(p));
    auto out = bent(p.wx * s.fy, critical, elasticOf(foldedOf(p)).strong, p.wx);
    if (lb > 1e-6) out.steps.insert(out.steps.begin(), {{"Comprimento destravado Lb (m)", lb}, {"Cb", cb}});
    out.error = outOfRange(p);
    return out;
}

double weakCritical(const Profile& p, double lb, bool webPushed) {
    if (!(lb > 1e-6)) return kNone;
    // Cs = 1 com a alma (o lado do centro de cisalhamento) comprimida, −1 com as bordas; Cm = 1.
    const double side = webPushed ? 1 : -1, polar = polarOf(p), nex = euler(p.ix, lb), nez = (euler(p.cw, lb) + kShearModulus * p.j) / polar;
    if (p.zed) return std::sqrt(polar) * std::sqrt(nex * nez);
    return side * nex * (p.skew + side * std::sqrt(square(p.skew) + polar * nez / nex));
}

Capacity bendingWeak(const Profile& p, const Steel& s, double lb) {
    const auto& e = elasticOf(foldedOf(p));
    const double yield = std::min(p.wyWeb, p.wyLip) * s.fy;
    auto web = bent(yield, weakCritical(p, lb, true), e.web, p.wyWeb), lips = bent(yield, weakCritical(p, lb, false), e.lips, p.wyLip);
    if (!p.zed) web.mode += ", alma comprimida", lips.mode += ", bordas comprimidas";
    auto out = web.value < lips.value ? web : lips;
    out.error = outOfRange(p);
    return out;
}

Capacity shearWeb(const Profile& p, const Steel& s) { return sheared(1, p.flat, p.tw, 5.0, s.fy); }
Capacity shearFlanges(const Profile& p, const Steel& s) { return sheared(2, p.bf - (p.lip > 0 ? 4 : 2) * p.tw, p.tw, 1.2, s.fy); }

double sectionMoment(const Profile& p, const Steel& s) {
    const double yield = p.wx * s.fy;
    return localShare(std::sqrt(yield / (elasticOf(foldedOf(p)).strong.local * p.wx))) * yield / kGammaBend;
}

Capacity uplift(const Profile& p, const Steel& s, bool continuous) {
    Capacity out;
    const double factor = (continuous ? 0.60 : 0.40) + (p.zed ? 0.10 : 0), flange = (p.bf - 4 * p.tw) / p.tw;
    if (!(p.lip > 0)) out.error = "a regra da telha só vale para U e Z enrijecidos";
    else if (p.d > 0.2555) out.error = "a regra da telha só foi ensaiada até 255 mm de altura";
    else if (p.flat / p.tw < 60 || p.flat / p.tw > 170) out.error = "a regra da telha pede alma com h/t de 60 a 170";
    else if (p.d / p.bf < 2 || p.d / p.bf > 5) out.error = "a regra da telha pede altura de 2 a 5 vezes a mesa";
    else if (flange < 16 || flange > 43) out.error = "a regra da telha pede mesa com b/t de 16 a 43";
    if (!out.error.empty()) return out;
    out.value = factor * sectionMoment(p, s);
    out.mode = "mesa de baixo comprimida, segura só pela telha (R = " + std::string(p.zed ? (continuous ? "0,70" : "0,50") : continuous ? "0,60" : "0,40") + ")";
    out.steps = {{"Momento da seção, com a flambagem local (N·m)", sectionMoment(p, s)}, {"Fator R da telha", factor}};
    return out;
}

double stiffnessShare(const Profile& p, double moment) {
    if (!(moment > 0)) return 1;
    return localShare(std::sqrt(moment / (elasticOf(foldedOf(p)).strong.local * p.wx)));
}

Capacity webCrushing(const Profile& p, const Steel& s, double length, bool end) {
    // α, αr, αc e αh: mesa enrijecida (U e Z) e U simples; na ponta e no meio da barra.
    struct Factors {
        double whole, corner, contact, slender, most;  // most: maior raio interno sobre a espessura
    };
    static constexpr Factors stiffU[] = {{15.8, 0.23, 0.14, 0.01, 5}, {4.3, 0.14, 0.35, 0.02, 5}}, stiffZ[] = {{15.8, 0.23, 0.14, 0.01, 5}, {5.7, 0.09, 0.02, 0.001, 5}},
                             plain[] = {{14.9, 0.32, 0.10, 0.01, 1}, {4.6, 0.40, 0.60, 0.03, 2}};
    const Factors& f = (p.lip > 0 ? (p.zed ? stiffZ : stiffU) : plain)[end];
    Capacity out;
    const double t = p.tw, corner = foldedOf(p).radius() / t, contact = length / t, slender = p.flat / t;
    if (length < 0.020 - 1e-9) out.error = "o apoio tem menos de 20 mm";
    else if (slender > 200) out.error = "a alma tem h/t acima de 200";
    else if (contact > 210 || length > 2 * p.flat) out.error = "o apoio é comprido demais para a regra";
    else if (corner > f.most + 1e-9) out.error = "o raio da dobra é grande demais para a regra";
    const double nominal = f.whole * t * t * s.fy * (1 - f.corner * std::sqrt(corner)) * (1 + f.contact * std::sqrt(contact)) * (1 - f.slender * std::sqrt(slender));
    out.value = nominal / 1.35, out.mode = end ? "esmagamento da alma na ponta" : "esmagamento da alma no meio da barra";
    out.steps = {{"Comprimento de apoio (m)", length}, {"Força nominal (N)", nominal}};
    return out;
}

std::string outOfRange(const Profile& p) {
    const double flange = (p.bf - (p.lip > 0 ? 4 : 2) * p.tw) / p.tw;
    if (p.flat / p.tw > 200) return "Alma esbelta demais para chapa dobrada sem reforços (h/t acima de 200). Use chapa mais grossa.";
    if (flange > 60) return "Mesa larga demais para a chapa (b/t acima de 60). Use chapa mais grossa.";
    return {};
}
}
