// The compile-time checks of the waits of fixy/concurrent/EventCount.h, of
// fixy/os/SpinBudget.h, of fixy/concurrent/PairLatch.h and of
// fixy/concurrent/ParkWord.h: the bodies that each one refuses, and the correct
// bodies that each one takes.

#include <fixy/concurrent/ParkWord.h>

#include <fixy/Ctx.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/PairLatch.h>
#include <fixy/os/SpinBudget.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/List.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/os/WaitEngine.h>

#include <utility>

namespace fixy::concurrent::detail::wait_capture_checks {

namespace core = ::foundation::core;
using Ctx = ::fixy::BgLoadCtx;
using Policy = SpinThenPark<1000>;
using Nondet = ::foundation::effects::cap::Nondet;
using ::fixy::futex::Deadline;
using ::fixy::time::SpinDeadline;
using ::foundation::os::WaitBudget;
using ::foundation::os::WaitEngine;
using ::foundation::os::WakePosition;
using ::foundation::os::WakeWord;

// Each form of a wait.  Body is a type that a door deduces: a plain type for an rvalue,
// and an lvalue reference for a body that the caller names.
template <class Body>
inline constexpr bool waits_v =
    requires(Ctx ctx, EventCount events, Body&& body) { wait_for<Policy>(ctx, events, static_cast<Body&&>(body)); };
template <class Body>
inline constexpr bool waits_with_an_object_v = requires(Ctx ctx, EventCount events, Body&& body, int lent) {
    wait_for<Policy>(ctx, events, lent, static_cast<Body&&>(body));
};
template <class Body>
inline constexpr bool waits_to_a_deadline_v = requires(Ctx ctx, EventCount events, Body&& body, Deadline end) {
    wait_for<Policy>(ctx, events, static_cast<Body&&>(body), end);
};
template <class Body>
inline constexpr bool waits_in_a_group_v = requires(Ctx ctx, GroupEventCount events, Body&& body) {
    wait_for<Policy>(ctx, events, static_cast<Body&&>(body));
};
template <class Body>
inline constexpr bool spins_v = requires(Nondet nondet, SpinDeadline end, Body&& body) {
    ::fixy::time::spin_until(nondet, end, static_cast<Body&&>(body));
};
template <class Body>
inline constexpr bool spins_with_an_object_v = requires(Nondet nondet, SpinDeadline end, Body&& body, int lent) {
    ::fixy::time::spin_until(nondet, end, static_cast<Body&&>(body), lent);
};
template <class Body>
inline constexpr bool polls_v =
    requires(Ctx ctx, PairLatch latch, Body&& body) { latch.template wait<Policy>(ctx, static_cast<Body&&>(body)); };

// The three parks of a word, and of the parker of a word of another owner.
template <class Body>
inline constexpr bool parks_v =
    requires(Ctx ctx, ParkWord const& word, Body&& body) { word.park_unless(ctx, static_cast<Body&&>(body)); };
template <class Body>
inline constexpr bool parks_to_a_deadline_v = requires(Ctx ctx, ParkWord const& word, Deadline end, Body&& body) {
    word.park_unless_until(ctx, end, static_cast<Body&&>(body));
};
template <class Body>
inline constexpr bool parks_at_a_position_v = requires(Ctx ctx, ParkWord const& word, Body&& body) {
    word.park_at(ctx, WakePosition{0}, core::none, static_cast<Body&&>(body));
};
template <class Body>
inline constexpr bool parks_briefly_v = requires(Ctx ctx, ParkWord const& word, BriefDeadline end, Body&& body) {
    word.park_at_briefly(ctx, WakePosition{0}, end, static_cast<Body&&>(body));
};
template <class Body>
inline constexpr bool parker_parks_briefly_v =
    requires(Ctx ctx, WordParker const& parker, WakeWord const& word, BriefDeadline end, Body&& body) {
        parker.park_at_briefly(ctx, word, WakePosition{0}, end, static_cast<Body&&>(body));
    };
template <class Body>
inline constexpr bool parker_parks_v = requires(Ctx ctx, WordParker const& parker, WakeWord const& word, Body&& body) {
    parker.park_unless(ctx, word, static_cast<Body&&>(body));
};
template <class Body>
inline constexpr bool parker_parks_to_a_deadline_v =
    requires(Ctx ctx, WordParker const& parker, WakeWord const& word, Deadline end, Body&& body) {
        parker.park_unless_until(ctx, word, end, static_cast<Body&&>(body));
    };
template <class Body>
inline constexpr bool parker_parks_at_a_position_v =
    requires(Ctx ctx, WordParker const& parker, WakeWord const& word, Body&& body) {
        parker.park_at(ctx, word, WakePosition{0}, core::none, static_cast<Body&&>(body));
    };

// A condition that captures by reference an Option of a View can keep a View past the
// wait, so each form refuses it.  The same condition with an Option of a number passes.
// A condition takes no object, or the object that the wait lends.
template <class Kept>
struct Condition {
    core::Option<Kept>& kept;
    bool operator()(auto&... /*lent*/) const noexcept { return true; }
};
using KeepsAView = Condition<core::View<int const>>;
using KeepsANumber = Condition<int>;
static_assert(waits_v<KeepsANumber> && !waits_v<KeepsAView>);
static_assert(waits_with_an_object_v<KeepsANumber> && !waits_with_an_object_v<KeepsAView>);
static_assert(waits_to_a_deadline_v<KeepsANumber> && !waits_to_a_deadline_v<KeepsAView>);
static_assert(waits_in_a_group_v<KeepsANumber> && !waits_in_a_group_v<KeepsAView>);
static_assert(spins_v<KeepsANumber> && !spins_v<KeepsAView>);
static_assert(spins_with_an_object_v<KeepsANumber> && !spins_with_an_object_v<KeepsAView>);
static_assert(polls_v<KeepsANumber> && !polls_v<KeepsAView>);
static_assert(parks_v<KeepsANumber> && !parks_v<KeepsAView>);
static_assert(parks_to_a_deadline_v<KeepsANumber> && !parks_to_a_deadline_v<KeepsAView>);
static_assert(parks_at_a_position_v<KeepsANumber> && !parks_at_a_position_v<KeepsAView>);
static_assert(parks_briefly_v<KeepsANumber> && !parks_briefly_v<KeepsAView>);
static_assert(parker_parks_briefly_v<KeepsANumber> && !parker_parks_briefly_v<KeepsAView>);
static_assert(parker_parks_v<KeepsANumber> && !parker_parks_v<KeepsAView>);
static_assert(parker_parks_to_a_deadline_v<KeepsANumber> && !parker_parks_to_a_deadline_v<KeepsAView>);
static_assert(parker_parks_at_a_position_v<KeepsANumber> && !parker_parks_at_a_position_v<KeepsAView>);

// A brief park takes a brief deadline alone: no deadline of an unknown distance, no Option and
// no none.  So a park with no near end always takes the heavy side of its fence.  Only a read
// of the clock makes a brief deadline, and its bound is a range of the type.
template <class End>
inline constexpr bool ends_a_brief_park_v = requires(Ctx ctx, ParkWord const& word, End end, KeepsANumber body) {
    word.park_at_briefly(ctx, WakePosition{0}, end, static_cast<KeepsANumber&&>(body));
};
static_assert(ends_a_brief_park_v<BriefDeadline>);
static_assert(!ends_a_brief_park_v<Deadline> && !ends_a_brief_park_v<core::Option<Deadline>>
              && !ends_a_brief_park_v<core::Option<BriefDeadline>> && !ends_a_brief_park_v<core::NoValue>);
static_assert(!std::is_constructible_v<BriefDeadline, Deadline> && !std::is_default_constructible_v<BriefDeadline>);
static_assert(BriefDeadline::Bound::hi == 1000000 && BriefDeadline::Bound::check(1000001).is_none());

// An rvalue that holds a View by value and writes it in its call keeps the View for its
// next call.  So each form that calls its body many times refuses it, and a park, which
// calls its check one time, takes it.
[[maybe_unused]] inline auto keeps_a_view_of_its_own() noexcept {
    return [kept = core::View<int const>{}](auto&... /*lent*/) mutable noexcept {
        kept = core::View<int const>{};
        return kept.size() == 0;
    };
}
using KeepsItsOwnView = decltype(keeps_a_view_of_its_own());
static_assert(!waits_v<KeepsItsOwnView> && !waits_with_an_object_v<KeepsItsOwnView>
              && !waits_to_a_deadline_v<KeepsItsOwnView> && !waits_in_a_group_v<KeepsItsOwnView>
              && !spins_v<KeepsItsOwnView> && !spins_with_an_object_v<KeepsItsOwnView> && !polls_v<KeepsItsOwnView>);
static_assert(parks_v<KeepsItsOwnView> && !parks_v<KeepsItsOwnView&>);

// The correct bodies of usual shapes: each wait, the wait engine and a park take them as an
// rvalue and as a named body.
template <class Kept>
[[maybe_unused]] auto capture_by_reference(Kept& kept) noexcept {
    return [&kept]() noexcept { return sizeof(kept) != 0; };
}
template <class Kept>
[[maybe_unused]] auto capture_by_value(Kept kept) noexcept {
    return [kept]() noexcept { return sizeof(kept) != 0; };
}
[[maybe_unused]] inline auto count_its_calls() noexcept {
    return [turn = 0]() mutable noexcept { return ++turn == 3; };
}
struct WordBrand final {};
using WordRef = core::Ref<core::Atomic<int>, WordBrand>;
struct OwnerWithARef {
    core::Atomic<int> word{0};
    WordRef other;
    [[nodiscard]] auto read_as_const() const noexcept {
        return [this]() noexcept { return word.load_acquire() == 1; };
    }
};
struct HoldsAView {
    core::View<int const> seen;
    bool operator()() const noexcept { return seen.size() == 0; }
};
template <class Body>
inline constexpr bool spins_in_the_engine_v =
    requires(WaitBudget budget, Body& body, ::foundation::os::ParkOutcome (*&park)() noexcept) {
        WaitEngine::spin_then_park(budget, body, park);
    };
template <class Body>
inline constexpr bool is_taken_by_name_v =
    waits_v<Body&> && spins_v<Body&> && polls_v<Body&> && parks_v<Body&> && spins_in_the_engine_v<Body>;
template <class Body>
inline constexpr bool is_taken_v =
    waits_v<Body> && spins_v<Body> && polls_v<Body> && parks_v<Body> && is_taken_by_name_v<Body>;
template <class Kept>
using ByReference = decltype(capture_by_reference(std::declval<Kept&>()));
template <class Kept>
using ByValue = decltype(capture_by_value(std::declval<Kept>()));
static_assert(is_taken_v<ByReference<core::Atomic<int>>> && is_taken_v<ByReference<int>>);
static_assert(is_taken_v<ByReference<core::Option<core::Box<int>>>>
              && is_taken_v<ByReference<core::FixedList<int, 8>>>);
static_assert(is_taken_v<ByReference<core::View<int const> const>> && is_taken_v<ByValue<core::View<int const>>>);
static_assert(is_taken_v<ByReference<WordRef const>> && is_taken_v<ByValue<WordRef>>);
static_assert(is_taken_v<decltype(count_its_calls())>);
static_assert(is_taken_v<decltype(std::declval<OwnerWithARef const&>().read_as_const())>);
// A functor with a View and a const call.  Each wait that calls its body many times runs
// the const call, so it takes the functor as an rvalue and as a named body.  A functor with
// a second call that is not const, such as a claim of a word beside a look at it, can mean
// the second call, so each wait refuses it (repeat_body_t of foundation/core/DoorGates.h).
// A named const object of it states the const call.  The wait engine and a park take each
// named functor only as a const object.
struct HasASecondCall {
    core::View<int const> seen;
    bool operator()() const noexcept { return seen.size() == 0; }
    bool operator()() noexcept { return seen.size() == 0; }
};
template <class Body>
inline constexpr bool is_taken_many_times_v =
    waits_v<Body> && spins_v<Body> && polls_v<Body> && waits_v<Body&> && spins_v<Body&> && polls_v<Body&>;
static_assert(is_taken_many_times_v<HoldsAView> && !waits_v<HasASecondCall> && !waits_v<HasASecondCall&>);
static_assert(!spins_v<HasASecondCall> && !spins_v<HasASecondCall&> && !polls_v<HasASecondCall>);
static_assert(parks_v<HoldsAView> && !parks_v<HoldsAView&> && !spins_in_the_engine_v<HoldsAView>);
static_assert(is_taken_by_name_v<HoldsAView const> && is_taken_by_name_v<HasASecondCall const>);

// The caller reads a part of a park after the park.  So each park refuses a part that can
// keep a View, with a call or with none, also in a private member that only a function of
// the class writes, and in an array of callables.
template <class Part>
inline constexpr bool parks_with_a_part_v = requires(Ctx ctx, ParkWord const& word, Deadline end, Part& part) {
    word.park_unless(ctx, [](auto& /*part*/) noexcept { return true; }, part);
    word.park_unless_until(ctx, end, [](auto& /*part*/) noexcept { return true; }, part);
    word.park_at(ctx, WakePosition{0}, core::none, [](auto& /*part*/) noexcept { return true; }, part);
};
template <class Seen>
class Stage {
    Seen seen_{};
    int polls_ = 0;

public:
    [[nodiscard]] bool poll() noexcept { return ++polls_ == 1 && seen_.size() == 0; }
};
static_assert(!parks_with_a_part_v<KeepsAView> && !parks_with_a_part_v<KeepsAView const>);
static_assert(!parks_with_a_part_v<KeepsItsOwnView> && !parks_with_a_part_v<core::CallRef<bool() noexcept> const>);
static_assert(!parks_with_a_part_v<HoldsAView> && !parks_with_a_part_v<core::Option<core::View<int const>>>);
static_assert(!parks_with_a_part_v<Stage<core::View<int const>>> && !parks_with_a_part_v<KeepsAView[2]>);
template <class Part>
inline constexpr bool parks_briefly_with_a_part_v =
    requires(Ctx ctx, ParkWord const& word, BriefDeadline end, Part& part) {
        word.park_at_briefly(ctx, WakePosition{0}, end, [](auto& /*part*/) noexcept { return true; }, part);
    };
static_assert(parks_briefly_with_a_part_v<int> && parks_briefly_with_a_part_v<HoldsAView const>);
static_assert(!parks_briefly_with_a_part_v<HoldsAView> && !parks_briefly_with_a_part_v<KeepsItsOwnView>);
// A class with no name has the shape of a lambda, and its members are open to each reader.
struct HoldsAPartWithNoName {
    struct {
        core::View<int const> seen{};
        bool operator()() const noexcept { return seen.size() == 0; }
    } open{};
    class {
        core::View<int const> seen_{};

    public:
        bool operator()() const noexcept { return seen_.size() == 0; }
        void clear() noexcept { seen_ = core::View<int const>{}; }
    } closed{};
};
static_assert(!parks_with_a_part_v<decltype(HoldsAPartWithNoName::open)>
              && !parks_with_a_part_v<decltype(HoldsAPartWithNoName::closed)>);
static_assert(parks_with_a_part_v<decltype(HoldsAPartWithNoName::open) const>);
// A class that derives from the class of a part can hold a View, and the part does not show
// it.  So a class with a virtual function is no part, also as const.
class AsksItsHeir {
    int polls_ = 0;

public:
    [[nodiscard]] virtual bool ask() noexcept { return ++polls_ == 1; }

protected:
    ~AsksItsHeir() = default;
};
static_assert(!parks_with_a_part_v<AsksItsHeir> && !parks_with_a_part_v<AsksItsHeir const>);
// The cures of the refusal: a const part, a View that is a const member, and only the part
// that the check changes.  A lambda whose call is const can hold a View by value.
static_assert(parks_with_a_part_v<HoldsAView const> && parks_with_a_part_v<core::Option<core::View<int const>> const>);
static_assert(parks_with_a_part_v<Stage<core::View<int const> const>> && parks_with_a_part_v<int>);
static_assert(parks_with_a_part_v<ByValue<core::View<int const>>> && parks_with_a_part_v<KeepsANumber>);
static_assert(parks_with_a_part_v<decltype(count_its_calls())> && parks_with_a_part_v<core::Option<core::Box<int>>>);

// A CallRef hides the captures of its callable, so no wait takes one: as an rvalue, as a
// named body, as a const one, or in a capture.
using Erased = core::CallRef<bool() noexcept>;
template <class Body>
inline constexpr bool is_taken_somewhere_v =
    waits_v<Body> || waits_to_a_deadline_v<Body> || waits_in_a_group_v<Body> || spins_v<Body> || polls_v<Body>
    || parks_v<Body> || parks_to_a_deadline_v<Body> || parks_at_a_position_v<Body> || parks_briefly_v<Body>;
static_assert(!is_taken_somewhere_v<Erased> && !is_taken_somewhere_v<Erased&> && !is_taken_somewhere_v<Erased const&>);
static_assert(!is_taken_somewhere_v<ByReference<Erased const>>);
static_assert(!spins_in_the_engine_v<Erased> && !spins_in_the_engine_v<Erased const>);

// A wait can wrap its body in a closure of its own and give that one to a second wait.  A
// question about that closure would refuse a correct body, and no check above reads the
// inside of a wait.  So the compiler builds each wait here, with a body that holds a View
// by value.
[[maybe_unused]] static void wait_with_a_view(Ctx const& ctx, Nondet nondet, EventCount& events, GroupEventCount& group,
                                              PairLatch& latch, ParkWord const& word, Deadline const& end,
                                              SpinDeadline const& spin_end, core::View<int const> seen) noexcept {
    auto const is_empty = [seen](auto&... /*lent*/) noexcept { return seen.size() == 0; };
    int lent = 0;
    wait_for<Policy>(ctx, events, is_empty);
    wait_for<Policy>(ctx, events, lent, is_empty);
    static_cast<void>(wait_for<Policy>(ctx, events, is_empty, end));
    wait_for<Policy>(ctx, group, is_empty);
    static_cast<void>(::fixy::time::spin_until(nondet, spin_end, is_empty));
    latch.wait<Policy>(ctx, is_empty);
    static_cast<void>(word.park_unless(ctx, is_empty));
}

}  // namespace fixy::concurrent::detail::wait_capture_checks
