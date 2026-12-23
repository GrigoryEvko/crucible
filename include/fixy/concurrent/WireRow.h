#pragma once

// The wires of one thread that speaks on many of them in a loop, such as a leader with one
// dialog for each worker.
//
//   WireRow<Wire, Count> row;                  Count wires in one block of memory
//   row.at(number)                             the wire of that number
//   row.indices()                              the numbers, for a loop over all wires
//
// Uneven steps
//   A loop over an array goes from wire to wire with one constant step.  The prefetcher of
//   the first cache learns that step.  It then asks the second cache for the lines of the
//   next wires, some 25 requests for each message, and the stores of a message wait among
//   them.  Measured on an EPYC 9754 inside one L3 group, one thread in turn on all wires,
//   with 0 to 39 multiplies of work on each side.  A trip took 150 ns with 1 wire.  With 16
//   wires it took 290 ns in an array and 170 in this row, and with 32 wires 310 and 200.
//   So the row does not put wire i at place i.  Wire i stands at place i * (i + 1) / 2,
//   modulo the next power of two.  The step then grows by one place from wire to wire, and
//   there is no constant step to learn.  The formula gives each place one time.  The row
//   takes no memory more than an array.
//
// Count
//   A wire of turns with small items takes 34 lines of the first cache (fixy/concurrent/
//   TurnWire.h).  A cache of 512 lines holds 15 such wires.  More wires go through the second
//   cache, and a trip becomes a little longer with each one.
//
// Plain arrays
//   A TurnWire has no default constructor, so an array of wires does not compile, and its
//   refusal names this row.  The type does not see an array of a class that holds a wire,
//   such as one record for each worker.  Such an array has a constant step too, so the wires
//   go into a row beside it.
//
// The wires do not move, so a borrow of one lives as long as the row.  Each side of a wire
// has its own proof, so the row gives no right to send.

#include <fixy/concurrent/TurnWire.h>

#include <foundation/Pinned.h>
#include <foundation/core/Array.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Index.h>

#include <cstddef>
#include <type_traits>
#include <utility>

namespace fixy::concurrent {

namespace detail {

// The place of the wire with this number in a row of count wires (the uneven steps).  The
// walk goes through the triangular numbers modulo the next power of two, which gives each
// place below that power one time, and it leaves out each place past the row.  Complexity:
// linear in the count.
[[nodiscard]] consteval std::size_t uneven_place_of_(std::size_t number, std::size_t count) noexcept {
    std::size_t const room =
        ::foundation::core::bit_ceil(count).expect("a row has fewer wires than half of all numbers");
    std::size_t place = 0;
    for (std::size_t step = 0; step < room; ++step) {
        place = (place + step) % room;
        if (place >= count) continue;
        if (number == 0) return place;
        --number;
    }
    return count;
}

template <std::size_t Count, std::size_t... Numbers>
[[nodiscard]] consteval auto uneven_places_(std::index_sequence<Numbers...>) noexcept {
    using Place = ::foundation::core::Index<Count>;
    return ::foundation::core::FixedArray<Place, Count>{
        Place::check(uneven_place_of_(Numbers, Count)).expect("each wire has a place in the row")...};
}

}  // namespace detail

// Wire is a class that does not move and that a program builds from single_wire, such as a
// TurnWire.
template <class Wire, std::size_t Count>
    requires(Count > 0) && std::is_constructible_v<Wire, SingleWire>
class WireRow final : public ::foundation::Pinned<WireRow<Wire, Count>> {
public:
    using wire_type = Wire;
    using index_type = ::foundation::core::Index<Count>;

private:
    static constexpr ::foundation::core::FixedArray<index_type, Count> kPlaces =
        detail::uneven_places_<Count>(std::make_index_sequence<Count>{});

    Wire wires_[Count];

    [[nodiscard]] static Wire build_wire_(std::size_t /*number*/) noexcept { return Wire{single_wire}; }

    template <std::size_t... Numbers>
    explicit WireRow(std::index_sequence<Numbers...>) noexcept : wires_{build_wire_(Numbers)...} {}

public:
    WireRow() noexcept : WireRow{std::make_index_sequence<Count>{}} {}

    [[nodiscard]] static constexpr ::foundation::core::IndexRange<Count> indices() noexcept { return {}; }

    // The place in memory of the wire with this number.
    [[nodiscard]] static constexpr index_type place_of(index_type number) noexcept { return kPlaces.at(number); }

    // The wire with this number.
    [[nodiscard, gnu::always_inline]] Wire& at(index_type number) noexcept { return wires_[kPlaces.at(number).raw()]; }
};

}  // namespace fixy::concurrent
