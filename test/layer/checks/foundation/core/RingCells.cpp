// The compile-time checks of foundation/core/RingCells.h.

#include <foundation/core/RingCells.h>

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

// A value of a cell is a trivially copyable object, not const and not
// volatile, because the run doors copy it with memcpy.
struct Pair {
    std::uint32_t first = 0;
    std::uint32_t second = 0;
};
struct Owning {
    Owning() = default;
    Owning(Owning const&) {}
};
static_assert(RingCellValue<std::uint64_t> && RingCellValue<Pair> && RingCellValue<int*>);
static_assert(!RingCellValue<Owning> && !RingCellValue<int const> && !RingCellValue<int volatile>);
static_assert(!RingCellValue<int[2]> && !RingCellValue<void>);

// A cell takes an index of its ring, and no raw number.
template <class Cells>
concept LoadsRaw = requires(Cells const& cells) { cells.load(std::size_t{0}); };
static_assert(!LoadsRaw<RingCells<std::uint64_t, 16>>);

}  // namespace foundation::core::detail::ring_cells_checks
