// Negative compile test.  This file must fail to compile.
//
// A pointer over the bytes of a file names an address that the file chose.  A read
// through it reaches any memory of the process, so start_as_array refuses a pointer,
// also over the address of the storage (BitValid of foundation/core/Scalar.h).

#include <foundation/core/Array.h>

#include <cstdint>

int main() {
    alignas(std::uint64_t*) unsigned char bytes[sizeof(std::uint64_t*)]{};
    ::foundation::lifetime::start_as_array<std::uint64_t const*>(&bytes[0], 1);
    return 0;
}
