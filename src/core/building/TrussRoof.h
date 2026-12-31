#pragma once
#include "core/model/StructuralModel.h"

#include <array>
#include <string>
#include <vector>

// Monta uma cobertura de tesouras de chapa dobrada a partir das medidas gerais: banzos em U, diagonais e montantes em U
// dentro deles, terças nos nós de cima, mãos-francesas, contraventos em X, cargas e apoios. Unidades SI.
namespace viga::building {

struct TrussRoofPlan {
    enum class Shape { Gable, Parallel, Flat };   // duas águas com o banzo de baixo reto; os dois inclinados; plana
    enum class Web { Pratt, Howe };               // diagonais que descem para o meio; que sobem para o meio
    enum class Under { Supports, Concrete };      // só os apoios; pilares de concreto engastados no chão
    Shape shape = Shape::Gable;
    Web web = Web::Pratt;
    Under under = Under::Supports;
    double x = 0, y = 0;          // canto da planta; as tesouras correm em X e as terças em Y
    double span = 12, bay = 5;    // vão da tesoura e distância entre elas
    int bays = 3;                 // vãos entre tesouras (tesouras: um a mais)
    double slope = 0.10;          // inclinação do telhado (tangente)
    double end = 0.60;            // altura da tesoura no apoio, entre os eixos dos banzos
    int panels = 8;               // divisões do vão, em número par: uma terça em cada
    double level = 4;             // cota do banzo de baixo no apoio
    double columnB = 0.20, columnH = 0.40;  // pilar de concreto: H na direção do vão
    double dead = 150, live = 250;  // N/m² de telhado, em projeção: telhas e forro; sobrecarga
    bool knees = true;            // mãos-francesas do banzo de baixo às terças
    std::string chord = "U dobrado 100 x 50 x 3,00", purlin = "Ue 150 x 60 x 20 x 2,00", knee = "L 38,1 x 3,2", tie = "L 50,8 x 4,8";
    double middle() const { return shape == Shape::Gable ? end + slope * span / 2 : end; }  // altura da tesoura no meio
    double panel() const { return panels > 0 ? span / panels : 0; }
    bool operator==(const TrussRoofPlan&) const = default;
};
// Medidas que não servem, com o que fazer. Vazio: dá para montar.
std::vector<std::string> trussRoofProblems(const TrussRoofPlan& p);
// Divisões que deixam as terças a cerca de 1,5 m uma da outra.
int usualPanels(double span);

// O que foi criado, por função.
struct TrussRoofBars {
    std::vector<model::ElementId> top, bottom, braces, posts, purlins, knees, ties, columns;
};
// Acrescenta a cobertura ao modelo, com as cargas permanente e acidental (o vento é à parte). Devolve o motivo se não der;
// aí o modelo não muda.
std::string buildTrussRoof(model::StructuralModel& m, const TrussRoofPlan& p, TrussRoofBars* bars = nullptr);

// Linhas para o desenho da prévia: a tesoura vista de frente e o telhado visto de cima, em metros.
struct TrussRoofSketch {
    enum class Ink { Chord, Web, Purlin, Knee, Tie, Column };
    struct Line {
        Ink ink;
        double x0, y0, x1, y1;
    };
    std::vector<Line> truss, plan;
};
TrussRoofSketch trussRoofSketch(const TrussRoofPlan& p);
}
