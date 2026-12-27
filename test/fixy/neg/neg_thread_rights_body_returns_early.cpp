// Negative compile test.  This file must fail to compile.
//
// One path of a body of run_beside_rights returns before its ticket ends.  That path has no proof
// to give back, so the two returns have two types.
//
// Expected diagnostic: the return of the early path has no value, and the other one gives the
// EndProof of the ticket.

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
    auto body = [&ended](::fixy::thread::BesideIndex index, Ticket ticket,
                         auto const&) noexcept -> ::foundation::EndProof<Ticket> {
        if (index.raw() == 1) return;
        return std::move(ticket).end_at(ended);
    };
    static_cast<void>(::fixy::thread::run_beside_rights(ctx, ::fixy::thread::ThreadOptions{}, std::move(tickets), body,
                                                        []() noexcept {}));
    return 0;
}
