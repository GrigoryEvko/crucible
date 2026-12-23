// The compile-time checks of foundation/core/TurnLines.h.

#include <foundation/core/TurnLines.h>

#include <foundation/core/Array.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::core::turn_lines_checks {

template <std::size_t Words>
using Wide = FixedArray<std::uint64_t, Words>;
struct Signal final {};
struct alignas(32) Aligned final {
    Wide<4> words{};
};

// The sizes: 8 look places up to 56 bytes, 6 up to 120 bytes, and none after that.
static_assert(TurnLines<std::uint8_t>::look_count == 8 && TurnLines<Wide<7>>::look_count == 8);
static_assert(TurnLines<Wide<8>>::look_count == 6 && TurnLines<Wide<15>>::look_count == 6);
static_assert(!TurnLines<Wide<16>>::has_looks && TurnLines<Wide<15>>::has_looks);
static_assert(TurnLines<Signal>::look_count == 8);
static_assert(sizeof(TurnLines<std::uint64_t>) == 17 * 128 && sizeof(TurnLines<Wide<15>>) == 13 * 128);
static_assert(sizeof(TurnLines<Wide<16>>) == 2 * 128);

// The second half moves a small item and its turn by one line and changes no size.  An item
// of two lines has no halves.
template <class T>
using Second = TurnLines<T, TurnHalf::second>;
static_assert(sizeof(Second<std::uint64_t>) == 17 * 128 && Second<std::uint64_t>::look_count == 8);
static_assert(sizeof(Second<Wide<7>>) == 17 * 128 && sizeof(Second<Wide<15>>) == 13 * 128);
static_assert(detail::TurnPlace<std::uint64_t, TurnHalf::second>::lead == 64);
static_assert(detail::TurnPlace<std::uint64_t, TurnHalf::first>::lead == 0);
static_assert(detail::TurnPlace<Wide<15>, TurnHalf::second>::lead == 0);

// The item of a wide alignment stands at a multiple of it, in one line with its turn.
static_assert(TurnLines<Aligned>::look_count == 8 && alignof(TurnLines<Aligned>) == 128);

// The turn goes around after four messages, and no two of the messages n - 2, n - 1 and n
// have one turn.
consteval bool are_three_turns_different() {
    TurnCount turn{};
    for (int step = 0; step < 4; ++step) {
        if (turn == turn.next() || turn == turn.next().next()) return false;
        turn = turn.next();
    }
    return turn == TurnCount{};
}
static_assert(are_three_turns_different());
static_assert(!std::is_constructible_v<TurnCount, std::uint64_t>);

// The lines hold cells that two threads use, so they do not move.
static_assert(!std::is_copy_constructible_v<TurnLines<int>> && !std::is_move_constructible_v<TurnLines<int>>);

}  // namespace foundation::core::turn_lines_checks
