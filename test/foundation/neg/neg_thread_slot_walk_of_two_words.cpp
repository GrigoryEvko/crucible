// Negative-compile test. This file must fail to compile.
//
// The walk over the slots loads one word of each block with acquire order,
// because the thread of the block can write it at the same time.  No one load
// reads a cell of two words, and a reference to the cell would let the body
// read it with no order, so the walk refuses the cell.
//
// Expected diagnostic: the constraint RawAtomicWord is not satisfied.

#include <foundation/SlotCell.h>

#include <cstdint>

namespace {

struct CountAndSum {
    std::uint64_t count = 0;
    std::uint64_t sum = 0;
};

}  // namespace

int main() {
    auto const offset = ::foundation::mint_slot_offset<CountAndSum>();
    std::uint64_t total = 0;
    ::foundation::for_each_slot_word(offset, [&total](CountAndSum const& cell) noexcept { total += cell.sum; });
    return static_cast<int>(total != 0);
}
