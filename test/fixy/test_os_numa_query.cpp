// Tests of the two NUMA queries of fixy/os: the census of the node of each
// page of a range (NumaPlacement.h), and the allocation counters of a node
// (NumaCounters.h), run against the kernel.
//
// The storage of each range is an anonymous mapping, because a mapping is
// the owner that gives a View in this tree.  map_pages takes the mapping
// out of the Result of its mint, as map_region of
// test/fixy/test_core_region.cpp does.

#include <fixy/Core.h>
#include <fixy/os/Topology.h>
#include <fixy/os/Mmap.h>
#include <fixy/os/NumaCounters.h>
#include <fixy/os/NumaPlacement.h>
#include <foundation/Platform.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Auxiliary.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace eff = foundation::effects;
namespace perm = foundation::permissions;

namespace {

using IoBlockCtx = eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO,
                                                    eff::Effect::Block, eff::Effect::Nondet>>;

struct ScratchRegion final {
    using permission_row = eff::Row<>;
};

using WriteAnon = fixy::atom::mmap::with_prot<fixy::mmap::prot::WriteCopy>;
using Anonymous = fixy::atom::mmap::with_share<fixy::mmap::share::Anonymous>;

template <class Owner>
[[nodiscard]] auto map_pages(IoBlockCtx const& ctx, Owner const& owner, std::size_t bytes) {
    return fixy::mmap::mint_mmap_anon<WriteAnon, Anonymous>(ctx, owner, bytes)
        .expect("an anonymous mapping of the test pages succeeds")
        .consume();
}

// The size of a page that the kernel gives the process in the auxiliary
// vector, as the topology reads it.
[[nodiscard]] std::size_t page_bytes() noexcept {
    return foundation::os::read_auxiliary(foundation::os::AuxiliaryEntry::page_size).value_or(4096);
}

// True when the test runs under the emulator of a cross build, qemu user mode
// (test/fixy/CMakeLists.txt sets the definition).
constexpr bool kIsUnderEmulator = CRUCIBLE_TEST_UNDER_EMULATOR != 0;

// True when the emulator refused a census.  qemu user mode has no move_pages,
// and it answers enosys.  A kernel of each shipped host answers the census.
template <class Census>
[[nodiscard]] bool is_emulator_refusal(Census const& census) {
    return kIsUnderEmulator
        && census.err().match(
            [](fixy::numa::NumaQueryError error) {
                return error.step == fixy::numa::NumaQueryStep::PageQuery
                    && error.error == foundation::os::Errno::enosys;
            },
            [] { return false; });
}

// Writes one byte in each page of the View.
void touch_each_page(fixy::View<std::byte> bytes) {
    std::size_t position = 0;
    for (std::byte& value : bytes) {
        if (position % page_bytes() == 0) value = std::byte{1};
        ++position;
    }
}

// The sum of the pages on each concrete node of the census.
[[nodiscard]] std::size_t pages_on_each_node(fixy::numa::PageNodeCensus const& census) {
    std::size_t total = 0;
    for (int index = 0; index < 254; ++index) {
        total += census.pages_on(fixy::numa::concrete_numa_node(index).expect("an index below 254 names a node"));
    }
    return total;
}

// Each page that this thread wrote has a node, the counts of the nodes add
// up to the pages, and the node of most pages holds each of them.
void test_census_of_a_written_range() {
    IoBlockCtx const ctx{eff::testing::test()};
    auto const owner = perm::mint_permission_root<ScratchRegion>();
    auto region = map_pages(ctx, owner, 4 * page_bytes());
    fixy::View<std::byte> bytes = region.view<std::byte>().expect("a mapping holds bytes");
    touch_each_page(bytes);

    auto queried = fixy::numa::census_page_nodes(ctx, bytes);
    if (is_emulator_refusal(queried)) {
        ::fixy::check::pass(kTest, "  test_census_of_a_written_range: SKIPPED (qemu-user has no move_pages)\n");
        return;
    }
    fixy::numa::PageNodeCensus const census = std::move(queried).expect("the kernel gives the node of each page");
    CRUCIBLE_TEST_ASSERT(kTest, census.pages() == 4);
    CRUCIBLE_TEST_ASSERT(kTest, census.pages_without_node() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, pages_on_each_node(census) == 4);
    std::size_t largest = 0;
    for (int index = 0; index < 254; ++index) {
        fixy::NumaNodeId const node = fixy::numa::concrete_numa_node(index).expect("an index below 254 names a node");
        CRUCIBLE_TEST_ASSERT(kTest, census.pages_on(node) + census.pages_off(node) == 4);
        if (census.pages_on(node) > largest) largest = census.pages_on(node);
    }
    CRUCIBLE_TEST_ASSERT(kTest, largest > 0);
    CRUCIBLE_TEST_ASSERT(kTest,
                         census.pages_on(fixy::NumaNodeId::None) == 0 && census.pages_on(fixy::NumaNodeId::Any) == 0);
    ::fixy::check::pass(kTest, "  test_census_of_a_written_range: PASSED\n");
}

// A page that nothing touched has no frame, and a page that the range only
// read maps the shared zero page.  Neither has a node.
void test_census_of_untouched_and_read_ranges() {
    IoBlockCtx const ctx{eff::testing::test()};
    auto const owner = perm::mint_permission_root<ScratchRegion>();
    auto untouched_region = map_pages(ctx, owner, 3 * page_bytes());
    fixy::View<std::byte const> untouched = untouched_region.view<std::byte const>().expect("a mapping holds bytes");
    auto untouched_queried = fixy::numa::census_page_nodes(ctx, untouched);
    if (is_emulator_refusal(untouched_queried)) {
        ::fixy::check::pass(kTest,
                            "  test_census_of_untouched_and_read_ranges: SKIPPED (qemu-user has no move_pages)\n");
        return;
    }
    fixy::numa::PageNodeCensus const untouched_census =
        std::move(untouched_queried).expect("the kernel gives the node of each page");
    CRUCIBLE_TEST_ASSERT(kTest, untouched_census.pages() == 3 && untouched_census.pages_without_node() == 3);
    CRUCIBLE_TEST_ASSERT(kTest,
                         !untouched_census.is_all_on(fixy::numa::concrete_numa_node(0).expect("node 0 has an id")));

    auto read_region = map_pages(ctx, owner, 2 * page_bytes());
    fixy::View<std::byte const> read_bytes = read_region.view<std::byte const>().expect("a mapping holds bytes");
    std::size_t nonzero_bytes = 0;
    for (std::byte const value : read_bytes) {
        if (value != std::byte{0}) ++nonzero_bytes;
    }
    CRUCIBLE_TEST_ASSERT(kTest, nonzero_bytes == 0);
    fixy::numa::PageNodeCensus const read_census =
        fixy::numa::census_page_nodes(ctx, read_bytes).expect("the kernel gives the node of each page");
    CRUCIBLE_TEST_ASSERT(kTest, read_census.pages() == 2 && read_census.pages_without_node() == 2);
    ::fixy::check::pass(kTest, "  test_census_of_untouched_and_read_ranges: PASSED\n");
}

// An empty range has no page.  A range that is not page-aligned counts each
// page that holds one of its bytes.
void test_census_of_empty_and_unaligned_ranges() {
    IoBlockCtx const ctx{eff::testing::test()};
    fixy::numa::PageNodeCensus const empty =
        fixy::numa::census_page_nodes(ctx, fixy::View<std::byte const>{}).expect("an empty range needs no query");
    CRUCIBLE_TEST_ASSERT(kTest, empty.pages() == 0 && empty.pages_without_node() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, !empty.is_all_on(fixy::numa::concrete_numa_node(0).expect("node 0 has an id")));

    auto const owner = perm::mint_permission_root<ScratchRegion>();
    auto region = map_pages(ctx, owner, 3 * page_bytes());
    fixy::View<std::byte> bytes = region.view<std::byte>().expect("a mapping holds bytes");
    touch_each_page(bytes);
    if (is_emulator_refusal(fixy::numa::census_page_nodes(ctx, bytes))) {
        ::fixy::check::pass(kTest,
                            "  test_census_of_empty_and_unaligned_ranges: the unaligned ranges SKIPPED (qemu-user has "
                            "no move_pages)\n");
        return;
    }
    std::size_t const page = page_bytes();
    auto census_of = [&ctx, &bytes](std::size_t offset, std::size_t count) {
        return fixy::numa::census_page_nodes(ctx, bytes.window(offset, count).expect("the window fits"))
            .expect("the kernel gives the node of each page")
            .pages();
    };
    CRUCIBLE_TEST_ASSERT(kTest, census_of(100, page) == 2);
    CRUCIBLE_TEST_ASSERT(kTest, census_of(page, 1) == 1);
    CRUCIBLE_TEST_ASSERT(kTest, census_of(page - 1, 2) == 2);
    CRUCIBLE_TEST_ASSERT(kTest, census_of(page - 1, page + 2) == 3);
    CRUCIBLE_TEST_ASSERT(kTest, census_of(0, 3 * page) == 3);
    CRUCIBLE_TEST_ASSERT(kTest, census_of(2 * page, 0) == 0);
    ::fixy::check::pass(kTest, "  test_census_of_empty_and_unaligned_ranges: PASSED\n");
}

// The counters of a node of this host are readable, and no counter goes
// back between two reads.
void test_counters_of_a_node_of_this_host() {
    IoBlockCtx const ctx{eff::testing::test()};
    fixy::InitLoadCtx const startup{eff::testing::init()};
    fixy::topology::Topology const host = fixy::topology::Topology::load(startup);
    int const first_node = host.numa_node_of_cpu(0).value_or(0);
    fixy::NumaNodeId const node = fixy::numa::concrete_numa_node(first_node).expect("the topology names a node");
    auto first_read = fixy::numa::read_allocation_counters(ctx, node);
    if (first_read.is_err()) {
        fixy::numa::NumaQueryError const error = first_read.err().expect("the read failed");
        CRUCIBLE_TEST_ASSERT(kTest, error.step == fixy::numa::NumaQueryStep::CounterRead);
        ::fixy::check::pass(kTest,
                            "  test_counters_of_a_node_of_this_host: SKIPPED (the kernel gives no numastat file)\n");
        return;
    }
    fixy::numa::NodeAllocationCounters const before = std::move(first_read).expect("the read succeeded");
    fixy::numa::NodeAllocationCounters const after =
        fixy::numa::read_allocation_counters(ctx, node).expect("a second read of the same file succeeds");
    CRUCIBLE_TEST_ASSERT(kTest, before.hit + before.miss > 0);
    CRUCIBLE_TEST_ASSERT(kTest,
                         after.hit >= before.hit && after.miss >= before.miss && after.foreign >= before.foreign);
    CRUCIBLE_TEST_ASSERT(kTest, after.interleave_hit >= before.interleave_hit && after.local >= before.local
                                    && after.other >= before.other);
    ::fixy::check::pass(kTest, "  test_counters_of_a_node_of_this_host: PASSED\n");
}

// A sentinel names no counter file, and a concrete node that the host lacks
// has no file to open.
void test_counters_of_nodes_with_no_file() {
    IoBlockCtx const ctx{eff::testing::test()};
    fixy::numa::NumaQueryError const none_error =
        fixy::numa::read_allocation_counters(ctx, fixy::NumaNodeId::None).err().expect("None has no counters");
    fixy::numa::NumaQueryError const any_error =
        fixy::numa::read_allocation_counters(ctx, fixy::NumaNodeId::Any).err().expect("Any has no counters");
    CRUCIBLE_TEST_ASSERT(kTest, none_error.step == fixy::numa::NumaQueryStep::NodeNotConcrete
                                    && none_error.error == foundation::os::Errno{});
    CRUCIBLE_TEST_ASSERT(kTest, any_error.step == fixy::numa::NumaQueryStep::NodeNotConcrete
                                    && any_error.error == foundation::os::Errno{});
    fixy::numa::NumaQueryError const missing =
        fixy::numa::read_allocation_counters(ctx, fixy::numa::concrete_numa_node(253).expect("node 253 has an id"))
            .err()
            .expect("no shipped host has node 253");
    CRUCIBLE_TEST_ASSERT(kTest, missing.step == fixy::numa::NumaQueryStep::CounterRead
                                    && missing.error != foundation::os::Errno{});
    ::fixy::check::pass(kTest, "  test_counters_of_nodes_with_no_file: PASSED\n");
}

// The parse takes the six counters in any order, skips a line with another
// name, and refuses a text that lacks a counter or breaks a line.
void test_parse_of_counter_texts() {
    fixy::numa::NodeAllocationCounters const counters =
        fixy::numa::parse_allocation_counters("numa_hit 1\nnuma_miss 2\nnuma_foreign 3\ninterleave_hit 4\n"
                                              "local_node 5\nother_node 6\n")
            .expect("a full text parses");
    CRUCIBLE_TEST_ASSERT(kTest, counters.hit == 1 && counters.miss == 2 && counters.foreign == 3);
    CRUCIBLE_TEST_ASSERT(kTest, counters.interleave_hit == 4 && counters.local == 5 && counters.other == 6);

    fixy::numa::NodeAllocationCounters const reordered =
        fixy::numa::parse_allocation_counters("other_node 6\nnew_counter 9\nlocal_node 5\n\ninterleave_hit 4\n"
                                              "numa_foreign 18446744073709551615\nnuma_miss 2\nnuma_hit 1")
            .expect("a text with another counter, an empty line and no final line break parses");
    CRUCIBLE_TEST_ASSERT(kTest, reordered.foreign == 18446744073709551615u && reordered.other == 6);

    auto const is_format_error =
        [](fixy::Result<fixy::numa::NodeAllocationCounters, fixy::numa::NumaQueryError> const& parsed) {
            return parsed.err().match(
                [](fixy::numa::NumaQueryError error) {
                    return error.step == fixy::numa::NumaQueryStep::CounterFormat
                        && error.error == foundation::os::Errno{};
                },
                [] { return false; });
        };
    CRUCIBLE_TEST_ASSERT(kTest, is_format_error(fixy::numa::parse_allocation_counters("")));
    CRUCIBLE_TEST_ASSERT(kTest, is_format_error(fixy::numa::parse_allocation_counters(
                                    "numa_hit 1\nnuma_miss 2\nnuma_foreign 3\ninterleave_hit 4\nlocal_node 5\n")));
    CRUCIBLE_TEST_ASSERT(
        kTest,
        is_format_error(fixy::numa::parse_allocation_counters(
            "numa_hit 1\nnuma_hit 1\nnuma_miss 2\nnuma_foreign 3\ninterleave_hit 4\nlocal_node 5\nother_node 6\n")));
    CRUCIBLE_TEST_ASSERT(
        kTest,
        is_format_error(fixy::numa::parse_allocation_counters(
            "numa_hit 18446744073709551616\nnuma_miss 2\nnuma_foreign 3\ninterleave_hit 4\nlocal_node 5\nother_node 6\n")));
    CRUCIBLE_TEST_ASSERT(kTest,
                         is_format_error(fixy::numa::parse_allocation_counters(
                             "numa_hit\nnuma_miss 2\nnuma_foreign 3\ninterleave_hit 4\nlocal_node 5\nother_node 6\n")));
    CRUCIBLE_TEST_ASSERT(
        kTest, is_format_error(fixy::numa::parse_allocation_counters(
                   "numa_hit 1 2\nnuma_miss 2\nnuma_foreign 3\ninterleave_hit 4\nlocal_node 5\nother_node 6\n")));
    ::fixy::check::pass(kTest, "  test_parse_of_counter_texts: PASSED\n");
}

}  // namespace

int main() {
    ::fixy::check::pass(kTest, "test_os_numa_query:\n");
    test_census_of_a_written_range();
    test_census_of_untouched_and_read_ranges();
    test_census_of_empty_and_unaligned_ranges();
    test_counters_of_a_node_of_this_host();
    test_counters_of_nodes_with_no_file();
    test_parse_of_counter_texts();
    ::fixy::check::pass(kTest, "test_os_numa_query: 6 groups, all passed\n");
    return 0;
}
