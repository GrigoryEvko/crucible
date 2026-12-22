// Negative-compile test. This file must fail to compile.
//
// The type gives at most four elements, and the call names five.
//
// Expected diagnostic: the attribute error of the count.

#include <foundation/core/MemoryRuns.h>

#include <cstdint>

void copy_five_of_four(std::uint64_t& to, std::uint64_t const& from) noexcept;

void copy_five_of_four(std::uint64_t& to, std::uint64_t const& from) noexcept {
    ::foundation::os::copy_short<4, ::foundation::os::RunRelation::apart>(&to, &from, 5);
}

int main() {}
