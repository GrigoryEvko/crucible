// The compile-time checks of fixy/concurrent/StreamRing.h.

#include <fixy/concurrent/StreamRing.h>

#include <foundation/core/Array.h>
#include <foundation/core/Equatable.h>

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
static_assert(sizeof(Small::ProducerPosition) == 16 && sizeof(Small::ConsumerPosition) == 16);
static_assert(sizeof(Large::ProducerPosition) == 16 && sizeof(Large::ConsumerPosition) == 24);

// A position moves with its holder.  It does not copy, and it goes into no second ring.
template <class Position>
inline constexpr bool only_moves =
    std::is_nothrow_move_constructible_v<Position> && !std::is_copy_constructible_v<Position>
    && !std::is_move_assignable_v<Position> && !std::is_default_constructible_v<Position>;
static_assert(only_moves<Small::ProducerPosition> && only_moves<Small::ConsumerPosition>);
static_assert(only_moves<Large::ProducerPosition> && only_moves<Large::ConsumerPosition>);
static_assert(!std::is_move_constructible_v<Small> && !std::is_copy_constructible_v<Small>);

}  // namespace fixy::concurrent::detail::stream_ring_checks
