#pragma once

// Waits whose spin is longer than their deadline.
//
// A wait with a deadline ends its spin there (the policy of
// fixy/concurrent/EventCount.h).  The time of a wait depends on the load of the
// host, but its processor time does not.  A door that spins past its deadline takes
// the whole 10 milliseconds of LongestSpin in each wait, and a correct door takes
// about the 50 microseconds of the deadline.  The bound of the test lies far from
// both.

#include <fixy/Core.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/os/ClockSource.h>
#include <fixy/os/Futex.h>
#include <fixy/os/Time.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace deadline_spin {

namespace eff = ::foundation::effects;
using ::fixy::concurrent::operator""_ms;

using LongestSpin = ::fixy::concurrent::SpinFor<10_ms>;
inline constexpr std::uint32_t kWaits = 10;
inline constexpr std::uint64_t kDeadlineNanos = 50000;
// Half of the time of kWaits whole spins.
inline constexpr std::uint64_t kMostProcessorNanos = 50000000;

// True when kWaits calls of wait, each with a deadline of its own, take less
// processor time than half of their spins.  Each call also gets the lent objects,
// such as an end of a channel, because a closure must not capture a linear object
// by reference.  The caller makes sure that each wait ends at its deadline.
template <class Wait, class... Lent>
[[nodiscard]] bool ends_at_the_deadline(auto const& ctx, Wait&& wait, Lent&... lent) noexcept {
    eff::cap::Nondet const nondet = eff::extract_bare_from_ctx<eff::Effect::Nondet>(ctx);
    auto const clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(ctx);
    auto processor = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::ThreadCpu>(ctx);
    auto const used = [&processor, nondet]() noexcept {
        return processor.read(nondet).expect("the kernel gives the processor time of the thread").peek();
    };
    std::uint64_t const before = used();
    for (std::uint32_t turn = 0; turn < kWaits; ++turn) {
        wait(::fixy::futex::Deadline::after(clock, nondet, kDeadlineNanos).expect("the clock reads"), lent...);
    }
    return used() - before < kMostProcessorNanos;
}

}  // namespace deadline_spin
