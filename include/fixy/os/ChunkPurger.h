#pragma once

// The purger of the host source of the allocator: the decay of the dirty
// chunks of the process (the purge of foundation/alloc/Window.h).
//
//   mint_host_chunk_purger(ctx, decay)
//                    the purger of the host in a Box, or no value while
//                    another purger of the host lives
//   purger.purge(ctx, now)
//                    one bounded step of the purge of the host source when
//                    the decay time passed or a generation is carried, and
//                    its step, or no value
//   purger.trim(ctx) purges both dirty generations at once, and gives the
//                    sum of the censuses of its steps
//
// Decay
//   The host source reads no clock.  It keeps the dirty chunks of each node
//   in two generations, and the steps of a purge empty the older one and then
//   flip them (purge_step of foundation/alloc/Window.h).  One step gives back
//   at most kPurgeRunsPerStep runs, so one call of purge takes a bounded
//   time.  The purger starts a generation once for each decay time D: purge
//   takes a step when D or more passed since the start of the period.  A
//   step that spends its bound carries the rest, and each later call takes
//   the next step at once, until the step that flips.  The next period starts
//   at the reading of that flip.  So each chunk that a purge gives back was
//   dirty at least D, and at most 2D plus the time of the steps and between
//   two calls.  The first call starts the first period and purges nothing.
//   A reading before the start of the period, such as a reading that the
//   caller kept, purges nothing, and the period keeps its start.  The time is
//   a reading of CLOCK_MONOTONIC, which only a reader of fixy/os/Time.h
//   makes, so no caller gives a time that the clock never returned.  The
//   monotonic clock stops while the host sleeps, so a sleep does not count
//   toward the decay.
//
//   trim takes steps until two flips, so each dirty chunk of the host goes
//   back, also a chunk that went dirty just before the call.  It has no
//   bound, for a caller that asks for each page, such as under the pressure
//   of memory.  The trim keeps the start of the period.  Its two flips leave
//   the parity of the epoch as it was, so a chunk that goes dirty after the
//   trim waits a whole period again.
//
// One purger
//   The purge of the host takes the proof of the one purger of the host
//   (purge_host_chunks of foundation/alloc/Purge.h).  Only the definition of
//   HostChunkPurgeDoor below makes it, and only for the purger, so no other
//   code purges the host source.  The purger holds the singleton claim of
//   HostChunkPurgerTag: a second mint gives no value while a purger lives,
//   and the end of the purger frees the claim for the next mint.  The purger
//   does not move, so the mint builds it in a Box, and one thread at a time
//   holds the Box.  The home row of HostChunkPurgeDoor in
//   utils/rule-table.txt names this header as its one home.
//
// Context
//   A purge issues madvise(MADV_DONTNEED), so purge and trim take a context
//   that admits that call.  The mint also allocates the Box, so its context
//   also owns Alloc.  The publish stage of the background thread
//   (src/BackgroundThread.cpp) holds the purger of the process.
//
// This header is in the layer X3_os of utils/rule-table.txt.  It issues no
// system call itself: the root of foundation/alloc/Root.h issues the madvise
// of each run through the page source.  It reads only the light header
// foundation/alloc/Purge.h of the allocator, and no header of the heap.

#include <fixy/atoms/Syscall.h>
#include <fixy/os/ClockSource.h>
#include <fixy/os/GrantKey.h>
#include <foundation/NoObject.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/Purge.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PageSource.h>
#include <foundation/permissions/SingletonClaim.h>

#include <cstddef>
#include <cstdint>

namespace fixy::pages {

// The decay time of the purger of the process: 10 s.
inline constexpr ::foundation::os::Nanoseconds kHostChunkDecay{std::uint64_t{10000000000}};

// A reading of CLOCK_MONOTONIC in nanoseconds.
using MonotonicReading = ::fixy::MonotonicClockBytes<std::uint64_t>;

// The tag of the one purger of the host of the process (the singleton
// claim).
struct HostChunkPurgerTag final {};

// A context that purges: its row admits madvise.
template <class Ctx>
concept CtxPurgesChunks = ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::madvise, Ctx>;

// A context that mints a purger: it purges, and it owns Alloc for the Box.
template <class Ctx>
concept CtxMintsChunkPurger =
    CtxPurgesChunks<Ctx> && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Alloc>;

class HostChunkPurger;

}  // namespace fixy::pages

// The one definition of the owner of the proof of the one purger of the host
// (foundation/alloc/Purge.h).  The home row of utils/rule-table.txt names
// this header as its one home.  Its member is private, and its one friend is
// the purger, so only the purger purges the host source.  No object of the
// class exists.
class foundation::alloc::HostChunkPurgeDoor final : ::foundation::NoObject<HostChunkPurgeDoor> {
    friend class ::fixy::pages::HostChunkPurger;

    // One step of the purge of the host source, with the proof of the one
    // purger.
    [[nodiscard]] static PurgeStep purge_() noexcept {
        ChunkPurgeWriter<HostChunkPurgeDoor> const writer{};
        return purge_host_chunks(writer);
    }
};

namespace fixy::pages {

template <class Ctx>
    requires CtxMintsChunkPurger<Ctx>
[[nodiscard]] ::foundation::core::Option<::foundation::core::Box<HostChunkPurger>>
mint_host_chunk_purger(Ctx const& ctx, ::foundation::os::Nanoseconds decay) noexcept;

// The one purger of the host of the process (one purger).  A purge and a trim
// change the period, so one thread at a time reads it, and the purger is not
// Shareable.  The thread that holds the Box owns it.
class[[= ::foundation::transfer::not_shareable{}]] HostChunkPurger final {
public:
    HostChunkPurger(HostChunkPurger const&) = delete("a purger holds the one claim of the purger of the host");
    HostChunkPurger(HostChunkPurger&&) =
        delete("a moved purger would leave a second purger of the host, with no claim");
    HostChunkPurger&
    operator=(HostChunkPurger const&) = delete("a purger holds the one claim of the purger of the host");
    HostChunkPurger& operator=(HostChunkPurger&&) = delete("a purger holds the one claim of the purger of the host");
    ~HostChunkPurger() = default;

    // The decay time of the purger.
    [[nodiscard]] ::foundation::os::Nanoseconds decay() const noexcept { return decay_; }

    // One step of the purge of the host source, and its step (decay): when a
    // generation is carried, or when the decay time passed since the start of
    // the period.  The step that flips starts the next period at now.  Else
    // it gives no value: at the first call, which starts the first period,
    // and for a reading before the start of the period.  Complexity: one
    // compare, or one bounded step of the purge of the host source.
    template <class Ctx>
        requires CtxPurgesChunks<Ctx>
    [[nodiscard]] ::foundation::core::Option<::foundation::alloc::PurgeStep>
    purge(Ctx const& /*ctx*/, MonotonicReading const& now) noexcept {
        using Stepped = ::foundation::core::Option<::foundation::alloc::PurgeStep>;
        if (period_start_.is_none()) {
            period_start_ = ::foundation::core::Option<MonotonicReading>::some(now);
            return Stepped{};
        }
        if (last_progress_ == ::foundation::alloc::PurgeProgress::flipped && !is_due_(now)) return Stepped{};
        ::foundation::alloc::PurgeStep const step = ::foundation::alloc::HostChunkPurgeDoor::purge_();
        last_progress_ = step.progress;
        if (step.progress == ::foundation::alloc::PurgeProgress::flipped) {
            period_start_ = ::foundation::core::Option<MonotonicReading>::some(now);
        }
        return Stepped::some(step);
    }

    // Takes steps of the purge of the host source until two flips, and gives
    // the sum of their censuses (decay).  A carried generation ends at the
    // first flip.  The period keeps its start.  Complexity: the steps of two
    // generations of the host source, with no bound.
    template <class Ctx>
        requires CtxPurgesChunks<Ctx>
    [[nodiscard]] ::foundation::alloc::PurgeCensus trim(Ctx const& /*ctx*/) noexcept {
        ::foundation::alloc::PurgeCensus total{};
        std::uint32_t flips = 0;
        while (flips < 2) {
            ::foundation::alloc::PurgeStep const step = ::foundation::alloc::HostChunkPurgeDoor::purge_();
            total = ::foundation::alloc::add_census(total, step.census);
            if (step.progress == ::foundation::alloc::PurgeProgress::flipped) ++flips;
        }
        last_progress_ = ::foundation::alloc::PurgeProgress::flipped;
        return total;
    }

private:
    template <class Ctx>
        requires CtxMintsChunkPurger<Ctx>
    friend ::foundation::core::Option<::foundation::core::Box<HostChunkPurger>>
    mint_host_chunk_purger(Ctx const& ctx, ::foundation::os::Nanoseconds decay) noexcept;

    HostChunkPurger(::foundation::permissions::SingletonClaim<HostChunkPurgerTag>&& claim,
                    ::foundation::os::Nanoseconds decay) noexcept
        : claim_{static_cast<::foundation::permissions::SingletonClaim<HostChunkPurgerTag>&&>(claim)}, decay_{decay} {}

    // True when the decay time passed from the start of the period to now.
    // The arm reads a copy of the decay, so it reaches no writer of the start
    // of the period.
    [[nodiscard]] bool is_due_(MonotonicReading const& now) const noexcept {
        ::foundation::os::Nanoseconds const decay = decay_;
        return period_start_.match(
            [decay, &now](MonotonicReading const& start) noexcept {
                return now.elapsed_since(start).match(
                    [decay](::foundation::os::Nanoseconds elapsed) noexcept { return elapsed >= decay; },
                    []() noexcept { return false; });
            },
            []() noexcept { return false; });
    }

    // The claim of the one purger of the host, which the end of the purger
    // frees.
    ::foundation::permissions::SingletonClaim<HostChunkPurgerTag> const claim_;
    ::foundation::os::Nanoseconds decay_{std::uint64_t{0}};
    // The reading at the start of the period, after the first call.
    ::foundation::core::Option<MonotonicReading> period_start_{};
    // The progress of the last step: carried while a generation waits for
    // its next step.
    ::foundation::alloc::PurgeProgress last_progress_{::foundation::alloc::PurgeProgress::flipped};
};

// The purger of the host with the decay time, in a Box (one purger).  No
// value while another purger of the host lives.  Complexity: one exchange of
// the live count of the claim and one allocation.
template <class Ctx>
    requires CtxMintsChunkPurger<Ctx>
[[nodiscard]] ::foundation::core::Option<::foundation::core::Box<HostChunkPurger>>
mint_host_chunk_purger(Ctx const& ctx, ::foundation::os::Nanoseconds decay) noexcept {
    namespace eff = ::foundation::effects;
    using Minted = ::foundation::core::Option<::foundation::core::Box<HostChunkPurger>>;
    CRUCIBLE_LET_ELSE(claim, ::foundation::permissions::mint_singleton_claim<HostChunkPurgerTag>(), Minted{});
    return Minted::some(::foundation::core::mint_box_built<HostChunkPurger>(
        eff::extract_bare_from_ctx<eff::Effect::Alloc>(ctx), [&claim, decay]() noexcept {
            return HostChunkPurger{static_cast<::foundation::permissions::SingletonClaim<HostChunkPurgerTag>&&>(claim),
                                   decay};
        }));
}

}  // namespace fixy::pages
