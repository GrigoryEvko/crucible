#pragma once

// The barrier of a test for the gate of foundation/core/RecallGate.h.
//
//   TestGateBarrier{test, run}  a barrier that runs run() in the place of a real one, and
//                               settles the closed gates behind it
//
// Reason
//   Three kinds of tests need a barrier that is no barrier:
//     - a test on one thread, and a thread that holds the owner still: no processor can have
//       a store in flight, so no barrier is necessary
//     - a test that acts in the middle of a recall, between the close and the last step
//     - a search of the memory model that leaves the fence out, and finds the lost store
//   No code that ships may skip the barrier.  So the constructor takes the Test context of
//   foundation/effects/Effect.h, which only its testing door makes, and the rule owners
//   refuses that door in a unit that ships.
//
// This header is in the layer F1_rest of utils/rule-table.txt, above foundation/effects.

#include <foundation/Linear.h>
#include <foundation/core/RecallGate.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace foundation {

template <class Run>
class TestGateBarrier final {
public:
    constexpr explicit TestGateBarrier(::foundation::effects::Test const& /*test*/, Run run) noexcept
        : run_{static_cast<Run&&>(run)} {}

    void run() const noexcept
        requires ::foundation::core::GateBody<Run const>
    {
        ::foundation::linear::call_lent(run_);
    }

    template <class... Gates>
        requires(sizeof...(Gates) > 0) && ::foundation::core::GateBody<Run const>
    [[nodiscard]] ::foundation::core::settled_gates_t<Gates...>
    settle(::foundation::core::ClosedGate<Gates>&&... closed) const noexcept {
        ::foundation::linear::call_lent(run_);
        return ::foundation::core::GateBarrierDoor::settle_(std::move(closed)...);
    }

private:
    Run run_;
};

}  // namespace foundation
