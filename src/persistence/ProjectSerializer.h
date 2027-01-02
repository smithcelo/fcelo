#pragma once
#include "core/drawing/Underlay.h"
#include "core/actions/Wind.h"
#include "core/concrete/Purchase.h"
#include "core/model/StructuralModel.h"
#include "core/solver/Options.h"
#include "visualization/SnapGrid.h"

#include <filesystem>
#include <nlohmann/json.hpp>

// Formato .viga, documentado em docs/formato_projeto.md.
namespace viga::persistence {

inline constexpr int kFormatMajor = 3, kFormatMinor = 2;
// Projetos com nós fora do plano Y = 0; versões anteriores recusam o arquivo em vez de achatá-lo.
inline constexpr int kFormatMajor3d = 4;
// Apoios ou cargas fora do plano: a versão 4 do programa os ignoraria calada.
inline constexpr int kFormatMajorSpatial = 5;
// Lajes ou pilares detalhados: versões anteriores perderiam as cargas ou os dados.
inline constexpr int kFormatMajorFloors = 6;
// Cargas acidentais ou de vento: versões anteriores somariam os dois sentidos do vento.
inline constexpr int kFormatMajorActions = 7;
// Escadas ou elevadores: versões anteriores calculariam sem as cargas deles.
inline constexpr int kFormatMajorStairs = 8;
// Laje de contorno livre, com abertura, ou calculada por malha: versões anteriores não a leriam.
inline constexpr int kFormatMajorMesh = 9;
// Lajes treliçadas e nervuradas: versões anteriores as calculariam como maciças.
inline constexpr int kFormatMajorRibs = 10;
// Com mais de 12 barras fixadas numa face de pilar (parede) ou no anel:
inline constexpr int kFormatMajorWalls = 11;
// Com sapata de divisa ou associada, ou bloco sobre estacas:
inline constexpr int kFormatMajorFoundations = 12;
// Largura dos pilares no cálculo, pilar com face alinhada, viga rebaixada e duas bitolas escolhidas.
inline constexpr int kFormatMajorJoints = 13;
// Sapata corrida e radier.
inline constexpr int kFormatMajorRafts = 14;
// Laje maciça biapoiada e sapata inclinada: versões anteriores calculariam outra peça.
inline constexpr int kFormatMajorShapes = 15;
// Solo ignorado com kv informado: versões anteriores pendurariam o prédio em molas.
inline constexpr int kFormatMajorSoil = 16;
// Radier e sapata corrida no prédio, laje lisa contra o vento, temperatura e retração: versões anteriores
// calculariam sem eles.
inline constexpr int kFormatMajorTogether = 17;
// Muros de arrimo, reservatórios e consolos: versões anteriores perderiam as peças e as cargas delas.
inline constexpr int kFormatMajorWorks = 18;
// Perfis laminados com raio e dados da verificação de barras de aço: versões anteriores não conhecem a seção.
inline constexpr int kFormatMajorSteel = 19;
// Ligações: versões anteriores as perderiam.
inline constexpr int kFormatMajorJointsOfSteel = 20;
// Vento em galpão: ações com a segunda pressão interna.
inline constexpr int kFormatMajorShedWind = 21;
// Vigas mistas de aço e concreto.
inline constexpr int kFormatMajorComposite = 22;
// Laje como mesa das vigas.
inline constexpr int kFormatMajorSlabFlange = 23;
// Perfis de chapa dobrada e terças presas à telha.
inline constexpr int kFormatMajorFolded = 24;
// Perfil Z e suporte de terça.
inline constexpr int kFormatMajorPurlins = 25;
// Cartola, tubo de chapa dobrada e nó de treliça soldado.
inline constexpr int kFormatMajorTrusses = 26;
// 27.0: apoio de tesoura e altura da parede abaixo do modelo, no vento.
inline constexpr int kFormatMajorRoofs = 27;
// 28.0: suporte de longarina em pilar de concreto e portão no vento.
// 29.0: tesoura em pilar de aço (chapa de topo, apoio sobre o pilar e terça na alma dele).
inline constexpr int kFormatMajorCladding = 28;
// 30.0: chapa de topo dos dois lados do pilar, cada uma com a sua barra.
inline constexpr int kFormatMajorSteelPosts = 29;
inline constexpr int kFormatMajorTwoSides = 30;
// 31.0: vento de galpão com o apoio abaixo do chão (shed.below negativo).
inline constexpr int kFormatMajorBuried = 31;
// Regras de armação com que o projeto foi gravado pela última vez; 0 em arquivos anteriores.
inline constexpr int kDetailingRules = 53;

struct Project {
    model::StructuralModel model;
    view::SnapGrid snap;
    solver::Options analysis;
    actions::WindSettings wind;  // os últimos dados usados no cálculo do vento
    concrete::Purchase purchase;  // barra comercial e preços informados
    std::vector<drawing::Underlay> underlays;  // plantas de arquitetura atrás do desenho
    int rules = kDetailingRules;  // as do arquivo aberto
    // JSON lido do arquivo: preserva campos que esta versão não conhece.
    nlohmann::ordered_json source = nlohmann::ordered_json::object();
};

// Lançam std::runtime_error com mensagem para o usuário.
Project fromJson(const std::string& text);
std::string toJson(const Project& project);
Project load(const std::filesystem::path& file);
void save(const std::filesystem::path& file, const Project& project);
}
