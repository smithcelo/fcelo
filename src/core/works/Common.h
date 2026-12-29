#pragma once
#include "core/concrete/Formulas.h"
#include "core/works/WorkDesign.h"

// O que os três cálculos dividem.
namespace viga::works {
std::string number(double v, int places);     // com vírgula
std::string centimetres(double v);            // sem casas à toa

concrete::Params paramsOf(const Concrete& c, double crack);

struct Mesh {
    double diameter = 0, spacing = 0, area = 0;  // área por metro
    explicit operator bool() const { return area > 0; }
};
// A malha mais leve com pelo menos area (m²/m). only: bitola imposta (0 = qualquer).
Mesh pick(double area, double widest, double only = 0, double finest = 0.0063, double thickest = 0.025);

// Aço por metro de uma faixa de espessura h, com momento md e tração nd (de cálculo, nd > 0). near: na face
// que o momento traciona; far: na outra. Negativo se a seção não basta.
struct Pair {
    double near = 0, far = 0;
};
Pair tensionSteel(const concrete::Params& p, double h, double d, double md, double nd);
// Tensão no aço em serviço, estádio II, com tração n > 0.
double serviceStress(double h, double d, double area, double m, double n, double modulus);
// A malha que atende a resistência (area), o mínimo e a abertura de fissura com m e n de serviço.
struct Service {
    double m = 0, n = 0;
};
Mesh pickCracked(const concrete::Params& p, double h, double cover, double area, double widest, const std::vector<Service>& service,
                 double modulus, double only = 0, double finest = 0.0063);
double openingOf(const concrete::Params& p, double h, double d, const Mesh& mesh, const Service& s, double modulus, double cover);

double lengthOf(const std::vector<Point>& path);
double areaOf(const std::vector<Point>& polygon);
Point centreOf(const std::vector<Point>& polygon);
// Parte de um polígono convexo com y <= level.
std::vector<Point> below(const std::vector<Point>& polygon, double level);
int countOf(double width, double spacing);
void finish(WorkDesign& d);  // soma o aço
}
