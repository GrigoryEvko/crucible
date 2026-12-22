// Negative compile test.  This file must fail to compile.
//
// Each worker parks on a slot of its own, and a wake marks one slot, so two
// threads that park on one slot can lose a wake.  find_work is a door of the
// seat of a worker only, and a roster has no find_work that takes the index
// of a worker, which any thread could give.
//
// Expected diagnostic: the roster has no member find_work.

#include <fixy/Core.h>
#include <fixy/concurrent/SleepRoster.h>
#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;

using RosterCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

int main() {
    ::fixy::FixedArray<::fixy::concurrent::WorkerPlace, 1> const places{};
    ::fixy::concurrent::SleepRoster<1> roster{places.view(), ::foundation::os::WaitBudget::zero()};
    auto const found = roster.find_work(
        RosterCtx{eff::testing::bg()}, ::fixy::concurrent::RosterWorker{0},
        [](::fixy::concurrent::SearchReach /*reach*/) noexcept { return ::fixy::Option<int>{::fixy::some(1)}; });
    static_cast<void>(found);
    return 0;
}
