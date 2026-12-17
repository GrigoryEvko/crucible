// Negative-compile test. This file must fail to compile.
//
// A power of two takes an unsigned word, so a remainder is one AND and a
// quotient is one shift with no sign to keep.  The mint refuses a signed word.

#include <foundation/core/PowerOfTwo.h>

namespace {
struct RingTag final {};
}  // namespace

int main() {
    auto const power = ::foundation::core::mint_power_of_two<RingTag>(int{64});
    return power.is_some() ? 0 : 1;
}
