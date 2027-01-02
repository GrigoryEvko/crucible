// The purger of the host source of the allocator (fixy/os/ChunkPurger.h).
//
//   - In a process with no block of the allocator, a step of the purge finds
//     nothing, and it makes no root.  So the process reserves no window, and
//     it lives under an address-space limit that holds no window.  The first
//     block of the allocator under that limit still ends the process, with a
//     text that names the window.
//   - A purger lives in a Box.  In a build whose heap door takes its blocks
//     from the allocator of the base, that Box makes the root.  A purge and a
//     trim leave the root as the mint of the purger left it, in each build,
//     and they need no address space.
//   - The testing door that takes a step with no root ends the process when
//     the root is ready, so it never purges.
//   - One purger lives at a time: a second mint gives no value, and the end
//     of the first frees the claim for the next mint.
//   - The first purge starts the period and purges nothing.  With a decay of
//     zero, each later purge purges and starts the next period.
//   - With a decay of one hour, a later reading purges nothing.
//   - A reading before the start of the period purges nothing, and the
//     period keeps its start.
//   - A trim purges both generations with no reading, and keeps the period.
//   - The time to the next step is zero before the first call, the rest of
//     the decay time after it, and the whole decay time for a kept reading.
//   - A generation of the host with more chunks than one step takes needs
//     carried steps, each with the chunks of a full step and no wait between
//     them, up to its flip.
//   - The free spans of the process and the chunks flip in one step, also when the
//     spans take more steps than the chunks.
//   - The bytes that a step returned count the free large blocks too.  In a shortage, each step takes the pages that it
//     returned from the missing ones, also a step that carries its rest.  The purger and a step at a hit of a limit on
//     another thread go through one free block in turns.
//   - The purger in the frame of a call takes a step with no look at the
//     period.  The call does nothing while another purger lives.  The heaps hear of its flip
//     only when the caller says so.
//   - The steps at a hit of a limit come while a purger waits out its period.  A purger that
//     finds another thread inside of a step returns at once and comes again a moment later.
//     The child of a fork frees the turn of a thread that it does not have, and keeps the one
//     of the thread that forked.  When that other thread had pages of a large block in its
//     call, the steps of the child give them back.
//   - A thread with a filter refuses the call for many ranges for the process.  After a
//     flip of the purger, a list of another thread finds the call again.
//   - When a heap found a page that is due after a flip, the purger looks at the boxes of the
//     heaps, and each look that finds none doubles the time to the next one.  With no due page,
//     it wakes for its next step alone.  A look and a step give the pages of a full box back,
//     and a purger that ends leaves a full box to its heap.  While the page step of a heap goes
//     on, the next look comes soon after each box, also when a flip falls in between.
//
// The readings come from a reader of CLOCK_MONOTONIC.  Each check reads
// only whether a purge ran, so no check waits for the clock.  The cases of the
// boxes plant their time.

#include <fixy/os/ChunkPurger.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ClockPlant.h>
#include <fixy/os/ClockSource.h>
#include <fixy/os/MemoryHelper.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/LargeBlocks.h>
#include <foundation/alloc/LargeSpace.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/alloc/OwnerMap.h>
#include <foundation/alloc/Purge.h>
#include <foundation/alloc/Root.h>
#include <foundation/alloc/RunBox.h>
#include <foundation/alloc/Spans.h>
#include <foundation/alloc/Window.h>
#include <foundation/core/Convert.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/LargeTesting.h>
#include <foundation/heap/RawHeap.h>
#include <foundation/heap/RootTesting.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/Vdso.h>

#include "../filtered_call.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;
namespace eff = ::foundation::effects;
namespace fp = ::fixy::process;
namespace os = ::foundation::os;
namespace pages = ::fixy::pages;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;
using ::foundation::heap::RawHeap;

// The bytes of the smallest page of a host.
constexpr std::size_t kPageBytes = 4096;

constexpr os::Nanoseconds kNoDecay{std::uint64_t{0}};
constexpr os::Nanoseconds kHourDecay{std::uint64_t{3600000000000}};

// A reading of CLOCK_MONOTONIC of the reader.
template <class Reader>
[[nodiscard]] pages::MonotonicReading read_now(TestRunnerCtx const& test, Reader const& reader) noexcept {
    return reader.read(eff::extract_bare_from_ctx<eff::Effect::Nondet>(test))
        .expect("the kernel gives a reading of CLOCK_MONOTONIC");
}

// The purger of the test, or the end of the test.
[[nodiscard]] ::fixy::Box<pages::HostChunkPurger> mint_or_end(TestRunnerCtx const& test,
                                                              os::Nanoseconds decay) noexcept {
    return pages::mint_host_chunk_purger(test, decay).expect("no other purger of the host lives in the test");
}

// True for the step of a purge that found each generation empty.
[[nodiscard]] bool is_empty_flip(::foundation::alloc::PurgeStep const& step) noexcept {
    ::foundation::alloc::PurgeCensus const& census = step.census;
    return step.progress == ::foundation::alloc::PurgeProgress::flipped && census.purged_chunks.raw() == 0
        && census.runs.raw() == 0 && census.refused_runs.raw() == 0 && census.refused_chunks.raw() == 0
        && census.deferred_chunks.raw() == 0;
}

// True for a step of the purge in a process with no ready root that finds two
// empty generations and flips, and makes no root.
[[nodiscard]] bool step_makes_no_root() noexcept {
    ::foundation::alloc::PurgeStep const step =
        ::foundation::heap::RootTesting::purge_with_no_root(::foundation::effects::testing::test());
    return is_empty_flip(step) && !::foundation::alloc::alloc_root_.is_ready();
}

void steps_make_no_root(TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, !::foundation::alloc::alloc_root_.is_ready());
    for (int turn = 0; turn < 3; ++turn)
        CRUCIBLE_TEST_ASSERT(test, step_makes_no_root());
    pass(test, "  steps_make_no_root: PASSED\n");
}

// Each step and each trim of a process with no dirty chunk finds two empty
// generations, and the root of the allocator stays as the mint of the purger
// left it.  The step flips, so the trim ends and the next step waits out the
// decay.
void purge_makes_no_root(TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, !::foundation::alloc::alloc_root_.is_ready());
    auto const reader = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(test);
    bool has_root = false;
    {
        ::fixy::Box<pages::HostChunkPurger> purger = mint_or_end(test, kNoDecay);
        has_root = ::foundation::alloc::alloc_root_.is_ready();
        CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_none());
        for (int turn = 0; turn < 3; ++turn) {
            ::foundation::alloc::PurgeStep const step =
                purger->purge(test, read_now(test, reader)).expect("a decay of zero takes a step at each call");
            CRUCIBLE_TEST_ASSERT(test, is_empty_flip(step));
        }
    }
    ::fixy::Box<pages::HostChunkPurger> purger = mint_or_end(test, kHourDecay);
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_none());
    ::foundation::alloc::PurgeCensus const trimmed = purger->trim(test);
    CRUCIBLE_TEST_ASSERT(test, trimmed.runs.raw() == 0 && trimmed.refused_runs.raw() == 0);
    CRUCIBLE_TEST_ASSERT(test, purger->time_to_next_step(read_now(test, reader)).raw() > 0);
    CRUCIBLE_TEST_ASSERT(test, ::foundation::alloc::alloc_root_.is_ready() == has_root);
    pass(test, "  purge_makes_no_root: PASSED\n");
}

// The room of the child past its address space at the limit.  The smallest
// window of the root takes 1 GiB, so a root that a purge made would end the
// child with the text of the full window.
constexpr ::fixy::ByteCount kRoomOfTheLimit{std::size_t{64} << 20};

// More room than the root of the allocator reserves.
constexpr ::fixy::ByteCount kWideRoom{std::size_t{1} << 45};

// A step with no root lives in a process that cannot reserve a window.  So do
// a purge and a trim of a purger.  The Box of the purger can need the window,
// so the child mints it while the limit is wide.
void purge_lives_under_an_address_limit(TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, !::foundation::alloc::alloc_root_.is_ready());
    fp::Child child = fp::spawn_child(test, [&test](fp::ForkedChild const& forked) noexcept {
                          CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, kRoomOfTheLimit).is_ok());
                          CRUCIBLE_TEST_ASSERT(test, step_makes_no_root());
                          CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, kWideRoom).is_ok());
                          auto const reader = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(test);
                          ::fixy::Box<pages::HostChunkPurger> purger = mint_or_end(test, kNoDecay);
                          CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, kRoomOfTheLimit).is_ok());
                          static_cast<void>(purger->purge(test, read_now(test, reader)));
                          static_cast<void>(purger->purge(test, read_now(test, reader)));
                          static_cast<void>(purger->trim(test));
                      }).expect("the test starts a child");
    fp::ChildReport const report = fp::wait(std::move(child)).expect("the test waits for its child");
    if (!report.is_exit_with(0)) ::fixy::report(::fixy::Sink::Err, "{}\n", report.output());
    CRUCIBLE_TEST_ASSERT(test, report.is_exit_with(0));
    pass(test, "  purge_lives_under_an_address_limit: PASSED\n");
}

// The first block of the allocator still needs the window.  A process that
// takes one under the same limit ends, and the text names the window and the
// limit to raise.
void block_needs_a_window(TestRunnerCtx const& test) {
    fp::Child child =
        fp::spawn_child(test, [&test](fp::ForkedChild const& forked) noexcept {
            CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, kRoomOfTheLimit).is_ok());
            ::foundation::heap::RootTesting::release_host_chunks(::foundation::effects::testing::test(), 1);
        }).expect("the test starts a child");
    fp::ChildReport const report = fp::wait(std::move(child)).expect("the test waits for its child");
    bool const names_the_window =
        ::fixy::find(report.output(), ::fixy::TextView{"refused each size of the window of the allocator"}).is_some()
        && ::fixy::find(report.output(), ::fixy::TextView{"Raise the address-space limit"}).is_some();
    if (!names_the_window) ::fixy::report(::fixy::Sink::Err, "{}\n", report.output());
    CRUCIBLE_TEST_ASSERT(test, report.is_signaled_by(os::kAbortSignal) && names_the_window);
    pass(test, "  block_needs_a_window: PASSED\n");
}

// The testing door of a step with no root is no second purger.  The host holds
// a dirty chunk, which a step would purge, and the call ends the process before
// it.
void step_with_a_ready_root_ends(TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, ::foundation::alloc::alloc_root_.is_ready());
    ::fixy::check::expect_dies(
        test, [] noexcept { static_cast<void>(step_makes_no_root()); },
        ::fixy::TextView{"fatal invariant failed: !alloc_root_.is_ready()"});
    pass(test, "  step_with_a_ready_root_ends: PASSED\n");
}

void one_purger_lives_at_a_time(TestRunnerCtx const& test) {
    {
        ::fixy::Box<pages::HostChunkPurger> const first = mint_or_end(test, pages::kHostChunkDecay);
        CRUCIBLE_TEST_ASSERT(test, first->decay() == pages::kHostChunkDecay);
        CRUCIBLE_TEST_ASSERT(test, pages::mint_host_chunk_purger(test, kNoDecay).is_none());
    }
    ::fixy::Box<pages::HostChunkPurger> const next = mint_or_end(test, kNoDecay);
    CRUCIBLE_TEST_ASSERT(test, next->decay() == kNoDecay);
    pass(test, "  one_purger_lives_at_a_time: PASSED\n");
}

void first_purge_starts_the_period(TestRunnerCtx const& test) {
    auto const reader = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(test);
    ::fixy::Box<pages::HostChunkPurger> purger = mint_or_end(test, kNoDecay);
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_none());
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_some());
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_some());
    pass(test, "  first_purge_starts_the_period: PASSED\n");
}

void long_decay_waits(TestRunnerCtx const& test) {
    auto const reader = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(test);
    ::fixy::Box<pages::HostChunkPurger> purger = mint_or_end(test, kHourDecay);
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_none());
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_none());
    pass(test, "  long_decay_waits: PASSED\n");
}

void kept_reading_purges_nothing(TestRunnerCtx const& test) {
    auto const reader = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(test);
    pages::MonotonicReading const kept = read_now(test, reader);
    pages::MonotonicReading const start = read_now(test, reader);
    ::fixy::Box<pages::HostChunkPurger> purger = mint_or_end(test, kNoDecay);
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, start).is_none());
    // The clock never steps back, so the kept reading is the start or an
    // earlier one, and only a reading equal to the start purges.
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, kept).is_some() == (kept == start));
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_some());
    pass(test, "  kept_reading_purges_nothing: PASSED\n");
}

void trim_keeps_the_period(TestRunnerCtx const& test) {
    auto const reader = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(test);
    ::fixy::Box<pages::HostChunkPurger> purger = mint_or_end(test, kHourDecay);
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_none());
    ::foundation::alloc::PurgeCensus const trimmed = purger->trim(test);
    CRUCIBLE_TEST_ASSERT(test, trimmed.refused_runs.raw() == 0);
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_none());
    pass(test, "  trim_keeps_the_period: PASSED\n");
}

void next_step_waits_out_the_decay(TestRunnerCtx const& test) {
    auto const reader = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(test);
    pages::MonotonicReading const kept = read_now(test, reader);
    ::fixy::Box<pages::HostChunkPurger> purger = mint_or_end(test, kHourDecay);
    // Before the first call, the next call starts the period at once.
    CRUCIBLE_TEST_ASSERT(test, purger->time_to_next_step(read_now(test, reader)).raw() == 0);
    pages::MonotonicReading const start = read_now(test, reader);
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, start).is_none());
    os::Nanoseconds const wait = purger->time_to_next_step(read_now(test, reader));
    CRUCIBLE_TEST_ASSERT(test, wait.raw() > 0 && wait <= kHourDecay);
    // A reading before the start of the period waits the whole decay time.
    bool const is_earlier = start.elapsed_since(kept).is_some_and(
        [](os::Nanoseconds const& elapsed) noexcept { return elapsed.raw() > 0; });
    CRUCIBLE_TEST_ASSERT(test, !is_earlier || purger->time_to_next_step(kept) == kHourDecay);
    pass(test, "  next_step_waits_out_the_decay: PASSED\n");
}

// A long generation of the host takes bounded steps.  The host holds two
// full steps of chunks and one chunk more, so at least two steps carry a rest,
// and the steps that follow reach the flip.
void long_generation_carries_its_steps(TestRunnerCtx const& test) {
    std::uint32_t const released = ::foundation::core::narrow<std::uint32_t>(2 * ::foundation::alloc::kPurgeBatch + 1)
                                       .expect("the chunks of two steps fit a count of 32 bits");
    ::foundation::heap::RootTesting::release_host_chunks(::foundation::effects::testing::test(), released);
    auto const reader = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(test);
    ::fixy::Box<pages::HostChunkPurger> purger = mint_or_end(test, kNoDecay);
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_none());
    std::size_t carried_steps = 0;
    std::size_t total_chunks = 0;
    std::uint32_t flips = 0;
    while (flips < 2) {
        ::foundation::alloc::PurgeStep const step =
            purger->purge(test, read_now(test, reader)).expect("a decay of zero takes a step at each call");
        total_chunks += step.census.purged_chunks.raw();
        if (step.progress == ::foundation::alloc::PurgeProgress::carried) {
            ++carried_steps;
            CRUCIBLE_TEST_ASSERT(test, step.census.purged_chunks.raw() == ::foundation::alloc::kPurgeBatch);
            CRUCIBLE_TEST_ASSERT(test, purger->time_to_next_step(read_now(test, reader)).raw() == 0);
        } else {
            ++flips;
        }
    }
    CRUCIBLE_TEST_ASSERT(test, carried_steps >= 2 && total_chunks >= released);
    pass(test, "  long_generation_carries_its_steps: PASSED\n");
}

// The sum of the censuses of the steps up to the next flip, and the count of the steps.
struct Period final {
    ::foundation::alloc::PurgeCensus census{};
    std::size_t steps = 0;
};

template <class Reader>
[[nodiscard]] Period run_period(TestRunnerCtx const& test, Reader const& reader,
                                pages::HostChunkPurger& purger) noexcept {
    Period period{};
    for (;;) {
        ::foundation::alloc::PurgeStep const step =
            purger.purge(test, read_now(test, reader)).expect("a decay of zero takes a step at each call");
        period.census = ::foundation::alloc::add_census(period.census, step.census);
        ++period.steps;
        if (step.progress == ::foundation::alloc::PurgeProgress::flipped) return period;
    }
}

// The free spans of the process and the chunks of the host flip in one step.  Three steps give the
// pages of a free span back, and the chunks do not age in the first two of them.  So a chunk that
// went dirty at the start of the period keeps its pages up to the next one.
void spans_and_chunks_flip_together(TestRunnerCtx const& test) {
    constexpr std::size_t kSpanBytes = 4 * ::foundation::alloc::kSpanPurgeBytesPerStep.raw();
    auto const reader = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(test);
    ::fixy::Box<pages::HostChunkPurger> purger = mint_or_end(test, kNoDecay);
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_none());
    // Each chunk of the cases before is purged after two periods.
    static_cast<void>(run_period(test, reader, *purger));
    static_cast<void>(run_period(test, reader, *purger));
    static_cast<void>(::foundation::alloc::mint_node_span(
                          ::foundation::effects::testing::test().alloc,
                          ::foundation::alloc::SpanRequest{::fixy::ByteCount{kSpanBytes}, os::Placement{}})
                          .expect("the host maps the span of the case"));
    CRUCIBLE_TEST_ASSERT(test, run_period(test, reader, *purger).census.purged_spans.raw() == 0);
    ::foundation::heap::RootTesting::release_host_chunks(::foundation::effects::testing::test(), 1);
    Period const spans = run_period(test, reader, *purger);
    CRUCIBLE_TEST_ASSERT(test, spans.steps == 4 && spans.census.purged_spans.raw() == 1);
    CRUCIBLE_TEST_ASSERT(test, spans.census.purged_chunks.raw() == 0);
    Period const chunks = run_period(test, reader, *purger);
    CRUCIBLE_TEST_ASSERT(test, chunks.census.purged_spans.raw() == 0 && chunks.census.purged_chunks.raw() >= 1);
    pass(test, "  spans_and_chunks_flip_together: PASSED\n");
}

// A free block of the heap door whose pages were all written.
void leave_written_block(TestRunnerCtx const& test, std::size_t bytes) noexcept {
    ::foundation::alloc::AddressWord const block = RawHeap::take_of_address(test.cap(), ::fixy::ByteCount{bytes});
    CRUCIBLE_TEST_ASSERT(test, block != ::foundation::alloc::AddressWord{0});
    for (std::size_t offset = 0; offset < bytes; offset += kPageBytes)
        RawHeap::write_first_word(test.cap(),
                                  ::foundation::alloc::AddressWord{static_cast<std::uint64_t>(block) + offset}, 1);
    RawHeap::release_address(test.cap(), block);
}

// A purger with no decay, after the periods that purge each chunk, span and block of the cases before.
template <class Reader>
[[nodiscard]] ::fixy::Box<pages::HostChunkPurger> mint_after_the_cases_before(TestRunnerCtx const& test,
                                                                              Reader const& reader) noexcept {
    ::fixy::Box<pages::HostChunkPurger> purger = mint_or_end(test, kNoDecay);
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_none());
    static_cast<void>(run_period(test, reader, *purger));
    static_cast<void>(run_period(test, reader, *purger));
    return purger;
}

void large_blocks_count_as_returned_bytes(TestRunnerCtx const& test) {
    constexpr std::size_t kBytes = std::size_t{4} << 20;
    auto const reader = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(test);
    ::fixy::Box<pages::HostChunkPurger> purger = mint_after_the_cases_before(test, reader);
    leave_written_block(test, kBytes);
    CRUCIBLE_TEST_ASSERT(test, run_period(test, reader, *purger).census.purged_granules.raw() == 0);
    ::foundation::alloc::PurgeCensus const census = run_period(test, reader, *purger).census;
    CRUCIBLE_TEST_ASSERT(test, census.purged_granules.raw() == kBytes / ::foundation::alloc::kGranuleBytes);
    CRUCIBLE_TEST_ASSERT(test, census.purged_spans.raw() == 0 && census.purged_chunks.raw() == 0);
    CRUCIBLE_TEST_ASSERT(test, census.returned_bytes.raw() == kBytes);
    pass(test, "  large_blocks_count_as_returned_bytes: PASSED\n");
}

// The purger in the frame of a call takes a step with no look at the period, and its claim ends with the call.
void purger_in_a_frame_takes_a_step(TestRunnerCtx const& test) {
    ::foundation::heap::RootTesting::release_host_chunks(::foundation::effects::testing::test(), 1);
    std::size_t purged_chunks = 0;
    std::uint32_t flips = 0;
    auto const take_step = [&test, &purged_chunks, &flips](pages::HostChunkPurger& purger) noexcept {
        CRUCIBLE_TEST_ASSERT(test, pages::mint_host_chunk_purger(test, kNoDecay).is_none());
        ::foundation::alloc::PurgeStep const step = purger.step(test, ::foundation::alloc::FlipNews::heaps_too);
        purged_chunks += step.census.purged_chunks.raw();
        if (step.progress == ::foundation::alloc::PurgeProgress::flipped) ++flips;
    };
    while (flips < 2)
        CRUCIBLE_TEST_ASSERT(test, pages::with_host_chunk_purger(test, take_step));
    CRUCIBLE_TEST_ASSERT(test, purged_chunks >= 1);
    ::fixy::Box<pages::HostChunkPurger> const other = mint_or_end(test, kNoDecay);
    CRUCIBLE_TEST_ASSERT(test, !pages::with_host_chunk_purger(test, take_step) && flips == 2);
    pass(test, "  purger_in_a_frame_takes_a_step: PASSED\n");
}

using ::foundation::core::ThreadIdentity;

// One step as the memory helper makes it at a hit of a limit, or no value while another thread is inside of a step.
[[nodiscard]] ::foundation::core::Option<::foundation::alloc::PurgeStep> make_step_at_hit() noexcept {
    return pages::detail::try_step_at_hit_();
}
[[nodiscard]] ::foundation::alloc::PurgeStep make_step_at_hit_on_another_thread() noexcept {
    auto const [step] = ::fixy::thread::run_joined(
                            ::fixy::BgLoadCtx{::foundation::effects::testing::bg()}, ::fixy::thread::ThreadOptions{},
                            []() noexcept { return make_step_at_hit().expect("no other thread is inside of a step"); })
                            .expect("the host starts a thread");
    return step;
}
// Gives the turn of a step to a thread, or to no thread.
void plant_turn(ThreadIdentity thread) noexcept { pages::detail::purger_claim_cell.stepper.store_release(thread); }

// A thread that ended, so the process does not have it.
[[nodiscard]] ThreadIdentity identity_of_a_lost_thread() noexcept {
    auto const [thread] = ::fixy::thread::run_joined(
                              ::fixy::BgLoadCtx{::foundation::effects::testing::bg()}, ::fixy::thread::ThreadOptions{},
                              []() noexcept { return ::foundation::core::calling_thread_identity(); })
                              .expect("the host starts a thread");
    return thread;
}

// The steps at a hit of a limit come while a purger waits out its period, and the purger keeps that period.
void step_at_a_hit_comes_beside_a_purger(TestRunnerCtx const& test) {
    ::foundation::heap::RootTesting::release_host_chunks(::foundation::effects::testing::test(), 1);
    auto const reader = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(test);
    ::fixy::Box<pages::HostChunkPurger> purger = mint_or_end(test, kHourDecay);
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_none());
    std::size_t purged_chunks = 0;
    for (std::uint32_t flips = 0; flips < 2;) {
        ::foundation::alloc::PurgeStep const step = make_step_at_hit().expect("no other thread is inside of a step");
        purged_chunks += step.census.purged_chunks.raw();
        if (step.progress == ::foundation::alloc::PurgeProgress::flipped) ++flips;
    }
    CRUCIBLE_TEST_ASSERT(test, purged_chunks >= 1);
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_none());
    CRUCIBLE_TEST_ASSERT(test, purger->time_to_next_step(read_now(test, reader)) > pages::kBoxWait);
    pass(test, "  step_at_a_hit_comes_beside_a_purger: PASSED\n");
}

// A purger that finds another thread inside of a step returns at once with no step, and it comes again kBoxWait later.
void purger_waits_for_no_step_of_another_thread(TestRunnerCtx const& test) {
    using ::foundation::alloc::PurgeProgress;
    auto const reader = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(test);
    ::fixy::Box<pages::HostChunkPurger> purger = mint_or_end(test, kNoDecay);
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_none());
    plant_turn(identity_of_a_lost_thread());
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_none());
    CRUCIBLE_TEST_ASSERT(test, purger->time_to_next_step(read_now(test, reader)) == pages::kBoxWait);
    ::foundation::alloc::PurgeStep const step = purger->step(test, ::foundation::alloc::FlipNews::heaps_too);
    CRUCIBLE_TEST_ASSERT(test, step.progress == PurgeProgress::carried && step.census.purged_chunks.raw() == 0);
    CRUCIBLE_TEST_ASSERT(test, make_step_at_hit().is_none());
    plant_turn(ThreadIdentity::no_thread);
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_some());
    CRUCIBLE_TEST_ASSERT(test, purger->time_to_next_step(read_now(test, reader)) != pages::kBoxWait);
    pass(test, "  purger_waits_for_no_step_of_another_thread: PASSED\n");
}

// The child of a fork frees the turn of a thread that it does not have.  A thread that forks inside of a step has its
// turn in the child too.
void child_keeps_only_the_turn_of_its_own_thread(TestRunnerCtx const& test) {
    ::fixy::Box<pages::HostChunkPurger> const purger = mint_or_end(test, kHourDecay);
    auto const does_child_step = [&test](ThreadIdentity thread) noexcept {
        plant_turn(thread);
        fp::Child child = fp::spawn_child(test, [&test] noexcept {
                              CRUCIBLE_TEST_ASSERT(test, make_step_at_hit().is_some());
                          }).expect("the test starts a child");
        plant_turn(ThreadIdentity::no_thread);
        return fp::wait(std::move(child)).expect("the test waits for its child").is_exit_with(0);
    };
    CRUCIBLE_TEST_ASSERT(test, does_child_step(identity_of_a_lost_thread()));
    CRUCIBLE_TEST_ASSERT(test, !does_child_step(::foundation::core::calling_thread_identity()));
    pass(test, "  child_keeps_only_the_turn_of_its_own_thread: PASSED\n");
}

// The block is three steps long, so the first steps are carried, and two threads make them in turns: the purger and a step
// at a hit of a limit.  Each step goes on where the other thread stopped.  The pages that it returned leave the missing ones
// at once, so no step offers a page of a heap at rest for them.
void two_threads_end_a_shortage_with_large_blocks(TestRunnerCtx const& test) {
    constexpr std::size_t kBytes = 3 * ::foundation::alloc::kLargePurgeGranules * ::foundation::alloc::kGranuleBytes;
    constexpr std::uint64_t kMissing = kBytes / kPageBytes;
    auto const reader = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(test);
    ::fixy::Box<pages::HostChunkPurger> purger = mint_after_the_cases_before(test, reader);
    leave_written_block(test, kBytes);
    static_cast<void>(run_period(test, reader, *purger));
    ::foundation::alloc::process_shortage.note_look(kMissing, 0);
    std::uint64_t returned = 0;
    std::uint32_t steps = 0;
    for (bool has_flipped = false; !has_flipped; ++steps) {
        ::foundation::alloc::PurgeStep const step =
            steps % 2 == 0
                ? purger->purge(test, read_now(test, reader)).expect("a decay of zero takes a step at each call")
                : make_step_at_hit_on_another_thread();
        std::size_t const granules = step.census.purged_granules.raw();
        CRUCIBLE_TEST_ASSERT(test, granules == (steps < 3 ? ::foundation::alloc::kLargePurgeGranules : 0U));
        returned += granules * (::foundation::alloc::kGranuleBytes / kPageBytes);
        CRUCIBLE_TEST_ASSERT(test, ::foundation::alloc::process_shortage.pages_to_offer(0) == kMissing - returned);
        CRUCIBLE_TEST_ASSERT(test, step.census.offered_pages.raw() == 0);
        has_flipped = step.progress == ::foundation::alloc::PurgeProgress::flipped;
    }
    CRUCIBLE_TEST_ASSERT(test, steps >= 3 && returned == kMissing);
    CRUCIBLE_TEST_ASSERT(test, ::foundation::alloc::process_shortage.is_covered());
    ::foundation::alloc::process_shortage.note_look(0, 0);
    pass(test, "  two_threads_end_a_shortage_with_large_blocks: PASSED\n");
}

// A fork comes in the middle of a step of another thread, which has the granules of a free large block in its call.  The
// child frees the turn of that thread, and its own steps give the pages of that call back too.
void child_ends_the_large_step_of_a_lost_thread(TestRunnerCtx const& test) {
    constexpr std::size_t kBytes = std::size_t{4} << 20;
    constexpr std::size_t kGranules = kBytes / ::foundation::alloc::kGranuleBytes;
    auto const reader = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(test);
    ::fixy::Box<pages::HostChunkPurger> purger = mint_after_the_cases_before(test, reader);
    leave_written_block(test, kBytes);
    static_cast<void>(run_period(test, reader, *purger));
    ThreadIdentity const lost = identity_of_a_lost_thread();
    std::size_t const granules = ::foundation::heap::LargeTesting::with_open_purge(test.cap(), [&test, lost] noexcept {
        plant_turn(lost);
        fp::Child child = fp::spawn_child(test, [&test] noexcept {
                              std::size_t purged = 0;
                              for (std::uint32_t flips = 0; flips < 3;) {
                                  ::foundation::alloc::PurgeStep const step =
                                      make_step_at_hit().expect("the hook of the child frees the turn");
                                  purged += step.census.purged_granules.raw();
                                  if (step.progress == ::foundation::alloc::PurgeProgress::flipped) ++flips;
                              }
                              CRUCIBLE_TEST_ASSERT(test, purged == kGranules);
                          }).expect("the test starts a child");
        plant_turn(ThreadIdentity::no_thread);
        CRUCIBLE_TEST_ASSERT(test, fp::wait(std::move(child)).expect("the test waits for its child").is_exit_with(0));
    });
    CRUCIBLE_TEST_ASSERT(test, granules == kGranules);
    pass(test, "  child_ends_the_large_step_of_a_lost_thread: PASSED\n");
}

// The counts of the host source: its flips, the news that the heaps hear of, and the flips that ask them.

struct FlipCounts {
    std::uint32_t epoch = 0;
    std::uint32_t told = 0;
    std::uint32_t asked = 0;

    [[nodiscard]] FlipCounts plus(FlipCounts more) const noexcept {
        return FlipCounts{.epoch = epoch + more.epoch, .told = told + more.told, .asked = asked + more.asked};
    }
    [[nodiscard]] friend bool operator==(FlipCounts, FlipCounts) noexcept = default;
};
[[nodiscard]] FlipCounts read_flips() noexcept {
    FlipCounts counts{};
    ::foundation::heap::RootTesting::with_host_source(
        ::foundation::effects::testing::test(), [&counts](::foundation::alloc::ChunkSource& source) noexcept {
            counts =
                FlipCounts{.epoch = source.purge_epoch(), .told = source.told_epoch(), .asked = source.asked_epoch()};
        });
    return counts;
}

// The caller of a step says who hears of its flip.  The news of a period flips nothing and asks no heap.
void step_tells_the_heaps_only_when_its_caller_says_so(TestRunnerCtx const& test) {
    using ::foundation::alloc::FlipNews;
    auto const flip = [&test](FlipNews news) noexcept {
        bool has_flipped = false;
        while (!has_flipped) {
            bool const has_run = pages::with_host_chunk_purger(
                test, [&test, &has_flipped, news](pages::HostChunkPurger& purger) noexcept {
                    has_flipped = purger.step(test, news).progress == ::foundation::alloc::PurgeProgress::flipped;
                });
            CRUCIBLE_TEST_ASSERT(test, has_run);
        }
    };
    FlipCounts const before = read_flips();
    flip(FlipNews::sources_only);
    FlipCounts const alone = read_flips();
    CRUCIBLE_TEST_ASSERT(test, alone == before.plus({.epoch = 1}));
    flip(FlipNews::heaps_too);
    FlipCounts const asked = read_flips();
    CRUCIBLE_TEST_ASSERT(test, asked == alone.plus({.epoch = 1, .told = 1, .asked = 1}));
    bool const has_run = pages::with_host_chunk_purger(
        test, [&test](pages::HostChunkPurger& purger) noexcept { purger.tell_period(test); });
    CRUCIBLE_TEST_ASSERT(test, has_run && read_flips() == asked.plus({.told = 1}));
    pass(test, "  step_tells_the_heaps_only_when_its_caller_says_so: PASSED\n");
}

// Gives two pages of a reservation back in one list.
void give_two_ranges_back() noexcept {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    std::size_t const page = os::host_page_bytes().raw();
    os::Reservation reservation =
        os::reserve(::fixy::ByteCount{4 * page}, os::ReserveAlignment::page).expect("the host reserves four pages");
    os::CommittedRange const whole = reservation.commit(reservation.whole()).expect("the host commits four pages");
    os::DecommitRanges ranges{};
    for (std::size_t const start : ::fixy::FixedArray<std::size_t, 2>{0, 2 * page}) {
        os::RangeStart const first{::fixy::ByteCount{start}};
        static_cast<void>(
            ranges.append(reservation.part_of(whole, first, ::fixy::ByteCount{page}).expect("a page of the range"))
                .expect("the list has room for two ranges"));
    }
    CRUCIBLE_TEST_ASSERT(test, reservation.decommit_all(ranges).is_empty());
}

// A thread with a filter refuses the call for many ranges, and then no thread of the process asks for it.
// After a flip of the purger, the next list of a thread with no filter finds the call again.
void flip_lets_the_next_list_ask_again(TestRunnerCtx const& test) {
    if (!os::has_call_for_ranges()) return;
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const refused =
        ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, []() noexcept {
            if (!::crucible::test::filter_call({.call = ::crucible::test::FilteredSyscall::process_madvise,
                                                .mask = 0,
                                                .error = ::fixy::some(os::Errno::eperm)})) {
                return false;
            }
            give_two_ranges_back();
            return true;
        }).expect("the host starts the thread of the case");
    if (!refused.at(::fixy::index<0>())) {
        ::fixy::report(::fixy::Sink::Err, "[skipped] the host refuses a filter of the system calls of a thread\n");
        return;
    }
    give_two_ranges_back();
    CRUCIBLE_TEST_ASSERT(test, !os::has_call_for_ranges());
    ::fixy::Box<pages::HostChunkPurger> purger = mint_or_end(test, kNoDecay);
    static_cast<void>(purger->trim(test));
    give_two_ranges_back();
    CRUCIBLE_TEST_ASSERT(test, os::has_call_for_ranges());
    pass(test, "  flip_lets_the_next_list_ask_again: PASSED\n");
}

// The planted time of the looks at the boxes in nanoseconds.
constinit ::fixy::Atomic<std::uint64_t> planted_nanoseconds{1000000000000ULL};

[[nodiscard]] os::KernelTimespec planted_time() noexcept {
    constexpr std::uint64_t kSecond = 1000000000;
    std::uint64_t const now = planted_nanoseconds.load_acquire();
    return os::KernelTimespec{::foundation::core::narrow<std::int64_t>(now / kSecond).expect("a small time"),
                              ::foundation::core::narrow<std::int64_t>(now % kSecond).expect("a small time")};
}

// Takes four whole chunks and frees them, so the heap has free pages with no block in a bin.
void free_whole_chunks(alloc::HeapState& heap) noexcept {
    constexpr alloc::SizeClass kWholeChunk = alloc::SizeClass::constant<alloc::kSizeClassCount>();
    ::fixy::FixedArray<alloc::AddressWord, 4> blocks{};
    for (::fixy::Index<4> const index : ::fixy::IndexRange<4>{})
        blocks.set(index, RawHeap::allocate(::foundation::effects::testing::test(), heap, kWholeChunk));
    for (alloc::AddressWord const block : blocks)
        RawHeap::release(::foundation::effects::testing::test(), heap, kWholeChunk, block);
    heap.flush_bins();
}

// The look of the heap of the thread at the end of a task, which starts a page step after a flip.
void end_task() noexcept {
    static_cast<void>(alloc::flush_thread_outbox(::foundation::effects::testing::test().alloc));
}

// When a heap found a page that is due after a flip, the purger looks at the boxes of the heaps kBoxWait
// after that flip.  Each look that finds none doubles the time to the next one, up to the next flip, and a
// look gives no step.  With no due page, and with no flip, the purger wakes for its next step alone.
void looks_at_the_boxes_get_rarer(TestRunnerCtx const& test) {
    ::fixy::Option<os::VdsoClockFunction> const before =
        ::fixy::time::plant_clock(test, ::fixy::some(&::fixy::time::read_planted_clock<&planted_time>));
    auto const reader = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(test);
    auto const pass_time = [](std::uint64_t nanoseconds) noexcept {
        static_cast<void>(planted_nanoseconds.fetch_add_acq_rel(nanoseconds));
    };
    {
        ::fixy::Box<pages::HostChunkPurger> purger = mint_or_end(test, pages::kHostChunkDecay);
        auto const next = [&test, &reader, &purger]() noexcept {
            return purger->time_to_next_step(read_now(test, reader)).raw();
        };
        std::uint64_t const decay = pages::kHostChunkDecay.raw();
        CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_none() && next() == decay);
        free_whole_chunks(alloc::claim_thread_heap(::foundation::effects::testing::test().alloc));
        // A slow path before the trim can find a due page too, and the flips of the trim end its word.
        static_cast<void>(purger->trim(test));
        for (std::size_t period = 0; period < 6; ++period) {
            pass_time(next());
            while (purger->purge(test, read_now(test, reader)).expect("the decay time passed").progress
                   == alloc::PurgeProgress::carried) {}
            // The heap looks in the period 1, so its pages are due after the flip that starts the period 2.
            // Its look in the period 4 finds these pages, and no page that is due at a later flip.  The step
            // that starts the period 5 serves that box, so its heap can have a next one.
            if (period == 1 || period == 4) end_task();
            bool const can_have_a_box = period == 2 || period == 5;
            std::uint64_t rest = decay;
            for (std::uint64_t wait = pages::kBoxWait.raw(); can_have_a_box && wait < rest; wait *= 2) {
                CRUCIBLE_TEST_ASSERT(test, next() == wait);
                pass_time(wait - 1);
                CRUCIBLE_TEST_ASSERT(test, next() == 1);
                pass_time(1);
                CRUCIBLE_TEST_ASSERT(test, next() == 0);
                CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_none());
                rest -= wait;
            }
            CRUCIBLE_TEST_ASSERT(test, next() == rest);
        }
    }
    static_cast<void>(::fixy::time::plant_clock(test, before));
    pass(test, "  looks_at_the_boxes_get_rarer: PASSED\n");
}

// True when a box of the heap waits for the purger.
[[nodiscard]] bool is_box_full(alloc::HeapState& heap) noexcept {
    return RawHeap::with_run_boxes(::foundation::effects::testing::test(), heap, [](alloc::HeapBoxes& boxes) noexcept {
        alloc::RepairCount const now{alloc::alloc_root_.repairs()};
        bool is_full = false;
        for (alloc::BoxPlace const place : ::fixy::IndexRange<alloc::kBoxesOfHeap>{})
            is_full = is_full || (boxes.is_open_at(place) && boxes.at(place).state().waits_for_purger(now));
        return is_full;
    });
}

// True when the purger gave each box back, and the heap did not see the answers.
[[nodiscard]] bool is_box_back(alloc::HeapState& heap) noexcept {
    return !is_box_full(heap) && RawHeap::has_open_box(::foundation::effects::testing::test(), heap);
}

// While the page step of a heap goes on, the purger looks again kBoxWait after each box of it.  The heap
// walks its earlier step over some flips, and it tells no due page of the last ones.  So after a flip, the look
// comes kBoxWait later at most, also when the wait before the flip was longer.
void box_of_a_long_step_brings_the_next_look_soon(TestRunnerCtx const& test) {
    if (!os::has_call_for_ranges()) return;
    constexpr alloc::SizeClass kPageClass = alloc::SizeClass::constant<28>();
    // The case fills the boxes fewer than twelve times.
    constexpr std::size_t kBlocks = 2 * 12 * alloc::kBoxesOfHeap * std::size_t{alloc::kRunsOfBox};
    // The wait doubles from kBoxWait up to the decay time, which takes eleven looks.
    constexpr std::size_t kMostLooks = 32;
    ::fixy::Option<os::VdsoClockFunction> const before =
        ::fixy::time::plant_clock(test, ::fixy::some(&::fixy::time::read_planted_clock<&planted_time>));
    auto const reader = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(test);
    alloc::HeapState& heap = alloc::claim_thread_heap(::foundation::effects::testing::test().alloc);
    {
        ::fixy::Box<pages::HostChunkPurger> purger = mint_or_end(test, pages::kHostChunkDecay);
        CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_none());
        // Each call of the purger that is due at this moment.
        auto const run_due_calls = [&test, &reader, &purger]() noexcept {
            while (purger->time_to_next_step(read_now(test, reader)).raw() == 0)
                static_cast<void>(purger->purge(test, read_now(test, reader)));
        };
        auto const pass_time = [&run_due_calls](os::Nanoseconds time) noexcept {
            static_cast<void>(planted_nanoseconds.fetch_add_acq_rel(time.raw()));
            run_due_calls();
        };
        auto const flip = [&pass_time]() noexcept { pass_time(pages::kHostChunkDecay); };
        // Two slices of the page step, so one of them reads the answers and fills the boxes again.
        auto const run_two_slices = [&heap]() noexcept {
            std::uint64_t const end = heap.ticks().word() + 2 * alloc::kPageSliceGap;
            while (heap.ticks().word() < end) {
                heap.flush_bins();
                alloc::SizeClass const smallest = alloc::SizeClass::constant<1>();
                RawHeap::release(::foundation::effects::testing::test(), heap, smallest,
                                 RawHeap::allocate(::foundation::effects::testing::test(), heap, smallest));
            }
        };
        for (std::size_t look = 0; look < 2; ++look) {
            flip();
            end_task();
        }
        ::fixy::FixedArray<alloc::AddressWord, kBlocks> blocks{};
        for (::fixy::Index<kBlocks> const index : ::fixy::IndexRange<kBlocks>{})
            blocks.set(index, RawHeap::allocate(::foundation::effects::testing::test(), heap, kPageClass));
        auto const release_each_second = [&heap, &blocks](std::size_t first) noexcept {
            for (::fixy::Index<kBlocks> const index : ::fixy::IndexRange<kBlocks>{})
                if (index.raw() % 2 == first)
                    RawHeap::release(::foundation::effects::testing::test(), heap, kPageClass, blocks.at(index));
            heap.flush_bins();
        };
        release_each_second(0);
        // The takes made the heap busy, so its first step after them has one slice for each chunk.
        flip();
        end_task();
        for (std::size_t chunk = 0; chunk <= kBlocks / alloc::kPagesPerChunk; ++chunk)
            run_two_slices();
        flip();
        end_task();
        auto const next = [&test, &reader, &purger]() noexcept {
            return purger->time_to_next_step(read_now(test, reader));
        };
        CRUCIBLE_TEST_ASSERT(test, is_box_full(heap));
        pass_time(pages::kBoxWait);
        CRUCIBLE_TEST_ASSERT(test, is_box_back(heap) && next() == pages::kBoxWait);
        for (std::size_t period = 0; period < 2; ++period) {
            // The heap has no slow path up to the flip, so the looks find no box, and the wait grows.
            for (std::size_t look = 0; look < 5; ++look)
                pass_time(next());
            CRUCIBLE_TEST_ASSERT(test, next() > pages::kBoxWait);
            // The steps of the purger go on up to the flip, and the flip does not end the looks.
            std::size_t looks_to_flip = 0;
            for (; looks_to_flip < kMostLooks && next() != pages::kBoxWait; ++looks_to_flip)
                pass_time(next());
            CRUCIBLE_TEST_ASSERT(test, looks_to_flip < kMostLooks && "a flip inside of a step brings an early look");
            run_two_slices();
            CRUCIBLE_TEST_ASSERT(test, is_box_full(heap));
            pass_time(pages::kBoxWait);
            CRUCIBLE_TEST_ASSERT(test, is_box_back(heap) && next() == pages::kBoxWait);
        }
        // A period with no box ends the looks, so an idle heap in the middle of its step wakes nobody.
        std::size_t looks = 0;
        for (; looks < kMostLooks && next() != pages::kHostChunkDecay; ++looks)
            pass_time(next());
        CRUCIBLE_TEST_ASSERT(test, looks < kMostLooks);
        release_each_second(1);
    }
    static_cast<void>(::fixy::time::plant_clock(test, before));
    pass(test, "  box_of_a_long_step_brings_the_next_look_soon: PASSED\n");
}

// A look that finds a full box gives its pages back, and the next look comes kBoxWait later.  A purger that
// ends leaves a full box to its heap.
void purger_serves_the_box_of_a_heap(TestRunnerCtx const& test) {
    ::fixy::Option<os::VdsoClockFunction> const before =
        ::fixy::time::plant_clock(test, ::fixy::some(&::fixy::time::read_planted_clock<&planted_time>));
    auto const reader = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(test);
    alloc::HeapState& heap = alloc::claim_thread_heap(::foundation::effects::testing::test().alloc);
    {
        ::fixy::Box<pages::HostChunkPurger> purger = mint_or_end(test, pages::kHostChunkDecay);
        CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_none());
        // The next flip, and the look of the heap after it.
        auto const flip_and_look = [&test, &reader, &purger]() noexcept {
            static_cast<void>(planted_nanoseconds.fetch_add_acq_rel(pages::kHostChunkDecay.raw()));
            while (purger->purge(test, read_now(test, reader)).expect("the decay time passed").progress
                   == alloc::PurgeProgress::carried) {}
            end_task();
        };
        // The heap is slow after its second look, and the pages of a phase are due at the second flip.
        auto const fill_the_box = [&heap, &flip_and_look]() noexcept {
            flip_and_look();
            flip_and_look();
            free_whole_chunks(heap);
            flip_and_look();
            flip_and_look();
        };
        fill_the_box();
        CRUCIBLE_TEST_ASSERT(test, is_box_full(heap));
        static_cast<void>(planted_nanoseconds.fetch_add_acq_rel(pages::kBoxWait.raw()));
        CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_none());
        CRUCIBLE_TEST_ASSERT(test, is_box_back(heap));
        CRUCIBLE_TEST_ASSERT(test, purger->time_to_next_step(read_now(test, reader)) == pages::kBoxWait);
        // A step serves the box too.
        fill_the_box();
        CRUCIBLE_TEST_ASSERT(test, is_box_full(heap));
        static_cast<void>(planted_nanoseconds.fetch_add_acq_rel(pages::kHostChunkDecay.raw()));
        CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_some());
        CRUCIBLE_TEST_ASSERT(test, is_box_back(heap));
        fill_the_box();
        CRUCIBLE_TEST_ASSERT(test, is_box_full(heap));
    }
    CRUCIBLE_TEST_ASSERT(test, is_box_back(heap));
    static_cast<void>(::fixy::time::plant_clock(test, before));
    pass(test, "  purger_serves_the_box_of_a_heap: PASSED\n");
}
}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    // The test purges the process itself, so the process has no memory helper.
    ::fixy::pages::set_memory_helper(::fixy::BgLoadCtx{::foundation::effects::testing::bg()},
                                     ::fixy::pages::MemoryHelper::off);
    // The first four cases need a process with no root, and the last of them
    // mints the first purger of this process, which can make it.  One dirty
    // chunk then makes the root, so each later case purges a real host source.
    steps_make_no_root(test);
    purge_lives_under_an_address_limit(test);
    block_needs_a_window(test);
    purge_makes_no_root(test);
    ::foundation::heap::RootTesting::release_host_chunks(::foundation::effects::testing::test(), 1);
    step_with_a_ready_root_ends(test);
    one_purger_lives_at_a_time(test);
    first_purge_starts_the_period(test);
    long_decay_waits(test);
    kept_reading_purges_nothing(test);
    trim_keeps_the_period(test);
    next_step_waits_out_the_decay(test);
    long_generation_carries_its_steps(test);
    spans_and_chunks_flip_together(test);
    large_blocks_count_as_returned_bytes(test);
    purger_in_a_frame_takes_a_step(test);
    step_at_a_hit_comes_beside_a_purger(test);
    purger_waits_for_no_step_of_another_thread(test);
    child_keeps_only_the_turn_of_its_own_thread(test);
    two_threads_end_a_shortage_with_large_blocks(test);
    child_ends_the_large_step_of_a_lost_thread(test);
    step_tells_the_heaps_only_when_its_caller_says_so(test);
    flip_lets_the_next_list_ask_again(test);
    looks_at_the_boxes_get_rarer(test);
    purger_serves_the_box_of_a_heap(test);
    box_of_a_long_step_brings_the_next_look_soon(test);
    pass(test, "test_os_chunk_purger: PASSED\n");
    return 0;
}
