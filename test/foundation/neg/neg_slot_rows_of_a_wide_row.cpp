// Negative-compile test. This file must fail to compile.
//
// A slot row holds at most kMaxSlotRowBytes bytes, so the reservation of the
// rows of each slot holds at most 1 GiB.  A row of one more word has no
// mint.
//
// Expected diagnostic: the constraints of SlotRowsShape are not satisfied.

#include <foundation/SlotRows.h>

#include <cstdint>

int main() {
    auto rows =
        ::foundation::mint_slot_rows<std::uint64_t, ::foundation::kMaxSlotRowBytes / sizeof(std::uint64_t) + 1>();
    static_cast<void>(rows);
    return 0;
}
