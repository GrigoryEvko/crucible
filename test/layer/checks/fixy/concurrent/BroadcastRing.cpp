// The compile-time checks of fixy/concurrent/BroadcastRing.h.

#include <fixy/concurrent/BroadcastRing.h>

#include <fixy/Mutation.h>
#include <foundation/Transfer.h>
#include <foundation/core/CaptureStore.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace fixy::concurrent::detail::broadcast_ring_checks {

struct RingOwner final {};
using Ring = BroadcastRing<std::uint64_t, 1024, RingOwner>;

// The word of one side (the counts).  The end changes no count, and each ended word comes
// after each running one, also after one with a larger count.  A wide count that a producer
// reaches stays below the end (the limit of the count).
consteval bool keeps_the_count_and_the_end(std::uint64_t items) {
    auto const wide = ::fixy::mint_wide_monotonic<1024>(::fixy::WideStart::check_below_limit(items));
    BroadcastCount const running = BroadcastCount::running(wide);
    BroadcastCount const ended = BroadcastCount::ended(wide);
    return running.count() == items && !running.has_ended() && ended.count() == items && ended.has_ended()
        && running != ended && running < ended;
}
static_assert(keeps_the_count_and_the_end(0) && keeps_the_count_and_the_end(1));
static_assert(keeps_the_count_and_the_end(broadcast_item_limit + ::fixy::wide_step_limit));
consteval bool puts_each_end_last() {
    auto const none = ::fixy::mint_wide_monotonic<1>();
    auto const most = ::fixy::mint_wide_monotonic<1>(::fixy::WideStart::check_below_limit(broadcast_item_limit));
    return BroadcastCount::running(most) < BroadcastCount::ended(none)
        && BroadcastCount::running(none) == BroadcastCount{};
}
static_assert(puts_each_end_last());
// An emptied position of a consumer passed more items than each producer pushes.
static_assert(broadcast_item_limit + 2 * ::fixy::wide_step_limit < ::fixy::wide_start_limit - 1);

// The marks of the ring hold with no fact by hand of a part of it.
static_assert(::foundation::core::detail::synchronized_by_proof_check_v<Ring>);
static_assert(::foundation::transfer::Synchronized<Ring>);

// A position goes to a thread with its holder, two threads do not share one, and nobody
// makes one or copies one.
template <class Position>
inline constexpr bool belongs_to_one_holder =
    ::foundation::transfer::Sendable<Position> && !::foundation::transfer::Shareable<Position>
    && std::is_nothrow_move_constructible_v<Position> && !std::is_copy_constructible_v<Position>
    && !std::is_move_assignable_v<Position> && !std::is_default_constructible_v<Position>;
static_assert(belongs_to_one_holder<Ring::ProducerPosition> && belongs_to_one_holder<Ring::ConsumerPosition>);
static_assert(sizeof(Ring::ProducerPosition) == 24 && sizeof(Ring::ConsumerPosition) == 16);

// The ring has the line of the cursor, an empty one, the cells, and one line for the block of
// the counts.  The count of the consumers is no part of the type, so it adds nothing here.
static_assert(sizeof(Ring) == 64 + 64 + 1024 * sizeof(std::uint64_t) + 64);
static_assert(!std::is_copy_constructible_v<Ring> && !std::is_move_constructible_v<Ring>);
static_assert(!std::is_default_constructible_v<Ring>);

// A count of consumers comes with its bounds, and a ring has at least one.
static_assert(BroadcastConsumerCount::check(0).is_none() && BroadcastConsumerCount::check(1).is_some());

}  // namespace fixy::concurrent::detail::broadcast_ring_checks
