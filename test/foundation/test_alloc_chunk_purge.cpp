// The purge of the dirty chunks of a chunk source (the purge of
// foundation/alloc/Window.h).
//
//   - A released chunk waits one generation: the first purge keeps it dirty,
//     the second gives its pages back and makes it purged.  A purge here is
//     the steps of one generation up to its flip.  The take of the
//     purged chunk ends its life, and the chunk reads zero.
//   - A fresh chunk and a purged one start with each unit clean, and a dirty one
//     with none.
//   - Adjacent dirty chunks of one step go back in one run, also from two
//     nodes, and a gap starts a new run.
//   - A run at the start of an extent and a run at its end each go back, and a
//     run stops at the guard chunk of the extent.
//   - Two runs of one step go back in one call of the kernel.  When the kernel refuses one run of a
//     step and takes the others, only the chunks of that run stay dirty.
//   - A node with 200 dirty chunks goes back whole, in many steps, and the
//     takes give each chunk again.
//   - One step gives back at most 32 MiB and carries the rest, for one long
//     run and for many short ones.  The step that ends the pass flips.
//   - In a table of more chunks than one step reads, the next step goes on
//     where the last one stopped.  A chunk that goes dirty in the middle of a
//     pass waits for the next one.
//   - A purge keeps the order in which the takes give the chunks, also for a
//     take between two steps, and for groups of rising and of falling index.
//   - A refused decommit keeps each chunk of its run dirty, the census counts
//     it, and the next purge gives the chunks back once the kernel takes them.
//     The chunks keep their places on the stack.
//   - Each refusal doubles the flips that a chunk waits before the next try,
//     the purges between skip it with no call, and the purge that the kernel
//     takes clears its count.
//   - A child of a fork in the middle of a step takes the place of that
//     step, and a second step of one process ends it.
//   - Four threads send chunks through the stacks while a fifth purges.  Each
//     take ends one life, so the generations of the chunks sum to the takes.
//     Each thread finds its own mark in its chunk, also when the kernel refuses
//     each second purge.  A thread that finds no chunk parks until one can be
//     back.  The tsan preset runs it with no suppression.  The search over each
//     order of the threads is test/model/test_model_chunks_at_rest.cpp.

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/alloc/Window.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/os/ChunkSourceTesting.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Immortal.h>
#include <foundation/core/Report.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Fork.h>
#include <foundation/os/KernelFloor.h>
#include <foundation/os/NumaNode.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "../filtered_call.h"
#include "limited_child.h"

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace fp = ::fixy::process;
namespace os = ::foundation::os;

using ::fixy::TestRunnerCtx;
using ::fixy::check::expect_dies;
using ::fixy::check::pass;

constexpr std::size_t kWindowBytes = std::size_t{4} << 30;
constexpr std::uint8_t kMark = 0x5a;
constexpr std::uint32_t kManyChunks = 200;
constexpr std::uint32_t kCycles = 500;
constexpr std::uint32_t kCyclers = 4;
constexpr std::uint32_t kPurges = 200;

inline constexpr os::NumaNodeId kNodeZero{core::Index<os::kMaxNumaNodes>{core::StaticIndex<0>{}}};
inline constexpr os::NumaNodeId kNodeOne = os::NumaNodeId::constant<1>();

[[nodiscard]] alloc::Window reserve_test_window(std::size_t bytes = kWindowBytes) noexcept {
    alloc::WindowDiagnostic diagnostic{};
    return alloc::reserve_window(os::ReserveCap{bytes}, core::to(diagnostic))
        .expect("the ladder gives a window of the bytes of the cap");
}

// The start of the next chunk of the source for the heap.
[[nodiscard]] alloc::OwnedChunk start_next_chunk(alloc::ChunkSource& source, alloc::HeapId heap) noexcept {
    alloc::ClaimedChunk claim = source.claim_chunk().expect("the window of the test holds a chunk");
    return source.start_chunk(std::move(claim), alloc::owner_entry_of(heap));
}

[[nodiscard]] alloc::ChunkOwner owner_of_test() noexcept { return alloc::owner_entry_of(alloc::HeapId{3}); }

// The one purger of the sources of the test.  Each test holds its source
// alone, and one thread of a test purges it, so the purger makes the proof
// of the one purger at each purge (the purge of foundation/alloc/Window.h).
class TestPurger final {
public:
    // One step of the purge.
    [[nodiscard]] static alloc::PurgeStep step(alloc::ChunkSource& source) noexcept {
        alloc::ChunkPurgeWriter<TestPurger> const writer{};
        return source.purge_step(writer);
    }

    // The steps of one generation up to its flip, and the sum of their
    // censuses.
    [[nodiscard]] static alloc::PurgeCensus purge(alloc::ChunkSource& source) noexcept {
        alloc::PurgeStep one = step(source);
        alloc::PurgeCensus total = one.census;
        while (one.progress == alloc::PurgeProgress::carried) {
            one = step(source);
            total = alloc::add_census(total, one.census);
        }
        return total;
    }
};

// The bytes of an owned chunk, through the test door of the source.
[[nodiscard]] ::fixy::View<std::uint8_t> bytes_of(TestRunnerCtx const& test, alloc::ChunkSource& source,
                                                  alloc::OwnedChunk chunk) noexcept {
    return ::fixy::pages::bytes_of_chunk(test, source, chunk).expect("an owned chunk lies in a committed extent");
}

// Writes a mark into the first byte of an owned chunk.
void write_first_byte(TestRunnerCtx const& test, alloc::ChunkSource& source, alloc::OwnedChunk chunk,
                      std::uint8_t mark = kMark) noexcept {
    *bytes_of(test, source, chunk).get(0).expect("a chunk holds its first byte") = mark;
}

// Reads the first byte of an owned chunk.
[[nodiscard]] std::uint8_t read_first_byte(TestRunnerCtx const& test, alloc::ChunkSource& source,
                                           alloc::OwnedChunk chunk) noexcept {
    return *bytes_of(test, source, chunk).get(0).expect("a chunk holds its first byte");
}

[[nodiscard]] bool is_in_state_dirty(alloc::ChunkSource const& source, alloc::OwnedChunk chunk) noexcept {
    return source.chunk_view().at(alloc::ChunkVoucher::chunk_of(chunk))->state().is_in<alloc::ChunkDirty>();
}

[[nodiscard]] bool is_in_state_purged(alloc::ChunkSource const& source, alloc::OwnedChunk chunk) noexcept {
    return source.chunk_view().at(alloc::ChunkVoucher::chunk_of(chunk))->state().is_in<alloc::ChunkPurged>();
}

void young_chunk_waits_one_generation(TestRunnerCtx const& test) {
    alloc::ChunkSource source{reserve_test_window()};
    alloc::OwnedChunk const owned = start_next_chunk(source, alloc::HeapId{3});
    write_first_byte(test, source, owned);
    CRUCIBLE_TEST_ASSERT(test, read_first_byte(test, source, owned) == kMark);
    source.release_chunk(owned, kNodeZero).expect("a new chunk holds no slab");
    alloc::PurgeCensus const first = TestPurger::purge(source);
    CRUCIBLE_TEST_ASSERT(test, first.purged_chunks.raw() == 0 && is_in_state_dirty(source, owned));
    alloc::PurgeCensus const second = TestPurger::purge(source);
    CRUCIBLE_TEST_ASSERT(test, second.purged_chunks.raw() == 1 && second.runs.raw() == 1);
    CRUCIBLE_TEST_ASSERT(test, second.refused_runs.raw() == 0 && is_in_state_purged(source, owned));
    alloc::OwnedChunk const taken =
        source.take_dirty_chunk(kNodeZero, owner_of_test()).expect("the purged stack holds the chunk");
    auto const meta = source.chunk_view().at(alloc::ChunkVoucher::chunk_of(taken));
    CRUCIBLE_TEST_ASSERT(test, taken.chunk() == owned.chunk() && meta->state().is_in<alloc::ChunkOwned>());
    CRUCIBLE_TEST_ASSERT(test, meta->live_generation() == alloc::LiveGeneration{1U});
    CRUCIBLE_TEST_ASSERT(test, read_first_byte(test, source, taken) == 0);
    pass(test, "  young_chunk_waits_one_generation: PASSED\n");
}

// The memory helper pays for the bytes of a step (fixy/os/ReturnBudget.h), so the census has the
// bytes of the purged chunk, and the step before it has none.
void census_has_the_returned_bytes(TestRunnerCtx const& test) {
    alloc::ChunkSource source{reserve_test_window()};
    alloc::OwnedChunk const owned = start_next_chunk(source, alloc::HeapId{3});
    write_first_byte(test, source, owned);
    source.release_chunk(owned, kNodeZero).expect("a new chunk holds no slab");
    CRUCIBLE_TEST_ASSERT(test, TestPurger::purge(source).returned_bytes.raw() == 0);
    CRUCIBLE_TEST_ASSERT(test, TestPurger::purge(source).returned_bytes.raw() == alloc::kChunkBytes);
    pass(test, "  census_has_the_returned_bytes: PASSED\n");
}

// The clean units of a chunk at the start of a life are the units with no frame:
// each unit of a fresh chunk and of a purged one, and no unit of a dirty one, whose
// owner wrote it.  No unit is aged, because no step looked at the chunk in this life
// (the page sets of foundation/alloc/Metadata.h).
void chunk_starts_with_the_frames_that_it_has(TestRunnerCtx const& test) {
    alloc::ChunkSource source{reserve_test_window()};
    alloc::OwnedChunk const fresh = start_next_chunk(source, alloc::HeapId{3});
    auto const meta = source.chunk_view().at(alloc::ChunkVoucher::chunk_of(fresh));
    auto const has_clean_units = [&meta](alloc::UnitBits clean) noexcept {
        return meta->unit_set(alloc::PageSet::clean) == clean
            && meta->unit_set(alloc::PageSet::aged) == alloc::UnitBits{};
    };
    CRUCIBLE_TEST_ASSERT(test, has_clean_units(alloc::kEachUnit));
    write_first_byte(test, source, fresh);
    meta->set_unit_set(alloc::PageSet::aged, alloc::kEachUnit);
    source.release_chunk(fresh, kNodeZero).expect("a new chunk holds no slab");
    alloc::OwnedChunk const dirty =
        source.take_dirty_chunk(kNodeZero, owner_of_test()).expect("the dirty stack holds the chunk");
    CRUCIBLE_TEST_ASSERT(test, dirty.chunk() == fresh.chunk() && has_clean_units(alloc::UnitBits{}));
    meta->set_unit_set(alloc::PageSet::aged, alloc::kEachUnit);
    source.release_chunk(dirty, kNodeZero).expect("a chunk with no slab");
    static_cast<void>(TestPurger::purge(source));
    CRUCIBLE_TEST_ASSERT(test, TestPurger::purge(source).purged_chunks.raw() == 1);
    alloc::OwnedChunk const purged =
        source.take_dirty_chunk(kNodeZero, owner_of_test()).expect("the purged stack holds the chunk");
    CRUCIBLE_TEST_ASSERT(test, purged.chunk() == fresh.chunk() && has_clean_units(alloc::kEachUnit));
    pass(test, "  chunk_starts_with_the_frames_that_it_has: PASSED\n");
}

void adjacent_chunks_go_back_in_one_run(TestRunnerCtx const& test) {
    // A run holds chunks of one step, so each case has the chunks of the smallest step, two.
    static_assert(alloc::kPurgeBatch >= 2);
    for (bool const has_gap : core::FixedArray<bool, 2>{false, true}) {
        alloc::ChunkSource source{reserve_test_window()};
        alloc::OwnedChunk const lower = start_next_chunk(source, alloc::HeapId{3});
        if (has_gap) static_cast<void>(start_next_chunk(source, alloc::HeapId{3}));
        alloc::OwnedChunk const upper = start_next_chunk(source, alloc::HeapId{3});
        // The pass reads the chunks by their index, so neither the order of the releases nor the
        // node of a chunk matters.
        source.release_chunk(upper, kNodeOne).expect("a new chunk holds no slab");
        source.release_chunk(lower, kNodeZero).expect("a new chunk holds no slab");
        static_cast<void>(TestPurger::purge(source));
        alloc::PurgeCensus const census = TestPurger::purge(source);
        CRUCIBLE_TEST_ASSERT(test, census.purged_chunks.raw() == 2 && census.runs.raw() == (has_gap ? 2U : 1U));
    }
    pass(test, "  adjacent_chunks_go_back_in_one_run: PASSED\n");
}

void runs_at_each_end_of_an_extent(TestRunnerCtx const& test) {
    alloc::ChunkSource source{reserve_test_window()};
    // The chunks 0 to 510 and 512: the claim skips the guard chunk 511.
    alloc::OwnedChunk const chunk_of_start = start_next_chunk(source, alloc::HeapId{3});
    alloc::OwnedChunk const chunk_after_start = start_next_chunk(source, alloc::HeapId{3});
    for (std::uint32_t index = 2; index < alloc::kChunksPerExtent - 3; ++index) {
        static_cast<void>(start_next_chunk(source, alloc::HeapId{3}));
    }
    alloc::OwnedChunk const before_end = start_next_chunk(source, alloc::HeapId{3});
    alloc::OwnedChunk const at_end = start_next_chunk(source, alloc::HeapId{3});
    alloc::OwnedChunk const next_extent = start_next_chunk(source, alloc::HeapId{3});
    CRUCIBLE_TEST_ASSERT(test, at_end.chunk().raw() == alloc::kChunksPerExtent - 2);
    CRUCIBLE_TEST_ASSERT(test, next_extent.chunk().raw() == alloc::kChunksPerExtent);
    source.release_chunk(chunk_of_start, kNodeZero).expect("a new chunk holds no slab");
    source.release_chunk(before_end, kNodeZero).expect("a new chunk holds no slab");
    source.release_chunk(next_extent, kNodeZero).expect("a new chunk holds no slab");
    source.release_chunk(chunk_after_start, kNodeZero).expect("a new chunk holds no slab");
    source.release_chunk(at_end, kNodeZero).expect("a new chunk holds no slab");
    static_cast<void>(TestPurger::purge(source));
    alloc::PurgeCensus const census = TestPurger::purge(source);
    CRUCIBLE_TEST_ASSERT(test, census.purged_chunks.raw() == 5 && census.runs.raw() == 3);
    CRUCIBLE_TEST_ASSERT(test, census.refused_runs.raw() == 0 && is_in_state_purged(source, at_end));
    CRUCIBLE_TEST_ASSERT(test, is_in_state_purged(source, chunk_of_start) && is_in_state_purged(source, next_extent));
    pass(test, "  runs_at_each_end_of_an_extent: PASSED\n");
}

// The exit code of a child on a host that refuses a filter of its system calls.
constexpr std::uint8_t kNoFilter = 4;

// Runs a case in a child.  It gives false on a host that refuses a filter.
template <class Case>
[[nodiscard]] bool run_in_filtered_child(TestRunnerCtx const& test, Case const& body) {
    fp::ChildReport const report =
        fp::wait(fp::spawn_child(test, body).expect("the test starts a child")).expect("the test waits for its child");
    if (report.is_exit_with(kNoFilter)) {
        core::report(core::Sink::Err, "[skipped] the host refuses a filter of the system calls of a child\n");
        return false;
    }
    ::crucible::test::require_clean_exit(test, report);
    return true;
}

// The kernel refuses the first of three runs and takes the others.  Only the chunks of the refused run
// stay dirty, and the census counts each run on its own side.
void refused_run_keeps_only_its_chunks(TestRunnerCtx const& test) {
    auto const body = [test]() noexcept {
        constexpr std::size_t kChunks = 6;
        alloc::ChunkSource source{reserve_test_window()};
        core::FixedList<alloc::OwnedChunk, kChunks> chunks{};
        for (std::size_t index = 0; index < kChunks; ++index) {
            static_cast<void>(chunks.append(start_next_chunk(source, alloc::HeapId{3}))
                                  .expect("the list holds each chunk of the case"));
        }
        // The runs are the chunks 0 and 1, the chunk 3, and the chunk 5.
        auto const is_free = [](std::size_t index) noexcept { return index != 2 && index != 4; };
        for (std::size_t index = 0; index < kChunks; ++index) {
            alloc::OwnedChunk const chunk = *chunks.get(index).expect("a chunk of the case");
            if (is_free(index)) source.release_chunk(chunk, kNodeZero).expect("a new chunk holds no slab");
        }
        static_cast<void>(TestPurger::purge(source));
        if (!::crucible::test::refuse_ranges_of(2 * std::uint32_t{alloc::kChunkBytes})) fp::exit_now(test, kNoFilter);
        alloc::PurgeCensus const census = TestPurger::purge(source);
        CRUCIBLE_TEST_ASSERT(test, census.refused_runs.raw() == 1 && census.refused_chunks.raw() == 2);
        CRUCIBLE_TEST_ASSERT(test, census.runs.raw() == 2 && census.purged_chunks.raw() == 2);
        for (std::size_t index = 0; index < kChunks; ++index) {
            alloc::OwnedChunk const chunk = *chunks.get(index).expect("a chunk of the case");
            CRUCIBLE_TEST_ASSERT(test, !is_free(index) || is_in_state_dirty(source, chunk) == (index < 2));
        }
    };
    if (run_in_filtered_child(test, body)) pass(test, "  refused_run_keeps_only_its_chunks: PASSED\n");
}

// A chunk with an owner lies between two runs.  A madvise of the bytes of one run ends the child.
void runs_of_a_step_go_back_in_one_call(TestRunnerCtx const& test) {
    bool const has_call_for_many =
        CRUCIBLE_TEST_UNDER_EMULATOR == 0
        && os::judge_flag(os::KernelFlag::advise_ranges, os::running_kernel()) == os::FlagVerdict::admitted;
    if (!has_call_for_many) return;
    auto const body = [test]() noexcept {
        constexpr std::uint32_t kRun = 3;
        static_assert(alloc::kPurgeBatch >= 2 * kRun);
        alloc::ChunkSource source{reserve_test_window()};
        for (std::uint32_t index = 0; index < 2 * kRun + 1; ++index) {
            alloc::OwnedChunk const chunk = start_next_chunk(source, alloc::HeapId{3});
            if (index != kRun) source.release_chunk(chunk, kNodeZero).expect("a new chunk holds no slab");
        }
        static_cast<void>(TestPurger::purge(source));
        if (!::crucible::test::end_process_at({.call = ::crucible::test::FilteredSyscall::madvise,
                                               .argument = ::crucible::test::CallArgument::second,
                                               .value = kRun * std::uint32_t{alloc::kChunkBytes}})) {
            fp::exit_now(test, kNoFilter);
        }
        alloc::PurgeCensus const census = TestPurger::purge(source);
        CRUCIBLE_TEST_ASSERT(test, census.purged_chunks.raw() == 2 * kRun && census.runs.raw() == 2);
    };
    if (run_in_filtered_child(test, body)) pass(test, "  runs_of_a_step_go_back_in_one_call: PASSED\n");
}

void node_with_many_chunks_purges_each(TestRunnerCtx const& test) {
    alloc::ChunkSource source{reserve_test_window()};
    for (std::uint32_t index = 0; index < kManyChunks; ++index) {
        source.release_chunk(start_next_chunk(source, alloc::HeapId{3}), kNodeZero).expect("a new chunk holds no slab");
    }
    static_cast<void>(TestPurger::purge(source));
    alloc::PurgeCensus const census = TestPurger::purge(source);
    // The chunks are adjacent, so each step gives its chunks back in one run.
    CRUCIBLE_TEST_ASSERT(test, census.purged_chunks.raw() == kManyChunks);
    CRUCIBLE_TEST_ASSERT(test, census.runs.raw() == (kManyChunks + alloc::kPurgeBatch - 1) / alloc::kPurgeBatch);
    std::uint32_t taken = 0;
    while (source.take_dirty_chunk(kNodeZero, owner_of_test()).is_some()) {
        ++taken;
    }
    CRUCIBLE_TEST_ASSERT(test, taken == kManyChunks);
    pass(test, "  node_with_many_chunks_purges_each: PASSED\n");
}

// The most bytes that a step of the purge can give back, stated here apart from the constant of
// the source.  The publish stage of the pipeline waits for a step, so a longer step stops it.
constexpr core::ByteCount kMostOfStep{std::size_t{32} << 20};
constexpr std::uint32_t kChunksOfStep = kMostOfStep.raw() / alloc::kChunkBytes;

// One run of adjacent chunks costs one call of the kernel, and its time grows with its bytes.  So
// the bound of a step counts the bytes, for one long run and for many short ones.
void step_bounds_its_bytes(TestRunnerCtx const& test) {
    for (bool const is_adjacent : core::FixedArray<bool, 2>{true, false}) {
        alloc::ChunkSource source{reserve_test_window()};
        // The chunks of two full steps and one chunk more.
        constexpr std::uint32_t kReleased = 2 * kChunksOfStep + 1;
        for (std::uint32_t index = 0; index < kReleased; ++index) {
            source.release_chunk(start_next_chunk(source, alloc::HeapId{3}), kNodeZero)
                .expect("a new chunk holds no slab");
            if (!is_adjacent) static_cast<void>(start_next_chunk(source, alloc::HeapId{3}));
        }
        // No chunk is aged, so the first step flips at once.
        alloc::PurgeStep const flip = TestPurger::step(source);
        CRUCIBLE_TEST_ASSERT(test, flip.progress == alloc::PurgeProgress::flipped && flip.census.runs.raw() == 0);
        for (std::uint32_t full = 0; full < 2; ++full) {
            alloc::PurgeStep const step = TestPurger::step(source);
            CRUCIBLE_TEST_ASSERT(test, step.progress == alloc::PurgeProgress::carried);
            CRUCIBLE_TEST_ASSERT(test, step.census.purged_chunks.raw() * alloc::kChunkBytes == kMostOfStep.raw());
            CRUCIBLE_TEST_ASSERT(test, step.census.runs.raw() == (is_adjacent ? 1U : kChunksOfStep));
        }
        alloc::PurgeStep const last = TestPurger::step(source);
        CRUCIBLE_TEST_ASSERT(test,
                             last.progress == alloc::PurgeProgress::flipped && last.census.purged_chunks.raw() == 1);
        std::uint32_t taken = 0;
        while (source.take_dirty_chunk(kNodeZero, owner_of_test()).is_some()) {
            ++taken;
        }
        CRUCIBLE_TEST_ASSERT(test, taken == kReleased);
        // Two of the four steps left a rest, and no take ran beside a step.
        CRUCIBLE_TEST_ASSERT(test, source.carried_steps().raw() == 2 && source.takes_beside_a_step().raw() == 0);
    }
    pass(test, "  step_bounds_its_bytes: PASSED\n");
}

// A table of more chunks than one step reads.  A step stops at its bound, and the next one goes on
// there.  A chunk that goes dirty in the middle of the pass waits for the next pass, before and
// after the place of the stop, and so does a chunk that the source starts in that time.
void pass_goes_on_where_a_step_stopped(TestRunnerCtx const& test) {
    alloc::ChunkSource source{reserve_test_window(std::size_t{64} << 30)};
    alloc::OwnedChunk const first = start_next_chunk(source, alloc::HeapId{3});
    alloc::OwnedChunk const young_before = start_next_chunk(source, alloc::HeapId{3});
    while (start_next_chunk(source, alloc::HeapId{3}).chunk().raw() < alloc::kPurgeScanPerStep) {}
    alloc::OwnedChunk const past_the_stop = start_next_chunk(source, alloc::HeapId{3});
    alloc::OwnedChunk const young_after = start_next_chunk(source, alloc::HeapId{3});
    source.release_chunk(first, kNodeZero).expect("a new chunk holds no slab");
    source.release_chunk(past_the_stop, kNodeZero).expect("a new chunk holds no slab");
    // No chunk is aged in the first pass, and it takes two steps for its entries alone.
    CRUCIBLE_TEST_ASSERT(test, TestPurger::step(source).progress == alloc::PurgeProgress::carried);
    CRUCIBLE_TEST_ASSERT(test, TestPurger::step(source).progress == alloc::PurgeProgress::flipped);
    alloc::PurgeStep const stopped = TestPurger::step(source);
    CRUCIBLE_TEST_ASSERT(test, stopped.progress == alloc::PurgeProgress::carried);
    CRUCIBLE_TEST_ASSERT(test, stopped.census.purged_chunks.raw() == 1 && is_in_state_purged(source, first));
    CRUCIBLE_TEST_ASSERT(test, is_in_state_dirty(source, past_the_stop));
    source.release_chunk(young_before, kNodeZero).expect("a new chunk holds no slab");
    source.release_chunk(young_after, kNodeZero).expect("a new chunk holds no slab");
    alloc::OwnedChunk const started = start_next_chunk(source, alloc::HeapId{3});
    source.release_chunk(started, kNodeZero).expect("a new chunk holds no slab");
    alloc::PurgeStep const rest = TestPurger::step(source);
    CRUCIBLE_TEST_ASSERT(test, rest.progress == alloc::PurgeProgress::flipped);
    CRUCIBLE_TEST_ASSERT(test, rest.census.purged_chunks.raw() == 1 && is_in_state_purged(source, past_the_stop));
    CRUCIBLE_TEST_ASSERT(test, is_in_state_dirty(source, young_before) && is_in_state_dirty(source, young_after));
    CRUCIBLE_TEST_ASSERT(test, is_in_state_dirty(source, started));
    CRUCIBLE_TEST_ASSERT(test, TestPurger::purge(source).purged_chunks.raw() == 3);
    pass(test, "  pass_goes_on_where_a_step_stopped: PASSED\n");
}

// Thirteen groups of thirteen adjacent chunks go dirty in a mixed order, and each second group in falling
// order, so neither a rising nor a falling index gives the order of the releases.  Then five
// younger chunks go dirty.  The takes give the last released chunk first, as they do with no
// purge: after the whole purge, and with a take after each of its steps.
void purge_keeps_the_order_of_the_takes(TestRunnerCtx const& test) {
    constexpr std::uint32_t kGroup = 13;
    constexpr std::uint32_t kOld = kGroup * kGroup;
    constexpr std::uint32_t kYoung = 5;
    static_assert(kOld > 10 * alloc::kPurgeBatch);
    for (bool const takes_between_steps : core::FixedArray<bool, 2>{false, true}) {
        alloc::ChunkSource source{reserve_test_window()};
        core::FixedList<alloc::OwnedChunk, kOld + kYoung> chunks{};
        for (std::uint32_t index = 0; index < kOld + kYoung; ++index) {
            static_cast<void>(chunks.append(start_next_chunk(source, alloc::HeapId{3}))
                                  .expect("the list holds each chunk of the test"));
        }
        core::FixedList<std::uint32_t, kOld + kYoung> released{};
        auto const release = [&source, &chunks, &released](std::uint32_t index) noexcept {
            alloc::OwnedChunk const chunk = *chunks.get(index).expect("a chunk of the test");
            source.release_chunk(chunk, kNodeZero).expect("a new chunk holds no slab");
            static_cast<void>(released.append(chunk.chunk().raw()).expect("the list holds each chunk of the test"));
        };
        for (std::uint32_t order = 0; order < kOld; ++order) {
            // Seven has no common factor with thirteen, so each group comes one time.
            std::uint32_t const group = (order / kGroup * 7 + 3) % kGroup;
            std::uint32_t const place = order % kGroup;
            release(group * kGroup + (group % 2 == 0 ? place : kGroup - 1 - place));
        }
        CRUCIBLE_TEST_ASSERT(test, TestPurger::purge(source).purged_chunks.raw() == 0);
        for (std::uint32_t index = kOld; index < kOld + kYoung; ++index)
            release(index);
        std::size_t left = released.size();
        auto const take_gives_the_next = [&source, &released, &left]() noexcept {
            alloc::OwnedChunk const taken =
                source.take_dirty_chunk(kNodeZero, owner_of_test()).expect("the stack holds each released chunk");
            return taken.chunk().raw() == *released.get(--left).expect("a released chunk");
        };
        while (TestPurger::step(source).progress == alloc::PurgeProgress::carried) {
            if (takes_between_steps) CRUCIBLE_TEST_ASSERT(test, take_gives_the_next());
        }
        CRUCIBLE_TEST_ASSERT(test, source.carried_steps().raw() >= 10);
        while (left > 0)
            CRUCIBLE_TEST_ASSERT(test, take_gives_the_next());
        CRUCIBLE_TEST_ASSERT(test, source.take_dirty_chunk(kNodeZero, owner_of_test()).is_none());
        CRUCIBLE_TEST_ASSERT(test, source.takes_beside_a_step().raw() == 0);
    }
    pass(test, "  purge_keeps_the_order_of_the_takes: PASSED\n");
}

void refused_decommit_keeps_the_chunks_dirty(TestRunnerCtx const& test) {
    alloc::ChunkSource source{reserve_test_window()};
    alloc::OwnedChunk const first = start_next_chunk(source, alloc::HeapId{3});
    alloc::OwnedChunk const second = start_next_chunk(source, alloc::HeapId{3});
    source.release_chunk(first, kNodeZero).expect("a new chunk holds no slab");
    source.release_chunk(second, kNodeZero).expect("a new chunk holds no slab");
    static_cast<void>(TestPurger::purge(source));
    ::fixy::pages::refuse_decommits(test, source);
    alloc::PurgeCensus const refused = TestPurger::purge(source);
    CRUCIBLE_TEST_ASSERT(test, refused.purged_chunks.raw() == 0 && refused.runs.raw() == 0);
    CRUCIBLE_TEST_ASSERT(test, refused.refused_runs.raw() == 1 && refused.refused_chunks.raw() == 2);
    CRUCIBLE_TEST_ASSERT(test, is_in_state_dirty(source, first) && is_in_state_dirty(source, second));
    // The refused chunks are dirty in the epoch of that purge, and its flip
    // made them aged, so the next purge takes them.
    ::fixy::pages::admit_decommits(test, source);
    alloc::PurgeCensus const admitted = TestPurger::purge(source);
    CRUCIBLE_TEST_ASSERT(test, admitted.purged_chunks.raw() == 2 && admitted.refused_runs.raw() == 0);
    CRUCIBLE_TEST_ASSERT(test, is_in_state_purged(source, first) && is_in_state_purged(source, second));
    CRUCIBLE_TEST_ASSERT(test, source.refused_decommits().raw() == 1);
    // The refusal moved no chunk, so the last released one still goes first.
    alloc::OwnedChunk const taken = source.take_dirty_chunk(kNodeZero, owner_of_test()).expect("a chunk at rest");
    CRUCIBLE_TEST_ASSERT(test, taken.chunk() == second.chunk());
    pass(test, "  refused_decommit_keeps_the_chunks_dirty: PASSED\n");
}

// The refusals of the chunk.
[[nodiscard]] alloc::PurgeRefusals refusals_of(alloc::ChunkSource const& source, alloc::OwnedChunk chunk) noexcept {
    return source.chunk_view().at(alloc::ChunkVoucher::chunk_of(chunk))->purge_refusals();
}

void refused_decommit_backs_off(TestRunnerCtx const& test) {
    alloc::ChunkSource source{reserve_test_window()};
    alloc::OwnedChunk const chunk = start_next_chunk(source, alloc::HeapId{3});
    source.release_chunk(chunk, kNodeZero).expect("a new chunk holds no slab");
    static_cast<void>(TestPurger::purge(source));
    ::fixy::pages::refuse_decommits(test, source);
    // The first refusal waits one flip, so the next purge tries again.
    CRUCIBLE_TEST_ASSERT(test, TestPurger::purge(source).refused_chunks.raw() == 1);
    CRUCIBLE_TEST_ASSERT(test, refusals_of(source, chunk) == alloc::PurgeRefusals{1});
    CRUCIBLE_TEST_ASSERT(test, TestPurger::purge(source).refused_chunks.raw() == 1);
    CRUCIBLE_TEST_ASSERT(test, refusals_of(source, chunk) == alloc::PurgeRefusals{2});
    // The second refusal waits two flips: the next purge skips the chunk.
    alloc::PurgeCensus const skipped = TestPurger::purge(source);
    CRUCIBLE_TEST_ASSERT(test, skipped.deferred_chunks.raw() == 1 && skipped.refused_runs.raw() == 0);
    CRUCIBLE_TEST_ASSERT(test, TestPurger::purge(source).refused_chunks.raw() == 1);
    CRUCIBLE_TEST_ASSERT(test, refusals_of(source, chunk) == alloc::PurgeRefusals{3});
    // The third refusal waits four flips, and the kernel takes the decommit
    // at the end of them.
    ::fixy::pages::admit_decommits(test, source);
    for (std::uint32_t flip = 1; flip < 4; ++flip) {
        CRUCIBLE_TEST_ASSERT(test, TestPurger::purge(source).deferred_chunks.raw() == 1);
    }
    alloc::PurgeCensus const returned = TestPurger::purge(source);
    CRUCIBLE_TEST_ASSERT(test, returned.purged_chunks.raw() == 1 && is_in_state_purged(source, chunk));
    CRUCIBLE_TEST_ASSERT(test, refusals_of(source, chunk) == alloc::PurgeRefusals{});
    CRUCIBLE_TEST_ASSERT(test, source.refused_decommits().raw() == 3);
    pass(test, "  refused_decommit_backs_off: PASSED\n");
}

// The end of a child whose step took the place of the step of its parent.
constexpr core::TextView kChildPurged{"the child purged past the stopped purge of its parent"};

// A step of a purge that a fork stopped leaves the word of the parent in the
// child, and the first step of the child takes its place.  A word of the same
// process is a second step at one time, which ends the process.
void child_takes_the_place_of_a_stopped_purge(TestRunnerCtx const& test) {
    // A fork raises the epoch of its child only after an arm
    // (foundation/os/Fork.h).
    os::arm_fork_epoch().expect("the C library registers the fork handlers of the base");
    alloc::ChunkSource source{reserve_test_window()};
    source.release_chunk(start_next_chunk(source, alloc::HeapId{3}), kNodeZero).expect("a new chunk holds no slab");
    expect_dies(
        test,
        [&source] noexcept {
            TestRunnerCtx const child{::foundation::effects::testing::test()};
            ::fixy::pages::mark_purge_running(child, source);
            static_cast<void>(TestPurger::step(source));
        },
        "two purges ran on one chunk source at one time");
    CRUCIBLE_TEST_ASSERT(test, source.takes_beside_a_step().raw() == 0);
    ::fixy::pages::mark_purge_running(test, source);
    // A step runs, but it does not have the chunk, so a take gets it.
    alloc::OwnedChunk const beside =
        source.take_dirty_chunk(kNodeZero, owner_of_test()).expect("the stack holds the released chunk");
    CRUCIBLE_TEST_ASSERT(test, source.takes_beside_a_step().raw() == 0);
    source.release_chunk(beside, kNodeZero).expect("a chunk with no slab");
    expect_dies(
        test,
        [&source] noexcept {
            alloc::PurgeStep const step = TestPurger::step(source);
            if (step.progress == alloc::PurgeProgress::flipped) {
                core::fatal("the child purged past the stopped purge of its parent");
            }
        },
        kChildPurged);
    pass(test, "  child_takes_the_place_of_a_stopped_purge: PASSED\n");
}

// The takes of the cyclers.
constinit core::Atomic<std::uint32_t> shared_takes{0};

// The times at which a chunk can be there for a take again, which a cycler waits
// for: the end of a purge, the release of a chunk, and the end of a take that put
// the chunks back that it passed over.
constinit ::fixy::concurrent::EventCount chunk_returns{};

// The work of one thread: start one chunk, then send a chunk through the
// stacks of node 0 kCycles times, and release the last one.  A take after the
// own release of the thread finds no chunk in two cases.  A step of the purger has
// the chunks, or a take of a different thread holds them, because it passed over
// them.  So a take that finds none parks until a chunk can be back, and does not
// spin on the core of the purger.  The thread keeps its own mark in each chunk that
// it holds, so a chunk with two owners, or a page that goes back under its owner,
// shows a different byte.
template <::foundation::brand::IsBrand Brand>
struct Cycler {
    alloc::HeapId heap;
    core::Ref<alloc::ChunkSource, Brand> shared_source;

    void operator()() const noexcept {
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        TestRunnerCtx const test{::foundation::effects::testing::test()};
        alloc::ChunkSource& source = *shared_source;
        auto const mark = core::wrapping_narrow<std::uint8_t>(heap.raw());
        alloc::OwnedChunk mine = start_next_chunk(source, heap);
        for (std::uint32_t cycle = 0; cycle < kCycles; ++cycle) {
            write_first_byte(test, source, mine, mark);
            // The other threads run while this one holds its chunk.
            CRUCIBLE_SPIN_PAUSE;
            CRUCIBLE_TEST_ASSERT(test, read_first_byte(test, source, mine) == mark);
            source.release_chunk(mine, kNodeZero).expect("a chunk of the test holds no slab");
            chunk_returns.notify_all(bg);
            core::Option<alloc::OwnedChunk> taken = source.take_dirty_chunk(kNodeZero, alloc::owner_entry_of(heap));
            while (taken.is_none()) {
                // The entry comes before the take, so a notify after it wakes the wait
                // (fixy/concurrent/EventCount.h).
                ::fixy::concurrent::EventWait const entry = chunk_returns.prepare_wait();
                taken = source.take_dirty_chunk(kNodeZero, alloc::owner_entry_of(heap));
                if (taken.is_none()) static_cast<void>(entry.commit_wait(bg, core::none));
            }
            chunk_returns.notify_all(bg);
            mine = std::move(taken).expect("the loop above found a chunk");
        }
        source.release_chunk(mine, kNodeZero).expect("a chunk of the test holds no slab");
        chunk_returns.notify_all(bg);
        static_cast<void>(shared_takes.fetch_add_acq_rel(kCycles));
    }
};

// The decommits that the kernel refuses.
enum class Refusals : std::uint8_t {
    none,
    // The first purge of each two.  So a chunk can go from a refused step into the
    // next one, while a take reads it.
    one_of_two,
};

template <::foundation::brand::IsBrand Brand>
struct Purger {
    Refusals refusals;
    core::Ref<alloc::ChunkSource, Brand> shared_source;

    void operator()() const noexcept {
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        TestRunnerCtx const test{::foundation::effects::testing::test()};
        alloc::ChunkSource& source = *shared_source;
        for (std::uint32_t purge = 0; purge < kPurges; ++purge) {
            if (refusals == Refusals::one_of_two && purge % 2 == 0) {
                ::fixy::pages::refuse_decommits(test, source);
            } else {
                ::fixy::pages::admit_decommits(test, source);
            }
            static_cast<void>(TestPurger::purge(source));
            chunk_returns.notify_all(bg);
        }
    }
};

void threads_cycle_chunks_beside_a_purger(TestRunnerCtx const& test, Refusals refusals) {
    shared_takes.store_release(0);
    core::Immortal<alloc::ChunkSource> held_source{};
    auto const shared_source = held_source.fill(reserve_test_window());
    Cycler one{alloc::HeapId{1}, shared_source};
    Cycler two{alloc::HeapId{2}, shared_source};
    Cycler three{alloc::HeapId{3}, shared_source};
    Cycler four{alloc::HeapId{4}, shared_source};
    Purger purger{refusals, shared_source};
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::run_joined_raw_probe(bg, test,
                                         "four threads and a purger share the stacks of one source on purpose",
                                         ::fixy::thread::ThreadOptions{}, std::move(one), std::move(two),
                                         std::move(three), std::move(four), std::move(purger))
        .expect("the host starts the five threads of the test");
    // The stacks hold the four chunks.  Each take of the census ends one
    // more life, and a purge ends none, so the generations sum to the takes
    // of the threads and these.
    alloc::ChunkSource& source = *shared_source;
    std::uint64_t generations = 0;
    for (std::uint32_t taken = 0; taken < kCyclers; ++taken) {
        alloc::OwnedChunk const chunk =
            source.take_dirty_chunk(kNodeZero, owner_of_test()).expect("the stacks hold the chunk of each thread");
        generations += source.chunk_view().at(alloc::ChunkVoucher::chunk_of(chunk))->live_generation().raw();
    }
    CRUCIBLE_TEST_ASSERT(test, source.take_dirty_chunk(kNodeZero, owner_of_test()).is_none());
    CRUCIBLE_TEST_ASSERT(test, shared_takes.load_acquire() == kCyclers * kCycles);
    CRUCIBLE_TEST_ASSERT(test, generations == std::uint64_t{kCyclers} * kCycles + kCyclers);
    pass(test, "  threads_cycle_chunks_beside_a_purger: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    young_chunk_waits_one_generation(test);
    census_has_the_returned_bytes(test);
    chunk_starts_with_the_frames_that_it_has(test);
    adjacent_chunks_go_back_in_one_run(test);
    runs_at_each_end_of_an_extent(test);
    runs_of_a_step_go_back_in_one_call(test);
    refused_run_keeps_only_its_chunks(test);
    node_with_many_chunks_purges_each(test);
    step_bounds_its_bytes(test);
    pass_goes_on_where_a_step_stopped(test);
    purge_keeps_the_order_of_the_takes(test);
    refused_decommit_keeps_the_chunks_dirty(test);
    refused_decommit_backs_off(test);
    child_takes_the_place_of_a_stopped_purge(test);
    threads_cycle_chunks_beside_a_purger(test, Refusals::none);
    threads_cycle_chunks_beside_a_purger(test, Refusals::one_of_two);
    pass(test, "test_alloc_chunk_purge: PASSED\n");
    return 0;
}
