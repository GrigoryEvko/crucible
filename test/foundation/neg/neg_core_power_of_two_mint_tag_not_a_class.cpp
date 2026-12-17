// Negative-compile test. This file must fail to compile.
//
// The tag of a power of two names its domain, such as an alignment or the
// capacity of a ring.  A number names no domain, so the mint refuses a tag
// that is no class.

#include <foundation/core/PowerOfTwo.h>

#include <cstdint>

int main() {
    auto const power = ::foundation::core::mint_power_of_two<int>(std::uint32_t{64});
    return power.is_some() ? 0 : 1;
}
