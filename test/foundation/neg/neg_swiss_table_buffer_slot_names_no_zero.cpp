// Negative compile test.  This file must fail to compile.
//
// A new table lends slots of zero bytes.  No enumerator of this slot has the value zero,
// so each slot of a new table would hold a value that the enumeration does not name.  The
// table takes only a slot type of which zero bytes are a value.

#include <foundation/SwissTableBuffer.h>

#include <cstddef>
#include <cstdint>

namespace {
enum class Weekday : std::uint8_t {
    monday = 1,
    tuesday = 2
};
}  // namespace

int main() { return static_cast<int>(sizeof(::foundation::SwissTableBuffer<Weekday>)); }
