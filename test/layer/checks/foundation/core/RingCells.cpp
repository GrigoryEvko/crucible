// The compile-time checks of foundation/core/RingCells.h.

#include <foundation/core/RingCells.h>

#include <foundation/core/Array.h>
#include <foundation/core/Ref.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::core::detail::ring_cells_checks {

// The cells take the bytes of their values and no other byte, and they do
// not move, because the indexes of a ring name them.
static_assert(sizeof(RingCells<std::uint64_t, 16>) == 16 * sizeof(std::uint64_t));
static_assert(sizeof(RingCell<std::uint32_t>) == sizeof(std::uint32_t));
static_assert(!std::is_copy_constructible_v<RingCells<std::uint64_t, 16>>
              && !std::is_move_constructible_v<RingCells<std::uint64_t, 16>>);
static_assert(!std::is_copy_constructible_v<RingCell<std::uint64_t>> && !std::is_move_constructible_v<RingCell<int>>);

// A step of cells_of_a_line cells reaches each line of a run: it has at most the bytes of a
// line, or it is one cell.
template <std::size_t Words>
using RunOfWords = FixedArray<std::uint64_t, Words>;
static_assert(RingCells<std::uint64_t, 16>::cells_of_a_line == 8 && RingCells<RunOfWords<3>, 16>::cells_of_a_line == 2);
static_assert(RingCells<RunOfWords<8>, 16>::cells_of_a_line == 1
              && RingCells<RunOfWords<16>, 16>::cells_of_a_line == 1);

// A line touches the end of one cell, some whole cells and the start of another one, when the
// size of a cell does not divide the line.  A cell of whole lines shares no line.
static_assert(RingCells<std::uint64_t, 16>::most_cells_of_a_line == 8
              && RingCells<RunOfWords<3>, 16>::most_cells_of_a_line == 4
              && RingCells<RunOfWords<5>, 16>::most_cells_of_a_line == 3);
static_assert(RingCells<RunOfWords<8>, 16>::most_cells_of_a_line == 1
              && RingCells<RunOfWords<12>, 16>::most_cells_of_a_line == 2
              && RingCells<RunOfWords<16>, 16>::most_cells_of_a_line == 1);

// A value of a cell is a copy of bytes, not const and not volatile, because the
// run doors copy it with memcpy.  An address passes, such as the word of a Box:
// a push gives it up, and one pop takes it.  An empty signal passes, and the run
// doors copy no byte of it.  A byte with no name and a class with no copy do not
// pass.
struct Pair {
    std::uint32_t first = 0;
    std::uint32_t second = 0;
};
struct Owning {
    Owning() = default;
    Owning(Owning const&) {}
};
struct WithGap {
    std::uint8_t tag = 0;
    std::uint32_t word = 0;
};
struct NoCopy {
    std::uint32_t word = 0;
    NoCopy() = default;
    NoCopy(NoCopy const&) = delete;
    NoCopy& operator=(NoCopy const&) = delete;
    NoCopy(NoCopy&&) = default;
    NoCopy& operator=(NoCopy&&) = default;
};
struct StartSignal {};
static_assert(RingCellValue<std::uint64_t> && RingCellValue<Pair> && RingCellValue<int*>);
static_assert(RingCellValue<BoxCell<Pair, StartSignal>> && RingCellValue<StartSignal>);
static_assert(!RingCellValue<Owning> && !RingCellValue<int const> && !RingCellValue<int volatile>);
static_assert(!RingCellValue<int[2]> && !RingCellValue<void>);
static_assert(!RingCellValue<WithGap> && !RingCellValue<NoCopy>);

// A ring lends a cell in place only when the value holds no address, because
// the body of the lend can copy the cell.
static_assert(RingLendValue<std::uint64_t> && RingLendValue<Pair> && RingLendValue<StartSignal>);
static_assert(!RingLendValue<int*> && !RingLendValue<BoxCell<Pair, StartSignal>> && !RingLendValue<Owning>);

// The body of a lent run takes the View, gives void and does not throw.
using LendBody = decltype([](View<std::uint64_t const>) noexcept {});
using CountingBody = decltype([](View<std::uint64_t const> run) noexcept { return run.size(); });
using ThrowingBody = decltype([](View<std::uint64_t const>) {});
static_assert(CellRunBody<LendBody, std::uint64_t> && !CellRunBody<LendBody, std::uint32_t>);
static_assert(!CellRunBody<CountingBody, std::uint64_t> && !CellRunBody<ThrowingBody, std::uint64_t>);

// A cell takes an index of its ring, and no raw number.
template <class Cells>
concept LoadsRaw = requires(Cells const& cells) { cells.load(std::size_t{0}); };
static_assert(!LoadsRaw<RingCells<std::uint64_t, 16>>);

// The cells hand each value from one thread to another (handoff_cell), and
// they state no shared write, so a door of their holder takes a proof.  A
// class that states synchronized{} holds cells of a Sendable value in a plain
// private part, and the fixture neg_synchronized_ring_cell_of_unsendable
// shows the refusal of a value that is not Sendable.
static_assert(::foundation::transfer::detail::states(^^RingCells<std::uint64_t, 16>,
                                                     ^^::foundation::transfer::handoff_cell));
static_assert(!::foundation::transfer::Synchronized<RingCells<std::uint64_t, 16>>);
class[[= ::foundation::transfer::synchronized{}]] SendableRing {
public:
    SendableRing() = default;
    SendableRing(SendableRing const&) = delete("a ring of two threads does not copy");
    SendableRing& operator=(SendableRing const&) = delete("a ring of two threads does not copy");

private:
    RingCells<std::uint64_t, 16> cells_{};
};
static_assert(::foundation::transfer::Synchronized<SendableRing>);

}  // namespace foundation::core::detail::ring_cells_checks
