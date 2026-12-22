// Negative-compile test. This file must fail to compile.
//
// The source is one word, and the copy reads two.
//
// Expected diagnostic: the attribute error of the read past the object.

#include <foundation/core/MemoryRuns.h>

#include <cstdint>

inline constinit std::uint64_t only_word = 0;

void copy_two_words(std::uint64_t& to) noexcept;

void copy_two_words(std::uint64_t& to) noexcept {
    ::foundation::os::copy_fixed<16, ::foundation::os::RunRelation::apart>(&to, &only_word);
}

int main() {}
