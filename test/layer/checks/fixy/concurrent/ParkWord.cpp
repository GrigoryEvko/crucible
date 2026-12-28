// The compile-time checks of the waits of fixy/concurrent/EventCount.h, of
// fixy/os/SpinBudget.h and of fixy/concurrent/ParkWord.h.

#include <fixy/concurrent/ParkWord.h>

#include <fixy/Ctx.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/os/SpinBudget.h>
#include <foundation/core/Region.h>

namespace fixy::concurrent::detail::wait_capture_checks {

// Each form of a wait asks StoresNoBorrowOutside of its condition.  A condition
// that captures by reference an Option of a View can keep a View past the wait,
// so each form refuses it.  The same condition with an Option of a number passes.
// A condition takes no object, or the object that the wait lends.
template <class Kept>
struct Condition {
    ::foundation::core::Option<Kept>& kept;
    bool operator()(auto&... /*lent*/) const noexcept { return true; }
};
using KeepsAView = Condition<::foundation::core::View<int const>>;
using KeepsANumber = Condition<int>;

using Ctx = ::fixy::BgLoadCtx;
using Policy = SpinThenPark<1000>;
using Nondet = ::foundation::effects::cap::Nondet;
using ::fixy::futex::Deadline;
using ::fixy::time::SpinDeadline;
using ::foundation::os::WakePosition;
using ::foundation::os::WakeWord;

template <class Body>
concept Waits = requires(Ctx ctx, EventCount events, Body body) { wait_for<Policy>(ctx, events, body); };
template <class Body>
concept WaitsWithAnObject =
    requires(Ctx ctx, EventCount events, Body body, int lent) { wait_for<Policy>(ctx, events, lent, body); };
template <class Body>
concept WaitsToADeadline =
    requires(Ctx ctx, EventCount events, Body body, Deadline end) { wait_for<Policy>(ctx, events, body, end); };
template <class Body>
concept WaitsInAGroup = requires(Ctx ctx, GroupEventCount events, Body body) { wait_for<Policy>(ctx, events, body); };
template <class Body>
concept Spins = requires(Nondet nondet, SpinDeadline end, Body body) { ::fixy::time::spin_until(nondet, end, body); };
template <class Body>
concept SpinsWithAnObject = requires(Nondet nondet, SpinDeadline end, Body body, int lent) {
    ::fixy::time::spin_until(nondet, end, body, lent);
};
static_assert(Waits<KeepsANumber> && !Waits<KeepsAView>);
static_assert(WaitsWithAnObject<KeepsANumber> && !WaitsWithAnObject<KeepsAView>);
static_assert(WaitsToADeadline<KeepsANumber> && !WaitsToADeadline<KeepsAView>);
static_assert(WaitsInAGroup<KeepsANumber> && !WaitsInAGroup<KeepsAView>);
static_assert(Spins<KeepsANumber> && !Spins<KeepsAView>);
static_assert(SpinsWithAnObject<KeepsANumber> && !SpinsWithAnObject<KeepsAView>);

// The three parks of a word, and of the parker of a word of another owner.
template <class Body>
concept Parks = requires(Ctx ctx, ParkWord const& word, Body body) { word.park_unless(ctx, body); };
template <class Body>
concept ParksToADeadline =
    requires(Ctx ctx, ParkWord const& word, Deadline end, Body body) { word.park_unless_until(ctx, end, body); };
template <class Body>
concept ParksAtAPosition = requires(Ctx ctx, ParkWord const& word, Body body) {
    word.park_at(ctx, WakePosition{0}, ::foundation::core::none, body);
};
template <class Body>
concept ParkerParks = requires(Ctx ctx, WordParker const& parker, WakeWord const& word, Body body) {
    parker.park_unless(ctx, word, body);
};
template <class Body>
concept ParkerParksToADeadline = requires(Ctx ctx, WordParker const& parker, WakeWord const& word, Deadline end,
                                          Body body) { parker.park_unless_until(ctx, word, end, body); };
template <class Body>
concept ParkerParksAtAPosition = requires(Ctx ctx, WordParker const& parker, WakeWord const& word, Body body) {
    parker.park_at(ctx, word, WakePosition{0}, ::foundation::core::none, body);
};
static_assert(Parks<KeepsANumber> && !Parks<KeepsAView>);
static_assert(ParksToADeadline<KeepsANumber> && !ParksToADeadline<KeepsAView>);
static_assert(ParksAtAPosition<KeepsANumber> && !ParksAtAPosition<KeepsAView>);
static_assert(ParkerParks<KeepsANumber> && !ParkerParks<KeepsAView>);
static_assert(ParkerParksToADeadline<KeepsANumber> && !ParkerParksToADeadline<KeepsAView>);
static_assert(ParkerParksAtAPosition<KeepsANumber> && !ParkerParksAtAPosition<KeepsAView>);

}  // namespace fixy::concurrent::detail::wait_capture_checks
