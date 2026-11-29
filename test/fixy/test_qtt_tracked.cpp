// Sentinel TU for the consume tracker in fixy/Qtt.h, compiled with
// CRUCIBLE_QTT_TRACK_CONSUME=1.
//
// test_qtt.cpp is this same header with the tracker off, and it states
// what the wrapper costs there: sizeof(T), a trivial move, a trivial
// destructor.  This file states what the tracker buys.  The deleted
// copy and the rvalue-qualified consume already make a copy
// unspellable and make a second consume need an explicit std::move,
// which is at-most-once.  Exactly-once is the two facts below, and
// neither is in any signature: a second consume must be refused, and a
// value that ends its scope still owing a discharge must be reported.
//
// Every cell is a pair.  A use that must abort is shown to abort, and
// the neighbouring legitimate use is shown not to, because a tracker
// that fired on everything would pass the first half of every cell
// while making the wrapper useless.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Qtt.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <cstdlib>
#include <type_traits>
#include <utility>

namespace {

using ::fixy::Affine;
using ::fixy::Linear;

// A report of the tracker, through report_oracle of foundation/core/Oracle.h:
// the line of its kind with the file of its site, and the function of its
// site, which names the door and the grade of the wrapper.
struct Report {
    ::fixy::TextView kind;
    ::fixy::TextView site;
};

// The line of each kind of report, with the file of the site.
constexpr ::fixy::TextView kConsumedTwice{
    "foundation: fatal: a Linear, an Affine or a parked end of a channel was consumed twice\n  at include/fixy/Qtt.h:"};
constexpr ::fixy::TextView kReadAfterConsume{
    "foundation: fatal: a Linear or an Affine was read after its consume\n  at include/fixy/Qtt.h:"};
constexpr ::fixy::TextView kWrittenAfterConsume{
    "foundation: fatal: an Affine was written after its consume\n  at include/fixy/Qtt.h:"};
constexpr ::fixy::TextView kOpenObligation{
    "foundation: fatal: a Linear or a parked end of a channel ended, or took an assignment, while its obligation was "
    "open\n  at include/fixy/Qtt.h:"};

// The reports of the tracker, each with the door and the grade that it names.
constexpr Report kLinearConsumedTwice{
    .kind = kConsumedTwice,
    .site = ::fixy::TextView{" in constexpr T fixy::Qtt<Grade, T>::consume() && [with auto Grade = "
                             "foundation::algebra::lattices::QttGrade::One"}};
constexpr Report kAffineConsumedTwice{
    .kind = kConsumedTwice,
    .site = ::fixy::TextView{" in constexpr T fixy::Qtt<Grade, T>::consume() && [with auto Grade = "
                             "foundation::algebra::lattices::QttGrade::AtMostOne"}};
constexpr Report kLinearReadAfterConsume{
    .kind = kReadAfterConsume,
    .site = ::fixy::TextView{" in constexpr const T& fixy::Qtt<Grade, T>::peek() const & [with auto Grade = "
                             "foundation::algebra::lattices::QttGrade::One"}};
constexpr Report kAffineReadAfterConsume{
    .kind = kReadAfterConsume,
    .site = ::fixy::TextView{" in constexpr const T& fixy::Qtt<Grade, T>::peek() const & [with auto Grade = "
                             "foundation::algebra::lattices::QttGrade::AtMostOne"}};
constexpr Report kAffineWrittenAfterConsume{
    .kind = kWrittenAfterConsume,
    .site = ::fixy::TextView{" in constexpr T& fixy::Qtt<Grade, T>::peek_mut() & requires  Grade != "
                             "foundation::algebra::lattices::QttGrade::One [with auto Grade = "
                             "foundation::algebra::lattices::QttGrade::AtMostOne"}};
constexpr Report kNeverDischargedAtScopeEnd{
    .kind = kOpenObligation,
    .site = ::fixy::TextView{" in constexpr fixy::detail::ConsumeTracker<Grade, T>::~ConsumeTracker()"}};
constexpr Report kNeverDischargedAtAssignment{
    .kind = kOpenObligation,
    .site = ::fixy::TextView{" in constexpr fixy::detail::ConsumeTracker<Grade, T>& "
                             "fixy::detail::ConsumeTracker<Grade, T>::operator="}};
// The reports of a wrapper that keeps the state in the niche of its payload.
constexpr Report kNicheNeverDischargedAtScopeEnd{.kind = kOpenObligation,
                                                 .site = ::fixy::TextView{" in constexpr fixy::Qtt<Grade, T>::~Qtt()"}};
constexpr Report kNicheNeverDischargedAtAssignment{
    .kind = kOpenObligation,
    .site = ::fixy::TextView{" in constexpr fixy::Qtt<Grade, T>& fixy::Qtt<Grade, T>::operator="}};

// Runs body in a child process two times (expect_dies of the Check family):
// the first run reads the line of the kind, and the second reads the function
// of the site.  A failure names the site of the call.
template <class Body>
void expect_report(::fixy::TestRunnerCtx const& test, Body body, Report report,
                   ::fixy::Site site = ::fixy::Site{}) noexcept {
    ::fixy::check::expect_dies(test, body, report.kind, site);
    ::fixy::check::expect_dies(test, body, report.site, site);
}

// A payload with a niche: the empty value of an Index<8> is 8, which no
// Index<8> holds.
using Slot = ::fixy::Index<8>;

// Without the key this TU would prove nothing, and it would prove it
// quietly: every death test below would end its child with no abort.
// So the key is asserted rather than assumed.
static_assert(::fixy::qtt_consume_tracked,
              "test_qtt_tracked must be compiled with CRUCIBLE_QTT_TRACK_CONSUME=1; see test/fixy/CMakeLists.txt");

// The state is one bool, so the wrapper grows by the alignment it has
// to round up to and no more.
static_assert(sizeof(Linear<std::uint32_t>) <= sizeof(std::uint32_t) + alignof(std::uint32_t));
static_assert(sizeof(Affine<std::uint64_t>) <= sizeof(std::uint64_t) + alignof(std::uint64_t));

// A payload with a niche keeps the state in its own bytes, so the wrapper
// keeps the size of the payload.
static_assert(sizeof(Linear<Slot>) == sizeof(Slot));
static_assert(sizeof(Affine<Slot>) == sizeof(Slot));

// A destructor that can say something is a destructor that runs.
static_assert(!std::is_trivially_destructible_v<Linear<int>>);
static_assert(!std::is_trivially_destructible_v<Affine<int>>);
static_assert(!std::is_trivially_destructible_v<Linear<Slot>>);
static_assert(std::is_nothrow_move_constructible_v<Linear<Slot>>);

// The tracker holds the obligation, not a copy of it: the wrapper is
// still move-only, and the move is still noexcept.
static_assert(!std::is_copy_constructible_v<Linear<int>>);
static_assert(!std::is_copy_assignable_v<Linear<int>>);
static_assert(std::is_nothrow_move_constructible_v<Linear<int>>);
static_assert(std::is_nothrow_move_assignable_v<Linear<int>>);

}  // namespace

// Each use that must abort runs in a child through expect_report, which
// runs expect_dies of the Check family.  Each legitimate use runs in the
// test process, so a report that it gave would end the test.
int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};

    // ── The first consume, and the second ────────────────────────────
    //
    // One consume spends the usage the grade counts.  A second one
    // would move out of a value that has already been moved out of,
    // which is the use-after-consume this whole rail exists for.
    [] noexcept {
        auto once = ::fixy::mint_linear<int>(7);
        (void)std::move(once).consume();
    }();

    expect_report(
        test,
        [] noexcept {
            auto twice = ::fixy::mint_linear<int>(7);
            (void)std::move(twice).consume();
            (void)std::move(twice).consume();
        },
        kLinearConsumedTwice);

    // The same fact at the other grade.  An Affine value may be
    // consumed once or never, and "once" still means once.
    expect_report(
        test,
        [] noexcept {
            auto twice = ::fixy::mint_affine<int>(7);
            (void)std::move(twice).consume();
            (void)std::move(twice).consume();
        },
        kAffineConsumedTwice);

    // ── Reading and writing, before and after ────────────────────────
    [] noexcept {
        auto live = ::fixy::mint_linear<int>(3);
        if (live.peek() != 3) std::abort();
        (void)std::move(live).consume();
    }();

    // A Linear has no mutable peek, so the write is the write of an Affine.
    [] noexcept {
        auto live = ::fixy::mint_affine<int>(3);
        live.peek_mut() = 4;
        if (live.peek() != 4) std::abort();
        (void)std::move(live).consume();
    }();

    expect_report(
        test,
        [] noexcept {
            auto spent = ::fixy::mint_linear<int>(3);
            (void)std::move(spent).consume();
            (void)spent.peek();
        },
        kLinearReadAfterConsume);

    expect_report(
        test,
        [] noexcept {
            auto spent = ::fixy::mint_affine<int>(3);
            (void)std::move(spent).consume();
            spent.peek_mut() = 9;
        },
        kAffineWrittenAfterConsume);

    // ── The move carries the obligation ──────────────────────────────
    //
    // After a move the destination owes the discharge and the source
    // owes nothing, so the source's own scope end is silent and a
    // consume through the source is the second consume.
    [] noexcept {
        auto source = ::fixy::mint_linear<int>(5);
        auto destination = std::move(source);
        (void)std::move(destination).consume();
    }();

    expect_report(
        test,
        [] noexcept {
            auto source = ::fixy::mint_linear<int>(5);
            auto destination = std::move(source);
            (void)std::move(source).consume();
            (void)std::move(destination).consume();
        },
        kLinearConsumedTwice);

    // ── The scope end ────────────────────────────────────────────────
    //
    // This is the half that makes the grade Linear rather than Affine.
    // A Linear that reaches the end of its scope with the obligation
    // open is reported; an Affine that does is a first-class outcome.
    expect_report(
        test,
        [] noexcept {
            auto forgotten = ::fixy::mint_linear<int>(1);
            (void)forgotten.peek();
        },
        kNeverDischargedAtScopeEnd);

    [] noexcept {
        auto abandoned = ::fixy::mint_affine<int>(1);
        (void)abandoned.peek();
    }();

    // drop is the spelling for "discharged deliberately, without
    // wanting the value", so it satisfies the obligation.
    [] noexcept {
        auto discarded = ::fixy::mint_linear<int>(1);
        drop(std::move(discarded));
    }();

    // And a drop is a discharge at the other grade too, so a use after
    // one reads as a use after consume rather than as a fresh value.
    expect_report(
        test,
        [] noexcept {
            auto discarded = ::fixy::mint_affine<int>(1);
            drop(std::move(discarded));
            (void)discarded.peek();
        },
        kAffineReadAfterConsume);

    // ── Assignment over a live wrapper ───────────────────────────────
    //
    // `held = std::move(other)` releases whatever `held` carried
    // through T's own move assignment, which is a discharge by neither
    // consume nor drop.  It is the scope-end case one line earlier.
    expect_report(
        test,
        [] noexcept {
            auto held = ::fixy::mint_linear<int>(1);
            auto other = ::fixy::mint_linear<int>(2);
            held = std::move(other);
            drop(std::move(held));
        },
        kNeverDischargedAtAssignment);

    // Assigning over a wrapper that has already discharged is the
    // ordinary reuse of a variable, and it is not reported.
    [] noexcept {
        auto held = ::fixy::mint_linear<int>(1);
        (void)std::move(held).consume();
        auto other = ::fixy::mint_linear<int>(2);
        held = std::move(other);
        drop(std::move(held));
    }();

    // ── swap moves the obligation with the value ─────────────────────
    //
    // After the swap the spent side is the live one.  Discharging the
    // side that was live before the swap is therefore a second
    // consume, which is what shows the state travelled.
    expect_report(
        test,
        [] noexcept {
            auto live = ::fixy::mint_linear<int>(1);
            auto spent = ::fixy::mint_linear<int>(2);
            (void)std::move(spent).consume();
            swap(live, spent);
            drop(std::move(live));
        },
        kLinearConsumedTwice);

    // And the other side of the same swap discharges cleanly.
    [] noexcept {
        auto live = ::fixy::mint_linear<int>(1);
        auto spent = ::fixy::mint_linear<int>(2);
        (void)std::move(spent).consume();
        swap(live, spent);
        drop(std::move(spent));
    }();

    // ── The state in the niche of the payload ────────────────────────
    //
    // A consumed wrapper of an Index holds the empty value of the niche, so
    // each cell above holds for it too, with no byte beside the payload.
    [] noexcept {
        auto once = ::fixy::mint_linear<Slot>(::fixy::StaticIndex<3>{});
        auto moved = std::move(once);
        if (moved.peek().raw() != 3) ::fixy::fatal("a move of a Linear of an Index keeps its index");
        if (std::move(moved).consume().raw() != 3) ::fixy::fatal("a consume of a Linear of an Index gives its index");
        auto discarded = ::fixy::mint_linear<Slot>(::fixy::StaticIndex<4>{});
        drop(std::move(discarded));
        auto abandoned = ::fixy::mint_affine<Slot>(::fixy::StaticIndex<5>{});
        (void)abandoned.peek();
    }();

    expect_report(
        test,
        [] noexcept {
            auto twice = ::fixy::mint_linear<Slot>(::fixy::StaticIndex<3>{});
            (void)std::move(twice).consume();
            (void)std::move(twice).consume();
        },
        kLinearConsumedTwice);

    expect_report(
        test,
        [] noexcept {
            auto source = ::fixy::mint_linear<Slot>(::fixy::StaticIndex<3>{});
            auto destination = std::move(source);
            (void)source.peek();
            (void)std::move(destination).consume();
        },
        kLinearReadAfterConsume);

    // The planted drop: a Linear of an Index that ends its scope live.
    expect_report(
        test,
        [] noexcept {
            auto forgotten = ::fixy::mint_linear<Slot>(::fixy::StaticIndex<1>{});
            (void)forgotten.peek();
        },
        kNicheNeverDischargedAtScopeEnd);

    expect_report(
        test,
        [] noexcept {
            auto held = ::fixy::mint_linear<Slot>(::fixy::StaticIndex<1>{});
            auto other = ::fixy::mint_linear<Slot>(::fixy::StaticIndex<2>{});
            held = std::move(other);
            drop(std::move(held));
        },
        kNicheNeverDischargedAtAssignment);

    return 0;
}
