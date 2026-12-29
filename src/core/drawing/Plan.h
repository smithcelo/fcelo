#pragma once
#include <array>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

// Planta de arquitetura em DXF, para ficar atrás do desenho. É só referência: nada aqui entra no
// cálculo. Lê o espaço do modelo e desmancha blocos, curvas e cotas em linhas.
namespace viga::drawing {

using PlanPoint = std::array<double, 2>;

struct PlanLayer {
    std::string name;
    bool shown = true;  // como estava no arquivo (ligada e descongelada)
    int items = 0;
};
struct PlanLine {
    int layer = 0;
    bool closed = false;
    std::vector<PlanPoint> points;
};
struct PlanText {
    int layer = 0;
    PlanPoint at{};
    double height = 0, angle = 0;  // rad
    std::string text;              // UTF-8
};

struct Plan {
    std::vector<PlanLayer> layers;
    std::vector<PlanLine> lines;
    std::vector<PlanText> texts;
    std::vector<PlanPoint> centres;  // de círculos e arcos
    PlanPoint low{}, high{};         // caixa do que está nas camadas visíveis
    double metres = 1;               // metros por unidade: declarado no arquivo ou deduzido
    bool guessed = false;            // deduzido pelo tamanho do desenho
    bool cut = false;                // passou do limite de linhas; o resto ficou de fora
};
// Lança std::runtime_error com mensagem para o usuário. DXF em texto, de qualquer versão.
Plan readPlan(const std::string& content);
// Nome da unidade mais comum com estes metros: "mm", "cm", "m"... vazio se nenhuma.
std::string unitName(double metres);

// Onde o cursor gruda: pontas de linha, cruzamentos, centros de círculo e de retângulos pequenos
// (pilares). As distâncias são nas unidades do desenho.
class PlanSnap {
public:
    enum class Kind { End, Crossing, Centre };
    struct Hit {
        PlanPoint at{};
        Kind kind = Kind::End;
    };
    // small: maior lado de um retângulo que ganha centro.
    PlanSnap(const Plan& plan, double small);
    std::optional<Hit> nearest(PlanPoint p, double radius, const std::set<std::string>& hidden) const;

private:
    struct Segment {
        PlanPoint a, b;
        int layer;
    };
    struct Centre {
        PlanPoint at;
        int layer;
    };
    long long cell(double x, double y) const;
    const Plan& plan_;
    std::vector<Segment> segments_;
    std::vector<Centre> centres_;
    std::unordered_map<long long, std::vector<int>> cells_, middles_;
    double size_ = 1;
};
}
