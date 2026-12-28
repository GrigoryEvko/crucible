// Negative compile test.  This file must fail to compile.
//
// An atomic of the standard library states no mark of the base, and other threads write it
// as they write an Atomic.  A View of its bytes reads them with plain loads, so bytes
// refuses the class that holds it (HoldsSharedCell of foundation/core/ByteFacts.h).

#include <foundation/Quarantine.h>
#include <foundation/core/Algorithms.h>

#include <atomic>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[library-atomic]: the fixture holds an atomic of the standard library, whose bytes the base refuses to read")
namespace {
struct Counted {
    std::atomic<unsigned> count{3};
};
// The record knows each atomic of the library by its name, whatever its value is.
static_assert(::foundation::core::HoldsSharedCell<std::atomic<bool>>
              && ::foundation::core::HoldsSharedCell<std::atomic<int*>>
              && ::foundation::core::HoldsSharedCell<std::atomic_flag>);
}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() {
    Counted const counted{};
    return ::foundation::core::bytes(counted).size() == sizeof(Counted) ? 0 : 1;
}
