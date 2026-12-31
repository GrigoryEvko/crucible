// The compile-time checks of foundation/core/SharedRow.h.

#include <foundation/core/SharedRow.h>

#include <foundation/core/Atomic.h>
#include <foundation/core/Verbs.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace foundation::core {

namespace detail::shared_row_checks {

// An object that two threads use at the same time: its one part is an atomic.
struct Counter final {
    Atomic<std::uint64_t> count{0};
};

// An object with a plain part, which two threads cannot write at once.
struct Tally final {
    std::uint64_t count = 0;
};

static_assert(SharedRowObject<Counter>);
static_assert(!SharedRowObject<Tally>);
static_assert(!SharedRowObject<int>);

// A row holds its objects and nothing more, and it does not copy or move.
static_assert(sizeof(SharedRow<Counter, 4>) == 4 * sizeof(Counter));
static_assert(!std::is_copy_constructible_v<SharedRow<Counter, 4>>);
static_assert(!std::is_move_constructible_v<SharedRow<Counter, 4>>);

// True when a row of the type gives an object at a key of the type.
template <class Row, class Key>
concept GivesAt = requires(Row&& row, Key key) { static_cast<Row&&>(row).at(key); };

// A row gives a reference only at an Index of its count, and only of a named
// row.
static_assert(std::is_same_v<decltype(std::declval<SharedRow<Counter, 4>&>().at(std::declval<Index<4>>())), Counter&>);
static_assert(std::is_same_v<decltype(std::declval<SharedRow<Counter, 4> const&>().at(std::declval<Index<4>>())),
                             Counter const&>);
static_assert(GivesAt<SharedRow<Counter, 4>&, Index<4>> && GivesAt<SharedRow<Counter, 4> const&, Index<4>>);
static_assert(!GivesAt<SharedRow<Counter, 4>&, Index<5>> && !GivesAt<SharedRow<Counter, 4>&, std::size_t>);

inline constexpr TextView shared_row_names{""};
CRUCIBLE_CLOSED_SURFACE(shared_row_names, SharedRow<Counter, 4>);

// A row with a head holds the count, the head and its places, and it does not copy or move.
using Headed = HeadedRow<std::uint64_t, Counter, 4>;
static_assert(sizeof(Headed) == 2 * sizeof(std::uint64_t) + 4 * sizeof(Counter));
static_assert(!std::is_copy_constructible_v<Headed> && !std::is_move_constructible_v<Headed>);

// Its head comes from a named part, because it can hold a reference to the part.
static_assert(std::is_nothrow_constructible_v<Headed, std::uint32_t, std::uint64_t&>);
static_assert(!std::is_constructible_v<Headed, std::uint32_t, std::uint64_t>);
static_assert(!std::is_constructible_v<HeadedRow<std::uint64_t&, Counter, 4>, std::uint32_t, std::uint64_t const&>);

// It gives an object only at an Index of its places, and only for a read of a named row.
static_assert(std::is_same_v<decltype(std::declval<Headed&>().at(std::declval<Index<4>>())), Counter const&>);
static_assert(GivesAt<Headed const&, Index<4>> && !GivesAt<Headed, Index<4>>);
static_assert(!GivesAt<Headed&, Index<5>> && !GivesAt<Headed&, std::size_t>);

inline constexpr TextView headed_row_names{"peek"};
CRUCIBLE_CLOSED_SURFACE(headed_row_names, Headed);

}  // namespace detail::shared_row_checks

}  // namespace foundation::core
