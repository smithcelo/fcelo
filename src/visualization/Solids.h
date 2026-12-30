#pragma once
#include "core/joints/JointDesign.h"
#include "core/model/StructuralModel.h"
#include "core/sections/Shapes.h"
#include "core/stairs/Stairs.h"
#include "visualization/Camera3D.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

// Vista 3D com as seções reais: monta os volumes e os desenha com memória de profundidade
// (o que está na frente cobre o que está atrás, também onde as peças se atravessam).
namespace viga::view {

enum class SolidKind { Column, Beam, Slab, Footing, Stair, Work, Joint };

// Uma peça desenhada: o que o clique devolve.
struct SolidItem {
    SolidKind kind = SolidKind::Beam;
    int id = 0;
    bool operator==(const SolidItem&) const = default;
};

struct SolidFace {
    std::vector<model::Point3> corners;  // convexa e plana
    bool smooth = false;                 // faz parte de uma superfície curva: sem linha nas divisas
};

struct Solid {
    SolidItem item;
    std::uint32_t colour = 0xff9aa3ad;   // 0xAARRGGBB
    std::vector<SolidFace> faces;
};

// Contorno de uma seção com as medidas dela: partes convexas que cobrem a área e as linhas
// de fora (e do furo, nos tubos). Pontos (z, y) a partir do centro de gravidade: z na
// largura, y na altura.
struct Outline {
    using Point = std::pair<double, double>;
    std::vector<std::vector<Point>> parts;
    std::vector<std::vector<Point>> loops;
    bool smooth = false;
    bool empty() const { return parts.empty(); }
    double top() const;        // maior y
    double halfWidth() const;  // maior |z|
    double area() const;
};
Outline outlineOf(const std::string& shape, const std::vector<double>& dimensions);

// Barra com a seção real. Vigas horizontais ficam com o topo na cota dos nós, como o piso;
// as demais, centradas no eixo. Sem medidas (seção personalizada ou por definir), vazio.
Solid barSolid(const model::StructuralModel& m, model::ElementId id);
// Corte de um pilar na cota z (planta).
Solid columnCut(const model::StructuralModel& m, model::ElementId id, double z);
// Laje com o topo na cota dos cantos.
Solid slabSolid(const model::StructuralModel& m, int id);
// Partes de uma fundação, em planta (X, Y a partir do nó) e em altura (0 no nó, para baixo
// negativo): sapata, viga e, nos blocos, um metro de cada estaca.
struct FootingPart {
    std::vector<std::array<double, 2>> outline;
    double low = 0, high = 0;
    bool pile = false;
    std::vector<std::array<double, 2>> top;  // contorno em cima, com os mesmos cantos; vazio = igual ao de baixo
};
std::vector<FootingPart> footingParts(const model::StructuralModel& m, const model::Footing& f);
Solid footingSolid(const model::StructuralModel& m, int id);
// Muro, reservatório ou consolo, na posição dele.
Solid workSolid(const model::StructuralModel& m, const model::Work& work);
Solid jointSolid(const joints::JointDesign& design);  // chapas e parafusos
Solid stairSolid(int id, const stairs::Layout& layout, double thickness);

// Imagem dos volumes, em pixels.
class SolidImage {
public:
    // detail: pixels da imagem por ponto da tela da câmera.
    void begin(int width, int height, double detail);
    // Desenha tudo e as linhas nas arestas, em todos os núcleos.
    void draw(const std::vector<Solid>& solids, const Camera3D& camera);
    int width() const { return width_; }
    int height() const { return height_; }
    // 0xAARRGGBB, linha por linha; transparente onde não há nada.
    const std::vector<std::uint32_t>& pixels() const { return colour_; }
    // A peça num ponto da tela; nulo se não houver nenhuma.
    const SolidItem* at(QPointF screen) const;
    // Há uma peça na frente deste ponto, mais perto que a folga (m)?
    bool covers(model::Point3 p, const Camera3D& camera, double slack = 0.6) const;
    bool empty() const { return items_.empty(); }
    void clear() { width_ = height_ = 0, items_.clear(); }  // guarda a memória para o próximo quadro

private:
    struct Face;
    void fill(const Face& face, int from, int to);
    int width_ = 0, height_ = 0;
    double detail_ = 1;
    std::vector<std::uint32_t> colour_;
    std::vector<float> depth_;
    std::vector<std::uint32_t> plane_;  // identifica a face plana de cada pixel
    std::vector<std::int32_t> item_;    // posição em items_, a partir de 1
    std::vector<SolidItem> items_;
};
}
