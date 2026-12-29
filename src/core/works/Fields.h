#pragma once
#include "core/works/Work.h"

#include <string>
#include <variant>
#include <vector>

// Os dados de cada peça, um a um: o arquivo grava por key, a janela mostra label, unit e scale.
// Uma lista só, para que nenhum campo exista num lugar e falte no outro.
namespace viga::works {
struct Field {
    std::string key;
    std::variant<double*, int*, bool*> at;
    std::string group, label, unit;
    double scale = 1;                  // valor na tela = valor SI × scale
    int places = 1;
    std::vector<std::string> choices;  // só para int*
    std::string tip;
};
std::vector<Field> fieldsOf(model::RetainingWall& w);
std::vector<Field> fieldsOf(model::Tank& t);
std::vector<Field> fieldsOf(model::Corbel& c);
std::vector<Field> fieldsOf(model::Work& w);  // os da peça que ela guarda
}
