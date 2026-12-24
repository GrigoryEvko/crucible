// The compile-time checks of foundation/core/LapSealed.h.

#include <foundation/core/LapSealed.h>

#include <foundation/Transfer.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Index.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Sealed.h>

#include <concepts>
#include <cstdint>
#include <type_traits>

namespace foundation::core {

namespace detail::lap_sealed_checks {

// An object of one cache line with each byte named, as the entry of a trace
// ring has.
struct alignas(64) Line final {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
    std::uint64_t rest_a = 0;
    std::uint64_t rest_b = 0;
    std::uint64_t rest_c = 0;
    std::uint64_t rest_d = 0;
    std::uint64_t rest_e = 0;
    std::uint64_t rest_f = 0;
};

// A slot holds its Sealed and no other byte, so the holder of N slots of a
// line holds N lines, and the key takes no byte.
static_assert(sizeof(LapSealed<Line, 4>) == 4 * sizeof(Line) && alignof(LapSealed<Line, 4>) == alignof(Line));
static_assert(sizeof(LapSealed<std::uint32_t, 8>) == 8 * sizeof(std::uint32_t));

// A holder starts with no argument, and it does not copy and does not move,
// so a body finds no second name of its storage.
static_assert(std::is_nothrow_default_constructible_v<LapSealed<Line, 4>>);
static_assert(!std::is_copy_constructible_v<LapSealed<Line, 4>> && !std::is_move_constructible_v<LapSealed<Line, 4>>);
static_assert(!std::is_copy_assignable_v<LapSealed<Line, 4>> && !std::is_move_assignable_v<LapSealed<Line, 4>>);

// Two threads read a holder through a reference to const when they can read its
// object, and one thread alone writes it.
static_assert(transfer::Shareable<LapSealed<Line, 4> const&> && !transfer::Shareable<LapSealed<Line, 4>&>);

// The object of a lap starts with no argument, and a holder of no slot does
// not compile.
struct NoDefault final {
    int value;
    constexpr explicit NoDefault(int from) noexcept : value{from} {}
};
static_assert(LapObject<NoDefault> && !std::is_default_constructible_v<LapSealed<NoDefault, 2>>);
static_assert(LapObject<Line> && LapObject<int>);
static_assert(!LapSlotCount<0> && LapSlotCount<1> && LapSlotCount<(1u << 16)>);

// The door gives its body the Ref of a Sealed, and a result that holds no
// borrow.
static_assert(std::same_as<decltype(*std::declval<LapRef<int> const&>()), Sealed<int> const&>);
static_assert(!HoldsNoBorrow<LapRef<int>>);

// One lap in a constant evaluation: the door ends the first object of the
// slot, starts the next one in its storage, and gives the body its Ref.  The
// body reads the new object, and a second lap of the slot ends that object
// in turn.
[[nodiscard]] consteval bool laps_in_a_constant_evaluation() {
    LapSealed<int, 2> laps{};
    int const first = laps.with_next_lap(
        Index<2>::check(1).expect("1 is below 2"), []() noexcept { return 7; },
        [](LapRef<int> lap) noexcept { return **lap; });
    int const second = laps.with_next_lap(
        Index<2>::check(1).expect("1 is below 2"), []() noexcept { return 9; },
        [](LapRef<int> lap) noexcept { return **lap + 1; });
    int const other = laps.with_next_lap(
        Index<2>::check(0).expect("0 is below 2"), []() noexcept { return 0; },
        [](LapRef<int> lap) noexcept { return **lap; });
    return first == 7 && second == 10 && other == 0;
}
static_assert(laps_in_a_constant_evaluation());

}  // namespace detail::lap_sealed_checks

}  // namespace foundation::core
