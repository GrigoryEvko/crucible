// The compile-time checks of foundation/core/Domain.h.

#include <foundation/core/Domain.h>

#include <cstddef>
#include <cstdint>

namespace foundation::core::detail::domain_checks {

// True when the report holds the characters of text, and size() gives
// their count.
[[nodiscard]] consteval bool reads(DomainReport const& report, TextView text) noexcept {
    return report == text && report.size() == text.size();
}

// The gate of a domain: an Integer of at most 16 bits, and a pair of two
// 8-bit types.
static_assert(DomainValue<std::uint8_t> && DomainValue<std::int8_t> && DomainValue<std::uint16_t>);
static_assert(DomainValue<std::int16_t> && !DomainValue<std::uint32_t> && !DomainValue<std::int64_t>);
static_assert(!DomainValue<bool> && !DomainValue<char> && !DomainValue<char16_t> && !DomainValue<float>);

inline constexpr auto each_byte_holds = [](std::uint8_t, std::uint8_t) noexcept { return true; };
template <class T, class U>
constexpr bool pairs_of = requires { for_each_pair<T, U, each_byte_holds>(); };
static_assert(pairs_of<std::uint8_t, std::uint8_t> && pairs_of<std::int8_t, std::uint8_t>);
static_assert(!pairs_of<std::uint8_t, std::uint16_t> && !pairs_of<std::uint16_t, std::uint8_t>);

// The parts: a power of two, at least 1, and at most the count of the
// inputs.
static_assert(DomainParts<1, 256> && DomainParts<4, 256> && DomainParts<256, 256>);
static_assert(!DomainParts<0, 256> && !DomainParts<3, 256> && !DomainParts<512, 256>);

// The predicate gives a bool and throws nothing.
inline constexpr auto gives_int = [](std::uint8_t value) noexcept { return int{value}; };
inline constexpr auto can_throw = [](std::uint8_t value) { return value != 0; };
inline constexpr auto takes_two = [](std::uint8_t, std::uint8_t) noexcept { return true; };
static_assert(!DomainPredicate<decltype(gives_int), std::uint8_t>);
static_assert(!DomainPredicate<decltype(can_throw), std::uint8_t>);
static_assert(!DomainPredicate<decltype(takes_two), std::uint8_t>);
static_assert(DomainPredicate<decltype(takes_two), std::uint8_t, std::uint8_t>);

// A predicate that holds for each value gives a proof that holds, with no
// first failure.
inline constexpr auto each_byte_is_small = [](std::uint8_t value) noexcept {
    return static_cast<unsigned>(value) + 1U <= 256U;
};
constexpr auto each_byte = for_each_value<std::uint8_t, each_byte_is_small>();
static_assert(each_byte.holds() && each_byte.outcome() == DomainOutcome::holds);
static_assert(each_byte.first_failure().is_none());
static_assert(reads(each_byte.report(), "for_each_value: the predicate gives true for each input"));

// The walk reaches the two ends of each domain: a predicate that is false
// only at the lowest or only at the highest value fails there.
template <class T, T Refused>
inline constexpr auto refuses = [](T value) noexcept { return value != Refused; };

template <class T, T Refused, std::size_t Parts = 1>
[[nodiscard]] consteval bool fails_only_at() noexcept {
    ValueProof<T> const proof = for_each_value<T, refuses<T, Refused>, Parts>();
    return proof.outcome() == DomainOutcome::gives_false && proof.first_failure() == Option<T>::some(Refused);
}

static_assert(fails_only_at<std::uint8_t, 0>() && fails_only_at<std::uint8_t, 255>());
static_assert(fails_only_at<std::int8_t, -128>() && fails_only_at<std::int8_t, 127>());
static_assert(fails_only_at<std::int8_t, 0>() && fails_only_at<std::int8_t, -1>());
static_assert(fails_only_at<std::uint16_t, 65535>() && fails_only_at<std::int16_t, -32768, 2>());

// The parts give the result of one part, also when the failure is in the
// last share or on the edge of two shares.
static_assert(fails_only_at<std::uint8_t, 255, 4>() && fails_only_at<std::uint8_t, 64, 4>());
static_assert(fails_only_at<std::uint8_t, 63, 4>() && fails_only_at<std::int8_t, -128, 256>());
static_assert(fails_only_at<std::int8_t, 127, 8>() && fails_only_at<std::int8_t, -1, 2>());

// The first failure is the lowest value that fails, in the order of the
// values, also over two shares.
inline constexpr auto refuses_two = [](std::int8_t value) noexcept { return value != 5 && value != -3; };
static_assert(for_each_value<std::int8_t, refuses_two>().first_failure() == Option<std::int8_t>::some(std::int8_t{-3}));
static_assert(for_each_value<std::int8_t, refuses_two, 2>().first_failure()
              == Option<std::int8_t>::some(std::int8_t{-3}));

// The report names the value.
constexpr auto each_word = for_each_value<std::uint16_t, refuses<std::uint16_t, 4242>, 2>();
static_assert(reads(each_word.report(), "for_each_value: the predicate gives false at the value 4242"));
constexpr auto each_signed_byte = for_each_value<std::int8_t, refuses<std::int8_t, -128>>();
static_assert(reads(each_signed_byte.report(), "for_each_value: the predicate gives false at the value -128"));

// A call that is no constant expression, a shift by the width at one
// value, is a failure of its own kind at that value.
inline constexpr auto shifts_by_width_at_200 = [](std::uint8_t value) noexcept {
    int const count = value == 200 ? 32 : 1;
    return (1U << count) != 0U;
};
constexpr auto each_shift = for_each_value<std::uint8_t, shifts_by_width_at_200>();
static_assert(each_shift.outcome() == DomainOutcome::gives_no_constant);
static_assert(each_shift.first_failure() == Option<std::uint8_t>::some(std::uint8_t{200}));
static_assert(reads(each_shift.report(),
                    "for_each_value: the predicate gives no constant at the value 200: an undefined operation, a "
                    "call of a function that is not constexpr, or a part that passed -fconstexpr-ops-limit (give "
                    "more parts)"));

// A pair: the order of the first value, then of the second value.
inline constexpr auto refuses_pairs = [](std::int8_t first, std::uint8_t second) noexcept {
    return !((first == 3 && second == 5) || (first == 3 && second == 2) || (first == 4 && second == 0));
};
using SignedByteAndByte = Record<std::int8_t, std::uint8_t>;
constexpr auto each_pair = for_each_pair<std::int8_t, std::uint8_t, refuses_pairs>();
static_assert(each_pair.outcome() == DomainOutcome::gives_false);
static_assert(each_pair.first_failure() == Option<SignedByteAndByte>::some(SignedByteAndByte{3, 2}));
static_assert(reads(each_pair.report(), "for_each_pair: the predicate gives false at the pair (3, 2)"));
static_assert(for_each_pair<std::int8_t, std::uint8_t, refuses_pairs, 16>().first_failure()
              == Option<SignedByteAndByte>::some(SignedByteAndByte{3, 2}));

// The walk of a pair reaches the last pair, and it gives no failure before
// it.
inline constexpr auto refuses_highest_pair = [](std::int8_t first, std::int8_t second) noexcept {
    return first != 127 || second != 127;
};
constexpr auto each_signed_pair = for_each_pair<std::int8_t, std::int8_t, refuses_highest_pair, 4>();
static_assert(reads(each_signed_pair.report(), "for_each_pair: the predicate gives false at the pair (127, 127)"));

}  // namespace foundation::core::detail::domain_checks
