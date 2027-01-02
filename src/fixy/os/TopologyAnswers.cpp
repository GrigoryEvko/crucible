// The answers of a loaded topology (fixy/os/Topology.h): the look-ups of its
// maps, the distance of two CPUs, and the text of its summary.  They read the
// members that the probe of src/fixy/os/Topology.cpp wrote, and they read no file.
// The end of a topology is here too, so no includer holds the code of its frees.

#include <fixy/os/Topology.h>

#include <foundation/core/Algorithms.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>

#include <cstddef>
#include <cstdint>

namespace fixy::topology {

Option<CacheGroup> topology_detail::find_cache_(View<CacheGroup const> caches, CpuIndex cpu, CacheLevel level,
                                                CacheKind kind) noexcept {
    Option<CacheGroup> unified{};
    for (CacheGroup const& group : caches) {
        if (group.level != level || !group.cpus.holds(cpu)) continue;
        if (group.kind == kind) return Option<CacheGroup>::some(group);
        if (group.kind == CacheKind::Unified && unified.is_none()) unified = Option<CacheGroup>::some(group);
    }
    return unified;
}

// The members free their storage after this empty body.
Topology::~Topology() noexcept {}

namespace {

// The size characters at first of a probed text of the topology, or "?"
// when the probe read none.
[[nodiscard]] TextView probed_text(TextView text) noexcept {
    if (text.size() == 0) return TextView{"?"};
    return text;
}

// The name of a source of the facts of a topology, for the summary.
[[nodiscard]] TextView source_name(Topology::Source source) noexcept {
    if (source == Topology::Source::Sysfs) return TextView{"Sysfs"};
    if (source == Topology::Source::CpuPastCapacity) return TextView{"CpuPastCapacity"};
    if (source == Topology::Source::NodePastCapacity) return TextView{"NodePastCapacity"};
    return TextView{"Fallback"};
}

// True when the two CPUs have the same slot of one level.  A CPU that lacks
// the slot matches no CPU.
template <class Slot>
[[nodiscard]] bool is_same_slot(Option<Slot> const& left, Option<Slot> const& right) noexcept {
    return left.is_some_and([&right](Slot const& slot) noexcept {
        return right.is_some_and([&slot](Slot const& other) noexcept { return other == slot; });
    });
}

}  // namespace

Result<TextView, Full<char>> Topology::format_summary(FixedText<summary_capacity>& out) const noexcept {
    return format(out,
                  "fixy::Topology(source={}):\n"
                  "  CPU:    vendor=\"{}\" model=\"{}\"\n"
                  "  Cores:  physical={} smt_threads={} smt_factor={} process_allowed={}\n"
                  "  Caches: l1d={} KB l1i={} KB l2={} KB l3={} MB line={}\n"
                  "  Groups: l3_clusters={} largest_l3_group_cpus={}\n"
                  "  NUMA:   nodes={}\n"
                  "  Memory: page_size={} B hugepage_2mb={}\n",
                  source_name(source_), probed_text(cpu_vendor_.view()), probed_text(cpu_model_.view()), cores_,
                  threads_, smt_factor(), process_cpus_, l1d_ / 1024, l1i_ / 1024, l2_ / 1024, l3_ / (1024 * 1024),
                  line_, l3_group_count_, largest_l3_group_cpus(), numa_nodes(), page_size_,
                  hugepage_2mb_ ? TextView{"yes"} : TextView{"no"});
}

void Topology::log_summary() const noexcept {
    // A truncated summary keeps its first characters in the text, and the
    // report writes them.
    FixedText<summary_capacity> text{};
    static_cast<void>(format_summary(text));
    report(Sink::Err, "{}", text.view());
}

std::size_t Topology::largest_l3_group_cpus() const noexcept {
    std::size_t largest = 0;
    for (AffinityMask const& group : l3_groups()) {
        largest = ::foundation::core::max(largest, std::size_t{group.popcount()});
    }
    return largest == 0 ? threads_ : largest;
}

Option<std::size_t> Topology::numa_position_(NumaNodeId node) const noexcept {
    std::size_t position = 0;
    for (NumaNodeId const held : numa_node_ids_.view()) {
        if (held == node) return Option<std::size_t>::some(position);
        ++position;
    }
    return none;
}

Option<NumaDistance> Topology::numa_distance(NumaNodeId from, NumaNodeId to) const noexcept {
    std::size_t const count = numa_node_ids_.size();
    for (std::size_t const from_position : numa_position_(from)) {
        for (std::size_t const to_position : numa_position_(to)) {
            return Option<NumaDistance>::some(*numa_distance_.view()
                                                   .get(from_position * count + to_position)
                                                   .expect("the distances hold a row of each node for each node"));
        }
    }
    return none;
}

AffinityMask Topology::cores_on_node(NumaNodeId node) const noexcept {
    for (std::size_t const position : numa_position_(node)) {
        return *cores_on_node_.view().get(position).expect("the CPUs hold an entry for each node");
    }
    return AffinityMask{};
}

Option<NumaNodeId> Topology::numa_node_of_cpu(CpuIndex cpu) const noexcept {
    for (CpuFacts const& facts : facts_of(cpu)) {
        return facts.node();
    }
    return none;
}

Option<CpuFacts> Topology::facts_of(CpuIndex cpu) const noexcept {
    if (!online_.holds(cpu)) return none;
    return Option<CpuFacts>::some(*facts_.view().get(cpu.raw()).expect("a CPU of a mask has an entry of the map"));
}

Option<CacheGroup> Topology::cache_of(CpuIndex cpu, CacheLevel level, CacheKind kind) const noexcept {
    return topology_detail::find_cache_(cache_groups_.view(), cpu, level, kind);
}

Option<DieSlot> Topology::die_of(CpuIndex cpu) const noexcept {
    if (!online_.holds(cpu) || cpu.raw() >= die_of_cpu_.size()) return none;
    std::uint16_t const slot = *die_of_cpu_.view().get(cpu.raw()).expect("the test above bounds the CPU");
    if (slot == CpuFacts::kNoSlot) return none;
    return Option<DieSlot>::some(DieSlot{slot});
}

AffinityMask Topology::siblings_of(CpuIndex cpu) const noexcept {
    AffinityMask siblings{};
    for (CpuFacts const& facts : facts_of(cpu)) {
        for (CoreSlot const core : facts.core()) {
            AffinityMask const& group = *core_masks_.view().get(core.raw()).expect("a core slot names an SMT group");
            for (CpuIndex const other : group) {
                if (other == cpu) continue;
                siblings = ::foundation::algebra::lattices::AffinityLattice::join(
                    siblings, ::foundation::algebra::lattices::mask_of_cpu(other).value_or(AffinityMask{}));
            }
        }
    }
    return siblings;
}

CpuDistance Topology::distance_of(CpuIndex from, CpuIndex to) const noexcept {
    Option<CpuFacts> const left = facts_of(from);
    Option<CpuFacts> const right = facts_of(to);
    if (left.is_none() || right.is_none()) return CpuDistance::Remote;
    if (from == to) return CpuDistance::Same;
    CpuFacts const one = Option<CpuFacts>{left}.expect("the test above found the facts");
    CpuFacts const two = Option<CpuFacts>{right}.expect("the test above found the facts");
    if (is_same_slot(one.core(), two.core())) return CpuDistance::Sibling;
    bool const is_same_l3 = is_same_slot(one.l3(), two.l3());
    bool const is_same_node = one.node().is_some() && one.node() == two.node();
    if (level_order_ == LevelOrder::L3InNode) {
        if (is_same_l3) return CpuDistance::L3Group;
        if (is_same_node) return CpuDistance::Node;
    } else {
        if (is_same_node) return CpuDistance::Node;
        if (is_same_l3) return CpuDistance::L3Group;
    }
    if (is_same_slot(one.package(), two.package())) return CpuDistance::Package;
    return CpuDistance::Remote;
}

Option<CpuTraits> CoreTraits::traits_of(CpuIndex cpu) const noexcept {
    if (!cpus_.holds(cpu) || cpu.raw() >= traits_.size()) return none;
    return Option<CpuTraits>::some(*traits_.view().get(cpu.raw()).expect("the test above bounds the CPU"));
}

}  // namespace fixy::topology
