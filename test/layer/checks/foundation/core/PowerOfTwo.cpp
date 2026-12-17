// The compile-time checks of foundation/core/PowerOfTwo.h.

#include <foundation/core/PowerOfTwo.h>

#include <cstdint>
#include <type_traits>

namespace foundation::core::detail::power_of_two_checks {

struct RingTag final {};
struct OtherTag final {};
using Capacity = PowerOfTwo<RingTag, std::uint32_t>;

inline constexpr Capacity kSixtyFour{std::uint32_t{64}};

static_assert(kSixtyFour.value() == 64 && kSixtyFour.exponent() == 6 && kSixtyFour.low_mask() == 63);
static_assert(kSixtyFour.remainder(130) == 2 && kSixtyFour.quotient(130) == 2);
static_assert(kSixtyFour.is_multiple(192) && !kSixtyFour.is_multiple(193));
static_assert(kSixtyFour.align_down(130) == 128);
static_assert(kSixtyFour.align_up(65).is_some_and([](std::uint32_t aligned) { return aligned == 128; }));
static_assert(kSixtyFour.align_up(0xFFFFFFF0U).is_none());

// One is the power 2^0, and the top bit is the largest power of a word.
static_assert(Capacity{std::uint32_t{1}}.exponent() == 0 && Capacity{std::uint32_t{1}}.low_mask() == 0);
static_assert(Capacity{std::uint32_t{1} << 31}.exponent() == 31);

// The mint refuses zero and each word with two bits.
static_assert(mint_power_of_two<RingTag>(std::uint32_t{0}).is_none());
static_assert(mint_power_of_two<RingTag>(std::uint32_t{48}).is_none());
static_assert(mint_power_of_two<RingTag>(std::uint32_t{32}).is_some_and([](Capacity power) {
    return power.value() == 32;
}));

// An Option of a power is one word, with zero as its empty value.
static_assert(sizeof(Option<Capacity>) == sizeof(std::uint32_t));

// Two domains are two types, and no word converts to a power.
static_assert(!std::is_same_v<Capacity, PowerOfTwo<OtherTag, std::uint32_t>>);
static_assert(!std::is_convertible_v<std::uint32_t, Capacity>);
static_assert(!std::is_convertible_v<PowerOfTwo<OtherTag, std::uint32_t>, Capacity>);
static_assert(!std::is_default_constructible_v<Capacity>);

// The domain takes a class tag and an unsigned word that is not bool.
static_assert(PowerOfTwoDomain<RingTag, std::uint8_t> && PowerOfTwoDomain<RingTag, std::uint64_t>);
static_assert(!PowerOfTwoDomain<RingTag, int> && !PowerOfTwoDomain<RingTag, bool>);
static_assert(!PowerOfTwoDomain<int, std::uint32_t>);

}  // namespace foundation::core::detail::power_of_two_checks
