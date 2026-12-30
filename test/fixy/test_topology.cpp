// The machine under test is unknown: a laptop, a many-socket server, a
// container with two cpus.  So every assertion here is structural.  It
// bounds a value, relates two values, or names the small set a value
// may come from, and never pins the number itself.

#include <fixy/Core.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/concurrent/SleepRoster.h>
#include <fixy/concurrent/WorkerPlan.h>
#include <fixy/os/Fs.h>
#include <fixy/os/MachineModel.h>
#include <fixy/os/Sched.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Topology.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/File.h>
#include <foundation/os/PathText.h>

#include "../door_keys.h"
#include "../scratch_dir.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <utility>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

using namespace fixy::topology;

namespace eff = foundation::effects;

// The context of a probe of a planted tree: Test, Alloc for the storage of the
// groups and the nodes, and IO and Block for the reads of the files of the
// tree.
using TreeCtx =
    eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block>>;

namespace {

using ::fixy::check::pass;

// These are the spellings the kernel writes into the cache-size files,
// including the lowercase forms and the empty file.
void test_parse_size_suffix(::fixy::TestRunnerCtx const& test) {
    using fixy::topology::topology_detail::parse_size_suffix_;
    CRUCIBLE_TEST_ASSERT(test, parse_size_suffix_("32K") == 32 * 1024);
    CRUCIBLE_TEST_ASSERT(test, parse_size_suffix_("1024K") == 1024 * 1024);
    CRUCIBLE_TEST_ASSERT(test, parse_size_suffix_("32M") == 32ULL * 1024 * 1024);
    CRUCIBLE_TEST_ASSERT(test, parse_size_suffix_("1G") == 1024ULL * 1024 * 1024);
    CRUCIBLE_TEST_ASSERT(test, parse_size_suffix_("64") == 64);
    CRUCIBLE_TEST_ASSERT(test, parse_size_suffix_("32k") == 32 * 1024);
    CRUCIBLE_TEST_ASSERT(test, parse_size_suffix_("32m") == 32ULL * 1024 * 1024);
    // Unreadable input yields zero, which every caller treats as
    // absent rather than as a size.
    CRUCIBLE_TEST_ASSERT(test, parse_size_suffix_("") == 0);
    CRUCIBLE_TEST_ASSERT(test, parse_size_suffix_("garbage") == 0);
    CRUCIBLE_TEST_ASSERT(test, parse_size_suffix_("0") == 0);
    CRUCIBLE_TEST_ASSERT(test, parse_size_suffix_("0K") == 0);
}

// True when the parse gave the mask.
[[nodiscard]] bool is_cpu_list(::fixy::TextView text, AffinityMask const& want) noexcept {
    return fixy::topology::parse_cpu_list(text).is_ok_and(
        [&want](AffinityMask const& got) noexcept { return got == want; });
}

// True when the parse refused the list at the CPU want.
[[nodiscard]] bool is_refused_at(::fixy::TextView text, std::uint32_t want) noexcept {
    return fixy::topology::parse_cpu_list(text).is_err_and(
        [want](fixy::topology::CpuPastCapacity const& refusal) noexcept { return refusal.cpu.raw() == want; });
}

[[nodiscard]] AffinityMask join_of(AffinityMask const& left, AffinityMask const& right) noexcept {
    return ::foundation::algebra::lattices::AffinityLattice::join(left, right);
}

// True when the topology gave the distance.
[[nodiscard]] bool is_distance(::fixy::Option<NumaDistance> const& got, std::uint8_t want) noexcept {
    return got.is_some_and([want](NumaDistance const& distance) noexcept { return distance.raw() == want; });
}

// The node of a number of the test, below the count of the nodes.
[[nodiscard]] NumaNodeId node_of(std::uint32_t number) noexcept {
    return NumaNodeId::check(number).expect("a node of the test lies below the count of the nodes");
}

// True when the topology gave the node.
[[nodiscard]] bool is_node(::fixy::Option<NumaNodeId> const& got, std::uint8_t want) noexcept {
    return got.is_some_and([want](NumaNodeId const& node) noexcept { return node == node_of(want); });
}

void test_parse_cpu_list(::fixy::TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, is_cpu_list("0", AffinityMask::single(0)));
    CRUCIBLE_TEST_ASSERT(test, is_cpu_list("0-3", AffinityMask::range(0, 3)));
    CRUCIBLE_TEST_ASSERT(test, is_cpu_list("0,2,4", join_of(join_of(AffinityMask::single(0), AffinityMask::single(2)),
                                                            AffinityMask::single(4))));

    // Ranges and singles mix in one file, which is how a topology file
    // spells a set that is not contiguous.
    CRUCIBLE_TEST_ASSERT(
        test, is_cpu_list("0-3,8-11,16", join_of(join_of(AffinityMask::range(0, 3), AffinityMask::range(8, 11)),
                                                 AffinityMask::single(16))));

    // A pair of far-apart numbers is what a sibling list looks like on
    // a machine with symmetric multithreading.
    CRUCIBLE_TEST_ASSERT(test, is_cpu_list("0,16", join_of(AffinityMask::single(0), AffinityMask::single(16))));

    // The empty file is the empty set, and so is a malformed list, a range
    // that runs backward and a negative id.  A CPU past the last core of a
    // mask refuses the list, so a list such as "0-2147483647" never reads as
    // each CPU of a mask.
    CRUCIBLE_TEST_ASSERT(test, is_cpu_list("", AffinityMask{}));
    CRUCIBLE_TEST_ASSERT(test, is_cpu_list("garbage", AffinityMask{}));
    CRUCIBLE_TEST_ASSERT(test, is_cpu_list("3-1", AffinityMask{}));
    CRUCIBLE_TEST_ASSERT(test, is_cpu_list("-1", AffinityMask{}));
    CRUCIBLE_TEST_ASSERT(test, is_refused_at("1024", 1024));
    CRUCIBLE_TEST_ASSERT(test, is_refused_at("0-2147483647", 1024));
    CRUCIBLE_TEST_ASSERT(test, is_cpu_list("1023", AffinityMask::single(AffinityMask::kMaxCore)));
}

// True when the parse gave the row of the distances.
template <std::size_t Count>
[[nodiscard]] bool is_distance_row(::fixy::TextView text,
                                   ::fixy::FixedArray<std::uint8_t, Count> const& want) noexcept {
    return fixy::topology::topology_detail::parse_distance_row_(text).is_some_and(
        [&want](fixy::topology::NumaDistanceRow const& row) noexcept {
            if (row.size() != Count) return false;
            std::size_t position = 0;
            for (fixy::topology::NumaDistance const distance : row.view()) {
                if (distance.raw() != *want.view().get(position).expect("the row holds Count entries")) return false;
                ++position;
            }
            return true;
        });
}

void test_parse_distance_row(::fixy::TestRunnerCtx const& test) {
    using fixy::topology::topology_detail::parse_distance_row_;

    CRUCIBLE_TEST_ASSERT(test, is_distance_row("10 20 20 10", ::fixy::FixedArray<std::uint8_t, 4>{10, 20, 20, 10}));

    // A machine with one node writes a distance file holding a single
    // number.
    CRUCIBLE_TEST_ASSERT(test, is_distance_row("10", ::fixy::FixedArray<std::uint8_t, 1>{10}));
    CRUCIBLE_TEST_ASSERT(test,
                         parse_distance_row_("").is_some_and(
                             [](fixy::topology::NumaDistanceRow const& row) noexcept { return row.size() == 0; }));

    // The kernel keeps a distance in one byte, so a larger number and a
    // negative one give no row.
    CRUCIBLE_TEST_ASSERT(test, parse_distance_row_("10 256").is_none());
    CRUCIBLE_TEST_ASSERT(test, parse_distance_row_("-10").is_none());
    CRUCIBLE_TEST_ASSERT(test, parse_distance_row_("ten").is_none());
}

// The topology of this host that the host facts of the process keep.  The
// first call loads the facts, and each other call reads the cell.
[[nodiscard]] Topology const& host() noexcept {
    ::fixy::InitLoadCtx const startup{eff::testing::init()};
    return *::fixy::concurrent::ParallelismRule::load_host_topology(startup);
}

// Two loads of the host facts give one topology: the second load probes
// nothing.
void test_singleton_identity(::fixy::TestRunnerCtx const& test) {
    auto& a = host();
    auto& b = host();
    CRUCIBLE_TEST_ASSERT(test, &a == &b);
    CRUCIBLE_TEST_ASSERT(test, ::fixy::concurrent::ParallelismRule::are_host_facts_loaded(
                                   ::foundation::effects::testing::test().nondet));
}

void test_basic_positive_values(::fixy::TestRunnerCtx const& test) {
    auto& t = host();
    CRUCIBLE_TEST_ASSERT(test, t.l1d_per_core_bytes() > 0);
    CRUCIBLE_TEST_ASSERT(test, t.l1i_per_core_bytes() > 0);
    CRUCIBLE_TEST_ASSERT(test, t.l2_per_core_bytes() > 0);
    CRUCIBLE_TEST_ASSERT(test, t.l3_instance_bytes() > 0);
    CRUCIBLE_TEST_ASSERT(test, t.cache_line_bytes() > 0);
    CRUCIBLE_TEST_ASSERT(test, t.num_cores() > 0);
    CRUCIBLE_TEST_ASSERT(test, t.num_smt_threads() > 0);
    CRUCIBLE_TEST_ASSERT(test, t.numa_nodes() > 0);
    CRUCIBLE_TEST_ASSERT(test, t.process_cpu_count() > 0);
    CRUCIBLE_TEST_ASSERT(test, t.page_size_bytes() > 0);
}

void test_process_cpu_count_sane(::fixy::TestRunnerCtx const& test) {
    auto& t = host();
    // A control group can only take cpus away, never add them, so the
    // count available to this process cannot exceed the machine's.
    CRUCIBLE_TEST_ASSERT(test, t.process_cpu_count() <= t.num_smt_threads());
    // Equality is not asserted: the run may be inside a restricted
    // group, and that is a legitimate environment.
    CRUCIBLE_TEST_ASSERT(test, t.process_cpu_count() >= 1);
}

// The count of the CPUs of the process does not change with the thread that
// reads it.  A worker that holds a pin to one CPU of the process reads the
// count that the main thread reads.  On a host that gives the process one
// CPU, the two counts are equal for each probe, and the test says so.
void test_process_cpu_count_ignores_the_pin_of_the_reader(::fixy::TestRunnerCtx const& test) {
    using ::foundation::algebra::lattices::AffinityMask;
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>> const ctx{eff::testing::bg()};
    std::size_t const main_count = host().process_cpu_count();
    AffinityMask const allowed =
        ::fixy::sched::read_affinity(ctx, crucible::test::door_key_v<crucible::test::DoorCall::sched_getaffinity>)
            .expect("the kernel gives the mask of the thread");
    std::uint16_t cpu = 0;
    while (cpu < AffinityMask::kMaxCore && !allowed.contains(cpu)) {
        ++cpu;
    }
    CRUCIBLE_TEST_ASSERT(test, allowed.contains(cpu));
    std::size_t pinned_count = 0;
    auto reader = [&pinned_count]() noexcept {
        ::fixy::InitLoadCtx const startup{eff::testing::init()};
        Topology const fresh = Topology::load(startup);
        pinned_count = fresh.process_cpu_count();
    };
    ::fixy::thread::ThreadOptions const options{.affinity = AffinityMask::single(cpu)};
    CRUCIBLE_TEST_ASSERT(test, ::fixy::thread::run_joined(ctx, options, std::move(reader)).is_ok());
    CRUCIBLE_TEST_ASSERT(test, pinned_count == main_count);
    if (main_count < 2) {
        ::fixy::report(::fixy::Sink::Err, "the process has one CPU, so this host cannot show the fault\n");
    }
}

void test_page_size_typical(::fixy::TestRunnerCtx const& test) {
    auto& t = host();
    const auto ps = t.page_size_bytes();
    // Four kilobytes is the usual page on both supported
    // architectures, sixteen appears on some ARM configurations, and
    // sixty-four on a few others.  A machine outside this set is
    // possible but would want looking at.
    CRUCIBLE_TEST_ASSERT(test, ps == 4096 || ps == 16384 || ps == 65536);
}

void test_cache_clusters_alias(::fixy::TestRunnerCtx const& test) {
    auto& t = host();
    // The two names describe the same grouping in different vendor
    // vocabulary, so only the shape can differ if one drifts.
    CRUCIBLE_TEST_ASSERT(test, t.cache_clusters().size() == t.l3_groups().size());
}

// The summary fits its capacity and holds text, and the log writes it to
// standard error and returns.
void test_log_summary_emits(::fixy::TestRunnerCtx const& test) {
    auto& t = host();
    ::fixy::FixedText<Topology::summary_capacity> text{};
    CRUCIBLE_TEST_ASSERT(test, t.format_summary(text).is_ok());
    CRUCIBLE_TEST_ASSERT(test, text.size() > 0 && text.size() < Topology::summary_capacity);
    t.log_summary();
}

void test_cache_hierarchy_monotonic(::fixy::TestRunnerCtx const& test) {
    auto& t = host();
    CRUCIBLE_TEST_ASSERT(test, t.l1d_per_core_bytes() <= t.l2_per_core_bytes());
    CRUCIBLE_TEST_ASSERT(test, t.l2_per_core_bytes() <= t.l3_instance_bytes());

    // Sixty-four bytes on nearly every supported machine, with one
    // hundred and twenty-eight on some ARM parts.
    const auto line = t.cache_line_bytes();
    CRUCIBLE_TEST_ASSERT(test, line == 32 || line == 64 || line == 128);
}

void test_smt_factor_sane(::fixy::TestRunnerCtx const& test) {
    auto& t = host();
    CRUCIBLE_TEST_ASSERT(test, t.num_smt_threads() >= t.num_cores());
    const auto smt = t.smt_factor();
    // One thread per core where the feature is absent or disabled, two
    // on the common desktop and server parts, four on a few others.
    CRUCIBLE_TEST_ASSERT(test, smt == 1 || smt == 2 || smt == 4);
}

void test_l3_groups_cover_threads(::fixy::TestRunnerCtx const& test) {
    auto& t = host();
    if (t.source() == Topology::Source::Fallback) {
        // Nothing was probed, so there are no groups to check and only
        // the defaulted values remain.
        CRUCIBLE_TEST_ASSERT(test, t.largest_l3_group_cpus() > 0);
        return;
    }
    const auto groups = t.l3_groups();
    CRUCIBLE_TEST_ASSERT(test, groups.size() != 0);
    // A group holds online CPUs, so the largest group holds no more CPUs
    // than the host has online.
    CRUCIBLE_TEST_ASSERT(test, t.largest_l3_group_cpus() > 0);
    CRUCIBLE_TEST_ASSERT(test, t.largest_l3_group_cpus() <= t.num_smt_threads());
    AffinityMask covered{};
    for (AffinityMask const& group : groups) {
        CRUCIBLE_TEST_ASSERT(test, group != AffinityMask{});
        covered = join_of(covered, group);
    }
    CRUCIBLE_TEST_ASSERT(test, covered.popcount() >= t.num_cores());
    // The groups list threads rather than cores, so the coverage sits
    // between the two counts and matches neither in general.
    CRUCIBLE_TEST_ASSERT(test, covered.popcount() <= t.num_smt_threads());
}

void test_numa_self_distance_is_ten(::fixy::TestRunnerCtx const& test) {
    auto& t = host();
    CRUCIBLE_TEST_ASSERT(test, t.numa_node_ids().size() == t.numa_nodes());
    for (NumaNodeId const node : t.numa_node_ids()) {
        // The kernel expresses distances relative to a self-distance
        // fixed at ten, so this value is a convention and not a
        // measurement.
        CRUCIBLE_TEST_ASSERT(test, is_distance(t.numa_distance(node, node), 10));
    }
}

void test_numa_distance_symmetric(::fixy::TestRunnerCtx const& test) {
    auto& t = host();
    // The distance matrix comes from firmware tables that are defined
    // to be symmetric, so an asymmetric pair means the parse went
    // wrong rather than that the machine is unusual.
    for (NumaNodeId const from : t.numa_node_ids()) {
        for (NumaNodeId const to : t.numa_node_ids()) {
            const auto forward = t.numa_distance(from, to);
            CRUCIBLE_TEST_ASSERT(test, forward.is_some());
            CRUCIBLE_TEST_ASSERT(test, forward == t.numa_distance(to, from));
        }
    }
}

void test_cores_on_node_nonempty(::fixy::TestRunnerCtx const& test) {
    auto& t = host();
    AffinityMask all_cpus{};
    std::size_t counted = 0;
    for (NumaNodeId const node : t.numa_node_ids()) {
        AffinityMask const on_node = t.cores_on_node(node);
        if (t.source() == Topology::Source::Sysfs) {
            CRUCIBLE_TEST_ASSERT(test, on_node != AffinityMask{});
        }
        all_cpus = join_of(all_cpus, on_node);
        counted += on_node.popcount();
    }
    // Every thread belongs to exactly one node, so the union across
    // nodes accounts for all of them with nothing counted twice.
    if (t.source() == Topology::Source::Sysfs && all_cpus != AffinityMask{}) {
        CRUCIBLE_TEST_ASSERT(test, all_cpus.popcount() == t.num_smt_threads());
        CRUCIBLE_TEST_ASSERT(test, counted == t.num_smt_threads());
    }
}

void test_source_consistency(::fixy::TestRunnerCtx const& test) {
    auto& t = host();
    // Every getter answers under either source.  One reports what was
    // probed and the other reports defaults, and no caller has to know
    // which it got.
    const auto src = t.source();
    CRUCIBLE_TEST_ASSERT(test, src == Topology::Source::Sysfs || src == Topology::Source::Fallback);

    // Printed so that a failure elsewhere in this file can be read
    // against the machine it ran on.
    std::fprintf(stderr,
                 "\n      Topology(source=%s):\n"
                 "        cores=%zu smt_threads=%zu smt_factor=%zu\n"
                 "        l1d=%zu KB l2=%zu KB l3=%zu MB line=%zu\n"
                 "        l3_groups=%zu numa_nodes=%zu largest_l3_group_cpus=%zu\n",
                 (src == Topology::Source::Sysfs ? "Sysfs" : "Fallback"), t.num_cores(), t.num_smt_threads(),
                 t.smt_factor(), t.l1d_per_core_bytes() / 1024, t.l2_per_core_bytes() / 1024,
                 t.l3_instance_bytes() / (1024 * 1024), t.cache_line_bytes(), t.l3_groups().size(), t.numa_nodes(),
                 t.largest_l3_group_cpus());
}

// An id that names no node has no distance.  The answer is empty rather
// than the self-distance, so a caller cannot read an unknown node as
// local, and nothing indexes past the matrix.
void test_numa_distance_out_of_range(::fixy::TestRunnerCtx const& test) {
    auto& t = host();
    NumaNodeId const first = *t.numa_node_ids().first().expect("the topology holds a node");
    // No host of the tree has 254 nodes, so node 253 names no node.
    NumaNodeId const missing = NumaNodeId::constant<253>();
    CRUCIBLE_TEST_ASSERT(test, t.numa_distance(missing, first).is_none());
    CRUCIBLE_TEST_ASSERT(test, t.numa_distance(first, missing).is_none());
}

void test_cores_on_node_out_of_range(::fixy::TestRunnerCtx const& test) {
    auto& t = host();
    CRUCIBLE_TEST_ASSERT(test, t.cores_on_node(NumaNodeId::constant<253>()) == AffinityMask{});
}

// The count of the CPUs and the number of a node of a fake sysfs tree.
enum class CpuCount : std::uint32_t {
};
enum class NodeNumber : std::uint32_t {
};

// The texts of a fake sysfs tree, each in its role: the CPU list and the
// distance row of a node, and the name and the contents of a file beside the
// node directories.
struct CpuListRole final {};
struct DistanceRowRole final {};
struct NodeFileNameRole final {};
struct NodeFileTextRole final {};
using CpuList = ::fixy::Side<CpuListRole, ::fixy::TextView>;
using DistanceRow = ::fixy::Side<DistanceRowRole, ::fixy::TextView>;
using NodeFileName = ::fixy::Side<NodeFileNameRole, ::fixy::TextView>;
using NodeFileText = ::fixy::Side<NodeFileTextRole, ::fixy::TextView>;

// A sysfs tree in a scratch directory of the base (scratch_dir.h), removed
// when the object goes out of scope.  It holds only the files the NUMA probe
// reads.  Each make and each write of the tree is a check of the test.
class FakeSysfsTree {
    // The path of an entry relative to the root of the tree.
    using TreePath = ::foundation::os::PathText<::fixy::kPathBytes>;

public:
    FakeSysfsTree()
        : scratch_{crucible::test::make_scratch_directory(kTest).expect("the test makes a scratch directory")} {
        make_directory("devices");
        make_directory("devices/system");
        make_directory("devices/system/cpu");
        make_directory("devices/system/node");
    }

    FakeSysfsTree(const FakeSysfsTree&) = delete("the tree owns one directory on disk");
    FakeSysfsTree& operator=(const FakeSysfsTree&) = delete("the tree owns one directory on disk");

    void add_cpus(CpuCount count) const {
        for (std::uint32_t cpu = 0; cpu < std::to_underlying(count); ++cpu) {
            TreePath path{};
            path.append(::fixy::TextView{"devices/system/cpu/cpu"}).expect("the path of a CPU fits a path");
            path.append_decimal(cpu).expect("the path of a CPU fits a path");
            make_directory(path.c_text());
        }
    }

    void add_node(NodeNumber node, CpuList const& cpulist, DistanceRow const& distance) const {
        TreePath directory{};
        directory.append(::fixy::TextView{"devices/system/node/node"}).expect("the path of a node fits a path");
        directory.append_decimal(std::to_underlying(node)).expect("the path of a node fits a path");
        make_directory(directory.c_text());
        TreePath cpulist_path = directory;
        cpulist_path.append(::fixy::TextView{"/cpulist"}).expect("the path of a node file fits a path");
        write(cpulist_path.c_text(), cpulist.value());
        TreePath distance_path = directory;
        distance_path.append(::fixy::TextView{"/distance"}).expect("the path of a node file fits a path");
        write(distance_path.c_text(), distance.value());
    }

    // A file beside the node directories, as the kernel writes "online"
    // and "possible" there.  The probe must not read it as a node.
    void add_node_dir_file(NodeFileName const& name, NodeFileText const& contents) const {
        TreePath path{};
        path.append(::fixy::TextView{"devices/system/node/"}).expect("the path of a node file fits a path");
        path.append(name.value()).expect("the path of a node file fits a path");
        write(path.c_text(), contents.value());
    }

    // The facts of one CPU for the map of the CPUs: its directory, its
    // package and core ids, its SMT group and the CPUs of its L3 cache.
    void add_cpu_facts(std::uint32_t cpu, std::uint32_t package, std::uint32_t core, ::fixy::TextView siblings,
                       ::fixy::TextView l3) const {
        TreePath directory{};
        directory.append(::fixy::TextView{"devices/system/cpu/cpu"}).expect("the path of a CPU fits a path");
        directory.append_decimal(cpu).expect("the path of a CPU fits a path");
        make_directory(directory.c_text());
        make_directory_under(directory, "/topology");
        make_directory_under(directory, "/cache");
        make_directory_under(directory, "/cache/index3");
        ::fixy::FixedText<16> const package_text = number_text(package);
        ::fixy::FixedText<16> const core_text = number_text(core);
        write_under(directory, "/topology/physical_package_id", package_text.view());
        write_under(directory, "/topology/core_id", core_text.view());
        write_under(directory, "/topology/thread_siblings_list", siblings);
        write_under(directory, "/cache/index3/level", ::fixy::TextView{"3"});
        write_under(directory, "/cache/index3/shared_cpu_list", l3);
    }

    // The online file of a CPU directory, with its directory.
    void add_cpu_online(std::uint32_t cpu, ::fixy::TextView online) const {
        TreePath directory{};
        directory.append(::fixy::TextView{"devices/system/cpu/cpu"}).expect("the path of a CPU fits a path");
        directory.append_decimal(cpu).expect("the path of a CPU fits a path");
        make_directory(directory.c_text());
        write_under(directory, "/online", online);
    }

    // A file beside the CPU directories, such as isolated and nohz_full.
    void add_cpu_dir_file(::fixy::TextView name, ::fixy::TextView contents) const {
        TreePath path{};
        path.append(::fixy::TextView{"devices/system/cpu/"}).expect("the path of a CPU file fits a path");
        path.append(name).expect("the path of a CPU file fits a path");
        write(path.c_text(), contents);
    }

    // The root of the tree, for the probe.  The text borrows the tree.
    [[nodiscard]] ::fixy::TextView root() const& { return scratch_.path().view(); }
    void root() const&& = delete("the root names the path of a temporary tree");

private:
    // Makes the directory leaf under the directory.
    void make_directory_under(TreePath const& directory, ::fixy::TextView leaf) const {
        TreePath path = directory;
        path.append(leaf).expect("the path of a CPU file fits a path");
        make_directory(path.c_text());
    }

    // Writes the file leaf under the directory.
    void write_under(TreePath const& directory, ::fixy::TextView leaf, ::fixy::TextView contents) const {
        TreePath path = directory;
        path.append(leaf).expect("the path of a CPU file fits a path");
        write(path.c_text(), contents);
    }

    // The decimal text of a number.
    [[nodiscard]] static ::fixy::FixedText<16> number_text(std::uint32_t value) {
        ::fixy::FixedText<16> text{};
        static_cast<void>(::fixy::format(text, "{}", value).expect("a number fits sixteen characters"));
        return text;
    }

    void make_directory(::fixy::CText path) const {
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::fs::make_directory_at(kTest, scratch_.ref(), path).is_ok());
    }

    // Writes the contents and a line end to the file at path, as a sysfs
    // file holds them.
    void write(::fixy::CText path, ::fixy::TextView contents) const {
        using WriteTruncate = ::fixy::atom::fs::mode<::fixy::fs::open_mode::WriteTruncate>;
        bool const is_written =
            ::fixy::fs::mint_file_at<WriteTruncate>(kTest, scratch_.ref(), path)
                .match(
                    [contents](::fixy::Linear<::fixy::fs::FileOf<WriteTruncate>> opened) {
                        ::fixy::fs::FileOf<WriteTruncate> const file = std::move(opened).consume();
                        return ::fixy::fs::write_full(kTest, file.ref(), contents).is_ok()
                            && ::fixy::fs::write_full(kTest, file.ref(), ::fixy::TextView{"\n"}).is_ok();
                    },
                    [](::foundation::os::Errno) { return false; });
        CRUCIBLE_TEST_ASSERT(kTest, is_written);
    }

    ::fixy::fs::TemporaryDirectory scratch_;
};

// True when the topology names the nodes first and second, in that order.
[[nodiscard]] bool are_node_ids(::fixy::View<NumaNodeId const> got, std::uint8_t first, std::uint8_t second) noexcept {
    return got.size() == 2 && *got.get(0).expect("two nodes") == node_of(first)
        && *got.get(1).expect("two nodes") == node_of(second);
}

// A host with node0 and node2 and no node1.  Each accessor takes the id,
// so node 2 answers for the CPUs and the distances of node2, and node 1
// names nothing.  The sysfs distance row lists the distance to each online
// node in ascending order of node id, so the row of node2 is "21 10".
void test_sparse_numa_node_ids(::fixy::TestRunnerCtx const& test) {
    const FakeSysfsTree tree{};
    tree.add_cpus(CpuCount{4});
    tree.add_node(NodeNumber{0}, CpuList{"0-1"}, DistanceRow{"10 21"});
    tree.add_node(NodeNumber{2}, CpuList{"2-3"}, DistanceRow{"21 10"});
    tree.add_node_dir_file(NodeFileName{"online"}, NodeFileText{"0,2"});
    tree.add_node_dir_file(NodeFileName{"possible"}, NodeFileText{"0-3"});

    const auto ctx = TreeCtx{eff::testing::test()};
    const auto topo = Topology::probe_tree(ctx, tree.root());

    CRUCIBLE_TEST_ASSERT(test, topo.source() == Topology::Source::Sysfs);
    CRUCIBLE_TEST_ASSERT(test, topo.numa_nodes() == 2);
    NumaNodeId const node0 = NumaNodeId::constant<0>();
    NumaNodeId const node1 = NumaNodeId::constant<1>();
    NumaNodeId const node2 = NumaNodeId::constant<2>();
    CRUCIBLE_TEST_ASSERT(test, are_node_ids(topo.numa_node_ids(), 0, 2));
    CRUCIBLE_TEST_ASSERT(test, topo.cores_on_node(node0) == AffinityMask::range(0, 1));
    CRUCIBLE_TEST_ASSERT(test, topo.cores_on_node(node2) == AffinityMask::range(2, 3));
    CRUCIBLE_TEST_ASSERT(test, topo.cores_on_node(node1) == AffinityMask{});
    CRUCIBLE_TEST_ASSERT(test, topo.cores_on_node(NumaNodeId::constant<3>()) == AffinityMask{});

    CRUCIBLE_TEST_ASSERT(test, is_distance(topo.numa_distance(node0, node0), 10));
    CRUCIBLE_TEST_ASSERT(test, is_distance(topo.numa_distance(node0, node2), 21));
    CRUCIBLE_TEST_ASSERT(test, is_distance(topo.numa_distance(node2, node0), 21));
    CRUCIBLE_TEST_ASSERT(test, is_distance(topo.numa_distance(node2, node2), 10));
    // An id that names no node has no distance, and it does not read as
    // local.
    CRUCIBLE_TEST_ASSERT(test, topo.numa_distance(node1, node0).is_none());
    CRUCIBLE_TEST_ASSERT(test, topo.numa_distance(node0, node1).is_none());
    CRUCIBLE_TEST_ASSERT(test, topo.numa_distance(node1, node1).is_none());

    // Each CPU gives the id of the node that lists it, and a CPU that no
    // node lists gives no node, also a CPU past the last core of a mask.
    CRUCIBLE_TEST_ASSERT(test, is_node(topo.numa_node_of_cpu(CpuIndex{0}), 0)
                                   && is_node(topo.numa_node_of_cpu(CpuIndex{1}), 0));
    CRUCIBLE_TEST_ASSERT(test, is_node(topo.numa_node_of_cpu(CpuIndex{2}), 2)
                                   && is_node(topo.numa_node_of_cpu(CpuIndex{3}), 2));
    CRUCIBLE_TEST_ASSERT(test, topo.numa_node_of_cpu(CpuIndex{4}).is_none()
                                   && topo.numa_node_of_cpu(CpuIndex{4096}).is_none());
}

// A distance row whose length is not the node count is malformed, and it
// reads as the conventional row: 10 to the node itself and 20 elsewhere,
// placed by position.  The node here has id 2, which is past the end of a
// two-entry row, so a row indexed by id would lose the self-distance.
void test_malformed_distance_row_reads_conventional(::fixy::TestRunnerCtx const& test) {
    const FakeSysfsTree tree{};
    tree.add_cpus(CpuCount{2});
    tree.add_node(NodeNumber{0}, CpuList{"0"}, DistanceRow{"10 20"});
    tree.add_node(NodeNumber{2}, CpuList{"1"}, DistanceRow{"10"});

    const auto ctx = TreeCtx{eff::testing::test()};
    const auto topo = Topology::probe_tree(ctx, tree.root());

    CRUCIBLE_TEST_ASSERT(test,
                         is_distance(topo.numa_distance(NumaNodeId::constant<2>(), NumaNodeId::constant<2>()), 10));
    CRUCIBLE_TEST_ASSERT(test,
                         is_distance(topo.numa_distance(NumaNodeId::constant<2>(), NumaNodeId::constant<0>()), 20));
    CRUCIBLE_TEST_ASSERT(test,
                         is_distance(topo.numa_distance(NumaNodeId::constant<0>(), NumaNodeId::constant<2>()), 20));
}

// A CPU with no cache directory keeps the fallback cache sizes, and the
// probe still reads the NUMA nodes.  The tree names no L3 group, so it
// reads as one group of its two CPUs.  The tree gives no core id, so the
// core count is not a count of the tree, and the group does not read it.
void test_missing_cache_directory_still_reads_nodes(::fixy::TestRunnerCtx const& test) {
    const FakeSysfsTree tree{};
    tree.add_cpus(CpuCount{2});
    tree.add_node(NodeNumber{0}, CpuList{"0-1"}, DistanceRow{"10"});

    const auto ctx = TreeCtx{eff::testing::test()};
    const auto topo = Topology::probe_tree(ctx, tree.root());

    CRUCIBLE_TEST_ASSERT(test, topo.source() == Topology::Source::Sysfs);
    CRUCIBLE_TEST_ASSERT(test, topo.num_smt_threads() == 2);
    CRUCIBLE_TEST_ASSERT(test, topo.cores_on_node(NumaNodeId::constant<0>()) == AffinityMask::range(0, 1));
    CRUCIBLE_TEST_ASSERT(test, topo.largest_l3_group_cpus() == 2);
}

// The packages of this host, when the probe gives them, hold each thread and
// each core of the host one time, and each package holds a thread and a core.
// The count of the packages is not fixed.
void test_packages_cover_the_host() {
    auto& t = host();
    std::size_t threads = 0;
    std::size_t cores = 0;
    for (Topology::Package const& package : t.packages()) {
        CRUCIBLE_TEST_ASSERT(kTest, package.threads > 0 && package.cores > 0 && package.cores <= package.threads);
        threads += package.threads;
        cores += package.cores;
    }
    CRUCIBLE_TEST_ASSERT(kTest, t.packages().size() == 0 || (threads == t.num_smt_threads() && cores == t.num_cores()));
}

// Whether a package holds the counts that a planted tree gives it.
[[nodiscard]] bool is_package(Topology::Package const& package, std::size_t id, std::size_t threads, std::size_t cores,
                              std::size_t l3_groups, std::size_t numa_nodes) {
    return package.id == id && package.threads == threads && package.cores == cores && package.l3_groups == l3_groups
        && package.numa_nodes == numa_nodes;
}

// A host of two sockets that are not the same (test/CMakeLists.txt plants the
// tree).  Each package keeps its own counts: the package 0 has four threads
// on two cores, two L3 groups and two nodes, and the package 2 has two
// threads on two cores, one L3 group and one node.  The core ids of the
// package 2 number from 0 again, and they are not the cores of the package 0.
void test_packages_of_two_sockets() {
    const auto ctx = TreeCtx{eff::testing::test()};
    const auto topo = Topology::probe_tree(ctx, TWO_PACKAGE_SYSFS_ROOT);

    CRUCIBLE_TEST_ASSERT(kTest, topo.num_cores() == 4 && topo.num_smt_threads() == 6);
    CRUCIBLE_TEST_ASSERT(kTest, topo.numa_nodes() == 3 && topo.packages().size() == 2);
    std::size_t position = 0;
    for (Topology::Package const& package : topo.packages()) {
        CRUCIBLE_TEST_ASSERT(kTest, position != 0 || is_package(package, 0, 4, 2, 2, 2));
        CRUCIBLE_TEST_ASSERT(kTest, position != 1 || is_package(package, 2, 2, 2, 1, 1));
        ++position;
    }
}

// An L3 group whose two CPUs name the packages 0 and 1 is a fact that the
// probe refuses (test/fixy/CMakeLists.txt plants the tree).  The topology
// then gives no package, and its other facts stay.
void test_split_l3_group_refuses_the_packages() {
    const auto ctx = TreeCtx{eff::testing::test()};
    const auto topo = Topology::probe_tree(ctx, SPLIT_L3_SYSFS_ROOT);

    CRUCIBLE_TEST_ASSERT(kTest, topo.source() == Topology::Source::Sysfs);
    CRUCIBLE_TEST_ASSERT(kTest, topo.num_cores() == 2 && topo.largest_l3_group_cpus() == 2);
    CRUCIBLE_TEST_ASSERT(kTest, topo.packages().size() == 0);
}

// The CPU mask of a node of the planted tree of two sockets: the CPUs of the
// node that the affinity mask holds.  The node 2 is not in the tree, so it
// gives the empty mask.
void test_node_cpu_mask_of_two_sockets() {
    using ::foundation::algebra::lattices::AffinityMask;
    using ::foundation::os::NumaNodeId;
    const auto ctx = TreeCtx{eff::testing::test()};
    const auto topo = Topology::probe_tree(ctx, TWO_PACKAGE_SYSFS_ROOT);
    AffinityMask const every_cpu = AffinityMask::range(0, 7);

    CRUCIBLE_FATAL_INVARIANT(::fixy::topology::node_cpu_mask(topo, NumaNodeId::constant<0>(), every_cpu)
                             == AffinityMask::range(0, 1));
    CRUCIBLE_FATAL_INVARIANT(::fixy::topology::node_cpu_mask(topo, NumaNodeId::constant<3>(), every_cpu)
                             == AffinityMask::range(4, 5));
    CRUCIBLE_FATAL_INVARIANT(::fixy::topology::node_cpu_mask(topo, NumaNodeId::constant<1>(), AffinityMask::single(3))
                             == AffinityMask::single(3));
    CRUCIBLE_FATAL_INVARIANT(::fixy::topology::node_cpu_mask(topo, NumaNodeId::constant<1>(), AffinityMask::single(0))
                             == AffinityMask{});
    CRUCIBLE_FATAL_INVARIANT(::fixy::topology::node_cpu_mask(topo, NumaNodeId::constant<2>(), every_cpu)
                             == AffinityMask{});
}

// A text of the files of a planted tree.
using PlantText = ::fixy::FixedText<64>;

// The text of one CPU, of a pair of CPUs, and of two ranges of CPUs.
[[nodiscard]] PlantText plant_one(std::uint32_t cpu) {
    PlantText text{};
    static_cast<void>(::fixy::format(text, "{}", cpu).expect("a planted text fits 64 characters"));
    return text;
}

[[nodiscard]] PlantText plant_pair(std::uint32_t first, std::uint32_t second) {
    PlantText text{};
    static_cast<void>(::fixy::format(text, "{},{}", first, second).expect("a planted text fits 64 characters"));
    return text;
}

[[nodiscard]] PlantText plant_ranges(std::uint32_t first, std::uint32_t last, std::uint32_t second_first,
                                     std::uint32_t second_last) {
    PlantText text{};
    static_cast<void>(::fixy::format(text, "{}-{},{}-{}", first, last, second_first, second_last)
                          .expect("a planted text fits 64 characters"));
    return text;
}

// The scaled bench host: 2 packages, each of 3 L3 groups of 4 cores.  Core k
// is CPU k, and its sibling is CPU k + 24, apart from the cores 3 and 15,
// whose SMT is off.  CPU 27 has no directory, and CPU 39 has one with online
// 0.  The package 0 holds node 0 (its group 0) and node 1 (its groups 1 and
// 2), and the package 1 holds node 2 and node 3 in the same way.  CPUs 20 to
// 23 and 44 to 47 are isolated, and CPUs 22 and 23 have no tick.
void plant_scaled_host(FakeSysfsTree const& tree) {
    for (std::uint32_t core = 0; core < 24; ++core) {
        std::uint32_t const package = core / 12;
        std::uint32_t const first = core - core % 4;
        bool const is_smt_off = core == 3 || core == 15;
        bool const is_first_group = first % 12 == 0;
        PlantText const l3 = plant_ranges(first, first + 3, first + 24, first + (is_first_group ? 26 : 27));
        PlantText const siblings = is_smt_off ? plant_one(core) : plant_pair(core, core + 24);
        tree.add_cpu_facts(core, package, core % 12, siblings.view(), l3.view());
        if (!is_smt_off) tree.add_cpu_facts(core + 24, package, core % 12, siblings.view(), l3.view());
    }
    tree.add_cpu_online(39, "0");
    tree.add_node(NodeNumber{0}, CpuList{"0-3,24-26"}, DistanceRow{"10 12 32 32"});
    tree.add_node(NodeNumber{1}, CpuList{"4-11,28-35"}, DistanceRow{"12 10 32 32"});
    tree.add_node(NodeNumber{2}, CpuList{"12-15,36-38"}, DistanceRow{"32 32 10 12"});
    tree.add_node(NodeNumber{3}, CpuList{"16-23,40-47"}, DistanceRow{"32 32 12 10"});
    tree.add_cpu_dir_file("isolated", "20-23,44-47");
    tree.add_cpu_dir_file("nohz_full", "22-23");
}

// The mask of a list of CPUs, for a check.
[[nodiscard]] AffinityMask mask_of_list(::fixy::TextView list) {
    return parse_cpu_list(list).expect("a planted list names CPUs of a mask");
}

// The victims of a thief of an order, as the CPUs and the rings of the walk.
struct Victims {
    ::fixy::FixedList<Victim, 1024> walk{};
    bool is_worker = false;
};

[[nodiscard]] Victims victims_of(StealOrder const& order, std::uint32_t thief) {
    Victims victims{};
    victims.is_worker = order.visit_victims(CpuIndex{thief}, [&victims](Victim victim) noexcept {
        static_cast<void>(victims.walk.append(victim).expect("an order holds at most 1024 workers"));
        return StealStep::next;
    });
    return victims;
}

// True when the walk is the CPUs of the list, each in the ring.
template <std::size_t Count>
[[nodiscard]] bool is_walk(::fixy::View<Victim const> walk, std::size_t first,
                           ::fixy::FixedArray<std::uint32_t, Count> const& cpus, CpuDistance ring) {
    std::size_t position = first;
    for (std::uint32_t const cpu : cpus) {
        bool const is_victim = walk.get(position).is_some_and([cpu, ring](auto const& victim) noexcept {
            return (*victim).cpu == CpuIndex{cpu} && (*victim).ring == ring;
        });
        if (!is_victim) return false;
        ++position;
    }
    return true;
}

// The map of the scaled host: the facts of each CPU, its siblings, its node in
// O(1), the isolated and nohz_full CPUs, and no facts for a CPU with no
// directory or with online 0.  The map is a snapshot of the probe.
void test_map_of_the_scaled_host() {
    FakeSysfsTree const tree{};
    plant_scaled_host(tree);
    const auto ctx = TreeCtx{eff::testing::test()};
    const auto topo = Topology::probe_tree(ctx, tree.root());

    CRUCIBLE_TEST_ASSERT(kTest, topo.source() == Topology::Source::Sysfs);
    CRUCIBLE_TEST_ASSERT(kTest, topo.online_cpus() == mask_of_list("0-26,28-38,40-47"));
    CRUCIBLE_TEST_ASSERT(kTest, topo.facts_of(CpuIndex{27}).is_none() && topo.facts_of(CpuIndex{39}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, topo.siblings_of(CpuIndex{0}) == AffinityMask::single(24));
    CRUCIBLE_TEST_ASSERT(kTest, topo.siblings_of(CpuIndex{24}) == AffinityMask::single(0));
    CRUCIBLE_TEST_ASSERT(kTest, topo.siblings_of(CpuIndex{3}) == AffinityMask{});
    CRUCIBLE_TEST_ASSERT(kTest, topo.isolated_cpus() == mask_of_list("20-23,44-47"));
    CRUCIBLE_TEST_ASSERT(kTest, topo.nohz_full_cpus() == mask_of_list("22-23"));
    CRUCIBLE_TEST_ASSERT(kTest, topo.facts_of(CpuIndex{22}).is_some_and([](CpuFacts const& facts) noexcept {
        return facts.isolation() == Isolation::Isolated && facts.tick() == Tick::NohzFull;
    }));
    CRUCIBLE_TEST_ASSERT(kTest, topo.facts_of(CpuIndex{0}).is_some_and([](CpuFacts const& facts) noexcept {
        return facts.isolation() == Isolation::Shared && facts.tick() == Tick::Periodic && facts.core().is_some()
            && facts.l3().is_some() && facts.package().is_some() && is_node(facts.node(), 0);
    }));
    CRUCIBLE_TEST_ASSERT(kTest, is_node(topo.numa_node_of_cpu(CpuIndex{5}), 1)
                                    && is_node(topo.numa_node_of_cpu(CpuIndex{38}), 2)
                                    && topo.numa_node_of_cpu(CpuIndex{39}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, topo.level_order() == LevelOrder::L3InNode);
}

// The distance classes of the scaled host, nearest level first.  A CPU with
// no facts is far from each CPU.
void test_distances_of_the_scaled_host() {
    FakeSysfsTree const tree{};
    plant_scaled_host(tree);
    const auto ctx = TreeCtx{eff::testing::test()};
    const auto topo = Topology::probe_tree(ctx, tree.root());

    CRUCIBLE_TEST_ASSERT(kTest, topo.distance_of(CpuIndex{0}, CpuIndex{0}) == CpuDistance::Same);
    CRUCIBLE_TEST_ASSERT(kTest, topo.distance_of(CpuIndex{0}, CpuIndex{24}) == CpuDistance::Sibling);
    CRUCIBLE_TEST_ASSERT(kTest, topo.distance_of(CpuIndex{0}, CpuIndex{1}) == CpuDistance::L3Group);
    CRUCIBLE_TEST_ASSERT(kTest, topo.distance_of(CpuIndex{4}, CpuIndex{8}) == CpuDistance::Node);
    CRUCIBLE_TEST_ASSERT(kTest, topo.distance_of(CpuIndex{0}, CpuIndex{4}) == CpuDistance::Package);
    CRUCIBLE_TEST_ASSERT(kTest, topo.distance_of(CpuIndex{0}, CpuIndex{12}) == CpuDistance::Remote);
    CRUCIBLE_TEST_ASSERT(kTest, topo.distance_of(CpuIndex{0}, CpuIndex{27}) == CpuDistance::Remote);
}

// The steal order of the scaled host.  CPU 0 tries its sibling, then its L3
// group, then the other node of its package, then the other package, two
// rounds of each ring.  Its node holds only its L3 group, so that ring is
// empty.  CPU 1 starts its L3 ring at the worker after it, and wraps.  A CPU of
// no worker has no walk.
void test_steal_order_of_the_scaled_host() {
    FakeSysfsTree const tree{};
    plant_scaled_host(tree);
    const auto ctx = TreeCtx{eff::testing::test()};
    const auto topo = Topology::probe_tree(ctx, tree.root());
    StealOrder const order = order_steals(eff::testing::test().alloc, topo, AffinityMask::range(0, 47))
                                 .expect("the scaled host is no refused tree");
    CRUCIBLE_TEST_ASSERT(kTest, order.count() == 46);

    Victims const of_zero = victims_of(order, 0);
    ::fixy::View<Victim const> const walk = of_zero.walk.view();
    CRUCIBLE_TEST_ASSERT(kTest, of_zero.is_worker && walk.size() == 2 * 45);
    ::fixy::FixedArray<std::uint32_t, 5> const group_of_zero{1, 25, 2, 26, 3};
    ::fixy::FixedArray<std::uint32_t, 16> const package_of_zero{4, 28, 5, 29, 6,  30, 7,  31,
                                                                8, 32, 9, 33, 10, 34, 11, 35};
    ::fixy::FixedArray<std::uint32_t, 7> const remote_of_zero{12, 36, 13, 37, 14, 38, 15};
    CRUCIBLE_TEST_ASSERT(kTest, is_walk(walk, 0, ::fixy::FixedArray<std::uint32_t, 2>{24, 24}, CpuDistance::Sibling));
    CRUCIBLE_TEST_ASSERT(kTest, is_walk(walk, 2, group_of_zero, CpuDistance::L3Group)
                                    && is_walk(walk, 7, group_of_zero, CpuDistance::L3Group));
    CRUCIBLE_TEST_ASSERT(kTest, is_walk(walk, 12, package_of_zero, CpuDistance::Package)
                                    && is_walk(walk, 28, package_of_zero, CpuDistance::Package));
    CRUCIBLE_TEST_ASSERT(kTest, is_walk(walk, 44, remote_of_zero, CpuDistance::Remote)
                                    && is_walk(walk, 67, remote_of_zero, CpuDistance::Remote));

    Victims const of_one = victims_of(order, 1);
    CRUCIBLE_TEST_ASSERT(
        kTest, is_walk(of_one.walk.view(), 0, ::fixy::FixedArray<std::uint32_t, 2>{25, 25}, CpuDistance::Sibling));
    CRUCIBLE_TEST_ASSERT(kTest, is_walk(of_one.walk.view(), 2, ::fixy::FixedArray<std::uint32_t, 5>{2, 26, 3, 0, 24},
                                        CpuDistance::L3Group));
    CRUCIBLE_TEST_ASSERT(kTest, !victims_of(order, 27).is_worker && !victims_of(order, 1023).is_worker);
}

// A retry answer visits the same victim one more time, a second retry goes on,
// and a stop ends the walk.
void test_steal_order_retry_and_stop() {
    FakeSysfsTree const tree{};
    plant_scaled_host(tree);
    const auto ctx = TreeCtx{eff::testing::test()};
    const auto topo = Topology::probe_tree(ctx, tree.root());
    StealOrder const order = order_steals(eff::testing::test().alloc, topo, AffinityMask::range(0, 47))
                                 .expect("the scaled host is no refused tree");
    ::fixy::FixedList<Victim, 1024> walk{};
    static_cast<void>(order.visit_victims(CpuIndex{0}, [&walk](Victim victim) noexcept {
        static_cast<void>(walk.append(victim).expect("an order holds at most 1024 workers"));
        if (walk.size() == 7) return StealStep::stop;
        return StealStep::retry;
    }));
    // Each victim takes two visits: the retry and the second retry.  The
    // sibling takes them in each of its two rounds, and the seventh visit
    // stops the walk.
    CRUCIBLE_TEST_ASSERT(kTest, walk.size() == 7);
    CRUCIBLE_TEST_ASSERT(
        kTest, is_walk(walk.view(), 0, ::fixy::FixedArray<std::uint32_t, 4>{24, 24, 24, 24}, CpuDistance::Sibling)
                   && is_walk(walk.view(), 4, ::fixy::FixedArray<std::uint32_t, 3>{1, 1, 25}, CpuDistance::L3Group));
}

// For each worker of the order, no ring names the worker itself, and each
// other worker appears in the two rounds of one ring.
void test_steal_order_names_each_other_worker_twice() {
    FakeSysfsTree const tree{};
    plant_scaled_host(tree);
    const auto ctx = TreeCtx{eff::testing::test()};
    const auto topo = Topology::probe_tree(ctx, tree.root());
    AffinityMask const workers = mask_of_list("0-11,16-26,30-47");
    StealOrder const order =
        order_steals(eff::testing::test().alloc, topo, workers).expect("the scaled host is no refused tree");
    AffinityMask const known = ::foundation::algebra::lattices::AffinityLattice::meet(workers, topo.online_cpus());
    CRUCIBLE_TEST_ASSERT(kTest, order.count() == known.popcount());
    for (CpuIndex const thief : known) {
        AffinityMask seen{};
        AffinityMask seen_twice{};
        bool is_twice_at_most = true;
        bool const is_worker =
            order.visit_victims(thief, [&seen, &seen_twice, &is_twice_at_most, thief](Victim victim) noexcept {
                AffinityMask const one =
                    ::foundation::algebra::lattices::mask_of_cpu(victim.cpu).value_or(AffinityMask{});
                is_twice_at_most = is_twice_at_most && victim.cpu != thief && !seen_twice.holds(victim.cpu);
                if (seen.holds(victim.cpu)) {
                    seen_twice = ::foundation::algebra::lattices::AffinityLattice::join(seen_twice, one);
                }
                seen = ::foundation::algebra::lattices::AffinityLattice::join(seen, one);
                return StealStep::next;
            });
        CRUCIBLE_TEST_ASSERT(kTest, is_worker && is_twice_at_most && seen == seen_twice
                                        && seen.popcount() + 1U == known.popcount());
    }
}

namespace cc = ::fixy::concurrent;

// The trust of a host that keeps the SMT pairs of its declaration, which the
// plans of the planted hosts take, and the trust of a host whose measure
// finds that its declared pairs share no core.
constexpr HostTrust kDeclared = HostTrust::of_declaration(SmtDeclaration::trusted);
constexpr HostTrust kNoPairs =
    HostTrust::of_measure(MeasuredTrust{.levels = LevelTrust::of_declaration(SmtDeclaration::trusted)
                                                      .with(TopologyLevel::sibling, LevelConfidence::contradicted),
                                        .covered = AffinityMask::range(0, 47)},
                          SmtDeclaration::trusted);

// One CPU of each core of the scaled host: the lowest CPU of each core of the
// mask, no sibling of a taken CPU, and no core with a busy CPU.
void test_one_cpu_of_each_free_core() {
    FakeSysfsTree const tree{};
    plant_scaled_host(tree);
    const auto ctx = TreeCtx{eff::testing::test()};
    const auto topo = Topology::probe_tree(ctx, tree.root());
    CRUCIBLE_TEST_ASSERT(kTest, one_cpu_of_each_free_core(topo, AffinityMask::range(0, 47), AffinityMask{})
                                    == mask_of_list("0-23"));
    CRUCIBLE_TEST_ASSERT(kTest, one_cpu_of_each_free_core(topo, AffinityMask::range(0, 47), AffinityMask::single(24))
                                    == mask_of_list("1-23"));
    CRUCIBLE_TEST_ASSERT(kTest, one_cpu_of_each_free_core(topo, mask_of_list("24-30"), AffinityMask{})
                                    == mask_of_list("24-26,28-30"));
}

// The places of a plan as two lists of dense positions, for a check.
template <std::size_t Max, std::size_t Count>
[[nodiscard]] bool has_places(cc::WorkerPlan<Max> const& plan, ::fixy::FixedArray<std::uint16_t, Count> const& groups,
                              ::fixy::FixedArray<std::uint16_t, Count> const& nodes) {
    if (plan.count() != Count) return false;
    std::size_t position = 0;
    bool is_same = true;
    for (cc::WorkerPlace const place : plan.places()) {
        ::fixy::Index<Count> const at = ::fixy::Index<Count>::check(position).expect("a place of the plan");
        is_same = is_same && place.group == cc::PlaceGroup{groups.at(at)} && place.node == cc::PlaceNode{nodes.at(at)};
        ++position;
    }
    return is_same;
}

// The walk of a thief of a plan.
template <std::size_t Max>
[[nodiscard]] ::fixy::FixedList<cc::VictimWorker, 256> walk_of(cc::WorkerPlan<Max> const& plan,
                                                               ::fixy::Option<cc::RosterWorker> thief) {
    ::fixy::FixedList<cc::VictimWorker, 256> walk{};
    plan.visit_victims(thief, [&walk](cc::VictimWorker victim) noexcept {
        static_cast<void>(walk.append(victim).expect("a walk of a test plan holds at most 256 visits"));
        return StealStep::next;
    });
    return walk;
}

// True when the walk holds the workers of the list from first, each in the
// ring.
template <std::size_t Count>
[[nodiscard]] bool is_worker_walk(::fixy::View<cc::VictimWorker const> walk, std::size_t first,
                                  ::fixy::FixedArray<std::uint32_t, Count> const& workers, CpuDistance ring) {
    std::size_t position = first;
    for (std::uint32_t const worker : workers) {
        bool const is_victim = walk.get(position).is_some_and([worker, ring](auto const& victim) noexcept {
            return (*victim).worker == cc::RosterWorker{worker} && (*victim).ring == ring;
        });
        if (!is_victim) return false;
        ++position;
    }
    return true;
}

// The CPUs of the scaled host.
constexpr cc::PoolCpus kScaledCpus = cc::PoolCpus::in_mask(AffinityMask::range(0, 47));

// A pool of few workers begins in the L3 group of the thread that starts it, then goes
// to its node, its package and the rest.  The claim and the plan take the same cores.
void test_pool_begins_near_its_starter() {
    FakeSysfsTree const tree{};
    plant_scaled_host(tree);
    const auto ctx = TreeCtx{eff::testing::test()};
    const auto topo = Topology::probe_tree(ctx, tree.root());
    // CPU 33 is the sibling of the core 9, in the group of the cores 8 to 11.
    cc::PoolCpus cpus = kScaledCpus;
    cpus.starter = ::fixy::some(CpuIndex{33});
    for (auto const& [count, cores] : ::fixy::FixedArray<::fixy::Record<std::uint32_t, ::fixy::TextView>, 4>{
             ::fixy::Record<std::uint32_t, ::fixy::TextView>{4u, "8-11"},
             ::fixy::Record<std::uint32_t, ::fixy::TextView>{6u, "4-5,8-11"},
             ::fixy::Record<std::uint32_t, ::fixy::TextView>{10u, "0-1,4-11"},
             ::fixy::Record<std::uint32_t, ::fixy::TextView>{13u, "0-12"}}) {
        cc::CpuClaims claims{};
        cc::CpuSetClaim const claim =
            cc::claim_pool_cores(eff::testing::test().alloc, claims, topo, kDeclared, cpus, cc::WorkerCount{count});
        CRUCIBLE_TEST_ASSERT(kTest, claim.cpus() == mask_of_list(cores));
        cc::HostPlan<64> const plan = cc::build_host_plan<64>(eff::testing::test().alloc, topo, kDeclared, cpus,
                                                              cc::WorkerCount{count}, cc::CallerPlace::none)
                                          .expect("the scaled host has cores");
        AffinityMask planned{};
        for (std::uint32_t worker = 0; worker < plan.count(); ++worker) {
            for (CpuIndex const cpu : plan.cpu_of(cc::RosterWorker{worker}))
                planned = join_of(planned, ::foundation::algebra::lattices::mask_of_cpu(cpu).expect("a CPU of a mask"));
        }
        CRUCIBLE_TEST_ASSERT(kTest, planned == claim.cpus());
    }
    pass(kTest, "  a pool of few workers begins in the L3 group of its starter\n");
}

// The mask of a worker is its L3 group, with no isolated CPU.  A worker on an isolated
// CPU takes that CPU alone, and a host with no trusted L3 group gives the node.
void test_masks_of_the_workers() {
    FakeSysfsTree const tree{};
    plant_scaled_host(tree);
    const auto ctx = TreeCtx{eff::testing::test()};
    const auto topo = Topology::probe_tree(ctx, tree.root());
    cc::HostPlan<64> const plan = cc::build_host_plan<64>(eff::testing::test().alloc, topo, kDeclared, kScaledCpus,
                                                          cc::WorkerCount{64}, cc::CallerPlace::first_worker)
                                      .expect("the scaled host has cores");
    CRUCIBLE_TEST_ASSERT(kTest, plan.mask_of(cc::RosterWorker{0}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, plan.mask_of(cc::RosterWorker{3}) == ::fixy::some(mask_of_list("0-3,24-26")));
    CRUCIBLE_TEST_ASSERT(kTest, plan.mask_of(cc::RosterWorker{17}) == ::fixy::some(mask_of_list("16-19,40-43")));
    CRUCIBLE_TEST_ASSERT(kTest, plan.mask_of(cc::RosterWorker{21}) == ::fixy::some(AffinityMask::single(21)));
    CRUCIBLE_TEST_ASSERT(kTest, plan.mask_of(cc::RosterWorker{24}).is_none());

    ::fixy::topology::HostTrust const no_groups = ::fixy::topology::HostTrust::of_measure(
        ::fixy::topology::MeasuredTrust{
            .levels =
                ::fixy::topology::LevelTrust::of_declaration(::fixy::topology::SmtDeclaration::trusted)
                    .with(::fixy::topology::TopologyLevel::l3_group, ::fixy::topology::LevelConfidence::contradicted),
            .covered = AffinityMask::range(0, 47)},
        ::fixy::topology::SmtDeclaration::trusted);
    cc::HostPlan<64> const on_nodes = cc::build_host_plan<64>(eff::testing::test().alloc, topo, no_groups, kScaledCpus,
                                                              cc::WorkerCount{64}, cc::CallerPlace::none)
                                          .expect("the scaled host has cores");
    CRUCIBLE_TEST_ASSERT(kTest, on_nodes.mask_of(cc::RosterWorker{5}) == ::fixy::some(mask_of_list("4-11,28-35")));
    pass(kTest, "  each worker takes the CPUs of its L3 group, and an isolated CPU alone\n");
}

// The plan of each core of the scaled host: one worker on the lowest CPU of
// each core, in the order of the topology, with dense groups and nodes that a
// roster takes.
void test_worker_plan_of_the_scaled_host() {
    FakeSysfsTree const tree{};
    plant_scaled_host(tree);
    const auto ctx = TreeCtx{eff::testing::test()};
    const auto topo = Topology::probe_tree(ctx, tree.root());
    cc::HostPlan<64> const plan = cc::build_host_plan<64>(eff::testing::test().alloc, topo, kDeclared, kScaledCpus,
                                                          cc::WorkerCount{64}, cc::CallerPlace::none)
                                      .expect("the scaled host has cores");
    CRUCIBLE_TEST_ASSERT(kTest, plan.count() == 24);
    bool is_each_core = true;
    for (std::uint32_t worker = 0; worker < 24; ++worker) {
        is_each_core = is_each_core && plan.cpu_of(cc::RosterWorker{worker}).is_some_and([worker](auto cpu) noexcept {
            return cpu == CpuIndex{worker};
        });
    }
    CRUCIBLE_TEST_ASSERT(kTest, is_each_core && plan.cpu_of(cc::RosterWorker{24}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, has_places(plan.workers,
                                           ::fixy::FixedArray<std::uint16_t, 24>{0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
                                                                                 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5},
                                           ::fixy::FixedArray<std::uint16_t, 24>{0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1,
                                                                                 2, 2, 2, 2, 3, 3, 3, 3, 3, 3, 3, 3}));
    cc::SleepRoster<64> const roster{plan.workers.places(), ::foundation::os::WaitBudget::zero()};
    static_cast<void>(roster);
}

// A plan of fewer workers than cores fills the first L3 group first, and a
// plan whose first worker is the caller gives it no CPU.
void test_worker_plan_of_few_workers() {
    FakeSysfsTree const tree{};
    plant_scaled_host(tree);
    const auto ctx = TreeCtx{eff::testing::test()};
    const auto topo = Topology::probe_tree(ctx, tree.root());
    cc::HostPlan<64> const plan = cc::build_host_plan<64>(eff::testing::test().alloc, topo, kDeclared, kScaledCpus,
                                                          cc::WorkerCount{6}, cc::CallerPlace::first_worker)
                                      .expect("the scaled host has cores");
    CRUCIBLE_TEST_ASSERT(kTest, has_places(plan.workers, ::fixy::FixedArray<std::uint16_t, 6>{0, 0, 0, 0, 1, 1},
                                           ::fixy::FixedArray<std::uint16_t, 6>{0, 0, 0, 0, 1, 1}));
    CRUCIBLE_TEST_ASSERT(kTest, plan.cpu_of(cc::RosterWorker{0}).is_none());
    CRUCIBLE_TEST_ASSERT(
        kTest, plan.cpu_of(cc::RosterWorker{5}).is_some_and([](auto cpu) noexcept { return cpu == CpuIndex{5}; }));
}

// The walks of a plan of the scaled host: worker 0 tries its L3 group, then
// its package, then the other package, two rounds of each ring.  Worker 5
// starts each ring after itself and wraps.  A thief with no index, or past
// the workers, walks each worker one time.
void test_worker_plan_walks() {
    FakeSysfsTree const tree{};
    plant_scaled_host(tree);
    const auto ctx = TreeCtx{eff::testing::test()};
    const auto topo = Topology::probe_tree(ctx, tree.root());
    cc::HostPlan<64> const plan = cc::build_host_plan<64>(eff::testing::test().alloc, topo, kDeclared, kScaledCpus,
                                                          cc::WorkerCount{64}, cc::CallerPlace::none)
                                      .expect("the scaled host has cores");
    using Some = ::fixy::Option<cc::RosterWorker>;

    ::fixy::FixedList<cc::VictimWorker, 256> const of_zero = walk_of(plan.workers, Some::some(cc::RosterWorker{0}));
    CRUCIBLE_TEST_ASSERT(kTest, of_zero.size() == 2 * 23);
    CRUCIBLE_TEST_ASSERT(kTest,
                         is_worker_walk(of_zero.view(), 0, ::fixy::FixedArray<std::uint32_t, 6>{1, 2, 3, 1, 2, 3},
                                        CpuDistance::L3Group));
    CRUCIBLE_TEST_ASSERT(kTest, is_worker_walk(of_zero.view(), 6,
                                               ::fixy::FixedArray<std::uint32_t, 8>{4, 5, 6, 7, 8, 9, 10, 11},
                                               CpuDistance::Package));
    CRUCIBLE_TEST_ASSERT(
        kTest, is_worker_walk(of_zero.view(), 22,
                              ::fixy::FixedArray<std::uint32_t, 12>{12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23},
                              CpuDistance::Remote));

    ::fixy::FixedList<cc::VictimWorker, 256> const of_five = walk_of(plan.workers, Some::some(cc::RosterWorker{5}));
    CRUCIBLE_TEST_ASSERT(
        kTest,
        is_worker_walk(of_five.view(), 0, ::fixy::FixedArray<std::uint32_t, 6>{6, 7, 4, 6, 7, 4}, CpuDistance::L3Group)
            && is_worker_walk(of_five.view(), 6, ::fixy::FixedArray<std::uint32_t, 8>{8, 9, 10, 11, 8, 9, 10, 11},
                              CpuDistance::Node)
            && is_worker_walk(of_five.view(), 14, ::fixy::FixedArray<std::uint32_t, 8>{0, 1, 2, 3, 0, 1, 2, 3},
                              CpuDistance::Package));

    ::fixy::FixedList<cc::VictimWorker, 256> const of_caller = walk_of(plan.workers, Some{});
    ::fixy::FixedList<cc::VictimWorker, 256> const of_past = walk_of(plan.workers, Some::some(cc::RosterWorker{30}));
    CRUCIBLE_TEST_ASSERT(kTest, of_caller.size() == 24 && of_past.size() == 24);
    CRUCIBLE_TEST_ASSERT(
        kTest, is_worker_walk(of_caller.view(), 0, ::fixy::FixedArray<std::uint32_t, 3>{0, 1, 2}, CpuDistance::Remote)
                   && is_worker_walk(of_past.view(), 21, ::fixy::FixedArray<std::uint32_t, 3>{21, 22, 23},
                                     CpuDistance::Remote));
}

// A pool keeps off the spin cores: the claim of its cores takes no core with a
// claimed CPU, such as the CPU of a thread that spins, and no core with an
// isolated or nohz_full CPU.  A second pool takes no core of the first, and
// takes them after the first gives them back.
void test_pool_keeps_off_the_spin_cores() {
    FakeSysfsTree const tree{};
    plant_scaled_host(tree);
    const auto ctx = TreeCtx{eff::testing::test()};
    const auto topo = Topology::probe_tree(ctx, tree.root());
    cc::CpuClaims claims{};
    ::fixy::FixedArray<CpuIndex, 1> const spin_cpu{CpuIndex{4}};
    cc::CpuSetClaim const spin = claims.claim_each(spin_cpu.view(), 1);
    CRUCIBLE_TEST_ASSERT(kTest, spin.cpus() == AffinityMask::single(4));
    {
        cc::CpuSetClaim const pool =
            cc::claim_pool_cores(eff::testing::test().alloc, claims, topo, kDeclared, kScaledCpus, cc::WorkerCount{64});
        CRUCIBLE_TEST_ASSERT(kTest, pool.cpus() == mask_of_list("0-3,5-19"));
        cc::HostPlan<64> const plan =
            cc::build_host_plan<64>(eff::testing::test().alloc, topo, kDeclared,
                                    cc::PoolCpus{.cores = pool.cpus(), .room = kScaledCpus.room}, cc::WorkerCount{64},
                                    cc::CallerPlace::none)
                .expect("the claim holds cores");
        CRUCIBLE_TEST_ASSERT(kTest, plan.count() == 19);
        // The masks hold the whole groups, also the CPUs that the pool did not claim.
        CRUCIBLE_TEST_ASSERT(kTest, plan.mask_of(cc::RosterWorker{4}) == ::fixy::some(mask_of_list("4-7,28-31")));
        cc::CpuSetClaim const second =
            cc::claim_pool_cores(eff::testing::test().alloc, claims, topo, kDeclared, kScaledCpus, cc::WorkerCount{64});
        CRUCIBLE_TEST_ASSERT(kTest, second.cpus().is_empty());
    }
    cc::CpuSetClaim const after =
        cc::claim_pool_cores(eff::testing::test().alloc, claims, topo, kDeclared, kScaledCpus, cc::WorkerCount{4});
    CRUCIBLE_TEST_ASSERT(kTest, after.cpus() == mask_of_list("0-3"));
    CRUCIBLE_TEST_ASSERT(kTest, claims.claimed() == mask_of_list("0-4"));
}

// A trust whose SMT level is contradicted counts each CPU as its own core:
// the plan takes each online CPU of the scaled host, and the claim of a pool
// keeps off only the claimed, isolated and nohz_full CPUs themselves, and not
// their declared siblings.
void test_pool_of_untrusted_pairs() {
    FakeSysfsTree const tree{};
    plant_scaled_host(tree);
    const auto ctx = TreeCtx{eff::testing::test()};
    const auto topo = Topology::probe_tree(ctx, tree.root());
    cc::HostPlan<64> const plan = cc::build_host_plan<64>(eff::testing::test().alloc, topo, kNoPairs, kScaledCpus,
                                                          cc::WorkerCount{64}, cc::CallerPlace::none)
                                      .expect("the scaled host has CPUs");
    CRUCIBLE_TEST_ASSERT(kTest, plan.count() == 46);
    cc::CpuClaims claims{};
    ::fixy::FixedArray<CpuIndex, 1> const spin_cpu{CpuIndex{4}};
    cc::CpuSetClaim const spin = claims.claim_each(spin_cpu.view(), 1);
    CRUCIBLE_TEST_ASSERT(kTest, spin.cpus() == AffinityMask::single(4));
    cc::CpuSetClaim const pool =
        cc::claim_pool_cores(eff::testing::test().alloc, claims, topo, kNoPairs, kScaledCpus, cc::WorkerCount{64});
    CRUCIBLE_TEST_ASSERT(kTest, pool.cpus() == mask_of_list("0-3,5-19,24-26,28-38,40-43"));
    pass(kTest, "  a contradicted SMT level gives a plan and a pool each online CPU\n");
}

// A mask with no online CPU and a refused tree give a refusal.  A flat plan
// holds one group and one node, and one ring of each worker.
void test_worker_plan_refusals_and_flat_plan() {
    const auto ctx = TreeCtx{eff::testing::test()};
    {
        FakeSysfsTree const tree{};
        plant_scaled_host(tree);
        const auto topo = Topology::probe_tree(ctx, tree.root());
        CRUCIBLE_TEST_ASSERT(
            kTest, cc::build_host_plan<8>(eff::testing::test().alloc, topo, kDeclared,
                                          cc::PoolCpus::in_mask(AffinityMask::single(39)), cc::WorkerCount{2},
                                          cc::CallerPlace::none)
                       .is_err_and([](cc::PlanRefusal refusal) noexcept { return refusal == cc::PlanRefusal::NoCpu; }));
    }
    {
        FakeSysfsTree const tree{};
        tree.add_cpu_facts(0, 0, 0, "0,1024", "0-1");
        tree.add_cpu_facts(1, 0, 1, "1", "0-1");
        const auto topo = Topology::probe_tree(ctx, tree.root());
        CRUCIBLE_TEST_ASSERT(kTest, cc::build_host_plan<8>(eff::testing::test().alloc, topo, kDeclared,
                                                           cc::PoolCpus::in_mask(AffinityMask::range(0, 1)),
                                                           cc::WorkerCount{2}, cc::CallerPlace::none)
                                        .is_err_and([](cc::PlanRefusal refusal) noexcept {
                                            return refusal == cc::PlanRefusal::CpuPastCapacity;
                                        }));
    }
    cc::WorkerPlan<8> const flat = cc::WorkerPlan<8>::flat(cc::WorkerCount{3});
    CRUCIBLE_TEST_ASSERT(kTest, has_places(flat, ::fixy::FixedArray<std::uint16_t, 3>{0, 0, 0},
                                           ::fixy::FixedArray<std::uint16_t, 3>{0, 0, 0}));
    ::fixy::FixedList<cc::VictimWorker, 256> const of_one =
        walk_of(flat, ::fixy::Option<cc::RosterWorker>::some(cc::RosterWorker{1}));
    CRUCIBLE_TEST_ASSERT(
        kTest,
        of_one.size() == 4
            && is_worker_walk(of_one.view(), 0, ::fixy::FixedArray<std::uint32_t, 4>{2, 0, 2, 0}, CpuDistance::Remote));
}

// A host whose L3 group holds two nodes, as under sub-NUMA clustering, orders
// the node before the L3 group.  A host whose L3 groups and nodes cross drops
// the L3 level from the steal order.
void test_level_orders_of_planted_hosts() {
    const auto ctx = TreeCtx{eff::testing::test()};
    {
        FakeSysfsTree const tree{};
        for (std::uint32_t cpu = 0; cpu < 4; ++cpu) {
            PlantText const self = plant_one(cpu);
            tree.add_cpu_facts(cpu, 0, cpu, self.view(), "0-3");
        }
        tree.add_node(NodeNumber{0}, CpuList{"0-1"}, DistanceRow{"10 12"});
        tree.add_node(NodeNumber{1}, CpuList{"2-3"}, DistanceRow{"12 10"});
        const auto topo = Topology::probe_tree(ctx, tree.root());
        CRUCIBLE_TEST_ASSERT(kTest, topo.level_order() == LevelOrder::NodeInL3);
        CRUCIBLE_TEST_ASSERT(kTest, topo.distance_of(CpuIndex{0}, CpuIndex{1}) == CpuDistance::Node);
        CRUCIBLE_TEST_ASSERT(kTest, topo.distance_of(CpuIndex{0}, CpuIndex{2}) == CpuDistance::L3Group);
        StealOrder const order = order_steals(eff::testing::test().alloc, topo, AffinityMask::range(0, 3))
                                     .expect("the tree is no refused tree");
        Victims const of_zero = victims_of(order, 0);
        CRUCIBLE_TEST_ASSERT(
            kTest,
            is_walk(of_zero.walk.view(), 0, ::fixy::FixedArray<std::uint32_t, 2>{1, 1}, CpuDistance::Node)
                && is_walk(of_zero.walk.view(), 2, ::fixy::FixedArray<std::uint32_t, 2>{2, 3}, CpuDistance::L3Group));
        // The plan of the host keeps the nodes inside its one L3 group.
        cc::HostPlan<8> const plan = cc::build_host_plan<8>(eff::testing::test().alloc, topo, kDeclared,
                                                            cc::PoolCpus::in_mask(AffinityMask::range(0, 3)),
                                                            cc::WorkerCount{4}, cc::CallerPlace::none)
                                         .expect("the tree has cores");
        CRUCIBLE_TEST_ASSERT(kTest, has_places(plan.workers, ::fixy::FixedArray<std::uint16_t, 4>{0, 0, 0, 0},
                                               ::fixy::FixedArray<std::uint16_t, 4>{0, 0, 1, 1}));
        cc::SleepRoster<8> const roster{plan.workers.places(), ::foundation::os::WaitBudget::zero()};
        static_cast<void>(roster);
    }
    {
        FakeSysfsTree const tree{};
        for (std::uint32_t cpu = 0; cpu < 4; ++cpu) {
            PlantText const self = plant_one(cpu);
            tree.add_cpu_facts(cpu, 0, cpu, self.view(), cpu < 2 ? ::fixy::TextView{"0-1"} : ::fixy::TextView{"2-3"});
        }
        tree.add_node(NodeNumber{0}, CpuList{"0,2"}, DistanceRow{"10 12"});
        tree.add_node(NodeNumber{1}, CpuList{"1,3"}, DistanceRow{"12 10"});
        const auto topo = Topology::probe_tree(ctx, tree.root());
        CRUCIBLE_TEST_ASSERT(kTest, topo.level_order() == LevelOrder::LevelsCross);
        StealOrder const order = order_steals(eff::testing::test().alloc, topo, AffinityMask::range(0, 3))
                                     .expect("the tree is no refused tree");
        Victims const of_zero = victims_of(order, 0);
        CRUCIBLE_TEST_ASSERT(
            kTest,
            is_walk(of_zero.walk.view(), 0, ::fixy::FixedArray<std::uint32_t, 2>{2, 2}, CpuDistance::Node)
                && is_walk(of_zero.walk.view(), 2, ::fixy::FixedArray<std::uint32_t, 2>{1, 3}, CpuDistance::Package));
        // The plan of the host has no L3 level, so the group of a worker is
        // its node: the workers of CPUs 0 and 2, then of CPUs 1 and 3.
        cc::HostPlan<8> const plan = cc::build_host_plan<8>(eff::testing::test().alloc, topo, kDeclared,
                                                            cc::PoolCpus::in_mask(AffinityMask::range(0, 3)),
                                                            cc::WorkerCount{4}, cc::CallerPlace::none)
                                         .expect("the tree has cores");
        CRUCIBLE_TEST_ASSERT(kTest, has_places(plan.workers, ::fixy::FixedArray<std::uint16_t, 4>{0, 0, 1, 1},
                                               ::fixy::FixedArray<std::uint16_t, 4>{0, 0, 1, 1}));
        CRUCIBLE_TEST_ASSERT(
            kTest, plan.cpu_of(cc::RosterWorker{1}).is_some_and([](auto cpu) noexcept { return cpu == CpuIndex{2}; }));
        cc::SleepRoster<8> const roster{plan.workers.places(), ::foundation::os::WaitBudget::zero()};
        static_cast<void>(roster);
    }
}

// A list of the map that names a CPU past the capacity of a mask refuses the
// whole tree: a sibling list and the isolated list each do.  The steal order
// of a refused tree is the refusal.
void test_map_refuses_a_cpu_past_the_capacity() {
    const auto ctx = TreeCtx{eff::testing::test()};
    {
        FakeSysfsTree const tree{};
        tree.add_cpu_facts(0, 0, 0, "0,1024", "0-1");
        tree.add_cpu_facts(1, 0, 1, "1", "0-1");
        const auto topo = Topology::probe_tree(ctx, tree.root());
        CRUCIBLE_TEST_ASSERT(kTest, topo.source() == Topology::Source::CpuPastCapacity);
        CRUCIBLE_TEST_ASSERT(kTest, order_steals(eff::testing::test().alloc, topo, AffinityMask::range(0, 1))
                                        .is_err_and([](StealOrderRefusal refusal) noexcept {
                                            return refusal == StealOrderRefusal::CpuPastCapacity;
                                        }));
    }
    {
        FakeSysfsTree const tree{};
        tree.add_cpu_facts(0, 0, 0, "0", "0-1");
        tree.add_cpu_facts(1, 0, 1, "1", "0-1");
        tree.add_cpu_dir_file("isolated", "1,4096");
        const auto topo = Topology::probe_tree(ctx, tree.root());
        CRUCIBLE_TEST_ASSERT(kTest, topo.source() == Topology::Source::CpuPastCapacity);
        CRUCIBLE_TEST_ASSERT(kTest, topo.cache_clusters().size() == 0);
    }
}

// Two probes of one tree give the same map and the same steal order.
void test_two_probes_give_one_map() {
    FakeSysfsTree const tree{};
    plant_scaled_host(tree);
    const auto ctx = TreeCtx{eff::testing::test()};
    const auto first = Topology::probe_tree(ctx, tree.root());
    const auto second = Topology::probe_tree(ctx, tree.root());
    for (std::uint32_t cpu = 0; cpu < 48; ++cpu) {
        CRUCIBLE_TEST_ASSERT(kTest, first.facts_of(CpuIndex{cpu}) == second.facts_of(CpuIndex{cpu}));
    }
    StealOrder const one = order_steals(eff::testing::test().alloc, first, AffinityMask::range(0, 47))
                               .expect("the scaled host is no refused tree");
    StealOrder const two = order_steals(eff::testing::test().alloc, second, AffinityMask::range(0, 47))
                               .expect("the scaled host is no refused tree");
    bool is_same_order = one.count() == two.count();
    std::size_t position = 0;
    for (CpuIndex const cpu : one.workers()) {
        is_same_order = is_same_order && two.workers().get(position).is_some_and([cpu](auto const& other) noexcept {
            return *other == cpu;
        });
        ++position;
    }
    CRUCIBLE_TEST_ASSERT(kTest, is_same_order);
}

// The count of the read system calls of the process: the field syscr of
// /proc/self/io.  Zero when the file does not read.
[[nodiscard]] std::uint64_t read_calls_of_process() {
    ::fixy::FixedText<1024> text{};
    if (::foundation::os::read_file(kTest.cap().io, kTest.cap().block, "/proc/self/io", text).is_err()) return 0;
    ::fixy::TextView const all = text.view();
    constexpr ::fixy::TextView kField{"syscr: "};
    std::size_t const start = ::foundation::core::find(all, kField).value_or(all.size()) + kField.size();
    ::fixy::TextView const tail = all.window(start, all.size() - start).value_or(::fixy::TextView{});
    std::size_t const end = ::foundation::core::find(tail, '\n').value_or(tail.size());
    return ::foundation::core::parse<std::uint64_t>(tail.window(0, end).value_or(::fixy::TextView{})).value_or(0);
}

// A tree of count CPUs in two packages, with one L3 group for each pair of
// CPUs, a core of its own for each CPU, and one node.  Each CPU has five
// files: its core id, its package id, its SMT siblings, and the level and the
// CPU list of its L3 cache.  It has no online file.
void plant_pairs_host(FakeSysfsTree const& tree, std::uint32_t count) {
    for (std::uint32_t cpu = 0; cpu < count; ++cpu) {
        std::uint32_t const first = cpu - cpu % 2;
        PlantText const siblings = plant_one(cpu);
        PlantText const l3 = plant_pair(first, first + 1);
        tree.add_cpu_facts(cpu, cpu < count / 2 ? 0 : 1, cpu % (count / 2), siblings.view(), l3.view());
    }
    PlantText cpulist{};
    static_cast<void>(::fixy::format(cpulist, "0-{}", count - 1).expect("a planted text fits 64 characters"));
    tree.add_node(NodeNumber{0}, CpuList{cpulist.view()}, DistanceRow{"10"});
}

// The read calls of one probe of a planted tree of count CPUs.
[[nodiscard]] std::uint64_t read_calls_of_probe(std::uint32_t count) {
    FakeSysfsTree const tree{};
    plant_pairs_host(tree, count);
    const auto ctx = TreeCtx{eff::testing::test()};
    std::uint64_t const before = read_calls_of_process();
    const auto topo = Topology::probe_tree(ctx, tree.root());
    std::uint64_t const after = read_calls_of_process();
    CRUCIBLE_TEST_ASSERT(kTest, topo.source() == Topology::Source::Sysfs && topo.num_smt_threads() == count);
    CRUCIBLE_TEST_ASSERT(kTest, topo.packages().size() == 2 && topo.l3_groups().size() == count / 2);
    return after - before;
}

// The read calls of one read of a small file of a planted tree.
[[nodiscard]] std::uint64_t read_calls_of_one_file() {
    FakeSysfsTree const tree{};
    plant_pairs_host(tree, 2);
    ::foundation::os::PathText<::fixy::kPathBytes> path{};
    path.append(tree.root()).expect("the root of the tree fits a path");
    path.append(::fixy::TextView{"/devices/system/node/node0/cpulist"}).expect("the path of a node file fits a path");
    auto const absolute = ::foundation::os::mint_absolute_path_text(path).expect("the tree has an absolute root");
    ::fixy::FixedText<64> text{};
    std::uint64_t const before = read_calls_of_process();
    CRUCIBLE_TEST_ASSERT(
        kTest, ::foundation::os::read_file(kTest.cap().io, kTest.cap().block, absolute.c_text(), text).is_ok());
    std::uint64_t const after = read_calls_of_process();
    std::uint64_t const of_reading = read_calls_of_process();
    std::uint64_t const of_count = read_calls_of_process() - of_reading;
    return after - before - of_count;
}

// The probe reads each file of a CPU one time, and the CPU list of a cache one
// time for the cache.  The read calls of a tree of 8 CPUs less those of a tree
// of 4 CPUs are the reads of the files of 4 CPUs, because each other read of
// the probe, of the host and of the counts is the same for the two trees.
// Each CPU of the trees has four files of its own: its core id, its package
// id, its SMT siblings and the level of its L3 cache.  The two CPUs of a pair
// share the list of their L3 cache, so the probe reads that list for the first
// CPU of the pair alone.  So 4 CPUs give 4 * 4 + 2 reads.
void test_probe_reads_each_file_of_a_cpu_once() {
    std::uint64_t const per_file = read_calls_of_one_file();
    if (per_file == 0) {
        pass(kTest, "  test_probe_reads_each_file_of_a_cpu_once: SKIPPED, /proc/self/io does not read\n");
        return;
    }
    std::uint64_t const small = read_calls_of_probe(4);
    std::uint64_t const large = read_calls_of_probe(8);
    CRUCIBLE_TEST_ASSERT(kTest, large - small == (4 * 4 + 2) * per_file);
}

}  // namespace

int main() {
    std::fprintf(stderr, "test_topology:\n");

    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_parse_size_suffix(test);
    test_parse_cpu_list(test);
    test_parse_distance_row(test);
    test_singleton_identity(test);
    test_basic_positive_values(test);
    test_process_cpu_count_sane(test);
    test_process_cpu_count_ignores_the_pin_of_the_reader(test);
    test_page_size_typical(test);
    test_cache_clusters_alias(test);
    test_log_summary_emits(test);
    test_cache_hierarchy_monotonic(test);
    test_smt_factor_sane(test);
    test_l3_groups_cover_threads(test);
    test_numa_self_distance_is_ten(test);
    test_numa_distance_symmetric(test);
    test_cores_on_node_nonempty(test);
    test_source_consistency(test);
    test_numa_distance_out_of_range(test);
    test_cores_on_node_out_of_range(test);
    test_sparse_numa_node_ids(test);
    test_malformed_distance_row_reads_conventional(test);
    test_missing_cache_directory_still_reads_nodes(test);
    test_packages_cover_the_host();
    test_packages_of_two_sockets();
    test_split_l3_group_refuses_the_packages();
    test_node_cpu_mask_of_two_sockets();
    test_map_of_the_scaled_host();
    test_distances_of_the_scaled_host();
    test_steal_order_of_the_scaled_host();
    test_steal_order_retry_and_stop();
    test_steal_order_names_each_other_worker_twice();
    test_one_cpu_of_each_free_core();
    test_pool_begins_near_its_starter();
    test_masks_of_the_workers();
    test_worker_plan_of_the_scaled_host();
    test_worker_plan_of_few_workers();
    test_worker_plan_walks();
    test_worker_plan_refusals_and_flat_plan();
    test_pool_keeps_off_the_spin_cores();
    test_pool_of_untrusted_pairs();
    test_level_orders_of_planted_hosts();
    test_map_refuses_a_cpu_past_the_capacity();
    test_two_probes_give_one_map();
    test_probe_reads_each_file_of_a_cpu_once();
    pass(test, "test_topology: 36 groups, ALL PASSED\n");
    return 0;
}
