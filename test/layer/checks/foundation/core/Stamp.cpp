// The compile-time checks of foundation/core/Stamp.h.

#include <foundation/core/Stamp.h>

#include <cstdint>
#include <type_traits>

namespace foundation::core::detail::stamp_checks {

struct TickTag final {};
struct NanosecondTag final {};

using Tick = Stamp<TickTag, std::uint8_t>;
using Nanoseconds = Stamp<NanosecondTag, std::uint64_t>;

// A stamp is its word, a plain value that each copy route keeps.
static_assert(sizeof(Tick) == 1 && sizeof(Nanoseconds) == 8);
static_assert(std::is_trivially_copyable_v<Nanoseconds> && std::is_standard_layout_v<Nanoseconds>);
static_assert(Tick{}.word() == 0);

// advanced moves the clock, and steps_since gives the distance, or no value
// for a stamp from the future.
static_assert(Tick{std::uint8_t{250}}.advanced(5).word() == 255);
static_assert(Tick{std::uint8_t{7}}.steps_since(Tick{std::uint8_t{3}}).is_some_and([](std::uint8_t steps) {
    return steps == 4;
}));
static_assert(Tick{std::uint8_t{3}}.steps_since(Tick{std::uint8_t{7}}).is_none());
static_assert(Tick{std::uint8_t{3}}.steps_since(Tick{std::uint8_t{3}}).is_some_and([](std::uint8_t steps) {
    return steps == 0;
}));

// The order of two stamps is the order of their words.
static_assert(Tick{std::uint8_t{1}} < Tick{std::uint8_t{2}} && Tick{std::uint8_t{2}} >= Tick{std::uint8_t{2}});
static_assert(!(Tick{std::uint8_t{2}} <= Tick{std::uint8_t{1}}) && Tick{std::uint8_t{2}} > Tick{std::uint8_t{1}});

// Two clocks are two types, and no word converts to a stamp in silence.
static_assert(!std::is_same_v<Nanoseconds, Stamp<TickTag, std::uint64_t>>);
static_assert(!std::is_convertible_v<std::uint64_t, Nanoseconds>);
static_assert(!std::is_convertible_v<Stamp<TickTag, std::uint64_t>, Nanoseconds>);

// The clock takes a class tag and an unsigned word that is not bool.
static_assert(StampDomain<TickTag, std::uint32_t> && !StampDomain<TickTag, int>);
static_assert(!StampDomain<TickTag, bool> && !StampDomain<int, std::uint32_t>);

}  // namespace foundation::core::detail::stamp_checks
