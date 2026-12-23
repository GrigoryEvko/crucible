// The compile-time checks of foundation/algebra/lattices/QttSemiring.h.

#include <foundation/algebra/lattices/QttSemiring.h>

#include <foundation/core/Array.h>

#include <cstdint>
#include <type_traits>

namespace foundation::algebra::lattices {

namespace detail::qtt_self_test {

// ── The laws at each interval ────────────────────────────────────────
//
// The ends below give each interval that they can form: the small counts,
// the counts whose product or sum crosses the largest count, and no bound.
// The walk goes over each triple of these intervals.  Complexity: cubic in
// the intervals.
using ::foundation::core::FixedArray;
using Count = QttGrade::Count;
inline constexpr FixedArray<Count, 6> low_ends{0, 1, 2, 3, 0x10000U, QttGrade::largest_count};
inline constexpr FixedArray<Count, 7> high_ends{0, 1, 2, 3, 0x10000U, QttGrade::largest_count, QttGrade::unbounded};

template <class Law>
[[nodiscard]] consteval bool holds_at_each_triple(Law law) {
    for (QttGrade::Count a_low : low_ends) {
        for (QttGrade::Count a_high : high_ends) {
            if (a_high < a_low) continue;
            QttGrade const a{a_low, a_high};
            for (QttGrade::Count b_low : low_ends) {
                for (QttGrade::Count b_high : high_ends) {
                    if (b_high < b_low) continue;
                    QttGrade const b{b_low, b_high};
                    for (QttGrade::Count c_low : low_ends) {
                        for (QttGrade::Count c_high : high_ends) {
                            if (c_high < c_low) continue;
                            if (!law(a, b, QttGrade{c_low, c_high})) return false;
                        }
                    }
                }
            }
        }
    }
    return true;
}

static_assert(Semiring<QttSemiring>);
static_assert(!LatticeShape<QttSemiring>, "two intervals with no count in common have no meet");

static_assert(holds_at_each_triple([](QttGrade a, QttGrade b, QttGrade c) consteval {
                  return verify_semiring_axioms_at<QttSemiring>(a, b, c);
              }),
              "the semiring axioms must hold at each triple of intervals");

// The join-semilattice laws: leq is a partial order, and join is the least
// upper bound under it.
static_assert(holds_at_each_triple([](QttGrade a, QttGrade b, QttGrade c) consteval {
    QttGrade const upper = QttSemiring::join(a, b);
    bool const is_order = QttSemiring::leq(a, a) && (!QttSemiring::leq(a, b) || !QttSemiring::leq(b, a) || a == b)
                       && (!QttSemiring::leq(a, b) || !QttSemiring::leq(b, c) || QttSemiring::leq(a, c));
    bool const is_least_upper = upper == QttSemiring::join(b, a) && QttSemiring::leq(a, upper)
                             && QttSemiring::leq(b, upper)
                             && (!QttSemiring::leq(a, c) || !QttSemiring::leq(b, c) || QttSemiring::leq(upper, c));
    return is_order && is_least_upper;
}));

// The sum and the product keep the order, and both distribute over the join.
// So a check of a branch and a check of its two arms give one answer.
static_assert(holds_at_each_triple([](QttGrade a, QttGrade b, QttGrade c) consteval {
    return !QttSemiring::leq(a, b)
        || (QttSemiring::leq(QttSemiring::add(a, c), QttSemiring::add(b, c))
            && QttSemiring::leq(QttSemiring::mul(a, c), QttSemiring::mul(b, c)));
}));
static_assert(holds_at_each_triple([](QttGrade a, QttGrade b, QttGrade c) consteval {
    QttGrade const either = QttSemiring::join(b, c);
    return QttSemiring::add(a, either) == QttSemiring::join(QttSemiring::add(a, b), QttSemiring::add(a, c))
        && QttSemiring::mul(a, either) == QttSemiring::join(QttSemiring::mul(a, b), QttSemiring::mul(a, c));
}));

// ── The four grades 0, 1, ≤1 and ω ───────────────────────────────────
//
// The table of the theory over the four grades with a name.  A sum of the
// four rounds up to the least of the four that holds it, because a sum such
// as 1 + 1 is [2, 2], which is none of the four.  The order, the join, the
// product and the rounded sum agree with the table on each pair.
enum class FourGrades : std::uint8_t {
    zero,
    one,
    at_most_one,
    omega
};
inline constexpr FixedArray<FourGrades, 4> four{FourGrades::zero, FourGrades::one, FourGrades::at_most_one,
                                                FourGrades::omega};

[[nodiscard]] consteval QttGrade interval_of(FourGrades grade) noexcept {
    switch (grade) {
        case FourGrades::zero:
            return QttGrade::Zero;
        case FourGrades::one:
            return QttGrade::One;
        case FourGrades::at_most_one:
            return QttGrade::AtMostOne;
        case FourGrades::omega:
        default:
            return QttGrade::Omega;
    }
}

[[nodiscard]] consteval bool table_leq(FourGrades a, FourGrades b) noexcept {
    if (a == b || b == FourGrades::omega) return true;
    return b == FourGrades::at_most_one && (a == FourGrades::zero || a == FourGrades::one);
}

[[nodiscard]] consteval FourGrades table_join(FourGrades a, FourGrades b) noexcept {
    if (table_leq(a, b)) return b;
    if (table_leq(b, a)) return a;
    return FourGrades::at_most_one;
}

[[nodiscard]] consteval FourGrades table_add(FourGrades a, FourGrades b) noexcept {
    if (a == FourGrades::zero) return b;
    if (b == FourGrades::zero) return a;
    return FourGrades::omega;
}

[[nodiscard]] consteval FourGrades table_mul(FourGrades a, FourGrades b) noexcept {
    if (a == FourGrades::zero || b == FourGrades::zero) return FourGrades::zero;
    if (a == FourGrades::one) return b;
    if (b == FourGrades::one) return a;
    if (a == FourGrades::at_most_one && b == FourGrades::at_most_one) return FourGrades::at_most_one;
    return FourGrades::omega;
}

// The least of the four grades whose interval holds the interval given.
[[nodiscard]] consteval FourGrades rounded_up(QttGrade uses) noexcept {
    for (FourGrades grade : four) {
        if (QttSemiring::leq(uses, interval_of(grade))) return grade;
    }
    return FourGrades::omega;
}

[[nodiscard]] consteval bool each_pair_agrees_with_the_table() noexcept {
    for (FourGrades a : four) {
        for (FourGrades b : four) {
            QttGrade const left = interval_of(a);
            QttGrade const right = interval_of(b);
            if (QttSemiring::leq(left, right) != table_leq(a, b)) return false;
            if (QttSemiring::join(left, right) != interval_of(table_join(a, b))) return false;
            if (QttSemiring::mul(left, right) != interval_of(table_mul(a, b))) return false;
            if (rounded_up(QttSemiring::add(left, right)) != table_add(a, b)) return false;
        }
    }
    return true;
}
static_assert(each_pair_agrees_with_the_table());

// 0 and 1 are incomparable, so they have no meet: a value used exactly one
// time does not stand where a value must not be used, and the reverse.
static_assert(!QttSemiring::leq(QttGrade::Zero, QttGrade::One) && !QttSemiring::leq(QttGrade::One, QttGrade::Zero),
              "the erased grade and the linear grade must be incomparable");
static_assert(QttSemiring::join(QttGrade::Zero, QttGrade::One) == QttGrade::AtMostOne);

static_assert(QttSemiring::add(QttGrade::One, QttGrade::One) == QttGrade::exactly(2),
              "two uses at the grade 1 are two uses, so the sum is not linear");
static_assert(!QttSemiring::leq(QttGrade::exactly(2), QttGrade::AtMostOne));
static_assert(QttSemiring::mul(QttGrade::AtMostOne, QttGrade::AtMostOne) == QttGrade::AtMostOne,
              "an affine use of an affine value stays affine");
static_assert(QttSemiring::join(QttGrade::One, QttGrade::One) == QttGrade::One,
              "a join is idempotent, unlike a sum of two uses");

// ── The counted grades ───────────────────────────────────────────────
static_assert(QttSemiring::mul(QttGrade::exactly(2), QttGrade::exactly(3)) == QttGrade::exactly(6));
static_assert(QttSemiring::mul(QttGrade::Zero, QttGrade::Omega) == QttGrade::Zero);
static_assert(QttGrade::at_most(1) == QttGrade::AtMostOne && QttGrade::at_least(0) == QttGrade::Omega);

// A result that does not fit becomes wider and never false: the low end stays
// a true lower bound, and the high end has no bound.
static_assert(QttSemiring::add(QttGrade::exactly(QttGrade::largest_count), QttGrade::One)
              == QttGrade::at_least(QttGrade::largest_count));
static_assert(QttSemiring::mul(QttGrade::exactly(0x10000U), QttGrade::exactly(0x10000U))
              == QttGrade::at_least(QttGrade::largest_count));

// A grade is a template argument, and equal intervals are one argument.
template <QttGrade Grade>
struct Holder {};
static_assert(std::is_same_v<Holder<QttGrade::One>, Holder<QttGrade::exactly(1)>>);
static_assert(!std::is_same_v<Holder<QttGrade::exactly(3)>, Holder<QttGrade::Omega>>);
static_assert(!std::is_aggregate_v<QttGrade> && !std::is_convertible_v<QttGrade::Count, QttGrade>,
              "each grade goes through the check of its constructor, and no plain count is a grade");

static_assert(claim_orientation_t<QttSemiring>::value == ClaimOrientation::stronger_is_higher);
static_assert(QttSemiring::At<QttGrade::One>::name() == "QttSemiring::At<1>");
static_assert(QttSemiring::At<QttGrade::Omega>::name() == "QttSemiring::At<\xCF\x89>");
static_assert(QttSemiring::At<QttGrade::AtMostOne>::name()
              == "QttSemiring::At<\xE2\x89\xA4"
                 "1>");
static_assert(QttSemiring::At<QttGrade::exactly(12)>::name() == "QttSemiring::At<12>");
static_assert(QttSemiring::At<QttGrade::Zero>::name() == "QttSemiring::At<0>");
static_assert(QttSemiring::At<QttGrade::at_least(2)>::name()
              == "QttSemiring::At<\xE2\x89\xA5"
                 "2>");
static_assert(QttSemiring::At<QttGrade{2, 5}>::name() == "QttSemiring::At<2..5>");
static_assert(QttSemiring::At<QttGrade{4294967293U, 4294967294U}>::name() == "QttSemiring::At<4294967293..4294967294>",
              "the longest name of a grade must fit its text");

static_assert(qtt::Erased::grade == QttGrade::Zero);
static_assert(qtt::LinearGrade::grade == QttGrade::One);
static_assert(qtt::AffineGrade::grade == QttGrade::AtMostOne);
static_assert(qtt::Unrestricted::grade == QttGrade::Omega);

// The payloads of a linear value.  The runtime smoke test in
// test/foundation/test_lattices_core.cpp builds one.
struct OneByteValue {
    char c{0};
};
struct EightByteValue {
    unsigned long long v{0};
};

CRUCIBLE_GRADED_LAYOUT_INVARIANT(LinearGraded, OneByteValue);
CRUCIBLE_GRADED_LAYOUT_INVARIANT(LinearGraded, EightByteValue);

}  // namespace detail::qtt_self_test

}  // namespace foundation::algebra::lattices
