// Negative-compile test.  This file must fail to compile.
//
// A kernel reads the slot that the region names, and the live program can read another result
// of the same sizes.  So the doors that give the bytes of a slot take the proof that the replay
// compares the tensors.  A body of with_compiled has no such proof.
//
// Expected diagnostic: no input_view takes the position and the proof of the pool alone.

#include <crucible/CrucibleContext.h>

namespace {
[[maybe_unused]] bool read_slot(crucible::CompiledScope& scope,
                                crucible::PoolAllocator::BackedView const& backed) noexcept {
    return scope.input_view<float>(crucible::InputPosition{0}, backed).is_ok();
}
}  // namespace

int main() { return 0; }
