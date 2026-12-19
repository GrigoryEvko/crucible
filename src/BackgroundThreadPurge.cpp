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
    if (purger_.is_none()) purger_ = ::fixy::pages::mint_host_chunk_purger(ctx, ::fixy::pages::kHostChunkDecay);
    if (purger_.is_none()) return ::fixy::pages::kHostChunkDecay;
    ::fixy::Option<::fixy::pages::MonotonicReading> now =
        clock_.read(::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx)).ok();
    if (now.is_none()) return ::fixy::pages::kHostChunkDecay;
    ::fixy::pages::MonotonicReading const reading = std::move(now).expect("the test above found a reading");
    ::fixy::Box<::fixy::pages::HostChunkPurger> held = purger_.take().expect("the test above found the purger");
    static_cast<void>(held->purge(ctx, reading));
    ::foundation::os::Nanoseconds const wait = held->time_to_next_step(reading);
    purger_ = ::fixy::Option<::fixy::Box<::fixy::pages::HostChunkPurger>>::some(std::move(held));
    return wait;
}

::fixy::Option<::fixy::futex::Deadline> HostPurgeTurn::take_before_park(MakeRegionCtx const& ctx) noexcept {
    ::foundation::os::Nanoseconds const wait = take(ctx);
    return ::fixy::futex::Deadline::after(
               clock_, ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx),
               wait.raw())
        .ok();
}

}  // namespace crucible::detail
