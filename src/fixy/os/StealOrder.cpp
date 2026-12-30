// The build of the steal order of a pool from the topology of its host (StealOrder of fixy/os/Topology.h).

#include <fixy/os/Topology.h>

#include <foundation/core/Convert.h>
#include <foundation/core/Region.h>
#include <foundation/core/Sort.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace fixy::topology {

namespace {

// The levels of the key of a steal order, from coarse to fine: the package,
// the coarse middle level, the fine middle level and the core.
inline constexpr std::size_t kLevelCount = 4;

// The bits of each field of the key of a worker.  The CPU takes the low ten
// bits, the core and the two middle levels eleven bits each, and the package
// seven bits, so the key fits in 50 bits.
inline constexpr unsigned kCpuBits = 10;
inline constexpr unsigned kSlotBits = 11;

// The field of one level of a worker, and whether the worker has the fact of
// the level.  A level that the order drops has the field 0 for each worker.
struct LevelField {
    std::uint64_t value = 0;
    bool is_known = false;
};

// The field of a slot, or the field of no fact.
template <class Slot>
[[nodiscard]] LevelField field_of(Option<Slot> const& slot) noexcept {
    LevelField field{};
    for (Slot const held : slot) {
        field = LevelField{.value = held.raw(), .is_known = true};
    }
    return field;
}

// The field of a node, or the field of no fact.
[[nodiscard]] LevelField field_of_node(Option<NumaNodeId> node) noexcept {
    for (NumaNodeId const held : node) {
        return LevelField{.value = wrapping_narrow<std::uint8_t>(held.raw()), .is_known = true};
    }
    return LevelField{};
}

// The fields of the levels of one worker, from coarse to fine.
using LevelFields = FixedArray<LevelField, kLevelCount>;

// The fields of a worker in the level order: the package, the coarse middle
// level, the fine middle level and the core.  LevelsCross drops the L3 level.
[[nodiscard]] LevelFields fields_of(CpuFacts const& facts, LevelOrder order) noexcept {
    LevelField const node = field_of_node(facts.node());
    LevelField const l3 = field_of(facts.l3());
    LevelField const dropped{.value = 0, .is_known = true};
    LevelField const coarse = order == LevelOrder::NodeInL3 ? l3 : node;
    LevelField const fine = order == LevelOrder::L3InNode ? l3 : order == LevelOrder::NodeInL3 ? node : dropped;
    return LevelFields{field_of(facts.package()), coarse, fine, field_of(facts.core())};
}

// The key of a worker: its fields from coarse to fine and its CPU.  A field of
// no fact takes the largest value of its bits, so it sorts last.
[[nodiscard]] std::uint64_t key_of(LevelFields const& fields, CpuIndex cpu) noexcept {
    std::uint64_t key = 0;
    for (LevelField const& field : fields) {
        std::uint64_t const largest = (std::uint64_t{1} << kSlotBits) - 1;
        key = (key << kSlotBits) | (field.is_known ? field.value : largest);
    }
    return (key << kCpuBits) | cpu.raw();
}

// True when two workers share each level from the coarsest to level, and
// each of them has the fact of each such level.
[[nodiscard]] bool is_same_prefix(LevelFields const& left, LevelFields const& right, std::size_t level) noexcept {
    std::size_t position = 0;
    for (Index<kLevelCount> const each : LevelFields::indices()) {
        if (position > level) break;
        LevelField const& one = left.at(each);
        LevelField const& two = right.at(each);
        if (!one.is_known || !two.is_known || one.value != two.value) return false;
        ++position;
    }
    return true;
}

// The ring that the level of a ring names: the core, the two middle levels in
// the level order, the package and all.  LevelsCross drops the fine level, so
// its range is the range of the node, and it names the node.
[[nodiscard]] StealRingNames ring_names_of(LevelOrder order) noexcept {
    CpuDistance const coarse = order == LevelOrder::NodeInL3 ? CpuDistance::L3Group : CpuDistance::Node;
    CpuDistance const fine = order == LevelOrder::L3InNode ? CpuDistance::L3Group : CpuDistance::Node;
    return StealRingNames{CpuDistance::Sibling, fine, coarse, CpuDistance::Package, CpuDistance::Remote};
}

}  // namespace

StealOrder::StealOrder(::foundation::effects::cap::Alloc alloc, Topology const& topology,
                       AffinityMask const& workers) noexcept {
    bool const is_refused = topology.source() == Topology::Source::CpuPastCapacity
                         || topology.source() == Topology::Source::NodePastCapacity;
    if (is_refused) return;
    AffinityMask const known = ::foundation::algebra::lattices::AffinityLattice::meet(workers, topology.online_cpus());
    std::size_t const count = known.popcount();

    // The keys of the workers, sorted, give the order.
    HeapArray<std::uint64_t> keys = mint_heap_array(
        alloc, HeapCount<std::uint64_t>::expect_fits(count, "at most cpu_capacity workers fit a layout"),
        std::uint64_t{0});
    std::size_t filled = 0;
    for (CpuIndex const cpu : known) {
        CpuFacts const facts = topology.facts_of(cpu).expect("a CPU of the online CPUs has facts");
        keys.set(filled, key_of(fields_of(facts, topology.level_order()), cpu));
        ++filled;
    }
    HeapArray<std::uint64_t> scratch = mint_heap_array(alloc, HeapCount<std::uint64_t>::of(keys), std::uint64_t{0});
    keys = ::foundation::core::with_mut(std::move(keys), [&scratch](auto elements) noexcept {
        scratch = ::foundation::core::with_mut(std::move(scratch), [&elements](auto room) noexcept {
            ::foundation::core::sort_stably(std::move(elements), std::move(room), ::foundation::core::Ascending{})
                .expect("a sort of the keys with a scratch of the same count");
        });
    });

    ring_names_ = ring_names_of(topology.level_order());
    order_ = mint_heap_array(
        alloc, HeapCount<CpuIndex>::expect_fits(count, "at most cpu_capacity workers fit a layout"), CpuIndex{0});
    position_of_cpu_ = mint_heap_array(
        alloc, HeapCount<std::uint16_t>::constant<::foundation::algebra::lattices::cpu_capacity>(), CpuFacts::kNoSlot);
    HeapArray<LevelFields> fields = mint_heap_array(
        alloc, HeapCount<LevelFields>::expect_fits(count, "at most cpu_capacity workers fit a layout"), LevelFields{});
    std::size_t position = 0;
    for (std::uint64_t const key : keys.view()) {
        CpuIndex const cpu{wrapping_narrow<std::uint32_t>(key & ((std::uint64_t{1} << kCpuBits) - 1))};
        order_.set(position, cpu);
        position_of_cpu_.set(cpu.raw(), wrapping_narrow<std::uint16_t>(position));
        fields.set(position, fields_of(topology.facts_of(cpu).expect("a worker has facts"), topology.level_order()));
        ++position;
    }

    // The range of each level of each worker: the run of the workers around
    // it that share each level up to that one.  The low ends come from a walk
    // up the order, and the high ends from a walk down it.  Rings run from the
    // core, level 3, to the package, level 0, and the last ring is all.
    rings_ = mint_heap_array(
        alloc, HeapCount<StealRings>::expect_fits(count, "at most cpu_capacity workers fit a layout"), StealRings{});
    View<LevelFields const> const all = fields.view();
    for (std::size_t level = 0; level < kLevelCount; ++level) {
        Index<steal_ring_count> const ring =
            Index<steal_ring_count>::check(kLevelCount - 1 - level).expect("a level names one of the first four rings");
        std::uint16_t low = 0;
        for (std::size_t index = 0; index < count; ++index) {
            bool const is_run = index > 0
                             && is_same_prefix(*all.get(index - 1).expect("the walk stays in the order"),
                                               *all.get(index).expect("the walk stays in the order"), level);
            if (!is_run) low = wrapping_narrow<std::uint16_t>(index);
            StealRings rings = *rings_.view().get(index).expect("the walk stays in the order");
            rings.low.set(ring, low);
            rings_.set(index, rings);
        }
        std::uint16_t high = wrapping_narrow<std::uint16_t>(count);
        for (std::size_t index = count; index > 0; --index) {
            bool const is_run = index < count
                             && is_same_prefix(*all.get(index - 1).expect("the walk stays in the order"),
                                               *all.get(index).expect("the walk stays in the order"), level);
            if (!is_run) high = wrapping_narrow<std::uint16_t>(index);
            StealRings rings = *rings_.view().get(index - 1).expect("the walk stays in the order");
            rings.high.set(ring, high);
            rings_.set(index - 1, rings);
        }
    }
    Index<steal_ring_count> const last =
        Index<steal_ring_count>::check(steal_ring_count - 1).expect("the ring of all workers");
    for (std::size_t index = 0; index < count; ++index) {
        StealRings rings = *rings_.view().get(index).expect("the walk stays in the order");
        rings.low.set(last, std::uint16_t{0});
        rings.high.set(last, wrapping_narrow<std::uint16_t>(count));
        rings_.set(index, rings);
    }
}

}  // namespace fixy::topology
