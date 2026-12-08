// Negative-compile test.  This file must fail to compile.
//
// An erased address names no type of its own, so a read back reads it as each
// type that the caller names.  A read back of a 4-byte object as an 8-byte
// type reads past the object.  So the erased address has no member that reads
// it back, and the door of detail that a holder of the base calls is the one
// read back.

#include <foundation/core/CallRef.h>

#include <cstdint>

int main() {
    std::uint32_t small_value = 7;
    ::foundation::core::ErasedAddress const address = ::foundation::core::mint_erased_address(small_value);
    std::uint64_t const wide = address.restore();
    return static_cast<int>(wide);
}
