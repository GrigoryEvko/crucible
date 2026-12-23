// The compile-time checks of foundation/core/FreshCopy.h.

#include <foundation/core/FreshCopy.h>

#include <foundation/core/Array.h>
#include <foundation/core/OneOf.h>

#include <cstddef>
#include <cstdint>

namespace foundation::core::detail::fresh_copy_checks {

// The widths of the parts of T in the order of their offsets, as one number with a digit
// for each byte of T: the width at the start of a part, and 0 inside a part.
template <class T>
consteval std::uint64_t widths_of() {
    std::uint64_t digits = 0;
    for (std::size_t at = 0; at < sizeof(T); ++at)
        digits = digits * 10 + fresh_parts_v<T>.width_at[at];
    return digits;
}

struct Halves final {
    std::uint32_t first = 0;
    std::uint32_t second = 0;
};
struct Small final {
    std::uint32_t word = 0;
    std::uint16_t half = 0;
    std::uint8_t low = 0;
    std::uint8_t high = 0;
};
struct Nested final {
    Halves halves{};
    std::uint64_t word = 0;
};
// A private part counts as a public one: the copy needs its offset and no access.
class Private final {
    std::uint32_t first_ = 0;
    std::uint32_t second_ = 0;
};
struct Bits final {
    std::uint32_t low : 4 = 0;
    std::uint32_t high : 28 = 0;
    std::uint32_t word = 0;
};
// A type whose payloads share their bytes.
using Either = OneOf<std::uint64_t, std::uint32_t>;
struct HoldsEither final {
    std::uint64_t word = 0;
    Either either{std::uint32_t{0}};
};
struct Padded final {
    std::uint64_t word = 0;
    std::uint32_t half = 0;
};

static_assert(widths_of<Halves>() == 40004000 && widths_of<Private>() == 40004000);
static_assert(widths_of<Small>() == 40002011);
static_assert(widths_of<Nested>() == 4000400080000000);
// Elements of less than 4 bytes load in words.
static_assert(widths_of<FixedArray<std::uint8_t, 13>>() == 8000000040001);
static_assert(widths_of<FixedArray<std::uint32_t, 3>>() == 400040004000);

// A value that holds a bit-field, the tag of a sum or padding takes the copy of the compiler.
static_assert(!has_fresh_parts_<Bits>() && !has_fresh_parts_<Either>() && !has_fresh_parts_<HoldsEither>());
static_assert(!has_fresh_parts_<Padded>());

// So do a value of one part and a value of more than fresh_copy_bytes.
static_assert(!has_fresh_parts_<std::uint64_t>());
static_assert(has_fresh_parts_<Halves>() && has_fresh_parts_<FixedArray<std::uint64_t, 16>>());
static_assert(!has_fresh_parts_<FixedArray<std::uint64_t, 17>>());

}  // namespace foundation::core::detail::fresh_copy_checks
