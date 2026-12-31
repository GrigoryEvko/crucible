// The frame door with_keys of a BitSet refuses a body that gives the walk of
// the keys out of the frame.
//
// Violation: the body returns the walk of the keys by reference.  The walk
// borrows the words of the set, so the reference would outlive the frame.
//
// Expected diagnostic: BorrowsOnlyFromCalls of foundation/core/Choice.h refuses the
// result, which is a reference.  Thus the call finds no door with_keys.

#include <foundation/core/BitSet.h>

int main() {
    ::foundation::core::BitSet<8> const set{};
    auto const& kept = set.with_keys([](auto const& keys) noexcept -> auto const& { return keys; });
    return static_cast<int>(sizeof(kept));
}
