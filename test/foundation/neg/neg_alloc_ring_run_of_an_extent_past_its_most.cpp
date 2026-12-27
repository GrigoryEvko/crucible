// Negative-compile test. This file must fail to compile.
//
// The door of a run from a View of a fixed extent checks nothing at run time,
// so its constraint bounds the extent.  A View of one record more than the run
// holds gives no run.
//
// Expected diagnostic: the extent is past the most records of the run.

#include <foundation/alloc/ReservedRing.h>
#include <foundation/core/Array.h>

#include <cstdint>

int main() {
    ::foundation::core::FixedArray<std::uint64_t, 3> const records{};
    auto const run = ::foundation::alloc::RingRun<std::uint64_t, 2>::of(records.view());
    return run.view().size() == 3 ? 0 : 1;
}
