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
//   SpanCache           a cache: take(key, now) and release(span, now)
//   take_released_span(key), release_span(span), released_span_counts()
//                       the take, the release and the counts of the one cache
//                       of the process, at the time of the monotonic clock
//
// Limits (SpanCacheLimits)
//   The cache holds at most spans_per_key spans of one key, at most byte_cap
//   bytes over each key, and no span older than max_age_nanoseconds.  A take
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
//   lock is a spin on one word, and only the cold path of a mint or an end
//   takes it.  The caller of a cache gives the time, so a test steps it.
//
// Complexity: a take and a release scan the held spans, at most max_held.

#include <foundation/Lifetime.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Immortal.h>
#include <foundation/core/Index.h>
#include <foundation/core/List.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Region.h>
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
    std::uint64_t max_age_nanoseconds = 10000000000ULL;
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

// The counts of a cache, for a test and a report.
struct SpanCacheCounts {
    std::size_t held = 0;
    std::size_t held_bytes = 0;
    std::uint64_t takes = 0;
    std::uint64_t hits = 0;
    std::uint64_t releases = 0;
    std::uint64_t drops = 0;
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

private:
    using HeldList = core::FixedList<Held, max_held>;
    using HeldIndex = core::Index<max_held>;

    SpanCacheLimits limits_;
    // The lock word: 1 while a thread holds the lock, and 0 at each other
    // time.  Its own cache line, so the spin of a waiter writes no line of
    // the held spans.
    alignas(64) core::Atomic<std::uint32_t> lock_word_{0U};
    alignas(64) HeldList held_{};
    SpanCacheCounts counts_{};

    // Holds the lock for the life of the guard.
    class [[nodiscard]] Guard final {
        SpanCache& cache_;

    public:
        explicit Guard(SpanCache& cache) noexcept : cache_{cache} {
            while (cache_.lock_word_.exchange_acq_rel(1U) != 0U)
                CRUCIBLE_SPIN_PAUSE;
        }
        ~Guard() { cache_.lock_word_.store_release(0U); }
        Guard(Guard const&) = delete("a guard holds the lock of one scope");
        Guard& operator=(Guard const&) = delete("a guard holds the lock of one scope");
    };

    // The index of the oldest held span of the key, or of any key, or none.
    [[nodiscard]] core::Option<HeldIndex> oldest_(KeyFilter filter, SpanShape const& key) const noexcept {
        core::Option<HeldIndex> oldest{};
        os::MonotonicStamp oldest_at{};
        std::size_t position = 0;
        for (Held const& held : held_.view()) {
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
    [[nodiscard]] core::Option<HeldIndex> stale_(os::MonotonicStamp now) const noexcept {
        std::size_t position = 0;
        for (Held const& held : held_.view()) {
            bool const is_stale = now.steps_since(held.released_at).is_some_and([this](std::uint64_t age) noexcept {
                return age > limits_.max_age_nanoseconds;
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
    void drop_(HeldIndex index, HeldList& dropped) noexcept {
        Held held = held_.remove(index).expect("the index names a held span");
        counts_.held_bytes -= held.span.size();
        ++counts_.drops;
        static_cast<void>(dropped.append(static_cast<Held&&>(held)).expect("dropped holds each held span"));
    }

    // Drops each span released before the age bound of now.
    void decay_(os::MonotonicStamp now, HeldList& dropped) noexcept {
        while (true) {
            core::Option<HeldIndex> stale = stale_(now);
            if (stale.is_none()) return;
            drop_(static_cast<core::Option<HeldIndex>&&>(stale).expect("the span is stale"), dropped);
        }
    }

    [[nodiscard]] std::size_t count_of_(SpanShape const& key) const noexcept {
        std::size_t count = 0;
        for (Held const& held : held_.view()) {
            if (held.span.key() == key) ++count;
        }
        return count;
    }

public:
    explicit SpanCache(SpanCacheLimits limits) noexcept : limits_{limits} {}

    SpanCache(SpanCache const&) = delete("a cache owns its spans alone");
    SpanCache& operator=(SpanCache const&) = delete("a cache owns its spans alone");
    ~SpanCache() = default;

    // The newest held span of the key, or none.  The span holds the bytes of
    // its last owner, so it comes out as a DirtySpan.
    [[nodiscard]] core::Option<DirtySpan> take(SpanShape const& key, os::MonotonicStamp now) noexcept {
        HeldList dropped{};
        Guard const guard{*this};
        ++counts_.takes;
        decay_(now, dropped);
        core::Option<HeldIndex> newest{};
        os::MonotonicStamp newest_at{};
        std::size_t position = 0;
        for (Held const& held : held_.view()) {
            if (held.span.key() == key && (newest.is_none() || held.released_at >= newest_at)) {
                newest = HeldIndex::check(position);
                newest_at = held.released_at;
            }
            ++position;
        }
        if (newest.is_none()) return core::Option<DirtySpan>{core::none};
        Held held = held_.remove(static_cast<core::Option<HeldIndex>&&>(newest).expect("a span of the key"))
                        .expect("the index names a held span");
        counts_.held_bytes -= held.span.size();
        ++counts_.hits;
        return core::Option<DirtySpan>::some(DirtySpan{static_cast<ResidentSpan&&>(held.span)});
    }

    // Keeps the span for a later take, and drops the oldest spans that the
    // limits then pass.  A span larger than the cap is dropped at once.  The
    // key of the span takes the node of its first page, so a take on that
    // node finds it.
    void release(ResidentSpan&& span, os::MonotonicStamp now) noexcept {
        span.take_node_of_first_page();
        HeldList dropped{};
        Guard const guard{*this};
        ++counts_.releases;
        decay_(now, dropped);
        std::size_t const bytes = span.size();
        if (bytes > limits_.byte_cap || limits_.spans_per_key == 0) {
            ++counts_.drops;
            return;
        }
        SpanShape const key = span.key();
        while (count_of_(key) >= limits_.spans_per_key) {
            drop_(oldest_(KeyFilter::one_key, key).expect("a key with a held span has an oldest span"), dropped);
        }
        while (counts_.held_bytes + bytes > limits_.byte_cap || held_.size() == max_held) {
            drop_(oldest_(KeyFilter::any_key, key).expect("a cache past a limit holds a span"), dropped);
        }
        counts_.held_bytes += bytes;
        static_cast<void>(held_.append(Held{static_cast<ResidentSpan&&>(span), now}).expect("the drops made room"));
    }

    // The counts at the call.
    [[nodiscard]] SpanCacheCounts counts() noexcept {
        Guard const guard{*this};
        SpanCacheCounts counts = counts_;
        counts.held = held_.size();
        return counts;
    }
};

namespace detail {

// The one cache of released spans of the process.  The holder never ends the
// cache (foundation/core/Immortal.h), so an owner of pages that ends at the
// end of the process, such as a Vigil of a table that a library built at its
// load, still releases into a live cache.  The holder starts empty with no
// code, and the first call fills it.  The start of the static flag orders
// that fill before each later call.  The writers are the threads that mint
// or end an owner of pages, one at a time under the lock of the cache.
CRUCIBLE_PROCESS_WIDE [[nodiscard]] inline SpanCache& process_spans_() noexcept {
    constinit static core::Immortal<SpanCache> holder{};
    static bool const is_filled = (static_cast<void>(holder.fill(SpanCacheLimits{})), true);
    static_cast<void>(is_filled);
    return *holder.get();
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

// The counts of the cache of the process at the call.
[[nodiscard]] inline SpanCacheCounts released_span_counts() noexcept { return detail::process_spans_().counts(); }

}  // namespace foundation::alloc
