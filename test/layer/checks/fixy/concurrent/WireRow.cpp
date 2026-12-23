// The compile-time checks of fixy/concurrent/WireRow.h.

#include <fixy/concurrent/WireRow.h>

#include <fixy/concurrent/TurnWire.h>

#include <foundation/core/Array.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace fixy::concurrent::wire_row_checks {

struct Owner final {};

using Wire = TurnWire<std::uint64_t, std::uint64_t, Owner>;

// Each wire has a place of its own in the row, and the row takes no memory more than an
// array.
template <std::size_t Count>
[[nodiscard]] consteval bool gives_each_place_one_time() {
    ::foundation::core::FixedArray<bool, Count> is_taken{};
    for (auto const number : WireRow<Wire, Count>::indices()) {
        auto const place = WireRow<Wire, Count>::place_of(number);
        if (is_taken.at(place)) return false;
        is_taken.set(place, true);
    }
    return true;
}
static_assert(gives_each_place_one_time<1>() && gives_each_place_one_time<2>() && gives_each_place_one_time<7>()
              && gives_each_place_one_time<12>() && gives_each_place_one_time<16>() && gives_each_place_one_time<64>());
static_assert(sizeof(WireRow<Wire, 12>) == 12 * sizeof(Wire));

// No two steps in a row have one length, so a prefetcher finds no constant step.  The walk
// goes from the last wire to the first one again, as a loop over the row does.
template <std::size_t Count>
[[nodiscard]] consteval bool has_uneven_steps() {
    using Row = WireRow<Wire, Count>;
    auto const place_after = [](std::size_t number) {
        auto const wire = ::foundation::core::Index<Count>::check(number % Count).expect("a number of the row");
        return ::foundation::core::narrow<std::ptrdiff_t>(Row::place_of(wire).raw()).expect("a place in the row");
    };
    for (std::size_t number = 0; number < Count; ++number) {
        std::ptrdiff_t const first = place_after(number + 1) - place_after(number);
        std::ptrdiff_t const second = place_after(number + 2) - place_after(number + 1);
        if (first == second) return false;
    }
    return true;
}
static_assert(has_uneven_steps<4>() && has_uneven_steps<7>() && has_uneven_steps<8>() && has_uneven_steps<12>()
              && has_uneven_steps<16>() && has_uneven_steps<24>() && has_uneven_steps<32>() && has_uneven_steps<64>());

// The two sides of a wire hold borrows of it, so the row does not move.
static_assert(!std::is_copy_constructible_v<WireRow<Wire, 4>> && !std::is_move_constructible_v<WireRow<Wire, 4>>);

}  // namespace fixy::concurrent::wire_row_checks
