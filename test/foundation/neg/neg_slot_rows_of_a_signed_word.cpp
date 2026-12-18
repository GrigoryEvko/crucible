// Negative-compile test. This file must fail to compile.
//
// A word of a slot row is an unsigned word of 32 or 64 bits, so an add to a
// word wraps modulo 2^N with no overflow of a signed type.  The mint of rows
// of a signed word does not exist.
//
// Expected diagnostic: the constraints of SlotRowsShape are not satisfied.

#include <foundation/SlotRows.h>

#include <cstdint>

int main() {
    auto rows = ::foundation::mint_slot_rows<std::int64_t, 16>();
    static_cast<void>(rows);
    return 0;
}
