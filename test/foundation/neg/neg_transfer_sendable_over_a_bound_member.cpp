// Negative-compile test. This file must fail to compile.
//
// A class that states thread_bound{} belongs to one owner thread, and no door
// of foundation/Transfer.h moves it to another thread.  A statement of
// sendable{} on a class that holds such an object would move it with no door.
// The walk checks the statement each time that it reads it for a move, so the
// first question of Sendable stops the build and names the bound class.

#include <foundation/Transfer.h>

namespace bound_member {

struct[[= ::foundation::transfer::thread_bound{}]] Sink {
    int handle = 0;
};

struct[[= ::foundation::transfer::sendable{}]] Parcel {
    Sink sink{};
};

}  // namespace bound_member

static_assert(::foundation::transfer::Sendable<bound_member::Parcel>);

int main() { return 0; }
