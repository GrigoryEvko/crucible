// The compile-time checks of foundation/core/WideShift.h.

#include <foundation/core/WideShift.h>

#include <cstdint>

namespace foundation::core::detail::wide_shift_checks {

inline constexpr WideWord kOnes = ~WideWord{0};
inline constexpr WideWord kTop = WideWord{1} << 127U;
inline constexpr WideWord kMixed = (WideWord{0x0123456789ABCDEFULL} << 64U) | 0xFEDCBA9876543210ULL;

// The edge counts: 0 keeps the value, 63 and 64 cross the halves, 127 keeps
// one bit, and a count of 128 or more, or of 0 or less, is total.
static_assert(shift_left_wide(WideWord{1}, 0) == 1 && shift_right_wide(kTop, 0) == kTop);
static_assert(shift_left_wide(WideWord{1}, 63) == WideWord{1} << 63U);
static_assert(shift_left_wide(WideWord{1}, 64) == WideWord{1} << 64U);
static_assert(shift_left_wide(WideWord{1}, 127) == kTop);
static_assert(shift_right_wide(kTop, 63) == WideWord{1} << 64U);
static_assert(shift_right_wide(kTop, 64) == WideWord{1} << 63U);
static_assert(shift_right_wide(kTop, 127) == 1);
static_assert(shift_left_wide(kOnes, 128) == 0 && shift_right_wide(kOnes, 128) == 0);
static_assert(shift_left_wide(kOnes, -1) == kOnes && shift_right_wide(kOnes, -1) == kOnes);
static_assert(shift_left_wide(kMixed, 2147483647) == 0 && shift_right_wide(kMixed, -2147483647 - 1) == kMixed);

// Each count from 0 to 127 gives the raw shift of one mixed value.
[[nodiscard]] consteval bool agrees_with_raw_shifts() noexcept {
    for (int count = 0; count < 128; ++count) {
        if (shift_left_wide(kMixed, count) != (kMixed << count)) return false;
        if (shift_right_wide(kMixed, count) != (kMixed >> count)) return false;
    }
    return true;
}
static_assert(agrees_with_raw_shifts());

}  // namespace foundation::core::detail::wide_shift_checks
