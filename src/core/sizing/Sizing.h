#pragma once
#include "core/concrete/Params.h"
#include "core/concrete/Purchase.h"
#include "core/foundations/FootingDesign.h"
#include "core/model/StructuralModel.h"

#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

// Sugestão de seções e padronização: compara seções usuais pelo consumo e pelo custo, e
// reduz a poucos tipos. Só sugere: quem aplica é o usuário. Unidades SI.
namespace viga::sizing {

// Valores de partida (R$), para o usuário trocar pelos da obra: só a proporção entre eles
// muda a escolha.
struct Prices {
    double concrete = 600;  // por m³, lançado
    double steel = 12;      // por kg, cortado e montado
    double form = 90;       // por m², das vigas (e das outras peças, quando a delas não é informada)
    double columnForm = -1, slabForm = -1, footingForm = -1;  // negativo: a mesma das vigas
    // Para comparar pilares: o preço da fôrma deles no lugar do das vigas.
    Prices forColumns() const { return withForm(columnForm); }
    Prices forSlabs() const { return withForm(slabForm); }
    Prices forFootings() const { return withForm(footingForm); }
    Prices withForm(double price) const {
        Prices out = *this;
        if (price >= 0) out.form = price;
        return out;
    }
    bool operator==(const Prices&) const = default;
};

// Preços de partida do estudo: os do projeto (Analisar > Preços) e, no que faltar, os da tabela do
// estado. O aço é a média das bitolas do quantitativo, pela massa. Sem tabela e sem preços do
// usuário, ficam os valores fixos acima, e fromTable e own são falsos.
struct StartingPrices {
    Prices prices;
    double classStep = 20;  // R$/m³ a mais a cada 5 MPa
    double filler = 300;    // enchimento das treliçadas (R$/m³)
    std::string region;     // estado da tabela usada; vazio se nenhuma
    bool own = false;       // algum preço é do usuário
    bool operator==(const StartingPrices&) const = default;
};
StartingPrices startingPrices(const model::StructuralModel& m, const concrete::Purchase& purchase, const concrete::Takeoff& takeoff);

struct Consumption {
    double concrete = 0, steel = 0, form = 0;  // m³, kg, m²
    double cost(const Prices& p) const { return concrete * p.concrete + steel * p.steel + form * p.form; }
};

struct Shape {
    double b = 0, h = 0;
    bool operator==(const Shape&) const = default;
};

struct Trial {
    Shape shape;
    bool ok = false;
    std::string reason;  // por que não atende
    Consumption use;
};

// Uma viga ou um pilar inteiro: o detalhamento gravado ou as barras em sequência.
struct Member {
    concrete::BeamDetail detail;
    Shape current;     // a do primeiro trecho
    bool mixed = false;  // pilar que muda de seção ao longo da altura
    Consumption now;   // concreto e fôrma de hoje, trecho a trecho
    double length = 0;
    std::vector<Trial> trials;  // a primeira é a seção atual
};

// As peças de concreto de seção retangular ou quadrada, com bars vazio para todas. O que
// ficou de fora entra em skipped.
std::vector<Member> members(const model::StructuralModel& m, bool columns, const std::set<int>& bars,
                            std::vector<int>* skipped = nullptr);
// O que falta para todas as vigas e pilares de concreto ficarem detalhados: um detalhamento
// para cada viga ou pilar inteiro que ainda não tem, e os gravados a que se emendou uma barra
// (com o mesmo número). Os que não mudam não vêm. As barras que não dá para detalhar entram em
// skipped, e why diz o motivo da primeira.
std::vector<concrete::BeamDetail> toDetail(const model::StructuralModel& m, std::vector<int>* skipped = nullptr,
                                           std::string* why = nullptr);
// Seções usuais a experimentar; width > 0 mantém a largura.
std::vector<Shape> usualShapes(bool columns, double width = 0);
Consumption consumption(const Member& member, const Shape& shape, bool column, double steel);

// O modelo com a seção trocada nessas barras; usa a do projeto com as mesmas medidas, se
// houver, ou cria.
bool hasShape(const model::StructuralModel& m, int bar, const Shape& shape);
int sectionFor(model::StructuralModel& m, const Shape& shape);
model::StructuralModel withShape(const model::StructuralModel& m, const std::vector<int>& bars, const Shape& shape);

// Índice da tentativa escolhida para cada peça (-1: nenhuma atende), com o menor custo
// total e no máximo "types" seções diferentes (0 = livre). Peças sem solução não contam.
std::vector<int> choose(const std::vector<Member>& members, const Prices& prices, int types = 0);

// Cada quantidade de seções diferentes, da escolha livre até o menor número que ainda atende a
// todas as peças que têm solução: tira a que menos encarece e troca por outra enquanto melhorar.
// Vale para muitas seções, onde testar todas as combinações não cabe no tempo.
struct Few {
    int types = 0;
    double cost = 0;
    std::vector<int> picks;  // como em choose
};
std::vector<Few> fewTypes(const std::vector<Member>& members, const Prices& prices);

// Sapatas em no máximo "types" tamanhos (0 = cada uma com o seu), cada tipo com as medidas
// da maior do seu grupo; girar 90° conta como o mesmo tipo. Vazio, com o motivo em error,
// se alguma não tiver solução.
std::map<int, model::Footing> standardFootings(const model::StructuralModel& m, const std::set<int>& ids, int types,
                                               const std::function<foundations::Loads(int footing)>& loads,
                                               std::string* error = nullptr);
}
