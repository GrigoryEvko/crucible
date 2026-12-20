#pragma once

// The Scalar family: the proof of a property over each input of a small
// integer domain, at compile time.
//
//   for_each_value<T, Holds>()            the proof that Holds(v) is true
//                                         for each value v of T
//   for_each_value<T, Holds, Parts>()     the same proof, in Parts constant
//                                         evaluations
//   for_each_pair<T, U, Holds>()          the proof that Holds(a, b) is true
//                                         for each a of T and each b of U
//   for_each_pair<T, U, Holds, Parts>()   the same proof, in Parts constant
//                                         evaluations
//   proof.holds()                         true when Holds is true for each
//                                         input
//   proof.outcome()                       holds, gives_false, or
//                                         gives_no_constant
//   proof.first_failure()                 the first input where Holds is not
//                                         true, or no value
//   proof.report()                        the message of a static_assert,
//                                         which names that input
//
// Domain
//   T is an Integer of at most 16 bits.  The two types of a pair hold at most
//   16 bits together, so each is an 8-bit type.  A domain thus holds at most
//   65536 inputs.  The walk takes the values of T in ascending order, from
//   min_of<T> to max_of<T>.  It takes the pairs in the order of the first
//   value, and then of the second value.  So the first failure is the lowest
//   input that fails.
//
// Use
//   A check file states a proof in two lines:
//
//     constexpr auto each_code = for_each_value<std::uint16_t, widens_exactly, 4>();
//     static_assert(each_code.holds(), each_code.report());
//
//   A static_assert evaluates its message only when its condition is false.
//   GCC then writes "static assertion failed: for_each_value: the predicate
//   gives false at the value 200".  Holds is a predicate with no state: a
//   lambda with no capture, or a function.  It takes each input, it gives a
//   bool, and it throws nothing.  Holds is a template argument, so each part
//   of the proof can call it.
//
// Parts
//   GCC stops one constant evaluation after -fconstexpr-ops-limit operations
//   (33554432 in this tree).  GCC 16 can then give no reason at all: the
//   static_assert fails with only "non-constant condition for static
//   assertion".  A predicate of more than about 500 operations for each
//   input passes the limit over 65536 inputs.  Parts divides the domain into
//   that many equal shares, in order.  Each share is the initializer of its
//   own variable template, so it is its own constant evaluation, with its own
//   count of operations.  The proof reads each share, so no share can be left
//   out.  Parts is a power of two, and at most the count of the inputs.  The
//   parts change only the count of operations in one evaluation, not the
//   result.  Give each share at most half of the limit, so a later GCC that
//   counts more operations for the same code does not reach the limit.
//
// No constant
//   A call of Holds that is no constant expression stops the build, and the
//   diagnostic of GCC does not name the input.  Such a call is an undefined
//   operation, such as a shift by the width, or a call of a function that is
//   not constexpr.  So the walk does a test of each call with
//   __builtin_constant_p first.  A call that gives no constant is a failure
//   of its own kind, gives_no_constant, and the report names its input.  A
//   share that passes the operation limit can give the same kind, at the
//   input where the count ran out, and the report tells the reader to give
//   more parts.  GCC keeps the result of the call that the test evaluated, so
//   the second call costs no evaluation: a probe of 65536 calls took the same
//   wall time with the test and with no test.
//
// Cost: one call of Holds for each input, at compile time only.  No proof
// puts a byte in an object.  GCC 16 evaluates about 5 to 10 million
// operations in one second, so a proof of 65536 inputs at 500 operations
// each adds 3 to 6 seconds to the compile of its check file.

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Number.h>
#include <foundation/core/Record.h>
#include <foundation/core/Text.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace foundation::core {

// An integer type whose values a proof walks: an Integer of at most 16 bits.
template <class T>
concept DomainValue = Integer<T> && sizeof(T) <= 2;

// A predicate of a proof over the inputs: it takes the inputs, it gives a
// bool, and it throws nothing.
template <class Holds, class... Inputs>
concept DomainPredicate = ::foundation::linear::LentNothrowCall<Holds const&, Inputs...>
                       && std::same_as<::foundation::linear::lent_result_t<Holds const&, Inputs...>, bool>;

// The count of the inputs of a domain of Bits bits.
template <int Bits>
inline constexpr std::size_t domain_size_of = std::size_t{1} << Bits;

// A count of parts of a domain of Size inputs: a power of two, and at most
// Size.
template <std::size_t Parts, std::size_t Size>
concept DomainParts = Parts >= 1 && Parts <= Size && (Parts & (Parts - 1)) == 0;

// The result of a proof.
enum class DomainOutcome : std::uint8_t {
    // Holds is true for each input.
    holds,
    // Holds is false for an input.
    gives_false,
    // A call of Holds is no constant expression.
    gives_no_constant,
};

namespace detail {

struct DomainText;
struct DomainWalk;

}  // namespace detail

// The most characters of a report.
inline constexpr std::size_t domain_report_capacity = 256;

// The text of the report of a proof.  size() and data() give its characters
// to the message of a static_assert, which reads them in the full
// expression of the report.  A report compares with a TextView, for a test.
class DomainReport final {
public:
    // The empty report.
    constexpr DomainReport() noexcept = default;

    [[nodiscard]] constexpr std::size_t size() const noexcept { return size_; }
    [[nodiscard]] constexpr char const* data() const noexcept { return text_; }

    // True when the report holds the characters of text.  Linear in the
    // characters.
    [[nodiscard]] friend constexpr bool operator==(DomainReport const& report, TextView text) noexcept {
        if (report.size_ != text.size()) return false;
        std::size_t index = 0;
        for (char const character : text) {
            if (report.text_[index] != character) return false;
            ++index;
        }
        return true;
    }

private:
    friend struct detail::DomainText;

    char text_[domain_report_capacity] = {};
    std::size_t size_ = 0;
};

namespace detail {

// The kind of the input of a proof.
enum class DomainShape : std::uint8_t {
    value,
    pair,
};

// The input of a report, with a name for each of its two values: the value
// of a proof over each value, or the first and the second value of a pair.
// A call names each value, so no call swaps the two.  The report reads the
// second value only for a pair.
struct DomainInput final {
    std::int32_t first = 0;
    std::int32_t second = 0;
};

// The writer of the text of a report.  The longest report has fewer
// characters than domain_report_capacity, so an append never passes the
// end.
struct DomainText final {
    static constexpr void append_character_(DomainReport& report, char character) noexcept {
        if (report.size_ == domain_report_capacity) return;
        report.text_[report.size_] = character;
        ++report.size_;
    }

    static constexpr void append_(DomainReport& report, TextView text) noexcept {
        for (char const character : text)
            append_character_(report, character);
    }

    // The decimal digits of value, with a '-' before a negative value.
    static constexpr void append_number_(DomainReport& report, std::int32_t value) noexcept {
        if (value < 0) append_character_(report, '-');
        std::uint32_t const magnitude =
            value < 0 ? 0U - static_cast<std::uint32_t>(value) : static_cast<std::uint32_t>(value);
        std::uint32_t scale = 1;
        while (magnitude / scale >= 10U)
            scale *= 10U;
        for (; scale != 0; scale /= 10U)
            append_character_(report, static_cast<char>('0' + magnitude / scale % 10U));
    }

    // The report of an outcome at an input.
    [[nodiscard]] static constexpr DomainReport report_(DomainOutcome outcome, DomainShape shape,
                                                        DomainInput input) noexcept {
        DomainReport report{};
        if (shape == DomainShape::value) {
            append_(report, "for_each_value: ");
        } else {
            append_(report, "for_each_pair: ");
        }
        if (outcome == DomainOutcome::holds) {
            append_(report, "the predicate gives true for each input");
            return report;
        }
        if (outcome == DomainOutcome::gives_false) {
            append_(report, "the predicate gives false at the ");
        } else {
            append_(report, "the predicate gives no constant at the ");
        }
        if (shape == DomainShape::value) {
            append_(report, "value ");
            append_number_(report, input.first);
        } else {
            append_(report, "pair (");
            append_number_(report, input.first);
            append_(report, ", ");
            append_number_(report, input.second);
            append_(report, ")");
        }
        if (outcome == DomainOutcome::gives_no_constant) {
            append_(report, ": an undefined operation, a call of a function that is not constexpr, or a part that "
                            "passed -fconstexpr-ops-limit (give more parts)");
        }
        return report;
    }
};

// The value at the position raw of the values of T in ascending order.
template <DomainValue T>
[[nodiscard]] consteval T domain_value_at_(std::size_t raw) noexcept {
    return static_cast<T>(std::int32_t{min_of<T>} + static_cast<std::int32_t>(raw));
}

}  // namespace detail

// The proof of a property over each value of T.  Only for_each_value makes
// one, so a proof that holds comes from a walk of each value.
template <DomainValue T>
class ValueProof final {
public:
    [[nodiscard]] constexpr bool holds() const noexcept { return outcome_ == DomainOutcome::holds; }

    [[nodiscard]] constexpr DomainOutcome outcome() const noexcept { return outcome_; }

    [[nodiscard]] constexpr Option<T> first_failure() const noexcept {
        if (holds()) return none;
        return Option<T>::some(first_);
    }

    [[nodiscard]] constexpr DomainReport report() const noexcept {
        return detail::DomainText::report_(outcome_, detail::DomainShape::value,
                                           detail::DomainInput{.first = std::int32_t{first_}});
    }

private:
    friend struct detail::DomainWalk;

    constexpr ValueProof(DomainOutcome outcome, T first) noexcept : outcome_{outcome}, first_{first} {}

    DomainOutcome outcome_ = DomainOutcome::holds;
    T first_ = T{0};
    // The seal closes the byte routes: std::bit_cast or a lifetime start
    // over bytes would give a proof that no walk made.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The proof of a property over each pair of a T and a U.  Only
// for_each_pair makes one, so a proof that holds comes from a walk of each
// pair.
template <DomainValue T, DomainValue U>
    requires(sizeof(T) + sizeof(U) <= 2)
class PairProof final {
public:
    [[nodiscard]] constexpr bool holds() const noexcept { return outcome_ == DomainOutcome::holds; }

    [[nodiscard]] constexpr DomainOutcome outcome() const noexcept { return outcome_; }

    [[nodiscard]] constexpr Option<Record<T, U>> first_failure() const noexcept {
        if (holds()) return none;
        return Option<Record<T, U>>::some(Record<T, U>{first_, second_});
    }

    [[nodiscard]] constexpr DomainReport report() const noexcept {
        return detail::DomainText::report_(
            outcome_, detail::DomainShape::pair,
            detail::DomainInput{.first = std::int32_t{first_}, .second = std::int32_t{second_}});
    }

private:
    friend struct detail::DomainWalk;

    constexpr PairProof(DomainOutcome outcome, T first, U second) noexcept
        : outcome_{outcome}, first_{first}, second_{second} {}

    DomainOutcome outcome_ = DomainOutcome::holds;
    T first_ = T{0};
    U second_ = U{0};
    // The seal closes the byte routes, as in ValueProof.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

namespace detail {

// The walks of the shares of a domain.
struct DomainWalk final {
    // The proof over share Index of Parts of the values of T.  The test of
    // __builtin_constant_p comes first, so a call that is no constant gives
    // a failure with its input, and no stop of the build.  Each step adds 1
    // to the value, with no call: a call costs more than a predicate such as
    // a compare in a constant evaluation.  The step after the highest value
    // wraps to the lowest value, which the loop then does not read.  Linear
    // in the values of the share.
    template <DomainValue T, auto Holds, std::size_t Index, std::size_t Parts>
    [[nodiscard]] static consteval ValueProof<T> values_() noexcept {
        constexpr std::size_t share = domain_size_of<bits_of<T>> / Parts;
        T value = domain_value_at_<T>(Index * share);
        for (std::size_t count = 0; count < share; ++count, ++value) {
            if (!__builtin_constant_p(Holds(value))) return ValueProof<T>{DomainOutcome::gives_no_constant, value};
            if (!Holds(value)) return ValueProof<T>{DomainOutcome::gives_false, value};
        }
        return ValueProof<T>{DomainOutcome::holds, T{0}};
    }

    // The proof over share Index of Parts of the pairs of a T and a U, with
    // the first value above the second in the position of a pair.  The
    // second value steps by 1 and wraps to its lowest value at the end of a
    // row, and the first value then steps by 1.  Linear in the pairs of the
    // share.
    template <DomainValue T, DomainValue U, auto Holds, std::size_t Index, std::size_t Parts>
    [[nodiscard]] static consteval PairProof<T, U> pairs_() noexcept {
        constexpr std::size_t share = domain_size_of<bits_of<T> + bits_of<U>> / Parts;
        constexpr std::size_t second_mask = domain_size_of<bits_of<U>> - 1;
        std::size_t const start = Index * share;
        T first = domain_value_at_<T>(start >> bits_of<U>);
        U second = domain_value_at_<U>(start & second_mask);
        for (std::size_t count = 1; count <= share; ++count) {
            if (!__builtin_constant_p(Holds(first, second))) {
                return PairProof<T, U>{DomainOutcome::gives_no_constant, first, second};
            }
            if (!Holds(first, second)) return PairProof<T, U>{DomainOutcome::gives_false, first, second};
            ++second;
            if (((start + count) & second_mask) == 0) ++first;
        }
        return PairProof<T, U>{DomainOutcome::holds, T{0}, U{0}};
    }

    // The first share that fails, or the first share when each one holds.
    // Each share is a variable template, so its walk is its own constant
    // evaluation.  Linear in the parts.
    template <class Proof, std::size_t Parts>
    [[nodiscard]] static consteval Proof first_failing_(Proof const (&shares)[Parts]) noexcept {
        for (Proof const& share : shares) {
            if (!share.holds()) return share;
        }
        return shares[0];
    }
};

template <DomainValue T, auto Holds, std::size_t Index, std::size_t Parts>
inline constexpr ValueProof<T> value_share_ = DomainWalk::values_<T, Holds, Index, Parts>();

template <DomainValue T, DomainValue U, auto Holds, std::size_t Index, std::size_t Parts>
inline constexpr PairProof<T, U> pair_share_ = DomainWalk::pairs_<T, U, Holds, Index, Parts>();

template <DomainValue T, auto Holds, std::size_t Parts, std::size_t... Index>
[[nodiscard]] consteval ValueProof<T> prove_values_(std::index_sequence<Index...> /*shares*/) noexcept {
    ValueProof<T> const shares[] = {value_share_<T, Holds, Index, Parts>...};
    return DomainWalk::first_failing_(shares);
}

template <DomainValue T, DomainValue U, auto Holds, std::size_t Parts, std::size_t... Index>
[[nodiscard]] consteval PairProof<T, U> prove_pairs_(std::index_sequence<Index...> /*shares*/) noexcept {
    PairProof<T, U> const shares[] = {pair_share_<T, U, Holds, Index, Parts>...};
    return DomainWalk::first_failing_(shares);
}

}  // namespace detail

// The proof that Holds(v) is true for each value v of T, in Parts constant
// evaluations of equal shares (the parts).  Linear in the values of T.
template <DomainValue T, auto Holds, std::size_t Parts = 1>
    requires DomainPredicate<decltype(Holds), T> && DomainParts<Parts, domain_size_of<bits_of<T>>>
[[nodiscard]] consteval ValueProof<T> for_each_value() noexcept {
    return detail::prove_values_<T, Holds, Parts>(std::make_index_sequence<Parts>{});
}

// The proof that Holds(a, b) is true for each value a of T and each value b
// of U, in Parts constant evaluations of equal shares (the parts).  Linear
// in the pairs.
template <DomainValue T, DomainValue U, auto Holds, std::size_t Parts = 1>
    requires(sizeof(T) + sizeof(U) <= 2)
         && DomainPredicate<decltype(Holds), T, U> && DomainParts<Parts, domain_size_of<bits_of<T> + bits_of<U>>>
[[nodiscard]] consteval PairProof<T, U> for_each_pair() noexcept {
    return detail::prove_pairs_<T, U, Holds, Parts>(std::make_index_sequence<Parts>{});
}

}  // namespace foundation::core
