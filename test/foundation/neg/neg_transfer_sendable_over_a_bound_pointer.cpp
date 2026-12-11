// Negative-compile test. This file must fail to compile.
//
// A statement of sendable{} on a class that holds a pointer to an object of a
// class that states thread_bound{} would give that object to another thread,
// which could then write it.  The check of the statement reads the target of
// each pointer, so the first question of SendableOwned stops the build and
// names the bound class.  The raw pointer member is the shape under test, so
// it stands in a probe region.

#include <foundation/Quarantine.h>
#include <foundation/Transfer.h>

namespace bound_pointer {

struct[[= ::foundation::transfer::thread_bound{}]] Sink {
    int handle = 0;
};

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[check-statement-sendable]: the check of a statement of sendable{} reads the target of a raw pointer")
struct[[= ::foundation::transfer::sendable{}]] Courier {
    Sink* sink = nullptr;
};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // namespace bound_pointer

static_assert(::foundation::transfer::SendableOwned<bound_pointer::Courier>);

int main() { return 0; }
