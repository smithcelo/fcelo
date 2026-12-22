#pragma once

namespace viga::model {

// Restrições independentes no nó. Os tipos da interface são combinações delas.
struct Support {
    bool ux = false, uy = false, rz = false;
    bool operator==(const Support&) const = default;
};
inline constexpr Support kRoller{false, true, false}, kPinned{true, true, false}, kFixed{true, true, true},
    kGuided{false, true, true};
}
