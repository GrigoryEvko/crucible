// The compile-time checks of fixy/os/Topology.h.

#include <fixy/os/Topology.h>

namespace fixy::topology {

static_assert(std::is_class_v<Topology>);
// A load gives the topology in a Result, so it moves.  A copy would allocate, and
// an assignment would end the storage that a View names.  Only a load makes one.
static_assert(!std::is_copy_constructible_v<Topology> && std::is_nothrow_move_constructible_v<Topology>);
static_assert(!std::is_copy_assignable_v<Topology> && !std::is_move_assignable_v<Topology>);
static_assert(!std::is_default_constructible_v<Topology>);

// A named topology lends its packages, and a temporary one does not.
template <class Owner>
concept LendsPackages = requires { std::declval<Owner>().packages(); };
static_assert(LendsPackages<Topology const&> && !LendsPackages<Topology>);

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

// The traits of one CPU take 8 bytes with no padding, and the traits of no
// file have no value.
static_assert(sizeof(CpuTraits) == 8);
static_assert(CpuTraits{}.core_type() == CoreType::Uniform && CpuTraits{}.capacity().is_none()
              && CpuTraits{}.preferred_rank().is_none());
static_assert(CpuTraits{CoreType::Efficiency, Option<CpuCapacity>::some(CpuCapacity{512}),
                        Option<PreferredRank>::some(PreferredRank{196})}
                  .capacity()
                  .is_some_and([](CpuCapacity held) noexcept { return held == CpuCapacity{512}; }));
static_assert(CpuTraits{CoreType::Efficiency, none, Option<PreferredRank>::some(PreferredRank{0})}
                  .preferred_rank()
                  .is_some_and([](PreferredRank held) noexcept { return held == PreferredRank{0}; }));

// A cache holds its mask, its size, its line, its level and its kind with no
// padding byte.
static_assert(sizeof(CacheGroup)
              == sizeof(AffinityMask) + sizeof(std::size_t) + sizeof(std::uint32_t) + sizeof(CacheLevel)
                     + sizeof(CacheKind));

}  // namespace fixy::topology
