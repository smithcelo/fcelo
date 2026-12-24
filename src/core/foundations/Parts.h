#pragma once
#include "core/foundations/FootingDesign.h"

#include <functional>
#include <string>
#include <vector>

// Contas comuns às sapatas isoladas, de divisa, associadas e aos blocos sobre estacas.
namespace viga::foundations::parts {
struct P2 {
    double x = 0, y = 0;
};
using Polygon = std::vector<P2>;
constexpr double kStep = 0.05;

Polygon clip(const Polygon& in, double k0, double kx, double ky);
double integrate(const Polygon& p, const std::function<double(double, double)>& f);
Polygon rectangle(double a, double b);
std::string fixed(double v, int places);
std::string cm(double v);
double upTo(double v, double step = kStep);

// Resultante na base: peso próprio e aterro centrados, e a força horizontal com
// o braço da altura da sapata.
struct Base {
    double n = 0, ex = 0, ey = 0, horizontal = 0;
};
Base atBase(const Case& c, double h, double weight);
double momentAt(const Contact& c, double a, double b, int along, int sign, double from, double weight);
void chooseBars(Direction& s, double phi, double length, double across, double cover, double h);

struct Column {
    model::ElementId id = 0;
    double ap = 0, bp = 0;
    bool round = false;
};
std::string columnAt(const model::StructuralModel& m, model::NodeId node, Column& out);
}
