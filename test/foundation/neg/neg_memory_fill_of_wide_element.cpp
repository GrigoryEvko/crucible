// Negative-compile test. This file must fail to compile.
//
// A fill writes one byte into each place, and an element of 2 bytes has two
// bytes that can differ.
//
// Expected diagnostic: the concept ByteRunElement asks for one byte.

#include <foundation/core/MemoryRuns.h>

#include <cstdint>

inline void fill_the_word(std::uint16_t& to) noexcept { ::foundation::os::fill_run(&to, std::uint16_t{0x0102}, 1); }

int main() {}
