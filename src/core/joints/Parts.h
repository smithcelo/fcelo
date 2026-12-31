#pragma once
#include <string>
#include <vector>

// Resistências de parafusos, soldas e chapas (NBR 8800:2024). Como em core/steel, o texto da norma não foi consultado: as
// expressões vieram de trabalhos que a citam (docs/referencias.md). Unidades SI.
namespace viga::joints {

struct BoltGrade {
    const char* name;
    double fy, fu;
};
const std::vector<BoltGrade>& boltGrades();
struct BoltSize {
    std::string name;
    double diameter;
};
const std::vector<BoltSize>& boltSizes();
const std::vector<BoltSize>& anchorSizes();
struct PlateSteel {
    const char* name;
    double fy, fu;
};
const std::vector<PlateSteel>& plateSteels();
const std::vector<PlateSteel>& anchorSteels();
const std::vector<double>& plateSizes();  // espessuras comerciais (m)
double boltMass(double diameter, double grip);  // parafuso, porca e arruelas (kg)

double area(double diameter);
inline double hole(double d) { return d + 0.0015; }     // furo padrão
inline double netHole(double d) { return d + 0.0035; }  // para a área líquida
double minimumEdge(double diameter);                    // borda laminada ou cortada a maçarico
inline double minimumPitch(double d) { return 2.7 * d; }

// Um parafuso, por plano de corte, com a rosca no plano. A325 acima de 1" tem fub menor.
double boltShear(const BoltGrade& g, double d);
double boltTension(const BoltGrade& g, double d);
// Pressão de contato: clear é a distância livre entre furos, ou do furo à borda, na direção da força.
double bearing(double t, double fu, double d, double clear);
// O mesmo numa chapa de até 4,75 mm (NBR 14762, 10.3): o menor entre o esmagamento do furo e o rasgamento até o furo
// vizinho ou a borda. Acima dessa espessura, vale a de cima.
double thinBearing(double t, double fu, double d, double clear);
// Filete em chapa fina (NBR 14762, 10.2.3): ruptura da chapa, pela força paralela ao filete, a menor das duas direções; e
// do metal da solda, que só entra com chapa de mais de 2,5 mm. t: a chapa mais fina.
double thinFillet(double t, double length, double fu, double leg, double fw);
double thinRupture(double net, double ct, double fu);  // seção líquida na ligação
// Colapso por rasgamento. ct: 1 com tração uniforme na área líquida; 0,5 se não.
double blockShear(double grossShear, double netShear, double netTension, double ct, double fy, double fu);
double shearYield(double gross, double fy);
double shearRupture(double net, double fu);
double tensionYield(double gross, double fy);
double tensionRupture(double net, double fu);
// Filete: resistência por metro. fw: 415 ou 485 MPa.
double fillet(double leg, double fw);
double electrode(int kind);
double minimumLeg(double thinnest);
double maximumLeg(double edge);

// Efeito de alavanca: espessura que a chapa precisa ter para o parafuso de capacidade "bolt" levar "force".
// b: do parafuso à face que segura a chapa; a: do parafuso à borda; p: largura da chapa por parafuso.
struct Prying {
    double needed = 0;      // m
    double alpha = 0, delta = 0, beta = 0;
    double extra(double force, double thickness) const;  // Q com a chapa dada, para mostrar
    double a = 0, b = 0;    // já corrigidos pelo diâmetro
    double rigid = 0;       // espessura sem alavanca
    bool bolt = true;       // falso: o parafuso já não passa sozinho
};
Prying prying(double force, double bolt, double b, double a, double p, double d, double fu);

struct Spot {
    double x = 0, y = 0;
};
// Força no parafuso mais carregado de um grupo com força e momento no plano (método elástico).
double groupForce(const std::vector<Spot>& bolts, double fx, double fy, double moment);

// Alma sob força concentrada da mesa do outro perfil (5.7): escoamento, enrugamento e flambagem.
struct Web {
    double d = 0, tw = 0, tf = 0, k = 0, flat = 0, fy = 0;
};
double webYield(const Web& w, double length, bool end);
double webCrippling(const Web& w, double length, bool end);
double webBuckling(const Web& w, bool end);
}
