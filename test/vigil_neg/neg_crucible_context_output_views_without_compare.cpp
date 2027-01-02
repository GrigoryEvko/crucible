// Negative-compile test.  This file must fail to compile.
//
// A kernel writes the slot that the region names.  The write gives the result of the live
// program only when the replay compares the tensors, so with_output_views takes the proof of the
// compare.
//
// Expected diagnostic: no with_output_views takes the proof of the pool and the body alone.

#include <crucible/CrucibleContext.h>

namespace {
[[maybe_unused]] bool write_slots(crucible::CompiledScope& scope,
                                  crucible::PoolAllocator::BackedView const& backed) noexcept {
    return scope.with_output_views<float>(backed, [](auto&) noexcept {}).is_ok();
}
}  // namespace

int main() { return 0; }
