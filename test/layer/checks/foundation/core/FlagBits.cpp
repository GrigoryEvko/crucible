// The compile-time checks of foundation/core/FlagBits.h.

#include <foundation/core/FlagBits.h>

#include <foundation/core/Convert.h>
#include <foundation/core/Domain.h>

#include <cstdint>

namespace foundation::core {

namespace detail::bits_layout {

enum class TestU8 : std::uint8_t {
    A = 0x01,
    B = 0x02,
    C = 0x04,
    D = 0x08
};
enum class TestU16 : std::uint16_t {
    X = 0x0001,
    Y = 0x0100
};
enum class TestU32 : std::uint32_t {
    K = 0x00010000U,
    L = 0x80000000U
};
enum class TestU64 : std::uint64_t {
    M = 0x0000000100000000ULL
};

}  // namespace detail::bits_layout

static_assert(sizeof(Bits<detail::bits_layout::TestU8>) == sizeof(std::uint8_t));
static_assert(sizeof(Bits<detail::bits_layout::TestU16>) == sizeof(std::uint16_t));
static_assert(sizeof(Bits<detail::bits_layout::TestU32>) == sizeof(std::uint32_t));
static_assert(sizeof(Bits<detail::bits_layout::TestU64>) == sizeof(std::uint64_t));

static_assert(std::is_trivially_copyable_v<Bits<detail::bits_layout::TestU8>>);
static_assert(std::is_trivially_destructible_v<Bits<detail::bits_layout::TestU8>>);
static_assert(std::is_standard_layout_v<Bits<detail::bits_layout::TestU8>>);

namespace detail::bits_self_test {

using F = ::foundation::core::detail::bits_layout::TestU8;
using B = Bits<F>;

inline constexpr B b_empty{};
static_assert(b_empty.raw() == 0);
static_assert(b_empty.none());
static_assert(!b_empty.any());
static_assert(b_empty.popcount() == 0);

inline constexpr B b_single{F::A};
static_assert(b_single.raw() == 0x01);
static_assert(b_single.test(F::A));
static_assert(!b_single.test(F::B));
static_assert(b_single.popcount() == 1);

inline constexpr B b_multi{F::A, F::C, F::D};
static_assert(b_multi.raw() == (0x01 | 0x04 | 0x08));
static_assert(b_multi.test(F::A));
static_assert(!b_multi.test(F::B));
static_assert(b_multi.test(F::C));
static_assert(b_multi.test(F::D));
static_assert(b_multi.popcount() == 3);

inline constexpr B b_raw = B::from_raw(0x05);
static_assert(b_raw.raw() == 0x05);
static_assert(b_raw.test(F::A));
static_assert(b_raw.test(F::C));

[[nodiscard]] consteval bool mutate_works() noexcept {
    B b{};
    b.set(F::A);
    if (!b.test(F::A)) return false;
    b.set(F::B);
    if (b.popcount() != 2) return false;
    b.unset(F::A);
    if (b.test(F::A)) return false;
    if (!b.test(F::B)) return false;
    b.toggle(F::C);
    if (!b.test(F::C)) return false;
    b.toggle(F::C);
    if (b.test(F::C)) return false;
    b.clear();
    if (!b.none()) return false;
    return true;
}
static_assert(mutate_works());

[[nodiscard]] consteval bool equality_works() noexcept {
    B x{F::A, F::B};
    B y{F::B, F::A};
    B z{F::A, F::C};
    return (x == y) && !(x == z);
}
static_assert(equality_works());

[[nodiscard]] consteval bool bitwise_works() noexcept {
    B a{F::A, F::B};
    B b{F::B, F::C};
    B u = a | b;
    if (u.popcount() != 3) return false;
    B i = a & b;
    if (i.raw() != 0x02) return false;
    B x = a ^ b;
    if (x.raw() != (0x01 | 0x04)) return false;
    return true;
}
static_assert(bitwise_works());

[[nodiscard]] consteval bool complement_works() noexcept {
    B a{F::A};
    B na = ~a;
    return na.raw() == std::uint8_t{0xFE};
}
static_assert(complement_works());

[[nodiscard]] consteval bool compound_works() noexcept {
    B b{};
    b |= F::A;
    b |= F::C;
    if (b.popcount() != 2) return false;
    b &= B{F::A};
    if (b.test(F::C)) return false;
    if (!b.test(F::A)) return false;
    b ^= B{F::A};
    if (b.test(F::A)) return false;
    return true;
}
static_assert(compound_works());

[[nodiscard]] consteval bool enum_or_bits() noexcept {
    B b{F::A};
    B r1 = F::B | b;
    B r2 = b | F::B;
    return r1 == r2 && r1.popcount() == 2;
}
static_assert(enum_or_bits());

template <class B1, class B2>
concept can_or = requires(B1 a, B2 b) {
    { a | b };
};

using OtherB = Bits<::foundation::core::detail::bits_layout::TestU16>;
static_assert(!can_or<B, OtherB>, "Bits<E1> | Bits<E2> is a compile error.  Two enum-typed bit fields are "
                                  "different instantiations and the hidden friend operators only see "
                                  "same-instantiation pairs.  Without that rejection two unrelated flag "
                                  "enums mix silently at the call site.");

template <class B1, class B2>
concept can_eq = requires(B1 a, B2 b) {
    { a == b } -> std::convertible_to<bool>;
};
static_assert(!can_eq<B, OtherB>);

template <class W, class Lit>
concept can_construct_from = requires { W{std::declval<Lit>()}; };

static_assert(!can_construct_from<B, int>, "Bits<E>{42} does not compile.  The only public constructor takes an "
                                           "initializer_list<E>, and from_raw is the only raw escape.  Without "
                                           "that rejection raw integers leak into the typed surface.");

static_assert(!can_construct_from<B, std::uint8_t>,
              "Bits<E>{static_cast<uint8_t>(0x05)} does not compile.  Not even the "
              "exact underlying type enters through brace initialization.  Only the "
              "from_raw factory admits an underlying-type value.");

static_assert(!can_construct_from<B, ::foundation::core::detail::bits_layout::TestU16>,
              "Bits<TestU8>{TestU16::X} does not compile.  The initializer_list "
              "element type is fixed to the wrapper's own enum_type.");

[[nodiscard]] consteval bool raw_escape_works() noexcept {
    B b{F::B, F::C};
    return b.raw() == (0x02 | 0x04);
}
static_assert(raw_escape_works());

static_assert(std::is_trivially_copyable_v<B>);

static_assert(B::wrapper_kind() == "structural::Bits");

}  // namespace detail::bits_self_test

// The proof over each raw byte (foundation/core/Domain.h): popcount against a
// loop over the bits, and test, set, unset and toggle of each flag against
// the and, the or and the xor of the raw word.  test/fixy/test_bits.cpp reads
// each raw word of 16 bits at run time with the twin of this oracle.
namespace detail::bits_domain_checks {

using detail::bits_layout::TestU8;

[[nodiscard]] consteval bool steps_flag(std::uint8_t raw, TestU8 flag) noexcept {
    unsigned const mask = static_cast<std::uint8_t>(flag);
    Bits<TestU8> with_flag = Bits<TestU8>::from_raw(raw);
    with_flag.set(flag);
    Bits<TestU8> without_flag = Bits<TestU8>::from_raw(raw);
    without_flag.unset(flag);
    Bits<TestU8> toggled = Bits<TestU8>::from_raw(raw);
    toggled.toggle(flag);
    return Bits<TestU8>::from_raw(raw).test(flag) == ((raw & mask) != 0) && with_flag.raw() == (raw | mask)
        && without_flag.raw() == (raw & ~mask) && toggled.raw() == (raw ^ mask);
}

inline constexpr auto holds_at_each_raw_byte = [](std::uint8_t raw) noexcept {
    int ones = 0;
    for (unsigned bit = 0; bit < 8; ++bit)
        ones += ((unsigned{raw} >> bit) & 1U) != 0 ? 1 : 0;
    Bits<TestU8> const bits = Bits<TestU8>::from_raw(raw);
    return bits.popcount() == ones && bits.raw() == raw
        && (~bits).raw() == ::foundation::core::wrapping_narrow<std::uint8_t>(~raw) && bits.none() == (raw == 0)
        && steps_flag(raw, TestU8::A) && steps_flag(raw, TestU8::B) && steps_flag(raw, TestU8::C)
        && steps_flag(raw, TestU8::D);
};
constexpr auto each_raw_byte = ::foundation::core::for_each_value<std::uint8_t, holds_at_each_raw_byte>();
static_assert(each_raw_byte.holds(), each_raw_byte.report());

}  // namespace detail::bits_domain_checks

}  // namespace foundation::core
