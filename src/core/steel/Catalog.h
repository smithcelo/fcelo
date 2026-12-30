#pragma once
#include "core/sections/Section.h"

#include <vector>

// Perfis prontos de aço: W e HP laminados e cantoneiras de abas iguais e U de chapa dobrada. Em metros, sem A e I calculados.
namespace viga::metal {
const std::vector<model::Section>& catalog();
}
