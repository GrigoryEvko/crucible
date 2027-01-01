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

// So does the body behind a gate.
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
static_assert(GateBody<Body> && GateBody<Changing>);
static_assert(!GateBody<Asks> && !GateBody<Gives> && !GateBody<MayThrow>);

// A barrier takes a closed gate and gives a settled one.  So a callable is no barrier, and the fence
// of the processor is one only for an owner that runs the same fence.
using Fenced = RecallGate<ProcessorLight>;
static_assert(!RecallBarrier<Body, Gate>);
static_assert(RecallBarrier<ProcessorFence, Fenced> && !RecallBarrier<ProcessorFence, Gate>);

// Only a barrier makes a settled gate, and it moves as a closed gate does.
static_assert(!std::is_constructible_v<SettledGate<Gate>, Gate::Closed&&>);
static_assert(!std::is_constructible_v<SettledGate<Gate>, Gate&>);
static_assert(std::is_nothrow_move_constructible_v<SettledGate<Gate>>);
static_assert(!std::is_copy_constructible_v<SettledGate<Gate>> && !std::is_move_assignable_v<SettledGate<Gate>>);
static_assert(!std::is_default_constructible_v<SettledGate<Gate>>);
static_assert(std::is_same_v<settled_gates_t<Gate>, SettledGate<Gate>>);
static_assert(std::is_same_v<settled_gates_t<Gate, Fenced>, Record<SettledGate<Gate>, SettledGate<Fenced>>>);

// The last step takes the settled gate by move, because it ends the right to it.  A closed gate has no
// last step.
template <class Right>
concept RunsLastStep = requires(Right right, Body body) { static_cast<Right>(right).recall(body); };
static_assert(RunsLastStep<SettledGate<Gate>&&> && !RunsLastStep<SettledGate<Gate>&>);
static_assert(!RunsLastStep<Gate::Closed&&> && !RunsLastStep<Gate::Closed&>);

// A gate starts open in a constant evaluation, so a constinit gate works before main.
constinit Gate gate_before_main{};

}  // namespace foundation::core::recall_gate_checks
