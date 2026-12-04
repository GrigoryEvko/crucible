// Negative-compile test. This file must fail to compile.
//
// A pair of a std::uint8_t and a std::uint16_t holds 24 bits, so its domain
// holds 2^24 inputs.  for_each_pair takes only a pair of at most 16 bits,
// so the domain stays at most 65536 inputs.
//
// Expected diagnostic: no for_each_pair takes the two types, and the
// constraint on the sum of their sizes is false.

#include <foundation/core/Domain.h>

#include <cstdint>

inline constexpr auto each_pair_holds = [](std::uint8_t, std::uint16_t) noexcept { return true; };

int main() { return ::foundation::core::for_each_pair<std::uint8_t, std::uint16_t, each_pair_holds>().holds() ? 0 : 1; }
