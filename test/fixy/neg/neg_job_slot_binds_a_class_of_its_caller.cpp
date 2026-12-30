// Negative compile test.  This file must fail to compile.
//
// A caller binds a job slot to a half of its own.  The body could keep a Ref of its own
// local in a member, and a second run reads the member, when the frame of the first run
// has ended.  The slot calls the half of its binder, so its bind is private, and only a
// JobFrame of a pool calls it.  The bind is closed for each body, so this one keeps nothing.

#include <fixy/concurrent/ErasedJob.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

struct Member {};

struct KeepsNumber {
    rig::Element kept{rig::core::none};
    void operator()(Member&) noexcept {}
};

int main() {
    ::fixy::concurrent::JoinHalf<KeepsNumber, Member> half{KeepsNumber{}};
    Member member{};
    ::fixy::concurrent::JobSlot<Member> slot{};
    slot.bind_(half);
    slot.run(member);
    slot.run(member);
    return 0;
}
