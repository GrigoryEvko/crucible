#pragma once

// Two accesses of a race test in two threads, one after the other in time,
// with no order that ThreadSanitizer knows.
//
// A test that needs the report of a race runs its two accesses through
// run_in_turn.  Three facts of ThreadSanitizer give its form:
//
//   - It can miss a race of two accesses that happen at one time.  So the
//     second access starts after the end of the first one.
//   - It gives no report of a race with an access whose stack it no longer
//     holds.  So the first thread stays alive until the end of the second
//     access.
//   - It reports no more race on a word after its first report there.  So a
//     program with two races gives each of them an object of its own.
//
// The two threads step a count with relaxed order.  Such a step publishes
// nothing, so it gives the two accesses no order.

#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace racing_turns {

namespace eff = ::foundation::effects;
using StarterCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
using Count = ::fixy::thread::BesideCount<2>;

// The steps of the two threads: the first access ended, and the second access
// ended.
using Steps = ::foundation::core::Atomic<std::uint32_t, ::foundation::core::Counter>;

// Waits until the two threads made count steps.
inline void wait_for_steps(Steps const& steps, std::uint32_t count) noexcept {
    while (steps.load_acquire() < count) {
        CRUCIBLE_SPIN_PAUSE;
    }
}

// Runs earlier in one thread, and then later in another thread.
template <class Earlier, class Later>
void run_in_turn(Earlier earlier, Later later) noexcept {
    Steps steps{0};
    ::fixy::thread::run_beside_each(
        StarterCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, Count::check(2).expect("two threads"),
        [earlier, later, &steps](::fixy::thread::BesideIndex index) noexcept {
            if (index.raw() == 0) {
                earlier();
                static_cast<void>(steps.fetch_add_relaxed(1));
                wait_for_steps(steps, 2);
            } else {
                wait_for_steps(steps, 1);
                later();
                static_cast<void>(steps.fetch_add_relaxed(1));
            }
        },
        []() noexcept {})
        .expect("the door starts the threads");
}

}  // namespace racing_turns
