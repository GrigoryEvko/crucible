// The suite runs unprivileged, so it cannot verify that SCHED_DEADLINE,
// the frequency lock or the C-state disable took effect.  What it can
// check is that mint_hardening() warns and continues rather than failing
// when a privilege is missing.  That is why several assertions below
// accept either outcome.

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#ifdef __linux__
#include <sched.h>
#include <unistd.h>
#endif

#include <crucible/warden/Hardening.h>
#include <crucible/warden/Policy.h>
#include <crucible/warden/Registry.h>
#include <crucible/warden/CpuTopology.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/concurrent/PermissionFork.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/os/Mmap.h>
#include <fixy/os/NumaPlacement.h>
#include <fixy/os/Pages.h>
#include <fixy/os/Sched.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Linear.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Region.h>
#include <foundation/os/Auxiliary.h>

#include "door_keys.h"
#include "padding_bytes.h"
#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

int failures = 0;

// The topology queries read sysfs and procfs, and a policy is startup
// work, so the suite holds the startup load context, which owns Init,
// IO and Block.
[[nodiscard]] constexpr ::fixy::InitLoadCtx grant_startup() noexcept {
    return ::fixy::InitLoadCtx{::foundation::effects::testing::init()};
}

// The policy with no warning for a skipped knob.  The host of a test grants
// few of the knobs, so each apply of the suite drops the warnings.
[[nodiscard]] constexpr crucible::warden::Policy quietly(crucible::warden::Policy policy) noexcept {
    policy.skipped_knob_reports = crucible::warden::SkippedKnobReports::none;
    return policy;
}

// The size of a page of this host.
[[nodiscard]] std::uint64_t page_size() noexcept {
    return ::foundation::os::read_auxiliary(::foundation::os::AuxiliaryEntry::page_size)
        .expect("the auxiliary vector gives the size of a page");
}

// Fresh pages.  A case that counts the pages with no frame takes an
// anonymous mapping of the kernel.  Each page holds zero, and no page has a
// frame before a write or a populate.  No allocator touches the mapping, so
// this holds in each build: the allocator of ThreadSanitizer writes each
// byte of a zeroed block, and AddressSanitizer writes the first page of a
// block.
using IoBlockCtx = ::foundation::effects::Ctx<
    ::foundation::effects::Test,
    ::foundation::effects::Row<::foundation::effects::Effect::Test, ::foundation::effects::Effect::Alloc,
                               ::foundation::effects::Effect::IO, ::foundation::effects::Effect::Block>>;

// The owner of the fresh pages of a case.
struct FreshPages final {
    using permission_row = ::foundation::effects::Row<>;
};

using WriteAnon = ::fixy::atom::mmap::with_prot<::fixy::mmap::prot::WriteCopy>;
using Anonymous = ::fixy::atom::mmap::with_share<::fixy::mmap::share::Anonymous>;

// The count of the fresh pages of one mapping.
constexpr std::size_t kFreshPageCount = 8;

// The fresh pages of a case (the fresh pages), for the permission of the
// case.
template <class Owner>
[[nodiscard]] auto map_fresh_pages(Owner const& owner) {
    IoBlockCtx const ctx{::foundation::effects::testing::test()};
    ::fixy::ByteCount const bytes =
        ::fixy::bytes_of(::fixy::ElementCount{kFreshPageCount}, ::fixy::ByteCount{page_size()})
            .expect("the fresh pages fit in 64 bits");
    return ::fixy::mmap::mint_mmap_anon<WriteAnon, Anonymous>(ctx, owner, bytes)
        .expect("an anonymous mapping of the fresh pages works")
        .consume();
}

// The count bytes from the byte at offset of the bytes of a mapping.
[[nodiscard]] ::fixy::View<std::byte const> window_of(::fixy::View<std::byte const> bytes, std::size_t offset,
                                                      std::size_t count) noexcept {
    return bytes.window(offset, count).expect("the window fits in the mapping");
}

// The count of the pages of bytes that have no frame.  A page that nothing
// wrote has no frame, and a page that a read only touched maps the shared
// zero page, which has no node either.
[[nodiscard]] std::size_t pages_with_no_frame(::fixy::View<std::byte const> bytes) noexcept {
    return ::fixy::numa::census_page_nodes(grant_startup(), bytes)
        .expect("the kernel gives the node of each page")
        .pages_without_node();
}

// True when the test runs under the emulator of a cross build, qemu user mode.
constexpr bool kIsUnderEmulator = CRUCIBLE_TEST_UNDER_EMULATOR != 0;

// True when the kernel takes the populate advice, which needs Linux 5.14, and
// faults in the page, which qemu user mode does not do.  The probe is the
// second page of a mapping that no code wrote.
[[nodiscard]] bool kernel_populates_pages() noexcept {
    auto owner = ::foundation::permissions::mint_permission_root<FreshPages>();
    bool is_populated = false;
    {
        auto mapping = map_fresh_pages(owner);
        ::fixy::View<std::byte const> const fresh = mapping.view<std::byte const>().expect("a mapping holds bytes");
        is_populated = ::fixy::pages::populate_pages(
                           grant_startup(), crucible::test::door_key_v<crucible::test::DoorCall::madvise>,
                           crucible::test::door_key_v<crucible::test::DoorCall::mincore>,
                           ::fixy::pages::storage_of(window_of(fresh, page_size(), page_size())))
                           .is_ok();
    }
    ::foundation::linear::drop(std::move(owner));
    return is_populated;
}

// Words that the program only reads.  The linker puts a constant with no
// relocation in a segment with no write access, so a write fault there is
// refused.
[[nodiscard]] consteval ::fixy::FixedArray<std::uint64_t, 4096> make_read_only_words() noexcept {
    return ::fixy::build_fixed_array<std::uint64_t, 4096>([](auto run) noexcept {
        std::uint64_t value = 1;
        for (std::uint64_t& word : run) {
            word = value;
            ++value;
        }
    });
}

constexpr ::fixy::FixedArray<std::uint64_t, 4096> kReadOnlyWords = make_read_only_words();

#define CHECK(cond, msg)                                                                                     \
    do {                                                                                                     \
        if (!(cond)) {                                                                                       \
            ::fixy::report(::fixy::Sink::Err, "FAIL {}:{}  {} — {}\n", ::fixy::TextView{__FILE__}, __LINE__, \
                           ::fixy::TextView{#cond}, ::fixy::TextView{msg});                                  \
            ++failures;                                                                                      \
        }                                                                                                    \
    } while (0)

void test_topology_basic(crucible::warden::TopologyRef topology) {
    using namespace crucible::warden;

    const std::size_t n = num_online_cpus(grant_startup());
    CHECK(n >= 1, "must see at least one online CPU");

    const ::fixy::AffinityMask allowed =
        allowed_cpus(grant_startup()).expect("the test host has no CPU past the capacity");
    CHECK(!allowed.is_empty(), "cpuset must grant at least one CPU");
    for (const ::fixy::CpuIndex c : allowed) {
        CHECK(c.raw() < n + 1024, "allowed CPU out of plausible range");
    }

    // The isolated set is legitimately empty on most systems, and it holds
    // only the online CPUs of the map.
    CHECK(::fixy::AffinityLattice::leq((*topology).isolated_cpus(), (*topology).online_cpus()),
          "the isolated CPUs are online CPUs of the map");

    // The result is discarded: the claim is only that probing a
    // non-hybrid CPU is safe.
    for (const ::fixy::CpuIndex c : allowed) {
        (void)is_p_core(grant_startup(), c);
    }

    for (const ::fixy::CpuIndex c : allowed.first()) {
        CHECK(!(*topology).siblings_of(c).holds(c), "the siblings of a CPU leave out the CPU itself");
    }
}

// allowed_cpus gives the affinity of the calling thread.  A worker that
// narrowed its own affinity to one CPU gets that one CPU back, and not the
// affinity of the main thread.
void test_allowed_cpus_reads_the_calling_thread() {
    using namespace crucible::warden;

#ifdef __linux__
    const ::fixy::AffinityMask allowed =
        allowed_cpus(grant_startup()).expect("the test host has no CPU past the capacity");
    // With one CPU, the worker and the main thread have the same affinity.
    if (allowed.popcount() < 2) return;

    // The worker narrows its affinity through the gated door.  It ends
    // after the read, so it keeps the pin and does not restore.
    const ::fixy::CpuIndex chosen_cpu = allowed.last().expect("the set holds two CPUs");
    bool is_narrowed = false;
    ::fixy::AffinityMask worker_allowed{};
    std::jthread worker{[&is_narrowed, &worker_allowed, chosen_cpu] {
        is_narrowed = ::fixy::sched::apply_affinity_to_cpu(
                          grant_startup(), crucible::test::door_key_v<crucible::test::DoorCall::sched_getaffinity>,
                          crucible::test::door_key_v<crucible::test::DoorCall::sched_setaffinity>, chosen_cpu)
                          .match(
                              [](::fixy::sched::PriorAffinity prior) noexcept {
                                  std::move(prior).keep();
                                  return true;
                              },
                              [](::foundation::os::Errno) noexcept { return false; });
        worker_allowed = allowed_cpus(grant_startup()).expect("the test host has no CPU past the capacity");
    }};
    worker.join();

    CHECK(is_narrowed, "the worker narrows its own affinity");
    CHECK(worker_allowed.popcount() == 1 && worker_allowed.holds(chosen_cpu),
          "allowed_cpus gives the affinity of the calling thread");
    CHECK(allowed_cpus(grant_startup()).is_ok_and([&allowed](::fixy::AffinityMask const& again) noexcept {
        return again == allowed;
    }),
          "the worker leaves the affinity of the main thread as it was");
#endif
}

// The two ends of a link between two threads.
struct TalkLink {};
struct TalkWriter {
    using channel_type = TalkLink;
};
struct TalkReader {
    using channel_type = TalkLink;
};

// A thread that the thread door put into one L3 group gives the CPUs of its starter, so a
// pin that it chooses can take each of them.
void test_allowed_cpus_of_a_thread_with_a_place() {
    using crucible::warden::allowed_cpus;
    static_cast<void>(::fixy::concurrent::ParallelismRule::load_host_facts(grant_startup()));
    const ::fixy::AffinityMask allowed =
        allowed_cpus(grant_startup()).expect("the test host has no CPU past the capacity");
    const auto seen = ::fixy::thread::run_joined(
                          ::fixy::BgLoadCtx{::foundation::effects::testing::bg()}, ::fixy::thread::ThreadOptions{},
                          [end = TalkWriter{}]() noexcept {
                              static_cast<void>(end);
                              return allowed_cpus(grant_startup()).expect("the test host has no CPU past the capacity");
                          },
                          [end = TalkReader{}]() noexcept { static_cast<void>(end); })
                          .expect("the test starts two threads that talk");
    CHECK(seen.at(::fixy::index<0>()) == allowed, "a thread with a place gives the CPUs of its starter");
}

// The set of the given CPU ids.
constexpr ::fixy::AffinityMask cpus_of(std::initializer_list<std::uint16_t> ids) {
    ::fixy::AffinityMask set{};
    for (const std::uint16_t id : ids)
        set = ::fixy::AffinityLattice::join(set, ::fixy::AffinityMask::single(id));
    return set;
}

// True when the read gives the set want.
[[nodiscard]] constexpr bool reads_as(::fixy::topology::CpuListRead read, ::fixy::AffinityMask const& want) {
    return read.is_ok_and([&want](::fixy::AffinityMask const& got) noexcept { return got == want; });
}

// True when the read gives a set of want CPUs.
[[nodiscard]] bool has_count(::fixy::topology::CpuListRead read, std::uint16_t want) {
    return read.is_ok_and([want](::fixy::AffinityMask const& cpus) noexcept { return cpus.popcount() == want; });
}

// True when the read refuses the list at the CPU want.
[[nodiscard]] constexpr bool refuses_at(::fixy::topology::CpuListRead read, std::uint32_t want) {
    return read.is_err_and(
        [want](::fixy::topology::CpuPastCapacity const& refusal) noexcept { return refusal.cpu.raw() == want; });
}

// The input strings are the shapes the kernel writes into the sysfs and
// procfs cpulist files: a range, an explicit list, several ranges, and
// an empty file.
void test_cpulist_parser() {
    using ::fixy::topology::parse_cpu_list;
    using ::fixy::topology::parse_cpus_allowed_list;

    // The same parse in a constant evaluation.
    static_assert(reads_as(parse_cpu_list("0,1,2,3"), cpus_of({0, 1, 2, 3})));
    static_assert(
        reads_as(parse_cpus_allowed_list("Name:\tx\nCpus_allowed_list:\t0,1,2,3\nMems:\t0\n"), cpus_of({0, 1, 2, 3})));

    CHECK(has_count(parse_cpu_list("0-3"), 4), "range 0-3 → 4 elements");
    CHECK(has_count(parse_cpu_list("0,1,2,3"), 4), "explicit list 0-3");
    CHECK(has_count(parse_cpu_list("0-3,8-11"), 8), "two ranges");
    CHECK(reads_as(parse_cpu_list(""), ::fixy::AffinityMask{}), "empty input → empty");
    CHECK(reads_as(parse_cpu_list("   "), ::fixy::AffinityMask{}), "whitespace → empty");
    CHECK(reads_as(parse_cpu_list("3,1,2,0,3,1"), cpus_of({0, 1, 2, 3})), "dedupe + sort");
    CHECK(reads_as(parse_cpu_list("\t0-1 , 3 "), cpus_of({0, 1, 3})), "spaces and tabs around an entry");
    CHECK(reads_as(parse_cpus_allowed_list("Name:\tx\nCpus_allowed_list:\t0-2\nMems:\t0\n"), cpus_of({0, 1, 2})),
          "the list is read from its line of /proc/thread-self/status");
}

// Text that is not a CPU list gives an empty list.  The first four inputs
// are the ones a fuzz campaign found: a range that expanded to millions of
// ids, a range that wrapped the loop counter, a number past the range of
// int, and a list that ends in a digit, which the parser read past its end.
void test_cpulist_parser_refuses_malformed_text() {
    using ::fixy::topology::parse_cpu_list;
    using ::fixy::topology::parse_cpus_allowed_list;

    CHECK(refuses_at(parse_cpu_list("0-8191911"), 1024), "a range past the capacity");
    CHECK(refuses_at(parse_cpu_list("0-2147483647"), 1024), "a range that wraps an int");
    CHECK(reads_as(parse_cpu_list("99999999999999999999"), ::fixy::AffinityMask{}), "a number past a CpuIndex");
    ::fixy::FixedText<2> no_terminator{};
    CHECK(::fixy::format(no_terminator, "12").is_ok(), "the two digits fit the text");
    CHECK(reads_as(parse_cpu_list(no_terminator.view()), cpus_of({12})),
          "a list that ends in a digit, with no terminator after it");
    CHECK(reads_as(parse_cpu_list("5-2"), ::fixy::AffinityMask{}), "a range whose end is below its start");
    CHECK(reads_as(parse_cpu_list("0-3,x"), ::fixy::AffinityMask{}), "an entry that is not a number");
    CHECK(reads_as(parse_cpu_list("-1"), ::fixy::AffinityMask{}), "a negative id");
    CHECK(reads_as(parse_cpu_list("3-"), ::fixy::AffinityMask{}), "a range with no end");
    // The parse of the Report family reads a 0x prefix, and the parser of a
    // CPU list refuses it, as a kernel list never holds one.
    CHECK(reads_as(parse_cpu_list("0x5"), ::fixy::AffinityMask{}), "a hexadecimal id");
    CHECK(reads_as(parse_cpu_list("0-0x8"), ::fixy::AffinityMask{}), "a range with a hexadecimal end");
}

// A list or a status text that names a CPU at or past cpu_capacity gives the
// refusal with the first such CPU, and never the CPUs below the capacity.
void test_cpulist_refuses_a_cpu_past_the_capacity() {
    using ::fixy::topology::parse_cpu_list;
    using ::fixy::topology::parse_cpus_allowed_list;

    CHECK(has_count(parse_cpu_list("1023"), 1), "the last CPU of the capacity");
    CHECK(has_count(parse_cpu_list("0-1023,0-1023"), 1024), "a repeated full range stays at the capacity");
    CHECK(refuses_at(parse_cpu_list("1024"), 1024), "a CPU at the capacity");
    CHECK(refuses_at(parse_cpu_list("0-8191"), 1024), "a range across the capacity");
    CHECK(refuses_at(parse_cpu_list("0-3,4096-4100"), 4096), "a range past the capacity after a good entry");
    CHECK(refuses_at(parse_cpus_allowed_list("Name:\tx\nCpus_allowed_list:\t0-3,2000\nMems:\t0\n"), 2000),
          "the status of a thread on a host past the capacity");
}

// A sysfs tree that names a CPU past cpu_capacity gives a topology with the
// source CpuPastCapacity, the fallback values and no CPU.
void test_topology_refuses_a_cpu_past_the_capacity() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    ::fixy::topology::Topology const planted = ::fixy::topology::Topology::probe_tree(test, PAST_CAPACITY_SYSFS_ROOT);
    CHECK(planted.source() == ::fixy::topology::Topology::Source::CpuPastCapacity,
          "the probe refuses a tree with a CPU past the capacity");
    CHECK(planted.cache_clusters().size() == 0, "the refused tree gives no cache cluster");
    ::fixy::FixedText<::fixy::topology::Topology::summary_capacity> summary{};
    static_cast<void>(planted.format_summary(summary));
    CHECK(::fixy::find(summary.view(), ::fixy::TextView{"source=CpuPastCapacity"}).is_some(),
          "the summary names the refusal");
}

// A sysfs tree that names a node at or past kMaxNumaNodes gives a
// topology with the source NodePastCapacity and no node, and never a node with
// a cut id.  node254 is the first number past the field, and node1023 the
// largest node of the kernel.
void test_topology_refuses_a_node_past_the_capacity() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    ::fixy::FixedArray<::fixy::TextView, 2> const roots{::fixy::TextView{NODE254_SYSFS_ROOT},
                                                        ::fixy::TextView{NODE1023_SYSFS_ROOT}};
    for (::fixy::TextView const root : roots) {
        ::fixy::topology::Topology const planted = ::fixy::topology::Topology::probe_tree(test, root);
        CHECK(planted.source() == ::fixy::topology::Topology::Source::NodePastCapacity,
              "the probe refuses a tree with a node past the capacity");
        bool is_fallback_node = planted.numa_node_ids().size() == 1;
        for (::fixy::topology::NumaNodeId const node : planted.numa_node_ids()) {
            is_fallback_node = is_fallback_node && node == ::fixy::topology::NumaNodeId::constant<0>();
        }
        CHECK(is_fallback_node, "the refused tree keeps the one fallback node 0, and no node of the tree");
        CHECK(planted.cache_clusters().size() == 0, "the refused tree gives no cache cluster");
    }
}

// True when the choice is the CPU want.
[[nodiscard]] bool is_cpu(::fixy::Option<::fixy::CpuIndex> const& choice, std::uint32_t want) {
    return choice.is_some_and([want](::fixy::CpuIndex cpu) noexcept { return cpu.raw() == want; });
}

// The allowed CPUs of the calling thread on the test host, which has no CPU
// past the capacity.
[[nodiscard]] ::fixy::AffinityMask allowed_of_test_host() {
    return crucible::warden::allowed_cpus(grant_startup()).expect("the test host has no CPU past the capacity");
}

void test_core_selector(crucible::warden::TopologyRef topology) {
    using namespace crucible::warden;

    CoreSelector sel;
    sel.prefer_isolcpu = true;
    sel.prefer_p_core = true;
    sel.avoid_smt_sibling = true;

    const ::fixy::Option<::fixy::CpuIndex> pick = select_hot_cpu(grant_startup(), topology, sel);
    const ::fixy::AffinityMask allowed = allowed_of_test_host();
    CHECK(pick.is_some(), "select_hot_cpu must return something on a normal system");
    CHECK(pick.is_some_and([&allowed](::fixy::CpuIndex cpu) noexcept { return allowed.holds(cpu); }),
          "picked CPU must be in allowed set");

    for (const ::fixy::CpuIndex last : allowed.last()) {
        CoreSelector sel_explicit;
        sel_explicit.explicit_cpu = ::fixy::some(last);
        CHECK(is_cpu(select_hot_cpu(grant_startup(), topology, sel_explicit), last.raw()),
              "explicit_cpu must be honored when allowed");
    }
}

// cpu 0 absorbs timer interrupts and RCU callbacks on most Linux
// configurations, so its cache state is the least predictable member of
// the allowed set.  That is the reason the default selector steers away
// from it.
void test_core_selector_avoids_cpu0(crucible::warden::TopologyRef topology) {
    using namespace crucible::warden;

    const ::fixy::AffinityMask allowed = allowed_of_test_host();
    // The heuristic is only exercisable when cpu 0 is in the cpuset and
    // at least one other CPU exists to steer towards.  A runner inside a
    // cpu-constrained cgroup legitimately takes the skip.
    const bool have0 = allowed.holds(::fixy::CpuIndex{0});
    if (!have0 || allowed.popcount() < 2) return;

    CoreSelector sel;  // default: avoid_cpu0 = true
    const ::fixy::Option<::fixy::CpuIndex> pick = select_hot_cpu(grant_startup(), topology, sel);
    CHECK(pick.is_some(), "select_hot_cpu returns something");
    CHECK(!is_cpu(pick, 0), "default selector avoids cpu0 when another CPU is available");

    // With every scoring signal flattened the lowest-index tie-break is
    // all that remains, so opting out of the cpu0 rule must return cpu0.
    CoreSelector sel_legacy;
    sel_legacy.avoid_cpu0 = false;
    sel_legacy.prefer_p_core = false;  // flatten any P/E signal
    sel_legacy.prefer_isolcpu = false;  // ignore isolcpus
    CHECK(is_cpu(select_hot_cpu(grant_startup(), topology, sel_legacy), 0),
          "avoid_cpu0=false with flat scoring returns cpu0");
}

void test_core_selector_avoids_exclude(crucible::warden::TopologyRef topology) {
    using namespace crucible::warden;

    const ::fixy::AffinityMask allowed = allowed_of_test_host();
    if (allowed.popcount() < 2) {
        // A single-CPU cpuset leaves nowhere to steer to, which
        // satisfies the exclude path trivially.
        return;
    }

    CoreSelector sel;
    sel.prefer_isolcpu = false;  // don't let iso pool skew the pick
    sel.prefer_p_core = false;
    sel.avoid_smt_sibling = false;  // exclude is what we're testing

    const ::fixy::CpuIndex excluded = allowed.first().expect("the set holds two CPUs");
    const ::fixy::AffinityMask exclude =
        ::foundation::algebra::lattices::mask_of_cpu(excluded).expect("a CPU of a mask has a mask");
    const ::fixy::Option<::fixy::CpuIndex> pick = select_hot_cpu(grant_startup(), topology, sel, exclude);

    CHECK(pick.is_some(), "select_hot_cpu must still return a CPU when one is excluded");
    CHECK(!is_cpu(pick, excluded.raw()), "select_hot_cpu must not return a CPU that was in the exclude list");
    CHECK(pick.is_some_and([&allowed](::fixy::CpuIndex cpu) noexcept { return allowed.holds(cpu); }),
          "pick is still drawn from the allowed set");
}

// The companions are allowed CPUs other than the hot CPU, and their count is
// the smaller of the count asked for and the count of the other CPUs.
void test_warm_cpus_leave_out_the_hot_cpu(crucible::warden::TopologyRef topology) {
    using namespace crucible::warden;

    const ::fixy::AffinityMask allowed = allowed_of_test_host();
    const ::fixy::Option<::fixy::CpuIndex> hot_cpu = allowed.first();
    const std::size_t others = hot_cpu.is_some() ? allowed.popcount() - 1U : allowed.popcount();

    const ::fixy::AffinityMask warm = select_warm_cpus(grant_startup(), topology, hot_cpu, ::fixy::ElementCount{2})
                                          .expect("the test host allows a mask");
    CHECK(hot_cpu.is_none_or([&warm](::fixy::CpuIndex cpu) noexcept { return !warm.holds(cpu); }),
          "the hot CPU is not a companion");
    CHECK(::fixy::AffinityLattice::meet(warm, allowed) == warm, "each companion is an allowed CPU");
    CHECK(warm.popcount() == (others < 2 ? others : 2), "the count of the companions is the count asked for");

    CHECK(
        reads_as(select_warm_cpus(grant_startup(), topology, hot_cpu, ::fixy::ElementCount{0}), ::fixy::AffinityMask{}),
        "a count of zero gives no companion");
    CHECK(reads_as(select_warm_cpus(grant_startup(), topology, ::fixy::none, ::fixy::ElementCount{allowed.popcount()}),
                   allowed),
          "with no hot CPU, each allowed CPU can be a companion");
}

// The warden reads the NUMA node of a CPU from the topology that its owner
// lends, and not from the sysfs of the host.  The planted tree of two
// sockets (test/CMakeLists.txt) puts CPUs 0 and 1 on node 0, CPUs 2 and 3 on
// node 1, and CPUs 4 and 5 on node 3.  The selector reads no other fact of
// the host: no isolated CPU, no core type, no sibling and no rule for cpu0.
void test_choice_reads_the_node_of_the_lent_topology() {
    using namespace crucible::warden;

    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    ::fixy::topology::Topology const planted = ::fixy::topology::Topology::probe_tree(test, TWO_PACKAGE_SYSFS_ROOT);
    TopologyRef const lent = ::fixy::erase_brand(::fixy::to(planted));
    ::fixy::AffinityMask const allowed = ::fixy::AffinityMask::range(0, 5);

    ::fixy::AffinityMask const same_node =
        detail::select_warm_cpus_of(allowed, lent, ::fixy::some(::fixy::CpuIndex{2}), ::fixy::ElementCount{1});
    CHECK(same_node == cpus_of({3}), "the one companion of CPU 2 is CPU 3 of node 1");
    ::fixy::AffinityMask const three =
        detail::select_warm_cpus_of(allowed, lent, ::fixy::some(::fixy::CpuIndex{4}), ::fixy::ElementCount{3});
    CHECK(three == cpus_of({0, 1, 5}), "CPU 5 of node 3 comes first, then the lowest CPUs of the other nodes");

    CoreSelector sel{};
    sel.prefer_isolcpu = false;
    sel.prefer_p_core = false;
    sel.avoid_smt_sibling = false;
    sel.avoid_cpu0 = false;
    sel.numa_hint = ::fixy::some(::fixy::topology::NumaNodeId::constant<3>());
    auto const allowed_side = ::fixy::side_as<crucible::warden::side::AllowedCpus>(allowed);
    auto const no_exclusion = ::fixy::side_as<crucible::warden::side::ExcludedCpus>(::fixy::AffinityMask{});
    CHECK(
        is_cpu(detail::select_hot_cpu_of(kTest.cap().io, kTest.cap().block, allowed_side, lent, sel, no_exclusion), 4),
        "the hint of node 3 picks CPU 4, the lowest CPU of node 3");
    sel.numa_hint = ::fixy::some(::fixy::topology::NumaNodeId::constant<2>());
    CHECK(
        is_cpu(detail::select_hot_cpu_of(kTest.cap().io, kTest.cap().block, allowed_side, lent, sel, no_exclusion), 0),
        "a hint of a node that the topology does not name gives no bonus");
}

// The choice of a hot CPU reads the SMT siblings and the isolated CPUs from
// the map of the lent topology.  In the planted tree of two sockets, CPUs 0
// and 2 are one core, and CPU 3 is isolated.  An excluded CPU 2 also excludes
// its sibling CPU 0, and the isolated CPU 3 comes first when the selector
// prefers isolcpus.
void test_choice_reads_the_siblings_and_isolation_of_the_lent_topology() {
    using namespace crucible::warden;

    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    ::fixy::topology::Topology const planted = ::fixy::topology::Topology::probe_tree(test, TWO_PACKAGE_SYSFS_ROOT);
    TopologyRef const lent = ::fixy::erase_brand(::fixy::to(planted));
    CoreSelector sel{};
    sel.prefer_isolcpu = false;
    sel.prefer_p_core = false;
    sel.avoid_smt_sibling = true;
    sel.avoid_cpu0 = false;
    auto const allowed_side = ::fixy::side_as<side::AllowedCpus>(::fixy::AffinityMask::range(0, 3));
    auto const exclude_two = ::fixy::side_as<side::ExcludedCpus>(::fixy::AffinityMask::single(2));
    CHECK(is_cpu(detail::select_hot_cpu_of(kTest.cap().io, kTest.cap().block, allowed_side, lent, sel, exclude_two), 1),
          "the sibling of an excluded CPU is no choice, so CPU 1 comes before CPU 0");
    sel.prefer_isolcpu = true;
    auto const no_exclusion = ::fixy::side_as<side::ExcludedCpus>(::fixy::AffinityMask{});
    CHECK(
        is_cpu(detail::select_hot_cpu_of(kTest.cap().io, kTest.cap().block, allowed_side, lent, sel, no_exclusion), 3),
        "the isolated CPU of the map comes first");
}

void test_policy_none_is_noop(crucible::warden::TopologyRef topology) {
    using namespace crucible::warden;

#ifdef __linux__
    cpu_set_t before{};
    CPU_ZERO(&before);
    (void)::sched_getaffinity(0, sizeof(before), &before);
#endif

    auto g = mint_hardening(grant_startup(), topology, quietly(Policy::none()));
    CHECK(!g.scheduler_applied(), "none() should not touch scheduler");
    CHECK(!g.affinity_applied(), "none() should not touch affinity");
    CHECK(g.regions_locked() == 0, "none() should lock nothing");

#ifdef __linux__
    cpu_set_t after{};
    CPU_ZERO(&after);
    (void)::sched_getaffinity(0, sizeof(after), &after);
    CHECK(CPU_EQUAL(&before, &after), "affinity unchanged by none()");
#endif
}

void test_policy_dev_quiet_pins_and_reverts(crucible::warden::TopologyRef topology) {
    using namespace crucible::warden;

#ifdef __linux__
    cpu_set_t before{};
    CPU_ZERO(&before);
    CHECK(::sched_getaffinity(0, sizeof(before), &before) == 0, "baseline sched_getaffinity works");

    const int before_count = CPU_COUNT(&before);
#endif

    {
        auto g = mint_hardening(grant_startup(), topology, quietly(Policy::dev_quiet()));
        // This policy stays on SCHED_OTHER, so pinning is the only
        // change it can make, and declining to pin is also legal.
        CHECK(g.affinity_applied() || g.pinned_cpu().is_none(), "dev_quiet either pins or declines cleanly");
        if (g.affinity_applied()) {
            CHECK(g.pinned_cpu().is_some(), "pinned_cpu set when affinity applied");
        }
    }

#ifdef __linux__
    cpu_set_t after{};
    CPU_ZERO(&after);
    CHECK(::sched_getaffinity(0, sizeof(after), &after) == 0, "post-revert sched_getaffinity works");
    const int after_count = CPU_COUNT(&after);

    // A leaked pin would narrow the mask, so cardinality is enough to
    // catch it without assuming which CPU was picked.
    CHECK(before_count == after_count, "affinity cardinality restored after AppliedPolicy destroyed");
#endif
}

// revert() must leave the handle fully disarmed: not merely flagged as
// reverted, but with every observer reporting the post-revert truth.
// Move assignment reverts the target and then swaps state in, so a
// stale observer flag rides into the moved-from source and reports it
// as still active, even though its destructor correctly does nothing.
void test_revert_clears_observers(crucible::warden::TopologyRef topology) {
    using namespace crucible::warden;

#ifdef __linux__
    // Explicit early revert.
    {
        auto g = mint_hardening(grant_startup(), topology, quietly(Policy::dev_quiet()));
        g.revert();
        CHECK(!g.scheduler_applied(), "scheduler_applied() must be false after revert");
        CHECK(!g.affinity_applied(), "affinity_applied() must be false after revert");
        CHECK(g.regions_locked() == 0, "regions_locked() must be zero after revert");
        CHECK(g.pinned_cpu().is_none(), "pinned_cpu() must be empty after revert");
    }

    // Move assignment.
    {
        auto lhs = mint_hardening(grant_startup(), topology, quietly(Policy::dev_quiet()));
        auto rhs = mint_hardening(grant_startup(), topology, quietly(Policy::dev_quiet()));
        lhs = std::move(rhs);
        // NOLINTNEXTLINE(bugprone-use-after-move) — reading the
        // moved-from object is the point: a disarmed one must report
        // not-applied for every observer.
        CHECK(!rhs.scheduler_applied(), "moved-from rhs must NOT report scheduler_applied");
        CHECK(!rhs.affinity_applied(), "moved-from rhs must NOT report affinity_applied");
        CHECK(rhs.regions_locked() == 0, "moved-from rhs must report zero locked regions");
        CHECK(rhs.pinned_cpu().is_none(), "moved-from rhs must report no pinned_cpu");
    }
#endif
}

void test_policy_production_degrades_gracefully(crucible::warden::TopologyRef topology) {
    using namespace crucible::warden;

    // This policy asks for SCHED_DEADLINE, CAP_SYS_NICE, a frequency
    // lock and a C-state disable, most of which are absent here.  The
    // claim is only that mint_hardening() returns instead of failing.
    Policy p = quietly(Policy::production());
    p.on_missing_capability = OnMissingCap::DegradeAndWarn;

    auto g = mint_hardening(grant_startup(), topology, p);

    CHECK(g.pinned_cpu().is_none() || g.affinity_applied(), "pinned_cpu is plausible after production()");
}

// Each class of a policy, and the FIFO fallback of the deadline class, takes
// the flag reset-on-fork.  A thread that the hot thread starts then runs with
// SCHED_NORMAL, so its spin at the start gate of the thread door holds no
// CPU, and the kernel takes a start from a deadline thread.
void test_each_class_resets_the_policy_of_a_child() {
    using namespace crucible::warden;
    Policy p = Policy::production();
    ::fixy::FixedArray<SchedClass, 6> const classes{SchedClass::Other, SchedClass::Batch,      SchedClass::Idle,
                                                    SchedClass::Fifo,  SchedClass::RoundRobin, SchedClass::Deadline};
    for (SchedClass const sched_class : classes.view()) {
        p.hot_sched = sched_class;
        CHECK((detail::sched_attributes_of(p).flags & ::foundation::os::kSchedFlagResetOnFork) != 0,
              "the attributes of each class reset the policy of a child");
    }
    CHECK((detail::fifo_attributes_of(p).flags & ::foundation::os::kSchedFlagResetOnFork) != 0,
          "the FIFO fallback resets the policy of a child");
}

// The last region of a walk of the registry that starts at the first byte of
// range, or no region.
[[nodiscard]] ::fixy::Option<crucible::warden::HotRegion> region_at(::fixy::pages::PageRange range) noexcept {
    ::fixy::Option<crucible::warden::HotRegion> found{};
    crucible::warden::HotRegionRegistry::instance.for_each_region(
        [&range, &found](crucible::warden::HotRegion const& region) noexcept {
            if (region.range.has_same_start(range)) found = ::fixy::some(region);
        });
    return found;
}

// The length of the region of a walk that starts at the first byte of range,
// or zero for no region.
[[nodiscard]] size_t registered_length(::fixy::pages::PageRange range) noexcept {
    return region_at(range).match([](crucible::warden::HotRegion region) noexcept { return region.range.size(); },
                                  []() noexcept { return size_t{0}; });
}

// A registration gives the key of its region, and the region keeps its length
// and its shape.  An empty region registers nothing, a withdrawal by a key
// keeps each other region with its own length, and a second withdrawal by the
// same key changes nothing.
void test_registry_basic() {
    using namespace crucible::warden;

    auto& reg = HotRegionRegistry::instance;
    const size_t baseline = reg.size();

    alignas(64)::fixy::FixedArray<std::byte, 4096> buf{};
    ::fixy::View<std::byte const> const bytes = buf.view();
    ::fixy::pages::PageRange const range = ::fixy::pages::storage_of(bytes.window(0, 1024).expect("the window fits"));
    HotRegionKey const first = register_hot_region(range, RegionShape::stable).expect("the registry has room");
    CHECK(reg.size() == baseline + 1, "one registration bumps size");
    CHECK(registered_length(range) == 1024, "the region keeps the length of its registration");
    CHECK(region_at(range).match([](HotRegion region) noexcept { return region.shape == RegionShape::stable; },
                                 []() noexcept { return false; }),
          "the region keeps the shape of its registration");

    CHECK(register_hot_region(::fixy::pages::PageRange{}, RegionShape::resized).is_err(),
          "an empty region gives no key");
    CHECK(reg.size() == baseline + 1, "an empty region registers nothing");

    ::fixy::pages::PageRange const second =
        ::fixy::pages::storage_of(bytes.window(1024, 1024).expect("the window fits"));
    ::fixy::pages::PageRange const third =
        ::fixy::pages::storage_of(bytes.window(2048, 2048).expect("the window fits"));
    HotRegionKey const second_key = register_hot_region(second, RegionShape::resized).expect("the registry has room");
    HotRegionKey const third_key = register_hot_region(third, RegionShape::resized).expect("the registry has room");
    unregister_hot_region(first);
    CHECK(reg.size() == baseline + 2, "unregister withdraws one region");
    CHECK(registered_length(range) == 0, "the withdrawn region is not in a walk");
    CHECK(registered_length(second) == 1024 && registered_length(third) == 2048,
          "each other region keeps its own length");

    unregister_hot_region(second_key);
    unregister_hot_region(third_key);
    CHECK(reg.size() == baseline, "unregister restores size");

    unregister_hot_region(first);
    CHECK(reg.size() == baseline, "double-unregister is a no-op");
}

// Whether the mlock took effect is unobservable without CAP_IPC_LOCK,
// so the claim is narrower: mint_hardening() walks the registry and
// teardown leaves the registry at the size it started from.
void test_registry_applies_on_mint_hardening(crucible::warden::TopologyRef topology) {
    using namespace crucible::warden;

    alignas(64)::fixy::FixedArray<std::byte, 4096> buf{};
    ::fixy::pages::PageRange const range = ::fixy::pages::storage_of(buf.view());
    const size_t baseline = HotRegionRegistry::instance.size();

    HotRegionKey const key = register_hot_region(range, RegionShape::resized).expect("the registry has room");
    CHECK(HotRegionRegistry::instance.size() == baseline + 1, "buf registered");

    // This policy enables the region lock while staying on SCHED_OTHER,
    // so the walk runs without needing CAP_SYS_NICE.
    {
        auto g = mint_hardening(grant_startup(), topology, quietly(Policy::dev_quiet()));
        // The count is nonzero only where CAP_IPC_LOCK or memlock
        // headroom exists, so it carries no claim here.
        (void)g.regions_locked();
    }

    unregister_hot_region(key);
    CHECK(HotRegionRegistry::instance.size() == baseline, "registry clean after unregister");
}

// The tag of the two threads of the race of the registry.  The split of
// fixy/concurrent/PermissionedChannel.h gives one permission to each.
struct RegistryRaceTag final {};
using RaceWhole = ::fixy::concurrent::channel_tag::Whole<::fixy::concurrent::ChannelForm::wire, RegistryRaceTag>;
using RaceWriter = ::fixy::concurrent::channel_tag::Producer<::fixy::concurrent::ChannelForm::wire, RegistryRaceTag>;
using RaceReader = ::fixy::concurrent::channel_tag::Consumer<::fixy::concurrent::ChannelForm::wire, RegistryRaceTag>;
using RaceCtx = ::foundation::effects::Ctx<
    ::foundation::effects::Bg,
    ::foundation::effects::Row<::foundation::effects::Effect::Bg, ::foundation::effects::Effect::Alloc>>;

// The turns of the writer of the race.  Each turn registers and withdraws
// two regions.
constexpr std::uint32_t kRaceTurns = 20000;

// A walk pairs each first byte with the length of its own registration.  The
// writer registers a short region and withdraws it, then a long region at a
// different first byte, in each turn.  The reader walks the registry at the
// same time.  A region with the first byte of one and the length of the other
// is a torn read.  ThreadSanitizer also checks the order that the slots of the
// registry give to the two threads.
void test_snapshot_pairs_each_start_with_its_own_length() {
    using namespace crucible::warden;
    alignas(64)::fixy::FixedArray<std::byte, 8192> buf{};
    ::fixy::View<std::byte const> const all = buf.view();
    ::fixy::pages::PageRange const short_region =
        ::fixy::pages::storage_of(all.window(0, 64).expect("the window fits"));
    ::fixy::pages::PageRange const long_region =
        ::fixy::pages::storage_of(all.window(4096, 4096).expect("the window fits"));
    ::fixy::Atomic<bool> is_written{false};
    ::fixy::Atomic<std::uint64_t> torn_reads{0};

    auto const write_turns = [&]() noexcept {
        for (std::uint32_t turn = 0; turn < kRaceTurns; ++turn) {
            for (HotRegionKey const key : register_hot_region(short_region, RegionShape::resized).ok()) {
                unregister_hot_region(key);
            }
            for (HotRegionKey const key : register_hot_region(long_region, RegionShape::resized).ok()) {
                unregister_hot_region(key);
            }
        }
        is_written.store_release(true);
    };
    auto const read_snapshots = [&]() noexcept {
        while (!is_written.load_acquire()) {
            HotRegionRegistry::instance.for_each_region([&](HotRegion const& region) noexcept {
                bool const is_torn_short = region.range.has_same_start(short_region) && region.range.size() != 64;
                bool const is_torn_long = region.range.has_same_start(long_region) && region.range.size() != 4096;
                if (is_torn_short || is_torn_long) static_cast<void>(torn_reads.fetch_add_acq_rel(1));
            });
        }
    };

    auto whole = ::foundation::permissions::mint_permission_root<RaceWhole>();
    using WholeBrand = ::foundation::brand::brand_of_t<decltype(whole)>;
    auto started = ::fixy::concurrent::mint_permission_fork<RaceWriter, RaceReader>(
        RaceCtx{::foundation::effects::testing::bg()}, std::move(whole),
        [&write_turns](::foundation::permissions::WriteView<RaceWriter, WholeBrand> const&, auto const&) noexcept {
            write_turns();
        },
        [&read_snapshots](::foundation::permissions::WriteView<RaceReader, WholeBrand> const&, auto const&) noexcept {
            read_snapshots();
        });
    auto rebuilt = std::move(started).expect("the fork starts a thread for each child");
    ::foundation::linear::drop(std::move(rebuilt));
    CHECK(torn_reads.load_acquire() == 0, "no snapshot pairs a first byte with the length of a different region");
}

// A walk gives a copy of each region to its body.  Each padding byte of a
// region costs one store for each copy (padding_bytes.h).
void test_region_has_no_padding_byte() { crucible::test::expect_no_padding_byte<^^crucible::warden::HotRegion>(kTest); }

// prefault faults in each page that holds a byte of its range.  The window
// below holds the last byte of the first page and the first byte of the
// second, and a loop that steps one page from the first byte of the window
// reaches only the first page.  The third page stays with no frame.  A
// range that the process cannot write gives false, and the process goes on:
// a loop that writes a byte of each page ends the process there.
void test_prefault_faults_in_each_page_of_the_range() {
    using namespace crucible::warden;
    if (!kernel_populates_pages()) {
        ::fixy::report(::fixy::Sink::Err,
                       "test_prefault_faults_in_each_page_of_the_range: SKIPPED (no populate: Linux before 5.14 "
                       "or an emulator)\n");
        return;
    }
    // A huge page would give a frame to the pages around the range, so the
    // process refuses huge pages in this case.
    ::fixy::pages::ThpSetting const first_thp =
        ::fixy::pages::exchange_thp_setting(grant_startup(),
                                            crucible::test::door_key_v<crucible::test::DoorCall::prctl>,
                                            ::fixy::pages::ThpSetting::refused)
            .expect("the process refuses THP");
    std::size_t const page = page_size();
    auto owner = ::foundation::permissions::mint_permission_root<FreshPages>();
    {
        auto mapping = map_fresh_pages(owner);
        ::fixy::View<std::byte const> const fresh = mapping.view<std::byte const>().expect("a mapping holds bytes");
        CHECK(pages_with_no_frame(window_of(fresh, page, 3 * page)) == 3, "no page of a new mapping has a frame");

        CHECK(Hardening::prefault(grant_startup(), ::fixy::pages::storage_of(window_of(fresh, (2 * page) - 1, 2)),
                                  SkippedKnobReports::none),
              "the prefault of a writable range works");
        CHECK(pages_with_no_frame(window_of(fresh, page, 2 * page)) == 0,
              "each page that holds a byte of the range has a frame");
        CHECK(pages_with_no_frame(window_of(fresh, 3 * page, page)) == 1, "the page after the range has no frame");
    }
    ::foundation::linear::drop(std::move(owner));

    CHECK(!Hardening::prefault(grant_startup(), ::fixy::pages::storage_of(::foundation::core::bytes(kReadOnlyWords)),
                               SkippedKnobReports::none),
          "the prefault of a read-only range gives false");
    static_cast<void>(::fixy::pages::exchange_thp_setting(
                          grant_startup(), crucible::test::door_key_v<crucible::test::DoorCall::prctl>, first_thp)
                          .expect("the process puts back THP"));
}

// apply with prefault_hot_regions faults in each page of each registered
// region.  The region holds the last byte of one page and the first byte of
// the next, and the page after it keeps no frame.  The lock and the huge page
// knobs are off, so no other step faults in a page.  A policy with the knob
// off leaves each page of the region with no frame.
void test_apply_prefaults_each_registered_region(crucible::warden::TopologyRef topology) {
    using namespace crucible::warden;
    if (!kernel_populates_pages()) {
        ::fixy::report(::fixy::Sink::Err,
                       "test_apply_prefaults_each_registered_region: SKIPPED (no populate: Linux before 5.14 or an "
                       "emulator)\n");
        return;
    }
    ::fixy::pages::ThpSetting const first_thp =
        ::fixy::pages::exchange_thp_setting(grant_startup(),
                                            crucible::test::door_key_v<crucible::test::DoorCall::prctl>,
                                            ::fixy::pages::ThpSetting::refused)
            .expect("the process refuses THP");
    std::size_t const page = page_size();
    auto owner = ::foundation::permissions::mint_permission_root<FreshPages>();
    {
        auto mapping = map_fresh_pages(owner);
        ::fixy::View<std::byte> const bytes = mapping.view<std::byte>().expect("a mapping holds bytes");
        ::fixy::pages::PageRange const region =
            ::fixy::pages::storage_of(bytes.window((2 * page) - 1, 2).expect("the region fits in the mapping"));
        HotRegionKey const key = register_hot_region(region, RegionShape::resized).expect("the registry has room");

        Policy policy = quietly(Policy::dev_quiet());
        policy.mlock_hot_regions = false;
        policy.thp_hint_pools = false;
        policy.thp_collapse_now = false;
        policy.prefault_hot_regions = false;
        {
            AppliedPolicy const applied = mint_hardening(grant_startup(), topology, policy);
            CHECK(applied.regions_locked() == 0, "the policy locks no region");
        }
        CHECK(pages_with_no_frame(window_of(bytes, page, 3 * page)) == 3,
              "a policy with the knob off gives no frame to a page of the region");

        policy.prefault_hot_regions = true;
        {
            AppliedPolicy const applied = mint_hardening(grant_startup(), topology, policy);
            CHECK(applied.regions_locked() == 0, "the policy locks no region");
        }
        CHECK(pages_with_no_frame(window_of(bytes, page, 2 * page)) == 0, "each page of the region has a frame");
        CHECK(pages_with_no_frame(window_of(bytes, 3 * page, page)) == 1, "the page after the region has no frame");

        unregister_hot_region(key);
    }
    ::foundation::linear::drop(std::move(owner));
    static_cast<void>(::fixy::pages::exchange_thp_setting(
                          grant_startup(), crucible::test::door_key_v<crucible::test::DoorCall::prctl>, first_thp)
                          .expect("the process puts back THP"));
}

// revert puts back the THP setting that the process had before apply.  A
// process that refused THP before apply still refuses it after the revert,
// and the revert does not allow THP for it.
void test_revert_keeps_a_prior_thp_refusal(crucible::warden::TopologyRef topology) {
    using namespace crucible::warden;
    ::foundation::core::Result<::fixy::pages::ThpSetting, ::foundation::os::Errno> const exchanged =
        ::fixy::pages::exchange_thp_setting(grant_startup(),
                                            crucible::test::door_key_v<crucible::test::DoorCall::prctl>,
                                            ::fixy::pages::ThpSetting::refused);
    bool const is_refused_knob = exchanged.match(
        [](::fixy::pages::ThpSetting) noexcept { return false; },
        [](::foundation::os::Errno error) noexcept { return error == ::foundation::os::Errno::einval; });
    if (is_refused_knob && kIsUnderEmulator) {
        ::fixy::report(::fixy::Sink::Err, "test_revert_keeps_a_prior_thp_refusal: SKIPPED (qemu-user)\n");
        return;
    }
    const ::fixy::pages::ThpSetting first =
        exchanged.match([](::fixy::pages::ThpSetting setting) noexcept { return setting; },
                        [](::foundation::os::Errno) noexcept -> ::fixy::pages::ThpSetting {
                            ::fixy::fatal("the process refuses THP before the apply");
                        });
    {
        Policy policy = quietly(Policy::dev_quiet());
        policy.disable_thp_global = true;
        AppliedPolicy const applied = mint_hardening(grant_startup(), topology, policy);
        CHECK(applied.pinned_cpu().is_none() || applied.affinity_applied(), "the apply returns a handle");
    }
    const ::fixy::pages::ThpSetting after_revert =
        ::fixy::pages::exchange_thp_setting(grant_startup(),
                                            crucible::test::door_key_v<crucible::test::DoorCall::prctl>, first)
            .expect("the process puts back its first setting");
    CHECK(after_revert == ::fixy::pages::ThpSetting::refused,
          "the revert keeps the THP refusal that the process had before the apply");
}

}  // namespace

int main() {
    // The suite is the owner of the warden: it loads the topology of the
    // host one time and lends it to each choice of a CPU.
    ::fixy::topology::Topology const host = ::fixy::topology::Topology::load(grant_startup());
    crucible::warden::TopologyRef const topology = ::fixy::erase_brand(::fixy::to(host));

    test_topology_basic(topology);
    test_allowed_cpus_reads_the_calling_thread();
    test_allowed_cpus_of_a_thread_with_a_place();
    test_cpulist_parser();
    test_cpulist_parser_refuses_malformed_text();
    test_cpulist_refuses_a_cpu_past_the_capacity();
    test_topology_refuses_a_cpu_past_the_capacity();
    test_topology_refuses_a_node_past_the_capacity();
    test_core_selector(topology);
    test_core_selector_avoids_cpu0(topology);
    test_core_selector_avoids_exclude(topology);
    test_warm_cpus_leave_out_the_hot_cpu(topology);
    test_choice_reads_the_node_of_the_lent_topology();
    test_choice_reads_the_siblings_and_isolation_of_the_lent_topology();
    test_policy_none_is_noop(topology);
    test_policy_dev_quiet_pins_and_reverts(topology);
    test_revert_clears_observers(topology);
    test_policy_production_degrades_gracefully(topology);
    test_each_class_resets_the_policy_of_a_child();
    test_registry_basic();
    test_registry_applies_on_mint_hardening(topology);
    test_region_has_no_padding_byte();
    test_snapshot_pairs_each_start_with_its_own_length();
    test_prefault_faults_in_each_page_of_the_range();
    test_apply_prefaults_each_registered_region(topology);
    test_revert_keeps_a_prior_thp_refusal(topology);

    if (failures == 0) {
        ::fixy::check::pass(kTest, "test_warden_policy: OK\n");
        return 0;
    }
    ::fixy::report(::fixy::Sink::Err, "test_warden_policy: {} FAILURES\n", failures);
    return 1;
}
