// Negative compile test.  This file must fail to compile.
//
// A caller binds a job slot to a mutable lambda of its own and runs it two times.
// The lambda keeps a Ref of its own local in a capture, and the second run reads
// the Ref, when the frame of the first run has ended.  The bind of the slot is
// private, and only a JobFrame of a pool calls it.

#include <fixy/concurrent/ErasedJob.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

struct Member {};

int main() {
    rig::core::Atomic<int> sum{0};
    auto body = [&sum, kept = rig::Element{rig::core::none}](Member&) mutable noexcept {
        static_cast<void>(sum.fetch_add_acq_rel(kept.match(
            [](auto const& number) noexcept { return number->value.load_acquire(); }, []() noexcept { return 0; })));
        rig::SharedNumber const local{};
        rig::Element& target = kept;
        target = rig::core::some(rig::core::to(local));
    };
    Member member{};
    ::fixy::concurrent::JobSlot<Member> slot{};
    slot.bind_(body);
    slot.run(member);
    slot.run(member);
    return sum.load_acquire();
}
