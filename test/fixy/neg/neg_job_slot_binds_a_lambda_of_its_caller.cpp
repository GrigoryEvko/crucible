// Negative compile test.  This file must fail to compile.
//
// A caller binds a job slot to a mutable lambda of its own and runs it two times.
// The lambda could keep a Ref of its own local in a capture, and the second run reads
// the capture, when the frame of the first run has ended.  The bind of the slot is
// private, and only a JobFrame of a pool calls it.  The bind is closed for each body,
// so this one keeps nothing.

#include <fixy/concurrent/ErasedJob.h>

#include <utility>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

struct Member {};

int main() {
    rig::core::Atomic<int> sum{0};
    auto body = [&sum, kept = rig::Element{rig::core::none}](Member&) mutable noexcept {
        static_cast<void>(sum.fetch_add_acq_rel(kept.match(
            [](auto const& number) noexcept { return number->value.load_acquire(); }, []() noexcept { return 0; })));
        kept = rig::Element{rig::core::none};
    };
    ::fixy::concurrent::JoinHalf<decltype(body), Member> half{std::move(body)};
    Member member{};
    ::fixy::concurrent::JobSlot<Member> slot{};
    slot.bind_(half);
    slot.run(member);
    slot.run(member);
    return sum.load_acquire();
}
