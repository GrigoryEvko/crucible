// Negative-compile test. This file must fail to compile.
//
// The tag of a stamp names its clock, so a time in nanoseconds and a tick
// of a heap are two types.  The distance between stamps of two clocks has
// no meaning, and steps_since refuses it.

#include <foundation/core/Stamp.h>

#include <cstdint>

namespace {
struct NanosecondTag final {};
struct TickTag final {};
}  // namespace

int main() {
    ::foundation::core::Stamp<NanosecondTag, std::uint64_t> const now{std::uint64_t{10}};
    ::foundation::core::Stamp<TickTag, std::uint64_t> const tick{std::uint64_t{3}};
    return now.steps_since(tick).is_some() ? 0 : 1;
}
