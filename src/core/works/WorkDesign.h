#pragma once
#include "core/model/StructuralModel.h"
#include "core/works/Work.h"

#include <array>
#include <string>
#include <vector>

// Resultado comum do muro, do reservatório e do consolo: verificações, barras e vistas. Unidades SI.
namespace viga::works {

struct Point {
    double x = 0, y = 0;
};

// Uma verificação com número: atende se value <= limit (ou >= quando atLeast).
struct Check {
    std::string name, unit;
    double value = 0, limit = 0;
    bool atLeast = false;
    int places = 1;
    bool ok() const { return atLeast ? value >= limit * (1 - 1e-6) : value <= limit * (1 + 1e-6); }
};
struct Fact {
    std::string name, value;
};

struct Bar {
    std::string label;               // "vertical, lado da terra"
    double diameter = 0, spacing = 0;
    int count = 0;
    double length = 0;               // corte de cada uma
    std::vector<Point> shape;        // a barra solta, para o desenho dela
    int view = -1;                   // vista em que aparece
    std::vector<std::vector<Point>> lines;  // nela, ao comprido
    std::vector<Point> dots;                // nela, de topo
    int also = -1;                          // outra vista em que aparece
    std::vector<std::vector<Point>> alsoLines;
    double mass() const;
};

struct Size {
    Point a, b;
    std::string text;
    int side = 1;
};
struct Label {
    Point at;
    std::string text;
};
struct View {
    std::string title;
    std::vector<std::vector<Point>> outlines;  // concreto, fechados
    std::vector<std::vector<Point>> ground, water;  // linhas do terreno e da água
    std::vector<Size> sizes;
    std::vector<Label> labels;
};

struct WorkDesign {
    int id = 0;
    model::WorkKind kind = model::WorkKind::Wall;
    std::string name;
    std::vector<std::string> errors, failures, notes;
    std::vector<Check> checks;
    std::vector<Fact> facts;
    std::vector<View> views;
    std::vector<Bar> bars;
    double fck = 0, volume = 0, form = 0, steelMass = 0;
    double dead = 0, live = 0;       // N que chegam ao apoio
    bool ok() const { return errors.empty() && failures.empty(); }
};

struct Factors {
    double dead = 1.4, live = 1.4;
    bool operator==(const Factors&) const = default;
};

WorkDesign designWork(const model::StructuralModel& m, const model::Work& work, const Factors& factors = {});
std::vector<WorkDesign> designWorks(const model::StructuralModel& m, const Factors& factors = {});

// Os três cálculos, sem o modelo. weight: peso específico do concreto.
struct Concrete {
    double fck = 25e6, weight = 25e3, modulus = 0, poisson = 0.2, cover = 0.03;
};
WorkDesign designWall(const model::RetainingWall& w, const Concrete& c, const Factors& factors = {});
WorkDesign designTank(const model::Tank& t, const Concrete& c, const Factors& factors = {});
WorkDesign designCorbel(const model::Corbel& b, const Concrete& c, const Factors& factors = {});

// As medidas mais baratas que atendem; mantém solo, cargas, altura e o que mais é dado.
bool suggestWall(model::RetainingWall& w, const Concrete& c, const Factors& factors = {});
bool suggestTank(model::Tank& t, const Concrete& c, const Factors& factors = {});
// A que servir à peça; o concreto sai do modelo.
bool suggestWork(const model::StructuralModel& m, model::Work& work, const Factors& factors = {});
bool suggestCorbel(model::Corbel& b, const Concrete& c, const Factors& factors = {});
}
