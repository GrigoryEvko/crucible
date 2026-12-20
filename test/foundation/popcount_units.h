#pragma once

// The other unit of test_core_scalar_bits.  On x86_64 the build compiles
// popcount_unit_baseline.cpp for x86-64, which has no POPCNT, so popcount
// there is the SWAR form of foundation/core/Bits.h, also in a build at
// x86-64-v3.  The unit of the test takes the target of its preset, and each
// unit keeps its own body, because popcount is in the inline namespace of
// each target.

#include <cstdint>

namespace crucible::test {

[[nodiscard]] int popcount_of_baseline_unit(std::uint64_t value) noexcept;

// True when the baseline unit runs the SWAR form: its target is below the
// step sse42 and is no aarch64 target.  The body reads only a macro.
[[nodiscard]] bool is_baseline_unit_swar() noexcept;

}  // namespace crucible::test
