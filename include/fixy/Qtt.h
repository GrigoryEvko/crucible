#pragma once

// Move-only wrapper over one QTT usage grade.  Linear<T> enforces
// "consumed exactly once" and Affine<T> enforces "consumed at most
// once"; the two are Qtt<Grade, T> at the grades One and AtMostOne.  The
// erased grade Zero names a value that no run time reads, so no wrapper
// holds a value at it.
//
// Wrap every resource-carrying type in Linear: a file handle, an mmap
// region, an arena-owned object with drop semantics, a channel
// endpoint.
//
// An Affine value is consumed once or never.  Letting it go out of
// scope unconsumed is a first-class outcome, not an error.  Use it
// where the value is a resource that must not be duplicated but whose
// owner is free to abandon it: a speculative result the primary path
// obviates, a prefetch that is never observed, a branch that gets
// pruned.
//
// The grade is a static property of the wrapper and is not derived
// from the bytes of T, so swap cannot violate it.  A mutable reference
// to the value lets a caller move the value out with no consume, so a
// Linear gives none (the mutable door).
//
// The deleted copy and the rvalue-qualified consume are half the
// linearity guarantee, and only half.  They make a copy unspellable and
// make a second consume of the same lvalue require an explicit
// std::move, which is the at-most-once discipline.  That is Affine.
// Exactly-once needs two facts no signature carries: a second consume
// through std::move must be refused, and a value that reaches the end
// of its scope with the obligation still open must be reported.  Both
// read one bit of state per wrapper.
//
// The bit is not keyed on NDEBUG.  A member keyed on NDEBUG changes
// sizeof(Linear<T>), the release preset builds the library with NDEBUG
// and builds the tests without it, and the two then disagree about the
// layout with nothing to say so.  The bit has its own key, and the
// disagreement is loud.
//
//   - CRUCIBLE_QTT_TRACK_CONSUME is the key.  The build system sets it on
//     each target of a build with a sanitizer (the test builds: the presets
//     default, tsan and ubsan-strict), and on no target of a Release build.
//     So a library and the tests that link it cannot differ inside one
//     build.  The tracker is a test oracle of the rule must-consume of the
//     quarantine plugin, which refuses a drop at compile time.
//   - CRUCIBLE_QTT_ABI puts [[gnu::abi_tag]] on the class while the
//     bit is on, so a Qtt that crosses a translation-unit boundary
//     between a tracked build and an untracked one is an undefined
//     reference rather than a silent layout mismatch.  Measured on GCC
//     16.2.1: two objects compiled with the key at different settings
//     fail to link, naming the tagged type, and two compiled with it at
//     the same setting link.
//
// With the bit off, sizeof(Linear<T>) == sizeof(T), the move is trivial
// and the destructor is trivial, because the state lives in a base that
// is empty and collapses.  The move assignment is user-provided in each
// build, so the wrapper is not trivially copyable: std::bit_cast builds no
// wrapper from bytes, and an Option of a wrapper takes the owning form.
//
// Consume state
//     With the bit on, a T that declares a niche (niche<T> of
//     foundation/core/Choice.h) holds the state in its own bytes: a consumed
//     wrapper holds the empty value of the niche, which no valid T holds.
//     So Linear<T> keeps the size of T, and the move and the destructor of
//     the wrapper are user-provided.  Each other T gets one bool beside it in
//     the base tracker.
//
// Marks of a grade
//     Both wrappers carry the annotation linear of foundation/Linear.h, so
//     the rule must-consume refuses a second use of each: a second consume, a
//     read after the consume, and a move out of a borrow, a member or a
//     closure.  The high end of both intervals is 1.  The low end tells the
//     two apart:
//       Linear<T>  owes its use, so it carries owes_consume.  It marks no end
//                  of its own, and the generic door ::foundation::linear::drop
//                  and end_unrun_body refuse it at compile time: an end there
//                  destroys a live wrapper, which the tracker reports, and a
//                  build with no tracker drops the value with no report.
//       Affine<T>  owes no use, so it carries scope_end_door: the end of its
//                  scope is a door.
//     The friend drop() is the drop door of both.
//
// What the bit reads, once it is on:
//
//   - A second consume, through std::move or through a source the move
//     already emptied.
//   - A read or a write through a wrapper that has been consumed.
//   - A Linear reaching the end of its scope with the obligation open.
//   - Move assignment over a live Linear.  `a = std::move(b)` releases
//     whatever `a` held through T's own move assignment, and that is a
//     discharge by neither consume nor drop.  It is the scope end
//     reached one line earlier, so it is reported the same way.
//
// And what it still does not see, stated rather than implied:
//
//   - A T whose own destructor releases the resource.  Destruction is a
//     real discharge there, and the tracker cannot tell it from an
//     abandoned obligation.  Such a value is Affine, and spelling it
//     Linear is what the destructor check surfaces rather than what it
//     accuses.
//   - A consume whose RESULT is discarded.  The obligation moves into
//     the returned T, and the tracker stops following it there.
//   - A write of the empty value of the niche through peek_mut of an
//     Affine.  The wrapper of a niche then reads as consumed.  No valid T
//     holds that value, so only a write of a T that is not valid does it.
//   - Anything at all in a build with the key off: each Release build.

#include <fixy/GradedFacade.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/algebra/Graded.h>
#include <foundation/algebra/lattices/QttSemiring.h>
#include <foundation/contracts/Armed.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Oracle.h>
#include <foundation/core/Zeroize.h>

#include <concepts>
#include <meta>
#include <type_traits>
#include <utility>

// The consume tracker's key.  A preset sets it for every target at
// once; a bare include that never sees it gets the off build, and the
// ABI tag below is what keeps the two from meeting quietly.  The tree
// defines no default of the key, so a build that sets nothing leaves it
// undefined.  Each oracle reads has_test_oracles of foundation/Platform.h,
// and only the ABI tag below reads the key, with the same answer.
#if defined(CRUCIBLE_QTT_TRACK_CONSUME) && CRUCIBLE_QTT_TRACK_CONSUME
#define CRUCIBLE_QTT_ABI [[gnu::abi_tag("qtt_tracked")]]
#else
#define CRUCIBLE_QTT_ABI
#endif

namespace fixy {

namespace detail {

// Only the two bounded grades of a value at run time name a consume
// discipline: exactly once and at most once.  A value at Omega may be used
// freely, and that is the bare T.  A value at Zero is erased, and no run
// time holds it.
template <auto Grade>
concept IsConsumeBound = std::same_as<decltype(Grade), ::foundation::algebra::lattices::QttGrade>
                      && (Grade == ::foundation::algebra::lattices::QttGrade::One
                          || Grade == ::foundation::algebra::lattices::QttGrade::AtMostOne);

// A tracked wrapper of T keeps its consume state in the niche of T (the
// consume state).  Such a wrapper holds no bool beside T, and the base tracker
// is the empty one.  The fact is a concept, because niche is an open template
// and a gate reads it only through a concept (the rule home).
template <class T>
concept TracksInNiche = ::foundation::has_test_oracles && !::foundation::core::detail::UndeclaredNicheOf<T>;

// The consume state, carried as a base rather than a member so that
// Qtt's own special members stay defaulted in both builds and the off
// build keeps its trivial move and its trivial destructor.
//
// The state is one bool in an OracleCell of foundation/core/Oracle.h.  The
// cell holds the bool only with the test oracles, and only for a T that does
// not keep the state in its niche.  Each other cell is empty, and so is the
// tracker: its special members are then defaulted and trivial.  Each check
// below is a call on the cell, and an empty cell answers each call with
// nothing.  Neither Qtt nor any caller reads CRUCIBLE_QTT_TRACK_CONSUME, and
// the tracked form is a template rather than a preprocessor arm, so it is
// parsed in every build and cannot rot behind a key nobody sets.
//
// A report goes through report_oracle of foundation/core/Oracle.h, with the
// kind of the fact and the site of the door of the wrapper.  The function of
// the site is __PRETTY_FUNCTION__ of the door, which names the grade and the
// wrapped type, so the report identifies the wrapper.
template <auto Grade, class T>
    requires IsConsumeBound<Grade>
class ConsumeTracker {
    using site_ = ::foundation::core::Site;
    using oracle_kind_ = ::foundation::core::OracleKind;
    using cell_ = ::foundation::core::OracleCell<bool, !TracksInNiche<T>>;

    static constexpr bool is_tracked_ = cell_::is_checked;

    // True while the wrapper owes its consume.
    [[no_unique_address]] cell_ live_{true};

protected:
    constexpr ConsumeTracker() noexcept = default;

    ConsumeTracker(ConsumeTracker&&)
        requires(!is_tracked_)
    = default;

    // A move carries the obligation across and leaves none behind, so
    // the source's destructor is silent and a later use of the source
    // is caught.
    constexpr ConsumeTracker(ConsumeTracker&& other) noexcept
        requires is_tracked_
        : live_{other.live_} {
        other.mark_spent_();
    }

    ConsumeTracker& operator=(ConsumeTracker&&)
        requires(!is_tracked_)
    = default;

    // Assignment over a live wrapper ends that wrapper's obligation
    // through T's move assignment, which discharges nothing.  It is the
    // destructor case reached one line earlier.
    constexpr ConsumeTracker& operator=(ConsumeTracker&& other) noexcept
        requires is_tracked_
    {
        static constexpr site_ here{__FILE__, __LINE__, __PRETTY_FUNCTION__};
        report_open_obligation_(here);
        live_ = other.live_;
        other.mark_spent_();
        return *this;
    }

    ConsumeTracker(const ConsumeTracker&) = delete("a linearity token is not copyable");
    ConsumeTracker& operator=(const ConsumeTracker&) = delete("a linearity token is not copyable");

    ~ConsumeTracker()
        requires(!is_tracked_)
    = default;

    constexpr ~ConsumeTracker()
        requires is_tracked_
    {
        static constexpr site_ here{__FILE__, __LINE__, __PRETTY_FUNCTION__};
        report_open_obligation_(here);
    }

    // A wrapper that cannot see its own state answers that it is live,
    // because an unchecked build must never refuse a legitimate use.
    [[nodiscard]] constexpr bool consume_live() const noexcept {
        return live_.admits([](bool is_live) noexcept { return is_live; });
    }

    // The site of each check is a constant of static storage of the door of
    // the wrapper, as each check of foundation/core/Oracle.h takes it.
    constexpr void mark_consumed(site_ const& site) noexcept {
        require_live(oracle_kind_::consumed_twice, site);
        mark_spent_();
    }
    void mark_consumed(site_&&) = delete("the consume tracker takes no Site that its call builds: give a static "
                                         "constexpr Site of the door");

    constexpr void require_live(oracle_kind_ kind, site_ const& site) const noexcept {
        live_.require([](bool is_live) noexcept { return is_live; }, kind, site);
    }
    void require_live(oracle_kind_, site_&&) const = delete("the consume tracker takes no Site that its call builds: "
                                                            "give a static constexpr Site of the door");

    constexpr void swap_consume_state(ConsumeTracker& other) noexcept {
        cell_ const mine = live_;
        live_ = other.live_;
        other.live_ = mine;
    }

    // Only the exactly-once grade owes a discharge.  An Affine value
    // that is never consumed is a first-class outcome, so the check is
    // the grade's and not the tracker's.  The clear door of the wrapper
    // asks it too, because a clear drops the value that a consume owes.
    constexpr void report_open_obligation_([[maybe_unused]] site_ const& site) const noexcept {
        if constexpr (Grade == ::foundation::algebra::lattices::QttGrade::One) {
            live_.require([](bool is_live) noexcept { return !is_live; }, oracle_kind_::open_obligation, site);
        }
    }

private:
    constexpr void mark_spent_() noexcept {
        live_.write([](bool& is_live) noexcept { is_live = false; });
    }
};

}  // namespace detail

template <auto Grade, class T>
    requires detail::IsConsumeBound<Grade>
class CRUCIBLE_QTT_ABI Qtt;

template <class T>
using Linear = Qtt<::foundation::algebra::lattices::QttGrade::One, T>;

template <class T>
using Affine = Qtt<::foundation::algebra::lattices::QttGrade::AtMostOne, T>;

// A type is already linear when its own discipline encodes the
// exactly-once obligation, and consume-disciplined when it already
// encodes a use bound at least as tight as at-most-once.  Wrapping the
// first in Linear adds no guarantee; wrapping the second in Affine
// makes a required consume optional.
//
// Neither answer is a table with a false primary and one
// specialization per token.  A table with no arms and a table whose
// arms all refuse are the same text, and nothing reads the difference.
// With the arms missing, Affine<Linear<int>> compiles in a release
// build, and an exactly-once obligation becomes at-most-once.
//
// The marks of foundation/Linear.h are the one source of both facts.  A
// linear type has a use bound, and a linear type whose end of scope is no
// door owes its use.  So a permission token, a loan and Linear<T> are already
// linear, and a class that can move and holds one of them by value is linear
// through it.  An Affine and a loan key end at their scope, so a Linear over
// one of them asks for a use that the value alone does not owe.  A share is
// not linear, because a copy of a share proves nothing more than the share.
// The witnesses in the check file of this header pin both recognisers in both
// directions, so a recogniser cannot lose its answer silently.
//
// The two queries strip cv and reference, so `Linear<const Token>` answers
// as `Linear<Token>` does.
template <typename T>
struct is_already_linear
    : std::bool_constant<::foundation::linear::is_linear_type(^^T) && !::foundation::linear::ends_at_scope_door(^^T)> {
};

template <typename T>
inline constexpr bool is_already_linear_v = is_already_linear<T>::value;

template <typename T>
struct is_already_consume_disciplined : std::bool_constant<::foundation::linear::is_linear_type(^^T)> {};

template <typename T>
inline constexpr bool is_already_consume_disciplined_v = is_already_consume_disciplined<T>::value;

// The payload of each mint: T builds from the arguments, and T holds no use
// bound of its own that the wrapper would stack on or weaken.  The clause
// refuses such a payload at the call, and the assertions of the class body
// refuse it where code names the wrapper type with no mint.
template <class T, class... Args>
concept LinearMintable = std::is_constructible_v<T, Args...> && !is_already_linear_v<T>;

template <class T, class... Args>
concept AffineMintable = std::is_constructible_v<T, Args...> && !is_already_consume_disciplined_v<T>;

// The constructors are private, so these two are the only door.
template <class T, class... Args>
    requires LinearMintable<T, Args...>
[[nodiscard]] constexpr Linear<T> mint_linear(Args&&... args) noexcept(std::is_nothrow_constructible_v<T, Args...>);

template <class T, class... Args>
    requires AffineMintable<T, Args...>
[[nodiscard]] constexpr Affine<T> mint_affine(Args&&... args) noexcept(std::is_nothrow_constructible_v<T, Args...>);

// The annotation no_start_over_bytes refuses the checked lifetime start of
// foundation/Lifetime.h, because the trivial move constructor makes the
// wrapper an implicit-lifetime type.
template <auto Grade, class T>
    requires detail::IsConsumeBound<Grade>
class CRUCIBLE_QTT_ABI
    [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume_when<(Grade.low != 0)>]]
                 [[= ::foundation::linear::scope_end_door_when<(Grade.low == 0)>]]
                 [[= ::foundation::lifetime::no_start_over_bytes{}]] Qtt
    : public graded_facade<::foundation::algebra::ModalityKind::Absolute,
                           ::foundation::algebra::lattices::QttSemiring::At<Grade>, T>,
      private detail::ConsumeTracker<Grade, T> {
    // Placed in the class body so the diagnostic surfaces at the user's
    // instantiation site rather than inside the substrate.
    static_assert(Grade != ::foundation::algebra::lattices::QttGrade::One || !is_already_linear_v<T>,
                  "Linear<Token> over an already-linear token is redundant: the token IS already a "
                  "move-only linearity token (deleted copy, [[nodiscard]], sizeof = 1, EBO-collapsible).  "
                  "Wrapping it stacks two disciplines without adding a new bug class.  Use the token "
                  "directly.");
    static_assert(Grade != ::foundation::algebra::lattices::QttGrade::AtMostOne || !is_already_consume_disciplined_v<T>,
                  "Affine<Token> over a consume-disciplined token is unsound: the token carries an "
                  "EXACTLY-ONCE obligation; wrapping in Affine downgrades that to at-most-once, making "
                  "the consume OPTIONAL when it is REQUIRED.  Use the token directly.");

public:
    // The grade, carried as a member rather than read back out of the
    // lattice type by a second table.  is_already_linear reads this to
    // tell the exactly-once half of the family from the at-most-once
    // half, and a caller reasoning about a Qtt it was handed reads the
    // same member.
    static constexpr ::foundation::algebra::lattices::QttGrade usage_grade = Grade;

    // value_type, modality and the two name forwarders arrive from
    // graded_facade.  The base is dependent, so the two names this
    // class body uses unqualified are re-declared here rather than
    // found by lookup.
    using facade_ = graded_facade<::foundation::algebra::ModalityKind::Absolute,
                                  ::foundation::algebra::lattices::QttSemiring::At<Grade>, T>;
    using typename facade_::graded_type;
    using typename facade_::lattice_type;

private:
    graded_type impl_;

    using key_ = ::foundation::algebra::grade_key<Qtt>;
    using tracker_ = detail::ConsumeTracker<Grade, T>;
    using niche_state_ = ::foundation::core::detail::ConsumedNiche<T>;
    using site_ = ::foundation::core::Site;
    using oracle_kind_ = ::foundation::core::OracleKind;

    // Consume state in the niche of T: a consumed wrapper holds the empty
    // value of the niche, and each other wrapper is live.
    static constexpr bool is_niche_tracked_ = detail::TracksInNiche<T>;

    [[nodiscard]] static constexpr typename lattice_type::element_type pinned_grade() noexcept {
        return typename lattice_type::element_type{};
    }

    [[nodiscard]] constexpr bool is_niche_live_() const noexcept { return !niche_state_::holds(impl_.peek()); }

    constexpr void mark_niche_consumed_() noexcept { niche_state_::mark(impl_.peek_mut(key_{})); }

    // The state in the niche is the payload itself, so each check of it is
    // an oracle with no state of its own (CRUCIBLE_ORACLE_AT).
    constexpr void require_niche_live_(oracle_kind_ kind, site_ const& site) const noexcept {
        CRUCIBLE_ORACLE_AT(kind, site, is_niche_live_());
    }

    // Only the exactly-once grade owes a discharge, as in the base tracker.
    constexpr void report_niche_obligation_([[maybe_unused]] site_ const& site) const noexcept {
        if constexpr (Grade == ::foundation::algebra::lattices::QttGrade::One) {
            CRUCIBLE_ORACLE_AT(oracle_kind_::open_obligation, site, !is_niche_live_());
        }
    }

    template <typename... Args>
        requires std::is_constructible_v<T, Args...>
    [[nodiscard]] constexpr explicit Qtt(std::in_place_t,
                                         Args&&... args) noexcept(std::is_nothrow_constructible_v<T, Args...>
                                                                  && std::is_nothrow_move_constructible_v<T>)
        : impl_{key_{}, T(std::forward<Args>(args)...), pinned_grade()} {}

    template <class U, class... Args>
        requires LinearMintable<U, Args...>
    friend constexpr Linear<U> mint_linear(Args&&... args) noexcept(std::is_nothrow_constructible_v<U, Args...>);

    template <class U, class... Args>
        requires AffineMintable<U, Args...>
    friend constexpr Affine<U> mint_affine(Args&&... args) noexcept(std::is_nothrow_constructible_v<U, Args...>);

public:
    Qtt(const Qtt&) = delete("Linear<T> and Affine<T> are move-only; use std::move or drop()");
    Qtt& operator=(const Qtt&) = delete("Linear<T> and Affine<T> are move-only; use std::move or drop()");
    [[nodiscard]] Qtt(Qtt&&)
        requires(!is_niche_tracked_)
    = default;
    ~Qtt()
        requires(!is_niche_tracked_)
    = default;

    // A move of a wrapper with the state in the niche leaves the empty value
    // in the source, so the end of the source is silent and a later use of
    // the source is caught.
    [[nodiscard]] constexpr Qtt(Qtt&& other) noexcept
        requires is_niche_tracked_
        : impl_{static_cast<graded_type&&>(other.impl_)} {
        other.mark_niche_consumed_();
    }

    constexpr ~Qtt()
        requires is_niche_tracked_
    {
        static constexpr site_ here{__FILE__, __LINE__, __PRETTY_FUNCTION__};
        report_niche_obligation_(here);
    }

    // User-provided, so the wrapper is not trivially copyable, and an
    // assignment stays a call that a rule of the plugin can read.  An
    // assignment over a live Linear drops its value with no door, and the
    // tracked build reports that drop in the assignment of the tracker.
    // A T that cannot move-assign leaves the wrapper with no eligible
    // assignment, and the marker then refuses Linear<T>.
    constexpr Qtt& operator=(Qtt&& other) noexcept(std::is_nothrow_move_assignable_v<T>)
        requires std::is_move_assignable_v<T>
    {
        if constexpr (is_niche_tracked_) {
            // The base tracker is the empty one, and the state travels in
            // the bytes of the payload.
            static constexpr site_ here{__FILE__, __LINE__, __PRETTY_FUNCTION__};
            report_niche_obligation_(here);
            impl_ = static_cast<graded_type&&>(other.impl_);
            other.mark_niche_consumed_();
        } else {
            // The move of the wrapper binds to the tracker base with no cast,
            // because the tracker has the shape of a proof type.
            this->tracker_::operator=(std::move(other));
            impl_ = static_cast<graded_type&&>(other.impl_);
        }
        return *this;
    }

    // The usage the grade counts is spent here, and only here.  In a
    // tracked build the state is read before it is spent, so a second
    // consume through std::move is reported rather than moving out of
    // an already moved-from value.
    [[nodiscard]] constexpr T consume() && noexcept(std::is_nothrow_move_constructible_v<T>) {
        static constexpr site_ here{__FILE__, __LINE__, __PRETTY_FUNCTION__};
        this->mark_consumed(here);
        if constexpr (is_niche_tracked_) {
            require_niche_live_(oracle_kind_::consumed_twice, here);
            T value = std::move(impl_).consume();
            mark_niche_consumed_();
            return value;
        } else {
            return std::move(impl_).consume();
        }
    }

    // Reading a consumed wrapper is use-after-consume in the plainest
    // form, so both accessors ask the same question the consume does.
    // peek() of a temporary wrapper is deleted, because the reference
    // dangles at the end of the full expression.
    [[nodiscard]] constexpr const T& peek() const& noexcept {
        static constexpr site_ here{__FILE__, __LINE__, __PRETTY_FUNCTION__};
        this->require_live(oracle_kind_::read_after_consume, here);
        if constexpr (is_niche_tracked_) {
            require_niche_live_(oracle_kind_::read_after_consume, here);
        }
        return impl_.peek();
    }
    const T& peek() const&& = delete("a reference into a temporary Linear or Affine dangles at the end of the full "
                                     "expression");

    // Mutable door
    //   peek_mut() gives the value of an Affine as T&.  Prefer consume and
    //   a new mint over it when the change is semantic rather than
    //   incidental.
    //
    //   A Linear has no mutable door.  A caller could move the value out
    //   through the reference, with no consume.  The Linear would then hold
    //   a moved-from value, its tracker would read it as live, and its
    //   consume would give that value out.  So the value of a Linear leaves
    //   only through consume, as the object of a Box of a linear payload
    //   does (foundation/core/Ref.h).  An Affine owes no consume, so no
    //   obligation leaves through its reference.
    [[nodiscard]] constexpr T& peek_mut() & noexcept
        requires(Grade != ::foundation::algebra::lattices::QttGrade::One)
    {
        static constexpr site_ here{__FILE__, __LINE__, __PRETTY_FUNCTION__};
        this->require_live(oracle_kind_::written_after_consume, here);
        if constexpr (is_niche_tracked_) {
            require_niche_live_(oracle_kind_::written_after_consume, here);
        }
        return impl_.peek_mut(key_{});
    }
    T& peek_mut() &
        requires(Grade == ::foundation::algebra::lattices::QttGrade::One)
    = delete("a Linear gives no mutable reference to its value, because a caller could move the value out and leave "
             "the Linear full of a moved-from value: take the value out with consume, and mint a new Linear");

    // The clear door of a wrapper of a trivially copyable value
    // (ClearsOnEnd of foundation/core/Zeroize.h).  A holder of a secret,
    // such as fixy::Secret, calls it after a move from the wrapper and at
    // the end of the wrapper, so a Linear of a key leaves no byte of the
    // key in a dead wrapper.  The door writes zero to each byte of the
    // value with the kept clear, and the consume state stays as it is.
    // A live Linear owes its consume, and a clear drops its value, so the
    // tracked build reports a clear of a live Linear as an open obligation.
    // The report comes before the clear, because zero bytes can be the
    // empty value of the niche of T, which reads as consumed.
    [[= ::foundation::core::clear_door{}]] constexpr void zeroize() & noexcept
        requires std::is_trivially_copyable_v<T>
    {
        static constexpr site_ here{__FILE__, __LINE__, __PRETTY_FUNCTION__};
        if constexpr (is_niche_tracked_) {
            report_niche_obligation_(here);
        } else {
            this->report_open_obligation_(here);
        }
        ::foundation::core::zeroize_bytes(impl_.peek_mut(key_{}));
    }

    // The obligations travel with the values, so the state swaps too.
    // Neither side has to be live: a swap of a consumed wrapper against
    // a live one is how a caller hands an obligation on.
    constexpr void swap(Qtt& other) noexcept(std::is_nothrow_swappable_v<T>) {
        impl_.swap(other.impl_);
        this->swap_consume_state(other);
    }

    friend constexpr void swap(Qtt& a, Qtt& b) noexcept(std::is_nothrow_swappable_v<T>) { a.swap(b); }

    // A Linear is consumed on the way out.  For an Affine this is a
    // no-op that records the deliberate choice not to consume, so that
    // a search distinguishes intentional discards from consume sites.
    // The annotation names it as the drop door of the wrapper.
    [[= ::foundation::linear::drop_door{}]] friend constexpr void
        drop(Qtt&& x) noexcept(Grade != ::foundation::algebra::lattices::QttGrade::One
                               || std::is_nothrow_move_constructible_v<T>) {
        if constexpr (Grade == ::foundation::algebra::lattices::QttGrade::One) {
            (void)std::move(x).consume();
        } else {
            // A deliberate discard is a discharge, so the state records
            // it and a use after this drop reads as use-after-consume.
            static constexpr site_ here{__FILE__, __LINE__, __PRETTY_FUNCTION__};
            x.mark_consumed(here);
            if constexpr (is_niche_tracked_) {
                x.require_niche_live_(oracle_kind_::consumed_twice, here);
                x.mark_niche_consumed_();
            }
        }
    }
};

template <class T, class... Args>
    requires LinearMintable<T, Args...>
[[nodiscard]] constexpr Linear<T> mint_linear(Args&&... args) noexcept(std::is_nothrow_constructible_v<T, Args...>) {
    return Linear<T>{std::in_place, std::forward<Args>(args)...};
}

template <class T, class... Args>
    requires AffineMintable<T, Args...>
[[nodiscard]] constexpr Affine<T> mint_affine(Args&&... args) noexcept(std::is_nothrow_constructible_v<T, Args...>) {
    return Affine<T>{std::in_place, std::forward<Args>(args)...};
}

// What the tracker costs, named once so a caller and a test can read the
// same answer instead of each testing the macro: the switch of the test
// oracles of the base (has_test_oracles of foundation/Platform.h).
inline constexpr bool qtt_consume_tracked = ::foundation::has_test_oracles;

// The pins of the tracked build stay in this header.  They hold only in
// a translation unit that sets CRUCIBLE_QTT_TRACK_CONSUME: each unit of a
// test build, and test_qtt_tracked in each build.  The check file of this
// header pins the untracked build, and the form of the niche.
//
// On: the state is one bool, so the wrapper grows by at most the
// alignment it has to round up to.  A tracker that quietly grew past
// one byte fails here rather than in a cache-miss profile.
static_assert(!qtt_consume_tracked || sizeof(Linear<int>) <= sizeof(int) + alignof(int));
static_assert(!qtt_consume_tracked || sizeof(Linear<void*>) <= sizeof(void*) + alignof(void*));
static_assert(!qtt_consume_tracked || sizeof(Affine<long long>) <= sizeof(long long) + alignof(long long));

// And on, the wrapper is no longer trivial, which is the fact that
// makes the destructor able to say anything at all.
static_assert(!qtt_consume_tracked || !std::is_trivially_destructible_v<Linear<int>>);
static_assert(!qtt_consume_tracked || !std::is_trivially_destructible_v<Affine<int>>);

}  // namespace fixy
