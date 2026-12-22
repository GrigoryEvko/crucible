// Negative-compile test. This file must fail to compile.
//
// A short run moves word by word, a load and then its store.  So a store can
// change a word that a later load reads, when the two runs can overlap.
//
// Expected diagnostic: the constraint on the relation.

#include <foundation/core/MemoryRuns.h>

#include <cstddef>
#include <cstdint>

inline void copy_what_can_overlap(std::uint64_t& to, std::uint64_t const& from, std::size_t count) noexcept {
    ::foundation::os::copy_short<4, ::foundation::os::RunRelation::may_overlap>(&to, &from, count);
}

int main() {}
