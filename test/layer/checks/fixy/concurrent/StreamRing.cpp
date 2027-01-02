// The compile-time checks of fixy/concurrent/StreamRing.h.

#include <fixy/concurrent/StreamRing.h>

#include <fixy/Mutation.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/Array.h>
#include <foundation/core/Equatable.h>
#include <foundation/core/LendTable.h>
#include <foundation/core/LoanKeyTrait.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/StreamLines.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace fixy::concurrent::detail::stream_ring_checks {

using ::foundation::core::CountPlace;

template <std::size_t Words>
struct Wide final {
    ::foundation::core::FixedArray<std::uint64_t, Words> words{};
};
struct Signal final {};

// The owner of the rings of the checks.  Each ring names an owner class, and a signal has
// no byte that a line could hold.
struct CheckOwner final {};
template <class T, class Owner, std::size_t Capacity = 8>
concept NamesStreamRing = requires { typename StreamRing<T, Capacity, Owner>; };
static_assert(NamesStreamRing<int, CheckOwner> && !NamesStreamRing<int, void> && !NamesStreamRing<int, int>);
static_assert(!NamesStreamRing<Signal, CheckOwner> && !NamesStreamRing<int, CheckOwner, 0>);

template <class T, std::size_t Capacity>
using Ring = StreamRing<T, Capacity, CheckOwner>;

// The size of the item picks the place of the count.
static_assert(Ring<std::uint8_t, 8>::count_place == CountPlace::in_the_line);
static_assert(Ring<std::uint64_t, 8>::count_place == CountPlace::in_the_line);
static_assert(Ring<Wide<2>, 8>::count_place == CountPlace::in_its_own_line);
static_assert(Ring<Wide<3>, 8>::count_place == CountPlace::in_its_own_line);

// The most items of one body of a visit, and of one visit: whole lines of about a quarter
// of the cells, and at most 256 items.  A ring of few cells lends fewer than one line.
static_assert(Ring<std::uint64_t, 1024>::line_items == 7 && Ring<std::uint64_t, 1024>::visit_bound == 252);
static_assert(Ring<Wide<2>, 1024>::line_items == 4 && Ring<Wide<2>, 1024>::visit_bound == 256);
static_assert(Ring<std::uint64_t, 64>::visit_bound == 14 && Ring<std::uint64_t, 8>::visit_bound == 2);
static_assert(Ring<std::uint64_t, 1>::visit_bound == 1);

// Each door takes its lines from 36 KB of lines on, apart from the batches of 8-byte items.
static_assert(!Ring<std::uint64_t, 4096>::is_batched_line_taken && Ring<Wide<3>, 1536>::is_batched_line_taken);
static_assert(!Ring<std::uint64_t, 4025>::is_popped_line_taken && Ring<std::uint64_t, 4026>::is_popped_line_taken);
static_assert(!Ring<std::uint64_t, 4025>::is_visited_line_taken && Ring<std::uint64_t, 4026>::is_visited_line_taken);
static_assert(!Ring<Wide<3>, 1528>::is_popped_line_taken && Ring<Wide<3>, 1529>::is_popped_line_taken);
static_assert(!Ring<Wide<3>, 1528>::is_visited_line_taken && Ring<Wide<3>, 1529>::is_visited_line_taken);
// The visits of 8-byte items take them up to 128 KB.  No ring of more than 768 KB takes one.
static_assert(Ring<std::uint64_t, 8192>::is_visited_line_taken && !Ring<std::uint64_t, 16384>::is_visited_line_taken);
static_assert(Ring<std::uint64_t, 86016>::is_popped_line_taken && !Ring<std::uint64_t, 86017>::is_popped_line_taken);
static_assert(Ring<Wide<3>, 32768>::is_popped_line_taken && !Ring<Wide<3>, 32769>::is_popped_line_taken);
static_assert(Ring<Wide<3>, 32768>::is_batched_line_taken && !Ring<Wide<3>, 32769>::is_batched_line_taken);
static_assert(Ring<Wide<3>, 32768>::is_visited_line_taken && !Ring<Wide<3>, 32769>::is_visited_line_taken);
// No ring of another item takes a line.
static_assert(!Ring<Wide<2>, 65536>::is_visited_line_taken && !Ring<Wide<4>, 65536>::is_visited_line_taken);
static_assert(!Ring<std::uint32_t, 65536>::is_visited_line_taken);

// A push steps the cursor alone for items of 8 bytes, from 512 cells on and up to 32 KB of lines.
static_assert(!Ring<std::uint64_t, 511>::is_cursor_stepped_alone && Ring<std::uint64_t, 512>::is_cursor_stepped_alone);
static_assert(Ring<std::uint64_t, 3584>::is_cursor_stepped_alone
              && !Ring<std::uint64_t, 3585>::is_cursor_stepped_alone);
static_assert(!Ring<std::uint32_t, 1024>::is_cursor_stepped_alone && !Ring<Wide<2>, 1024>::is_cursor_stepped_alone);
static_assert(!Ring<Wide<3>, 1024>::is_cursor_stepped_alone);
// Each of the two kinds of a push starts its count below the same limit.
static_assert(::foundation::core::StreamLines<std::uint64_t, 2, CountPlace::in_the_line>::CountedSpan::start_limit
              == ::fixy::wide_start_limit);

// A pair of lines for the tail, a pair for the copy of the producer, and the lines of the
// items with one line more than the capacity asks for.
template <class R, std::size_t ItemLines>
inline constexpr bool takes_the_lines = sizeof(R) == (4 + (ItemLines + 1) / 2 * 2) * 64 && alignof(R) == 128;
static_assert(takes_the_lines<Ring<std::uint64_t, 1024>, 148>);
static_assert(takes_the_lines<Ring<std::uint64_t, 1>, 2>);
static_assert(takes_the_lines<Ring<Wide<2>, 1024>, 2 + 257>);
static_assert(takes_the_lines<Ring<Wide<3>, 64>, 2 + 3 * 9>);

// A side of a session moves its position at each step: two words, and three for a consumer
// that holds a copy of a count in its own line.
using Small = Ring<std::uint64_t, 64>;
using Large = Ring<Wide<2>, 64>;
using Counted = Ring<std::uint64_t, 1024>;
static_assert(sizeof(Small::ProducerPosition) == 16 && sizeof(Small::ConsumerPosition) == 16);
static_assert(sizeof(Counted::ProducerPosition) == 16 && sizeof(Counted::ConsumerPosition) == 16);
static_assert(sizeof(Large::ProducerPosition) == 16 && sizeof(Large::ConsumerPosition) == 24);

// A position moves with its holder.  It does not copy, and it goes into no second ring.
template <class Position>
inline constexpr bool only_moves =
    std::is_nothrow_move_constructible_v<Position> && !std::is_copy_constructible_v<Position>
    && !std::is_move_assignable_v<Position> && !std::is_default_constructible_v<Position>;
static_assert(only_moves<Small::ProducerPosition> && only_moves<Small::ConsumerPosition>);
static_assert(only_moves<Large::ProducerPosition> && only_moves<Large::ConsumerPosition>);
static_assert(only_moves<Counted::ProducerPosition> && only_moves<Counted::ConsumerPosition>);
static_assert(!std::is_move_constructible_v<Small> && !std::is_copy_constructible_v<Small>);

// No static object holds the position with which a consumer pops, so no body of a visit
// reaches it there (the visit in place).
using ::foundation::core::states_mark;
static_assert(states_mark<Small::ConsumerPosition, ^^::foundation::core::loan_key_mark>
              && states_mark<Large::ConsumerPosition, ^^::foundation::core::loan_key_mark>
              && !states_mark<Small::ProducerPosition, ^^::foundation::core::loan_key_mark>);

// The facts of the ring as a part that holds items.  It holds the items of one line past its
// capacity.  A visit does not publish the single pops before it until its last body returned, so the
// consumer holds back both.  With no visit, the line past the capacity covers the single pops, so the
// sure room is the capacity.
template <class Ring>
[[nodiscard]] consteval bool states_its_room() noexcept {
    using ::foundation::core::ElementCount;
    std::size_t const held = Ring::visit_bound + Ring::line_items;
    return ::foundation::alloc::StatesPlaces<Ring>
        && Ring::place_facts()
               == ::foundation::alloc::PlaceFacts{.places = ElementCount{Ring::channel_capacity + Ring::line_items},
                                                  .order = ::foundation::alloc::EndOrder::first_in_first_out,
                                                  .held_by_ender = ElementCount{held},
                                                  .missed_by_starter = ElementCount{Ring::line_items}}
        && Ring::place_facts().sure_room().raw() == Ring::channel_capacity;
}
static_assert(states_its_room<Small>() && states_its_room<Large>() && states_its_room<Counted>());
// In the smallest ring, the consumer holds back no more than the ring has (StatesPlaces).
static_assert(states_its_room<Ring<std::uint64_t, 1>>() && states_its_room<Ring<Wide<2>, 1>>());

}  // namespace fixy::concurrent::detail::stream_ring_checks
