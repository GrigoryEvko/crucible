// The machine under test is unknown: a laptop, a many-socket server, a
// container with two cpus.  So every assertion here is structural.  It
// bounds a value, relates two values, or names the small set a value
// may come from, and never pins the number itself.

#include <fixy/Core.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Sched.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Topology.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include "../door_keys.h"
#include "../scratch_dir.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <set>
#include <string_view>
#include <utility>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

using namespace fixy::topology;

namespace eff = foundation::effects;

// The context of a probe of a planted tree: Test, and IO and Block for the
// reads of the files of the tree.
using TreeCtx = eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;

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

void test_parse_cpu_list(::fixy::TestRunnerCtx const& test) {
    using fixy::topology::topology_detail::parse_cpu_list_;

    auto r1 = parse_cpu_list_("0");
    CRUCIBLE_TEST_ASSERT(test, r1.size() == 1 && r1[0] == 0);

    auto r2 = parse_cpu_list_("0-3");
    CRUCIBLE_TEST_ASSERT(test, r2.size() == 4);
    for (std::size_t i = 0; i < 4; ++i)
        CRUCIBLE_TEST_ASSERT(test, r2[i] == static_cast<int>(i));

    auto r3 = parse_cpu_list_("0,2,4");
    CRUCIBLE_TEST_ASSERT(test, r3.size() == 3);
    CRUCIBLE_TEST_ASSERT(test, r3[0] == 0 && r3[1] == 2 && r3[2] == 4);

    // Ranges and singles mix in one file, which is how a topology file
    // spells a set that is not contiguous.
    auto r4 = parse_cpu_list_("0-3,8-11,16");
    CRUCIBLE_TEST_ASSERT(test, r4.size() == 9);
    CRUCIBLE_TEST_ASSERT(test, r4[0] == 0 && r4[8] == 16);

    // A pair of far-apart numbers is what a sibling list looks like on
    // a machine with symmetric multithreading.
    auto r5 = parse_cpu_list_("0,16");
    CRUCIBLE_TEST_ASSERT(test, r5.size() == 2);
    CRUCIBLE_TEST_ASSERT(test, r5[0] == 0 && r5[1] == 16);

    CRUCIBLE_TEST_ASSERT(test, parse_cpu_list_("").empty());
}

void test_parse_int_list(::fixy::TestRunnerCtx const& test) {
    using fixy::topology::topology_detail::parse_int_list_;

    auto r1 = parse_int_list_("10 20 20 10");
    CRUCIBLE_TEST_ASSERT(test, r1.size() == 4);
    CRUCIBLE_TEST_ASSERT(test, r1[0] == 10 && r1[1] == 20 && r1[2] == 20 && r1[3] == 10);

    // A machine with one node writes a distance file holding a single
    // number.
    auto r2 = parse_int_list_("10");
    CRUCIBLE_TEST_ASSERT(test, r2.size() == 1 && r2[0] == 10);

    CRUCIBLE_TEST_ASSERT(test, parse_int_list_("").empty());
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
    CRUCIBLE_TEST_ASSERT(test, ::fixy::concurrent::ParallelismRule::are_host_facts_loaded());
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
    eff::ExecCtx<eff::Bg, eff::Row<eff::Effect::Bg>> const ctx{eff::testing::bg()};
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
    CRUCIBLE_TEST_ASSERT(test, !groups.empty());
    // A group holds online CPUs, so the largest group holds no more CPUs
    // than the host has online.
    CRUCIBLE_TEST_ASSERT(test, t.largest_l3_group_cpus() > 0);
    CRUCIBLE_TEST_ASSERT(test, t.largest_l3_group_cpus() <= t.num_smt_threads());
    std::set<int> covered;
    for (auto const& g : groups) {
        CRUCIBLE_TEST_ASSERT(test, !g.empty());
        for (int cpu : g)
            covered.insert(cpu);
    }
    CRUCIBLE_TEST_ASSERT(test, covered.size() >= t.num_cores());
    // The groups list threads rather than cores, so the coverage sits
    // between the two counts and matches neither in general.
    CRUCIBLE_TEST_ASSERT(test, covered.size() <= t.num_smt_threads());
}

void test_numa_self_distance_is_ten(::fixy::TestRunnerCtx const& test) {
    auto& t = host();
    CRUCIBLE_TEST_ASSERT(test, t.numa_node_ids().size() == t.numa_nodes());
    for (const int node : t.numa_node_ids()) {
        // The kernel expresses distances relative to a self-distance
        // fixed at ten, so this value is a convention and not a
        // measurement.
        CRUCIBLE_TEST_ASSERT(test, t.numa_distance(node, node) == 10);
    }
}

void test_numa_distance_symmetric(::fixy::TestRunnerCtx const& test) {
    auto& t = host();
    // The distance matrix comes from firmware tables that are defined
    // to be symmetric, so an asymmetric pair means the parse went
    // wrong rather than that the machine is unusual.
    for (const int from : t.numa_node_ids()) {
        for (const int to : t.numa_node_ids()) {
            const auto forward = t.numa_distance(from, to);
            CRUCIBLE_TEST_ASSERT(test, forward.has_value());
            CRUCIBLE_TEST_ASSERT(test, forward == t.numa_distance(to, from));
        }
    }
}

void test_cores_on_node_nonempty(::fixy::TestRunnerCtx const& test) {
    auto& t = host();
    std::set<int> all_cpus;
    for (const int node : t.numa_node_ids()) {
        const auto on_node = t.cores_on_node(node);
        if (t.source() == Topology::Source::Sysfs) {
            CRUCIBLE_TEST_ASSERT(test, !on_node.empty());
        }
        for (int cpu : on_node)
            all_cpus.insert(cpu);
    }
    // Every thread belongs to exactly one node, so the union across
    // nodes accounts for all of them with nothing counted twice.
    if (t.source() == Topology::Source::Sysfs && !all_cpus.empty()) {
        CRUCIBLE_TEST_ASSERT(test, all_cpus.size() == t.num_smt_threads());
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
    const int first = t.numa_node_ids().front();
    CRUCIBLE_TEST_ASSERT(test, !t.numa_distance(-1, first).has_value());
    CRUCIBLE_TEST_ASSERT(test, !t.numa_distance(first, -1).has_value());
    CRUCIBLE_TEST_ASSERT(test, !t.numa_distance(99999, first).has_value());
    CRUCIBLE_TEST_ASSERT(test, !t.numa_distance(first, 99999).has_value());
}

void test_cores_on_node_out_of_range(::fixy::TestRunnerCtx const& test) {
    auto& t = host();
    CRUCIBLE_TEST_ASSERT(test, t.cores_on_node(-1).empty());
    CRUCIBLE_TEST_ASSERT(test, t.cores_on_node(99999).empty());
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

    // The root of the tree, for the probe.  The text borrows the tree.
    [[nodiscard]] std::string_view root() const {
        return std::string_view{::foundation::core::foreign_c_str(scratch_.path().c_text()),
                                scratch_.path().view().size()};
    }

private:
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

[[nodiscard]] bool span_equals(std::span<const int> got, std::initializer_list<int> want) {
    return std::equal(got.begin(), got.end(), want.begin(), want.end());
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
    CRUCIBLE_TEST_ASSERT(test, span_equals(topo.numa_node_ids(), {0, 2}));
    CRUCIBLE_TEST_ASSERT(test, span_equals(topo.cores_on_node(0), {0, 1}));
    CRUCIBLE_TEST_ASSERT(test, span_equals(topo.cores_on_node(2), {2, 3}));
    CRUCIBLE_TEST_ASSERT(test, topo.cores_on_node(1).empty());
    CRUCIBLE_TEST_ASSERT(test, topo.cores_on_node(3).empty());

    CRUCIBLE_TEST_ASSERT(test, topo.numa_distance(0, 0) == 10);
    CRUCIBLE_TEST_ASSERT(test, topo.numa_distance(0, 2) == 21);
    CRUCIBLE_TEST_ASSERT(test, topo.numa_distance(2, 0) == 21);
    CRUCIBLE_TEST_ASSERT(test, topo.numa_distance(2, 2) == 10);
    // An id that names no node has no distance, and it does not read as
    // local.
    CRUCIBLE_TEST_ASSERT(test, !topo.numa_distance(1, 0).has_value());
    CRUCIBLE_TEST_ASSERT(test, !topo.numa_distance(0, 1).has_value());
    CRUCIBLE_TEST_ASSERT(test, !topo.numa_distance(1, 1).has_value());

    // Each CPU gives the id of the node that lists it, and a CPU that no
    // node lists gives no node.
    CRUCIBLE_TEST_ASSERT(kTest,
                         topo.numa_node_of_cpu(0).value_or(-1) == 0 && topo.numa_node_of_cpu(1).value_or(-1) == 0);
    CRUCIBLE_TEST_ASSERT(kTest,
                         topo.numa_node_of_cpu(2).value_or(-1) == 2 && topo.numa_node_of_cpu(3).value_or(-1) == 2);
    CRUCIBLE_TEST_ASSERT(kTest, topo.numa_node_of_cpu(4).is_none() && topo.numa_node_of_cpu(-1).is_none());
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

    CRUCIBLE_TEST_ASSERT(test, topo.numa_distance(2, 2) == 10);
    CRUCIBLE_TEST_ASSERT(test, topo.numa_distance(2, 0) == 20);
    CRUCIBLE_TEST_ASSERT(test, topo.numa_distance(0, 2) == 20);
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
    CRUCIBLE_TEST_ASSERT(test, span_equals(topo.cores_on_node(0), {0, 1}));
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
// node that the affinity mask holds.  The node 2 is not in the tree, and a
// sentinel node names no node, so each gives the empty mask.
void test_node_cpu_mask_of_two_sockets() {
    using ::foundation::algebra::lattices::AffinityMask;
    using ::foundation::algebra::lattices::NumaNodeId;
    const auto ctx = TreeCtx{eff::testing::test()};
    const auto topo = Topology::probe_tree(ctx, TWO_PACKAGE_SYSFS_ROOT);
    AffinityMask const every_cpu = AffinityMask::range(0, 7);

    CRUCIBLE_FATAL_INVARIANT(::fixy::topology::node_cpu_mask(topo, NumaNodeId{0}, every_cpu)
                             == AffinityMask::range(0, 1));
    CRUCIBLE_FATAL_INVARIANT(::fixy::topology::node_cpu_mask(topo, NumaNodeId{3}, every_cpu)
                             == AffinityMask::range(4, 5));
    CRUCIBLE_FATAL_INVARIANT(::fixy::topology::node_cpu_mask(topo, NumaNodeId{1}, AffinityMask::single(3))
                             == AffinityMask::single(3));
    CRUCIBLE_FATAL_INVARIANT(::fixy::topology::node_cpu_mask(topo, NumaNodeId{1}, AffinityMask::single(0))
                             == AffinityMask{});
    CRUCIBLE_FATAL_INVARIANT(::fixy::topology::node_cpu_mask(topo, NumaNodeId{2}, every_cpu) == AffinityMask{});
    CRUCIBLE_FATAL_INVARIANT(::fixy::topology::node_cpu_mask(topo, NumaNodeId::None, every_cpu) == AffinityMask{});
}

}  // namespace

int main() {
    std::fprintf(stderr, "test_topology:\n");

    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_parse_size_suffix(test);
    test_parse_cpu_list(test);
    test_parse_int_list(test);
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
    pass(test, "test_topology: 26 groups, ALL PASSED\n");
    return 0;
}
