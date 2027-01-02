#pragma once

// The cache of released spans of the base: resident reservations that an
// owner of pages gave back at its end, kept for the next mint of the same
// key.  An owner of pages that ends hands its span here in place of an
// unmap, and a mint takes a span of its key in place of a new map and a
// fault for each page.  Each owner of pages of the base returns its spans to
// this one cache.
//
//   SpanShape           the bytes of a span, its alignment and the node of its
//                       first page, the key of a span in the cache
//   ResidentSpan        a committed and resident reservation with its key
//   DirtySpan           a span that the cache gives out.  Its bytes hold what
//                       the last owner wrote, so its only doors are zeroed(),
//                       which zeroes each byte, and build_value_init<T>(),
//                       which builds T() over it when T() writes each byte
//                       (ValueInitWritesEachByte of foundation/Lifetime.h).
//                       So no byte of an earlier owner reaches a new owner
//   SpanCache           a cache: take(key, now), release(span, now),
//                       counts(ctx) and with_counts(ctx, body)
//   take_released_span(key), release_span(span), released_span_counts(ctx)
//                       the take, the release and the counts of the one cache
//                       of the process, at the time of the monotonic clock
//
// Limits (SpanCacheLimits)
//   The cache holds at most spans_per_key spans of one key, at most byte_cap
//   bytes over each key, and no span older than max_age, a Nanoseconds.  A take
//   and a release first drop each span past the age, so the decay needs no
//   timer and no thread.  A release that would pass a limit drops the oldest
//   spans until the new span fits, and a span larger than the cap is dropped
//   at once.  At most max_held spans are held at a time.  A dropped span
//   unmaps after the lock of the cache is released, so no unmap runs under
//   the lock.
//
// Threads
//   Each thread that mints or ends an owner of pages writes the cache, under
//   its lock: the holder of the lock is the one writer at each time.  The
//   lock is a Locked of foundation/Locked.h, and only the cold path of a mint
//   or an end takes it.  A take and a release have no context, so they spin
//   at most SpanCache::turns, a stated multiple of the longest section.  When
//   the turns run out, such as for a holder that lost its core, the take
//   misses and the release unmaps its span, and the cache counts a fallback.
//   The counts take a context that owns Div and spin with no bound.  The
//   caller of a cache gives the time, so a test steps it.
//
// Complexity: a take and a release scan the held spans, at most max_held.

#include <foundation/Lifetime.h>
#include <foundation/Locked.h>
#include <foundation/Platform.h>
#include <foundation/StartOrder.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Budget.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Immortal.h>
#include <foundation/core/Index.h>
#include <foundation/core/List.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Fork.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>
#include <new>

namespace foundation::alloc {

// The shape of a span, its key in the cache: a mint takes only a span of its
// own shape.
struct SpanShape {
    std::size_t bytes = 0;
    os::ReserveAlignment alignment = os::ReserveAlignment::page;
    os::NumaNodeId node = os::NumaNodeId::constant<0>();

    [[nodiscard]] constexpr bool operator==(SpanShape const&) const noexcept = default;
};

// The bounds of a cache.
struct SpanCacheLimits {
    std::size_t spans_per_key = 2;
    std::size_t byte_cap = std::size_t{32} << 20;
    // The age past which a take or a release drops a held span: 10 seconds,
    // the decay time of jemalloc for dirty pages.
    os::Nanoseconds max_age{std::uint64_t{10000000000}};
};

// A committed and resident reservation with its key.  The span states
// owns_its_storage of foundation/core/Owner.h: its one pointer, in the
// reservation, names the map that it owns, and no door stores a pointer that
// a caller gives.  It moves with its reservation, whose pages keep their
// address, and it does not copy.
class[[= ::foundation::core::owns_its_storage{}]] ResidentSpan final {
    os::Reservation reservation_;
    os::CommittedRange committed_;
    SpanShape key_{};

public:
    ResidentSpan(os::Reservation&& reservation, os::CommittedRange committed, SpanShape key) noexcept
        : reservation_{static_cast<os::Reservation&&>(reservation)}, committed_{committed}, key_{key} {}

    ResidentSpan(ResidentSpan&&) noexcept = default;
    ResidentSpan(ResidentSpan const&) = delete("a span owns its map alone: a copy would unmap it two times");
    ResidentSpan& operator=(ResidentSpan const&) = delete("a span owns its map alone: a copy would unmap it two times");
    ResidentSpan& operator=(ResidentSpan&&) = delete("an assignment would unmap the map of the target");
    ~ResidentSpan() = default;

    [[nodiscard]] SpanShape key() const noexcept { return key_; }

    // The bytes of the span: the requested bytes, rounded up to whole pages.
    [[nodiscard]] core::View<std::uint8_t> bytes() & noexcept { return reservation_.bytes_of(committed_); }
    void bytes() && = delete("the bytes of a temporary span are unmapped at the end of the full expression");

    // The count of the bytes of the span.
    [[nodiscard]] std::size_t size() noexcept { return reservation_.bytes_of(committed_).size(); }

    // The address of the first byte, as a number, which holds no borrow.
    [[nodiscard]] std::uintptr_t address() const noexcept { return reservation_.address_of(reservation_.whole()); }

    // The key takes the node of the first page, where the kernel placed it.
    // A host that tells no node keeps the node of the key.  Complexity: one
    // call of the kernel.
    void take_node_of_first_page() noexcept {
        os::NumaNodeId const placed = key_.node;
        key_.node = reservation_.node_of_first_page(committed_)
                        .match([](os::NumaNodeId node) noexcept { return node; },
                               [placed](os::Errno) noexcept { return placed; });
    }
};

// A span and the object that a build put at its first byte.
template <class T>
struct BuiltSpan {
    ResidentSpan span;
    T* object = nullptr;
};

class SpanCache;

// A span that the cache gave out, whose bytes hold what its last owner wrote.
// It moves and does not copy.  Its doors consume it, and each one writes each
// byte of the span before it gives the span.
class [[nodiscard]] DirtySpan final {
    friend class SpanCache;

    ResidentSpan span_;

    explicit DirtySpan(ResidentSpan&& span) noexcept : span_{static_cast<ResidentSpan&&>(span)} {}

public:
    DirtySpan(DirtySpan&&) noexcept = default;
    DirtySpan(DirtySpan const&) = delete("a span has one owner: a copy would hand one range to two owners");
    DirtySpan& operator=(DirtySpan const&) = delete("a span has one owner: a copy would hand one range to two owners");
    DirtySpan& operator=(DirtySpan&&) = delete("an assignment would unmap the span of the target");
    ~DirtySpan() = default;

    // Zeroes each byte of the span with one memset, and gives the span.
    // Complexity: O(bytes).
    [[nodiscard]] ResidentSpan zeroed() && noexcept {
        // first_of_ is a hidden friend of View, which the lookup of its
        // arguments finds.
        __builtin_memset(first_of_(core::detail::BaseLayerRead{}, span_.bytes()), 0, span_.size());
        return static_cast<ResidentSpan&&>(span_);
    }

    // Builds T() at the first byte with no memset of the object, and zeroes
    // the bytes of the span after it.  T() writes each byte of the object
    // (ValueInitWritesEachByte), so the span holds no byte of the last owner.
    // Complexity: the cost of T(), and O(bytes - sizeof(T)).
    template <class T>
        requires ::foundation::lifetime::ValueInitWritesEachByte<T>
    [[nodiscard]] BuiltSpan<T> build_value_init() && noexcept {
        std::size_t const bytes = span_.size();
        CRUCIBLE_PRE(sizeof(T) <= bytes);
        std::uint8_t* const first = first_of_(core::detail::BaseLayerRead{}, span_.bytes());
        T* const object = ::new(first) T();
        __builtin_memset(first + sizeof(T), 0, bytes - sizeof(T));
        return BuiltSpan<T>{static_cast<ResidentSpan&&>(span_), object};
    }
};

// The domain of the held bytes of a cache: the budget of the byte cap counts
// them, so no count of another domain passes as held bytes.
struct HeldByteDomain final {};
using HeldBytes = core::CountOf<HeldByteDomain>;

// The counts of a cache, for a test and a report.  fallbacks counts the takes
// that gave a miss and the releases that unmapped their span because the
// turns of the lock ran out.
struct SpanCacheCounts {
    std::size_t held = 0;
    std::size_t held_bytes = 0;
    std::uint64_t takes = 0;
    std::uint64_t hits = 0;
    std::uint64_t releases = 0;
    std::uint64_t drops = 0;
    std::uint64_t fallbacks = 0;
};

class SpanCache final {
    // A held span and the time of its release.
    struct Held {
        ResidentSpan span;
        os::MonotonicStamp released_at{};
    };

    // The spans that a search of the oldest span reads.
    enum class KeyFilter : std::uint8_t {
        any_key,
        one_key,
    };

public:
    // The most spans that a cache holds at a time.
    static constexpr std::size_t max_held = 16;

    // The visits of a held span in the longest section of the lock, a release
    // that drops each held span.  The decay scans the held spans once for
    // each stale span, at most max_held^2 visits.  The drops for the count of
    // one key scan them twice for each drop (count_of_ and oldest_), at most
    // 2 * max_held^2 visits.  The drops for the byte cap scan them once for
    // each drop, at most max_held^2 visits.  So a section visits at most
    // 4 * max_held^2 = 1024 held spans, and no section makes a system call:
    // a dropped span unmaps after the lock.
    static constexpr std::uint32_t section_visits = 4U * std::uint32_t{max_held} * std::uint32_t{max_held};

    // The turns of the spin of a take and of a release: 64 times the visits
    // of the longest section, 65536 turns.  One turn, a read of the claim and
    // a pause, takes at least as long as one visit, a compare of a key and a
    // stamp: a pause is a few cycles on aarch64 and up to about 140 cycles on
    // x86-64.  The factor 64 covers a section whose visits miss the cache.  So
    // a holder that keeps its core leaves the lock long before the turns run
    // out, and only a holder that lost its core runs them out.  The take then
    // misses and the release unmaps its span (SpanCacheCounts::fallbacks).
    static constexpr ::foundation::SpinTurns turns{64U * section_visits};

private:
    using HeldList = core::FixedList<Held, max_held>;
    using HeldIndex = core::Index<max_held>;

    // The state under the lock: the held spans, the counts of the steps that
    // held the lock, and the budget of the held bytes, whose cap is the byte
    // cap of the limits.  The spent part of the budget is the count of the
    // held bytes, so counts.held_bytes stays zero here, and a read of the
    // counts takes the spent part.
    struct State {
        HeldList held{};
        SpanCacheCounts counts{};
        core::Budget<HeldByteDomain> bytes;
    };

    SpanCacheLimits limits_;
    ::foundation::Locked<State> state_;
    // The takes and the releases whose turns ran out.  They never held the
    // lock, so the count is a tally outside it.
    core::Tally fallbacks_{};

    // The index of the oldest held span of the key, or of any key, or none.
    [[nodiscard]] static core::Option<HeldIndex> oldest_(State const& state, KeyFilter filter,
                                                         SpanShape const& key) noexcept {
        core::Option<HeldIndex> oldest{};
        os::MonotonicStamp oldest_at{};
        std::size_t position = 0;
        for (Held const& held : state.held.view()) {
            bool const is_of_key = filter == KeyFilter::any_key || held.span.key() == key;
            if (is_of_key && (oldest.is_none() || held.released_at < oldest_at)) {
                oldest = HeldIndex::check(position);
                oldest_at = held.released_at;
            }
            ++position;
        }
        return oldest;
    }

    // The index of a held span released before the age bound of now, or none.
    // A span released after now, such as in a test that steps its clock
    // back, has no age and stays.
    [[nodiscard]] static core::Option<HeldIndex> stale_(State const& state, SpanCacheLimits const& limits,
                                                        os::MonotonicStamp now) noexcept {
        std::size_t position = 0;
        for (Held const& held : state.held.view()) {
            bool const is_stale =
                os::nanoseconds_since(now, held.released_at).is_some_and([&limits](os::Nanoseconds age) noexcept {
                    return age > limits.max_age;
                });
            if (is_stale) {
                return HeldIndex::check(position);
            }
            ++position;
        }
        return core::Option<HeldIndex>{core::none};
    }

    // Moves the held span at index into dropped, which unmaps it after the
    // lock is released.
    static void drop_(State& state, HeldIndex index, HeldList& dropped) noexcept {
        Held held = state.held.remove(index).expect("the index names a held span");
        state.bytes.refund(HeldBytes{held.span.size()});
        ++state.counts.drops;
        static_cast<void>(dropped.append(static_cast<Held&&>(held)).expect("dropped holds each held span"));
    }

    // Drops each span released before the age bound of now.
    static void decay_(State& state, SpanCacheLimits const& limits, os::MonotonicStamp now,
                       HeldList& dropped) noexcept {
        while (true) {
            core::Option<HeldIndex> stale = stale_(state, limits, now);
            if (stale.is_none()) return;
            drop_(state, static_cast<core::Option<HeldIndex>&&>(stale).expect("the span is stale"), dropped);
        }
    }

    [[nodiscard]] static std::size_t count_of_(State const& state, SpanShape const& key) noexcept {
        std::size_t count = 0;
        for (Held const& held : state.held.view()) {
            if (held.span.key() == key) ++count;
        }
        return count;
    }

    // The section of a take: the newest held span of the key, or none.
    [[nodiscard]] static core::Option<DirtySpan> take_held_(State& state, SpanCacheLimits const& limits,
                                                            SpanShape const& key, os::MonotonicStamp now,
                                                            HeldList& dropped) noexcept {
        ++state.counts.takes;
        decay_(state, limits, now, dropped);
        core::Option<HeldIndex> newest{};
        os::MonotonicStamp newest_at{};
        std::size_t position = 0;
        for (Held const& held : state.held.view()) {
            if (held.span.key() == key && (newest.is_none() || held.released_at >= newest_at)) {
                newest = HeldIndex::check(position);
                newest_at = held.released_at;
            }
            ++position;
        }
        if (newest.is_none()) return core::Option<DirtySpan>{core::none};
        Held held = state.held.remove(static_cast<core::Option<HeldIndex>&&>(newest).expect("a span of the key"))
                        .expect("the index names a held span");
        state.bytes.refund(HeldBytes{held.span.size()});
        ++state.counts.hits;
        return core::Option<DirtySpan>::some(DirtySpan{static_cast<ResidentSpan&&>(held.span)});
    }

    // The section of a release: keeps the span, or leaves a span larger than
    // the cap with its caller, which unmaps it after the lock.
    static void keep_held_(State& state, SpanCacheLimits const& limits, ResidentSpan&& span, os::MonotonicStamp now,
                           HeldList& dropped) noexcept {
        ++state.counts.releases;
        decay_(state, limits, now, dropped);
        std::size_t const bytes = span.size();
        if (bytes > limits.byte_cap || limits.spans_per_key == 0) {
            ++state.counts.drops;
            return;
        }
        SpanShape const key = span.key();
        while (count_of_(state, key) >= limits.spans_per_key) {
            drop_(state, oldest_(state, KeyFilter::one_key, key).expect("a key with a held span has an oldest span"),
                  dropped);
        }
        while (state.held.size() == max_held) {
            drop_(state, oldest_(state, KeyFilter::any_key, key).expect("a full cache holds a span"), dropped);
        }
        // The span fits the cap, so the drops end at the latest when the cache
        // holds no span.
        while (state.bytes.spend(HeldBytes{bytes}).is_none()) {
            drop_(state, oldest_(state, KeyFilter::any_key, key).expect("a cache past its byte cap holds a span"),
                  dropped);
        }
        static_cast<void>(
            state.held.append(Held{static_cast<ResidentSpan&&>(span), now}).expect("the drops made room"));
    }

public:
    explicit SpanCache(SpanCacheLimits limits) noexcept
        : limits_{limits},
          state_{State{.held = {}, .counts = {}, .bytes = core::Budget<HeldByteDomain>{HeldBytes{limits.byte_cap}}}} {}

    SpanCache(SpanCache const&) = delete("a cache owns its spans alone");
    SpanCache& operator=(SpanCache const&) = delete("a cache owns its spans alone");
    ~SpanCache() = default;

    // The newest held span of the key, or none.  The span holds the bytes of
    // its last owner, so it comes out as a DirtySpan.  A take whose turns run
    // out gives none and counts a fallback.
    //
    // Whether the turns run out depends on the schedule of the threads, but
    // the cache states no Nondet: each arm gives the caller a span with the
    // same bytes through the doors of the cache.  A held span comes out as a
    // DirtySpan, which zeroed() and build_value_init() write in each byte, and
    // a miss maps a new span, which reads zero.  So only the cost changes (the
    // rule of fixy/os/SpinBudget.h).  The budget is SpanCache::turns, 64
    // times the visits of a held span in the longest section, so only a
    // holder that lost its core runs it out.
    [[nodiscard]] core::Option<DirtySpan> take(SpanShape const& key, os::MonotonicStamp now) noexcept {
        HeldList dropped{};
        SpanCacheLimits const limits = limits_;
        core::Option<core::Option<DirtySpan>> taken =
            state_.with_turns(turns, [&key, &dropped, limits, now](State& state) noexcept {
                return take_held_(state, limits, key, now, dropped);
            });
        core::Tally& fallbacks = fallbacks_;
        return static_cast<core::Option<core::Option<DirtySpan>>&&>(taken).match(
            [](core::Option<DirtySpan> held) noexcept { return held; },
            [&fallbacks]() noexcept {
                fallbacks.add(1U);
                return core::Option<DirtySpan>{core::none};
            });
    }

    // Keeps the span for a later take, and drops the oldest spans that the
    // limits then pass.  A span larger than the cap is dropped at once.  The
    // key of the span takes the node of its first page, so a take on that
    // node finds it.  A release whose turns run out leaves the span with its
    // caller, which unmaps it, and counts a fallback.  The fallback changes
    // only the cost of a later take, as for take above, so the cache states no
    // Nondet, and the budget is the same SpanCache::turns.
    void release(ResidentSpan&& span, os::MonotonicStamp now) noexcept {
        span.take_node_of_first_page();
        HeldList dropped{};
        SpanCacheLimits const limits = limits_;
        core::Tally& fallbacks = fallbacks_;
        state_
            .with_turns(turns,
                        [&span, &dropped, limits, now](State& state) noexcept {
                            keep_held_(state, limits, static_cast<ResidentSpan&&>(span), now, dropped);
                        })
            .match([](core::Unit) noexcept {}, [&fallbacks]() noexcept { fallbacks.add(1U); });
    }

    // Lends body the counts at the call, under the lock of the cache, and
    // gives the result of body.  The spin of the lock has no bound, so the
    // context owns Div and Alloc (LockWaitCtx of foundation/Locked.h).  A test holds the
    // lock through it while another thread takes or releases.
    template <::foundation::LockWaitCtx CtxT, class Body>
        requires ::foundation::LockBody<Body, SpanCacheCounts const>
    auto with_counts(CtxT const& ctx, Body&& body) noexcept {
        core::Tally const& fallbacks = fallbacks_;
        return state_.with(ctx, [&body, &fallbacks](State& state) noexcept {
            SpanCacheCounts read = state.counts;
            read.held = state.held.size();
            read.held_bytes = state.bytes.spent().raw();
            read.fallbacks = fallbacks.read();
            SpanCacheCounts const& counts = read;
            return ::foundation::linear::call_lent(static_cast<Body&&>(body), counts);
        });
    }

    // The counts at the call.
    template <::foundation::LockWaitCtx CtxT>
    [[nodiscard]] SpanCacheCounts counts(CtxT const& ctx) noexcept {
        return with_counts(ctx, [](SpanCacheCounts const& read) noexcept { return read; });
    }

    // The fork rule of the lock of the cache (the fork of foundation/Locked.h):
    // the prepare hook of the cache of the process holds the lock across the
    // fork, and the parent hook and the child hook give it back.  The wait of
    // the hold lasts at most the longest section, a scan of max_held spans
    // with no system call, because a dropped span unmaps after the lock.
    template <::foundation::SpinWaitCtx CtxT>
    void hold_for_fork(CtxT const& ctx, ::foundation::detail::LockedForkKey key) noexcept {
        state_.hold_for_fork(ctx, key);
    }
    void give_after_fork(::foundation::detail::LockedForkKey key) noexcept { state_.give_after_fork(key); }
};

namespace detail {

// The holder of the one cache of released spans of the process.  The holder
// never ends the cache (foundation/core/Immortal.h), so an owner of pages that
// ends at the end of the process, such as a Vigil of a table that a library
// built at its load, still releases into a live cache.  The holder starts
// empty with no code, and the start step span_cache of
// foundation/StartOrder.h fills it before main
// (src/foundation/alloc/SpanCache.cpp).  So each call reads the holder with
// no guard.  The holder is one object of the process, so a library that the
// process loads later finds it filled.  The writers of the cache are the
// threads that mint or end an owner of pages, one at a time under the lock
// of the cache.
CRUCIBLE_PROCESS_WIDE inline constinit core::Immortal<SpanCache> process_span_holder_{};

// The start step span_cache of foundation/StartOrder.h: the fill of the
// holder, and the fork hooks of the cache (src/foundation/alloc/SpanCache.cpp).
// A call of the cache names this function (process_spans_), so each link that
// calls the cache takes that file from libfoundation.a, and the step runs
// before main in that link.  A link that never calls the cache takes no part
// of it.  The attribute stands on this first declaration, because GCC drops
// the priority of an attribute on a later declaration of a function.
[[gnu::constructor(::foundation::start_priority_of(::foundation::StartStep::span_cache))]] void
fill_process_spans_at_start_() noexcept;

// The one cache of released spans of the process (the holder).
[[nodiscard]] inline SpanCache& process_spans_() noexcept;

// The prepare hook of a fork for the cache of the process (the fork of
// foundation/Locked.h): it holds the lock of the cache, so no section is open
// at the fork.  A hook is an entry that the base starts, so it takes the
// background context, as the entry of a thread does, and narrows it to Bg
// and Div.  The mint of the context builds a value with no allocation, no
// system call and no lock (mint_context of foundation/effects/Effect.h), so it
// runs inside fork before the C library takes its own locks.
inline void hold_spans_for_fork_() noexcept {
    effects::Ctx<effects::Bg, effects::Row<effects::Effect::Bg, effects::Effect::Div>> const ctx{
        effects::host::BackgroundOwner::mint_background_context()};
    process_spans_().hold_for_fork(ctx, ::foundation::detail::LockedForkKey{});
}

// The parent hook and the child hook of a fork for the cache of the process:
// the holder gives the lock back.  In the child, the one thread holds the
// claim of the forking thread.
inline void give_spans_after_fork_() noexcept {
    process_spans_().give_after_fork(::foundation::detail::LockedForkKey{});
}

// The branch fills the holder only before the start step span_cache, in a
// call from a start function of an earlier step, on the one thread that runs
// the start functions.  That call runs the step first, so no call reads
// storage that no fill built.  A filled holder skips the branch.  The cold
// call also names the step for the linker.  The test is the one load that get
// of foundation/core/Immortal.h tests.
[[nodiscard]] inline SpanCache& process_spans_() noexcept {
    if (!process_span_holder_.is_filled()) [[unlikely]]
        fill_process_spans_at_start_();
    return *process_span_holder_.get();
}

}  // namespace detail

// The newest span of the key in the cache of the process, or none.
[[nodiscard]] inline core::Option<DirtySpan> take_released_span(SpanShape const& key) noexcept {
    return detail::process_spans_().take(key, os::monotonic_nanoseconds());
}

// Hands the span to the cache of the process, which keeps it or unmaps it.
inline void release_span(ResidentSpan&& span) noexcept {
    detail::process_spans_().release(static_cast<ResidentSpan&&>(span), os::monotonic_nanoseconds());
}

// The counts of the cache of the process at the call.  The context owns Div and Alloc
// (LockWaitCtx of foundation/Locked.h).
template <::foundation::LockWaitCtx CtxT>
[[nodiscard]] SpanCacheCounts released_span_counts(CtxT const& ctx) noexcept {
    return detail::process_spans_().counts(ctx);
}

}  // namespace foundation::alloc
