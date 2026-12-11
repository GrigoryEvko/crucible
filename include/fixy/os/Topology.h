#pragma once

// What the machine is: its caches, its cores, its packages, its NUMA
// nodes and its page size, read once from sysfs and held for the life of
// the process.
// Every figure a caller cannot read is a fallback that stands in for a
// measurement, deliberately above the conservative floors in
// WorkingSet.h, so an unmeasured host never reads as the smallest one.
//
// A NUMA node is named by its NumaNodeId, and node ids can be sparse: a
// host can have node0 and node2 and no node1.  Every NUMA accessor takes
// a node id and never uses it as a position.  A CPU is named by its
// CpuIndex, and a set of CPUs is an AffinityMask, whose walk gives the
// CpuIndex of each CPU one time, in increasing order
// (foundation/algebra/lattices/AffinityLattice.h).
//
// Each probe takes a context with Alloc, IO and Block, because it reads
// files and keeps the groups and the nodes in storage of the allocation
// door.  The load of the host facts of fixy/concurrent/ParallelismRule.h
// probes one time for each process and keeps the topology.  The body of
// the probe, with the sysfs reads and the parsers below, is in
// src/fixy/os/Topology.cpp in the library fixy, so an includer compiles
// none of it.  The probe reads through the file door and the directory
// door of foundation/os, with the tags of the context.

#include <fixy/Core.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/algebra/lattices/NumaNodeLattice.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace fixy::topology {

using ::foundation::algebra::lattices::AffinityMask;
using ::foundation::algebra::lattices::CpuIndex;
using ::foundation::algebra::lattices::NumaNodeId;

// The distance between two NUMA nodes, as the kernel writes it in the
// distance file of a node: 10 from a node to itself, and more for a node
// farther away.  The kernel keeps each distance in one byte.
struct NumaDistanceTag final {};
using NumaDistance = ::foundation::core::Id<NumaDistanceTag, std::uint8_t>;

// The largest count of NUMA nodes that a distance row names: one row entry
// for each concrete NumaNodeId.
inline constexpr std::size_t numa_node_capacity = 254;

// One distance row of a node, with one entry for each node of the host.
using NumaDistanceRow = FixedList<NumaDistance, numa_node_capacity>;

namespace topology_detail {

// Sysfs writes cache sizes with a K, M or G suffix, or none at all.  Zero on
// a parse failure.
[[nodiscard]] std::size_t parse_size_suffix_(TextView text) noexcept;

// Sysfs writes CPU sets as comma-separated singletons and inclusive ranges,
// as in "0-3,8-11,16".  The empty text is the empty set.  No value for a
// malformed text and for a CPU past the last CPU of a mask.
[[nodiscard]] Option<AffinityMask> parse_cpu_list_(TextView text) noexcept;

// One row of the NUMA distance matrix: numbers of one byte separated by
// spaces.  No value for a malformed text, for a number past one byte and for
// a row of more entries than nodes.
[[nodiscard]] Option<NumaDistanceRow> parse_distance_row_(TextView text) noexcept;

}  // namespace topology_detail

// The load of a topology reads sysfs, which can wait on the file system,
// keeps its groups and its nodes in storage of the allocation door, and the
// owner of the topology holds it from start-up.  So the context owns Init,
// Alloc, IO and Block.
template <typename Ctx>
concept CtxFitsTopologyLoad =
    ::foundation::effects::IsCtx<Ctx>
    && ::foundation::effects::CtxAdmits<
        Ctx, ::foundation::effects::Row<::foundation::effects::Effect::Init, ::foundation::effects::Effect::Alloc,
                                        ::foundation::effects::Effect::IO, ::foundation::effects::Effect::Block>>;

class Topology : public ::foundation::Pinned<Topology> {
public:
    // Where the facts of a topology come from.  CpuPastCapacity is the
    // refusal of a tree that names a CPU at or past cpu_capacity of
    // foundation/algebra/lattices/AffinityLattice.h: the topology then holds
    // the fallback values and no CPU, and never a cut set of the CPUs.
    // NodePastCapacity is the same refusal of a tree that names a node at or
    // past numa_node_capacity, which no NumaNodeId holds: no id is cut.
    enum class Source : std::uint8_t {
        Sysfs,
        Fallback,
        CpuPastCapacity,
        NodePastCapacity,
    };

    struct Snapshot {
        std::size_t l1d_per_core_bytes = 0;
        std::size_t l1i_per_core_bytes = 0;
        std::size_t l2_per_core_bytes = 0;
        std::size_t l3_instance_bytes = 0;
        std::size_t cache_line_bytes = 0;
        std::size_t num_cores = 0;
        std::size_t num_smt_threads = 0;
        std::size_t process_cpu_count = 0;
        std::size_t page_size_bytes = 0;
        std::size_t numa_nodes = 0;
        bool hugepage_2mb_available = false;
        Source source = Source::Fallback;
    };

    // These stand in for a measurement the probe could not take.  They
    // are not the conservative floors in WorkingSet.h and must not be
    // replaced by them: a floor is a lower bound, so using one here
    // would make every unmeasured machine look like the smallest
    // supported one, and a workload would read as larger than the cache
    // whenever it is not.  That biases the cost model toward splitting
    // work that did not need splitting, which is the regression the
    // no-regression rule forbids.  Each figure is therefore deliberately
    // above the matching floor, and the ordering below is what keeps it
    // that way.  The facts of fixy/concurrent/ParallelismRule.h before the
    // load of the host read them too.
    static constexpr std::size_t kFallbackL1d = 32 * 1024;
    static constexpr std::size_t kFallbackL2 = 1024 * 1024;
    static constexpr std::size_t kFallbackL3 = 32ULL * 1024 * 1024;
    static constexpr std::size_t kFallbackLine = 64;

    // The largest count of the characters of the vendor and of the model
    // of the CPU.  The brand of a CPU has 48 bytes, and a longer line of
    // /proc/cpuinfo reads as no value, so a cut text never reads as a name.
    static constexpr std::size_t cpu_text_capacity = 64;

    // The topology of this host, read from sysfs, for an owner that holds it
    // and lends it to the code that reads it, such as the warden.  Each call
    // reads sysfs again, so the owner calls it one time, at start-up.  The
    // reads take the tags IO and Block of the context, and the storage of the
    // groups and the nodes takes its tag Alloc.
    template <typename Ctx>
        requires CtxFitsTopologyLoad<Ctx>
    [[nodiscard, gnu::cold]] static Topology load(Ctx const& ctx) noexcept {
        return Topology{::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx),
                        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::IO>(ctx),
                        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Block>(ctx),
                        kSysfsRoot};
    }

    // A topology read from a sysfs tree under another root, for a test
    // that builds the tree it wants, for example one with sparse node
    // ids.  Only a context that owns the Test capability, Alloc, IO and
    // Block reaches it.
    template <typename Ctx>
        requires ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Test>
              && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Alloc>
              && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::IO>
              && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Block>
    [[nodiscard]] static Topology probe_tree(Ctx const& ctx, TextView sysfs_root) noexcept {
        return Topology{::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx),
                        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::IO>(ctx),
                        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Block>(ctx),
                        sysfs_root};
    }

    // The storage of the groups and the nodes goes back in
    // src/fixy/os/Topology.cpp, so no includer holds the code of the frees.
    ~Topology() noexcept;

    [[nodiscard]] Snapshot snapshot() const noexcept {
        return Snapshot{
            .l1d_per_core_bytes = l1d_,
            .l1i_per_core_bytes = l1i_,
            .l2_per_core_bytes = l2_,
            .l3_instance_bytes = l3_,
            .cache_line_bytes = line_,
            .num_cores = cores_,
            .num_smt_threads = threads_,
            .process_cpu_count = process_cpus_,
            .page_size_bytes = page_size_,
            .numa_nodes = numa_nodes(),
            .hugepage_2mb_available = hugepage_2mb_,
            .source = source_,
        };
    }

    [[nodiscard]] std::size_t l1d_per_core_bytes() const noexcept { return l1d_; }
    [[nodiscard]] std::size_t l1i_per_core_bytes() const noexcept { return l1i_; }
    [[nodiscard]] std::size_t l2_per_core_bytes() const noexcept { return l2_; }
    // The size of one L3 instance: the L3 of the first online CPU.  A host
    // with more than one L3 instance, such as a part with more than one
    // chiplet, has more L3 than this in total.  `l3_groups()` gives the
    // count of the instances.
    [[nodiscard]] std::size_t l3_instance_bytes() const noexcept { return l3_; }
    [[nodiscard]] std::size_t cache_line_bytes() const noexcept { return line_; }

    // Physical cores across every package, deduplicated on (package, core).
    [[nodiscard]] std::size_t num_cores() const noexcept { return cores_; }

    // Hardware threads the kernel reports online.  An offlined CPU keeps its
    // sysfs directory but does not count here, so this tracks hotplug and SMT
    // changes.  It is not the same question as `process_cpu_count()`, which
    // asks what this process is allowed to run on.
    [[nodiscard]] std::size_t num_smt_threads() const noexcept { return threads_; }

    // Threads per core, averaged over the machine and truncated.  On a part
    // with SMT disabled per core it is a floor, not a per-core fact: the
    // bench host with 8 of its 192 cores SMT-disabled reports 1, though 184
    // still carry two threads.  Read `l3_groups()` when the caller needs to
    // know whether one specific core has a sibling.
    [[nodiscard]] std::size_t smt_factor() const noexcept { return cores_ == 0 ? 1 : threads_ / cores_; }

    // The count of the CPUs of the process: the count of the affinity mask of
    // the thread group leader when the library loads (the CPUs of the process
    // in src/fixy/os/Topology.cpp).  A launcher such as taskset, or the cpuset
    // of a container, can make it fewer than the machine has.  A CPU quota
    // does not make it smaller, and a pin of a thread does not change it.
    // Thread-pool sizing and each parallelism decision read this and not the
    // core count, so no decision spreads past the CPUs of the process.
    [[nodiscard]] std::size_t process_cpu_count() const noexcept { return process_cpus_; }

    // Probed rather than assumed: it is 4 KB on most hosts but 16 KB on some
    // ARM ones.
    [[nodiscard]] std::size_t page_size_bytes() const noexcept { return page_size_; }

    // True when transparent hugepages are enabled, in either the always or the
    // ask-for-it mode.
    [[nodiscard]] bool hugepage_2mb_available() const noexcept { return hugepage_2mb_; }

    // The vendor and the model of the first CPU of /proc/cpuinfo, or the
    // empty text when the probe read none.
    [[nodiscard]] TextView cpu_vendor() const& noexcept { return cpu_vendor_.view(); }
    [[nodiscard]] TextView cpu_model_name() const& noexcept { return cpu_model_.view(); }
    void cpu_vendor() const&& = delete("the text names a member of a temporary topology");
    void cpu_model_name() const&& = delete("the text names a member of a temporary topology");

    // One entry per L3 instance: the hardware threads that share it, not the
    // physical cores, so a machine with symmetric multithreading names each
    // core more than once.  The groups keep the order in which a CPU first
    // names them.
    [[nodiscard]] View<AffinityMask const> l3_groups() const& noexcept {
        return l3_groups_.view()
            .window(0, l3_group_count_)
            .expect("the probe keeps at most one group for each CPU of the storage");
    }
    void l3_groups() const&& = delete("the View names the storage of a temporary topology");

    // The count of the hardware threads of the largest L3 group.  A host
    // whose sysfs names no L3 group reads as one group, so the count is then
    // each online CPU of the host.  Complexity: linear in the L3 groups.
    [[nodiscard]] std::size_t largest_l3_group_cpus() const noexcept;

    // The same data under the name a chiplet-based part invites: there one L3
    // bounds a die, where on a monolithic part it bounds a socket.
    [[nodiscard]] View<AffinityMask const> cache_clusters() const& noexcept { return l3_groups(); }
    void cache_clusters() const&& = delete("the View names the storage of a temporary topology");

    [[nodiscard]] std::size_t numa_nodes() const noexcept { return numa_node_ids_.size(); }

    // The node ids in ascending order.  They can be sparse.
    [[nodiscard]] View<NumaNodeId const> numa_node_ids() const& noexcept { return numa_node_ids_.view(); }
    void numa_node_ids() const&& = delete("the View names the storage of a temporary topology");

    // The distance between two nodes, each named by its node id.  No value
    // when an id names no node of this host, so an unknown node never reads
    // as local.  Complexity: linear in the nodes.
    [[nodiscard]] Option<NumaDistance> numa_distance(NumaNodeId from, NumaNodeId to) const noexcept;

    // The CPUs of one node, named by its node id.  The empty mask when the
    // id names no node of this host.  Complexity: linear in the nodes.
    [[nodiscard]] AffinityMask cores_on_node(NumaNodeId node) const noexcept;

    // The id of the node whose CPUs hold the CPU, or no value when no node
    // of this host holds it.  Complexity: linear in the nodes.
    [[nodiscard]] Option<NumaNodeId> numa_node_of_cpu(CpuIndex cpu) const noexcept;

    [[nodiscard]] Source source() const noexcept { return source_; }

    // One physical package of the host: a socket.  The id is the
    // physical_package_id that sysfs gives each CPU of the package, and the
    // ids can be sparse.  Each count is a count of the package alone.
    struct Package {
        std::size_t id = 0;
        // The online hardware threads of the package.
        std::size_t threads = 0;
        // The physical cores: the distinct core ids of the package.
        std::size_t cores = 0;
        // The L3 groups whose CPUs are CPUs of the package.
        std::size_t l3_groups = 0;
        // The NUMA nodes with at least one CPU of the package.
        std::size_t numa_nodes = 0;
    };

    // The largest count of packages that the probe reads.
    static constexpr std::size_t package_capacity = 64;

    // The packages in ascending order of id (the packages in
    // src/fixy/os/Topology.cpp).  Empty when sysfs names no CPU, and when
    // the probe refuses the facts of the packages: an L3 group or a NUMA
    // node with the CPUs of a package that the CPUs do not name, or more
    // than package_capacity packages.
    [[nodiscard]] View<Package const> packages() const noexcept {
        return ::foundation::core::detail::view_of_array_(packages_)
            .window(0, package_count_)
            .expect("the probe keeps at most package_capacity packages");
    }

    // The capacity of the text of the summary.  The summary of each host
    // fits it, and a report writes a text of this size with one system call.
    static constexpr std::size_t summary_capacity = 512;

    // Writes the summary of the topology into out, from its start: the
    // source, the CPU, the cores, the caches, the L3 groups, the NUMA nodes
    // and the memory, one subject on each line.  The view of the text, or
    // Full<char> with the first characters of the text in out.
    [[nodiscard]] Result<TextView, Full<char>> format_summary(FixedText<summary_capacity>& out) const noexcept;

    // Writes the summary to standard error through the sink write of the
    // Report family, with one system call, so the summary of one call
    // arrives whole when other threads write at the same time.
    void log_summary() const noexcept;

private:
    static_assert(kFallbackL1d < kFallbackL2 && kFallbackL2 < kFallbackL3);

    static constexpr TextView kSysfsRoot{"/sys"};

    std::size_t l1d_ = kFallbackL1d;
    std::size_t l1i_ = kFallbackL1d;  // L1i typically same as L1d
    std::size_t l2_ = kFallbackL2;
    std::size_t l3_ = kFallbackL3;
    std::size_t line_ = kFallbackLine;
    std::size_t cores_ = 1;
    std::size_t threads_ = 1;
    std::size_t process_cpus_ = 1;
    std::size_t page_size_ = 4096;
    bool hugepage_2mb_ = false;
    Source source_ = Source::Fallback;
    FixedText<cpu_text_capacity> cpu_vendor_{};
    FixedText<cpu_text_capacity> cpu_model_{};

    // The L3 groups: the first l3_group_count_ slots, with one slot for each
    // online CPU of the probe.
    HeapArray<AffinityMask> l3_groups_{};
    std::size_t l3_group_count_ = 0;

    // One entry per NUMA node, in ascending order of node id.  The node ids
    // and the CPUs are parallel: position i holds the id and the CPUs of one
    // node.  The distances are a square of rows, and the row of position i
    // starts at i times the count of the nodes.  A sysfs distance row lists
    // the distance to each online node in the same order, so a row also
    // indexes by position.  A lookup by id goes through numa_position_ and
    // never uses the id as a position.
    HeapArray<NumaNodeId> numa_node_ids_{};
    HeapArray<AffinityMask> cores_on_node_{};
    HeapArray<NumaDistance> numa_distance_{};

    // The packages of packages(): the first package_count_ slots.
    Package packages_[package_capacity]{};
    std::size_t package_count_ = 0;

    // The position of a node id, or no value for an id that names no node.
    // Complexity: linear in the nodes.
    [[nodiscard]] Option<std::size_t> numa_position_(NumaNodeId node) const noexcept;

    // Noexcept and total: any failure to read sysfs, however malformed, leaves
    // the defaults in place rather than propagating out.  Each read takes the
    // tags io and block of the context of the load, and the storage takes the
    // tag alloc.
    Topology(::foundation::effects::cap::Alloc alloc, ::foundation::effects::cap::IO io,
             ::foundation::effects::cap::Block block, TextView sysfs_root) noexcept;

    void probe_linux_(::foundation::effects::cap::Alloc alloc, ::foundation::effects::cap::IO io,
                      ::foundation::effects::cap::Block block, TextView sysfs_root) noexcept;
};

// The CPUs of the given node of the topology that the affinity mask allowed
// holds.  apply_affinity_to_mask of fixy/os/Sched.h pins a thread to the
// result, so the thread runs on the whole node, and on no CPU that its
// cpuset refuses.  A sentinel node and a node that the topology does not
// name add no CPU, and an empty result asks apply_affinity_to_mask for no
// pin.  Complexity: linear in the nodes, on the cold path of a pin.
[[nodiscard]] inline AffinityMask node_cpu_mask(Topology const& topology, NumaNodeId node,
                                                AffinityMask allowed) noexcept {
    return ::foundation::algebra::lattices::AffinityLattice::meet(allowed, topology.cores_on_node(node));
}

}  // namespace fixy::topology
