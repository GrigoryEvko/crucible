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
#include <fixy/os/CpuList.h>
#include <fixy/os/ThpMode.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/alloc/Layout.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/NumaNode.h>

#include <cstddef>
#include <cstdint>

namespace fixy::topology {

using ::foundation::algebra::lattices::AffinityMask;
using ::foundation::algebra::lattices::CpuIndex;
using ::foundation::os::kMaxNumaNodes;
using ::foundation::os::NumaNodeId;

// The distance between two NUMA nodes, as the kernel writes it in the
// distance file of a node: 10 from a node to itself, and more for a node
// farther away.  The kernel keeps each distance in one byte.
struct NumaDistanceTag final {};
using NumaDistance = ::foundation::core::Id<NumaDistanceTag, std::uint8_t>;

// One distance row of a node, with one entry for each node of the host: at
// most kMaxNumaNodes entries, one for each NumaNodeId.
using NumaDistanceRow = FixedList<NumaDistance, kMaxNumaNodes>;

// The position of a core in the table of the SMT groups of a topology, of an
// L3 group in l3_groups(), and of a package in packages().  A slot is a
// position, not an id of the kernel.
struct CoreSlotTag final {};
using CoreSlot = ::foundation::core::Id<CoreSlotTag, std::uint16_t>;
struct L3SlotTag final {};
using L3Slot = ::foundation::core::Id<L3SlotTag, std::uint16_t>;
struct PackageSlotTag final {};
using PackageSlot = ::foundation::core::Id<PackageSlotTag, std::uint16_t>;

// Whether isolcpus took a CPU from the scheduler, and whether nohz_full
// stopped its periodic tick.
enum class Isolation : std::uint8_t {
    Shared,
    Isolated,
};
enum class Tick : std::uint8_t {
    Periodic,
    NohzFull,
};

// The facts of one online CPU in 8 bytes: its core, its L3 group, its
// package, its NUMA node and two flags.  A fact that no file of sysfs gave
// has no value, and never a default value.  The three slots keep 0xFFFF as
// "no value" in private, behind the Option of each accessor.
class CpuFacts {
public:
    // The position that no table of a topology reaches: a table holds at
    // most cpu_capacity entries.
    static constexpr std::uint16_t kNoSlot = 0xFFFF;

    constexpr CpuFacts() noexcept = default;

    constexpr CpuFacts(Option<CoreSlot> core, Option<L3Slot> l3, Option<PackageSlot> package, Option<NumaNodeId> node,
                       Isolation isolation, Tick tick) noexcept
        : core_{raw_of_(std::move(core))},
          l3_{raw_of_(std::move(l3))},
          package_{raw_of_(std::move(package))},
          node_{node_raw_of_(std::move(node))},
          flags_{wrapping_narrow<std::uint8_t>((isolation == Isolation::Isolated ? kIsolatedBit : 0U)
                                               | (tick == Tick::NohzFull ? kNohzFullBit : 0U))} {}

    [[nodiscard]] constexpr Option<CoreSlot> core() const noexcept { return slot_of_<CoreSlot>(core_); }
    [[nodiscard]] constexpr Option<L3Slot> l3() const noexcept { return slot_of_<L3Slot>(l3_); }
    [[nodiscard]] constexpr Option<PackageSlot> package() const noexcept { return slot_of_<PackageSlot>(package_); }

    // The node of the CPU, or no node when no node lists it.
    [[nodiscard]] constexpr Option<NumaNodeId> node() const noexcept { return NumaNodeId::check(node_); }

    [[nodiscard]] constexpr Isolation isolation() const noexcept {
        return (flags_ & kIsolatedBit) != 0 ? Isolation::Isolated : Isolation::Shared;
    }
    [[nodiscard]] constexpr Tick tick() const noexcept {
        return (flags_ & kNohzFullBit) != 0 ? Tick::NohzFull : Tick::Periodic;
    }

    [[nodiscard]] friend constexpr bool operator==(CpuFacts const&, CpuFacts const&) noexcept = default;

private:
    static constexpr std::uint8_t kIsolatedBit = 1;
    static constexpr std::uint8_t kNohzFullBit = 2;

    // A slot keeps its position below kNoSlot, so a position never reads as
    // no value.
    template <class Slot>
    [[nodiscard]] static constexpr std::uint16_t raw_of_(Option<Slot> slot) noexcept {
        std::uint16_t raw = kNoSlot;
        for (Slot const held : slot) {
            CRUCIBLE_FATAL_INVARIANT(held.raw() != kNoSlot);
            raw = held.raw();
        }
        return raw;
    }

    template <class Slot>
    [[nodiscard]] static constexpr Option<Slot> slot_of_(std::uint16_t raw) noexcept {
        if (raw == kNoSlot) return none;
        return Option<Slot>::some(Slot{raw});
    }

    // A node keeps its number below kMaxNumaNodes, so a node never reads as
    // no node.
    [[nodiscard]] static constexpr std::uint8_t node_raw_of_(Option<NumaNodeId> node) noexcept {
        std::uint8_t raw = kNoNode;
        for (NumaNodeId const held : node) {
            raw = wrapping_narrow<std::uint8_t>(held.raw());
        }
        return raw;
    }

    // The byte of no node: kMaxNumaNodes, which no node holds.
    static constexpr std::uint8_t kNoNode = static_cast<std::uint8_t>(kMaxNumaNodes);

    std::uint16_t core_ = kNoSlot;
    std::uint16_t l3_ = kNoSlot;
    std::uint16_t package_ = kNoSlot;
    std::uint8_t node_ = kNoNode;
    std::uint8_t flags_ = 0;
};

// The kind of one cache: the data half or the instruction half of a level, or
// one cache for both, as sysfs writes the type of a cache index.
enum class CacheKind : std::uint16_t {
    Data,
    Instruction,
    Unified,
};

// The level of a cache: 1 for the cache next to a core, and more for a cache
// farther from it.
struct CacheLevelTag final {};
using CacheLevel = ::foundation::core::Id<CacheLevelTag, std::uint16_t>;

// One cache of the host: its level, its kind, its size, its line, and the
// online CPUs that share it.  The caches of one level can differ, as on a part
// with stacked cache on one of its dies, so each cache keeps its own size.
struct CacheGroup {
    AffinityMask cpus{};
    std::size_t size_bytes = 0;
    std::uint32_t line_bytes = 0;
    CacheLevel level{0};
    CacheKind kind = CacheKind::Unified;
};

// The position of a die in dies().  A slot is a position, not an id of the
// kernel.
struct DieSlotTag final {};
using DieSlot = ::foundation::core::Id<DieSlotTag, std::uint16_t>;

// Where the dies of a topology come from: the die lists of sysfs, or the L3
// groups when sysfs gives no die list, so each L3 group is then a die.
enum class DieSource : std::uint8_t {
    Sysfs,
    L3Groups,
};

// The type of a core on a host with more than one type: a performance core or
// an efficiency core.  Uniform on a host whose sysfs names no type.
enum class CoreType : std::uint16_t {
    Uniform,
    Performance,
    Efficiency,
};

// The capacity of a CPU that the kernel gives on a host of mixed cores, such
// as an aarch64 part: 1024 for the largest core, and less for a smaller one.
struct CpuCapacityTag final {};
using CpuCapacity = ::foundation::core::Id<CpuCapacityTag, std::uint16_t>;

// The rank of a core in the order of preference of the firmware: a core of a
// higher rank runs at a higher clock.
struct PreferredRankTag final {};
using PreferredRank = ::foundation::core::Id<PreferredRankTag, std::uint32_t>;

// The traits of one online CPU in 8 bytes: the type of its core, its capacity
// and its preferred rank.  A trait that no file of sysfs gave has no value.
class CpuTraits {
public:
    // The values that no file gives, behind the Option of each accessor.
    static constexpr std::uint16_t kNoCapacity = 0xFFFF;
    static constexpr std::uint32_t kNoRank = 0xFFFFFFFF;

    constexpr CpuTraits() noexcept = default;

    // A capacity of kNoCapacity and a rank of kNoRank read as no value, so the
    // probe passes no such value.
    constexpr CpuTraits(CoreType type, Option<CpuCapacity> capacity, Option<PreferredRank> rank) noexcept
        : rank_{raw_rank_(rank)}, capacity_{raw_capacity_(capacity)}, type_{type} {}

    [[nodiscard]] constexpr CoreType core_type() const noexcept { return type_; }
    [[nodiscard]] constexpr Option<CpuCapacity> capacity() const noexcept {
        if (capacity_ == kNoCapacity) return none;
        return Option<CpuCapacity>::some(CpuCapacity{capacity_});
    }
    [[nodiscard]] constexpr Option<PreferredRank> preferred_rank() const noexcept {
        if (rank_ == kNoRank) return none;
        return Option<PreferredRank>::some(PreferredRank{rank_});
    }

    [[nodiscard]] friend constexpr bool operator==(CpuTraits const&, CpuTraits const&) noexcept = default;

private:
    [[nodiscard]] static constexpr std::uint32_t raw_rank_(Option<PreferredRank> const& rank) noexcept {
        std::uint32_t raw = kNoRank;
        for (PreferredRank const held : rank) {
            raw = held.raw();
        }
        return raw;
    }
    [[nodiscard]] static constexpr std::uint16_t raw_capacity_(Option<CpuCapacity> const& capacity) noexcept {
        std::uint16_t raw = kNoCapacity;
        for (CpuCapacity const held : capacity) {
            raw = held.raw();
        }
        return raw;
    }

    std::uint32_t rank_ = kNoRank;
    std::uint16_t capacity_ = kNoCapacity;
    CoreType type_ = CoreType::Uniform;
};

// How near two CPUs are: the finest level of the topology that holds both.
// Same is one CPU, Sibling is one core, L3Group is one L3 cache, Node is one
// NUMA node and Package is one socket.  Remote shares none of them, and a
// fact that a CPU lacks never matches, so an unknown answer reads as far.
// The order from near to far is the level order of the topology
// (Topology::level_order): on a host whose node holds each of its L3 groups
// it is the order of the enum, and on a host whose L3 group holds more than
// one node, Node comes before L3Group.
enum class CpuDistance : std::uint8_t {
    Same,
    Sibling,
    L3Group,
    Node,
    Package,
    Remote,
};

// How the L3 groups and the NUMA nodes of a host nest.  L3InNode: each L3
// group lies in one node, as on most hosts.  NodeInL3: each node lies in one
// L3 group, as under sub-NUMA clustering, where one L3 spans a socket of more
// than one node.  LevelsCross: neither holds, so the steal order drops the L3
// level and keeps the node.
enum class LevelOrder : std::uint8_t {
    L3InNode,
    NodeInL3,
    LevelsCross,
};

// What the files of one core tell of each other core (the likeness of the
// cores in src/fixy/os/Topology.cpp).  Alike: the host has one type of core, and
// each cache of level 1 and 2 belongs to one core, so the caches of the first
// core stand for those of each other one.  Unknown: the probe reads the caches of
// each core.
enum class CoreLikeness : std::uint8_t {
    Unknown,
    Alike,
};

namespace topology_detail {

// Sysfs writes cache sizes with a K, M or G suffix, or none at all.  Zero on
// a parse failure.
[[nodiscard]] std::size_t parse_size_suffix_(TextView text) noexcept;

// One row of the NUMA distance matrix: numbers of one byte separated by
// spaces.  No value for a malformed text, for a number past one byte and for
// a row of more entries than nodes.
[[nodiscard]] Option<NumaDistanceRow> parse_distance_row_(TextView text) noexcept;

// The cache of the level and the kind that holds the CPU among the caches, or
// no value.  A unified cache also answers for the data and the instruction
// kinds.  Complexity: linear in the caches.
[[nodiscard]] Option<CacheGroup> find_cache_(View<CacheGroup const> caches, CpuIndex cpu, CacheLevel level,
                                             CacheKind kind) noexcept;

}  // namespace topology_detail

namespace detail {

// The reads of a topology that give the refusal of the host.
class TopologyReads;

// The reads of the traits of the CPUs of a topology.
class CoreTraitsReads;

}  // namespace detail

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

// A topology moves, so a load gives it in a Result.  A View of its packages names
// the object, so a holder that lends the topology keeps it in one place, as the
// cell of the load of the host facts does.
class Topology final {
public:
    // Where the facts of a topology come from.  CpuPastCapacity is the
    // refusal of a tree that names a CPU at or past cpu_capacity of
    // foundation/algebra/lattices/AffinityLattice.h: the topology then holds
    // the fallback values and no CPU, and never a cut set of the CPUs.
    // NodePastCapacity is the same refusal of a tree that names a node at or
    // past kMaxNumaNodes, which no NumaNodeId holds: no id is cut.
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
    // groups and the nodes takes its tag Alloc.  A host that refuses the
    // storage ends the process.
    template <typename Ctx>
        requires CtxFitsTopologyLoad<Ctx>
    [[nodiscard, gnu::cold]] static Topology load(Ctx const& ctx) noexcept {
        return read_host_(::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx),
                          ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::IO>(ctx),
                          ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Block>(ctx));
    }

    // A topology read from a sysfs tree under another root, for a test
    // that builds the tree it wants, for example one with sparse node
    // ids.  Only a context that owns the Test capability, Alloc, IO and
    // Block reaches it.  The tree does not tell the likeness of its cores, so the
    // caller states it.
    template <typename Ctx>
        requires ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Test>
              && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Alloc>
              && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::IO>
              && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Block>
    [[nodiscard]] static Topology probe_tree(Ctx const& ctx, TextView sysfs_root,
                                             CoreLikeness likeness = CoreLikeness::Unknown) noexcept {
        return read_tree_(::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx),
                          ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::IO>(ctx),
                          ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Block>(ctx),
                          sysfs_root, likeness);
    }

    Topology(Topology&&) noexcept = default;
    Topology(Topology const&) =
        delete("a copy of a topology would allocate, and no allocation capability shows at a copy");
    Topology& operator=(Topology&&) = delete("a topology holds the facts of one load for its life");
    Topology& operator=(Topology const&) = delete("a topology holds the facts of one load for its life");

    // The storage of the groups and the nodes goes back in
    // src/fixy/os/TopologyAnswers.cpp, so no includer holds the code of the frees.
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

    // The mode of transparent huge pages that the tree names (fixy/os/ThpMode.h),
    // or no value when the probe read no mode.
    [[nodiscard]] Option<::fixy::pages::ThpMode> thp_mode() const noexcept { return thp_mode_; }

    // The most sizes of huge pages that the probe keeps.
    static constexpr std::size_t huge_page_size_capacity = 8;

    // The sizes of the huge pages of the host in bytes, in ascending order,
    // from the hugepages directory of sysfs.  Empty when the tree names none.
    [[nodiscard]] View<std::size_t const> huge_page_sizes() const& noexcept { return huge_page_sizes_.view(); }
    void huge_page_sizes() const&& = delete("the View names the storage of a temporary topology");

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
    // of this host holds it.  Complexity: O(1), through the map of the CPUs.
    [[nodiscard]] Option<NumaNodeId> numa_node_of_cpu(CpuIndex cpu) const noexcept;

    // The map of the CPUs.  It is a snapshot of the probe: a CPU that goes
    // offline or online after the probe is not in it.  A probe that reads no
    // sysfs maps the fallback CPUs of the one fallback node, with no other
    // fact, and a refused tree keeps that fallback map.

    // The facts of a CPU that was online at the probe, or no value for each
    // other CPU.  Complexity: O(1).
    [[nodiscard]] Option<CpuFacts> facts_of(CpuIndex cpu) const noexcept;

    // The CPUs of the map: the CPUs that were online at the probe.
    [[nodiscard]] AffinityMask online_cpus() const noexcept { return online_; }

    // The CPUs that the kernel holds as present, online or not, from the
    // present list of sysfs.  The online CPUs when the tree gives no list.
    [[nodiscard]] AffinityMask present_cpus() const noexcept { return present_; }

    // Each cache of the online CPUs, one entry for each cache, in the order
    // of the level, then of the kind, then of the first CPU (the caches in
    // src/fixy/os/Topology.cpp).  Empty when sysfs names no cache.
    [[nodiscard]] View<CacheGroup const> cache_groups() const& noexcept { return cache_groups_.view(); }
    void cache_groups() const&& = delete("the View names the storage of a temporary topology");

    // The cache of the level and the kind that holds the CPU, or no value.  A
    // unified cache also answers for the data and the instruction kinds.
    // Complexity: linear in the caches.
    [[nodiscard]] Option<CacheGroup> cache_of(CpuIndex cpu, CacheLevel level, CacheKind kind) const noexcept;

    // The dies of the online CPUs: one bandwidth group to the IO die or the
    // memory of the package, which can hold more than one L3 group, as on a
    // part with two L3 groups on each die.  In the order of the first CPU.
    [[nodiscard]] View<AffinityMask const> dies() const& noexcept { return dies_.view(); }
    void dies() const&& = delete("the View names the storage of a temporary topology");
    [[nodiscard]] DieSource die_source() const noexcept { return die_source_; }

    // The die of the CPU, or no value for a CPU of no die.  Complexity: O(1).
    [[nodiscard]] Option<DieSlot> die_of(CpuIndex cpu) const noexcept;

    // The clusters of the online CPUs that sysfs names with a cluster id: the
    // cores that share one L2 cache, such as the efficiency cores of a hybrid
    // part or the cores of an aarch64 cluster.  Empty when sysfs names none.
    [[nodiscard]] View<AffinityMask const> clusters() const& noexcept { return clusters_.view(); }
    void clusters() const&& = delete("the View names the storage of a temporary topology");

    // The other hardware threads of the core of the CPU, as the probe read
    // them, or the empty mask for a CPU with no core or with no sibling.
    // Complexity: O(1).
    [[nodiscard]] AffinityMask siblings_of(CpuIndex cpu) const noexcept;

    // The CPUs that the load balance of the kernel leaves out, through isolcpus
    // of its command line or through an isolated partition of a cpuset, and the
    // CPUs with no periodic tick (nohz_full), of the online CPUs of the probe.
    // Empty when the kernel names none.
    [[nodiscard]] AffinityMask isolated_cpus() const noexcept { return isolated_; }
    [[nodiscard]] AffinityMask nohz_full_cpus() const noexcept { return nohz_full_; }

    // How the L3 groups and the nodes of the host nest.
    [[nodiscard]] LevelOrder level_order() const noexcept { return level_order_; }

    // How near two CPUs are (CpuDistance).  Complexity: O(1).
    [[nodiscard]] CpuDistance distance_of(CpuIndex from, CpuIndex to) const noexcept;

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
    [[nodiscard]] View<Package const> packages() const& noexcept {
        return ::foundation::core::detail::view_of_array_(packages_)
            .window(0, package_count_)
            .expect("the probe keeps at most package_capacity packages");
    }
    void packages() const&& = delete(CRUCIBLE_TEMPORARY_LENDER_REFUSAL);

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
    HeapArray<AffinityMask, ::foundation::core::UntilReplaced> l3_groups_{};
    std::size_t l3_group_count_ = 0;

    // One entry per NUMA node, in ascending order of node id.  The node ids
    // and the CPUs are parallel: position i holds the id and the CPUs of one
    // node.  The distances are a square of rows, and the row of position i
    // starts at i times the count of the nodes.  A sysfs distance row lists
    // the distance to each online node in the same order, so a row also
    // indexes by position.  A lookup by id goes through numa_position_ and
    // never uses the id as a position.
    HeapArray<NumaNodeId, ::foundation::core::UntilReplaced> numa_node_ids_{};
    HeapArray<AffinityMask, ::foundation::core::UntilReplaced> cores_on_node_{};
    HeapArray<NumaDistance, ::foundation::core::UntilReplaced> numa_distance_{};

    // The packages of packages(): the first package_count_ slots.
    Package packages_[package_capacity]{};
    std::size_t package_count_ = 0;

    // The map of the CPUs: the facts of each CPU id below cpu_capacity, the
    // online CPUs of the probe, the SMT group of each core slot, and the
    // isolated and nohz_full CPUs.
    HeapArray<CpuFacts, ::foundation::core::UntilReplaced> facts_{};
    AffinityMask online_{};
    HeapArray<AffinityMask, ::foundation::core::UntilReplaced> core_masks_{};
    AffinityMask isolated_{};
    AffinityMask nohz_full_{};
    LevelOrder level_order_ = LevelOrder::L3InNode;

    // The caches, the dies and their slot of each CPU id, the clusters, the
    // present CPUs and the pages.
    HeapArray<CacheGroup, ::foundation::core::UntilReplaced> cache_groups_{};
    HeapArray<AffinityMask, ::foundation::core::UntilReplaced> dies_{};
    HeapArray<std::uint16_t, ::foundation::core::UntilReplaced> die_of_cpu_{};
    DieSource die_source_ = DieSource::L3Groups;
    HeapArray<AffinityMask, ::foundation::core::UntilReplaced> clusters_{};
    AffinityMask present_{};
    Option<::fixy::pages::ThpMode> thp_mode_{};
    FixedList<std::size_t, huge_page_size_capacity> huge_page_sizes_{};

    // The position of a node id, or no value for an id that names no node.
    // Complexity: linear in the nodes.
    [[nodiscard]] Option<std::size_t> numa_position_(NumaNodeId node) const noexcept;

    friend class detail::TopologyReads;

    // The topology before a load, which holds no node.  Only a load makes one,
    // and it gives the topology out only after it filled it.
    Topology() noexcept = default;

    // The topology of this host and of a tree (TopologyReads).  A refusal of the
    // host ends the process.
    [[nodiscard]] static Topology read_host_(::foundation::effects::cap::Alloc alloc, ::foundation::effects::cap::IO io,
                                             ::foundation::effects::cap::Block block) noexcept;
    [[nodiscard]] static Topology read_tree_(::foundation::effects::cap::Alloc alloc, ::foundation::effects::cap::IO io,
                                             ::foundation::effects::cap::Block block, TextView sysfs_root,
                                             CoreLikeness likeness) noexcept;

    // Writes the fallback values, and then the facts of the tree over them.
    // A refusal leaves a part of them, so the load drops the topology.
    [[nodiscard]] Result<Unit, ::foundation::alloc::AllocError>
    fill_(::foundation::effects::cap::Alloc alloc, ::foundation::effects::cap::IO io,
          ::foundation::effects::cap::Block block, TextView sysfs_root, CoreLikeness likeness) noexcept;
    [[nodiscard]] Result<Unit, ::foundation::alloc::AllocError>
    probe_linux_(::foundation::effects::cap::Alloc alloc, ::foundation::effects::cap::IO io,
                 ::foundation::effects::cap::Block block, TextView sysfs_root, CoreLikeness likeness) noexcept;
};

// What a try form of a load gives: the topology, or the refusal of the host of a
// take of its storage.  A refused load leaves nothing behind.
using TopologyTake = Result<Topology, ::foundation::alloc::AllocError>;

// The reads of a topology that give the refusal of the host.  Any failure to
// read sysfs, however malformed, leaves the defaults in place and gives no
// error.  Each read takes the tags io and block of the context of the load, and
// the storage takes the tag alloc.  The class stands after the topology, because
// a Result needs a complete class.
class detail::TopologyReads final : ::foundation::NoObject<TopologyReads> {
public:
    // The topology of this host.
    [[nodiscard]] static TopologyTake try_read_host(::foundation::effects::cap::Alloc alloc,
                                                    ::foundation::effects::cap::IO io,
                                                    ::foundation::effects::cap::Block block) noexcept;

    // The topology of the tree at sysfs_root.
    [[nodiscard]] static TopologyTake try_read_tree(::foundation::effects::cap::Alloc alloc,
                                                    ::foundation::effects::cap::IO io,
                                                    ::foundation::effects::cap::Block block, TextView sysfs_root,
                                                    CoreLikeness likeness) noexcept;
};

// Topology::load, or the refusal of the host.
template <typename Ctx>
    requires CtxFitsTopologyLoad<Ctx>
[[nodiscard, gnu::cold]] TopologyTake try_load_topology(Ctx const& ctx) noexcept {
    return detail::TopologyReads::try_read_host(
        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx),
        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::IO>(ctx),
        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Block>(ctx));
}

// Topology::probe_tree, or the refusal of the host.
template <typename Ctx>
    requires ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Test>
          && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Alloc>
          && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::IO>
          && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Block>
[[nodiscard]] TopologyTake try_probe_topology_tree(Ctx const& ctx, TextView sysfs_root,
                                                   CoreLikeness likeness = CoreLikeness::Unknown) noexcept {
    return detail::TopologyReads::try_read_tree(
        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx),
        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::IO>(ctx),
        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Block>(ctx), sysfs_root, likeness);
}

// The traits of the online CPUs of a topology: the type of each core, its
// capacity and its preferred rank.  They take up to three files for each CPU, and
// no decision of the placement reads them.  So they have a load of their own, and
// the load of a topology reads none of these files.
class CoreTraits final {
public:
    // The traits of the CPUs of cpus, where the position in traits is the id of
    // the CPU.  The traits are a description of a host and no proof, so each
    // caller can make them.  A CPU past the end of traits has none.
    CoreTraits(HeapArray<CpuTraits>&& traits, AffinityMask const& cpus) noexcept
        : traits_{std::move(traits)}, cpus_{cpus} {}

    // The traits of a CPU that the topology held online, or no value for each
    // other CPU.  Complexity: O(1).
    [[nodiscard]] Option<CpuTraits> traits_of(CpuIndex cpu) const noexcept;

private:
    // One entry for each CPU id below cpu_capacity, and the CPUs that have one.
    HeapArray<CpuTraits, ::foundation::core::UntilReplaced> traits_{};
    AffinityMask cpus_{};
};

// What a load of the traits gives: the traits, or the refusal of a list of core
// types that names a CPU past the capacity of a mask.
using CoreTraitsTake = Result<CoreTraits, CpuPastCapacity>;

// The reads of the traits.  The class stands after the traits, because a Result
// needs a complete class.  A host that refuses the storage ends the process.
class detail::CoreTraitsReads final : ::foundation::NoObject<CoreTraitsReads> {
public:
    // The traits of the CPUs, from the tree at sysfs_root.
    [[nodiscard]] static CoreTraitsTake read_tree(::foundation::effects::cap::Alloc alloc,
                                                  ::foundation::effects::cap::IO io,
                                                  ::foundation::effects::cap::Block block, AffinityMask const& cpus,
                                                  TextView sysfs_root) noexcept;
};

// The traits of this host, for the online CPUs of its topology.  The gate is the
// one of Topology::load.  Complexity: linear in the CPUs.
template <typename Ctx>
    requires CtxFitsTopologyLoad<Ctx>
[[nodiscard, gnu::cold]] CoreTraitsTake load_core_traits(Ctx const& ctx, Topology const& topology) noexcept {
    return detail::CoreTraitsReads::read_tree(
        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx),
        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::IO>(ctx),
        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Block>(ctx), topology.online_cpus(),
        TextView{"/sys"});
}

// The traits of a planted tree, for a test, as Topology::probe_tree.
template <typename Ctx>
    requires ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Test>
          && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Alloc>
          && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::IO>
          && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Block>
[[nodiscard]] CoreTraitsTake probe_core_traits_tree(Ctx const& ctx, Topology const& topology,
                                                    TextView sysfs_root) noexcept {
    return detail::CoreTraitsReads::read_tree(
        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx),
        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::IO>(ctx),
        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Block>(ctx), topology.online_cpus(),
        sysfs_root);
}

// A victim of a thief of a pool: a worker, and the ring of its distance from
// the thief.
struct Victim {
    CpuIndex cpu = CpuIndex{0};
    CpuDistance ring = CpuDistance::Remote;
};

// The answer of a visit of a victim: go on to the next victim, try the same
// victim one more time, or end the walk.
enum class StealStep : std::uint8_t {
    next,
    retry,
    stop,
};

// The rings of a steal order: the core, the two middle levels in the level
// order of the topology, the package, and all.
inline constexpr std::size_t steal_ring_count = 5;

// The rounds of a walk over each ring before the next ring.
inline constexpr std::size_t steal_rounds = 2;

// The rings of one worker of a steal order: the range [low, high) of the
// order of each ring, near first.  Each range holds the range before it.
struct StealRings {
    FixedArray<std::uint16_t, steal_ring_count> low{};
    FixedArray<std::uint16_t, steal_ring_count> high{};
};

// The distance class that each ring names, near first.
using StealRingNames = FixedArray<CpuDistance, steal_ring_count>;

// A victim of a walk of the rings: its position in the order, and its ring.
struct RingVictim {
    std::uint16_t position = 0;
    CpuDistance ring = CpuDistance::Remote;
};

// Calls visit(RingVictim) for each victim of the thief at position thief of
// an order, near first, until visit gives StealStep::stop (the walk of a
// steal order).  Each ring that holds a worker of no nearer ring takes
// steal_rounds rounds, and each round starts at the worker after the thief and
// wraps.  So the thieves of one group start at different victims, and no
// thief leaves a near ring after one empty look.  A round skips the thief and
// the workers of the nearer rings.  StealStep::retry visits the same victim
// one more time, and a second retry goes on as next.  Complexity: linear in
// the workers, with no allocation.
template <class Visit>
void walk_steal_rings(View<StealRings const> rings, StealRingNames const& names, std::size_t thief,
                      Visit&& visit) noexcept {
    StealRings const& own = *rings.get(thief).expect("the thief is a worker of the order");
    std::size_t inner_low = thief;
    std::size_t inner_high = thief + 1;
    for (Index<steal_ring_count> const ring : StealRingNames::indices()) {
        std::size_t const low = own.low.at(ring);
        std::size_t const high = own.high.at(ring);
        std::size_t const width = high - low;
        bool const has_new_victim = width > inner_high - inner_low;
        for (std::size_t round = 0; has_new_victim && round < steal_rounds; ++round) {
            for (std::size_t step = 1; step < width; ++step) {
                std::size_t const index = low + (thief - low + step) % width;
                if (index >= inner_low && index < inner_high) continue;
                RingVictim const victim{.position = wrapping_narrow<std::uint16_t>(index), .ring = names.at(ring)};
                StealStep answer = ::foundation::linear::call_lent(visit, victim);
                if (answer == StealStep::retry) answer = ::foundation::linear::call_lent(visit, victim);
                if (answer == StealStep::stop) return;
            }
        }
        inner_low = low;
        inner_high = high;
    }
}

// The order in which each worker of a pool tries the other workers for work,
// near first.  The rings of a worker are its core, its two middle levels in
// the level order of the topology, its package, and then each other worker.
// visit_victims walks them as walk_steal_rings does, so a walk never names the
// thief, and it names each other worker in steal_rounds rounds of one ring.
//
// The order sorts the workers one time by the key (package, coarse level,
// fine level, core, CPU), so each level of each worker is one contiguous
// range of the sorted workers.  Each worker keeps its position and the four
// ranges of its levels, and no list of victims.  A fact that a worker lacks
// makes its range of that level and of each finer level the worker alone.
//
// order_steals below gives the order of a topology, or its refusal.
class StealOrder {
public:
    // The order of no worker.
    constexpr StealOrder() noexcept = default;

    // The order of the workers that the map of the topology holds.  A
    // topology whose probe refused its tree holds no map, and its order holds
    // no worker.  Complexity: n log n in the workers, one time.
    StealOrder(::foundation::effects::cap::Alloc alloc, Topology const& topology, AffinityMask const& workers) noexcept;

    // The count of the workers.
    [[nodiscard]] std::size_t count() const noexcept { return order_.size(); }

    // The workers in the order of the rings.
    [[nodiscard]] View<CpuIndex const> workers() const& noexcept { return order_.view(); }
    void workers() const&& = delete("the View names the storage of a temporary steal order");

    // The rings of each worker, in the order of the workers, and the distance
    // class that each ring names.
    [[nodiscard]] View<StealRings const> rings() const& noexcept { return rings_.view(); }
    void rings() const&& = delete("the View names the storage of a temporary steal order");
    [[nodiscard]] StealRingNames ring_names() const noexcept { return ring_names_; }

    // Calls visit(Victim) for each victim of the thief, near first, as
    // walk_steal_rings does, until visit gives StealStep::stop.  False when
    // the thief is no worker of the order.  Complexity: linear in the
    // workers, with no allocation.
    template <class Visit>
    [[nodiscard]] bool visit_victims(CpuIndex thief, Visit&& visit) const noexcept {
        if (thief.raw() >= position_of_cpu_.size()) return false;
        std::uint16_t const position =
            *position_of_cpu_.view().get(thief.raw()).expect("the test above bounds the CPU");
        if (position == CpuFacts::kNoSlot) return false;
        walk_steal_rings(rings_.view(), ring_names_, position, [this, &visit](RingVictim victim) noexcept {
            CpuIndex const cpu = *order_.view().get(victim.position).expect("a ring lies in the order");
            return ::foundation::linear::call_lent(visit, Victim{.cpu = cpu, .ring = victim.ring});
        });
        return true;
    }

private:
    HeapArray<CpuIndex, ::foundation::core::UntilReplaced> order_{};
    HeapArray<StealRings, ::foundation::core::UntilReplaced> rings_{};
    HeapArray<std::uint16_t, ::foundation::core::UntilReplaced> position_of_cpu_{};
    StealRingNames ring_names_{};
};

// The refusal of a topology whose probe refused its tree, so it holds no map
// to order the workers by.
enum class StealOrderRefusal : std::uint8_t {
    CpuPastCapacity,
    NodePastCapacity,
};

// The steal order of the workers that the map of the topology holds, or the
// refusal of a topology whose probe refused its tree.
[[nodiscard]] inline Result<StealOrder, StealOrderRefusal>
order_steals(::foundation::effects::cap::Alloc alloc, Topology const& topology, AffinityMask const& workers) noexcept {
    if (topology.source() == Topology::Source::CpuPastCapacity) return err(StealOrderRefusal::CpuPastCapacity);
    if (topology.source() == Topology::Source::NodePastCapacity) return err(StealOrderRefusal::NodePastCapacity);
    return StealOrder{alloc, topology, workers};
}

// One CPU of each core of the allowed CPUs that the probe saw online, and no
// CPU of a core that holds a CPU of busy, such as the CPU of a thread that
// spins.  Of each core it takes the lowest CPU that it can take.  So two
// threads on the CPUs of the result, or a thread there and a thread on busy,
// never share the two SMT siblings of one core.  A CPU with no core in the
// map has no sibling, so it stands alone.  Complexity: linear in the CPUs of
// the mask.
[[nodiscard]] inline AffinityMask one_cpu_of_each_free_core(Topology const& topology, AffinityMask const& allowed,
                                                            AffinityMask const& busy) noexcept {
    using ::foundation::algebra::lattices::AffinityLattice;
    AffinityMask const online = AffinityLattice::meet(allowed, topology.online_cpus());
    AffinityMask taken{};
    for (CpuIndex const cpu : online) {
        if (busy.holds(cpu)) continue;
        AffinityMask const near = AffinityLattice::join(taken, busy);
        if (!AffinityLattice::meet(topology.siblings_of(cpu), near).is_empty()) continue;
        taken =
            AffinityLattice::join(taken, ::foundation::algebra::lattices::mask_of_cpu(cpu).value_or(AffinityMask{}));
    }
    return taken;
}

// The CPUs of the given node of the topology that the affinity mask allowed
// holds.  apply_affinity_to_mask of fixy/os/Sched.h pins a thread to the
// result, so the thread runs on the whole node, and on no CPU that its
// cpuset refuses.  A node that the topology does not name adds no CPU, and
// an empty result asks apply_affinity_to_mask for no pin.  Complexity: linear
// in the nodes, on the cold path of a pin.
[[nodiscard]] inline AffinityMask node_cpu_mask(Topology const& topology, NumaNodeId node,
                                                AffinityMask allowed) noexcept {
    return ::foundation::algebra::lattices::AffinityLattice::meet(allowed, topology.cores_on_node(node));
}

}  // namespace fixy::topology
