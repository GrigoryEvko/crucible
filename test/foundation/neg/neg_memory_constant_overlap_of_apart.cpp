// Negative-compile test. This file must fail to compile.
//
// The two runs share an element, and the door gives them as apart.
//
// Expected diagnostic: the evaluation calls the function that names the
// overlap.

#include <foundation/core/Array.h>
#include <foundation/core/MemoryRuns.h>
#include <foundation/core/Region.h>

using ::foundation::core::build_fixed_array;
using ::foundation::core::FixedArray;
using ::foundation::core::foreign_first;

static_assert(build_fixed_array<int, 3>([](auto run) noexcept {
                  ::foundation::os::copy_run<::foundation::os::RunRelation::apart>(foreign_first(run) + 1,
                                                                                   foreign_first(run), 2);
              })
              == FixedArray<int, 3>{0, 0, 0});

int main() {}
