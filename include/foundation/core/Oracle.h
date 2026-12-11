#pragma once

// The kit of a test oracle.
//
//   OracleKind              the kind of a test oracle of the base, which
//                           gives the text of its report
//   OracleCell<T, Applies>  the state of an oracle: a T in a build with the
//                           test oracles, while Applies holds, and no byte in
//                           each other build
//   cell.write(body)        runs body on the state, only where the cell
//                           holds one
//   cell.require(holds, kind, site)
//                           ends the process through report_oracle when
//                           holds gives false for the state, only where the
//                           cell holds one
//   cell.admits(holds)      true when holds gives true for the state, and
//                           true where the cell holds no state
//   CRUCIBLE_ORACLE(kind, fact)
//                           the check of an oracle with no state, as a
//                           statement with a site of its own
//   CRUCIBLE_ORACLE_AT(kind, site, fact)
//                           the same check with the site of the caller
//   report_oracle(kind, site)
//                           the one report door of an oracle: it writes the
//                           text of the kind and the site, and it ends the
//                           process
//
// A test oracle checks at run time a fact that a type, a gate or a rule of the
// plugin proves at compile time.  A test reaches the oracle only through a
// region that the rules do not see, such as a probe.  So the oracle is a check
// of the test builds and not a guard of the product.  It exists only with
// has_test_oracles of foundation/Platform.h, which each build with a sanitizer
// sets.  A Release build holds no state and runs no check of an oracle, so the
// layout and the code of a type with an oracle are those of the type with none.
//
// An owner holds a cell as a member with [[no_unique_address]], so an empty
// cell takes no byte.  A check of a cell takes a function of the state and
// not a value, so a build with no oracle computes nothing for it.  The check
// takes the function by value: a closure that a reference binds is an object
// on the stack, and a build with AddressSanitizer gives that object a frame
// with redzones at each check.
//
// A check of an oracle with no state is a statement and not a function, so
// no closure exists.  The fact is an expression that the statement evaluates
// only in a build with the test oracles.
//
// A check of a cell and CRUCIBLE_ORACLE_AT take their site as a constant of
// static storage, such as `static constexpr Site here{};` in the body of the
// door of the owner.  A constant evaluation of the door builds each Site of a
// call again, also a default argument, and the constructor of Site walks its
// two names.  So a check with a Site of its call would cost that walk at each
// read, and a loop of reads in a constant evaluation would cross the limit of
// its operations.  Such a check refuses a Site of its call at compile time.
// CRUCIBLE_ORACLE builds its Site only on the path of a false fact.
//
// admits is the query of an owner that answers as a build with no oracle
// does: a cell with no state refuses no use, so it gives true.  So a Release
// build folds each test of admits to true.

#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/core/Fatal.h>

#include <cstdint>

namespace foundation::core {

// The kind of a test oracle of the base.  The report of each kind states the
// fact that its oracle found false.
enum class OracleKind : std::uint8_t {
    // A Result or a OneOf ended with a linear alternative that no consumer
    // took (foundation/core/Choice.h).
    owed_alternative_end = 0,
    // The tag of a sum names no alternative (foundation/core/Choice.h).
    forged_tag = 1,
    // A body of update wrote the element that the door then puts back
    // (foundation/core/Array.h and foundation/core/List.h).
    lost_update = 2,
    // A Linear, an Affine or a parked end of a channel was consumed a second
    // time (fixy/Qtt.h and fixy/concurrent/ParkedChannel.h).
    consumed_twice = 3,
    // A Linear or an Affine was read after its consume (fixy/Qtt.h).
    read_after_consume = 4,
    // An Affine was written after its consume (fixy/Qtt.h).
    written_after_consume = 5,
    // A Linear or a parked end of a channel ended, or took an assignment, with
    // its obligation open (fixy/Qtt.h and fixy/concurrent/ParkedChannel.h).
    open_obligation = 6,
    // A door used a parked end of a channel after a door consumed it
    // (fixy/concurrent/ParkedChannel.h).
    parked_end_used_after_consume = 7,
    // A door does not hold a fact that its own writes state, such as a member
    // that the door wrote a line before.  Each postcondition of this class in
    // a door of the product takes this kind.
    restated_write = 8,
    // Two runs of two brands share a byte, so the alias proof of the brands
    // is false (the alias proof of foundation/core/Frame.h).  A door of a
    // kernel that trusts two brands checks it.
    aliased_brands = 9,
};

namespace detail {

// The text of the report of an oracle of a kind.
[[nodiscard]] constexpr char const* oracle_text_(OracleKind kind) noexcept {
    switch (kind) {
        case OracleKind::owed_alternative_end:
            return "a Result or a OneOf ended with a linear alternative that no consumer took: give it to expect, "
                   "the rvalue match or a combinator";
        case OracleKind::forged_tag:
            return "a sum of the Choice family: the tag names no alternative, so a copy of bytes made this sum";
        case OracleKind::lost_update:
            return "a body of update wrote the element that the door then puts back, so that write is lost: change "
                   "the element only through the argument of the body";
        case OracleKind::consumed_twice:
            return "a Linear, an Affine or a parked end of a channel was consumed twice";
        case OracleKind::read_after_consume:
            return "a Linear or an Affine was read after its consume";
        case OracleKind::written_after_consume:
            return "an Affine was written after its consume";
        case OracleKind::open_obligation:
            return "a Linear or a parked end of a channel ended, or took an assignment, while its obligation was open";
        case OracleKind::parked_end_used_after_consume:
            return "a door used a parked end of a channel after a door consumed it";
        case OracleKind::restated_write:
            return "a door did not hold a fact that its own writes state: a write went to another place, or a later "
                   "write changed it";
        case OracleKind::aliased_brands:
            return "two runs of two brands share a byte, so the alias proof of the brands is false: an owner of a "
                   "frame door shares its storage between two frames";
        default:
            return "a test oracle of a kind with no text";
    }
}

}  // namespace detail

// The report door of an oracle: it writes `foundation: fatal:`, the text of
// the kind and the site, and it ends the process.
[[noreturn]] CRUCIBLE_COLD inline void report_oracle(OracleKind kind, Site site = Site{}) noexcept {
    detail::report_fatal_(detail::oracle_text_(kind), detail::site_file_(site), detail::site_line_(site),
                          detail::site_function_(site));
}

namespace detail {

// The fact of a check of an oracle with no state.  It is a bool, so a fact
// of another type, such as a count, an Option or a pointer, does not pass as
// a test of zero.
[[nodiscard]] CRUCIBLE_INLINE constexpr bool oracle_fact_(bool fact) noexcept { return fact; }
template <class Fact>
void oracle_fact_(Fact const&) =
    delete("the fact of an oracle is an expression of the type bool: write the compare, such as count() == 0u");

// The site of a check of an oracle with the site of its caller.
[[nodiscard]] CRUCIBLE_INLINE constexpr Site const& oracle_site_(Site const& site) noexcept { return site; }
Site const& oracle_site_(Site&&) = delete(
    "a check of an oracle takes no Site that its call builds, because a constant evaluation builds that Site at "
    "each call: give a static constexpr Site of the caller");

}  // namespace detail

// The check of an oracle with no state.  The statement evaluates the fact
// only in a build with the test oracles, and a false fact ends the process
// through report_oracle with the kind and the site of the statement.  So
// the fact must have no side effect: a build with no oracle does not run it.
// The fact is an expression in place and no closure, so the check keeps no
// object on the stack.  The statement declares no name, so the scope of its
// caller gets no name of the base.  The site is the place of the statement.
// The statement builds it only on the path of a false fact, which ends the
// process, so a constant evaluation of a true fact builds no Site and walks no
// name of a Site.
#define CRUCIBLE_ORACLE(kind, ...)                                                     \
    do {                                                                               \
        if constexpr (::foundation::has_test_oracles) {                                \
            if (!::foundation::core::detail::oracle_fact_(__VA_ARGS__)) [[unlikely]] { \
                ::foundation::core::report_oracle(kind, ::foundation::core::Site{});   \
            }                                                                          \
        }                                                                              \
    } while (false)

// The same check with the site of the caller, for a door that reports the
// site of its own caller.  The site is a constant of static storage, and the
// statement refuses a Site that its call builds.  The fact must have no side
// effect, as for CRUCIBLE_ORACLE.
#define CRUCIBLE_ORACLE_AT(kind, site, ...)                                                              \
    do {                                                                                                 \
        if constexpr (::foundation::has_test_oracles) {                                                  \
            if (!::foundation::core::detail::oracle_fact_(__VA_ARGS__)) [[unlikely]] {                   \
                ::foundation::core::report_oracle(kind, ::foundation::core::detail::oracle_site_(site)); \
            }                                                                                            \
        }                                                                                                \
    } while (false)

namespace detail {

// The state of an oracle in a build that holds it.
template <class T, bool IsChecked>
class OracleCellOf final {
    T state_;

public:
    static constexpr bool is_checked = true;

    constexpr explicit OracleCellOf(T const& state) noexcept : state_(state) {}

    // Runs body on the state.
    template <class Body>
    constexpr void write(Body&& body) noexcept {
        ::foundation::linear::call_lent(static_cast<Body&&>(body), state_);
    }

    // Ends the process when holds gives false for the state.  The site is a
    // constant of static storage of the caller.
    template <class Holds>
    constexpr void require(Holds holds, OracleKind kind, Site const& site) const noexcept {
        if (!::foundation::linear::call_lent(holds, state_)) [[unlikely]] {
            report_oracle(kind, site);
        }
    }
    template <class Holds>
    void require(Holds&&, OracleKind, Site&&) const = delete(
        "a check of an oracle takes no Site that its call builds, because a constant evaluation builds that Site at "
        "each call: give a static constexpr Site of the caller");

    // True when holds gives true for the state.
    template <class Holds>
    [[nodiscard]] constexpr bool admits(Holds holds) const noexcept {
        return ::foundation::linear::call_lent(holds, state_);
    }
};

// The state of an oracle in each other build: no byte, and no check.
template <class T>
class OracleCellOf<T, false> final {
public:
    static constexpr bool is_checked = false;

    constexpr explicit OracleCellOf(T const& /*state*/) noexcept {}

    template <class Body>
    constexpr void write(Body&& /*body*/) noexcept {}

    template <class Holds>
    constexpr void require(Holds /*holds*/, OracleKind /*kind*/, Site const& /*site*/) const noexcept {}
    template <class Holds>
    void require(Holds&&, OracleKind, Site&&) const = delete(
        "a check of an oracle takes no Site that its call builds, because a constant evaluation builds that Site at "
        "each call: give a static constexpr Site of the caller");

    // True: a cell with no state refuses no use.
    template <class Holds>
    [[nodiscard]] constexpr bool admits(Holds /*holds*/) const noexcept {
        return true;
    }
};

}  // namespace detail

// The state of a test oracle (the kit of a test oracle).
template <class T, bool Applies = true>
using OracleCell = detail::OracleCellOf<T, ::foundation::has_test_oracles && Applies>;

}  // namespace foundation::core
