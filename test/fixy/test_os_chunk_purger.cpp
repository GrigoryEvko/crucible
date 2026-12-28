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
//   - The purger in the frame of a call takes a step with no look at the
//     period.  The call does nothing while another purger lives.
//   - A thread with a filter refuses the call for many ranges for the process.  After a
//     flip of the purger, a list of another thread finds the call again.
//
// The readings come from a reader of CLOCK_MONOTONIC.  Each check reads
// only whether a purge ran, so no check waits for the clock.

#include <fixy/os/ChunkPurger.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ClockSource.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/alloc/Purge.h>
#include <foundation/alloc/Root.h>
#include <foundation/alloc/Spans.h>
#include <foundation/alloc/Window.h>
#include <foundation/core/Convert.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/RootTesting.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PageSource.h>

#include "../filtered_call.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace fp = ::fixy::process;
namespace os = ::foundation::os;
namespace pages = ::fixy::pages;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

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

// The purger in the frame of a call takes a step with no look at the period, and its claim ends with the call.
void purger_in_a_frame_takes_a_step(TestRunnerCtx const& test) {
    ::foundation::heap::RootTesting::release_host_chunks(::foundation::effects::testing::test(), 1);
    std::size_t purged_chunks = 0;
    std::uint32_t flips = 0;
    auto const take_step = [&test, &purged_chunks, &flips](pages::HostChunkPurger& purger) noexcept {
        CRUCIBLE_TEST_ASSERT(test, pages::mint_host_chunk_purger(test, kNoDecay).is_none());
        ::foundation::alloc::PurgeStep const step = purger.step(test);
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
}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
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
    purger_in_a_frame_takes_a_step(test);
    flip_lets_the_next_list_ask_again(test);
    pass(test, "test_os_chunk_purger: PASSED\n");
    return 0;
}
