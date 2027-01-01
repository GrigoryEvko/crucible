#pragma once

// A wait of a test for a state that another thread makes, with a failure
// bound.  A defect then ends the test with the name of the wait, and it does
// not leave the test waiting for ever.  No pass depends on the bound.

#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <fixy/os/Futex.h>
#include <fixy/os/Time.h>
#include <foundation/Platform.h>
#include <foundation/core/Fatal.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>

namespace bounded_wait {

namespace eff = ::foundation::effects;

// The context of a wait, which reads the monotonic clock and may use the
// futex.
using WaitCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

// The failure bound of a wait in nanoseconds of the monotonic clock: far above
// the wake of a parked thread, which takes some microseconds, also on a busy
// host, and far below the timeout of a test.  A bound of time and not of
// pauses, because a pause takes a time that changes with the host.
inline constexpr std::uint64_t kWaitMostNanos = std::uint64_t{20} * 1000 * 1000 * 1000;

// Waits until pred holds.  A wait past kWaitMostNanos of the monotonic clock
// calls at_bound, which can report the state, and ends the process with the name
// of the wait.
template <class Pred, class AtBound>
void wait_for(::fixy::TextView what, Pred const& pred, AtBound const& at_bound) noexcept {
    WaitCtx const ctx{eff::testing::bg()};
    eff::cap::Nondet const nondet = eff::extract_bare_from_ctx<eff::Effect::Nondet>(ctx);
    auto const clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(ctx);
    std::uint64_t const end = ::fixy::futex::Deadline::after(clock, nondet, kWaitMostNanos)
                                  .expect("the monotonic clock gives a reading")
                                  .nanoseconds();
    auto const is_before_end = [&clock, nondet, end]() noexcept {
        return clock.read(nondet).match([end](auto reading) noexcept { return reading.peek() < end; },
                                        [](::foundation::os::Errno) noexcept { return false; });
    };
    while (!pred()) {
        if (!is_before_end()) {
            ::fixy::report(::fixy::Sink::Err,
                           "the wait for {} passed its failure bound of {} ns of the monotonic clock\n", what,
                           kWaitMostNanos);
            at_bound();
            ::fixy::fatal("a wait of a test passed its failure bound of the monotonic clock");
        }
        CRUCIBLE_SPIN_PAUSE;
    }
}

template <class Pred>
void wait_for(::fixy::TextView what, Pred const& pred) noexcept {
    wait_for(what, pred, []() noexcept {});
}

}  // namespace bounded_wait
