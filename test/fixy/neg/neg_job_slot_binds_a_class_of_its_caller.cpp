// Negative compile test.  This file must fail to compile.
//
// A caller binds a job slot to a named object of its own.  The body keeps a Ref of
// its own local in a member, and the caller reads the member after the run, when
// the frame of the body has ended.  The slot calls the object of its binder, so its
// bind is private, and only a JobFrame of a pool calls it.

#include <fixy/concurrent/ErasedJob.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

struct Member {};

struct KeepsNumber {
    rig::Element kept{rig::core::none};
    void operator()(Member&) noexcept {
        rig::SharedNumber const local{};
        rig::Element& target = kept;
        target = rig::core::some(rig::core::to(local));
    }
};

int main() {
    KeepsNumber body{};
    Member member{};
    ::fixy::concurrent::JobSlot<Member> slot{};
    slot.bind_(body);
    slot.run(member);
    return body.kept.match([](auto const& number) noexcept { return number->value.load_acquire(); },
                           []() noexcept { return 0; });
}
