// The compile-time checks of foundation/core/ClosedGates.h.

#include <foundation/core/ClosedGates.h>

#include <type_traits>
#include <utility>

namespace foundation::core::closed_gates_checks {

using Gate = RecallGate<>;
using Gates = ClosedGates<int, 4>;

// No second list holds a gate of the first one.
static_assert(!std::is_copy_constructible_v<Gates> && !std::is_move_assignable_v<Gates>);
static_assert(std::is_nothrow_move_constructible_v<Gates>);
static_assert(std::is_nothrow_default_constructible_v<Gates>);

// A value is a copy of bytes with a default.
struct WithEnd final {
    ~WithEnd() {}
};
struct NoDefault final {
    explicit NoDefault(int) noexcept {}
};
static_assert(GateValue<int> && !GateValue<int const> && !GateValue<int&>);
static_assert(!GateValue<WithEnd> && !GateValue<NoDefault>);

// A body takes the value and the settled gate, and it throws nothing.
struct Visits final {
    void operator()(int, SettledGate<Gate> settled) const noexcept { std::move(settled).open(); }
};
struct TakesClosed final {
    void operator()(int, Gate::Closed) const noexcept {}
};
struct MayThrow final {
    void operator()(int, SettledGate<Gate> settled) const { std::move(settled).open(); }
};
static_assert(SettledGateBody<Visits, int, Gate> && !SettledGateBody<TakesClosed, int, Gate>);
static_assert(!SettledGateBody<MayThrow, int, Gate>);

// Only a barrier that the door of a settled gate befriends walks a list.  The fence of the processor is one only
// for owners that run the same fence.
struct RunsNothing final {
    static void run() noexcept {}
    void operator()() const noexcept {}
};
template <class List, class Barrier>
concept SettlesBehind = requires(List&& list, Barrier const& barrier, Visits const& visit) {
    static_cast<List&&>(list).settle_each(barrier, visit);
};
template <class List, class Barrier>
concept TriesToSettleBehind = requires(List&& list, Barrier const& barrier, Visits const& visit) {
    static_cast<List&&>(list).try_settle_each(barrier, visit);
};
struct VisitsFenced final {
    void operator()(int, SettledGate<RecallGate<ProcessorLight>> settled) const noexcept { std::move(settled).open(); }
};
static_assert(!SettlesBehind<Gates, RunsNothing> && !TriesToSettleBehind<Gates, RunsNothing>);
static_assert(!SettlesBehind<Gates, ProcessorFence> && !TriesToSettleBehind<Gates, ProcessorFence>);
using FencedGates = ClosedGates<int, 4, RecallGate<ProcessorLight>>;
static_assert(requires(FencedGates&& list, VisitsFenced const& visit) {
    static_cast<FencedGates&&>(list).settle_each(ProcessorFence{}, visit);
});

// A walk takes the list by move, because it gives each gate away.
template <class List>
concept OpensEach = requires(List list) { static_cast<List>(list).open_each(); };
static_assert(OpensEach<Gates&&> && !OpensEach<Gates&>);

}  // namespace foundation::core::closed_gates_checks
