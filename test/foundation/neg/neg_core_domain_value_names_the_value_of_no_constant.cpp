// Negative-compile test. This file must fail to compile.
//
// A proof over each value of std::uint8_t whose predicate shifts by the
// width at one value.  That call is no constant expression.  The walk tests
// each call first, so the static_assert of the proof fails with a message
// that names the value, in place of a stop of the build with no input.
//
// Expected diagnostic: the static assertion fails with the report of the
// proof, which names the value 200 and the kind "no constant".

#include <foundation/core/Domain.h>

#include <cstdint>

inline constexpr auto shifts_by_width_at_200 = [](std::uint8_t value) noexcept {
    int const count = value == 200 ? 32 : 1;
    return (1U << count) != 0U;
};
constexpr auto each_byte = ::foundation::core::for_each_value<std::uint8_t, shifts_by_width_at_200>();
static_assert(each_byte.holds(), each_byte.report());

int main() { return 0; }
