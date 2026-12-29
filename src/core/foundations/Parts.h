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
// h: altura na borda, que limita os ganchos. tips: exige ponta de 8φ neles.
void chooseBars(Direction& s, double phi, double length, double across, double cover, double h, bool tips = false);

struct Column {
    model::ElementId id = 0;
    double ap = 0, bp = 0;
    bool round = false;
};
// Altura que os arranques de todos os pilares pedem na sapata corrida e no radier. Onde o concreto do
// pilar leva sozinho a força do pé em todas as combinações, a armadura é só a mínima, e a ancoragem
// cai para 0,8·lb: a NBR 6118 (9.4.2.5) permite até 0,3·lb, e a UFPR recomenda 0,8 em sapatas e blocos.
// starter: a maior bitola, 12,5 mm se algum pilar não está detalhado (waiting).
double startersNeed(const model::StructuralModel& m, const Layout& plan, const Loads& loads, const concrete::Params& p, double* starter, bool* waiting);
std::string columnAt(const model::StructuralModel& m, model::NodeId node, Column& out);
}
