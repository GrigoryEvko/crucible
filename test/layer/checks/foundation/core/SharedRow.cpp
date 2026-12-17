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

}  // namespace detail::shared_row_checks

}  // namespace foundation::core
