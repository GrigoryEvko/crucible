#pragma once

// The grade of a value: how many times code can use it, as an interval of
// use counts.
//
// A grade is an interval [low, high] over the natural numbers, and high can
// be ω, which stands for no bound.  Code that holds a value of the grade
// uses it at least low times and at most high times.  The grades with a name:
//
//   Zero       [0, 0]   the erased value that no run time reads
//   One        [1, 1]   the linear value, used exactly one time
//   AtMostOne  [0, 1]   the affine value, used one time or never
//   Omega      [0, ω]   the unrestricted value
//   exactly(n) [n, n]   the value used n times, such as n parts of a split
//
// This is the linear quantitative type theory of Atkey (LICS 2018), over the
// intervals of Granule (Orchard, Liepelt and Eades, ICFP 2019).
//
// One carrier, two independent structures.  The order is the inclusion of
// the intervals: 0 ⊑ ≤1, 1 ⊑ ≤1 and ≤1 ⊑ ω, and 0 and 1 are incomparable.
// So a value used exactly one time never stands where a value must not be
// used, and the reverse.  Two intervals with no count in common have no
// lower bound, so the order has a join and no meet: the carrier is a
// join-semilattice with leq and join only, and it is not a lattice.
//
// The semiring gives add and mul.  add sums the two ends and mul multiplies
// them, so 1 + 1 is [2, 2], while join(1, 1) stays 1: two uses lose
// linearity, and a join is idempotent.  Reaching for join where add belongs
// silently keeps a value linear that is no longer linear.
//
// Each end is a 32-bit count.  A high end that does not fit is ω.  A low end
// that does not fit is the largest finite count, which is a true lower bound
// of the result.  So a result can only become wider, and the laws of the
// semiring hold for each interval, also at the largest counts.
//
// The two counts of a grade are its identity.  A grade is a template
// argument, and a key of the federation (fixy/FederatedNumbers.h) reads the
// number of the class QttGrade and the two counts.
//
// At<Grade> pins a grade in the type and carries no runtime state, so
// its ops are all trivially identity: a one-element lattice has nothing
// to compare.
//
// The grade names are the symbols of the theory, 0, 1, ≤1 and ω, not the
// names of the constants.  Because of this, make_qtt_at_text builds the text,
// where every other lattice reads its names by reflection.

#include <foundation/Platform.h>
#include <foundation/algebra/ClaimOrientation.h>
#include <foundation/algebra/Graded.h>
#include <foundation/algebra/Lattice.h>
#include <foundation/algebra/lattices/ChainLattice.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Text.h>

#include <cstdint>

namespace foundation::algebra::lattices {

// The interval of the use counts of a value.  The class is structural, so a
// grade is a template argument, and its two counts are public for that
// reason.  The constructor refuses a low end above the high end and a low end
// with no bound: a template argument with such an interval does not compile.
// The counts are const, so no code changes a grade after that check.
class QttGrade final {
public:
    using Count = std::uint32_t;

    // The high end of an interval with no bound.  Each finite count is less.
    static constexpr Count unbounded = ~Count{0};
    static constexpr Count largest_count = unbounded - 1;

    Count const low;
    Count const high;

    static const QttGrade Zero;
    static const QttGrade One;
    static const QttGrade AtMostOne;
    static const QttGrade Omega;

    constexpr explicit QttGrade(Count least, Count most) noexcept : low{least}, high{most} {
        CRUCIBLE_PRE(least <= most && least <= largest_count);
    }

    // The grades of a counted value: used count times, at most that many
    // times, at least that many times.  Each count is finite.
    [[nodiscard]] static constexpr QttGrade exactly(Count count) noexcept { return QttGrade{count, count}; }
    [[nodiscard]] static constexpr QttGrade at_most(Count count) noexcept {
        CRUCIBLE_PRE(count <= largest_count);
        return QttGrade{0, count};
    }
    [[nodiscard]] static constexpr QttGrade at_least(Count count) noexcept { return QttGrade{count, unbounded}; }

    [[nodiscard]] friend constexpr bool operator==(QttGrade const&, QttGrade const&) noexcept = default;
};

inline constexpr QttGrade QttGrade::Zero{0, 0};
inline constexpr QttGrade QttGrade::One{1, 1};
inline constexpr QttGrade QttGrade::AtMostOne{0, 1};
inline constexpr QttGrade QttGrade::Omega{0, QttGrade::unbounded};

namespace detail {

// The text "QttSemiring::At<symbol>".  Its longest form has 39 characters: the
// symbol is then two counts of ten digits with two dots between them.
using QttAtText = ::foundation::core::FixedText<40>;

// A gate can read the name of a lattice, so the functions of the text are no
// templates: no unit can specialize what such a gate reads.
consteval void append_text(QttAtText& text, ::foundation::core::TextView part) noexcept {
    bool const is_held = text.append(part).is_ok();
    CRUCIBLE_FATAL_INVARIANT(is_held);
}

// Puts the decimal digits of the count after the text.
consteval void append_count(QttAtText& text, QttGrade::Count count) noexcept {
    if (count >= 10) append_count(text, count / 10);
    bool const is_held = text.append("0123456789"[count % 10]).is_ok();
    CRUCIBLE_FATAL_INVARIANT(is_held);
}

// The symbol is n for [n, n], ω for [0, ω], ≤n for [0, n], ≥n for [n, ω], and
// low..high for each other interval.
[[nodiscard]] consteval QttAtText make_qtt_at_text(QttGrade grade) noexcept {
    QttAtText text{"QttSemiring::At<"};
    if (grade == QttGrade::Omega) {
        append_text(text, "\xCF\x89");  // UTF-8 ω
    } else if (grade.low == grade.high) {
        append_count(text, grade.low);
    } else if (grade.low == 0) {
        append_text(text, "\xE2\x89\xA4");  // UTF-8 ≤
        append_count(text, grade.high);
    } else if (grade.high == QttGrade::unbounded) {
        append_text(text, "\xE2\x89\xA5");  // UTF-8 ≥
        append_count(text, grade.low);
    } else {
        append_count(text, grade.low);
        append_text(text, "..");
        append_count(text, grade.high);
    }
    append_text(text, ">");
    return text;
}

// The text of one grade in static storage.
template <QttGrade Grade>
inline constexpr QttAtText qtt_at_text = make_qtt_at_text(Grade);

}  // namespace detail

// A grade that permits more uses is the stronger claim: a move from one
// use to many can duplicate a linear value.
struct QttSemiring {
    using element_type = QttGrade;

    static constexpr ClaimOrientation claim_orientation = ClaimOrientation::stronger_is_higher;

    // a ⊑ b when each use count that a admits, b admits too.
    [[nodiscard]] static constexpr bool leq(element_type a, element_type b) noexcept {
        return b.low <= a.low && a.high <= b.high;
    }

    // The least interval that holds both.
    [[nodiscard]] static constexpr element_type join(element_type a, element_type b) noexcept {
        return QttGrade{a.low < b.low ? a.low : b.low, a.high < b.high ? b.high : a.high};
    }

    [[nodiscard]] static constexpr element_type zero() noexcept { return QttGrade::Zero; }
    [[nodiscard]] static constexpr element_type one() noexcept { return QttGrade::One; }

    // The sum of two usage counts: code that uses a value at a, and then at
    // b.  Two uses at 1 are two uses, and that is where linearity is lost.
    [[nodiscard]] static constexpr element_type add(element_type a, element_type b) noexcept {
        return QttGrade{finite_(sum_(a.low, b.low)), sum_(a.high, b.high)};
    }

    // Composition of usage counts under application: a function used at
    // grade r, applied to an argument at grade s, uses that argument at
    // grade r·s.  A product with a zero end is zero, also with ω.
    [[nodiscard]] static constexpr element_type mul(element_type a, element_type b) noexcept {
        return QttGrade{finite_(product_(a.low, b.low)), product_(a.high, b.high)};
    }

    // name() hides the reflected one of PinnedAt because the grade
    // names are symbols, not identifiers.
    template <QttGrade Grade>
    struct At : PinnedAt<QttSemiring, Grade> {
        static constexpr QttGrade grade = Grade;

        [[nodiscard]] static consteval ::foundation::core::TextView name() noexcept {
            return detail::qtt_at_text<Grade>.view();
        }
    };

private:
    using Count = QttGrade::Count;

    // The sum and the product of two ends, or unbounded for a result that
    // does not fit.  An unbounded end stays unbounded.
    [[nodiscard]] static constexpr Count sum_(Count a, Count b) noexcept {
        return a >= QttGrade::unbounded - b ? QttGrade::unbounded : a + b;
    }
    [[nodiscard]] static constexpr Count product_(Count a, Count b) noexcept {
        if (a == 0 || b == 0) return 0;
        return a > QttGrade::largest_count / b ? QttGrade::unbounded : a * b;
    }

    // A low end is finite, so a result that does not fit is the largest one.
    [[nodiscard]] static constexpr Count finite_(Count low) noexcept {
        return low < QttGrade::largest_count ? low : QttGrade::largest_count;
    }
};

// One name for each grade.  The grades for one use and for at most one
// use are named LinearGrade and AffineGrade, not Linear and Affine,
// because the wrappers built on top of them own the bare names.
namespace qtt {
using Erased = QttSemiring::At<QttGrade::Zero>;
using LinearGrade = QttSemiring::At<QttGrade::One>;
using AffineGrade = QttSemiring::At<QttGrade::AtMostOne>;
using Unrestricted = QttSemiring::At<QttGrade::Omega>;
}  // namespace qtt

namespace detail {

// The carrier of a linear value.  The check file of this header and
// test/foundation/test_lattices_core.cpp name it.
template <typename T>
using LinearGraded = Graded<ModalityKind::Absolute, qtt::LinearGrade, T>;

}  // namespace detail

}  // namespace foundation::algebra::lattices
