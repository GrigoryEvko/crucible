// The compile-time checks of foundation/core/RecallGate.h.

#include <foundation/core/RecallGate.h>

#include <type_traits>
#include <utility>

namespace foundation::core::recall_gate_checks {

using Gate = RecallGate<>;
using Spread = RecallGate<CompilerBarrier, SlotSpread::a_line_each>;

// The two marks stand side by side, or each on a line of its own.
static_assert(sizeof(Gate) == 8 && sizeof(Spread) == 128 && alignof(Spread) == 64);

// Two threads hold references to a gate, so it neither copies nor moves.  A closed gate
// moves, and it does not copy.
static_assert(!std::is_copy_constructible_v<Gate> && !std::is_move_constructible_v<Gate>);
static_assert(std::is_nothrow_move_constructible_v<Gate::Closed> && !std::is_copy_constructible_v<Gate::Closed>);
static_assert(!std::is_move_assignable_v<Gate::Closed> && !std::is_default_constructible_v<Gate::Closed>);

// Only try_close makes a closed gate.
static_assert(!std::is_constructible_v<Gate::Closed, Gate&>);

// A side of the fence gives nothing and throws nothing.
struct Throws final {
    static void run() {}
};
struct Counts final {
    static int run() noexcept { return 0; }
};
static_assert(RecallLight<CompilerBarrier> && !RecallLight<Throws> && !RecallLight<Counts> && !RecallLight<int>);

// So do the barrier of a recall and the body behind a gate.
struct Body final {
    void operator()() const noexcept {}
};
struct Changing final {
    void operator()() noexcept {}
};
struct Asks final {
    void operator()(int) const noexcept {}
};
struct Gives final {
    int operator()() const noexcept { return 0; }
};
struct MayThrow final {
    void operator()() const {}
};
static_assert(GateBody<Body> && GateBody<Changing> && RecallBarrier<Body> && !RecallBarrier<Changing>);
static_assert(!GateBody<Asks> && !GateBody<Gives> && !GateBody<MayThrow>);

// The last step takes the closed gate by move, because it ends the right to it.
template <class Closed>
concept RunsLastStep = requires(Closed closed, Body body) { static_cast<Closed>(closed).recall(body); };
static_assert(RunsLastStep<Gate::Closed&&> && !RunsLastStep<Gate::Closed&>);

// A gate starts open in a constant evaluation, so a constinit gate works before main.
constinit Gate gate_before_main{};

}  // namespace foundation::core::recall_gate_checks
