#pragma once

// The Scalar family: a number with a unit.
//
//   Quantity<UnitTag, Rep>       a number of Rep in the unit UnitTag.  Rep is
//                                an Integer or a Float
//   raw()                        the number
//   unit::Product<Left, Right>   the unit of a product of two quantities
//   unit::Quotient<Left, Right>  the unit of a quotient of two quantities
//   convert<ToUnit>(quantity)    the quantity in a different unit of the
//                                same dimension
//
// The integer set, for an Integer Rep:
//
//   checked_add, checked_sub     two quantities of one unit: the exact sum or
//   wrapping_add, wrapping_sub   difference as an Option, the modular one, or
//   saturating_add, saturating_sub   the clamp
//   checked_mul, wrapping_mul, saturating_mul, checked_div
//                                a quantity and a plain number of its Rep,
//                                with the same unit, or two quantities, with
//                                the product or the quotient of their units
//   round_to_float<F>(quantity)  the quantity with the Float Rep F
//   ElementCount                 a count of elements:
//                                Quantity<unit::Element, std::size_t>
//   CountOf<Domain, Rep>         a count of the things of one domain, such as
//                                the slots of a slab:
//                                Quantity<unit::Count<Domain>, Rep>
//   ByteCount                    a count of bytes of memory:
//                                Quantity<unit::Byte, std::size_t>
//   kHugePageBytes               the ByteCount of one huge page: 2 MiB
//   bytes_of(count, per_element) the bytes of count elements of per_element
//                                bytes each, or no value on an overflow
//
// The float set, for a Float Rep:
//
//   add, subtract                two quantities of one unit
//   multiply, divide             a quantity and a plain number of its Rep,
//                                with the same unit, or two quantities, with
//                                the product or the quotient of their units
//
// Units.  A unit has a dimension and a scale.  The dimension is a vector of
// five integer exponents, one for each base dimension:
//
//   memory   bytes                time    nanoseconds
//   count    elements             work    flops (floating-point operations)
//   clock    cycles
//
// The scale is a power of 1000: the unit holds 1000^power base units of its
// dimension.  A product adds the exponents and the powers, and a quotient
// subtracts them, at compile time.  Bytes per second has the exponents
// memory 1 and time -1, and the power -3.
//
// These units have names in namespace unit:
//
//   unit::Byte            memory 1              power 0
//   unit::Element         count 1               power 0
//   unit::Nanosecond      time 1                power 0
//   unit::Microsecond     time 1                power 1
//   unit::Millisecond     time 1                power 2
//   unit::Second          time 1                power 3
//   unit::Cycle           clock 1               power 0
//   unit::Flop            work 1                power 0
//   unit::BytePerSecond   memory 1, time -1     power -3
//   unit::FlopPerSecond   time -1, work 1       power -3
//   unit::FlopPerByte     memory -1, work 1     power 0
//
// A product or a quotient with the dimension and the scale of a named unit
// is that named unit, so bytes per second times seconds is unit::Byte.  Each
// other product or quotient is a unit::Derived<Dimension, Scale>.  The gate
// QuantityUnit admits each named unit and each Derived unit with no name, and
// no other type.  Thus the units are the products and the quotients of the
// named units, and a class of a different header with a dimension and a
// scale is no unit.  A later change adds a named unit with the caller that
// needs it.  When an exponent or the power of a product does not fit in 8
// bits, the product has no unit, and the operation does not compile.
//
// Counts of a domain.  unit::Count<Domain> is the count of the things of one
// domain, such as the slots of a slab or the words of an envelope, with the
// dimension and the scale of unit::Element.  The gate admits it for each
// class Domain, beside the table.  Two domains are two units, so a sum, a
// difference or a compare of two counts of two domains does not compile.
// convert gives a count of a domain as a count of elements and a count of
// elements as a count of a domain, and it refuses the step from one domain
// to another.  A product or a quotient goes through the table, so the
// domain ends there: the product of a count of a domain and a count of
// bytes has the Derived unit of memory and count, with no domain.
//
// A Quantity has no operator other than the compare, and no default
// constructor, so each Quantity states its number.  Two quantities compare
// only in one unit and with one Rep.  Thus a compare of bytes per second
// with flops per second does not compile.  The orders <, <=, > and >= of a
// Float Rep are the orders of the Rep, a partial order.  A Float Rep has no
// ==, because the == of IEEE 754 makes -0 equal +0 and a NaN equal nothing.
// The class carries derive_protocol, so equal, order, hash, encode and
// format of the base read its number by the float rule: equal is the
// identity of the bits, and order is the totalOrder.  No operation takes a
// float quantity and an integer quantity together.
//
// Integer set.  It has no + and no -, so each overflow is a choice at the
// call site.  The operations of two quantities take one Rep, and the sum and
// the difference take one unit.  Thus a sum of bytes and seconds does not
// compile.  convert compiles only for two units of one dimension, and they
// differ by a factor 1000^k.  The same scale gives the number with no check.
// A finer unit multiplies by 1000^k with checked_mul, so an overflow gives no
// value.  A coarser unit gives no value when the number is not a whole
// number of the coarser unit: 1500 milliseconds is no whole number of
// seconds.  When Rep cannot hold 1000^k, 0 is the one number that converts.
//
// Float set.  Section 11.7 of misc/01_10_2026_quarantine.md approved an
// Integer Rep only, because the integer set states each overflow.  A float
// has no overflow to choose: IEEE 754 gives each operation one result.  The
// cost models, the precision planner and the costs of Forge compute rates in
// floating point.  Thus the float set gives their rates a unit.
//
// Each operation of the float set is one IEEE operation in the rounding mode
// of the thread.  That mode is to nearest with ties to even at the start of
// a process.  The build flag -ffp-contract=off keeps a product and a sum as
// two operations, with no FMA.  A NaN at an output is the canonical quiet
// NaN of fp::canonicalize_nan, as in the reductions of the base.  C++ leaves
// a division by zero undefined, so divide gives the IEEE quotient of a zero
// divisor with no division: the infinity with the sign of the quotient, or
// the canonical NaN for 0 / 0 and for a NaN dividend.  convert of
// a Float Rep multiplies or divides by 1000^k one time.  It compiles only
// when the Rep holds 1000^k exactly: k is at most 3 for float and at most 6
// for double.  round_to_float is the one door from an integer quantity to a
// float quantity.  It is one IEEE conversion, which is exact for each number
// with no more significant bits than the significand of the Float.

#include <foundation/core/Arithmetic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Equatable.h>
#include <foundation/core/Float.h>
#include <foundation/core/Number.h>

#include <compare>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::core {

namespace unit {

// The exponent of each base dimension in a unit.
struct Dimension final {
    std::int8_t memory{};
    std::int8_t count{};
    std::int8_t time{};
    std::int8_t work{};
    std::int8_t clock{};

    [[nodiscard]] friend constexpr bool operator==(Dimension left, Dimension right) noexcept = default;
};

// The unit holds 1000^power base units of its dimension.
struct Scale final {
    std::int8_t power{};

    [[nodiscard]] friend constexpr bool operator==(Scale left, Scale right) noexcept = default;
};

// A product or a quotient of units that has no name.
template <Dimension Exponents, Scale Size>
struct Derived final {
    static constexpr Dimension dimension = Exponents;
    static constexpr Scale scale = Size;
};

struct Byte final {
    static constexpr Dimension dimension{.memory = 1};
    static constexpr Scale scale{};
};

struct Element final {
    static constexpr Dimension dimension{.count = 1};
    static constexpr Scale scale{};
};

struct Nanosecond final {
    static constexpr Dimension dimension{.time = 1};
    static constexpr Scale scale{};
};

struct Microsecond final {
    static constexpr Dimension dimension{.time = 1};
    static constexpr Scale scale{.power = 1};
};

struct Millisecond final {
    static constexpr Dimension dimension{.time = 1};
    static constexpr Scale scale{.power = 2};
};

struct Second final {
    static constexpr Dimension dimension{.time = 1};
    static constexpr Scale scale{.power = 3};
};

struct Cycle final {
    static constexpr Dimension dimension{.clock = 1};
    static constexpr Scale scale{};
};

struct Flop final {
    static constexpr Dimension dimension{.work = 1};
    static constexpr Scale scale{};
};

struct BytePerSecond final {
    static constexpr Dimension dimension{.memory = 1, .time = -1};
    static constexpr Scale scale{.power = -3};
};

struct FlopPerSecond final {
    static constexpr Dimension dimension{.time = -1, .work = 1};
    static constexpr Scale scale{.power = -3};
};

struct FlopPerByte final {
    static constexpr Dimension dimension{.memory = -1, .work = 1};
    static constexpr Scale scale{};
};

// The count of the things of one domain, with the dimension and the scale of
// Element (counts of a domain).
template <class Domain>
    requires std::is_class_v<Domain>
struct Count final {
    using domain_type = Domain;
    static constexpr Dimension dimension{.count = 1};
    static constexpr Scale scale{};
};

}  // namespace unit

namespace detail {

// The named unit of a dimension and a scale, or the Derived unit when no
// named unit has them.  This table is the one list of the named units.
template <unit::Dimension Exponents, unit::Scale Size>
struct NamedUnit final {
    using type = unit::Derived<Exponents, Size>;
};

template <>
struct NamedUnit<unit::Byte::dimension, unit::Byte::scale> final {
    using type = unit::Byte;
};

template <>
struct NamedUnit<unit::Element::dimension, unit::Element::scale> final {
    using type = unit::Element;
};

template <>
struct NamedUnit<unit::Nanosecond::dimension, unit::Nanosecond::scale> final {
    using type = unit::Nanosecond;
};

template <>
struct NamedUnit<unit::Microsecond::dimension, unit::Microsecond::scale> final {
    using type = unit::Microsecond;
};

template <>
struct NamedUnit<unit::Millisecond::dimension, unit::Millisecond::scale> final {
    using type = unit::Millisecond;
};

template <>
struct NamedUnit<unit::Second::dimension, unit::Second::scale> final {
    using type = unit::Second;
};

template <>
struct NamedUnit<unit::Cycle::dimension, unit::Cycle::scale> final {
    using type = unit::Cycle;
};

template <>
struct NamedUnit<unit::Flop::dimension, unit::Flop::scale> final {
    using type = unit::Flop;
};

template <>
struct NamedUnit<unit::BytePerSecond::dimension, unit::BytePerSecond::scale> final {
    using type = unit::BytePerSecond;
};

template <>
struct NamedUnit<unit::FlopPerSecond::dimension, unit::FlopPerSecond::scale> final {
    using type = unit::FlopPerSecond;
};

template <>
struct NamedUnit<unit::FlopPerByte::dimension, unit::FlopPerByte::scale> final {
    using type = unit::FlopPerByte;
};

template <unit::Dimension Exponents, unit::Scale Size>
using named_unit_t = typename NamedUnit<Exponents, Size>::type;

// A class with a Dimension and a Scale as its static members.
template <class U>
concept HasUnitShape = requires {
    { U::dimension } -> std::same_as<unit::Dimension const&>;
    { U::scale } -> std::same_as<unit::Scale const&>;
};

// The table gives the class itself for its dimension and its scale.
template <class U>
concept IsTabledUnit = std::same_as<named_unit_t<U::dimension, U::scale>, U>;

}  // namespace detail

namespace detail {

// True for unit::Count<Domain> of each class Domain (counts of a domain).
template <class U>
inline constexpr bool is_domain_count = false;

template <class Domain>
inline constexpr bool is_domain_count<unit::Count<Domain>> = true;

}  // namespace detail

// A unit of namespace unit: a named unit, a Derived unit with no name, or the
// count of a domain.
template <class U>
concept QuantityUnit = detail::HasUnitShape<U> && (detail::IsTabledUnit<U> || detail::is_domain_count<U>);

namespace detail {

enum class UnitOperation : std::uint8_t {
    Product = 0,
    Quotient = 1,
};

[[nodiscard]] consteval bool fits_exponent(int value) noexcept {
    return value >= int{min_of<std::int8_t>} && value <= int{max_of<std::int8_t>};
}

// The exponents and the power of a product or a quotient of two units, in
// int, so the sum of two exponents of 8 bits has no overflow.
template <class Left, class Right, UnitOperation Operation>
struct CombinedUnit final {
    static constexpr int sign = Operation == UnitOperation::Product ? 1 : -1;
    static constexpr int memory = int{Left::dimension.memory} + sign * int{Right::dimension.memory};
    static constexpr int count = int{Left::dimension.count} + sign * int{Right::dimension.count};
    static constexpr int time = int{Left::dimension.time} + sign * int{Right::dimension.time};
    static constexpr int work = int{Left::dimension.work} + sign * int{Right::dimension.work};
    static constexpr int clock = int{Left::dimension.clock} + sign * int{Right::dimension.clock};
    static constexpr int power = int{Left::scale.power} + sign * int{Right::scale.power};
    static constexpr bool is_representable = fits_exponent(memory) && fits_exponent(count) && fits_exponent(time)
                                          && fits_exponent(work) && fits_exponent(clock) && fits_exponent(power);
    // The cast wraps only when is_representable is false, and the gate of
    // Product and Quotient then refuses the unit.
    using type = named_unit_t<unit::Dimension{.memory = static_cast<std::int8_t>(memory),
                                              .count = static_cast<std::int8_t>(count),
                                              .time = static_cast<std::int8_t>(time),
                                              .work = static_cast<std::int8_t>(work),
                                              .clock = static_cast<std::int8_t>(clock)},
                              unit::Scale{.power = static_cast<std::int8_t>(power)}>;
};

}  // namespace detail

namespace unit {

template <QuantityUnit Left, QuantityUnit Right>
    requires detail::CombinedUnit<Left, Right, detail::UnitOperation::Product>::is_representable
using Product = typename detail::CombinedUnit<Left, Right, detail::UnitOperation::Product>::type;

template <QuantityUnit Left, QuantityUnit Right>
    requires detail::CombinedUnit<Left, Right, detail::UnitOperation::Quotient>::is_representable
using Quotient = typename detail::CombinedUnit<Left, Right, detail::UnitOperation::Quotient>::type;

}  // namespace unit

// An amount of the unit UnitTag.  Each value of Rep is an amount, so decode of
// the Protocol family builds one from each image (decodes_each_image).
template <QuantityUnit UnitTag, Arithmetic Rep>
class[[= derive_protocol{}]][[= decodes_each_image{}]] Quantity final {
    Rep value_{};

public:
    constexpr explicit Quantity(Rep value) noexcept : value_{value} {}

    [[nodiscard]] constexpr Rep raw() const noexcept { return value_; }

    // The == of an integer Rep.  equal of a Float Rep compares its bits.
    [[nodiscard]] friend constexpr bool operator==(Quantity left, Quantity right) noexcept
        requires(!Float<Rep>)
    = default;
    [[nodiscard]] friend constexpr auto operator<=>(Quantity left, Quantity right) noexcept = default;

    // The four orders compare the numbers, so a caller reads no ordering
    // type of the standard library.  For a Float Rep each one is false when
    // a number is a NaN, as the compare of the Rep is.
    [[nodiscard]] friend constexpr bool operator<(Quantity left, Quantity right) noexcept {
        return left.value_ < right.value_;
    }
    [[nodiscard]] friend constexpr bool operator<=(Quantity left, Quantity right) noexcept {
        return left.value_ <= right.value_;
    }
    [[nodiscard]] friend constexpr bool operator>(Quantity left, Quantity right) noexcept {
        return left.value_ > right.value_;
    }
    [[nodiscard]] friend constexpr bool operator>=(Quantity left, Quantity right) noexcept {
        return left.value_ >= right.value_;
    }
};

// A count of elements of a run, such as the count of limit and skip of a
// walk (foundation/core/Walk.h).
using ElementCount = Quantity<unit::Element, std::size_t>;

// A count of the things of one domain, such as the slots of a slab: two
// domains are two types (counts of a domain).
template <class Domain, Integer Rep = std::size_t>
using CountOf = Quantity<unit::Count<Domain>, Rep>;

// A count of bytes of memory, such as the bytes of a reservation of the page
// source (foundation/os/PageSource.h) or of a request of an allocator.
using ByteCount = Quantity<unit::Byte, std::size_t>;

// The bytes of one huge page of THP: 2 MiB on x86_64, and on aarch64 with base
// pages of 4 KiB.  A base page of 16 KiB or 64 KiB gives a huge page of 32 MiB
// or 512 MiB, and the page source asks for no huge page there (booking_arm_of
// of foundation/os/PageSource.h).  The units of a span and the alignment of a
// huge allocation are this size.
inline constexpr ByteCount kHugePageBytes{std::size_t{2} << 20};

namespace detail {

// The quantity of a checked number, or no value.
template <class UnitTag, Integer Rep>
[[nodiscard]] constexpr Option<Quantity<UnitTag, Rep>> quantity_of(Option<Rep>&& number) noexcept {
    using Measured = Option<Quantity<UnitTag, Rep>>;
    return static_cast<Option<Rep>&&>(number).match(
        [](Rep value) noexcept { return Measured::some(Quantity<UnitTag, Rep>{value}); },
        []() noexcept { return Measured{none}; });
}

// The quantity of the result of one IEEE operation, with a canonical NaN.
template <class UnitTag, Float Rep>
[[nodiscard]] constexpr Quantity<UnitTag, Rep> float_quantity_of(Rep value) noexcept {
    return Quantity<UnitTag, Rep>{fp::canonicalize_nan(value)};
}

// True for +0 and -0: the bits with no sign are zero.
template <Float Rep>
[[nodiscard]] constexpr bool is_float_zero(Rep value) noexcept {
    using Word = typename FloatBits<Rep>::Word;
    return (__builtin_bit_cast(Word, value) & static_cast<Word>(~Word{0} >> 1)) == Word{0};
}

// The IEEE 754 quotient.  C++ leaves a division by zero undefined, so a zero
// divisor gives the IEEE result with no division: the infinity with the sign
// of the quotient, or a NaN for 0 / 0 and for a NaN dividend.  Each other
// divisor is one division.
template <Float Rep>
[[nodiscard]] constexpr Rep ieee_quotient(Rep dividend, Rep divisor) noexcept {
    if (is_float_zero(divisor)) [[unlikely]] {
        if (is_float_zero(dividend) || fp::is_nan(dividend)) return quiet_nan_of<Rep>;
        Rep const sign = fp::sign_bit(dividend) == fp::sign_bit(divisor) ? Rep{1} : Rep{-1};
        return fp::copy_sign(infinity_of<Rep>, sign);
    }
    return dividend / divisor;
}

// Two units of one dimension.  Their scales differ by a power of 1000.  A
// count of one domain does not become a count of another domain (counts of
// a domain).
template <class From, class To>
concept ConvertibleUnits = QuantityUnit<From> && QuantityUnit<To> && (From::dimension == To::dimension)
                        && !(is_domain_count<From> && is_domain_count<To> && !std::is_same_v<From, To>);

// The steps of 1000 from the scale of From to the scale of To: positive when
// To is the finer unit.
template <class From, class To>
inline constexpr int scale_steps = int{From::scale.power} - int{To::scale.power};

// 1000^6 is the highest power of 1000 that 64 bits hold.
inline constexpr int kWidestScaleStep = 6;

// 1000^steps, for 0 <= steps <= kWidestScaleStep.
[[nodiscard]] consteval std::uint64_t power_of_1000(int steps) noexcept {
    std::uint64_t factor = 1;
    for (int step = 0; step < steps; ++step)
        factor *= 1000;
    return factor;
}

// True when Rep holds 1000^steps exactly, so one multiply or one divide
// converts with one rounding.
template <Float Rep>
[[nodiscard]] consteval bool holds_power_of_1000(int steps) noexcept {
    int const magnitude = steps < 0 ? -steps : steps;
    if (magnitude > kWidestScaleStep) return false;
    std::uint64_t const factor = power_of_1000(magnitude);
    return static_cast<std::uint64_t>(static_cast<Rep>(factor)) == factor;
}

// The quantity 0 of a unit, when Rep cannot hold the factor 1000^k: each
// other number overflows or is no whole number.
template <class UnitTag, Integer Rep>
[[nodiscard]] constexpr Option<Quantity<UnitTag, Rep>> zero_only(Rep value) noexcept {
    if (value != Rep{0}) return none;
    return Option<Quantity<UnitTag, Rep>>::some(Quantity<UnitTag, Rep>{Rep{0}});
}

}  // namespace detail

// ── The integer set ─────────────────────────────────────────────────

template <class UnitTag, Integer Rep>
[[nodiscard]] constexpr Option<Quantity<UnitTag, Rep>> checked_add(Quantity<UnitTag, Rep> left,
                                                                   Quantity<UnitTag, Rep> right) noexcept {
    return detail::quantity_of<UnitTag>(checked_add(left.raw(), right.raw()));
}

template <class UnitTag, Integer Rep>
[[nodiscard]] constexpr Option<Quantity<UnitTag, Rep>> checked_sub(Quantity<UnitTag, Rep> left,
                                                                   Quantity<UnitTag, Rep> right) noexcept {
    return detail::quantity_of<UnitTag>(checked_sub(left.raw(), right.raw()));
}

template <class UnitTag, Integer Rep>
[[nodiscard]] constexpr Quantity<UnitTag, Rep> wrapping_add(Quantity<UnitTag, Rep> left,
                                                            Quantity<UnitTag, Rep> right) noexcept {
    return Quantity<UnitTag, Rep>{wrapping_add(left.raw(), right.raw())};
}

template <class UnitTag, Integer Rep>
[[nodiscard]] constexpr Quantity<UnitTag, Rep> wrapping_sub(Quantity<UnitTag, Rep> left,
                                                            Quantity<UnitTag, Rep> right) noexcept {
    return Quantity<UnitTag, Rep>{wrapping_sub(left.raw(), right.raw())};
}

template <class UnitTag, Integer Rep>
[[nodiscard]] constexpr Quantity<UnitTag, Rep> saturating_add(Quantity<UnitTag, Rep> left,
                                                              Quantity<UnitTag, Rep> right) noexcept {
    return Quantity<UnitTag, Rep>{saturating_add(left.raw(), right.raw())};
}

template <class UnitTag, Integer Rep>
[[nodiscard]] constexpr Quantity<UnitTag, Rep> saturating_sub(Quantity<UnitTag, Rep> left,
                                                              Quantity<UnitTag, Rep> right) noexcept {
    return Quantity<UnitTag, Rep>{saturating_sub(left.raw(), right.raw())};
}

// The factor is a plain number of the Rep of the quantity, so a literal
// converts to it, and -Wconversion refuses a conversion that can change it.
template <class UnitTag, Integer Rep>
[[nodiscard]] constexpr Option<Quantity<UnitTag, Rep>> checked_mul(Quantity<UnitTag, Rep> quantity,
                                                                   std::type_identity_t<Rep> factor) noexcept {
    return detail::quantity_of<UnitTag>(checked_mul(quantity.raw(), factor));
}

template <class UnitTag, Integer Rep>
[[nodiscard]] constexpr Quantity<UnitTag, Rep> wrapping_mul(Quantity<UnitTag, Rep> quantity,
                                                            std::type_identity_t<Rep> factor) noexcept {
    return Quantity<UnitTag, Rep>{wrapping_mul(quantity.raw(), factor)};
}

template <class UnitTag, Integer Rep>
[[nodiscard]] constexpr Quantity<UnitTag, Rep> saturating_mul(Quantity<UnitTag, Rep> quantity,
                                                              std::type_identity_t<Rep> factor) noexcept {
    return Quantity<UnitTag, Rep>{saturating_mul(quantity.raw(), factor)};
}

// No value for a zero divisor, and for the minimum of a signed Rep divided
// by -1.
template <class UnitTag, Integer Rep>
[[nodiscard]] constexpr Option<Quantity<UnitTag, Rep>> checked_div(Quantity<UnitTag, Rep> quantity,
                                                                   std::type_identity_t<Rep> divisor) noexcept {
    return detail::quantity_of<UnitTag>(checked_div(quantity.raw(), divisor));
}

// The product of two quantities has the product of their units.  The
// arguments swap with no change of the number, and the unit is the same up
// to the order of the factors.
template <class LeftUnit, class RightUnit, Integer Rep>
[[nodiscard]] constexpr Option<Quantity<unit::Product<LeftUnit, RightUnit>, Rep>>
checked_mul(Quantity<LeftUnit, Rep> left, Quantity<RightUnit, Rep> right) noexcept {
    return detail::quantity_of<unit::Product<LeftUnit, RightUnit>>(checked_mul(left.raw(), right.raw()));
}

// The bytes of count elements of per_element bytes each, or no value when the
// product does not fit in std::size_t.  A caller that sizes a run of memory
// from a count and the size of one element computes the bytes here, so it
// writes no raw product of two sizes.  Complexity: constant.
[[nodiscard]] constexpr Option<ByteCount> bytes_of(ElementCount count, ByteCount per_element) noexcept {
    return checked_mul(per_element, count.raw());
}

template <class LeftUnit, class RightUnit, Integer Rep>
[[nodiscard]] constexpr Quantity<unit::Product<LeftUnit, RightUnit>, Rep>
wrapping_mul(Quantity<LeftUnit, Rep> left, Quantity<RightUnit, Rep> right) noexcept {
    return Quantity<unit::Product<LeftUnit, RightUnit>, Rep>{wrapping_mul(left.raw(), right.raw())};
}

template <class LeftUnit, class RightUnit, Integer Rep>
[[nodiscard]] constexpr Quantity<unit::Product<LeftUnit, RightUnit>, Rep>
saturating_mul(Quantity<LeftUnit, Rep> left, Quantity<RightUnit, Rep> right) noexcept {
    return Quantity<unit::Product<LeftUnit, RightUnit>, Rep>{saturating_mul(left.raw(), right.raw())};
}

// The quotient of two quantities has the quotient of their units.  The
// number rounds toward zero, as the division of Rep.  No value for a zero
// divisor, and for the minimum of a signed Rep divided by -1.
template <class DividendUnit, class DivisorUnit, Integer Rep>
[[nodiscard]] constexpr Option<Quantity<unit::Quotient<DividendUnit, DivisorUnit>, Rep>>
checked_div(Quantity<DividendUnit, Rep> dividend, Quantity<DivisorUnit, Rep> divisor) noexcept {
    return detail::quantity_of<unit::Quotient<DividendUnit, DivisorUnit>>(checked_div(dividend.raw(), divisor.raw()));
}

template <QuantityUnit ToUnit, class FromUnit, Integer Rep>
    requires detail::ConvertibleUnits<FromUnit, ToUnit>
[[nodiscard]] constexpr Option<Quantity<ToUnit, Rep>> convert(Quantity<FromUnit, Rep> quantity) noexcept {
    using Converted = Option<Quantity<ToUnit, Rep>>;
    constexpr int steps = detail::scale_steps<FromUnit, ToUnit>;
    constexpr int magnitude = steps < 0 ? -steps : steps;
    Rep const value = quantity.raw();
    if constexpr (steps == 0) {
        return Converted::some(Quantity<ToUnit, Rep>{value});
    } else if constexpr (magnitude > detail::kWidestScaleStep) {
        return detail::zero_only<ToUnit>(value);
    } else {
        constexpr std::uint64_t factor = detail::power_of_1000(magnitude);
        if constexpr (!fits<Rep>(factor)) {
            return detail::zero_only<ToUnit>(value);
        } else if constexpr (steps > 0) {
            return detail::quantity_of<ToUnit>(checked_mul(value, static_cast<Rep>(factor)));
        } else {
            // The quotient times the divisor gives the number back only for a
            // whole number.  The product cannot overflow, and GCC 16 builds
            // the Option of this form with no merge of its two paths, where a
            // test of the remainder costs a jump and a mask of each cell.
            constexpr Rep divisor = static_cast<Rep>(factor);
            Rep const quotient = static_cast<Rep>(value / divisor);
            if (static_cast<Rep>(quotient * divisor) != value) return none;
            return Converted::some(Quantity<ToUnit, Rep>{quotient});
        }
    }
}

// One IEEE conversion of the number to the Float To.  The unit stays.
template <Float To, class UnitTag, Integer Rep>
[[nodiscard]] constexpr Quantity<UnitTag, To> round_to_float(Quantity<UnitTag, Rep> quantity) noexcept {
    return Quantity<UnitTag, To>{static_cast<To>(quantity.raw())};
}

// ── The float set ───────────────────────────────────────────────────

// The arguments swap with no change of the result.
template <class UnitTag, Float Rep>
[[nodiscard]] constexpr Quantity<UnitTag, Rep> add(Quantity<UnitTag, Rep> left, Quantity<UnitTag, Rep> right) noexcept {
    return detail::float_quantity_of<UnitTag>(left.raw() + right.raw());
}

template <class UnitTag, Float Rep>
[[nodiscard]] constexpr Quantity<UnitTag, Rep> subtract(Quantity<UnitTag, Rep> minuend,
                                                        Quantity<UnitTag, Rep> subtrahend) noexcept {
    return detail::float_quantity_of<UnitTag>(minuend.raw() - subtrahend.raw());
}

// The factor is a plain number of the Rep of the quantity, and the unit
// stays.
template <class UnitTag, Float Rep>
[[nodiscard]] constexpr Quantity<UnitTag, Rep> multiply(Quantity<UnitTag, Rep> quantity,
                                                        std::type_identity_t<Rep> factor) noexcept {
    return detail::float_quantity_of<UnitTag>(quantity.raw() * factor);
}

template <class UnitTag, Float Rep>
[[nodiscard]] constexpr Quantity<UnitTag, Rep> divide(Quantity<UnitTag, Rep> quantity,
                                                      std::type_identity_t<Rep> divisor) noexcept {
    return detail::float_quantity_of<UnitTag>(detail::ieee_quotient(quantity.raw(), divisor));
}

// The arguments swap with no change of the number, and the unit is the same
// up to the order of the factors.
template <class LeftUnit, class RightUnit, Float Rep>
[[nodiscard]] constexpr Quantity<unit::Product<LeftUnit, RightUnit>, Rep>
multiply(Quantity<LeftUnit, Rep> left, Quantity<RightUnit, Rep> right) noexcept {
    return detail::float_quantity_of<unit::Product<LeftUnit, RightUnit>>(left.raw() * right.raw());
}

template <class DividendUnit, class DivisorUnit, Float Rep>
[[nodiscard]] constexpr Quantity<unit::Quotient<DividendUnit, DivisorUnit>, Rep>
divide(Quantity<DividendUnit, Rep> dividend, Quantity<DivisorUnit, Rep> divisor) noexcept {
    return detail::float_quantity_of<unit::Quotient<DividendUnit, DivisorUnit>>(
        detail::ieee_quotient(dividend.raw(), divisor.raw()));
}

// A finer unit multiplies by 1000^k, and a coarser unit divides by it.  The
// divide keeps one rounding, where a multiply by the inverse has two.
template <QuantityUnit ToUnit, class FromUnit, Float Rep>
    requires detail::ConvertibleUnits<FromUnit, ToUnit>
          && (detail::holds_power_of_1000<Rep>(detail::scale_steps<FromUnit, ToUnit>))
[[nodiscard]] constexpr Quantity<ToUnit, Rep> convert(Quantity<FromUnit, Rep> quantity) noexcept {
    constexpr int steps = detail::scale_steps<FromUnit, ToUnit>;
    if constexpr (steps == 0) {
        return detail::float_quantity_of<ToUnit>(quantity.raw());
    } else if constexpr (steps > 0) {
        constexpr Rep factor = static_cast<Rep>(detail::power_of_1000(steps));
        return detail::float_quantity_of<ToUnit>(quantity.raw() * factor);
    } else {
        constexpr Rep divisor = static_cast<Rep>(detail::power_of_1000(-steps));
        return detail::float_quantity_of<ToUnit>(quantity.raw() / divisor);
    }
}

}  // namespace foundation::core
