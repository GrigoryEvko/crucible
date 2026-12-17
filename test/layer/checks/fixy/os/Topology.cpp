// The compile-time checks of fixy/os/Topology.h.

#include <fixy/os/Topology.h>

namespace fixy::topology {

static_assert(std::is_class_v<Topology>);
// The address of the singleton is the identity of the probed data, so it
// neither copies nor moves.
static_assert(!std::is_copy_constructible_v<Topology>);
static_assert(!std::is_move_constructible_v<Topology>);

// The facts of one CPU take 8 bytes, so the map of each CPU id of a mask takes
// 8 KB.
static_assert(sizeof(CpuFacts) == 8);
static_assert(::foundation::algebra::lattices::cpu_capacity * sizeof(CpuFacts) == 8192);

// The facts of no file have no value, and a slot below the sentinel keeps its
// position.
static_assert(CpuFacts{}.core().is_none() && CpuFacts{}.l3().is_none() && CpuFacts{}.package().is_none());
static_assert(CpuFacts{}.node().is_none() && CpuFacts{}.isolation() == Isolation::Shared
              && CpuFacts{}.tick() == Tick::Periodic);
static_assert(CpuFacts{Option<CoreSlot>::some(CoreSlot{CpuFacts::kNoSlot - 1}), none, none,
                       Option<NumaNodeId>::some(NumaNodeId::constant<253>()), Isolation::Isolated, Tick::NohzFull}
                  .core()
                  .is_some_and([](CoreSlot const& slot) noexcept { return slot.raw() == CpuFacts::kNoSlot - 1; }));
static_assert(CpuFacts{none, none, none, Option<NumaNodeId>::some(NumaNodeId::constant<3>()), Isolation::Isolated,
                       Tick::NohzFull}
                  .tick()
              == Tick::NohzFull);

// The byte of the node keeps each node below kMaxNumaNodes, and the facts of
// no node read no node.
static_assert(CpuFacts{none, none, none, Option<NumaNodeId>::some(NumaNodeId::constant<253>()), Isolation::Shared,
                       Tick::Periodic}
                  .node()
                  .is_some_and([](NumaNodeId node) noexcept { return node == NumaNodeId::constant<253>(); }));
static_assert(CpuFacts{none, none, none, none, Isolation::Shared, Tick::Periodic}.node().is_none());

}  // namespace fixy::topology
