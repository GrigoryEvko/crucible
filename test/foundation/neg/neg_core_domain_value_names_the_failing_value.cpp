// Negative-compile test. This file must fail to compile.
//
// A proof over each value of std::uint16_t whose predicate is false at one
// value, in two parts.  The static_assert of the proof fails, and its
// message names that value.
//
// Expected diagnostic: the static assertion fails with the report of the
// proof, which names the value 4242.

#include <foundation/core/Domain.h>

#include <cstdint>

inline constexpr auto refuses_4242 = [](std::uint16_t value) noexcept { return value != 4242; };
constexpr auto each_word = ::foundation::core::for_each_value<std::uint16_t, refuses_4242, 2>();
static_assert(each_word.holds(), each_word.report());

int main() { return 0; }
