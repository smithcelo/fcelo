#include "core/drawing/CompositeSheet.h"

#include "core/drawing/JointSheet.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace viga::drawing {
namespace {
using joints::Spot;
using joints::View;
using Ink = View::Ink;

std::string decimal(double v, int places) {
    char text[64];
    std::snprintf(text, sizeof text, "%.*f", places, v);
    std::string out = text;
    if (places > 0) {
        while (out.back() == '0') out.pop_back();
        if (out.back() == '.') out.pop_back();
    }
    std::replace(out.begin(), out.end(), '.', ',');
    return out;
}
std::string mm(double metres) { return decimal(metres * 1000, 1); }
View::Line stroke(Ink ink, Spot a, Spot b) { return {ink, {a, b}, false}; }
View::Line rectangle(Ink ink, double x0, double x1, double y0, double y1) { return {ink, {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}, true}; }
}

Drawing compositeDrawing(const metal::MemberDesign& design, bool sewn) {
    if (!design.composite) return {};
    const auto& d = *design.composite;
    const auto& p = d.section.p;
    // Corte: a face de cima do aço em y = 0.
    View cut{"CORTE", {}, {}, {}, {}};
    const double h = d.section.hf + d.section.tc, reach = std::max(0.35, p.bf / 2 + 0.20);
    const double left = -(d.slab.freeLeft ? std::min(reach, std::max(d.slab.left, p.bf / 2)) : reach), right = d.slab.freeRight ? std::min(reach, std::max(d.slab.right, p.bf / 2)) : reach;
    const double b = p.bf / 2, w = p.tw / 2, t = p.tf;
    cut.lines.push_back({Ink::Profile, {{-b, 0}, {b, 0}, {b, -t}, {w, -t}, {w, -p.d + t}, {b, -p.d + t}, {b, -p.d}, {-b, -p.d}, {-b, -p.d + t}, {-w, -p.d + t}, {-w, -t}, {-b, -t}}, true});
    cut.lines.push_back(stroke(Ink::Profile, {left, h}, {right, h})), cut.lines.push_back(stroke(Ink::Profile, {left, 0}, {-b, 0})), cut.lines.push_back(stroke(Ink::Profile, {b, 0}, {right, 0}));
    if (d.slab.freeLeft) cut.lines.push_back(stroke(Ink::Profile, {left, 0}, {left, h}));
    if (d.slab.freeRight) cut.lines.push_back(stroke(Ink::Profile, {right, 0}, {right, h}));
    if (d.section.hf > 0) cut.lines.push_back(stroke(Ink::Hidden, {left, d.section.hf}, {right, d.section.hf}));
    const double across = 4 * d.stud;
    for (int i = 0; i < d.rows; ++i) {
        const double x = (i - (d.rows - 1) / 2.0) * across, head = 0.010;
        cut.lines.push_back(rectangle(Ink::Plate, x - d.stud / 2, x + d.stud / 2, 0, d.height - head));
        cut.lines.push_back(rectangle(Ink::Plate, x - 0.8 * d.stud, x + 0.8 * d.stud, d.height - head, d.height));
    }
    const double bar = std::max(d.section.hf + 0.020, 0.025);
    cut.lines.push_back(stroke(Ink::Weld, {left + 0.02, bar}, {right - 0.02, bar}));
    cut.sizes.push_back({{left - 0.02, 0}, {left - 0.02, h}, mm(h), 1});
    cut.sizes.push_back({{left - 0.02, -p.d}, {left - 0.02, 0}, mm(p.d), 1});
    cut.sizes.push_back({{-b, -p.d - 0.03}, {b, -p.d - 0.03}, mm(p.bf), -1});
    cut.labels.push_back({{d.stud / 2 + (d.rows - 1) / 2.0 * across, d.height - 0.02}, {right + 0.05, h + 0.05}, "conector ø" + mm(d.stud) + " × " + mm(d.height) + (d.rows > 1 ? ", " + std::to_string(d.rows) + " por linha" : "")});
    cut.labels.push_back({{right - 0.06, bar}, {right + 0.05, h * 0.4}, (d.hairpin ? "grampo ø" : "costura ø") + mm(d.bar) + " c/ " + decimal(d.barSpacing * 100, 0)});
    cut.labels.push_back({{w, -p.d / 2}, {right + 0.05, -p.d / 2}, design.section});

    // Ao comprido.
    View side{"VIGA", {}, {}, {}, {}};
    const double length = d.span;
    side.lines.push_back(rectangle(Ink::Profile, 0, length, -p.d, 0));
    side.lines.push_back(stroke(Ink::Profile, {0, -t}, {length, -t})), side.lines.push_back(stroke(Ink::Profile, {0, -p.d + t}, {length, -p.d + t}));
    side.lines.push_back(rectangle(Ink::Hidden, 0, length, 0, h));
    const int lines = d.lines;
    const double start = d.first;
    for (int i = 0; i < lines; ++i) side.lines.push_back(stroke(Ink::Plate, {start + i * d.spacing, 0}, {start + i * d.spacing, d.height}));
    side.sizes.push_back({{0, -p.d - 0.10}, {start, -p.d - 0.10}, decimal(start * 100, 0), -1});
    side.sizes.push_back({{start, -p.d - 0.10}, {start + (lines - 1) * d.spacing, -p.d - 0.10}, std::to_string(lines - 1) + " × " + decimal(d.spacing * 100, 1), -1});
    side.sizes.push_back({{length - start, -p.d - 0.10}, {length, -p.d - 0.10}, decimal(start * 100, 0), -1});
    side.sizes.push_back({{0, -p.d - 0.45}, {length, -p.d - 0.45}, decimal(length * 100, 1), -1});
    std::string words = std::to_string(d.studs) + " conectores ø" + mm(d.stud) + " × " + mm(d.height);
    if (d.camber > 0) words += "; contraflecha de " + mm(d.camber) + " mm";
    side.labels.push_back({{start + (lines / 2) * d.spacing, d.height}, {length * 0.62, h + 0.45}, words});
    if (!sewn) return viewsDrawing({cut, side}, {10, 50});
    // A costura em planta, num trecho de poucas barras: a viga sobe pelo desenho.
    View plan{"COSTURA EM PLANTA", {}, {}, {}, {}};
    const double anchored = 44 * d.bar, tall = 4 * d.barSpacing, below = -d.barSpacing / 2 - 0.05, above = tall + d.barSpacing / 2 + 0.05;
    const auto end = [&](double width, bool free) { return free ? std::max(width, b) - 0.025 : width + anchored; };
    const double x0 = -end(d.slab.left, d.slab.freeLeft), x1 = end(d.slab.right, d.slab.freeRight);
    for (double x : {-b, b}) plan.lines.push_back(stroke(Ink::Profile, {x, below}, {x, above}));
    if (d.slab.freeLeft) plan.lines.push_back(stroke(Ink::Profile, {x0 - 0.025, below}, {x0 - 0.025, above}));
    if (d.slab.freeRight) plan.lines.push_back(stroke(Ink::Profile, {x1 + 0.025, below}, {x1 + 0.025, above}));
    for (double y = d.spacing / 2; y < above; y += d.spacing)
        for (int i = 0; i < d.rows; ++i) {
            const double x = (i - (d.rows - 1) / 2.0) * across, r = 0.8 * d.stud;
            plan.lines.push_back(rectangle(Ink::Plate, x - r, x + r, y - r, y + r));
        }
    for (int i = 0; i <= 4; ++i) {
        const double y = i * d.barSpacing, half = d.hairpin ? std::min(0.05, 0.3 * d.barSpacing) : 0;
        if (!d.hairpin) plan.lines.push_back(stroke(Ink::Weld, {x0, y}, {x1, y}));
        else if (d.slab.freeLeft) plan.lines.push_back({Ink::Weld, {{x1, y - half}, {x0, y - half}, {x0, y + half}, {x1, y + half}}, false});
        else plan.lines.push_back({Ink::Weld, {{x0, y - half}, {x1, y - half}, {x1, y + half}, {x0, y + half}}, false});
    }
    plan.sizes.push_back({{x0 - 0.06, 0}, {x0 - 0.06, d.barSpacing}, decimal(d.barSpacing * 100, 0), 1});
    plan.sizes.push_back({{x0, below - 0.06}, {0, below - 0.06}, decimal(-x0 * 100, 0), -1});
    plan.sizes.push_back({{0, below - 0.06}, {x1, below - 0.06}, decimal(x1 * 100, 0), -1});
    plan.labels.push_back({{x1 * 0.7, 3 * d.barSpacing}, {x1 + 0.10, above}, std::to_string(d.bars) + (d.hairpin ? " grampos ø" : " barras ø") + mm(d.bar) + " c/ " + decimal(d.barSpacing * 100, 0) + ", C = " + decimal(d.barLength * 100, 0)});
    return viewsDrawing({cut, side, plan}, {10, 50, 25});
}
}
