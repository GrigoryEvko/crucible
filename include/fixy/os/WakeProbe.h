#pragma once

// The sources of the wake cost of the process (the wait facts of the process
// of fixy/os/SpinBudget.h), in their order:
//
//   fix_wake_cost_from_profile(measured)
//                          the measured futex wake of the host profile of the
//                          process, the first source
//   probe_wake_cost_once(ctx)
//                          one probe at the first start of a pipeline or of a
//                          pool, the second source, when no source wrote the
//                          wake cost
//
// Probe
//   The probe starts one responder thread, and the starter and the responder
//   pass a futex word to each other for kWakeProbeRounds round trips.  Each
//   side sleeps on the word with no spin, so each pass is one futex wake of a
//   sleeping thread and the run of that thread.  Before each round the
//   starter waits kProbeRestTurns turns of the plain arm, so the responder is
//   asleep when the starter wakes it.  A round trip is two passes, so the
//   wake cost is half of the median round trip, which a preemption of one
//   round does not move.  The probe runs one time for each process, at most
//   some milliseconds, at the start of a pipeline or of a pool, and never on
//   the record path.
//
// The wake cost changes only the time of a wait, so no result depends on it.

#include <fixy/os/Futex.h>
#include <fixy/os/SpinBudget.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/os/SpinHint.h>
#include <foundation/os/WaitBudget.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace fixy::time {

// The turns of the plain arm that the starter waits before each round of the
// probe, so the responder is asleep (probe): about 30 us of PAUSE.
inline constexpr std::uint32_t kProbeRestTurns = 1024;

// Writes the measured futex wake of the host profile of the process
// (futex_wake of fixy/os/HostProfile.h) as the wake cost of the process, the
// first source.  The load of the host profile of the process calls it when
// the profile holds that measure.  True when the write took: no other
// profile wrote first.
[[nodiscard]] inline bool fix_wake_cost_from_profile(::foundation::os::WaitNanoseconds measured) noexcept {
    return detail::fix_wake_cost_(WakeSource::profile, measured);
}

// The median of the round trips of the probe: the value at the middle place
// after an insertion sort of the kWakeProbeRounds values.  Complexity:
// kWakeProbeRounds squared steps.
[[nodiscard]] constexpr std::uint64_t
median_of_trips(::foundation::core::FixedArray<std::uint64_t, kWakeProbeRounds> trips) noexcept {
    for (std::size_t next = 1; next < kWakeProbeRounds; ++next) {
        for (std::size_t place = next; place > 0; --place) {
            auto const left = ::foundation::core::Index<kWakeProbeRounds>::check(place - 1).expect("a place of a trip");
            auto const right = ::foundation::core::Index<kWakeProbeRounds>::check(place).expect("a place of a trip");
            std::uint64_t const low = trips.at(left);
            std::uint64_t const high = trips.at(right);
            if (low <= high) break;
            trips.set(left, high);
            trips.set(right, low);
        }
    }
    return trips.at(::foundation::core::Index<kWakeProbeRounds>::check(kWakeProbeRounds / 2).expect("the middle trip"));
}

// Probes the wake cost of the process one time, the second source (probe).
// Only the first caller probes, and only while no source wrote the wake cost.
// A start of the responder that fails, and the rate of zero, write nothing,
// so the default stays.
template <class Ctx>
    requires ::fixy::thread::CtxStartsThreads<Ctx> && ::fixy::futex::CtxMayUseFutex<Ctx>
void probe_wake_cost_once(Ctx const& ctx) noexcept {
    if (!detail::claim_wake_probe_()) return;
    TickRate const rate = detail::read_tick_rate_();
    if (rate.multiplier == 0) return;
    ::fixy::futex::FutexWord turn{0};
    // The responder takes the odd value of each round, and gives back the
    // next even value.
    auto responder = [&turn](auto const& own) noexcept {
        for (std::uint32_t round = 0; round < kWakeProbeRounds; ++round) {
            std::uint32_t const asked = 2 * round + 1;
            for (std::uint32_t seen = turn.load_acquire(); seen != asked; seen = turn.load_acquire()) {
                static_cast<void>(::fixy::futex::wait(own, turn, seen));
            }
            turn.store_release(asked + 1);
            static_cast<void>(::fixy::futex::wake_one(own, turn));
        }
    };
    ::foundation::core::FixedArray<std::uint64_t, kWakeProbeRounds> trips{};
    auto starter = [&turn, &trips, &ctx]() noexcept {
        ::foundation::os::SpinArm const arm = ::foundation::os::spin_choice_of_process().plain;
        for (std::uint32_t round = 0; round < kWakeProbeRounds; ++round) {
            for (std::uint32_t rest = 0; rest < kProbeRestTurns; ++rest) {
                ::foundation::os::spin_turn(arm);
            }
            std::uint32_t const answer = 2 * round + 2;
            std::uint64_t const before = ::foundation::os::read_spin_counter();
            turn.store_release(answer - 1);
            static_cast<void>(::fixy::futex::wake_one(ctx, turn));
            for (std::uint32_t seen = turn.load_acquire(); seen != answer; seen = turn.load_acquire()) {
                static_cast<void>(::fixy::futex::wait(ctx, turn, seen));
            }
            std::uint64_t const after = ::foundation::os::read_spin_counter();
            trips.set(::foundation::core::Index<kWakeProbeRounds>::check(round).expect("a round of the probe"),
                      after - before);
        }
    };
    bool const has_run =
        ::fixy::thread::run_beside(ctx, ::fixy::thread::ThreadOptions{}, std::move(responder), std::move(starter))
            .is_ok();
    if (!has_run) return;
    nanoseconds_of(rate, CounterTicks{median_of_trips(trips) / 2})
        .match(
            [](::foundation::os::WaitNanoseconds wake) noexcept {
                static_cast<void>(detail::fix_wake_cost_(WakeSource::probe, wake));
            },
            []() noexcept {});
}

}  // namespace fixy::time
