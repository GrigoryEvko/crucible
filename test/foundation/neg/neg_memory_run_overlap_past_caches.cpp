// Negative-compile test. This file must fail to compile.
//
// A store past the caches can go behind a load of the same copy.  So a copy of
// two runs that can overlap takes no such store.
//
// Expected diagnostic: the constraint on the relation and the store class.

#include <foundation/core/MemoryRuns.h>

namespace os = ::foundation::os;

inline void copy_what_can_overlap(float& to, float const& from) noexcept {
    os::copy_run<os::RunRelation::may_overlap, os::StoreClass::past_caches>(&to, &from, 1);
}

int main() {}
