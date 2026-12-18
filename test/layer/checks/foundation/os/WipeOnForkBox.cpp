// The compile-time checks of foundation/os/WipeOnForkBox.h.

#include <foundation/os/WipeOnForkBox.h>

#include <foundation/core/Atomic.h>

#include <cstdint>
#include <type_traits>

namespace foundation::os::detail::wipe_on_fork_box_self_test {

// Cells whose T{} reads zero at each depth: a count, a word on its own cache
// line, and a cell of an enum whose first enumerator is zero.
enum class SlotState : std::uint32_t {
    empty = 0,
    full = 1,
};
struct DemandCells {
    core::Atomic<std::uint64_t> demand{};
    core::CacheLine<core::Atomic<std::uint32_t>> parked{};
    core::Atomic<SlotState> slot{};
};
static_assert(WipeOnForkCells<DemandCells>);

// A cell whose T{} holds a word other than zero: a child reads zero, which
// is not the value of T{}, so the gate refuses it.
struct ArmedCells {
    core::Atomic<std::uint32_t> armed{std::uint32_t{1}};
};
static_assert(!WipeOnForkCells<ArmedCells>);

// A plain member is no cell, so two threads cannot write it at the same
// time, and the gate refuses it.
struct PlainCells {
    core::Atomic<std::uint32_t> count{};
    std::uint32_t plain = 0;
};
static_assert(!WipeOnForkCells<PlainCells>);

// The box moves and does not copy, and only its map builds one.
using DemandBox = WipeOnForkBox<DemandCells>;
static_assert(std::is_nothrow_move_constructible_v<DemandBox> && !std::is_copy_constructible_v<DemandBox>);
static_assert(!std::is_default_constructible_v<DemandBox> && !std::is_move_assignable_v<DemandBox>);

}  // namespace foundation::os::detail::wipe_on_fork_box_self_test
