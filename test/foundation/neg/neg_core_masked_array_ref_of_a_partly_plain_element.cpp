// The door ref_masked of a MaskedArray reads each member of the element.
//
// Violation: the element holds an Atomic key, and a plain count beside it.  One
// atomic member does not make the whole element safe for two writers.
//
// Expected diagnostic: the refused twin of ref_masked names the value doors.

#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {
struct Slot {
    ::foundation::core::Atomic<std::uint64_t> key{};
    std::uint64_t count = 0;
};
}  // namespace

int main() {
    ::foundation::core::MaskedArray<Slot> array = ::foundation::core::mint_masked_array<Slot>(
        ::foundation::effects::testing::test().alloc, ::foundation::core::MaskedCount::constant<4>());
    array.ref_masked(1)->count = 5;
    return 0;
}
