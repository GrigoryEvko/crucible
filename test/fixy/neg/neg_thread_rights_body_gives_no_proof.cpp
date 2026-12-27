// Negative compile test.  This file must fail to compile.
//
// A body of run_beside_rights gets the right of its thread and gives nothing back.  Its ticket
// ends at its consumer here, but the door cannot tell this body from one that forgets the ticket.
//
// Expected diagnostic: the deleted overload of the door, whose reason asks for the proof.

#include "../thread_right.h"

#include <fixy/Core.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Ctx.h>

#include <utility>

struct Gate final {};

int main() {
    namespace eff = ::foundation::effects;
    using Ticket = ::fixy_test::thread_right::Ticket<Gate>;
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>> const ctx{eff::testing::bg()};
    ::foundation::core::Atomic<std::uint32_t> ended{0};
    ::fixy::FixedList<Ticket, 2> tickets{};
    auto body = [&ended](::fixy::thread::BesideIndex, Ticket ticket, auto const&) noexcept {
        static_cast<void>(std::move(ticket).end_at(ended));
    };
    static_cast<void>(::fixy::thread::run_beside_rights(ctx, ::fixy::thread::ThreadOptions{}, std::move(tickets), body,
                                                        []() noexcept {}));
    return 0;
}
