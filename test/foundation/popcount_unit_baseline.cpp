// The unit of test_core_scalar_bits with no POPCNT instruction.  On x86_64
// the build compiles this file with -march=x86-64, so popcount is the SWAR
// form of foundation/core/Bits.h here, also in a build at x86-64-v3.

#include "popcount_units.h"

#include <foundation/core/Bits.h>

namespace crucible::test {

int popcount_of_baseline_unit(std::uint64_t value) noexcept { return ::foundation::core::popcount(value); }

bool is_baseline_unit_swar() noexcept {
#if !defined(__SSE4_2__) && !defined(__aarch64__)
    return true;
#else
    return false;
#endif
}

}  // namespace crucible::test
