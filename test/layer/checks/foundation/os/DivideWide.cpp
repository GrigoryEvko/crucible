// The compile-time checks of foundation/os/DivideWide.h.
//
// The two forms of aarch64 give the quotient of the division of unsigned
// __int128 on each host, for the edges of the high half, of the low half and
// of the divisor: the divisors 1, 3, 2^32 - 1 and 2^32, the widest divisor,
// a high half of zero and the largest high half below the divisor.  The
// form of halves takes only a divisor below 2^32, and the form of steps
// each divisor.

#include <foundation/os/DivideWide.h>

#include <cstdint>

namespace foundation::os::detail::divide_wide_checks {

__extension__ using Wide = unsigned __int128;

[[nodiscard]] constexpr std::uint64_t reference(std::uint64_t high, std::uint64_t low, std::uint64_t divisor) noexcept {
    return static_cast<std::uint64_t>((((Wide{high} << 64) | Wide{low}) / divisor) & ~std::uint64_t{0});
}

inline constexpr std::uint64_t kAllOnes = ~std::uint64_t{0};
inline constexpr std::uint64_t kHalf = 0xFFFFFFFFULL;

[[nodiscard]] constexpr bool steps_agree(std::uint64_t high, std::uint64_t low, std::uint64_t divisor) noexcept {
    return divide_wide_by_steps_(high, low, divisor) == reference(high, low, divisor);
}

[[nodiscard]] constexpr bool halves_agree(std::uint64_t high, std::uint64_t low, std::uint64_t divisor) noexcept {
    return divide_wide_by_halves_(high, low, divisor) == reference(high, low, divisor);
}

static_assert(steps_agree(0, kAllOnes, kAllOnes) && steps_agree(kAllOnes - 1, kAllOnes, kAllOnes));
static_assert(steps_agree(0x8000000000000000ULL, 0, kAllOnes) && steps_agree(1, 0, 1ULL << 32));
static_assert(steps_agree(kHalf, kAllOnes, 1ULL << 32)
              && steps_agree(0x123456789ULL, 0xFEDCBA9876543210ULL, 0x3456789ABCDEFULL));
static_assert(steps_agree(0, 0, 1ULL << 63) && steps_agree((1ULL << 63) - 1, kAllOnes, 1ULL << 63));

static_assert(halves_agree(0, kAllOnes, 1) && halves_agree(0, 12345, 3) && halves_agree(2, kAllOnes, 3));
static_assert(halves_agree(kHalf - 1, kAllOnes, kHalf) && halves_agree(0, kAllOnes, kHalf));
static_assert(halves_agree(1000000, 0xFEDCBA9876543210ULL, 1000000007ULL));

// The door folds in a constant evaluation, with the quotient of the
// reference.
static_assert(divide_wide_word(kAllOnes - 1, kAllOnes, kAllOnes) == reference(kAllOnes - 1, kAllOnes, kAllOnes));
static_assert(divide_wide_word(0, 7, 2) == 3);

}  // namespace foundation::os::detail::divide_wide_checks
