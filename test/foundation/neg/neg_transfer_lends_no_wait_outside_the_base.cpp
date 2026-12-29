// Negative-compile test. This file must fail to compile.
//
// The mark lends_no_wait{} tells that no body waits for a sibling through a class.  The
// gate of independent bodies trusts it, so only a class of the base states it.  This class
// lies outside the namespaces of the base, and it holds a cell on which a body can wait.

#include <foundation/Transfer.h>
#include <foundation/core/Atomic.h>

namespace outside_the_base {

struct[[= ::foundation::transfer::synchronized{}]][[= ::foundation::transfer::lends_no_wait{}]] Flag {
    ::foundation::core::Atomic<int> raised{0};
};

}  // namespace outside_the_base

static_assert(::foundation::transfer::first_shared_cell(^^outside_the_base::Flag,
                                                        ::foundation::transfer::NondetTag::Absent)
              != std::meta::info{});

int main() { return 0; }
