#pragma once
#include "core/joints/Joint.h"
#include "core/works/Fields.h"

// Os dados das ligações, um a um, para o arquivo e a janela (como em core/works/Fields).
namespace viga::joints {
std::vector<works::Field> everyField(model::Joint& j);  // todos, para o arquivo
std::vector<works::Field> fieldsOf(model::Joint& j);    // só os que o tipo usa, com o nome certo para ele
}
