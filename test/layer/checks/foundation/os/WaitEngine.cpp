// The compile-time checks of foundation/os/WaitEngine.h.

#include <foundation/os/WaitEngine.h>

#include <foundation/core/Choice.h>
#include <foundation/core/Region.h>
#include <foundation/reflect/EnumName.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::os::detail::wait_engine_checks {

// The back-off of a spin with no park: one turn at the first read, twice as
// many after each read that finds the predicate false, and at most
// kMostBackOffTurns, which the doubles reach and each later double keeps.
constexpr bool doubles_up_to_the_most() noexcept {
    BackOffTurns backoff = BackOffTurns::first();
    if (backoff.count().raw() != 1) return false;
    for (std::int64_t expected = 2; expected <= kMostBackOffTurns; expected *= 2) {
        backoff = backoff.doubled();
        if (backoff.count().raw() != expected) return false;
    }
    return backoff.doubled().count().raw() == kMostBackOffTurns;
}
static_assert(doubles_up_to_the_most());

// The next round of a spin has two times the turns of the last one, up to the most.
// It ends with the time that is left, and it takes at most an eighth of the gap.
// It has at least one turn, also when no turn fits (rounds).
inline constexpr SpinRound kFastRound{.turns = 8, .most = 25, .elapsed = 320, .left = 100000, .gap = 250000};
static_assert(next_round_turns(kFastRound) == 16);
static_assert(next_round_turns({.turns = 16, .most = 25, .elapsed = 640, .left = 100000, .gap = 0}) == 25);
static_assert(next_round_turns({.turns = 25, .most = 6, .elapsed = 1000, .left = 100000, .gap = 0}) == 6);
static_assert(next_round_turns({.turns = 25, .most = 25, .elapsed = 1000, .left = 400, .gap = 0}) == 10);
static_assert(next_round_turns({.turns = 4, .most = 25, .elapsed = 40000, .left = 1000000, .gap = 250000}) == 3);
static_assert(next_round_turns({.turns = 1, .most = 25, .elapsed = 200000, .left = 1000000, .gap = 250000}) == 1);
static_assert(next_round_turns({.turns = 1, .most = 1, .elapsed = 0, .left = 1, .gap = 0}) == 1);

// The course of a spin of 100000 ticks whose turn takes 40 ticks, and 160 in the long part.
// It ends at the first round past its time, which has one turn too many at most.  A gap
// between two reads ends it at once.
constexpr std::uint64_t walk_a_course(std::uint64_t gap_after) noexcept {
    WaitBudget const budget = WaitBudget::of(SpinCounterTicks{std::uint64_t{100000}}, SpinPauses{std::uint32_t{25}},
                                             SpinCounterTicks{std::uint64_t{250000}});
    std::uint64_t now = 1000;
    SpinCourse course{budget, now};
    do {
        now += course.turns() * (course.is_long() ? std::uint64_t{160} : std::uint64_t{40});
        if (now > gap_after) now += 300000;
    } while (course.goes_on(budget, now));
    return now - 1000;
}
static_assert(walk_a_course(~std::uint64_t{0}) >= 100000 && walk_a_course(~std::uint64_t{0}) < 100160);
static_assert(walk_a_course(5000) > 300000 && walk_a_course(5000) < 306000);

// The nap in place of a spin takes the time of the spin of a doze.  Only a process that can
// use each CPU of its mask takes it.
static_assert(kNapForSpin == Nap::of_microseconds(50) && kDozeSpin == 50_us);
static_assert(has_nap_for_spin(CpuAllowance::each_cpu) && !has_nap_for_spin(CpuAllowance::limited));

// A predicate and a park give no exception, and the park gives a ParkOutcome.
// The call that can throw has no body, so the compiler cannot prove that it
// does not throw.
struct MayThrow final {
    bool operator()();
};
inline constexpr auto is_true = []() noexcept { return true; };
inline constexpr auto wakes = []() noexcept { return ParkOutcome::woke; };
static_assert(WaitPredicate<decltype(is_true)> && !WaitPredicate<MayThrow>);
static_assert(WaitPark<decltype(wakes)> && !WaitPark<decltype(is_true)>);

// Each door of the engine asks StoresNoBorrowOutside of each body.  A body that
// captures by reference an Option of a View can keep a View past the wait, so the
// door refuses it.  The same body with an Option of a number passes.  The wait of
// the base that asks nothing takes both.
template <class Kept, class Result>
struct Body final {
    ::foundation::core::Option<Kept>& kept;
    Result operator()(auto&... /*lent*/) const noexcept { return Result{}; }
};
using View = ::foundation::core::View<int const>;
template <class Kept>
using Test = Body<Kept, bool>;
template <class Kept>
using Park = Body<Kept, ParkOutcome>;

template <class Predicate, class Parks>
concept SpinsThenParks =
    requires(WaitBudget budget, Predicate test, Parks park) { WaitEngine::spin_then_park(budget, test, park); };
template <class Predicate, class Parks>
concept SpinsThenParksLent = requires(WaitBudget budget, int lent, Predicate test, Parks park) {
    WaitEngine::spin_then_park_lent(budget, lent, test, park);
};
template <class Predicate>
inline constexpr bool backs_off_v =
    requires(BackOffTurns backoff, Predicate test) { WaitEngine::back_off_until(SpinSite::once_wait, backoff, test); };
template <class TryClaim, class IsFree>
concept Claims = requires(TryClaim try_claim, IsFree is_free) {
    WaitEngine::claim_with_back_off(SpinSite::once_wait, try_claim, is_free);
};
template <class Predicate, class Parks>
concept WaitsUnasked =
    requires(WaitBudget budget, Predicate test, Parks park) { UnaskedWait::spin_then_park(budget, test, park); };
static_assert(SpinsThenParks<Test<int>, Park<int>> && !SpinsThenParks<Test<View>, Park<int>>
              && !SpinsThenParks<Test<int>, Park<View>>);
static_assert(SpinsThenParksLent<Test<int>, Park<int>> && !SpinsThenParksLent<Test<View>, Park<int>>
              && !SpinsThenParksLent<Test<int>, Park<View>>);
static_assert(backs_off_v<Test<int>> && !backs_off_v<Test<View>>);
static_assert(Claims<Test<int>, Test<int>> && !Claims<Test<View>, Test<int>> && !Claims<Test<int>, Test<View>>);
static_assert(WaitsUnasked<Test<View>, Park<View>>);

// No object of the engine or of its counter exists.
static_assert(!std::is_default_constructible_v<WaitEngine> && !std::is_default_constructible_v<EngineCounter>);

// A back-off takes no body of a long part, or its progress and then its answer for the
// outbox.  The two throw nothing and store no borrow outside their call.
template <class... LongWait>
inline constexpr bool backs_off_beside_v = requires(BackOffTurns backoff, Test<int> test, LongWait... long_wait) {
    WaitEngine::back_off_until(SpinSite::once_wait, backoff, test, long_wait...);
};
template <class Kept>
using Progress = Body<Kept, std::uint64_t>;
template <class Kept>
struct Answer final {
    ::foundation::core::Option<Kept>& kept;
    KeepsOutbox operator()() const noexcept { return KeepsOutbox{"the check frees nothing"}; }
};
static_assert(backs_off_beside_v<> && backs_off_beside_v<Progress<int>, Answer<int>>);
static_assert(!backs_off_beside_v<Progress<View>, Answer<int>> && !backs_off_beside_v<Progress<int>, Answer<View>>
              && !backs_off_beside_v<MayThrow, Answer<int>>);
// A progress alone could sleep with no answer, so it fits no back-off.
static_assert(!backs_off_beside_v<Progress<int>> && !backs_off_beside_v<Progress<int>, Progress<int>>
              && !backs_off_beside_v<Answer<int>, Progress<int>>);

// Each step of a doze that can sleep takes a body that answers for the outbox: the proof of a
// flush, or the reason why there is none.  A body that gives nothing fits no step.
template <class Given>
concept DozesAfter = requires(Doze doze, NapWord const& word, Given (*before_sleep)() noexcept) {
    doze.step(before_sleep);
    doze.step_on(word, before_sleep);
    doze.sleep(kLongestDoze, before_sleep);
};
static_assert(DozesAfter<::foundation::alloc::OutboxFlushed> && DozesAfter<KeepsOutbox>);
static_assert(!DozesAfter<void> && !DozesAfter<bool> && !DozesAfter<ParkOutcome>);

// The counts of the signs: a shard is one cache line of eight counts of 8
// bytes, so SpinSite holds at most eight kinds, and each kind is a cell of
// the shard.  The kinds of a dense enum hold the values 0 to N - 1, each one
// time, so a value past the count or a value of two kinds fails here.  A
// ninth kind fails here too, and does not spill into the line of the next
// shard.
static_assert(::foundation::reflect::DenseEnum<SpinSite>);
static_assert(::foundation::reflect::enum_count<SpinSite> == kSpinSiteCount);
static_assert(kSpinSiteCount <= 8 && kSpinSiteCount * sizeof(std::uint64_t) <= 64);

}  // namespace foundation::os::detail::wait_engine_checks
