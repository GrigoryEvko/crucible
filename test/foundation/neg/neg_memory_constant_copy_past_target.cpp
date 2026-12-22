// Negative-compile test. This file must fail to compile.
//
// The target holds two elements, and the copy writes three.  A constant
// evaluation compares the addresses of the two runs before the first write, so
// it sees the address past the end.
//
// Expected diagnostic: the address past the array is no constant.

#include <foundation/core/Array.h>
#include <foundation/core/MemoryRuns.h>
#include <foundation/core/Region.h>

using ::foundation::core::build_fixed_array;
using ::foundation::core::FixedArray;
using ::foundation::core::foreign_first;

inline constexpr FixedArray<int, 3> kSource{1, 2, 3};

static_assert(build_fixed_array<int, 2>([](auto run) noexcept {
                  ::foundation::os::copy_run<::foundation::os::RunRelation::apart>(foreign_first(run),
                                                                                   foreign_first(kSource.view()), 3);
              })
              == FixedArray<int, 2>{1, 2});

int main() {}
