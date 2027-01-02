// The large blocks of the process (foundation/alloc/LargeBlocks.h): the reservation of their spaces, their pages, and
// a fork in the middle of each step.  test_alloc_large_space.cpp holds the cases of one space alone.
//
//   - A block starts at a whole count of 64 KiB, and it takes no page before its first write.  Less than 32 granules and
//     more than 1 GiB give no block.
//   - A zeroed take reads zero in each byte of a block that an owner wrote, and it writes nothing in a fresh one.
//   - A block that nobody takes for a whole period gives its pages back, at most 32 MiB in one step.  A block that a
//     take needs in each period keeps them.  The count of the held memory follows the pages.
//   - Pages that the kernel refuses to take stay, and the purge ends.  It also ends when a block covers the place where a
//     step stopped.
//   - A chunk of small blocks with no page gets the pages of a free large block, so the process takes no new page for it.
//     A refused move leaves the pages, and the process makes no more moves.  A process that sets a limit of its address
//     space or of its data makes no move, because the kernel could then end the map of the chunk and give no new one.
//     A zeroed take reads zero in the place of a refused move too.
//   - A small block in the slot of a long one that the program wrote whole: the purge takes the pages behind it, and a later
//     zeroed take of the long block reads zero in each page.
//   - The same small block after its size turned full: it hands on each page of the slot, and the next blocks have them all.
//   - A kernel that answers no question about a page: each block counts as a full one.
//   - A dying slot whose first pages move and whose other pages the kernel refuses to take: a later zeroed take there reads
//     zero, and the account of the process follows the frames that the space tells of.
//   - Granules in two mappings of the kernel: a dying slot moves the pages on both sides of the border.  A place for a chunk
//     gives its frames back, and the next chunks get the pages of other places.
//   - Each space of a node serves, and then a take gives no block.
//   - Two live blocks share no granule, also when the last hole serves a block behind a shorter hole of its list.
//   - A process whose limit refuses the reservation gets no large block, and the heap door gives a slot or a span.  So does
//     a host whose address space has no room for the reservation, such as one with 39 bits.
//   - A process with a limit of its data gets no large block either.  It gives four blocks of 1 GiB back, and then a block of
//     3 GiB fits below its limit.
//   - The process can write 32 MiB of a space first, and then the pieces that its blocks need, and no granule after them.
//     Two pieces beside each other stay two mappings, and each one prefers the node of its space.  A take whose piece the
//     kernel refuses to open gives no block and keeps no granule.
//   - A take that finds a busy space goes to the next one, and a give there does not wait.  The next space learns the habit
//     of the program too.  A step of the purge goes to the next space too, and the busy one waits for a later period.
//   - A thread that moved to another node takes the memory that it freed, while the pages have their frames.
//   - A thread of another node looks at a free place with no page and does not use it.  Then the next block there counts as
//     held memory, a zeroed take reads zero in it, and its pages go back after its give.
//   - A fork in the middle of the start of the reservation: the child makes one of its own.
//   - A take that meets the start of its own process gets a span, because a signal handler can be inside that start.
//   - A fork in a signal handler between the two turns of a move and of a step of the purge, while another thread has the
//     turn: the work of the child ends, and the next spaces serve it.
//   - A fork in the middle of a turn: the child takes no block of that space, and it can give one back there.  With each
//     turn of the node cut off, the heap door still serves the child.
//   - A fork in the middle of a step of the purge: no block of the child has a granule of the call, and the purge of the
//     child takes the pages of that call too.
//   - Forks while four threads take and give, a fifth one purges, and a sixth one moves pages of free blocks into a chunk
//     of its own.  Each child takes, writes, reads and gives blocks, moves pages, and its purge ends.  No granule has two
//     owners, and no page of a live block goes to a chunk.
//   - Moves in the worst order: each one adds at most two mappings to the process.

#include <foundation/alloc/HeldMemory.h>
#include <foundation/alloc/LargeBlocks.h>
#include <foundation/alloc/LargeSpace.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/OwnerMap.h>
#include <foundation/alloc/Purge.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <fixy/os/Sched.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/AlignedBytes.h>
#include <foundation/Platform.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/List.h>
#include <foundation/core/Parse.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Report.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/RawHeap.h>
#include <foundation/heap/LargeTesting.h>
#include <foundation/os/Errno.h>
#include <foundation/os/File.h>
#include <foundation/os/MapWords.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/Poison.h>

#include "../filtered_call.h"
#include "../fixy/process_limits.h"
#include "../test_part.h"
#include "limited_child.h"
#include "philox_stream.h"
#include "smaps_record.h"

#include <cstddef>
#include <cstdint>
#include <utility>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[child-goes-on-in-place]: the child goes on in the frame of its parent")
#include <sys/wait.h>
#include <unistd.h>

namespace {

struct MiddleFork final {
    bool is_child = false;
    // The word of waitpid in the parent.
    int status_of_child = -1;
};

// Forks in the middle of the work of the calling thread, as a signal handler can do it.  The child goes on behind the call,
// and SIGALRM ends it after 30 seconds.  The parent waits for its end.
[[nodiscard]] MiddleFork fork_in_the_middle() noexcept {
    constexpr unsigned kSecondsOfChild = 30;
    ::pid_t const child = ::fork();
    if (child == 0) {
        static_cast<void>(::alarm(kSecondsOfChild));
        return MiddleFork{.is_child = true};
    }
    MiddleFork end{};
    if (child > 0) static_cast<void>(::waitpid(child, &end.status_of_child, 0));
    return end;
}

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace fp = ::fixy::process;
namespace os = ::foundation::os;

using ::crucible::test::PhiloxStream;
using ::crucible::test::require_clean_exit;
using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;
using ::foundation::heap::RawHeap;
using ::foundation::heap::LargeTesting;

constexpr std::size_t kGranule = alloc::kGranuleBytes;
constexpr std::size_t kPiece = 512 * kGranule;
constexpr std::size_t kMiB = std::size_t{1} << 20;
constexpr std::size_t kGiB = std::size_t{1} << 30;
constexpr std::size_t kPageBytes = 4096;
constexpr alloc::AddressWord kNoBlock{0};

[[nodiscard]] TestRunnerCtx context_of_test() noexcept { return TestRunnerCtx{::foundation::effects::testing::test()}; }

[[nodiscard]] std::uint64_t raw(alloc::AddressWord address) noexcept { return static_cast<std::uint64_t>(address); }

[[nodiscard]] alloc::AddressWord take(std::size_t bytes) noexcept {
    return alloc::process_large_blocks.take(core::ByteCount{bytes});
}
void give(TestRunnerCtx const& test, alloc::AddressWord first, std::size_t bytes) noexcept {
    CRUCIBLE_TEST_ASSERT(test, alloc::process_large_blocks.try_give(first, core::ByteCount{bytes}));
}
[[nodiscard]] alloc::LargeSpace::Census census() noexcept { return alloc::process_large_blocks.census(); }

// Writes the word at the start of each step of the block, and tells if each of these words still is there.
void write_words(TestRunnerCtx const& test, alloc::AddressWord first, std::size_t bytes, std::size_t step,
                 std::uint64_t word) noexcept {
    for (std::size_t offset = 0; offset < bytes; offset += step)
        RawHeap::write_first_word(test.cap(), alloc::AddressWord{raw(first) + offset}, word);
}
[[nodiscard]] bool holds_words(TestRunnerCtx const& test, alloc::AddressWord first, std::size_t bytes, std::size_t step,
                               std::uint64_t word) noexcept {
    bool is_whole = true;
    for (std::size_t offset = 0; offset < bytes; offset += step)
        is_whole = is_whole && RawHeap::read_first_word(test.cap(), alloc::AddressWord{raw(first) + offset}) == word;
    return is_whole;
}

// The pages of the block that a word of an earlier owner begins.  A page with no frame reads zero.
[[nodiscard]] std::size_t count_written_pages(TestRunnerCtx const& test, alloc::AddressWord first,
                                              std::size_t bytes) noexcept {
    std::size_t written = 0;
    for (std::size_t offset = 0; offset < bytes; offset += kPageBytes)
        if (RawHeap::read_first_word(test.cap(), alloc::AddressWord{raw(first) + offset}) != 0) ++written;
    return written;
}

// The one purger of the large blocks of the test.
class TestPurger final {
public:
    [[nodiscard]] static alloc::PurgeStep step() noexcept {
        alloc::SpanPurgeWriter<TestPurger> const writer{};
        return alloc::process_large_blocks.purge_old(writer);
    }
    static void flip() noexcept {
        alloc::SpanPurgeWriter<TestPurger> const writer{};
        alloc::process_large_blocks.flip(writer);
    }
    // The steps of one period and its flip, and the sum of their censuses.
    [[nodiscard]] static alloc::PurgeCensus run_period() noexcept {
        alloc::PurgeStep one = step();
        alloc::PurgeCensus total = one.census;
        while (one.progress == alloc::PurgeProgress::carried) {
            one = step();
            total = alloc::add_census(total, one.census);
        }
        flip();
        return total;
    }
};

// The resident bytes of the mappings that hold the block.
[[nodiscard]] std::uint64_t resident_at(TestRunnerCtx const& test, alloc::AddressWord first,
                                        std::size_t bytes) noexcept {
    std::uint64_t resident = 0;
    for (std::uint64_t at = raw(first); at < raw(first) + bytes;) {
        auto const record = ::crucible::test::record_of_mapping(test, at).expect("a mapping holds the block");
        resident += record.resident_bytes;
        at = record.range.end;
    }
    return resident;
}

template <class Body>
void run_child(TestRunnerCtx const& test, Body const& body) {
    constexpr fp::WaitLimit kChildLimit{60000};
    fp::ChildReport const report =
        fp::wait_within(fp::spawn_child(test, body).expect("the test starts a child"), kChildLimit)
            .expect("the test waits for its child");
    CRUCIBLE_TEST_ASSERT(test, !report.is_ended_at_limit());
    require_clean_exit(test, report);
}

// Gives the pages of each free granule back.  A granule waits for two passes.
void purge_each_free_granule(TestRunnerCtx const& test) {
    for (int period = 0; period < 3; ++period)
        static_cast<void>(TestPurger::run_period());
    alloc::LargeSpace::Census const facts = census();
    CRUCIBLE_TEST_ASSERT(test, facts.is_whole && facts.blocks == 0 && facts.framed_granules == 0);
}

void blocks_start_at_granules(TestRunnerCtx const& test) {
    for (std::size_t const bytes : core::FixedArray<std::size_t, 4>{0, 1, 31 * kGranule, kGiB + 1})
        CRUCIBLE_TEST_ASSERT(test, take(bytes) == kNoBlock);
    for (std::size_t const bytes :
         core::FixedArray<std::size_t, 6>{31 * kGranule + 1, 2 * kMiB, 3 * kMiB, 32 * kMiB, 64 * kMiB, kGiB}) {
        alloc::AddressWord const first = take(bytes);
        CRUCIBLE_TEST_ASSERT(test, first != kNoBlock);
        std::uint64_t const before = resident_at(test, first, bytes);
        alloc::AddressWord const second = take(bytes);
        CRUCIBLE_TEST_ASSERT(test, second != kNoBlock);
        CRUCIBLE_TEST_ASSERT(test, raw(first) % kGranule == 0 && raw(second) % kGranule == 0);
        CRUCIBLE_TEST_ASSERT(test, raw(second) >= raw(first) + bytes || raw(first) >= raw(second) + bytes);
        // A take costs no page of the block, and its record and its word can each cost one of the table.  A write costs the
        // page of its bytes, when no block before had that page.
        CRUCIBLE_TEST_ASSERT(test, resident_at(test, first, bytes) <= before + 2 * kPageBytes);
        std::uint64_t const empty = resident_at(test, second, bytes);
        write_words(test, second, kPageBytes, kPageBytes, 7);
        std::uint64_t const written = resident_at(test, second, bytes) - empty;
        CRUCIBLE_TEST_ASSERT(test, written == 0 || written == kPageBytes);
        give(test, first, bytes);
        give(test, second, bytes);
    }
    CRUCIBLE_TEST_ASSERT(test, census().blocks == 0 && census().is_whole);
    pass(test, "  blocks_start_at_granules: PASSED\n");
}

// The sizes of this case are the ones of no other case, so no note of an earlier block picks a place.
void zeroed_block_reads_zero(TestRunnerCtx const& test) {
    purge_each_free_granule(test);
    constexpr std::size_t kBytes = 81 * kGranule;
    constexpr std::size_t kSmaller = 45 * kGranule + 100;
    alloc::AddressWord const written = take(kBytes);
    write_words(test, written, kBytes, 64, 0xA5A5A5A5A5A5A5A5U);
    give(test, written, kBytes);
    // The smaller block clears its own bytes alone, so the rest keeps the words for the next one.
    alloc::AddressWord const smaller = alloc::process_large_blocks.take_zeroed(core::ByteCount{kSmaller});
    CRUCIBLE_TEST_ASSERT(test, smaller == written && holds_words(test, smaller, 45 * kGranule + 64, 64, 0));
    CRUCIBLE_TEST_ASSERT(
        test, os::kPoisonEndsAccess
                  || RawHeap::read_first_word(test.cap(), alloc::AddressWord{raw(smaller) + 46 * kGranule}) != 0);
    give(test, smaller, kSmaller);
    alloc::AddressWord const whole = alloc::process_large_blocks.take_zeroed(core::ByteCount{kBytes});
    CRUCIBLE_TEST_ASSERT(test, whole == written && holds_words(test, whole, kBytes, 64, 0));
    // The block past it is fresh, and its zeros cost no page.
    alloc::AddressWord const fresh = alloc::process_large_blocks.take_zeroed(core::ByteCount{300 * kMiB});
    CRUCIBLE_TEST_ASSERT(test, resident_at(test, whole, 300 * kMiB) < kBytes + kMiB);
    give(test, fresh, 300 * kMiB);
    give(test, whole, kBytes);
    pass(test, "  zeroed_block_reads_zero: PASSED\n");
}

void idle_block_gives_its_pages_back(TestRunnerCtx const& test) {
    constexpr std::size_t kBusyBytes = 4 * kMiB;
    constexpr std::size_t kIdleBytes = 38 * kMiB;
    constexpr std::size_t kBoth = kBusyBytes + kIdleBytes;
    purge_each_free_granule(test);
    std::size_t const held = alloc::process_held_memory.held().raw();
    alloc::AddressWord const busy = take(kBusyBytes);
    alloc::AddressWord const idle = take(kIdleBytes);
    CRUCIBLE_TEST_ASSERT(test, raw(idle) == raw(busy) + kBusyBytes);
    CRUCIBLE_TEST_ASSERT(test, alloc::process_held_memory.held().raw() == held + kBoth);
    std::uint64_t const empty = resident_at(test, busy, kBoth);
    write_words(test, busy, kBusyBytes, kPageBytes, 1);
    write_words(test, idle, kIdleBytes, kPageBytes, 1);
    give(test, busy, kBusyBytes);
    give(test, idle, kIdleBytes);
    CRUCIBLE_TEST_ASSERT(test, TestPurger::run_period().purged_granules.raw() == 0);
    CRUCIBLE_TEST_ASSERT(test, resident_at(test, busy, kBoth) == empty + kBoth);
    // The take of the period keeps the pages of the busy block.
    CRUCIBLE_TEST_ASSERT(test, take(kBusyBytes) == busy && holds_words(test, busy, kBusyBytes, kPageBytes, 1));
    give(test, busy, kBusyBytes);
    alloc::PurgeStep const first = TestPurger::step();
    CRUCIBLE_TEST_ASSERT(test, first.progress == alloc::PurgeProgress::carried);
    CRUCIBLE_TEST_ASSERT(test, first.census.purged_granules.raw() == alloc::kLargePurgeGranules);
    CRUCIBLE_TEST_ASSERT(test, TestPurger::run_period().purged_granules.raw()
                                   == kIdleBytes / kGranule - alloc::kLargePurgeGranules);
    CRUCIBLE_TEST_ASSERT(test, resident_at(test, busy, kBoth) == empty + kBusyBytes);
    CRUCIBLE_TEST_ASSERT(test, alloc::process_held_memory.held().raw() == held + kBusyBytes);
    CRUCIBLE_TEST_ASSERT(test, take(kBoth) == busy && holds_words(test, idle, kIdleBytes, kPageBytes, 0));
    give(test, busy, kBoth);
    pass(test, "  idle_block_gives_its_pages_back: PASSED\n");
}

// The exit code of a child on a host that refuses a filter of the system calls.
constexpr int kNoFilter = 77;

// Each second one of 63 blocks is free, so the first step of the purge stops behind the last one, and the next block then
// takes the last hole.  One block that is free for a pass more ends the walk of that step with a call of the kernel.
void purge_ends_behind_a_longer_block(TestRunnerCtx const& test) {
    run_child(test, [&test] noexcept {
        constexpr std::size_t kRuns = 63;
        constexpr std::size_t kGranules = 35;
        constexpr std::size_t kBytes = kGranules * kGranule;
        // The steps of a period that ends.  A period with no end takes more.
        constexpr std::size_t kMostSteps = 100;
        core::FixedArray<alloc::AddressWord, kRuns> blocks{};
        // Each granule has a word, because a program that leaves its blocks empty gets other places.
        for (core::Index<kRuns> const at : core::IndexRange<kRuns>{}) {
            blocks.set(at, take(kBytes));
            write_words(test, blocks.at(at), kBytes, kGranule, 1);
        }
        give(test, blocks.at(core::index<0>()), kBytes);
        static_cast<void>(TestPurger::run_period());
        for (core::Index<kRuns> const at : core::IndexRange<kRuns>{})
            if (at.raw() % 2 == 0 && at.raw() != 0) give(test, blocks.at(at), kBytes);
        CRUCIBLE_TEST_ASSERT(test, TestPurger::step().census.purged_granules.raw() == kGranules);
        alloc::AddressWord const longer = take(3 * kBytes);
        CRUCIBLE_TEST_ASSERT(test, longer == blocks.at(core::index<kRuns - 1>()));
        std::size_t steps = 1;
        while (steps < kMostSteps && TestPurger::step().progress == alloc::PurgeProgress::carried)
            ++steps;
        CRUCIBLE_TEST_ASSERT(test, steps < kMostSteps && census().is_whole);
    });
    pass(test, "  purge_ends_behind_a_longer_block: PASSED\n");
}

void refused_pages_stay(TestRunnerCtx const& test) {
    constexpr std::size_t kBytes = 6 * kMiB;
    auto const body = [&test] noexcept {
        purge_each_free_granule(test);
        alloc::AddressWord const block = take(kBytes);
        write_words(test, block, kBytes, kPageBytes, 3);
        give(test, block, kBytes);
        CRUCIBLE_TEST_ASSERT(test, TestPurger::run_period().purged_granules.raw() == 0);
        if (!::crucible::test::refuse_ranges_of(kBytes)) fp::exit_now(test, kNoFilter);
        core::ByteCount const held = alloc::process_held_memory.held();
        alloc::PurgeCensus const refused = TestPurger::run_period();
        CRUCIBLE_TEST_ASSERT(test, refused.refused_granules.raw() == kBytes / kGranule);
        CRUCIBLE_TEST_ASSERT(test, refused.purged_granules.raw() == 0 && refused.returned_bytes.raw() == 0);
        CRUCIBLE_TEST_ASSERT(test, alloc::process_held_memory.held() == held);
        CRUCIBLE_TEST_ASSERT(test, census().framed_granules == kBytes / kGranule);
        CRUCIBLE_TEST_ASSERT(test, take(kBytes) == block && holds_words(test, block, kBytes, kPageBytes, 3));
        give(test, block, kBytes);
        alloc::AddressWord const zeroed = alloc::process_large_blocks.take_zeroed(core::ByteCount{kBytes});
        CRUCIBLE_TEST_ASSERT(test, zeroed == block && holds_words(test, zeroed, kBytes, kPageBytes, 0));
        give(test, zeroed, kBytes);
    };
    fp::ChildReport const report =
        fp::wait(fp::spawn_child(test, body).expect("the test starts a child")).expect("the test waits for its child");
    if (report.is_exit_with(kNoFilter)) {
        core::report(core::Sink::Err, "refused_pages_stay: SKIPPED (the host refuses a filter of the system calls)\n");
        return;
    }
    require_clean_exit(test, report);
    pass(test, "  refused_pages_stay: PASSED\n");
}

// Blocks of 1 GiB until the spaces of the node give none.  One granule of a space belongs to no block, so the last GiB
// of a space holds no such block.
constexpr std::size_t kChunk = alloc::kChunkBytes;

// The place of a chunk in a reservation of the test.
struct ChunkPlace final {
    os::Reservation memory =
        os::reserve_read_write(core::ByteCount{kChunk}, os::ReserveAlignment::huge_page).expect("the host maps 2 MiB");
    os::CommittedRange whole = memory.commit(memory.whole()).expect("the reservation is open");

    [[nodiscard]] bool fill() noexcept { return alloc::process_large_blocks.move_free_pages(memory, whole); }
    [[nodiscard]] alloc::AddressWord first() const noexcept {
        return alloc::AddressWord{memory.address_of(memory.whole())};
    }
};

void chunk_gets_the_pages_of_a_free_block(TestRunnerCtx const& test) {
    constexpr std::size_t kBytes = 7 * kMiB;
    purge_each_free_granule(test);
    ChunkPlace place{};
    CRUCIBLE_TEST_ASSERT(test, !place.fill());
    std::size_t const held = alloc::process_held_memory.held().raw();
    alloc::AddressWord const block = take(kBytes);
    write_words(test, block, kBytes, kPageBytes, 5);
    CRUCIBLE_TEST_ASSERT(test, !place.fill());
    give(test, block, kBytes);
    // The free block holds two whole places of 2 MiB at least.
    for (std::size_t moved = 1; moved <= 2; ++moved) {
        write_words(test, place.first(), kChunk, kPageBytes, 9);
        CRUCIBLE_TEST_ASSERT(test, place.fill() && holds_words(test, place.first(), kChunk, kPageBytes, 5));
        CRUCIBLE_TEST_ASSERT(test, census().is_whole && census().blocks == 0);
        CRUCIBLE_TEST_ASSERT(test, census().framed_granules == (kBytes - moved * kChunk) / kGranule);
        CRUCIBLE_TEST_ASSERT(test, alloc::process_held_memory.held().raw() == held + kBytes - moved * kChunk);
    }
    // The next owner sees zero in the pages that went away, and its own words in the others.
    alloc::AddressWord const zeroed = alloc::process_large_blocks.take_zeroed(core::ByteCount{kBytes});
    CRUCIBLE_TEST_ASSERT(test, zeroed == block && holds_words(test, zeroed, kBytes, kPageBytes, 0));
    give(test, zeroed, kBytes);
    pass(test, "  chunk_gets_the_pages_of_a_free_block: PASSED\n");
}

// The text of /proc/self/maps.  The buffer is static, so a read adds no mapping.
constinit core::FixedText<std::size_t{1} << 20> maps_text{};

[[nodiscard]] std::size_t count_mappings(TestRunnerCtx const& test) noexcept {
    os::read_file(test.cap().io, test.cap().block, "/proc/self/maps", maps_text).expect("the host gives the mappings");
    std::size_t lines = 0;
    for (char const one : maps_text.view())
        lines += one == '\n' ? 1 : 0;
    return lines;
}

// Each second chunk of a reservation gets pages, from the last one to the first one, and always from the same granules.
// So no two moves can share a mapping.
void worst_order_adds_two_mappings(TestRunnerCtx const& test) {
    constexpr std::size_t kMoves = 32;
    purge_each_free_granule(test);
    os::Reservation memory =
        os::reserve_read_write(core::ByteCount{2 * kMoves * kChunk}, os::ReserveAlignment::huge_page)
            .expect("the host maps the places");
    os::CommittedRange const whole = memory.commit(memory.whole()).expect("the reservation is open");
    std::size_t const before = count_mappings(test);
    for (std::size_t move = kMoves; move-- > 0;) {
        alloc::AddressWord const block = take(2 * kChunk);
        write_words(test, block, 2 * kChunk, kPageBytes, move + 1);
        give(test, block, 2 * kChunk);
        core::ByteCount const start{(2 * move + 1) * kChunk};
        os::CommittedRange const place =
            memory.part_of(whole, core::side_as<os::side::RangeStart>(start), core::ByteCount{kChunk})
                .expect("a chunk is a part of the reservation");
        CRUCIBLE_TEST_ASSERT(test, alloc::process_large_blocks.move_free_pages(memory, place));
    }
    std::size_t const added = count_mappings(test) - before;
    core::report(core::Sink::Out, "  {} moves in the worst order added {} mappings\n", kMoves, added);
    CRUCIBLE_TEST_ASSERT(test, added > kMoves && added <= 2 * kMoves);
    pass(test, "  worst_order_adds_two_mappings: PASSED\n");
}

void refused_move_ends_the_moves(TestRunnerCtx const& test) {
    constexpr std::size_t kBytes = 8 * kMiB;
    auto const body = [&test] noexcept {
        ChunkPlace place{};
        alloc::AddressWord const block = take(kBytes);
        write_words(test, block, kBytes, kPageBytes, 7);
        give(test, block, kBytes);
        if (!::crucible::test::refuse_moves(::crucible::test::RefusedPlace::kept)) fp::exit_now(test, kNoFilter);
        std::uint32_t const framed = census().framed_granules;
        CRUCIBLE_TEST_ASSERT(test, !place.fill() && ::crucible::test::last_refused_move().first == raw(place.first()));
        CRUCIBLE_TEST_ASSERT(test, census().is_whole && census().framed_granules == framed);
        ChunkPlace second{};
        CRUCIBLE_TEST_ASSERT(test, !second.fill());
        CRUCIBLE_TEST_ASSERT(test, ::crucible::test::last_refused_move().first == raw(place.first()));
        CRUCIBLE_TEST_ASSERT(test, take(kBytes) == block && holds_words(test, block, kBytes, kPageBytes, 7));
    };
    fp::ChildReport const report =
        fp::wait(fp::spawn_child(test, body).expect("the test starts a child")).expect("the test waits for its child");
    if (report.is_exit_with(kNoFilter)) {
        core::report(core::Sink::Err, "refused_move_ends_the_moves: SKIPPED (the host refuses a filter)\n");
        return;
    }
    require_clean_exit(test, report);
    pass(test, "  refused_move_ends_the_moves: PASSED\n");
}

void limit_of_the_address_space_ends_the_moves(TestRunnerCtx const& test) {
    constexpr std::size_t kBytes = 8 * kMiB;
    auto const body = [&test](fp::ForkedChild const& forked) noexcept {
        ChunkPlace place{};
        alloc::AddressWord const block = take(kBytes);
        write_words(test, block, kBytes, kPageBytes, 7);
        give(test, block, kBytes);
        std::uint32_t const framed = census().framed_granules;
        CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, core::ByteCount{kGiB}).is_ok());
        CRUCIBLE_TEST_ASSERT(test, !place.fill() && census().is_whole && census().framed_granules == framed);
        write_words(test, place.first(), kChunk, kPageBytes, 9);
        CRUCIBLE_TEST_ASSERT(test, holds_words(test, place.first(), kChunk, kPageBytes, 9));
        CRUCIBLE_TEST_ASSERT(test, take(kBytes) == block && holds_words(test, block, kBytes, kPageBytes, 7));
    };
    fp::ChildReport const report =
        fp::wait(fp::spawn_child(test, body).expect("the test starts a child")).expect("the test waits for its child");
    require_clean_exit(test, report);
    pass(test, "  limit_of_the_address_space_ends_the_moves: PASSED\n");
}

// The process sets a limit below the bytes that it can write, which the free granules and the rooms count too.  The chunk
// then gets no page of the spaces, and it keeps its own bytes.
void limit_of_the_data_ends_the_moves(TestRunnerCtx const& test) {
    run_child(test, [&test] noexcept {
        constexpr std::size_t kBytes = 8 * kMiB;
        ChunkPlace place{};
        alloc::AddressWord const block = take(kBytes);
        write_words(test, block, kBytes, kPageBytes, 7);
        give(test, block, kBytes);
        std::uint32_t const framed = census().framed_granules;
        CRUCIBLE_TEST_ASSERT(test, ::crucible::test::limit_data_of_process(kMiB));
        CRUCIBLE_TEST_ASSERT(test, !place.fill() && census().is_whole && census().framed_granules == framed);
        write_words(test, place.first(), kChunk, kPageBytes, 9);
        CRUCIBLE_TEST_ASSERT(test, holds_words(test, place.first(), kChunk, kPageBytes, 9));
        CRUCIBLE_TEST_ASSERT(test, take(kBytes) == block && holds_words(test, block, kBytes, kPageBytes, 7));
    });
    pass(test, "  limit_of_the_data_ends_the_moves: PASSED\n");
}

void each_space_serves(TestRunnerCtx const& test) {
    if (os::kPoisonEndsAccess) {
        core::report(core::Sink::Err, "each_space_serves: SKIPPED (the state of the sanitizer for the address space "
                                      "of each block takes more than the memory of the host)\n");
        return;
    }
    run_child(test, [&test] noexcept {
        // Each block leaves one unit free, so that its start has another tag in the first cache.
        constexpr std::size_t kBlockAndUnit = kGiB / kGranule + alloc::kFewestGranules;
        constexpr std::size_t kMostOfSpace = alloc::kSpaceGranules / kBlockAndUnit;
        std::size_t blocks = 0;
        while (blocks <= alloc::kSpacesOfNode * kMostOfSpace && take(kGiB) != kNoBlock)
            ++blocks;
        // The table of a space can take the room of one block.
        std::size_t const in_space = blocks / alloc::kSpacesOfNode;
        CRUCIBLE_TEST_ASSERT(test, in_space == kMostOfSpace || in_space + 1 == kMostOfSpace);
        CRUCIBLE_TEST_ASSERT(test, blocks == in_space * alloc::kSpacesOfNode && census().blocks == blocks);
        // A small block fits behind the large ones of a space.
        alloc::AddressWord const small = take(3 * kMiB);
        CRUCIBLE_TEST_ASSERT(test, small != kNoBlock);
        give(test, small, 3 * kMiB);
        CRUCIBLE_TEST_ASSERT(test, take(kGiB) == kNoBlock);
        // The heap door goes on with a span.
        using LineBytes = alloc::BlockBytes<64>;
        CRUCIBLE_TEST_ASSERT(
            test, ::foundation::mint_aligned_bytes(test.cap().alloc, LineBytes::constant<kGiB>()).size() == kGiB);
    });
    pass(test, "  each_space_serves: PASSED\n");
}

// Takes a zeroed block of the bytes from the heap door, and reads its last byte.
template <std::size_t Bytes>
void take_from_the_heap_door(TestRunnerCtx const& test) noexcept {
    using LineBytes = alloc::BlockBytes<64>;
    auto const block = ::foundation::mint_aligned_bytes_zeroed(test.cap().alloc, LineBytes::constant<Bytes>());
    CRUCIBLE_TEST_ASSERT(test, *block.view().get(Bytes - 1).expect("the last byte") == 0);
}

void refused_reservation_gives_no_block(TestRunnerCtx const& test) {
    auto const body = [&test](fp::ForkedChild const& forked) noexcept {
        CRUCIBLE_TEST_ASSERT(test, !alloc::process_large_blocks.is_open());
        CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, core::ByteCount{64 * kGiB}).is_ok());
        for (int round = 0; round < 3; ++round)
            CRUCIBLE_TEST_ASSERT(test, take(3 * kMiB) == kNoBlock && !alloc::process_large_blocks.is_open());
        CRUCIBLE_TEST_ASSERT(test, alloc::process_large_blocks.take_zeroed(core::ByteCount{3 * kMiB}) == kNoBlock);
        take_from_the_heap_door<256 * 1024>(test);
        take_from_the_heap_door<3 * kMiB>(test);
    };
    run_child(test, body);
    pass(test, "  refused_reservation_gives_no_block: PASSED\n");
}

// A process with a limit of its data gives some long blocks back, and then it takes a longer one.  The open granules of the
// first ones would still count, so the process gets no spaces, and a span gives its bytes back.
void limited_process_serves_a_block_after_a_burst(TestRunnerCtx const& test) {
    run_child(test, [&test] noexcept {
        using LineBytes = alloc::BlockBytes<64>;
        CRUCIBLE_TEST_ASSERT(test, ::crucible::test::limit_data_of_process(6 * kGiB));
        CRUCIBLE_TEST_ASSERT(test, take(3 * kMiB) == kNoBlock && !alloc::process_large_blocks.is_open());
        auto const take_one = [&test] noexcept {
            return ::foundation::mint_aligned_bytes(test.cap().alloc, LineBytes::constant<kGiB>());
        };
        {
            auto const one = take_one();
            auto const two = take_one();
            auto const three = take_one();
            auto const four = take_one();
        }
        for (int period = 0; period < 4; ++period)
            static_cast<void>(TestPurger::run_period());
        CRUCIBLE_TEST_ASSERT(
            test, ::foundation::try_mint_aligned_bytes(test.cap().alloc, LineBytes::constant<3 * kGiB>()).is_ok());
    });
    pass(test, "  limited_process_serves_a_block_after_a_burst: PASSED\n");
}

// The kernel refuses each map whose bytes are a whole count of 4 GiB.  Only the reservation of the spaces is such a map, and
// the maps of a sanitizer.
void small_address_space_gives_no_block(TestRunnerCtx const& test) {
    auto const body = [&test] noexcept {
        CRUCIBLE_TEST_ASSERT(test, !alloc::process_large_blocks.is_open());
        if (!::crucible::test::filter_call({.call = ::crucible::test::FilteredSyscall::mmap,
                                            .argument = ::crucible::test::CallArgument::second,
                                            .value = 0,
                                            .error = core::some(os::Errno::enomem)}))
            fp::exit_now(test, kNoFilter);
        CRUCIBLE_TEST_ASSERT(test, take(3 * kMiB) == kNoBlock && !alloc::process_large_blocks.is_open());
        take_from_the_heap_door<256 * 1024>(test);
        take_from_the_heap_door<3 * kMiB>(test);
        take_from_the_heap_door<200 * kMiB>(test);
    };
    fp::ChildReport const report =
        fp::wait(fp::spawn_child(test, body).expect("the test starts a child")).expect("the test waits for its child");
    if (report.is_exit_with(kNoFilter)) {
        core::report(core::Sink::Err,
                     "small_address_space_gives_no_block: SKIPPED (the host refuses a filter of the system calls)\n");
        return;
    }
    require_clean_exit(test, report);
    pass(test, "  small_address_space_gives_no_block: PASSED\n");
}

// A block with a word in each of its pages, which no other block of the case has.
struct NamedBlock final {
    alloc::AddressWord first{};
    std::size_t bytes = 0;
    std::uint64_t word = 0;
};
[[nodiscard]] NamedBlock take_named(TestRunnerCtx const& test, std::size_t granules, std::uint64_t word) noexcept {
    NamedBlock const block{take(granules * kGranule), granules * kGranule, word};
    CRUCIBLE_TEST_ASSERT(test, block.first != kNoBlock);
    write_words(test, block.first, block.bytes, kPageBytes, word);
    return block;
}
void give_named(TestRunnerCtx const& test, NamedBlock const& block) noexcept {
    CRUCIBLE_TEST_ASSERT(test, holds_words(test, block.first, block.bytes, kPageBytes, block.word));
    give(test, block.first, block.bytes);
}

// The free blocks at the end of the space are one hole of 575 granules, and the list of its count begins with one of 512.
// So the list does not show the hole that serves 534 granules.
void live_blocks_share_no_granule(TestRunnerCtx const& test) {
    run_child(test, [&test] noexcept {
        NamedBlock const short_one = take_named(test, 512, 1);
        NamedBlock const wall = take_named(test, 50, 2);
        NamedBlock const low = take_named(test, 535, 3);
        NamedBlock const small = take_named(test, 40, 4);
        give_named(test, low);
        give_named(test, small);
        give_named(test, short_one);
        NamedBlock const first = take_named(test, 534, 5);
        NamedBlock const second = take_named(test, 40, 6);
        NamedBlock const third = take_named(test, 600, 7);
        CRUCIBLE_TEST_ASSERT(test, first.first == low.first && census().is_whole && census().blocks == 4);
        for (NamedBlock const& block : core::FixedArray<NamedBlock, 4>{second, third, first, wall})
            give_named(test, block);
        purge_each_free_granule(test);
    });
    pass(test, "  live_blocks_share_no_granule: PASSED\n");
}

// The text of the memory policy of the mapping that starts at the address, such as "prefer (many):0", or no character when
// no mapping starts there.  Complexity: O(n) in the bytes of the file.
[[nodiscard]] core::TextView policy_of_mapping(TestRunnerCtx const& test, std::uint64_t first) noexcept {
    os::read_file(test.cap().io, test.cap().block, "/proc/self/numa_maps", maps_text)
        .expect("the host gives the policies");
    core::TextView rest = maps_text.view();
    while (rest.size() != 0) {
        std::size_t const line_size = core::find(rest, '\n').value_or(rest.size());
        core::TextView const line = rest.prefix_up_to(line_size);
        rest = rest.suffix_after(line_size + 1);
        std::size_t const digits = core::find(line, ' ').value_or(line.size());
        if (core::parse_hex<std::uint64_t>(line.prefix_up_to(digits)).ok() != core::some(first)) continue;
        core::TextView const policy = line.suffix_after(digits + 1);
        // The facts behind the policy have the form "name=value".
        return policy.prefix_up_to(core::find(policy, core::TextView{" anon="}).value_or(policy.size()));
    }
    return core::TextView{};
}

// The process can write the pieces of its blocks.  Each other granule of a space stays closed, so a program that locks
// its memory gets no frame for it.
void space_opens_in_pieces(TestRunnerCtx const& test) {
    run_child(test, [&test] noexcept {
        alloc::AddressWord const small = take(3 * kMiB);
        write_words(test, small, 3 * kMiB, kGranule, 7);
        // The table of the space lies in front of the first block, in the same mapping as the first piece.
        std::uint64_t const base = raw(small);
        auto const range_at = [&test](std::uint64_t address) noexcept {
            return ::crucible::test::record_of_mapping(test, address).expect("a mapping holds the address").range;
        };
        CRUCIBLE_TEST_ASSERT(test, range_at(base).first < base && range_at(base).end == base + kPiece);
        alloc::AddressWord const large = take(200 * kMiB);
        CRUCIBLE_TEST_ASSERT(test, raw(large) == raw(small) + 3 * kMiB);
        // The block needs six more pieces and a part of a seventh one, in one mapping.
        CRUCIBLE_TEST_ASSERT(test, range_at(base).end == base + kPiece);
        CRUCIBLE_TEST_ASSERT(test, range_at(base + kPiece).end == base + 7 * kPiece);
        // Linux 7.2 takes a page of the policy interleave from another node while it frees memory of the one node in it.
        for (std::uint64_t const piece : core::FixedArray<std::uint64_t, 2>{range_at(base).first, base + kPiece})
            CRUCIBLE_TEST_ASSERT(test, core::starts_with(policy_of_mapping(test, piece), core::TextView{"prefer"}));
        write_words(test, large, 200 * kMiB, kGranule, 7);
        CRUCIBLE_TEST_ASSERT(test, holds_words(test, large, 200 * kMiB, kGranule, 7));
        give(test, large, 200 * kMiB);
        CRUCIBLE_TEST_ASSERT(test, range_at(base + kPiece).end == base + 7 * kPiece);
        // The hole at the end of the space is too short, so the next block starts there and opens the rest of its bytes.
        alloc::AddressWord const past = take(256 * kMiB);
        CRUCIBLE_TEST_ASSERT(test, past == large && range_at(base + 7 * kPiece).end == base + 9 * kPiece);
        give(test, past, 256 * kMiB);
        give(test, small, 3 * kMiB);
        CRUCIBLE_TEST_ASSERT(test, census().is_whole && census().blocks == 0 && census().holes == 1);
    });
    pass(test, "  space_opens_in_pieces: PASSED\n");
}

// The kernel can refuse to open a piece, such as in a process with its most mappings.  The take then gives no block and
// keeps no granule, and a block in the open pieces still serves.
void refused_piece_gives_no_block(TestRunnerCtx const& test) {
    auto const body = [&test] noexcept {
        alloc::AddressWord const first = take(3 * kMiB);
        give(test, first, 3 * kMiB);
        constexpr std::uint32_t kReadWrite = os::kProtectReadWrite;
        if (!::crucible::test::filter_call({.call = ::crucible::test::FilteredSyscall::mprotect,
                                            .argument = ::crucible::test::CallArgument::third,
                                            .value = kReadWrite,
                                            .error = core::some(os::Errno::enomem)}))
            fp::exit_now(test, kNoFilter);
        std::size_t const held = alloc::process_held_memory.held().raw();
        CRUCIBLE_TEST_ASSERT(test, take(200 * kMiB) == kNoBlock);
        CRUCIBLE_TEST_ASSERT(test, census().blocks == 0 && census().is_whole);
        CRUCIBLE_TEST_ASSERT(test, alloc::process_held_memory.held().raw() == held);
        CRUCIBLE_TEST_ASSERT(test, take(3 * kMiB) == first);
        write_words(test, first, 3 * kMiB, kPageBytes, 5);
        give(test, first, 3 * kMiB);
        purge_each_free_granule(test);
        CRUCIBLE_TEST_ASSERT(test, alloc::process_held_memory.held().raw() + 3 * kMiB == held);
    };
    fp::ChildReport const report =
        fp::wait(fp::spawn_child(test, body).expect("the test starts a child")).expect("the test waits for its child");
    if (report.is_exit_with(kNoFilter)) {
        core::report(core::Sink::Err,
                     "refused_piece_gives_no_block: SKIPPED (the host refuses a filter of the system calls)\n");
        return;
    }
    require_clean_exit(test, report);
    pass(test, "  refused_piece_gives_no_block: PASSED\n");
}

void busy_space_stops_nobody(TestRunnerCtx const& test) {
    constexpr std::size_t kSpaceBytes = kGranule * alloc::kSpaceGranules;
    run_child(test, [&test] noexcept {
        alloc::AddressWord const own = take(3 * kMiB);
        write_words(test, own, 3 * kMiB, kGranule, 1);
        CRUCIBLE_TEST_ASSERT(test, LargeTesting::hold_space_turn(test.cap(), own, 0));
        alloc::AddressWord const other = take(5 * kMiB);
        CRUCIBLE_TEST_ASSERT(test, other != kNoBlock && raw(other) / kSpaceBytes != raw(own) / kSpaceBytes);
        // The block waits on the stack of the busy space, and the next take there joins it.
        give(test, own, 3 * kMiB);
        CRUCIBLE_TEST_ASSERT(test, census().blocks == 1 && census().returned == 1);
        LargeTesting::end_space_turn(test.cap(), own, 0);
        CRUCIBLE_TEST_ASSERT(test, take(3 * kMiB) == own);
        give(test, own, 3 * kMiB);
        give(test, other, 5 * kMiB);
        CRUCIBLE_TEST_ASSERT(test, census().blocks == 0 && census().is_whole);
    });
    pass(test, "  busy_space_stops_nobody: PASSED\n");
}

// A thread has the turn of the first space for a long time.  The purge gives the pages of the next space back with no wait,
// and the ones of the first space after the end of that turn.
void purge_passes_a_busy_space(TestRunnerCtx const& test) {
    run_child(test, [&test] noexcept {
        constexpr std::size_t kBytes = 8 * kMiB;
        alloc::AddressWord const own = take(kBytes);
        write_words(test, own, kBytes, kPageBytes, 1);
        CRUCIBLE_TEST_ASSERT(test, LargeTesting::hold_space_turn(test.cap(), own, 0));
        alloc::AddressWord const other = take(kBytes);
        write_words(test, other, kBytes, kPageBytes, 1);
        give(test, own, kBytes);
        give(test, other, kBytes);
        std::uint64_t returned = 0;
        for (int period = 0; period < 3; ++period)
            returned += TestPurger::run_period().returned_bytes.raw();
        CRUCIBLE_TEST_ASSERT(test, returned == kBytes);
        LargeTesting::end_space_turn(test.cap(), own, 0);
        for (int period = 0; period < 3; ++period)
            returned += TestPurger::run_period().returned_bytes.raw();
        CRUCIBLE_TEST_ASSERT(test, returned == 2 * kBytes && census().is_whole && census().framed_granules == 0);
    });
    pass(test, "  purge_passes_a_busy_space: PASSED\n");
}

// Takes and gives blocks that hold one word, until the space knows the habit and asks seldom.
void learn_empty_blocks(TestRunnerCtx const& test, std::size_t bytes) noexcept {
    for (int block = 0; block < 100; ++block) {
        alloc::AddressWord const first = take(bytes);
        write_words(test, first, kPageBytes, kPageBytes, 3);
        give(test, first, bytes);
    }
}

// Fills some blocks of the bytes, so that the habit of them turns full.
void learn_full_blocks(TestRunnerCtx const& test, std::size_t bytes) noexcept {
    // A question comes after fewer gives than this.
    for (int step = 0; step < 300; ++step) {
        alloc::AddressWord const block = take(bytes);
        write_words(test, block, bytes, kGranule, 2);
        give(test, block, bytes);
    }
}

// With the first space busy, the blocks of a program come from the second one, and that space learns their habit too.
void each_space_learns_the_habit(TestRunnerCtx const& test) {
    run_child(test, [&test] noexcept {
        constexpr std::size_t kBytes = 24 * kMiB;
        alloc::AddressWord const own = take(3 * kMiB);
        CRUCIBLE_TEST_ASSERT(test, LargeTesting::hold_space_turn(test.cap(), own, 0));
        learn_empty_blocks(test, kBytes);
        CRUCIBLE_TEST_ASSERT(test, census().is_whole && census().slots == 1);
        // The program fills its blocks now, and the slots end.
        learn_full_blocks(test, kBytes);
        alloc::AddressWord const block = take(kBytes);
        CRUCIBLE_TEST_ASSERT(test, census().is_whole && census().slots == 1 && census().holes <= 1);
        give(test, block, kBytes);
        LargeTesting::end_space_turn(test.cap(), own, 0);
    });
    pass(test, "  each_space_learns_the_habit: PASSED\n");
}

// A program with random lengths writes one word into each block.  Its blocks start at the same pages again and again, so
// the later steps take no page fault, and the program holds some pages alone.
void empty_blocks_keep_their_starts(TestRunnerCtx const& test) {
    run_child(test, [&test] noexcept {
        constexpr std::size_t kLive = 8;
        constexpr std::uint32_t kSteps = 600;
        struct Live final {
            alloc::AddressWord first{};
            std::size_t bytes = 0;
        };
        PhiloxStream draws{11};
        core::FixedArray<Live, kLive> live{};
        core::FixedList<std::uint64_t, 64> starts{};
        std::uint64_t end = 0;
        auto const renew = [&](core::Index<kLive> at) noexcept {
            std::size_t const bytes = 3 * kMiB + draws.next_word() % 60 * kMiB;
            live.set(at, Live{take(bytes), bytes});
            write_words(test, live.at(at).first, kPageBytes, kPageBytes, at.raw());
            end = core::max(end, raw(live.at(at).first) + bytes);
        };
        for (core::Index<kLive> const at : core::IndexRange<kLive>{})
            renew(at);
        for (std::uint32_t step = 0; step < kSteps; ++step) {
            auto const at = core::Index<kLive>::mask(draws.next_word());
            CRUCIBLE_TEST_ASSERT(test, holds_words(test, live.at(at).first, kPageBytes, kPageBytes, at.raw()));
            give(test, live.at(at).first, live.at(at).bytes);
            renew(at);
            std::uint64_t const start = raw(live.at(at).first);
            bool is_seen = false;
            for (std::uint64_t const seen : starts)
                is_seen = is_seen || seen == start;
            if (!is_seen) CRUCIBLE_TEST_ASSERT(test, step < kSteps / 2 && starts.append(start).is_ok());
        }
        std::uint64_t base = raw(live.at(core::index<0>()).first);
        for (std::uint64_t const start : starts)
            base = core::min(base, start);
        // One page for each start, and the pages of the table.
        CRUCIBLE_TEST_ASSERT(test, resident_at(test, alloc::AddressWord{base}, end - base) <= 64 * kPageBytes);
        CRUCIBLE_TEST_ASSERT(test, census().is_whole && census().blocks == kLive);
    });
    pass(test, "  empty_blocks_keep_their_starts: PASSED\n");
}

// Two sizes that learn have the early questions of the program.  After them, the first answer of a size still comes at once,
// but the next take of it asks nothing.  So the size keeps its habit of one word, and its full blocks stand in slots too.
void late_size_waits_after_its_first_answer(TestRunnerCtx const& test) {
    run_child(test, [&test] noexcept {
        constexpr std::size_t kBytes = 64 * kMiB;
        learn_empty_blocks(test, 4 * kMiB);
        learn_empty_blocks(test, 16 * kMiB);
        core::FixedList<alloc::AddressWord, 6> blocks{};
        std::uint64_t before = 0;
        for (int count = 0; count < 6; ++count) {
            alloc::AddressWord const block = take(kBytes);
            // The first block can stand on frames of an earlier one.  The second one has its own, and the next take asks
            // about it.
            write_words(test, block, count < 2 ? kPageBytes : kBytes, count < 2 ? kPageBytes : kGranule, 2);
            // An exact place would begin at the end of the block before it.
            CRUCIBLE_TEST_ASSERT(test, raw(block) >= before + 2 * kBytes || count < 3);
            CRUCIBLE_TEST_ASSERT(test, blocks.append(block).is_ok());
            before = raw(block);
        }
        for (alloc::AddressWord const block : blocks)
            give(test, block, kBytes);
        CRUCIBLE_TEST_ASSERT(test, census().blocks == 0 && census().is_whole);
    });
    pass(test, "  late_size_waits_after_its_first_answer: PASSED\n");
}

// A program that leaves its blocks empty writes one long block whole.  A small block then lives in the slot of it, and the
// purge takes the pages behind the small one.
void small_block_holds_its_own_pages(TestRunnerCtx const& test) {
    run_child(test, [&test] noexcept {
        constexpr std::size_t kLong = 128 * kMiB;
        constexpr std::size_t kSmall = 4 * kMiB;
        learn_empty_blocks(test, kLong);
        learn_empty_blocks(test, kSmall);
        alloc::AddressWord const full = take(kLong);
        write_words(test, full, kLong, kPageBytes, 2);
        give(test, full, kLong);
        alloc::AddressWord const small = take(kSmall);
        write_words(test, small, kSmall, kPageBytes, 3);
        CRUCIBLE_TEST_ASSERT(test, small == full && resident_at(test, small, kSmall) >= kLong);
        std::uint64_t const held = alloc::process_held_memory.held().raw();
        static_cast<void>(TestPurger::run_period());
        alloc::PurgeCensus const second = TestPurger::run_period();
        CRUCIBLE_TEST_ASSERT(test, second.returned_bytes.raw() >= kLong - kSmall);
        CRUCIBLE_TEST_ASSERT(test, alloc::process_held_memory.held().raw() + second.returned_bytes.raw() == held);
        CRUCIBLE_TEST_ASSERT(test, resident_at(test, small, kSmall) < 2 * kSmall);
        CRUCIBLE_TEST_ASSERT(test, holds_words(test, small, kSmall, kPageBytes, 3));
        // The room is whole again, and the long block has no old byte behind the small one.
        give(test, small, kSmall);
        alloc::AddressWord const next = alloc::process_large_blocks.take_zeroed(core::ByteCount{kLong});
        CRUCIBLE_TEST_ASSERT(test, next == full && holds_words(test, next, kLong, kPageBytes, 0));
    });
    pass(test, "  small_block_holds_its_own_pages: PASSED\n");
}

// The same small block dies after its size turned full.  It hands on all pages of the slot, its own ones and the ones behind it,
// so each of the next blocks finds a page at each place until all of them have an owner.
void dying_block_hands_on_the_pages_behind_it(TestRunnerCtx const& test) {
    run_child(test, [&test] noexcept {
        constexpr std::size_t kLong = 128 * kMiB;
        constexpr std::size_t kSmall = 8 * kMiB;
        constexpr std::size_t kBlocks = kLong / kSmall;
        learn_empty_blocks(test, kLong);
        learn_empty_blocks(test, kSmall);
        alloc::AddressWord const full = take(kLong);
        write_words(test, full, kLong, kPageBytes, 2);
        give(test, full, kLong);
        alloc::AddressWord const small = take(kSmall);
        CRUCIBLE_TEST_ASSERT(test, small == full && holds_words(test, small, kSmall, kPageBytes, 2));
        learn_full_blocks(test, kSmall);
        // This block has the place of the last one that taught the size, so the next ones get no other page.
        alloc::AddressWord const beside = take(kSmall);
        std::uint64_t const held = alloc::process_held_memory.held().raw();
        give(test, small, kSmall);
        CRUCIBLE_TEST_ASSERT(test, alloc::process_held_memory.held().raw() == held);
        core::FixedArray<alloc::AddressWord, kBlocks> blocks{};
        std::size_t written = 0;
        for (core::Index<kBlocks> const at : core::IndexRange<kBlocks>{}) {
            blocks.set(at, take(kSmall));
            written += count_written_pages(test, blocks.at(at), kSmall);
        }
        CRUCIBLE_TEST_ASSERT(test, written == kLong / kPageBytes);
        CRUCIBLE_TEST_ASSERT(test, alloc::process_held_memory.held().raw() == held);
        for (alloc::AddressWord const block : blocks)
            give(test, block, kSmall);
        give(test, beside, kSmall);
        purge_each_free_granule(test);
    });
    pass(test, "  dying_block_hands_on_the_pages_behind_it: PASSED\n");
}

// The kernel answers no question about a page.  Then each block counts as a full one, so a program that fills its blocks holds
// their frames alone.
void refused_question_keeps_the_exact_places(TestRunnerCtx const& test) {
    auto const body = [&test] noexcept {
        constexpr std::size_t kBytes = 24 * kMiB;
        constexpr std::size_t kLonger = 26 * kMiB;
        constexpr std::size_t kShort = 5 * kMiB;
        if (!::crucible::test::filter_call(
                {.call = ::crucible::test::FilteredSyscall::mincore, .mask = 0, .error = core::some(os::Errno::eperm)}))
            fp::exit_now(test, kNoFilter);
        learn_full_blocks(test, kBytes);
        CRUCIBLE_TEST_ASSERT(test, census().slots == 0 && census().holes == 1);
        alloc::AddressWord const longer = take(kLonger);
        write_words(test, longer, kLonger, kPageBytes, 2);
        alloc::AddressWord const shorter = take(kShort);
        write_words(test, shorter, kShort, kPageBytes, 2);
        CRUCIBLE_TEST_ASSERT(test, census().framed_granules == (kLonger + kShort) / kGranule);
    };
    fp::ChildReport const report =
        fp::wait(fp::spawn_child(test, body).expect("the test starts a child")).expect("the test waits for its child");
    if (report.is_exit_with(kNoFilter)) {
        core::report(core::Sink::Err, "refused_question_keeps_the_exact_places: SKIPPED (the host refuses a filter)\n");
        return;
    }
    require_clean_exit(test, report);
    pass(test, "  refused_question_keeps_the_exact_places: PASSED\n");
}

// A program fills its small blocks and one half of its longer ones.  The longer size learns after some gives and gets a slot,
// and that slot stands at the place that its blocks had.  So no step after the first one needs a new frame.
void half_empty_size_keeps_its_place(TestRunnerCtx const& test) {
    run_child(test, [&test] noexcept {
        constexpr std::size_t kShort = 4 * kMiB;
        constexpr std::size_t kLong = 64 * kMiB;
        std::uint64_t place = 0;
        for (int step = 0; step < 600; ++step) {
            alloc::AddressWord const filled = take(kShort);
            write_words(test, filled, kShort, kGranule, 2);
            alloc::AddressWord const half = take(kLong);
            write_words(test, half, kLong / 2, kGranule, 3);
            if (step == 0) place = raw(half);
            CRUCIBLE_TEST_ASSERT(test, raw(half) == place);
            give(test, filled, kShort);
            give(test, half, kLong);
        }
        // The size did learn, so its block is a slot by now.
        CRUCIBLE_TEST_ASSERT(test, census().slots == 1 && census().is_whole);
    });
    pass(test, "  half_empty_size_keeps_its_place: PASSED\n");
}

// A program writes four fifths of each block, so the size counts as one of three quarters.  A zeroed block in its slot keeps
// the pages that the program writes behind the three quarters, and the next writes need no new page.  The child must learn
// this habit itself, so the case stands before the ones that take blocks in the process of the test.
void zeroed_block_in_a_slot_keeps_the_pages_of_its_program(TestRunnerCtx const& test) {
    run_child(test, [&test] noexcept {
        constexpr std::size_t kBytes = 64 * kMiB;
        constexpr std::size_t kWritten = kBytes / 5 * 4;
        for (int step = 0; step < 60; ++step) {
            alloc::AddressWord const block = take(kBytes);
            write_words(test, block, kWritten, kPageBytes, 6);
            give(test, block, kBytes);
        }
        CRUCIBLE_TEST_ASSERT(test, census().slots != 0 && census().is_whole);
        alloc::AddressWord const block = alloc::process_large_blocks.take_zeroed(core::ByteCount{kBytes});
        std::uint64_t const before = resident_at(test, block, kBytes);
        write_words(test, block, kWritten, kPageBytes, 7);
        CRUCIBLE_TEST_ASSERT(test, resident_at(test, block, kBytes) < before + kMiB);
        CRUCIBLE_TEST_ASSERT(test,
                             holds_words(test, alloc::AddressWord{raw(block) + 8}, kBytes - kPageBytes, kPageBytes, 0));
        give(test, block, kBytes);
    });
    pass(test, "  zeroed_block_in_a_slot_keeps_the_pages_of_its_program: PASSED\n");
}

// A block in a slot can have the bytes of an earlier full block.  The kernel takes the pages behind the written part back,
// so the zeroed block reads zero and has no page there.
void zeroed_block_in_a_slot_has_no_old_page(TestRunnerCtx const& test) {
    run_child(test, [&test] noexcept {
        constexpr std::size_t kBytes = 24 * kMiB;
        learn_empty_blocks(test, kBytes);
        alloc::AddressWord const full = take(kBytes);
        std::uint64_t const empty = resident_at(test, full, kBytes);
        write_words(test, full, kBytes, kPageBytes, 0xA5A5A5A5A5A5A5A5U);
        CRUCIBLE_TEST_ASSERT(test, resident_at(test, full, kBytes) >= empty + kBytes - kPageBytes);
        give(test, full, kBytes);
        CRUCIBLE_TEST_ASSERT(test, census().slots != 0 && census().is_whole);
        alloc::AddressWord const zeroed = alloc::process_large_blocks.take_zeroed(core::ByteCount{kBytes});
        CRUCIBLE_TEST_ASSERT(test, zeroed == full && resident_at(test, full, kBytes) <= empty + kGranule);
        CRUCIBLE_TEST_ASSERT(test, holds_words(test, zeroed, kBytes, 64, 0));
        give(test, zeroed, kBytes);
    });
    pass(test, "  zeroed_block_in_a_slot_has_no_old_page: PASSED\n");
}

// A program with empty blocks begins to fill them.  A block of the time before stands in a slot.  Each page of it has a
// word, and the block goes back when the program fills its blocks.
[[nodiscard]] alloc::AddressWord give_a_full_slot(TestRunnerCtx const& test, std::size_t bytes,
                                                  std::uint64_t word) noexcept {
    std::uint32_t const standing = census().blocks;
    learn_empty_blocks(test, bytes);
    alloc::AddressWord const in_slot = take(bytes);
    write_words(test, in_slot, bytes, kPageBytes, word);
    // The exact places begin with a start that no slot has.
    alloc::AddressWord const first = take(bytes);
    write_words(test, first, bytes, kPageBytes, 2);
    give(test, first, bytes);
    CRUCIBLE_TEST_ASSERT(test, census().slots != 0);
    learn_full_blocks(test, bytes);
    CRUCIBLE_TEST_ASSERT(test, census().blocks == standing + 1 && census().is_whole);
    // The account of the process follows the frames of the space.
    std::size_t const others = alloc::process_held_memory.held().raw() - census().framed_granules * kGranule;
    give(test, in_slot, bytes);
    CRUCIBLE_TEST_ASSERT(test, census().blocks == standing && census().is_whole);
    CRUCIBLE_TEST_ASSERT(test, alloc::process_held_memory.held().raw() == others + census().framed_granules * kGranule);
    return in_slot;
}

void slot_gives_its_pages_to_the_exact_places(TestRunnerCtx const& test) {
    constexpr std::size_t kBytes = 24 * kMiB;
    run_child(test, [&test] noexcept {
        alloc::AddressWord const in_slot = give_a_full_slot(test, kBytes, 0x5151);
        std::size_t const held = alloc::process_held_memory.held().raw();
        // One of the next blocks has the pages with their words, at another address.
        alloc::AddressWord const one = take(kBytes);
        alloc::AddressWord const other = take(kBytes);
        bool const is_one = holds_words(test, one, kBytes, kPageBytes, 0x5151);
        CRUCIBLE_TEST_ASSERT(test, is_one || holds_words(test, other, kBytes, kPageBytes, 0x5151));
        CRUCIBLE_TEST_ASSERT(test, one != in_slot && other != in_slot);
        CRUCIBLE_TEST_ASSERT(test, alloc::process_held_memory.held().raw() == held);
        give(test, one, kBytes);
        give(test, other, kBytes);
        purge_each_free_granule(test);
    });
    pass(test, "  slot_gives_its_pages_to_the_exact_places: PASSED\n");
}

// The pages of a slot with an odd start go to a place with the same offset in 2 MiB, so the kernel moves whole tables.  The
// block that gets them can begin some granules before them.
void moved_pages_keep_their_offset(TestRunnerCtx const& test) {
    constexpr std::size_t kBytes = 24 * kMiB + kGranule;
    constexpr std::size_t kOdd = 2 * kMiB + kGranule;
    run_child(test, [&test] noexcept {
        // The first slot stands behind this block.
        alloc::AddressWord const wall = take(kOdd);
        alloc::AddressWord const in_slot = give_a_full_slot(test, kBytes, 0x6161);
        CRUCIBLE_TEST_ASSERT(test, raw(in_slot) % (2 * kMiB) != 0);
        core::FixedList<alloc::AddressWord, 2> blocks{};
        std::uint64_t moved = 0;
        for (int count = 0; count < 2; ++count) {
            alloc::AddressWord const block = take(kBytes);
            CRUCIBLE_TEST_ASSERT(test, blocks.append(block).is_ok());
            for (std::uint64_t at = 0; at < kBytes && moved == 0; at += kGranule) {
                alloc::AddressWord const granule{raw(block) + at};
                if (holds_words(test, granule, kPageBytes, kPageBytes, 0x6161)) moved = raw(granule);
            }
        }
        CRUCIBLE_TEST_ASSERT(test, moved != 0 && moved % (2 * kMiB) == raw(in_slot) % (2 * kMiB));
        for (alloc::AddressWord const block : blocks)
            give(test, block, kBytes);
        give(test, wall, kOdd);
        CRUCIBLE_TEST_ASSERT(test, census().blocks == 0 && census().is_whole);
    });
    pass(test, "  moved_pages_keep_their_offset: PASSED\n");
}

// A piece of the space ends inside of a room, so two mappings hold the slot there.  One move takes the pages before the
// border and a second one the pages behind it, so the next blocks have each page of the slot.
void slot_over_two_pieces_moves_each_page(TestRunnerCtx const& test) {
    run_child(test, [&test] noexcept {
        constexpr std::size_t kBytes = 24 * kMiB;
        constexpr std::uint64_t kWord = 0x5353;
        constexpr std::size_t kSlots = 64;
        learn_empty_blocks(test, kBytes);
        core::FixedList<alloc::AddressWord, kSlots> others{};
        alloc::AddressWord over{kNoBlock};
        for (std::size_t slot = 0; slot < kSlots; ++slot) {
            alloc::AddressWord const block = take(kBytes);
            auto const record =
                ::crucible::test::record_of_mapping(test, raw(block)).expect("a mapping holds the block");
            if (over == kNoBlock && record.range.end < raw(block) + kBytes) {
                over = block;
            } else {
                CRUCIBLE_TEST_ASSERT(test, others.append(block).is_ok());
            }
        }
        CRUCIBLE_TEST_ASSERT(test, over != kNoBlock);
        write_words(test, over, kBytes, kPageBytes, kWord);
        learn_full_blocks(test, kBytes);
        std::size_t const rest = alloc::process_held_memory.held().raw() - census().framed_granules * kGranule;
        give(test, over, kBytes);
        CRUCIBLE_TEST_ASSERT(test,
                             alloc::process_held_memory.held().raw() == rest + census().framed_granules * kGranule);
        std::size_t moved = 0;
        for (int count = 0; count < 4; ++count) {
            alloc::AddressWord const block = take(kBytes);
            for (std::size_t offset = 0; offset < kBytes; offset += kPageBytes)
                moved +=
                    holds_words(test, alloc::AddressWord{raw(block) + offset}, kPageBytes, kPageBytes, kWord) ? 1U : 0U;
        }
        CRUCIBLE_TEST_ASSERT(test, moved == kBytes / kPageBytes);
        CRUCIBLE_TEST_ASSERT(test, census().is_whole);
    });
    pass(test, "  slot_over_two_pieces_moves_each_page: PASSED\n");
}

// A move with an odd offset leaves a mapping that ends inside of a place for a chunk.  That place gives its frames back to
// the kernel, and the next chunks get the pages of the places behind it.
void moves_go_on_behind_two_mappings(TestRunnerCtx const& test) {
    run_child(test, [&test] noexcept {
        constexpr std::size_t kBytes = 24 * kMiB + kGranule;
        constexpr std::size_t kOdd = 2 * kMiB + kGranule;
        alloc::AddressWord const wall = take(kOdd);
        static_cast<void>(give_a_full_slot(test, kBytes, 0x7171));
        give(test, wall, kOdd);
        // The short blocks fill the holes around the place of the move.  The long ones stand behind them, so more than half of
        // the space is free after their gives, and a chunk gets pages only then.
        constexpr std::size_t kNear = 4;
        constexpr std::size_t kFar = 3;
        core::FixedList<alloc::AddressWord, kNear> near{};
        core::FixedList<alloc::AddressWord, kFar> far{};
        auto const take_full = [&test](std::size_t bytes) noexcept {
            alloc::AddressWord const block = take(bytes);
            write_words(test, block, bytes, kGranule, 2);
            return block;
        };
        for (std::size_t count = 0; count < kNear; ++count)
            CRUCIBLE_TEST_ASSERT(test, near.append(take_full(kBytes)).is_ok());
        for (std::size_t count = 0; count < kFar; ++count)
            CRUCIBLE_TEST_ASSERT(test, far.append(take_full(128 * kMiB)).is_ok());
        for (alloc::AddressWord const block : near)
            give(test, block, kBytes);
        for (alloc::AddressWord const block : far)
            give(test, block, 128 * kMiB);
        std::size_t const others = alloc::process_held_memory.held().raw() - census().framed_granules * kGranule;
        ChunkPlace place{};
        std::uint32_t refused = 0;
        std::uint32_t moved_later = 0;
        for (std::uint32_t framed = census().framed_granules, before = 0; framed != before;) {
            bool const is_moved = place.fill();
            refused += is_moved ? 0U : 1U;
            moved_later += is_moved && refused != 0 ? 1U : 0U;
            before = core::exchange(framed, census().framed_granules);
        }
        // The last search finds no place.
        CRUCIBLE_TEST_ASSERT(test, refused >= 2 && moved_later != 0 && census().is_whole);
        CRUCIBLE_TEST_ASSERT(test,
                             alloc::process_held_memory.held().raw() == others + census().framed_granules * kGranule);
    });
    pass(test, "  moves_go_on_behind_two_mappings: PASSED\n");
}

// A block has words in two parts.  Its slot dies, the first part moves, and the kernel refuses to take the pages behind it.
// The next owner of these granules asks for zero bytes, and it finds no old word.
void refused_drop_behind_a_move_keeps_the_old_runs(TestRunnerCtx const& test) {
    auto const body = [&test] noexcept {
        constexpr std::size_t kBytes = 24 * kMiB;
        constexpr std::size_t kLonger = 40 * kMiB;
        constexpr std::size_t kFirstPart = 100 * kGranule;
        constexpr std::size_t kSecondPart = 250 * kGranule;
        learn_empty_blocks(test, kLonger);
        learn_empty_blocks(test, kBytes);
        alloc::AddressWord const in_slot = take(kBytes);
        write_words(test, in_slot, kFirstPart, kPageBytes, 0x6b6b);
        write_words(test, alloc::AddressWord{raw(in_slot) + kSecondPart}, 50 * kGranule, kPageBytes, 0x6b6b);
        learn_full_blocks(test, kBytes);
        std::size_t const others = alloc::process_held_memory.held().raw() - census().framed_granules * kGranule;
        if (!::crucible::test::refuse_ranges_of(kBytes - kFirstPart)) fp::exit_now(test, kNoFilter);
        give(test, in_slot, kBytes);
        CRUCIBLE_TEST_ASSERT(test, census().is_whole);
        CRUCIBLE_TEST_ASSERT(test,
                             alloc::process_held_memory.held().raw() == others + census().framed_granules * kGranule);
        bool has_place = false;
        for (int count = 0; count < 12; ++count) {
            std::size_t const bytes = count % 2 == 0 ? kBytes : kLonger;
            alloc::AddressWord const block = alloc::process_large_blocks.take_zeroed(core::ByteCount{bytes});
            CRUCIBLE_TEST_ASSERT(test, holds_words(test, block, bytes, kPageBytes, 0));
            has_place = has_place || (raw(block) <= raw(in_slot) && raw(in_slot) < raw(block) + bytes);
        }
        CRUCIBLE_TEST_ASSERT(test, has_place);
    };
    fp::ChildReport const report =
        fp::wait(fp::spawn_child(test, body).expect("the test starts a child")).expect("the test waits for its child");
    if (report.is_exit_with(kNoFilter)) {
        core::report(core::Sink::Err,
                     "refused_drop_behind_a_move_keeps_the_old_runs: SKIPPED (the host refuses a filter)\n");
        return;
    }
    require_clean_exit(test, report);
    pass(test, "  refused_drop_behind_a_move_keeps_the_old_runs: PASSED\n");
}

void refused_move_drops_the_pages_of_a_slot(TestRunnerCtx const& test) {
    constexpr std::size_t kBytes = 24 * kMiB;
    auto const body = [&test] noexcept {
        if (!::crucible::test::refuse_moves(::crucible::test::RefusedPlace::kept)) fp::exit_now(test, kNoFilter);
        alloc::AddressWord const in_slot = give_a_full_slot(test, kBytes, 0x5151);
        // The slot has no page, and no exact place has one of them.
        std::uint64_t const refused = ::crucible::test::last_refused_move().first;
        CRUCIBLE_TEST_ASSERT(test, refused != 0);
        CRUCIBLE_TEST_ASSERT(test, os::kPoisonEndsAccess || holds_words(test, in_slot, kBytes, kPageBytes, 0));
        // The space counts no granule of the refused place as one with a frame, so a zeroed take writes no zero there.
        core::FixedList<alloc::AddressWord, 4> zeroed{};
        bool has_refused_place = false;
        for (int count = 0; count < 4; ++count) {
            alloc::AddressWord const block = alloc::process_large_blocks.take_zeroed(core::ByteCount{kBytes});
            CRUCIBLE_TEST_ASSERT(test, block != in_slot && holds_words(test, block, kBytes, kPageBytes, 0));
            has_refused_place = has_refused_place || (raw(block) <= refused && refused < raw(block) + kBytes);
            CRUCIBLE_TEST_ASSERT(test, zeroed.append(block).is_ok());
        }
        CRUCIBLE_TEST_ASSERT(test, has_refused_place);
        for (alloc::AddressWord const block : zeroed) {
            write_words(test, block, kBytes, kPageBytes, 4);
            give(test, block, kBytes);
        }
        purge_each_free_granule(test);
    };
    fp::ChildReport const report =
        fp::wait(fp::spawn_child(test, body).expect("the test starts a child")).expect("the test waits for its child");
    if (report.is_exit_with(kNoFilter)) {
        core::report(core::Sink::Err, "refused_move_drops_the_pages_of_a_slot: SKIPPED (the host refuses a filter)\n");
        return;
    }
    require_clean_exit(test, report);
    pass(test, "  refused_move_drops_the_pages_of_a_slot: PASSED\n");
}

// The kernel refuses to open more granules, as for a process at a limit of its commits.  The rooms behind the blocks are
// open and hold nothing, so they serve the next blocks.
void refused_growth_ends_the_rooms(TestRunnerCtx const& test) {
    auto const body = [&test] noexcept {
        constexpr std::size_t kBytes = 8 * kMiB;
        constexpr std::uint32_t kMost = 1024;
        // A room has 128 MiB, so the room of one block serves sixteen of them.
        constexpr std::uint32_t kEarly = 4;
        constexpr std::uint32_t kInRoom = 16;
        learn_empty_blocks(test, kBytes);
        core::FixedList<alloc::AddressWord, kMost> blocks{};
        auto const hold = [&test, &blocks](alloc::AddressWord block) noexcept {
            write_words(test, block, kBytes, kBytes / 4, blocks.size());
            CRUCIBLE_TEST_ASSERT(test, blocks.append(block).is_ok());
        };
        auto const hold_each_block = [&blocks, &hold] noexcept {
            for (alloc::AddressWord block = take(kBytes); block != kNoBlock && blocks.size() + 1 != kMost;
                 block = take(kBytes))
                hold(block);
        };
        core::FixedList<alloc::AddressWord, kEarly> early{};
        for (std::uint32_t block = 0; block < kEarly; ++block)
            CRUCIBLE_TEST_ASSERT(test, early.append(take(kBytes)).is_ok());
        if (!::crucible::test::filter_call({.call = ::crucible::test::FilteredSyscall::mprotect,
                                            .argument = ::crucible::test::CallArgument::third,
                                            .value = os::kProtectReadWrite,
                                            .error = core::some(os::Errno::enomem)}))
            fp::exit_now(test, kNoFilter);
        hold_each_block();
        std::size_t const before = blocks.size();
        CRUCIBLE_TEST_ASSERT(test, census().is_whole && census().slots == 0 && take(kBytes) == kNoBlock);
        for (alloc::AddressWord const block : early)
            give(test, block, kBytes);
        CRUCIBLE_TEST_ASSERT(test, census().is_whole && census().slots == 0);
        hold_each_block();
        // The first block can stand in the slot of the learning, which has no room behind it.
        CRUCIBLE_TEST_ASSERT(test, blocks.size() >= before + (kEarly - 1) * kInRoom && census().is_whole);
        std::uint64_t name = 0;
        for (alloc::AddressWord const block : blocks) {
            CRUCIBLE_TEST_ASSERT(test, holds_words(test, block, kBytes, kBytes / 4, name++));
            give(test, block, kBytes);
        }
        CRUCIBLE_TEST_ASSERT(test, census().is_whole && census().blocks <= 1 && census().slots == 0);
    };
    fp::ChildReport const report =
        fp::wait(fp::spawn_child(test, body).expect("the test starts a child")).expect("the test waits for its child");
    if (report.is_exit_with(kNoFilter)) {
        core::report(core::Sink::Err,
                     "refused_growth_ends_the_rooms: SKIPPED (the host refuses a filter of the system calls)\n");
        return;
    }
    require_clean_exit(test, report);
    pass(test, "  refused_growth_ends_the_rooms: PASSED\n");
}

// A thread frees a block, and the kernel moves it to another node.  The next block stands in the memory of the first one,
// also when it is longer.  A hole with too few frames, and one that the purge emptied, leaves the block in its own node.
void moved_thread_takes_the_memory_that_it_freed(TestRunnerCtx const& test) {
    constexpr std::size_t kNodeBytes = kGranule * alloc::kSpaceGranules * alloc::kSpacesOfNode;
    constexpr std::uint32_t kFirstNode = 5;
    constexpr std::uint32_t kSecondNode = kFirstNode + 1;
    run_child(test, [&test] noexcept {
        // Each granule of a block has a word, so its memory is worth a take on another node.
        auto const take_on = [&test](std::uint32_t node, std::size_t bytes) noexcept {
            alloc::AddressWord const block = LargeTesting::take_large_on(test.cap(), node, core::ByteCount{bytes});
            write_words(test, block, bytes, kGranule, 9);
            return block;
        };
        alloc::AddressWord const small = take(3 * kMiB);
        write_words(test, small, 3 * kMiB, kGranule, 9);
        give(test, small, 3 * kMiB);
        alloc::AddressWord const first = take_on(kFirstNode, 64 * kMiB);
        // A second block behind it, so the hole of the first one is not the end of the space.  The free 3 MiB of the node of
        // this thread covers too little of it.
        alloc::AddressWord const behind = take_on(kFirstNode, 8 * kMiB);
        give(test, first, 64 * kMiB);
        std::uint32_t const framed = census().framed_granules;
        alloc::AddressWord const moved = take_on(kSecondNode, 48 * kMiB);
        CRUCIBLE_TEST_ASSERT(test, moved == first && census().framed_granules == framed);
        give(test, moved, 48 * kMiB);
        give(test, behind, 8 * kMiB);
        // The free end has 72 MiB, and the block gets 8 MiB more.
        alloc::AddressWord const longer = take_on(kSecondNode, 80 * kMiB);
        CRUCIBLE_TEST_ASSERT(test, longer == first && census().framed_granules == framed + 8 * kMiB / kGranule);
        give(test, longer, 80 * kMiB);
        purge_each_free_granule(test);
        // The first block of each node has the same place in the spaces of its node.  The order of the nodes depends on the
        // one of the first take.
        alloc::AddressWord const later = take_on(kSecondNode, 48 * kMiB);
        CRUCIBLE_TEST_ASSERT(test, later != first && (raw(later) - raw(first)) % kNodeBytes == 0);
        give(test, later, 48 * kMiB);
        // These 48 MiB cover less than half of the block.
        alloc::AddressWord const larger = take_on(kFirstNode, 160 * kMiB);
        CRUCIBLE_TEST_ASSERT(test, larger == first);
        give(test, larger, 160 * kMiB);
    });
    pass(test, "  moved_thread_takes_the_memory_that_it_freed: PASSED\n");
}

void refused_place_counts_its_pages_again(TestRunnerCtx const& test) {
    run_child(test, [&test] noexcept {
        constexpr std::size_t kBytes = 4 * kMiB;
        constexpr std::size_t kSmaller = 3 * kMiB;
        constexpr std::uint32_t kOtherNode = 6;
        purge_each_free_granule(test);
        alloc::AddressWord const first = take(kBytes);
        write_words(test, first, kBytes, kPageBytes, 0x11);
        // The wall keeps the hole of the block at the count of the block.
        alloc::AddressWord const wall = take(kBytes + kGranule);
        give(test, first, kBytes);
        for (int period = 0; period < 3; ++period)
            static_cast<void>(TestPurger::run_period());
        alloc::AddressWord const beside = LargeTesting::take_large_on(test.cap(), kOtherNode, core::ByteCount{kBytes});
        CRUCIBLE_TEST_ASSERT(test, beside != kNoBlock && beside != first);
        std::size_t const held = alloc::process_held_memory.held().raw();
        CRUCIBLE_TEST_ASSERT(test, take(kBytes) == first);
        CRUCIBLE_TEST_ASSERT(test, alloc::process_held_memory.held().raw() == held + kBytes);
        write_words(test, first, kBytes, kPageBytes, 0x22);
        give(test, first, kBytes);
        CRUCIBLE_TEST_ASSERT(test, alloc::process_large_blocks.take_zeroed(core::ByteCount{kSmaller}) == first);
        CRUCIBLE_TEST_ASSERT(test, holds_words(test, first, kSmaller, kPageBytes, 0));
        give(test, first, kSmaller);
        give(test, beside, kBytes);
        give(test, wall, kBytes + kGranule);
        purge_each_free_granule(test);
        // Only the page of the table stays.
        CRUCIBLE_TEST_ASSERT(test, resident_at(test, first, kBytes) <= kGranule);
    });
    pass(test, "  refused_place_counts_its_pages_again: PASSED\n");
}

void fork_beside_the_start_of_the_reservation(TestRunnerCtx const& test) {
    run_child(test, [&test] noexcept {
        CRUCIBLE_TEST_ASSERT(test, LargeTesting::leave_range_start(test.cap()));
        run_child(test, [&test] noexcept {
            alloc::AddressWord const block = take(3 * kMiB);
            CRUCIBLE_TEST_ASSERT(test, block != kNoBlock && alloc::process_large_blocks.is_open());
            write_words(test, block, 3 * kMiB, kPageBytes, 5);
            give(test, block, 3 * kMiB);
        });
        CRUCIBLE_TEST_ASSERT(test, !alloc::process_large_blocks.is_open());
    });
    pass(test, "  fork_beside_the_start_of_the_reservation: PASSED\n");
}

// A signal handler takes blocks while its own thread makes the reservation.  The heap door serves it, as with no spaces, and
// the blocks after the start come from the spaces.
void take_inside_the_start_gets_a_span(TestRunnerCtx const& test) {
    run_child(test, [&test] noexcept {
        CRUCIBLE_TEST_ASSERT(test, LargeTesting::leave_range_start(test.cap()));
        CRUCIBLE_TEST_ASSERT(test, take(3 * kMiB) == kNoBlock && !alloc::process_large_blocks.is_open());
        take_from_the_heap_door<3 * kMiB>(test);
        take_from_the_heap_door<200 * kMiB>(test);
        CRUCIBLE_TEST_ASSERT(test, LargeTesting::take_back_range_start(test.cap()));
        alloc::AddressWord const block = take(3 * kMiB);
        CRUCIBLE_TEST_ASSERT(test, block != kNoBlock && alloc::process_large_blocks.is_open());
        give(test, block, 3 * kMiB);
    });
    pass(test, "  take_inside_the_start_gets_a_span: PASSED\n");
}

// The fork of a signal handler between two turns of its thread, while another thread has the turn.
struct ForkBetweenTurns final {
    alloc::AddressWord block{0};
    bool is_armed = false;
    bool is_child = false;

    // The one fork of the process.  The handler runs on the thread that reads it.
    [[nodiscard]] static ForkBetweenTurns& of_process() noexcept {
        static constinit ForkBetweenTurns fork{};
        return fork;
    }
    static void run() noexcept {
        ForkBetweenTurns& own = of_process();
        if (!own.is_armed) return;
        own.is_armed = false;
        TestRunnerCtx const test = context_of_test();
        CRUCIBLE_TEST_ASSERT(test, LargeTesting::hold_space_turn(test.cap(), own.block, 0));
        MiddleFork const end = fork_in_the_middle();
        own.is_child = end.is_child;
        if (own.is_child) return;
        LargeTesting::end_space_turn(test.cap(), own.block, 0);
        CRUCIBLE_TEST_ASSERT(test, end.status_of_child == 0);
    }
};

// The work that has the fork between its two turns.
enum class ForkedWork : std::uint8_t {
    move_of_a_slot,
    move_for_a_chunk,
    step_of_the_purge
};

// The child goes on behind the handler.  The thread with the turn does not run there, so the work ends with no turn, and the
// next spaces serve the child.
void fork_between_two_turns(TestRunnerCtx const& test) {
    constexpr std::size_t kBytes = 24 * kMiB;
    for (ForkedWork const work : core::FixedArray<ForkedWork, 3>{
             ForkedWork::move_of_a_slot, ForkedWork::move_for_a_chunk, ForkedWork::step_of_the_purge}) {
        auto const body = [&test, work] noexcept {
            ForkBetweenTurns& fork = ForkBetweenTurns::of_process();
            if (work == ForkedWork::move_of_a_slot) learn_empty_blocks(test, kBytes);
            ChunkPlace place{};
            alloc::AddressWord const block = take(kBytes);
            write_words(test, block, kBytes, kPageBytes, 7);
            if (work == ForkedWork::move_of_a_slot) {
                learn_full_blocks(test, kBytes);
            } else {
                give(test, block, kBytes);
            }
            if (!::crucible::test::refuse_moves_after<&ForkBetweenTurns::run>()) fp::exit_now(test, kNoFilter);
            fork.block = block;
            fork.is_armed = true;
            switch (work) {
                case ForkedWork::move_of_a_slot:
                    give(test, block, kBytes);
                    break;
                case ForkedWork::move_for_a_chunk:
                    CRUCIBLE_TEST_ASSERT(test, !place.fill());
                    break;
                case ForkedWork::step_of_the_purge:
                    static_cast<void>(TestPurger::run_period());
                    static_cast<void>(LargeTesting::with_open_purge(test.cap(), ForkBetweenTurns::run));
                    break;
                default:
                    ::foundation::core::unreachable();
            }
            CRUCIBLE_TEST_ASSERT(test, !fork.is_armed);
            if (!fork.is_child) {
                CRUCIBLE_TEST_ASSERT(test, census().is_whole);
                return;
            }
            alloc::AddressWord const other = take(3 * kMiB);
            CRUCIBLE_TEST_ASSERT(test, other != kNoBlock);
            give(test, other, 3 * kMiB);
            static_cast<void>(TestPurger::run_period());
            take_from_the_heap_door<3 * kMiB>(test);
            fp::exit_now(test, 0);
        };
        fp::ChildReport const report = fp::wait(fp::spawn_child(test, body).expect("the test starts a child"))
                                           .expect("the test waits for its child");
        if (report.is_exit_with(kNoFilter)) {
            core::report(core::Sink::Err, "fork_between_two_turns: SKIPPED (the host refuses a filter)\n");
            return;
        }
        require_clean_exit(test, report);
    }
    pass(test, "  fork_between_two_turns: PASSED\n");
}

void fork_in_a_turn(TestRunnerCtx const& test) {
    constexpr std::size_t kSpaceBytes = kGranule * alloc::kSpaceGranules;
    run_child(test, [&test] noexcept {
        alloc::AddressWord const own = take(3 * kMiB);
        write_words(test, own, 3 * kMiB, kPageBytes, 4);
        CRUCIBLE_TEST_ASSERT(test, LargeTesting::hold_space_turn(test.cap(), own, 0));
        run_child(test, [&test, own] noexcept {
            alloc::AddressWord const other = take(5 * kMiB);
            CRUCIBLE_TEST_ASSERT(test, other != kNoBlock && raw(other) / kSpaceBytes != raw(own) / kSpaceBytes);
            CRUCIBLE_TEST_ASSERT(test, holds_words(test, own, 3 * kMiB, kPageBytes, 4));
            give(test, own, 3 * kMiB);
            give(test, other, 5 * kMiB);
            // The purge passes over the space with no turn.
            static_cast<void>(TestPurger::run_period());
            CRUCIBLE_TEST_ASSERT(test, take(5 * kMiB) == other);
        });
        for (std::uint32_t space = 1; space != alloc::kSpacesOfNode; ++space)
            CRUCIBLE_TEST_ASSERT(test, LargeTesting::hold_space_turn(test.cap(), own, space));
        run_child(test, [&test] noexcept {
            CRUCIBLE_TEST_ASSERT(test, take(3 * kMiB) == kNoBlock);
            take_from_the_heap_door<256 * 1024>(test);
            take_from_the_heap_door<3 * kMiB>(test);
        });
    });
    pass(test, "  fork_in_a_turn: PASSED\n");
}

[[nodiscard]] bool overlaps(alloc::AddressWord left, std::size_t left_bytes, alloc::AddressWord right,
                            std::size_t right_bytes) noexcept {
    return raw(left) < raw(right) + right_bytes && raw(right) < raw(left) + left_bytes;
}

void fork_in_a_step_of_the_purge(TestRunnerCtx const& test) {
    constexpr std::size_t kLowBytes = 20 * kMiB;
    constexpr std::size_t kHighBytes = 40 * kMiB;
    constexpr std::size_t kCallBytes = alloc::kLargePurgeGranules * kGranule;
    run_child(test, [&test] noexcept {
        // A call takes the first due granules, so no block of a case before this one can have pages.
        purge_each_free_granule(test);
        alloc::AddressWord const low = take(kLowBytes);
        alloc::AddressWord const high = take(kHighBytes);
        CRUCIBLE_TEST_ASSERT(test, raw(high) == raw(low) + kLowBytes);
        write_words(test, low, kLowBytes, kPageBytes, 9);
        write_words(test, high, kHighBytes, kPageBytes, 9);
        give(test, low, kLowBytes);
        give(test, high, kHighBytes);
        CRUCIBLE_TEST_ASSERT(test, TestPurger::run_period().purged_granules.raw() == 0);
        // The call has the first 32 MiB of the 60 MiB.
        std::size_t const granules = LargeTesting::with_open_purge(test.cap(), [&] noexcept {
            run_child(test, [&] noexcept {
                alloc::AddressWord const other = take(kLowBytes);
                CRUCIBLE_TEST_ASSERT(test, other != kNoBlock && !overlaps(other, kLowBytes, low, kCallBytes));
                write_words(test, other, kLowBytes, kPageBytes, 11);
                // The purge of the child asks again for the granules of the call, because its pages are its own.
                for (int period = 0; period < 3; ++period)
                    static_cast<void>(TestPurger::run_period());
                CRUCIBLE_TEST_ASSERT(test, census().framed_granules == kLowBytes / kGranule && census().is_whole);
                CRUCIBLE_TEST_ASSERT(test, holds_words(test, other, kLowBytes, kPageBytes, 11));
                give(test, other, kLowBytes);
                CRUCIBLE_TEST_ASSERT(test, take(kHighBytes) == high);
                CRUCIBLE_TEST_ASSERT(test, holds_words(test, high, kHighBytes, kPageBytes, 0));
            });
        });
        CRUCIBLE_TEST_ASSERT(test, granules == alloc::kLargePurgeGranules);
        CRUCIBLE_TEST_ASSERT(test, take(kLowBytes) == low && take(kHighBytes) == high);
        CRUCIBLE_TEST_ASSERT(test, holds_words(test, low, kCallBytes, kPageBytes, 0));
        CRUCIBLE_TEST_ASSERT(test, holds_words(test, alloc::AddressWord{raw(low) + kCallBytes},
                                               kLowBytes + kHighBytes - kCallBytes, kPageBytes, 9));
    });
    pass(test, "  fork_in_a_step_of_the_purge: PASSED\n");
}

constexpr std::size_t kMostLive = 6;

// What a take can answer beside a fork: a child can find each turn of its node cut off.
enum class NoSpace : std::uint8_t {
    ends_the_test,
    is_possible,
};

// Takes, writes, reads and gives blocks.  The first word of each granule holds the name of the thread and of the block,
// so a second owner of a granule changes it.
void churn_blocks(TestRunnerCtx const& test, std::uint64_t name, std::size_t steps, NoSpace no_space) noexcept {
    PhiloxStream draws{name};
    struct Live final {
        std::uint64_t first = 0;
        std::uint64_t bytes = 0;
        std::uint64_t word = 0;
    };
    core::FixedList<Live, kMostLive> live{};
    auto const end_last = [&test, &live] noexcept {
        Live const block = live.take_last().expect("the list holds a block");
        CRUCIBLE_TEST_ASSERT(test,
                             holds_words(test, alloc::AddressWord{block.first}, block.bytes, kGranule, block.word));
        give(test, alloc::AddressWord{block.first}, block.bytes);
    };
    for (std::size_t step = 0; step < steps; ++step) {
        if (live.size() < kMostLive && draws.next_word() % 3 != 0) {
            std::size_t const bytes = 2 * kMiB + 1 + draws.next_word() % (std::uint32_t{6} << 20);
            alloc::AddressWord const block = take(bytes);
            if (block == kNoBlock) {
                CRUCIBLE_TEST_ASSERT(test, no_space == NoSpace::is_possible);
                continue;
            }
            std::uint64_t const word = name << 32 | step;
            write_words(test, block, bytes, kGranule, word);
            static_cast<void>(live.append(Live{raw(block), bytes, word}).expect("the test above found room"));
        } else {
            while (live.size() != 0)
                end_last();
        }
    }
    while (live.size() != 0)
        end_last();
}

constinit core::Atomic<std::uint32_t> is_end_due{0};
constinit core::Atomic<std::uint32_t> threads_open{0};

struct Churner final {
    std::uint64_t name = 0;

    void operator()() const noexcept {
        static_cast<void>(threads_open.fetch_add_acq_rel(1));
        while (is_end_due.load_acquire() == 0)
            churn_blocks(context_of_test(), name, 200, NoSpace::ends_the_test);
    }
};

struct BusyPurger final {
    void operator()() const noexcept {
        static_cast<void>(threads_open.fetch_add_acq_rel(1));
        while (is_end_due.load_acquire() == 0)
            static_cast<void>(TestPurger::run_period());
    }
};

// Each fork of this thread, while the other threads are in the middle of their calls.
// Moves pages into its chunk again and again, and requires that nobody else writes them after the move.
void fill_a_chunk(TestRunnerCtx const& test, ChunkPlace& place, std::uint64_t word) noexcept {
    if (!place.fill()) return;
    write_words(test, place.first(), kChunk, kPageBytes, word);
    CRUCIBLE_TEST_ASSERT(test, holds_words(test, place.first(), kChunk, kPageBytes, word));
}

struct ChunkFiller final {
    void operator()() const noexcept {
        TestRunnerCtx const test = context_of_test();
        ChunkPlace place{};
        static_cast<void>(threads_open.fetch_add_acq_rel(1));
        for (std::uint64_t round = 1; is_end_due.load_acquire() == 0; ++round) {
            fill_a_chunk(test, place, round);
            // The process makes only so many moves, and this thread leaves some of them to the children.
            for (int look = 0; look < 20000 && is_end_due.load_acquire() == 0; ++look)
                CRUCIBLE_SPIN_PAUSE;
        }
    }
};

struct Forker final {
    void operator()() const noexcept {
        constexpr std::uint64_t kForks = 40;
        TestRunnerCtx const test = context_of_test();
        while (threads_open.load_acquire() != 6)
            CRUCIBLE_SPIN_PAUSE;
        for (std::uint64_t fork = 0; fork < kForks; ++fork) {
            run_child(test, [&test, fork] noexcept {
                churn_blocks(test, 100 + fork, 60, NoSpace::is_possible);
                // The purger of the parent does not run here, so the child is its own one.
                for (int period = 0; period < 3; ++period)
                    static_cast<void>(TestPurger::run_period());
                churn_blocks(test, 200 + fork, 60, NoSpace::is_possible);
                ChunkPlace place{};
                fill_a_chunk(test, place, fork);
                churn_blocks(test, 300 + fork, 60, NoSpace::is_possible);
            });
        }
        is_end_due.store_release(1);
    }
};

void forks_beside_busy_threads(TestRunnerCtx const& test) {
    // The first large block starts the allocator and the spaces.  The child of a fork in the middle of the one start ends, and
    // a take beside a long second one gets no block from the spaces.  So this block comes before the threads.
    give(test, take(3 * kMiB), 3 * kMiB);
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::run_joined_raw_probe(bg, test, "the threads share the large blocks of the process on purpose",
                                         ::fixy::thread::ThreadOptions{}, Churner{1}, Churner{2}, Churner{3},
                                         Churner{4}, BusyPurger{}, ChunkFiller{}, Forker{})
        .expect("the host starts the threads of the case");
    // The pass joins each block that still waits on a stack.
    purge_each_free_granule(test);
    pass(test, "  forks_beside_busy_threads: PASSED\n");
}

// True when the test runs under qemu-user, which takes a limit of the address space and
// ignores it.
constexpr bool kIsUnderEmulator = CRUCIBLE_TEST_UNDER_EMULATOR != 0;

void test_starts() noexcept {
    TestRunnerCtx const test = context_of_test();
    // The cases of the start of the reservation come first, because each one needs closed spaces.
    if (kIsUnderEmulator) {
        core::report(core::Sink::Err,
                     "refused_reservation_gives_no_block, limited_process_serves_a_block_after_a_burst, "
                     "limit_of_the_address_space_ends_the_moves and limit_of_the_data_ends_the_moves: SKIPPED "
                     "(qemu-user ignores the two limits)\n");
    } else {
        refused_reservation_gives_no_block(test);
        limit_of_the_address_space_ends_the_moves(test);
        if constexpr (::crucible::test::kHasMapsOfSanitizer) {
            core::report(core::Sink::Err,
                         "limited_process_serves_a_block_after_a_burst, small_address_space_gives_no_block and "
                         "limit_of_the_data_ends_the_moves: SKIPPED (the sanitizer maps memory of its own)\n");
        } else {
            limited_process_serves_a_block_after_a_burst(test);
            small_address_space_gives_no_block(test);
            limit_of_the_data_ends_the_moves(test);
        }
    }
    live_blocks_share_no_granule(test);
    purge_ends_behind_a_longer_block(test);
    fork_beside_the_start_of_the_reservation(test);
    space_opens_in_pieces(test);
    refused_piece_gives_no_block(test);
    busy_space_stops_nobody(test);
    each_space_learns_the_habit(test);
    purge_passes_a_busy_space(test);
    moved_thread_takes_the_memory_that_it_freed(test);
    refused_place_counts_its_pages_again(test);
}
void test_slots() noexcept {
    TestRunnerCtx const test = context_of_test();
    empty_blocks_keep_their_starts(test);
    zeroed_block_in_a_slot_has_no_old_page(test);
    zeroed_block_in_a_slot_keeps_the_pages_of_its_program(test);
    refused_growth_ends_the_rooms(test);
    late_size_waits_after_its_first_answer(test);
    half_empty_size_keeps_its_place(test);
    small_block_holds_its_own_pages(test);
    dying_block_hands_on_the_pages_behind_it(test);
    refused_question_keeps_the_exact_places(test);
    slot_gives_its_pages_to_the_exact_places(test);
    moved_pages_keep_their_offset(test);
    slot_over_two_pieces_moves_each_page(test);
    moves_go_on_behind_two_mappings(test);
    refused_drop_behind_a_move_keeps_the_old_runs(test);
    refused_move_drops_the_pages_of_a_slot(test);
}
void test_forks() noexcept {
    TestRunnerCtx const test = context_of_test();
    fork_in_a_turn(test);
    each_space_serves(test);
    fork_between_two_turns(test);
    take_inside_the_start_gets_a_span(test);
    fork_in_a_step_of_the_purge(test);
}
void test_pages() noexcept {
    TestRunnerCtx const test = context_of_test();
    zeroed_block_reads_zero(test);
    idle_block_gives_its_pages_back(test);
    refused_pages_stay(test);
    chunk_gets_the_pages_of_a_free_block(test);
    worst_order_adds_two_mappings(test);
    refused_move_ends_the_moves(test);
    // This case writes one page of each block.  So it comes last, because the blocks after it get slots.
    blocks_start_at_granules(test);
}

// Runs the cases on a thread that stays on the CPU of the caller.  A take asks a space of the node of its thread, and each
// child of a fork stays on that CPU too.
template <auto Cases>
void run_on_one_cpu(TestRunnerCtx const& test) {
    ::foundation::algebra::lattices::AffinityMask const one_cpu =
        ::foundation::algebra::lattices::mask_of_cpu(
            ::fixy::sched::read_current_cpu(test).expect("the kernel gives the CPU of this thread"))
            .expect("the CPU of this thread has a mask");
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{.affinity = one_cpu}, []() noexcept {
        Cases();
    }).expect("the host starts the thread of the test");
}

}  // namespace

int main() {
    TestRunnerCtx const test = context_of_test();
    ::crucible::test::TestPart part{};
    if (part.runs("starts")) run_on_one_cpu<&test_starts>(test);
    if (part.runs("slots")) run_on_one_cpu<&test_slots>(test);
    if (part.runs("forks")) {
        run_on_one_cpu<&test_forks>(test);
        forks_beside_busy_threads(test);
    }
    if (part.runs("pages")) run_on_one_cpu<&test_pages>(test);
    part.expect_some();
    pass(test, "test_alloc_large_blocks: PASSED\n");
    return 0;
}
