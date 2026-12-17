// Negative-compile test. This file must fail to compile.
//
// A run of a slot offset stays in one word of the map of the offsets, so a
// cell holds at most kMaxSlotCellBytes bytes.  A cell of one more unit has
// no run, so the mint refuses it.
//
// Expected diagnostic: the constraints of SlotCell are not satisfied.

#include <foundation/SlotCell.h>

#include <cstdint>

namespace {

struct WideCell {
    ::foundation::core::FixedArray<std::uint64_t, ::foundation::kMaxSlotCellBytes / sizeof(std::uint64_t) + 1> words{};
};

}  // namespace

int main() {
    auto const offset = ::foundation::mint_slot_offset<WideCell>();
    static_cast<void>(offset.byte_offset());
    return 0;
}
