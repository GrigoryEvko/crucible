// Negative-compile test. This file must fail to compile.
//
// The constructor of a power of two is consteval, and it stops the build at a
// constant with more than one bit.

#include <foundation/core/PowerOfTwo.h>

#include <cstdint>

namespace {
struct RingTag final {};
}  // namespace

int main() {
    constexpr ::foundation::core::PowerOfTwo<RingTag, std::uint32_t> power{std::uint32_t{48}};
    return static_cast<int>(power.value());
}
