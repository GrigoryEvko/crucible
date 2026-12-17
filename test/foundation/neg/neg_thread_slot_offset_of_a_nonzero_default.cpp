// Negative-compile test. This file must fail to compile.
//
// The cell of a new slot offset holds the zero bytes of a free run in each
// block, and the mint writes no block.  A cell whose default member
// initializer is not zero would start with a value that T{} does not give,
// so the mint refuses it.
//
// Expected diagnostic: the constraints of SlotCell are not satisfied.

#include <foundation/ThreadSlot.h>

#include <cstdint>

namespace {

struct CountFromSeven {
    std::uint64_t count = 7;
};

}  // namespace

int main() {
    auto const offset = ::foundation::mint_slot_offset<CountFromSeven>();
    static_cast<void>(offset.byte_offset());
    return 0;
}
