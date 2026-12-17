#pragma once

// A word that holds a power of two: an alignment, the capacity of a ring, the
// records of a segment, the slots of a table.
//
//   PowerOfTwo<Tag, Word>
//     One Word that holds 2^k for a k below the width of Word.  The Tag names
//     the domain, so an alignment and the capacity of a ring are two types,
//     and one does not stand for the other.  Zero is no power of two, so an
//     Option of a PowerOfTwo uses zero as its empty value (the niche protocol
//     of foundation/core/Choice.h), and the Option is one Word.
//
// Doors
//   PowerOfTwo<Tag, Word>{v}           the power v of a constant expression.
//                                      The constructor is consteval, so a v
//                                      that is no power of two stops the
//                                      build, and a v of the run time does
//                                      not compile
//   mint_power_of_two<Tag>(word)       the power of a word of the run time,
//                                      or no value for a word that is no
//                                      power of two
//   No other door builds a PowerOfTwo, and its seal refuses a byte route.
//
// Reads
//   value()         the power, 2^k
//   exponent()      k
//   low_mask()      2^k - 1, the bits below the power
//   remainder(x)    x modulo the power: one AND
//   quotient(x)     x divided by the power: one shift
//   is_multiple(x)  true when the power divides x
//   align_down(x)   the largest multiple that is not more than x
//   align_up(x)     the smallest multiple that is not less than x, or no
//                   value when Word cannot hold it
//
// Each read takes the unsigned Word, so a signed value takes a conversion
// that the caller writes.  No read has a branch other than the overflow test
// of align_up.

#include <foundation/ByteSeal.h>
#include <foundation/Platform.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Number.h>

#include <compare>
#include <type_traits>

namespace foundation::core {

// The domain and the word of a power of two: a class tag, and an unsigned
// integer that is not bool.
template <class Tag, class Word>
concept PowerOfTwoDomain = std::is_class_v<Tag> && UnsignedInteger<Word> && !std::is_same_v<Word, bool>;

namespace detail {

// A call of this function is no constant expression, so the consteval
// constructor of a PowerOfTwo stops the build at a value that is no power of
// two.
inline void a_power_of_two_holds_one_bit() noexcept {}

}  // namespace detail

template <class Tag, class Word>
    requires PowerOfTwoDomain<Tag, Word>
class PowerOfTwo;

// The key of the constructor of a word that a door checked.  Only a
// PowerOfTwo builds or copies the key, so the mint takes a checked word
// through the private door from_checked_ of the class.  The constructors
// are user-provided, so no byte route builds a key.
class PowerOfTwoKey final {
    template <class Tag, class Word>
        requires PowerOfTwoDomain<Tag, Word>
    friend class ::foundation::core::PowerOfTwo;

    constexpr PowerOfTwoKey() noexcept {}
    constexpr PowerOfTwoKey(PowerOfTwoKey const& /*other*/) noexcept {}

public:
    PowerOfTwoKey& operator=(PowerOfTwoKey const&) = delete("a key of a power lives for one construction");
};

template <class Tag, class Word>
    requires PowerOfTwoDomain<Tag, Word>
[[nodiscard]] constexpr Option<PowerOfTwo<Tag, Word>> mint_power_of_two(Word value) noexcept;

template <class Tag, class Word>
    requires PowerOfTwoDomain<Tag, Word>
class PowerOfTwo final {
    Word value_{};
    // The seal closes the byte routes: std::bit_cast and a lifetime start
    // over bytes would give a word that no door checked.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    // A word that a door checked, or zero for the empty value of an Option.
    constexpr PowerOfTwo(PowerOfTwoKey /*key*/, Word value) noexcept : value_{value} {}

    // The power of a word that the mint checked.
    [[nodiscard]] static constexpr PowerOfTwo from_checked_(Word value) noexcept {
        return PowerOfTwo{PowerOfTwoKey{}, value};
    }

    template <class FriendTag, class FriendWord>
        requires PowerOfTwoDomain<FriendTag, FriendWord>
    friend constexpr Option<PowerOfTwo<FriendTag, FriendWord>> mint_power_of_two(FriendWord value) noexcept;

public:
    using tag_type = Tag;
    using word_type = Word;

    // The power value of a constant expression (the doors).
    consteval explicit PowerOfTwo(Word value) noexcept : value_{value} {
        if (!::foundation::core::has_single_bit(value)) detail::a_power_of_two_holds_one_bit();
    }

    [[nodiscard]] constexpr Word value() const noexcept { return value_; }
    [[nodiscard]] constexpr int exponent() const noexcept { return ::foundation::core::countr_zero(value_); }
    // A Word narrower than int promotes to int in each operation, so each
    // result takes the low bits of the int back.  No result of a read needs
    // more bits than the Word, apart from the sum of align_up, whose wrap the
    // read tests.  Each call names its namespace, so no overload that the
    // lookup of an argument finds takes part.
    [[nodiscard]] constexpr Word low_mask() const noexcept {
        return ::foundation::core::wrapping_narrow<Word>(value_ - Word{1});
    }

    [[nodiscard]] constexpr Word remainder(Word x) const noexcept { return static_cast<Word>(x & low_mask()); }
    [[nodiscard]] constexpr Word quotient(Word x) const noexcept {
        return ::foundation::core::wrapping_narrow<Word>(x >> exponent());
    }
    [[nodiscard]] constexpr bool is_multiple(Word x) const noexcept { return remainder(x) == Word{0}; }
    [[nodiscard]] constexpr Word align_down(Word x) const noexcept {
        return static_cast<Word>(x & ::foundation::core::wrapping_narrow<Word>(~low_mask()));
    }
    [[nodiscard]] constexpr Option<Word> align_up(Word x) const noexcept {
        Word const raised = ::foundation::core::wrapping_narrow<Word>(x + low_mask());
        if (raised < x) return none;
        return Option<Word>::some(align_down(raised));
    }

    [[nodiscard]] friend constexpr bool operator==(PowerOfTwo left, PowerOfTwo right) noexcept {
        return left.value_ == right.value_;
    }
    [[nodiscard]] friend constexpr std::strong_ordering operator<=>(PowerOfTwo left, PowerOfTwo right) noexcept {
        return left.value_ <=> right.value_;
    }

    // The four orders compare the words, so a caller reads no ordering type
    // of the standard library.
    [[nodiscard]] friend constexpr bool operator<(PowerOfTwo left, PowerOfTwo right) noexcept {
        return left.value_ < right.value_;
    }
    [[nodiscard]] friend constexpr bool operator<=(PowerOfTwo left, PowerOfTwo right) noexcept {
        return left.value_ <= right.value_;
    }
    [[nodiscard]] friend constexpr bool operator>(PowerOfTwo left, PowerOfTwo right) noexcept {
        return left.value_ > right.value_;
    }
    [[nodiscard]] friend constexpr bool operator>=(PowerOfTwo left, PowerOfTwo right) noexcept {
        return left.value_ >= right.value_;
    }

    // The niche of an Option of a PowerOfTwo (the niche protocol of
    // foundation/core/Choice.h): zero, which no power of two is.  No door
    // builds zero: the consteval constructor refuses it, the mint gives no
    // value for it, and the seal refuses std::bit_cast.  The type states no
    // is_niche_empty_never_built: the check of that statement refuses a type
    // that an int constructs, and the consteval constructor takes a word.
    [[nodiscard]] static constexpr PowerOfTwo niche_empty(niche_key<PowerOfTwo> const& /*key*/) noexcept {
        return PowerOfTwo{PowerOfTwoKey{}, Word{0}};
    }
    [[nodiscard]] constexpr bool is_niche_empty(niche_key<PowerOfTwo> const& /*key*/) const noexcept {
        return value_ == Word{0};
    }
};

// The power of a word of the run time, or no value for a word that is no
// power of two (the doors).  Complexity: one popcount.
template <class Tag, class Word>
    requires PowerOfTwoDomain<Tag, Word>
[[nodiscard]] constexpr Option<PowerOfTwo<Tag, Word>> mint_power_of_two(Word value) noexcept {
    if (!::foundation::core::has_single_bit(value)) return none;
    return Option<PowerOfTwo<Tag, Word>>::some(PowerOfTwo<Tag, Word>::from_checked_(value));
}

}  // namespace foundation::core
