#pragma once
#include <string>
#include <string_view>

namespace viga::audit {
// SHA-256 (FIPS 180-4) em hexadecimal minúsculo.
std::string sha256(std::string_view data);
}
