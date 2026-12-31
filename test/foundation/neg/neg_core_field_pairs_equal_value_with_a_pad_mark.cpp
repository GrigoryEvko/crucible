// Negative compile test.  This file must fail to compile.
//
// equal_fields asks the list of the rule for each pad part (foundation/core/FieldPairs.h).  The
// rounding mode took the place of a pad byte and kept its mark.  A compare that believes the mark
// would call two objects equal that differ in the value.
//
// Expected diagnostic: left_out does not name the field rounding_mode.

#include <foundation/core/FieldPairs.h>

#include <cstdint>

struct Setting {
    std::uint32_t version = 0;
    [[= ::foundation::core::pad_part{}]] std::uint8_t rounding_mode = 0;
    [[= ::foundation::core::pad_part{}]] std::uint8_t pad = 0;
};

struct SameSetting {
    using left_out = ::foundation::core::LeftOut<^^Setting::pad>;
};

int main() { return ::foundation::core::equal_fields<SameSetting>(Setting{}, Setting{}) ? 0 : 1; }
