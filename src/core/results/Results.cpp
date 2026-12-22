#include "core/results/Results.h"

#include <algorithm>
#include <cmath>

namespace viga::solver {
std::vector<KeyPoint> keyPoints(const Results& r, bool moment) {
    std::vector<KeyPoint> out;
    if (r.pieces.empty()) return out;
    const auto value = [moment](const Piece& p, double x) { return moment ? p.moment(x) : p.shear(x); };
    double largest = 1, largestShear = 1, largestLoad = 1;
    for (const auto& p : r.pieces) {
        for (double x : {p.x0, p.x1}) {
            largest = std::max(largest, std::abs(value(p, x)));
            largestShear = std::max(largestShear, std::abs(p.shear(x)));
        }
        largestLoad = std::max(largestLoad, std::abs(p.q));
    }
    const double zero = 1e-6 * largest, zeroShear = 1e-6 * largestShear, zeroLoad = 1e-9 * largestLoad;
    const auto add = [&](double x, double v, int side) {
        if (std::abs(v) > zero) out.push_back({x, v, side});
    };

    add(r.pieces.front().x0, value(r.pieces.front(), r.pieces.front().x0), 1);
    for (std::size_t i = 0; i < r.pieces.size(); ++i) {
        const Piece& p = r.pieces[i];
        if (moment && p.q != 0) {  // extremo local onde o cortante se anula
            const double x = p.x0 - p.v0 / p.q;
            if (x > p.x0 + 1e-9 && x < p.x1 - 1e-9) add(x, p.moment(x), 0);
        }
        const double left = value(p, p.x1);
        if (i + 1 == r.pieces.size()) {
            add(p.x1, left, -1);
            break;
        }
        const Piece& next = r.pieces[i + 1];
        const double right = value(next, next.x0);
        if (next.x0 - p.x1 > 1e-9 || std::abs(left - right) > zero) {  // vão solto ou salto
            add(p.x1, left, -1);
            add(next.x0, right, 1);
            continue;
        }
        bool relevant = std::abs(p.q - next.q) > zeroLoad;
        if (moment) {
            const double vl = p.shear(p.x1), vr = next.v0;
            relevant = relevant || std::abs(vl - vr) > zeroShear ||
                       (std::abs(vr) <= zeroShear && (p.q != 0 || next.q != 0));
        }
        if (relevant) add(p.x1, left, 0);
    }
    return out;
}
}
