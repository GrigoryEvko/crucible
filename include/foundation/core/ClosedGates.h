#pragma once

// A list of closed gates (foundation/core/RecallGate.h), each with a value beside it, for one
// barrier.
//
//   ClosedGates<Value, N, Gate>
//                       at most N closed gates of the type Gate.  A Value tells the caller whose
//                       gate it is
//   gates.append(value, std::move(closed))
//                       puts a closed gate behind the other ones.  A full list ends the process
//   gates.is_empty(), gates.is_full(), gates.size()
//   std::move(gates).try_settle_each(barrier, body)
//                       runs the barrier of the process one time, and then gives each gate to
//                       body as a SettledGate, with its value, in the order of the list.  False
//                       for a refused barrier: no body runs, and each gate opens with the end of
//                       the list
//   std::move(gates).settle_each(barrier, body)
//                       the same with the fence of the processor, for gates whose owners run that
//                       fence, or with the barrier of a test
//   std::move(gates).open_each()
//                       opens each gate with no barrier.  The list can hold none
//
// Why
//   A barrier of the process interrupts each CPU that runs a thread of the process.  So a caller
//   with many gates closes all of them and runs one barrier.  The count of the gates is known at
//   run time, so the variadic settle of a barrier does not fit.
//
// Proof
//   Each gate of the list closed before its append, and the barrier runs behind the last append.
//   A body that captures the list by a reference is refused (HoldsNoLinearValue of
//   foundation/Linear.h), so no walk appends to its own list.  A count that changes on another way
//   ends the process.
//   The walks take only the three barriers that GateBarrierDoor befriends, so no callable takes
//   the place of one.
//
//   The list holds gates or none, so it carries the annotation sum of foundation/Linear.h.  Each
//   build refuses a list that ends with its gates, and a second walk of one list.
//
// Storage
//   A walk reads the list in the frame of its caller and copies no list.  An entry is the value and
//   the address of a gate, with no code at its end, so an append costs two stores and the count.

#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/core/Choice.h>
#include <foundation/core/List.h>
#include <foundation/core/RecallGate.h>

#include <concepts>
#include <cstddef>
#include <type_traits>

namespace foundation::core {

// A value beside a closed gate: its copy is a copy of bytes and its end runs no code.  A taken
// entry holds the default value.
template <class Value>
concept GateValue = std::is_object_v<Value> && std::is_trivially_copyable_v<Value> && !std::is_const_v<Value>
                 && std::is_nothrow_default_constructible_v<Value>;

// A gate whose owner runs the fence of the processor.
template <class Gate>
concept ProcessorLightGate = std::same_as<Gate, RecallGate<ProcessorLight, SlotSpread::together>>
                          || std::same_as<Gate, RecallGate<ProcessorLight, SlotSpread::a_line_each>>;

// A body of a walk over settled gates.  It takes the value and the gate, and it gives the gate to
// its last step or opens it.
template <class Body, class Value, class Gate>
concept SettledGateBody = ::foundation::linear::LentNothrowCallTo<void, Body&, Value, SettledGate<Gate>>;

template <GateValue Value, std::size_t N, class Gate = RecallGate<>>
class ClosedGates;

// The door of a list to the gates that it holds.  ClosedGate and GateBarrierDoor befriend it, and
// a home owner row of utils/rule-table.txt keeps this definition in this header.  The invariant:
// the list calls settle_ only behind a barrier that ran after the append of the gate.
class GateListDoor final : ::foundation::NoObject<GateListDoor> {
    template <GateValue Value, std::size_t N, class Gate>
    friend class ClosedGates;

    template <class Gate>
    [[nodiscard]] static Gate* take_(ClosedGate<Gate>&& closed) noexcept {
        Gate* const gate = closed.gate_;
        CRUCIBLE_FATAL_INVARIANT(gate != nullptr);
        closed.gate_ = nullptr;
        return gate;
    }
    template <class Gate>
    [[nodiscard]] static SettledGate<Gate> settle_(Gate& gate) noexcept {
        return GateBarrierDoor::settle_(ClosedGate<Gate>{gate});
    }
    // The end of a closed gate opens it.
    template <class Gate>
    static void open_(Gate& gate) noexcept {
        ClosedGate<Gate> const closed{gate};
    }
};

template <GateValue Value, std::size_t N, class Gate>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::sum{}]] ClosedGates final {
public:
    [[= ::foundation::linear::empties{}]] constexpr ClosedGates() noexcept = default;
    ClosedGates(ClosedGates const&) = delete("one recall opens its gate one time");
    ClosedGates& operator=(ClosedGates const&) = delete("one recall opens its gate one time");
    // Complexity: one move for each entry.
    ClosedGates(ClosedGates&& other) noexcept : entries_{static_cast<FixedList<Entry, N>&&>(other.entries_)} {
        other.entries_.clear();
    }
    ClosedGates& operator=(ClosedGates&&) = delete("a list of closed gates keeps its gates for its life");
    ~ClosedGates() {
        if (!is_empty()) [[unlikely]]
            open_rest_();
    }

    // Complexity: O(1).
    [[= ::foundation::linear::fills{}]] void append(Value value, ClosedGate<Gate>&& closed) & noexcept {
        static_cast<void>(entries_.append(Entry{value, GateListDoor::take_(static_cast<ClosedGate<Gate>&&>(closed))})
                              .expect("the caller asks is_full before an append"));
    }

    [[= ::foundation::linear::tests_empty{}]] [[nodiscard]] bool is_empty() const noexcept {
        return entries_.size() == 0;
    }
    [[nodiscard]] bool is_full() const noexcept { return entries_.size() == N; }
    [[nodiscard]] std::size_t size() const noexcept { return entries_.size(); }

    // The walks.  The first one is false when the kernel or a filter of the system calls refuses the
    // barrier, and no body runs then.  Complexity: one barrier, and one call of body for each gate.
    template <class Barrier, SettledGateBody<Value, Gate> Body>
        requires std::same_as<Barrier, ::foundation::os::ProcessBarrier>
    [[= ::foundation::linear::needs_full{}]] [[nodiscard]]
    CRUCIBLE_INLINE bool try_settle_each(Barrier const& barrier, Body&& body) && noexcept {
        std::size_t const count = count_before_barrier_();
        // A refused barrier opens each gate at the end of the list, which comes with the frame of the caller.
        if (barrier.try_run().is_err()) return false;
        walk_(count, body);
        return true;
    }
    template <SettledGateBody<Value, Gate> Body>
    [[= ::foundation::linear::needs_full{}]] void settle_each(ProcessorFence const& barrier, Body&& body) && noexcept
        requires ProcessorLightGate<Gate>
    {
        std::size_t const count = count_before_barrier_();
        barrier.run();
        walk_(count, body);
    }
    template <class Run, SettledGateBody<Value, Gate> Body>
    [[= ::foundation::linear::needs_full{}]] void settle_each(::foundation::TestGateBarrier<Run> const& barrier,
                                                              Body&& body) && noexcept {
        std::size_t const count = count_before_barrier_();
        barrier.run();
        walk_(count, body);
    }

    // Complexity: one store for each gate.
    void open_each() && noexcept {
        open_rest_();
        entries_.clear();
    }

private:
    struct Entry final {
        Value value{};
        // Null after the gate went to the body, and after it opened.
        Gate* gate = nullptr;
    };

    [[nodiscard]] std::size_t count_before_barrier_() const noexcept {
        std::size_t const count = entries_.size();
        CRUCIBLE_FATAL_INVARIANT(count != 0);
        return count;
    }

    // The entry at the position, which keeps no gate after it.  So no second walk gets the gate again.
    [[nodiscard]] Entry take_(std::size_t position) noexcept {
        Index<N> const index = Index<N>::check(position).expect("a position below the count is below N");
        return entries_.exchange(index, Entry{Value{}, nullptr});
    }

    // Gives the count gates to body, behind the barrier that ran after their appends.
    template <class Body>
    CRUCIBLE_INLINE void walk_(std::size_t count, Body& body) noexcept {
        for (std::size_t position = 0; position != count; ++position) {
            Entry const entry = take_(position);
            CRUCIBLE_FATAL_INVARIANT(entry.gate != nullptr);
            ::foundation::linear::call_lent(body, Value{entry.value}, GateListDoor::settle_(*entry.gate));
        }
        CRUCIBLE_FATAL_INVARIANT(entries_.size() == count);
        entries_.clear();
    }

    CRUCIBLE_COLD void open_rest_() noexcept {
        for (std::size_t position = 0; position < entries_.size(); ++position) {
            Gate* const gate = take_(position).gate;
            if (gate != nullptr) GateListDoor::open_(*gate);
        }
    }

    FixedList<Entry, N> entries_{};
};

}  // namespace foundation::core
