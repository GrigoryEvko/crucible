#pragma once

// The proof that a count of elements is not zero.
//
//   NonZeroCount             a count of elements that is not zero
//   NonZeroCount::check(c)   the count c, or no value when c is zero
//   NonZeroCount::of<N>()    the constant count N, which the type proves not
//                            zero at compile time
//   count.raw(), count.count()
//                            the number, and the same number as an
//                            ElementCount
//
// A loop that takes elements until it has a wanted count, such as the refill
// of a bin of the allocator, needs at least one element in each turn.  An
// ElementCount can be zero, so each body of such a loop checks it again.  A
// NonZeroCount moves that check to the one place that makes the count: the
// check of a loop condition `check(wanted - done)` is one compare, and each
// callee reads the proof from the type.  raw() states the bound to the
// optimizer, so a loop that takes one element before its first test needs no
// test of zero.
//
// The constructor from a number is private, and the seal refuses
// std::bit_cast and a lifetime start over bytes, so no number becomes a
// NonZeroCount without its check.  The value zero is the niche of an Option,
// so an Option<NonZeroCount> has the size of the count.  A count holds a
// 64-bit word, the word of an ElementCount.

#include <foundation/ByteSeal.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>

#include <compare>
#include <cstddef>

namespace foundation::core {

// The mark equal_bytes: the == compares the word, the one part with bytes.
// The byte_seal member has no ==, so the == cannot be defaulted.
class[[= equal_bytes{}]] NonZeroCount final {
    std::size_t value_ = 1;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    constexpr explicit NonZeroCount(std::size_t value) noexcept : value_{value} {}

public:
    // The count, or no value when it is zero.  One compare.  The result is
    // an Option<NonZeroCount>.  The return type is deduced, and the body
    // follows the class, so the Option is named only where this class is
    // complete.
    [[nodiscard]] static constexpr auto check(ElementCount count) noexcept;

    // The constant count N, not zero by its constraint.
    template <std::size_t N>
        requires(N != 0)
    [[nodiscard]] static consteval NonZeroCount of() noexcept {
        return NonZeroCount{N};
    }

    // The number, which is not zero in each state.  The optimizer reads the
    // bound, so a test of zero after it folds away.
    [[nodiscard]] constexpr std::size_t raw() const noexcept {
        std::size_t const value = value_;
        [[assume(value != 0)]];
        return value;
    }

    // The same number as an ElementCount, which drops the proof.
    [[nodiscard]] constexpr ElementCount count() const noexcept { return ElementCount{raw()}; }

    [[nodiscard]] friend constexpr bool operator==(NonZeroCount left, NonZeroCount right) noexcept {
        return left.value_ == right.value_;
    }
    [[nodiscard]] friend constexpr auto operator<=>(NonZeroCount left, NonZeroCount right) noexcept {
        return left.value_ <=> right.value_;
    }

    // The niche of an Option of a NonZeroCount (the niche protocol of
    // foundation/core/Choice.h): the value zero, which no NonZeroCount holds.
    [[nodiscard]] static constexpr NonZeroCount niche_empty(niche_key<NonZeroCount> const& /*key*/) noexcept {
        return NonZeroCount{0};
    }
    [[nodiscard]] constexpr bool is_niche_empty(niche_key<NonZeroCount> const& /*key*/) const noexcept {
        return value_ == 0;
    }
};

constexpr auto NonZeroCount::check(ElementCount count) noexcept {
    using Result = Option<NonZeroCount>;
    if (count.raw() == 0) return Result{none};
    return Result::some(NonZeroCount{count.raw()});
}

}  // namespace foundation::core
