// Negative-compile test. This file must fail to compile.
//
// The gap of WithGap has no name, so a copy of its bytes brings bytes that no
// code wrote into a second object.
//
// Expected diagnostic: the concept ByteCopyElement refuses the kind padded.

#include <foundation/core/MemoryRuns.h>

#include <cstdint>

struct WithGap {
    std::uint8_t tag = 0;
    std::uint32_t word = 0;
};

inline void copy_with_gaps(WithGap& to, WithGap const& from) noexcept {
    ::foundation::os::copy_run<::foundation::os::RunRelation::apart>(&to, &from, 1);
}

int main() {}
