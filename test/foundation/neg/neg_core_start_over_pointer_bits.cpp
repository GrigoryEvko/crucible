// Negative compile test.  This file must fail to compile.
//
// A pointer over the bytes of a file names an address that the file chose.  A read
// through it reaches any memory of the process, so start_as_array refuses a pointer,
// also over the address of the storage (BitValid of foundation/core/Scalar.h).

#include <foundation/core/Array.h>

#include <cstddef>
#include <cstdint>

int main() {
    alignas(std::uint64_t*) foundation::core::FixedArray<unsigned char, 8> bytes{};
    foundation::lifetime::start_as_array<std::uint64_t const*>(&*bytes.get(0).expect("the array holds 8 bytes"),
                                                               std::size_t{1});
    return 0;
}
