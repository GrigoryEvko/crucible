// The bodies of the turns of the purge of the host of the publish stage
// (crucible/HostPurgeTurn.h).
//
// The turns are a unit of their own, so the pipeline unit
// src/BackgroundThread.cpp holds none of their code.

#include <crucible/HostPurgeTurn.h>

#include <fixy/Core.h>
#include <fixy/os/ChunkPurger.h>
#include <fixy/os/Futex.h>
#include <fixy/os/Time.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PageSource.h>

#include <utility>

namespace crucible::detail {

HostPurgeTurn::HostPurgeTurn(MakeRegionCtx const& ctx) noexcept
    : clock_{::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(ctx)} {}

::foundation::os::Nanoseconds HostPurgeTurn::take(MakeRegionCtx const& ctx) noexcept {
    // The metadata log reads the time of the turn, so the clock comes first, also with no purger.
    last_ = clock_.read(::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx)).ok();
    if (first_.is_none()) first_ = last_;
    CRUCIBLE_LET_ELSE(reading, (::fixy::Option<::fixy::pages::MonotonicReading>{last_}),
                      ::fixy::pages::kHostChunkDecay);
    if (purger_.is_none()) {
        ::foundation::os::Nanoseconds const rest = rest_of_the_mint_(reading);
        if (rest.raw() != 0) return rest;
        asked_ = last_;
        purger_ = ::fixy::pages::mint_host_chunk_purger(ctx, ::fixy::pages::kHostChunkDecay);
    }
    return purger_.with_mut(
        [&ctx, &reading](auto purger) noexcept -> ::foundation::os::Nanoseconds {
            static_cast<void>(purger->purge(ctx, reading));
            return purger->time_to_next_step(reading);
        },
        []() noexcept -> ::foundation::os::Nanoseconds { return ::fixy::pages::kHostChunkDecay; });
}

::foundation::os::Nanoseconds
HostPurgeTurn::rest_of_the_mint_(::fixy::pages::MonotonicReading const& now) const noexcept {
    constexpr ::foundation::os::Nanoseconds kNoRest{uint64_t{0}};
    for (::fixy::pages::MonotonicReading const& asked : asked_)
        return now.elapsed_since(asked).match(
            [](::foundation::os::Nanoseconds waited) noexcept {
                return ::fixy::saturating_sub(::fixy::pages::kHostChunkDecay, waited);
            },
            [kNoRest]() noexcept { return kNoRest; });
    return kNoRest;
}

::fixy::Option<::fixy::futex::Deadline>
HostPurgeTurn::deadline_after(MakeRegionCtx const& ctx, ::foundation::os::Nanoseconds wait) const noexcept {
    return ::fixy::futex::Deadline::after(
               clock_, ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx),
               wait.raw())
        .ok();
}

::fixy::Option<::foundation::os::Nanoseconds> HostPurgeTurn::time_of_turn() const noexcept {
    for (::fixy::pages::MonotonicReading const& first : first_)
        for (::fixy::pages::MonotonicReading const& last : last_)
            return last.elapsed_since(first);
    return ::fixy::none;
}

}  // namespace crucible::detail
