// Negative-compile test. This file must fail to compile.
//
// A count of 12 bytes ends in the middle of the second word of 8 bytes.
//
// Expected diagnostic: the count of bytes is no multiple of the element.

#include <foundation/core/MemoryRuns.h>

#include <cstdint>

inline void copy_a_word_and_a_half(std::uint64_t& to, std::uint64_t const& from) noexcept {
    ::foundation::os::copy_fixed<12, ::foundation::os::RunRelation::apart>(&to, &from);
}

int main() {}
