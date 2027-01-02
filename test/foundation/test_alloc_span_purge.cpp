// The purge of the free spans of a span source (the purge of
// foundation/alloc/Spans.h).  A period here is the steps of the purge up to the one
// that finds nothing more, and the flip after them.
//
//   - A free span waits one period on the older stack with its pages, and its pages go
//     back in the next one.  The take of the purged span maps nothing, and the span reads
//     zero with no write.
//   - A take for a thread that writes the first bytes of a purged span now gives pages to
//     the units of these bytes, and to no other unit.
//   - A span that a take needs in each period keeps its pages, and a span beside it that
//     no take needs goes back.
//   - A span of more bytes than one step goes back in parts, from its end on.  A take
//     between two steps gets it, and it counts only the bytes that can hold data.  After
//     its next give, the whole span counts again.
//   - The spans of one step go back in one call of the kernel, and no step asks for the access
//     of a span again.
//   - A span whose decommit the kernel refuses keeps its bytes on the node stack, and the
//     purge ends.  When the kernel refuses one span of a step and takes the others, only that
//     span keeps its bytes.
//   - A refused take finds the spans of the aged stacks.  It unmaps a purged span before
//     one that holds pages.
//   - When the kernel gives no address space for the heads of the aged stacks, a flip moves
//     no span, and each span stays on its node stack.
//   - Four threads take, write and end spans while a fifth one purges with no pause.  No
//     span has two owners, no zeroed span holds an old byte, and no span is lost.  The case
//     runs with spans of more than one step, and with many small ones for each step.
//
// The cases of a take in the middle of a flip are in test_alloc_take_refusals.cpp, which
// moves the clock.

#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Purge.h>
#include <foundation/alloc/Spans.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/NumaPlacement.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Immortal.h>
#include <foundation/core/List.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/KernelFloor.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/Poison.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "../filtered_call.h"
#include "../test_part.h"
#include "filled_run.h"
#include "limited_child.h"
#include "smaps_record.h"

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace fp = ::fixy::process;
namespace os = ::foundation::os;

using ::crucible::test::require_clean_exit;
using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

constexpr std::size_t kMiB = std::size_t{1} << 20;
constexpr std::size_t kUnitBytes = core::kHugePageBytes.raw();
constexpr std::size_t kStepBytes = alloc::kSpanPurgeBytesPerStep.raw();
constexpr std::uint8_t kStamp = 0xA5;

// The node 0 of the host, which each host has, and its stacks.
constexpr os::NumaNodeId kNodeZero = os::NumaNodeId::constant<0>();
constexpr alloc::NodeStackIndex kNodeZeroStacks{core::StaticIndex<0>{}};

[[nodiscard]] alloc::SpanRequest request_of(std::size_t bytes) noexcept {
    return alloc::SpanRequest{core::ByteCount{bytes}, os::Placement::on_node(kNodeZero)};
}

[[nodiscard]] alloc::SpanRegistry fresh_registry() noexcept {
    return alloc::reserve_span_registry(core::ElementCount{4096}).expect("the host reserves a registry");
}

// The class of a span of the bytes, which are a class of the stacks.
[[nodiscard]] alloc::SpanClass class_of(std::size_t bytes) noexcept {
    return alloc::span_class_of(core::NonZeroCount::check(core::ElementCount{bytes / kUnitBytes})
                                    .expect("a span holds one unit or more"))
        .expect("the bytes of the case have a class");
}

// The spans on the three stacks of the class of the bytes on node 0.
struct StackCounts final {
    std::size_t node = 0;
    std::size_t older = 0;
    std::size_t purged = 0;

    [[nodiscard]] friend constexpr bool operator==(StackCounts const&, StackCounts const&) noexcept = default;
};

[[nodiscard]] StackCounts counts_of(alloc::SpanSource const& source, std::size_t bytes) noexcept {
    alloc::SpanClass const span_class = class_of(bytes);
    return StackCounts{.node = source.held_on(kNodeZeroStacks, span_class).raw(),
                       .older = source.aged_on(kNodeZeroStacks, span_class, alloc::AgedStack::older).raw(),
                       .purged = source.aged_on(kNodeZeroStacks, span_class, alloc::AgedStack::purged).raw()};
}

// The one purger of the sources of the test.  One thread of a case purges its source, so
// the purger makes the proof at each call.
class TestPurger final {
public:
    [[nodiscard]] static alloc::PurgeStep step(alloc::SpanSource& source) noexcept {
        alloc::SpanPurgeWriter<TestPurger> const writer{};
        return source.purge_older(writer);
    }

    static void flip(alloc::SpanSource& source) noexcept {
        alloc::SpanPurgeWriter<TestPurger> const writer{};
        source.flip(writer);
    }

    // The steps of one period and its flip, and the sum of their censuses.
    [[nodiscard]] static alloc::PurgeCensus run_period(alloc::SpanSource& source) noexcept {
        alloc::PurgeStep one = step(source);
        alloc::PurgeCensus total = one.census;
        while (one.progress == alloc::PurgeProgress::carried) {
            one = step(source);
            total = alloc::add_census(total, one.census);
        }
        flip(source);
        return total;
    }
};

// The resident bytes of the mapping that holds the address.
[[nodiscard]] std::uint64_t resident_at(TestRunnerCtx const& test, std::uintptr_t address) noexcept {
    return ::crucible::test::record_of_mapping(test, address).expect("a mapping holds the address").resident_bytes;
}

// True when each byte of the view reads zero.
[[nodiscard]] bool reads_zero(core::View<std::uint8_t const> bytes) noexcept {
    return ::crucible::test::holds_only(bytes, 0);
}

// The same for the zeroed form of a span that a take gave.
[[nodiscard]] bool reads_zero_when_zeroed(alloc::UnwrittenSpan taken) noexcept {
    alloc::NodeSpan span = std::move(taken).zeroed();
    return reads_zero(span.view());
}

// The count of the pages of the bytes that have a frame.
[[nodiscard]] std::size_t pages_with_frame(core::View<std::uint8_t const> bytes) noexcept {
    constexpr ::fixy::InitLoadCtx kStartup{::foundation::effects::testing::init()};
    ::fixy::numa::PageNodeCensus const census =
        ::fixy::numa::census_page_nodes(kStartup, bytes).expect("the kernel gives the node of each page");
    return census.pages() - census.pages_without_node();
}

// Takes a span of the bytes, writes each byte, and ends it.  It gives the address.
[[nodiscard]] std::uintptr_t give_written_span(alloc::SpanSource& source, std::size_t bytes) noexcept {
    alloc::NodeSpan span = source.take(request_of(bytes)).expect("the source gives a span of the case");
    core::fill(span.view(), kStamp);
    return span.address();
}

void idle_span_loses_its_pages_after_two_flips(TestRunnerCtx const& test) {
    alloc::SpanSource source{fresh_registry()};
    std::uintptr_t const address = give_written_span(source, kStepBytes);
    std::uint64_t const resident = resident_at(test, address);
    CRUCIBLE_TEST_ASSERT(test, TestPurger::run_period(source).purged_spans.raw() == 0);
    CRUCIBLE_TEST_ASSERT(test, counts_of(source, kStepBytes) == StackCounts{.older = 1});
    CRUCIBLE_TEST_ASSERT(test, resident_at(test, address) == resident);
    CRUCIBLE_TEST_ASSERT(test, TestPurger::run_period(source).purged_spans.raw() == 1);
    CRUCIBLE_TEST_ASSERT(test, counts_of(source, kStepBytes) == StackCounts{.purged = 1});
    CRUCIBLE_TEST_ASSERT(test, resident_at(test, address) == resident - kStepBytes);
    // A purged span stays purged, and the purge asks the kernel for nothing more.  The span keeps its
    // poison up to its next take.
    CRUCIBLE_TEST_ASSERT(test, TestPurger::run_period(source).purged_spans.raw() == 0);
    CRUCIBLE_TEST_ASSERT(test, os::is_poisoned_at(address) == os::kPoisonEndsAccess);
    alloc::UnwrittenSpan again = source.take_unwritten(request_of(kStepBytes)).expect("the purged span");
    CRUCIBLE_TEST_ASSERT(test, !os::is_poisoned_at(address));
    CRUCIBLE_TEST_ASSERT(test, again.address() == address && again.old_bytes().raw() == 0);
    alloc::SpanCounts const counts = source.counts();
    CRUCIBLE_TEST_ASSERT(test, counts.fresh_maps == 1 && counts.stack_takes == 1 && counts.unmaps == 0);
    CRUCIBLE_TEST_ASSERT(test, reads_zero_when_zeroed(std::move(again)));
    pass(test, "  idle_span_loses_its_pages_after_two_flips: PASSED\n");
}

// A take for a thread that writes the first bytes now gives pages to the first units of a purged span too.  The
// units past these bytes have no page, and the span has no advice for huge pages after the take.
void huge_take_gives_a_purged_span_its_first_units(TestRunnerCtx const& test) {
    constexpr std::size_t kNamedBytes = 4 * kMiB;
    // A unit is no huge page on a host with larger pages, so the take writes nothing there.
    std::size_t const units = os::host_page_bytes().raw() == os::kHugeUnitPageBytes ? 2 : 0;
    alloc::SpanSource source{fresh_registry()};
    std::uintptr_t const address = give_written_span(source, kStepBytes);
    static_cast<void>(TestPurger::run_period(source));
    CRUCIBLE_TEST_ASSERT(test, TestPurger::run_period(source).purged_spans.raw() == 1);
    alloc::NodeSpan const again =
        source.take_unwritten_huge(request_of(kStepBytes), core::ByteCount{kNamedBytes}, test.cap().block)
            .expect("the purged span")
            .zeroed();
    CRUCIBLE_TEST_ASSERT(test, again.address() == address && source.counts().fresh_maps == 1);
    CRUCIBLE_TEST_ASSERT(test, pages_with_frame(again.view().prefix_up_to(kNamedBytes)) >= units);
    CRUCIBLE_TEST_ASSERT(test, pages_with_frame(again.view().suffix_after(kNamedBytes)) == 0);
    CRUCIBLE_TEST_ASSERT(test, ::crucible::test::advice_of_mapping(test, address)
                                   == ::crucible::test::MappingAdvice::no_huge);
    pass(test, "  huge_take_gives_a_purged_span_its_first_units: PASSED\n");
}

void used_span_keeps_its_pages(TestRunnerCtx const& test) {
    alloc::SpanSource source{fresh_registry()};
    std::uintptr_t idle = 0;
    std::uintptr_t used = 0;
    {
        alloc::NodeSpan first = source.take(request_of(kStepBytes)).expect("the span that stays idle");
        alloc::NodeSpan second = source.take(request_of(kStepBytes)).expect("the span that each period needs");
        core::fill(first.view(), kStamp);
        core::fill(second.view(), kStamp);
        idle = first.address();
        used = second.address();
        // The second span ends last, so it is on the top of the stack.
        static_cast<void>(alloc::NodeSpan{std::move(first)});
        static_cast<void>(alloc::NodeSpan{std::move(second)});
    }
    std::size_t purged = 0;
    for (std::size_t period = 0; period < 4; ++period) {
        purged += TestPurger::run_period(source).purged_spans.raw();
        alloc::UnwrittenSpan const span = source.take_unwritten(request_of(kStepBytes)).expect("a free span");
        CRUCIBLE_TEST_ASSERT(test, span.address() == used && span.old_bytes().raw() == kStepBytes);
    }
    CRUCIBLE_TEST_ASSERT(test, purged == 1);
    CRUCIBLE_TEST_ASSERT(test, counts_of(source, kStepBytes) == (StackCounts{.node = 1, .purged = 1}));
    alloc::NodeSpan const kept = source.take(request_of(kStepBytes)).expect("the span on the node stack");
    alloc::UnwrittenSpan const empty = source.take_unwritten(request_of(kStepBytes)).expect("the purged span");
    CRUCIBLE_TEST_ASSERT(test, empty.address() == idle && empty.old_bytes().raw() == 0);
    CRUCIBLE_TEST_ASSERT(test, source.counts().fresh_maps == 2);
    pass(test, "  used_span_keeps_its_pages: PASSED\n");
}

void long_span_goes_back_in_parts(TestRunnerCtx const& test) {
    constexpr std::size_t kLongBytes = 4 * kStepBytes;
    alloc::SpanSource source{fresh_registry()};
    std::uintptr_t const address = give_written_span(source, kLongBytes);
    std::uint64_t const resident = resident_at(test, address);
    static_cast<void>(TestPurger::run_period(source));
    alloc::PurgeStep const first = TestPurger::step(source);
    CRUCIBLE_TEST_ASSERT(test, first.progress == alloc::PurgeProgress::carried && first.census.purged_spans.raw() == 0);
    CRUCIBLE_TEST_ASSERT(test, counts_of(source, kLongBytes) == StackCounts{.older = 1});
    CRUCIBLE_TEST_ASSERT(test, resident_at(test, address) == resident - kStepBytes);
    {
        // The last step took the end of the span, so the request holds old bytes and purged ones.
        std::size_t const bytes = kLongBytes - kUnitBytes;
        alloc::UnwrittenSpan taken = source.take_unwritten(request_of(bytes)).expect("the span between two steps");
        CRUCIBLE_TEST_ASSERT(test, taken.address() == address && taken.old_bytes().raw() == kLongBytes - kStepBytes);
        alloc::NodeSpan span = std::move(taken).zeroed();
        CRUCIBLE_TEST_ASSERT(test, reads_zero(span.view()));
        core::fill(span.view(), kStamp);
    }
    CRUCIBLE_TEST_ASSERT(test, TestPurger::step(source).progress == alloc::PurgeProgress::flipped);
    TestPurger::flip(source);
    // The give made the whole span old again, so its pages go back in four steps.
    for (std::size_t part = 1; part < 4; ++part) {
        CRUCIBLE_TEST_ASSERT(test, TestPurger::step(source).progress == alloc::PurgeProgress::carried);
    }
    alloc::PurgeStep const last = TestPurger::step(source);
    CRUCIBLE_TEST_ASSERT(test, last.progress == alloc::PurgeProgress::flipped && last.census.purged_spans.raw() == 1);
    CRUCIBLE_TEST_ASSERT(test, resident_at(test, address) == resident - kLongBytes);
    alloc::UnwrittenSpan const empty = source.take_unwritten(request_of(kLongBytes)).expect("the purged span");
    CRUCIBLE_TEST_ASSERT(test, empty.address() == address && empty.old_bytes().raw() == 0);
    pass(test, "  long_span_goes_back_in_parts: PASSED\n");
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
    require_clean_exit(test, report);
    return true;
}

// The spans of one step go back in one call, and the step changes no access.  A madvise or an mprotect
// of the bytes of one span ends the child.  The first span of the next step goes back in the next one.
void spans_of_a_step_go_back_in_one_call(TestRunnerCtx const& test) {
    bool const has_call_for_many =
        CRUCIBLE_TEST_UNDER_EMULATOR == 0
        && os::judge_flag(os::KernelFlag::advise_ranges, os::running_kernel()) == os::FlagVerdict::admitted;
    if (!has_call_for_many) return;
    constexpr std::size_t kSpanBytes = kStepBytes / 2;
    constexpr std::size_t kSpans = 4;
    auto const body = [&test] noexcept {
        alloc::SpanSource source{fresh_registry()};
        {
            core::FixedList<alloc::NodeSpan, kSpans> held{};
            while (held.size() < kSpans) {
                alloc::NodeSpan span = source.take(request_of(kSpanBytes)).expect("the source gives a span");
                core::fill(span.view(), kStamp);
                static_cast<void>(held.append(std::move(span)).expect("the list has room for each span"));
            }
        }
        static_cast<void>(TestPurger::run_period(source));
        for (auto const call : core::FixedArray<::crucible::test::FilteredSyscall, 2>{
                 ::crucible::test::FilteredSyscall::madvise, ::crucible::test::FilteredSyscall::mprotect}) {
            if (!::crucible::test::end_process_at(
                    {.call = call, .argument = ::crucible::test::CallArgument::second, .value = kSpanBytes})) {
                fp::exit_now(test, kNoFilter);
            }
        }
        alloc::PurgeStep const first = TestPurger::step(source);
        CRUCIBLE_TEST_ASSERT(test, first.progress == alloc::PurgeProgress::carried);
        CRUCIBLE_TEST_ASSERT(test, first.census.purged_spans.raw() == 2);
        CRUCIBLE_TEST_ASSERT(test, counts_of(source, kSpanBytes) == (StackCounts{.older = 2, .purged = 2}));
        alloc::PurgeStep const second = TestPurger::step(source);
        CRUCIBLE_TEST_ASSERT(test, second.progress == alloc::PurgeProgress::flipped);
        CRUCIBLE_TEST_ASSERT(test, counts_of(source, kSpanBytes) == StackCounts{.purged = kSpans});
        // A span that ends goes back onto its node stack, so the case holds each one.
        core::FixedList<alloc::NodeSpan, kSpans> taken{};
        while (taken.size() < kSpans) {
            alloc::UnwrittenSpan span = source.take_unwritten(request_of(kSpanBytes)).expect("a purged span");
            CRUCIBLE_TEST_ASSERT(test, span.old_bytes().raw() == 0);
            alloc::NodeSpan zeroed = std::move(span).zeroed();
            CRUCIBLE_TEST_ASSERT(test, reads_zero(zeroed.view()));
            static_cast<void>(taken.append(std::move(zeroed)).expect("the list has room for each span"));
        }
        CRUCIBLE_TEST_ASSERT(test, source.counts().fresh_maps == kSpans);
    };
    if (run_in_filtered_child(test, body)) pass(test, "  spans_of_a_step_go_back_in_one_call: PASSED\n");
}

void refused_decommit_keeps_the_span(TestRunnerCtx const& test) {
    auto const body = [&test] noexcept {
        alloc::SpanSource source{fresh_registry()};
        std::uintptr_t const address = give_written_span(source, kStepBytes);
        static_cast<void>(TestPurger::run_period(source));
        std::uint64_t const resident = resident_at(test, address);
        bool const is_filtered = ::crucible::test::filter_call({.call = ::crucible::test::FilteredSyscall::madvise,
                                                                .argument = ::crucible::test::CallArgument::third,
                                                                .value = os::kAdviseDontNeed,
                                                                .error = core::some(os::Errno::enomem)});
        if (!is_filtered) fp::exit_now(test, kNoFilter);
        alloc::PurgeCensus const census = TestPurger::run_period(source);
        CRUCIBLE_TEST_ASSERT(test, census.refused_spans.raw() == 1 && census.purged_spans.raw() == 0);
        // The refusal put the span onto the node stack, and the flip of the period moved it on.
        CRUCIBLE_TEST_ASSERT(test, counts_of(source, kStepBytes) == StackCounts{.older = 1});
        CRUCIBLE_TEST_ASSERT(test, resident_at(test, address) == resident);
        alloc::UnwrittenSpan taken = source.take_unwritten(request_of(kStepBytes)).expect("the span of the refusal");
        CRUCIBLE_TEST_ASSERT(test, taken.address() == address && taken.old_bytes().raw() == kStepBytes);
        CRUCIBLE_TEST_ASSERT(test, reads_zero_when_zeroed(std::move(taken)));
    };
    if (run_in_filtered_child(test, body)) pass(test, "  refused_decommit_keeps_the_span: PASSED\n");
}

// A step holds two spans of 2 MiB and one of 4 MiB, in this order.  The kernel refuses the last one and
// takes the others.  Only the refused span keeps its old bytes, and a take of it gives none of them.
void refused_span_of_a_step_keeps_only_its_bytes(TestRunnerCtx const& test) {
    constexpr std::size_t kGiven = 2 * kMiB;
    constexpr std::size_t kRefused = 4 * kMiB;
    static_assert(2 * kGiven + kRefused <= kStepBytes);
    auto const body = [&test] noexcept {
        alloc::SpanSource source{fresh_registry()};
        {
            core::FixedList<alloc::NodeSpan, 3> held{};
            for (std::size_t const bytes : core::FixedArray<std::size_t, 3>{kGiven, kGiven, kRefused}) {
                alloc::NodeSpan span = source.take(request_of(bytes)).expect("the source gives a span");
                core::fill(span.view(), kStamp);
                static_cast<void>(held.append(std::move(span)).expect("the list has room for each span"));
            }
        }
        static_cast<void>(TestPurger::run_period(source));
        if (!::crucible::test::refuse_ranges_of(kRefused)) fp::exit_now(test, kNoFilter);
        alloc::PurgeStep const step = TestPurger::step(source);
        CRUCIBLE_TEST_ASSERT(test, step.progress == alloc::PurgeProgress::flipped);
        CRUCIBLE_TEST_ASSERT(test, step.census.purged_spans.raw() == 2 && step.census.refused_spans.raw() == 1);
        CRUCIBLE_TEST_ASSERT(test, counts_of(source, kGiven) == StackCounts{.purged = 2});
        CRUCIBLE_TEST_ASSERT(test, counts_of(source, kRefused) == StackCounts{.node = 1});
        alloc::UnwrittenSpan refused = source.take_unwritten(request_of(kRefused)).expect("the refused span");
        CRUCIBLE_TEST_ASSERT(test, refused.old_bytes().raw() == kRefused);
        alloc::NodeSpan zeroed = std::move(refused).zeroed();
        CRUCIBLE_TEST_ASSERT(test, reads_zero(zeroed.view()));
        alloc::UnwrittenSpan first = source.take_unwritten(request_of(kGiven)).expect("a purged span");
        alloc::UnwrittenSpan second = source.take_unwritten(request_of(kGiven)).expect("a purged span");
        CRUCIBLE_TEST_ASSERT(test, first.old_bytes().raw() == 0 && second.old_bytes().raw() == 0);
        CRUCIBLE_TEST_ASSERT(test, reads_zero_when_zeroed(std::move(first)));
        CRUCIBLE_TEST_ASSERT(test, reads_zero_when_zeroed(std::move(second)) && source.counts().fresh_maps == 3);
    };
    if (run_in_filtered_child(test, body)) pass(test, "  refused_span_of_a_step_keeps_only_its_bytes: PASSED\n");
}

// Under a limit that holds no fresh span, a request of 5 MiB gets the purged span of 8 MiB.
// A request of 20 MiB fits no free span.  It unmaps the purged spans of 4 MiB until its
// mapping fits, and the span that holds pages stays.
void refused_take_finds_the_aged_spans(TestRunnerCtx const& test) {
    constexpr std::size_t kPurgedSpans = 16;
    auto const body = [&test](fp::ForkedChild const& forked) noexcept {
        alloc::SpanSource source{fresh_registry()};
        {
            core::FixedList<alloc::NodeSpan, kPurgedSpans> spans{};
            for (std::size_t index = 0; index < kPurgedSpans; ++index) {
                static_cast<void>(spans.append(source.take(request_of(4 * kMiB)).expect("a span of 4 MiB"))
                                      .expect("the list has room for each span"));
            }
        }
        std::uintptr_t const large = give_written_span(source, 8 * kMiB);
        static_cast<void>(TestPurger::run_period(source));
        CRUCIBLE_TEST_ASSERT(test, TestPurger::run_period(source).purged_spans.raw() == kPurgedSpans + 1);
        std::uintptr_t const written = give_written_span(source, 2 * kMiB);
        TestPurger::flip(source);
        CRUCIBLE_TEST_ASSERT(test, counts_of(source, 2 * kMiB) == StackCounts{.older = 1});
        CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, core::ByteCount{16 * kMiB}).is_ok());
        {
            alloc::UnwrittenSpan const far = source.take_unwritten(request_of(5 * kMiB)).expect("the purged span");
            CRUCIBLE_TEST_ASSERT(test, far.address() == large && far.old_bytes().raw() == 0);
            alloc::NodeSpan served = source.take(request_of(20 * kMiB)).expect("the unmaps make the room");
            CRUCIBLE_TEST_ASSERT(test, reads_zero(served.view()));
        }
        CRUCIBLE_TEST_ASSERT(test, counts_of(source, 2 * kMiB) == StackCounts{.older = 1});
        CRUCIBLE_TEST_ASSERT(test, source.counts().unmaps != 0 && source.counts().unmaps <= kPurgedSpans);
        alloc::UnwrittenSpan const kept = source.take_unwritten(request_of(2 * kMiB)).expect("the span with pages");
        CRUCIBLE_TEST_ASSERT(test, kept.address() == written && kept.old_bytes().raw() == 2 * kMiB);
    };
    fp::ChildReport const report =
        fp::wait(fp::spawn_child(test, body).expect("the test starts a child")).expect("the test waits for its child");
    require_clean_exit(test, report);
    pass(test, "  refused_take_finds_the_aged_spans: PASSED\n");
}

// The first flip maps the heads of the aged stacks.  Under a limit with no room for them, a flip
// moves no span.  When the limit rises, the span goes back after two more flips.
void refused_map_of_the_heads_moves_no_span(TestRunnerCtx const& test) {
    constexpr core::ByteCount kWideRoom{std::size_t{1} << 45};
    auto const body = [&test](fp::ForkedChild const& forked) noexcept {
        alloc::SpanSource source{fresh_registry()};
        std::uintptr_t const address = give_written_span(source, kStepBytes);
        CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, core::ByteCount{std::size_t{0}}).is_ok());
        for (std::size_t period = 0; period < 3; ++period) {
            CRUCIBLE_TEST_ASSERT(test, TestPurger::run_period(source).purged_spans.raw() == 0);
            CRUCIBLE_TEST_ASSERT(test, counts_of(source, kStepBytes) == StackCounts{.node = 1});
        }
        CRUCIBLE_TEST_ASSERT(test, source.take_unwritten(request_of(kStepBytes)).is_ok_and([address](auto const& span) {
            return span.address() == address && span.old_bytes().raw() == kStepBytes;
        }));
        CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, kWideRoom).is_ok());
        static_cast<void>(TestPurger::run_period(source));
        CRUCIBLE_TEST_ASSERT(test, TestPurger::run_period(source).purged_spans.raw() == 1);
    };
    fp::ChildReport const report =
        fp::wait(fp::spawn_child(test, body).expect("the test starts a child")).expect("the test waits for its child");
    require_clean_exit(test, report);
    pass(test, "  refused_map_of_the_heads_moves_no_span: PASSED\n");
}

// The threads of the last case that still take spans.
constinit core::Atomic<std::uint32_t> takers_left{0};
constexpr std::uint32_t kTakers = 4;

// The spans of one case: the bytes of each one, the most that a thread holds at a time, and the
// rounds of a thread, an even count.
struct TakerSpans final {
    std::size_t bytes = 0;
    std::size_t most = 0;
    std::size_t rounds = 0;

    // The takes of the case.  Each second round takes the most spans, and each other one takes one.
    [[nodiscard]] constexpr std::size_t takes() const noexcept { return kTakers * (rounds / 2) * (most + 1); }
};
// Spans of more than one step, and spans of which a step holds sixteen.  The time of a take grows with
// the bytes of a span, mostly in a build with a sanitizer, so the large ones have fewer rounds.  A large
// request has one unit more than a step.  Its span has the next class, so two steps give it back.
constexpr TakerSpans kLargeSpans{.bytes = kStepBytes + kUnitBytes, .most = 2, .rounds = 38};
constexpr TakerSpans kSmallSpans{.bytes = kStepBytes / 16, .most = 8, .rounds = 300};

// Takes spans, reads the first byte of each unit as zero, writes a stamp there, and reads it
// again before the end of the span.
void run_taker(alloc::SpanSource& source, TakerSpans const& spans, std::uint8_t stamp) noexcept {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    auto const take_stamped = [&test, &source, &spans, stamp] noexcept {
        alloc::NodeSpan span = source.take(request_of(spans.bytes)).expect("the source gives a span");
        core::View<std::uint8_t> bytes = span.view();
        for (std::size_t offset = 0; offset < bytes.size(); offset += kUnitBytes) {
            std::uint8_t& byte = *bytes.get(offset).expect("an offset of the span");
            CRUCIBLE_TEST_ASSERT(test, byte == 0);
            byte = stamp;
        }
        return span;
    };
    auto const is_whole = [stamp](alloc::NodeSpan& span) noexcept {
        core::View<std::uint8_t> const bytes = span.view();
        bool is_stamped = true;
        for (std::size_t offset = 0; offset < bytes.size(); offset += kUnitBytes)
            is_stamped = is_stamped && *bytes.get(offset).expect("an offset of the span") == stamp;
        return is_stamped;
    };
    for (std::size_t round = 0; round < spans.rounds; ++round) {
        core::FixedList<alloc::NodeSpan, kSmallSpans.most> held{};
        std::size_t const count = round % 2 == 0 ? spans.most : 1;
        while (held.size() < count)
            static_cast<void>(held.append(take_stamped()).expect("the list has room for each span of a round"));
        while (held.size() != 0) {
            alloc::NodeSpan span = held.take_last().expect("the list holds a span");
            CRUCIBLE_TEST_ASSERT(test, is_whole(span));
        }
    }
    static_cast<void>(takers_left.fetch_sub_acq_rel(1));
}

// The bodies of the threads of the last case, which share its source.
template <::foundation::brand::IsBrand Brand>
struct Taker final {
    core::Ref<alloc::SpanSource, Brand> shared_source;
    TakerSpans spans;
    std::uint8_t stamp = 0;

    void operator()() const noexcept { run_taker(*shared_source, spans, stamp); }
};

template <::foundation::brand::IsBrand Brand>
struct Purger final {
    core::Ref<alloc::SpanSource, Brand> shared_source;

    void operator()() const noexcept {
        while (takers_left.load_acquire() != 0)
            static_cast<void>(TestPurger::run_period(*shared_source));
    }
};

// After two more periods, each span that the threads of the last case mapped is on the purged
// stack, and each of their takes got a fresh span or a free one.
void require_each_span_purged(TestRunnerCtx const& test, alloc::SpanSource& source, TakerSpans const& spans) {
    static_cast<void>(TestPurger::run_period(source));
    static_cast<void>(TestPurger::run_period(source));
    alloc::SpanCounts const counts = source.counts();
    CRUCIBLE_TEST_ASSERT(test, counts.fresh_maps == counts.built_records && counts.unmaps == 0);
    CRUCIBLE_TEST_ASSERT(test, counts.fresh_maps + counts.stack_takes == spans.takes());
    CRUCIBLE_TEST_ASSERT(test, counts_of(source, spans.bytes) == StackCounts{.purged = counts.built_records});
}

// The case runs in a child.  ThreadSanitizer keeps two bytes of its own for each byte that a take cleared,
// also after the purge of the span, and only the end of the process gives them back.
void takes_and_gives_meet_the_purger(TestRunnerCtx const& test, TakerSpans const& spans) {
    auto const body = [&test, &spans] noexcept {
        core::Immortal<alloc::SpanSource> held_source{};
        auto const shared_source = held_source.fill(fresh_registry());
        takers_left.store_release(kTakers);
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        ::fixy::thread::run_joined_raw_probe(
            bg, test, "four threads and a purger share the stacks of one source on purpose",
            ::fixy::thread::ThreadOptions{}, Taker{shared_source, spans, 1}, Taker{shared_source, spans, 2},
            Taker{shared_source, spans, 3}, Taker{shared_source, spans, 4}, Purger{shared_source})
            .expect("the host starts the threads of the case");
        require_each_span_purged(test, *held_source.get(), spans);
    };
    require_clean_exit(
        test, fp::wait(fp::spawn_child(test, body).expect("the test starts a child")).expect("the child ends"));
    pass(test, "  takes_and_gives_meet_the_purger: PASSED\n");
}

}  // namespace

// True when the test runs under qemu-user, which takes a limit of the address space and
// ignores it.
constexpr bool kIsUnderEmulator = CRUCIBLE_TEST_UNDER_EMULATOR != 0;

namespace {

// The cases of one thread.
void test_cases(TestRunnerCtx const& test) {
    idle_span_loses_its_pages_after_two_flips(test);
    huge_take_gives_a_purged_span_its_first_units(test);
    used_span_keeps_its_pages(test);
    long_span_goes_back_in_parts(test);
    spans_of_a_step_go_back_in_one_call(test);
    refused_decommit_keeps_the_span(test);
    refused_span_of_a_step_keeps_only_its_bytes(test);
    if (kIsUnderEmulator) {
        core::report(core::Sink::Err, "the two cases under a limit: SKIPPED (qemu-user ignores the limit)\n");
    } else {
        refused_take_finds_the_aged_spans(test);
        refused_map_of_the_heads_moves_no_span(test);
    }
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    ::crucible::test::TestPart part{};
    // The cases with threads come first, so their children start with no memory of the other cases.
    if (part.runs("large_spans")) takes_and_gives_meet_the_purger(test, kLargeSpans);
    if (part.runs("small_spans")) takes_and_gives_meet_the_purger(test, kSmallSpans);
    if (part.runs("cases")) test_cases(test);
    part.expect_some();
    pass(test, "test_alloc_span_purge: PASSED\n");
    return 0;
}
