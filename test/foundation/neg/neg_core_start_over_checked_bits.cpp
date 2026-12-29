// Negative compile test.  This file must fail to compile.
//
// The bytes come from outside the program, and a header with an enumeration and a bool
// has bytes that are no value of it.  A read of such a member is undefined behavior, so
// start_as_array refuses the class (BitValid of foundation/core/Scalar.h).

#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <cstdint>

namespace {
enum class Kind : std::uint8_t {
    first = 1,
    second = 2
};
struct Header {
    Kind kind = Kind::first;
    bool is_final = false;
    std::uint16_t count = 0;
};
}  // namespace

int main() {
    namespace core = ::foundation::core;
    alignas(Header) core::FixedArray<std::byte, sizeof(Header)> const bytes{};
    ::foundation::lifetime::start_as_array<Header>(bytes.view());
    return 0;
}
