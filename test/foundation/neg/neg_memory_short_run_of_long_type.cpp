// Negative-compile test. This file must fail to compile.
//
// Seventeen words of 8 bytes are 136 bytes, and a short run holds at most 128.
//
// Expected diagnostic: the constraint on the most elements.

#include <foundation/core/MemoryRuns.h>

#include <cstddef>
#include <cstdint>

inline void copy_up_to_seventeen(std::uint64_t& to, std::uint64_t const& from, std::size_t count) noexcept {
    ::foundation::os::copy_short<17, ::foundation::os::RunRelation::apart>(&to, &from, count);
}

int main() {}
