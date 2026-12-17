// Negative-compile test. This file must fail to compile.
//
// A word of the run time goes through the mint, which gives no value for a
// word that is no power of two.  The consteval constructor refuses it.

#include <foundation/core/PowerOfTwo.h>

#include <cstdint>

namespace {
struct RingTag final {};
}  // namespace

int main() {
    std::uint32_t word = 64;
    ::foundation::core::PowerOfTwo<RingTag, std::uint32_t> const power{word};
    return static_cast<int>(power.value());
}
