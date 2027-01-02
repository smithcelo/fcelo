#pragma once
#include "core/concrete/Params.h"
#include "core/joints/Joint.h"
#include "core/joints/Parts.h"
#include "core/model/StructuralModel.h"
#include "core/results/Results.h"
#include "core/results/Results3d.h"
#include "core/steel/Strength.h"

#include <array>
#include <string>
#include <vector>

// Cálculo das ligações com os esforços das combinações, vistas para o desenho e peças para o quantitativo e o 3D.
namespace viga::joints {

// Esforços na ponta da barra, no nó: n > 0 traciona; m > 0 traciona a face de baixo (a do lado −y local).
struct End {
    std::string name;  // combinação
    double n = 0, vy = 0, vz = 0, t = 0, my = 0, mz = 0;
};

struct Check {
    enum class Unit { Force, Moment, Length, Plain };
    std::string name;
    double demand = 0, capacity = 0;
    Unit unit = Unit::Force;
    double ratio = 0;
    std::string where;      // combinação
    bool ok() const { return ratio <= 1 + 1e-6; }
};
struct Fact {
    std::string name, value;
};

// Vista para o desenho, em metros.
struct View {
    enum class Ink { Profile, Plate, Weld, Hidden, Axis };
    struct Line {
        Ink ink = Ink::Plate;
        std::vector<Spot> points;
        bool closed = true;
    };
    struct Dot {
        Spot at;
        double diameter = 0;
        bool filled = false;
    };
    struct Size {
        Spot a, b;
        std::string text;
        double side = 1;
    };
    struct Label {
        Spot from, to;      // seta do texto (to) até a peça (from)
        std::string text;
    };
    std::string title;
    std::vector<Line> lines;
    std::vector<Dot> dots;
    std::vector<Size> sizes;
    std::vector<Label> labels;
};

// Peça de comprar ou cortar.
struct Part {
    enum class Kind { Plate, Angle, Bolt, Anchor, Weld } kind = Kind::Plate;
    std::string name, material;
    double quantity = 0;    // un; m na solda
    double mass = 0;        // kg, total
    int position = 0;       // número no desenho
};

// Prisma no espaço, para o 3D: contorno convexo e o vetor da espessura.
struct Block {
    std::vector<model::Point3> outline;
    model::Point3 depth;
};

struct JointDesign {
    int id = 0;
    model::JointKind kind = model::JointKind::Tab;
    std::string name, place;  // "LG1", "V1 no pilar P1"
    std::vector<int> bars;    // as que ela liga
    std::vector<std::string> errors, failures, notes;
    std::vector<Check> checks;  // da mais solicitada à menos
    std::vector<Fact> facts;
    std::vector<View> views;
    std::vector<Part> parts;
    std::vector<Block> blocks;
    double ratio = 0, mass = 0;
    int bolts = 0;
    double ties = 0;          // m² de estribo, nos ramos que correm com a força, para o topo do pilar segurar a borda
    bool quick = false;       // só as contas, sem desenho nem 3D (nas tentativas da sugestão)
    bool ok() const { return errors.empty() && failures.empty(); }
};

const char* kindName(model::JointKind kind);   // "Chapa de topo"

// Esforços de todas as combinações, já lidos nas pontas das barras de aço. Guardados porque a sugestão os usa muitas vezes.
class Ends {
public:
    template <class R>
    Ends(const model::StructuralModel& m, const std::vector<concrete::LoadCase<R>>& cases);
    // Uma por combinação, sempre na mesma ordem.
    const std::vector<End>& at(int bar, int node) const;
    // Só estas combinações, nas barras de um nó.
    Ends pick(int node, const std::vector<std::size_t>& which) const;

private:
    Ends() = default;
    std::map<std::pair<int, int>, std::vector<End>> ends_;
};

JointDesign designJoint(const model::StructuralModel& m, const model::Joint& joint, const Ends& ends, bool quick = false);
std::vector<JointDesign> designJoints(const model::StructuralModel& m, const Ends& ends);

// As medidas mais leves que atendem, mantendo o tipo, o aço e o parafuso (se keepBolt). Falso se nenhuma atende: fica a que chega mais perto.
bool suggestJoint(const model::StructuralModel& m, model::Joint& joint, const Ends& ends, bool keepBolt = false);
// Uma ligação para cada ponta de barra de aço ainda sem ligação, do tipo que combina com as rótulas e engastes do modelo.
std::vector<model::Joint> proposeJoints(const model::StructuralModel& m);

// Os perfis que servem para uma barra de treliça de banzo U: para as diagonais, U dobrados na altura que entra nele; para o
// banzo, os da mesma altura. Vazio se a barra não é de uma treliça assim.
int trussRole(const model::StructuralModel& m, const std::vector<int>& bars);  // 0: não é de treliça assim; 1: banzo; 2: diagonal ou montante
std::vector<model::Section> trussSections(const model::StructuralModel& m, const std::vector<int>& bars);
// Largura de mesa que o pilar de aço precisa ter para a chapa de topo da tesoura que chega nele; 0 se não chega nenhuma.
double flangeFor(const model::StructuralModel& m, const std::vector<int>& bars);
// Quanto a terça sobe no desenho 3D, da mesa de cima no nó até sentar no suporte; 0 se não tem suporte.
double purlinLift(const model::StructuralModel& m, int bar);
// Quanto a escora entre pilares anda para o lado da abertura dela (z local), para os contraventos passarem pelas costas da alma.
double stayAside(const model::StructuralModel& m, int bar);
// Quanto a ponta de uma barra anda no desenho para alcançar a terça levantada em que ela é presa (mão-francesa).
// Quanto o topo do pilar de concreto fica abaixo do nó, por causa da chapa do apoio de tesoura; 0 se não há.
double seatDrop(const model::StructuralModel& m, int node);
model::Point3 landing(const model::StructuralModel& m, int bar, int node);
bool inTruss(const model::StructuralModel& m, int bar);  // banzo em U de uma treliça soldada, ou barra que entra nele

// A terça acaba neste nó, com a folga até a outra; falso: ela passa direto, ou não há suporte de terça ali.
inline constexpr double kPurlinGap = 0.010;
bool purlinEnds(const model::StructuralModel& m, int node, int bar);
// Do nó à chapa de topo, ao longo de uma barra que chega de frente à mesa do pilar de aço (0 se não chega), e a normal da chapa,
// da barra para o pilar.
double plateCut(const model::StructuralModel& m, int node, int bar, model::Point3* normal = nullptr);
double purlinCut(const model::StructuralModel& m, int node, int bar);  // do nó à ponta da terça: metade da folga, ou até a alma do pilar de aço
int hungBy(const model::StructuralModel& m, int bar);     // corrente: barra em pé, só à tração, presa numa longarina; devolve a longarina, ou 0
bool isGirt(const model::StructuralModel& m, int bar);    // longarina: deitada, com a alma na horizontal e a telha da parede nela
bool isPurlin(const model::StructuralModel& m, int bar);  // apoiada por cima de uma viga ou banzo, numa das pontas

// Placa de base pelo diagrama retangular (Fisher e Kloiber), numa direção. n > 0 comprime.
struct Bearing {
    double excentricity = 0, critical = 0, length = 0;  // e, e crítica e comprimento comprimido
    double tension = 0;     // nos chumbadores de um lado
    double pressure = 0;    // no concreto
    bool fits = true;       // falso: a placa é pequena para o concreto
};
Bearing bearingOf(double n, double m, double length, double width, double arm, double limit);

// Uma fila de chumbadores, ou a barra de cisalhamento, empurrada contra a borda.
struct EdgeRow {
    double front = 0;            // da fila à borda para onde a força vai
    double side = 0;             // do último chumbador, ou da ponta da barra, à borda do lado; igual nos dois
    double spread = 0;           // comprimento da fila
    int count = 1;               // chumbadores nela; 1 com spread: uma barra
    double deep = 0;             // espessura do concreto
    double diameter = 0, grip = 0;  // do chumbador e quanto ele entra; 0: barra
    double lug = 0;              // quanto a barra entra no concreto
};
double edgeBreak(const EdgeRow& row, double fck);  // N, de cálculo
struct Pushed {
    double demand = 0, capacity = 1;
    double ratio() const { return capacity > 0 ? demand / capacity : 1e3; }
};
Pushed rowsAgainstEdge(EdgeRow row, double fck, double force, double half, int rows, double span);
// Aço de estribo, nos ramos que correm com a força, para segurá-la sem contar com a borda: o braço entre a força e os estribos do topo
// aumenta a tração neles (EN 1992-4, 6.3). above: da força à face do concreto; reach: a largura que trabalha.
inline constexpr double kTopTies = 0.15;
double tiesFor(double force, double above, double reach);
double concreteLimit(double fck, double plate, double block);  // com a ajuda do confinamento
}
