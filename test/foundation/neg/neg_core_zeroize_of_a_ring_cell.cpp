// Negative compile test.  This file must fail to compile.
//
// One thread hands a RingCell to the next one through the order of a different word.  A
// memset of the cell keeps no such order, so it races with the taker, and zeroize_bytes
// refuses the cell as it refuses an Atomic (HoldsSharedCell of
// foundation/core/ByteFacts.h).

#include <foundation/core/RingCells.h>
#include <foundation/core/Zeroize.h>

#include <cstdint>

int main() {
    ::foundation::core::RingCell<std::uint64_t> cell{};
    ::foundation::core::zeroize_bytes(cell);
    return 0;
}
