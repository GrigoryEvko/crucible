// Negative compile test.  This file must fail to compile.
//
// The body of a shared job is a named class that could keep a Ref of its own local in a
// mutable cell.  The slot calls the object of its binder through a const
// reference, so the binder reads the cell after the run, when the frame of the
// body has ended.  The slot gives the closure check the const object, and rule 11
// of foundation/Closure.h refuses the member.  The rule reads only the types, so this
// body keeps nothing.
//
// Expected diagnostic: no candidate of bind, with a note on SharedJobBody.

#include <fixy/concurrent/ErasedJob.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

struct Member {};

struct KeepsNumber {
    mutable rig::Cell kept{rig::Slot{rig::core::none}};
    void operator()(Member&) const noexcept {}
};

int main() {
    KeepsNumber body{};
    Member member{};
    ::fixy::concurrent::SharedJobSlot<Member> slot{};
    slot.bind(body);
    slot.run(member);
    return rig::read_number(body.kept);
}
