#pragma once

// The purger of the host source of the allocator: the decay of the dirty
// chunks of the process (the purge of foundation/alloc/Window.h) and of its free
// spans (the purge of foundation/alloc/Spans.h).
//
//   mint_host_chunk_purger(ctx, decay)
//                    the purger of the host in a Box, or no value while
//                    another purger of the host lives
//   with_host_chunk_purger(ctx, body)
//                    runs body with the purger in the frame of the call, or
//                    is false while another purger of the host lives
//   purger.step(ctx) one bounded step of the purge, for a caller that keeps
//                    the period itself
//   purger.purge(ctx, now)
//                    one bounded step of the purge of the host source when
//                    the decay time passed or a generation is carried, and
//                    its step, or no value
//   purger.trim(ctx) purges both dirty generations at once, and gives the
//                    sum of the censuses of its steps
//   purger.time_to_next_step(now)
//                    the time from now to the next step that purge takes,
//                    for a caller that parks until then
//
// Decay
//   The host source reads no clock.  Its dirty chunks have two generations, and the
//   steps of a purge give the pages of the older one back and then flip them
//   (purge_step of foundation/alloc/Window.h).  The span source keeps its free spans
//   in two generations too, and it flips in the same call.  One step gives back at
//   most kChunkPurgeBytesPerStep bytes of chunks and kSpanPurgeBytesPerStep bytes of
//   spans, so one call of purge takes a bounded time.  The purger starts a
//   generation once for each decay time D: purge takes a step when D or more
//   passed since the start of the period.  A step that spends its bound carries
//   the rest, and each later call takes the next step at once, until the step
//   that flips.  The next period starts at the reading of that flip.  So each
//   chunk that a purge gives back was dirty at least D, and at most 2D plus the
//   time of the steps and between two calls.  The same holds for a span that no
//   take needed.  The first call starts the first period and purges nothing.
//   A reading before the start of the period, such as a reading that the
//   caller kept, purges nothing, and the period keeps its start.  The time is
//   a reading of CLOCK_MONOTONIC, which only a reader of fixy/os/Time.h
//   makes, so no caller gives a time that the clock never returned.  The
//   monotonic clock stops while the host sleeps, so a sleep does not count
//   toward the decay.
//
// Boxes
//   A slow heap puts the runs of its free pages into its boxes, and purge gives them back
//   (foundation/alloc/RunBox.h).  So the thread of the heap waits for no such call.  A heap
//   that finds a page which is due after the next flip tells the root, and it fills its boxes at
//   its first slow paths after that flip.  So purge looks at the boxes kBoxWait after such a
//   flip, and again kBoxWait after each look that found one.  Each look that finds no box
//   doubles the time to the next one.  So a period with a due page and no box has ten looks
//   more than one with no due page.
//   One look makes at most one call, for at most kBoxCallPages pages in kMaxFreeRuns runs.
//   Small boxes of several heaps share it, and two full boxes need two calls.
//   time_to_next_step is zero while a box waits for the next call.
//   Each step of a period looks too.  A box tells if the page step of its heap goes on.  When a
//   box of the period came from such a step, the next period looks at the boxes as after a due
//   page, because the heap tells of no page of its earlier step.  The rule reads that fact and no
//   wait, because a heap with few slow paths fills its next box late, and the wait can be long
//   then.  With no such box and no due page, the period has only the look of its step.  So an
//   idle process wakes for its steps alone, and a box that comes then waits for one decay time
//   at most.
//   The first look opens the chain of the boxes, and the end of the purger closes it.  A purger
//   that takes only steps with no period, or a trim, opens no chain, and each heap then makes its
//   own calls.
//
// Trim
//   trim takes steps until two flips, so each dirty chunk of the host goes
//   back, also a chunk that went dirty just before the call.  It has no
//   bound, for a caller that asks for each page, such as under the pressure
//   of memory.  The trim keeps the start of the period.  Its two flips leave
//   the parity of the epoch as it was, so a chunk that goes dirty after the
//   trim waits a whole period again.
//
// One purger
//   The purge of the host is a private member of HostChunkPurge of
//   foundation/alloc/Purge.h, which makes the proof of the one purger of the
//   host.  HostChunkPurge befriends only HostChunkPurgeDoor, whose one
//   definition below reaches the purge only for the purger, so no other code
//   purges the host source.  The purger holds the singleton claim of
//   HostChunkPurgerTag: a second mint gives no value while a purger lives,
//   and the end of the purger frees the claim for the next mint.  The purger
//   does not move, so the mint builds it in a Box, and one thread at a time
//   holds the Box.  The home row of HostChunkPurgeDoor in
//   utils/rule-table.txt names this header as its one home.
//   A purger ends with no word to the memory helper (fixy/os/MemoryHelper.h),
//   which looks for the claim itself.  So free memory goes back within four
//   decay times after the end of a purger.
//
// Context
//   A step gives its ranges back with one process_madvise, and a range that this
//   call does not take goes back with a madvise of its own.  So purge and trim
//   take a context that admits both calls.  The mint also allocates the Box, so
//   its context also owns Alloc.  The publish stage of the background thread
//   (src/BackgroundThread.cpp) holds the purger of the process.  It takes a
//   step after each message and before each park, and it parks until the
//   time of the next step, so an idle process returns its pages too.
//
// This header is in the layer X3_os of utils/rule-table.txt.  It issues no
// system call itself: the root of foundation/alloc/Root.h gives the pages back
// through the page source.  It reads only the light header
// foundation/alloc/Purge.h of the allocator, and no header of the heap.
// src/fixy/os/ChunkPurger.cpp holds the bodies of the period and the steps,
// so each caller shares one body.

#include <fixy/atoms/Syscall.h>
#include <fixy/os/ClockSource.h>
#include <fixy/os/GrantKey.h>
#include <foundation/Linear.h>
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

// The decay time of the purger of the process: 2 s.  A free page can wait three
// decay times: up to one for the first flip, one more in its heap, and one in a
// chunk that the heap gave up in between.  After a free of many objects, the small
// work of the thread holds some of their chunks for a few seconds more.  So 2 s is the
// longest time with which a program is down to its live memory 10 s after the free, in
// each phase of the period.  A page that the program takes again within one decay time
// never goes back.
inline constexpr ::foundation::os::Nanoseconds kHostChunkDecay{std::uint64_t{2000000000}};

// The time from a flip to the first look at the boxes of the heaps, and from a box to the next look: 1 ms
// (the boxes).  A slow heap has less than kBusyHeapPaths slow paths in a period, so it has at most one slice
// in 1.9 ms, and the purger looks between two slices of it.  With a longer time, a slice of a heap with many
// slow paths finds its boxes full, and the pages go back later than with own calls of the heap.
inline constexpr ::foundation::os::Nanoseconds kBoxWait{std::uint64_t{1000000}};

// A reading of CLOCK_MONOTONIC in nanoseconds.
using MonotonicReading = ::fixy::MonotonicClockBytes<std::uint64_t>;

// The tag of the one purger of the host of the process (the singleton
// claim).
struct HostChunkPurgerTag final {};

// A context that purges: its row admits the two calls of a step.
template <class Ctx>
concept CtxPurgesChunks = ::fixy::ContextAdmitsCallSet<Ctx, ::fixy::atom::syscall::SyscallId::process_madvise,
                                                       ::fixy::atom::syscall::SyscallId::madvise>;

// A context that mints a purger: it purges, and it owns Alloc for the Box.
template <class Ctx>
concept CtxMintsChunkPurger =
    CtxPurgesChunks<Ctx> && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Alloc>;

class HostChunkPurger;

// A body of with_host_chunk_purger, which borrows the purger for its call.
template <class Body>
concept PurgerBody = ::foundation::linear::LentNothrowCall<Body const&, HostChunkPurger&>;

}  // namespace fixy::pages

// The one definition of the door of the one purger of the host to the purge
// of the host source (foundation/alloc/Purge.h).  HostChunkPurge befriends
// it, and the home row of utils/rule-table.txt names this header as its one
// home.  Its member is private, and its one friend is the purger, so only the
// purger purges the host source.  No object of the class exists.
class foundation::alloc::HostChunkPurgeDoor final : ::foundation::NoObject<HostChunkPurgeDoor> {
    friend class ::fixy::pages::HostChunkPurger;

    // One step of the purge of the host source.
    [[nodiscard]] static PurgeStep purge_() noexcept { return HostChunkPurge::step_(); }

    // One call for the boxes of the heaps, and the end of the service of them.
    [[nodiscard]] static BoxService serve_boxes_() noexcept { return HostChunkPurge::serve_boxes_(); }
    static void close_boxes_() noexcept { HostChunkPurge::close_boxes_(); }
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
    // Leaves each waiting box to its heap, with no call of the kernel, and then frees the claim.
    ~HostChunkPurger();

    // The decay time of the purger.
    [[nodiscard]] ::foundation::os::Nanoseconds decay() const noexcept { return decay_; }

    // One step of the purge of the host source, and its step (decay): when a
    // generation is carried, or when the decay time passed since the start of
    // the period.  The step that flips starts the next period at now.  Else
    // it gives no value: at the first call, which starts the first period,
    // and for a reading before the start of the period.  Between two steps it
    // looks at the boxes of the heaps at their time, and that gives no value
    // too.  Complexity: two compares, or one call for the boxes and one bounded
    // step of the purge of the host source.
    template <class Ctx>
        requires CtxPurgesChunks<Ctx>
    [[nodiscard]] ::foundation::core::Option<::foundation::alloc::PurgeStep>
    purge(Ctx const& /*ctx*/, MonotonicReading const& now) noexcept {
        return purge_at_(now);
    }

    // One step of the purge of the host source, with no look at the period.  The
    // caller lets a decay time pass after each step that flips.  Complexity: one
    // bounded step.
    template <class Ctx>
        requires CtxPurgesChunks<Ctx>
    [[nodiscard]] ::foundation::alloc::PurgeStep step(Ctx const& /*ctx*/) noexcept {
        return ::foundation::alloc::HostChunkPurgeDoor::purge_();
    }

    // The time from now to the next work of purge, a step or a look at the
    // boxes, whichever comes first: zero before the first call, which starts
    // the period, while a generation is carried, while a box waits for the next
    // call, and when the time of one of the two passed.  A reading before
    // the start of the period gives the whole time.  A caller parks until then,
    // such as the publish stage of the background thread.  Complexity: two
    // compares.
    [[nodiscard]] ::foundation::os::Nanoseconds time_to_next_step(MonotonicReading const& now) const noexcept;

    // Takes steps of the purge of the host source until two flips, and gives
    // the sum of their censuses (decay).  A carried generation ends at the
    // first flip.  The period keeps its start.  Complexity: the steps of two
    // generations of the host source, with no bound.
    template <class Ctx>
        requires CtxPurgesChunks<Ctx>
    [[nodiscard]] ::foundation::alloc::PurgeCensus trim(Ctx const& /*ctx*/) noexcept {
        return trim_();
    }

private:
    template <class Ctx>
        requires CtxMintsChunkPurger<Ctx>
    friend ::foundation::core::Option<::foundation::core::Box<HostChunkPurger>>
    mint_host_chunk_purger(Ctx const& ctx, ::foundation::os::Nanoseconds decay) noexcept;

    template <class Ctx, class Body>
        requires CtxPurgesChunks<Ctx> && PurgerBody<Body>
    friend bool with_host_chunk_purger(Ctx const& ctx, Body const& body) noexcept;

    HostChunkPurger(::foundation::permissions::SingletonClaim<HostChunkPurgerTag>&& claim,
                    ::foundation::os::Nanoseconds decay) noexcept
        : claim_{static_cast<::foundation::permissions::SingletonClaim<HostChunkPurgerTag>&&>(claim)}, decay_{decay} {}

    // The bodies of purge and trim, which take no context
    // (src/fixy/os/ChunkPurger.cpp), so each caller shares one body.
    [[nodiscard]] ::foundation::core::Option<::foundation::alloc::PurgeStep>
    purge_at_(MonotonicReading const& now) noexcept;
    [[nodiscard]] ::foundation::alloc::PurgeCensus trim_() noexcept;

    // One look at the boxes, and the time to the next one (the boxes).
    void serve_boxes_(MonotonicReading const& now) noexcept;

    // The claim of the one purger of the host, which the end of the purger
    // frees.
    ::foundation::permissions::SingletonClaim<HostChunkPurgerTag> const claim_;
    ::foundation::os::Nanoseconds decay_{std::uint64_t{0}};
    // The reading at the start of the period, after the first call.
    ::foundation::core::Option<MonotonicReading> period_start_{};
    // The progress of the last step: carried while a generation waits for
    // its next step.
    ::foundation::alloc::PurgeProgress last_progress_{::foundation::alloc::PurgeProgress::flipped};
    // The reading of the last look at the boxes or of the last flip, after the first look, which
    // opened the chain, and the time from it to the next look.
    ::foundation::core::Option<MonotonicReading> box_start_{};
    ::foundation::os::Nanoseconds box_wait_{kBoxWait};
    // True when a box of this period came from a page step that goes on.
    bool has_step_rest_ = false;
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

// Runs body with the purger of the host in the frame of the call, so it takes no block (one
// purger).  False with no call of body while another purger of the host lives.
template <class Ctx, class Body>
    requires CtxPurgesChunks<Ctx> && PurgerBody<Body>
[[nodiscard]] bool with_host_chunk_purger(Ctx const& /*ctx*/, Body const& body) noexcept {
    CRUCIBLE_LET_ELSE(claim, ::foundation::permissions::mint_singleton_claim<HostChunkPurgerTag>(), false);
    HostChunkPurger purger{static_cast<::foundation::permissions::SingletonClaim<HostChunkPurgerTag>&&>(claim),
                           kHostChunkDecay};
    ::foundation::linear::call_lent(body, purger);
    return true;
}

}  // namespace fixy::pages
