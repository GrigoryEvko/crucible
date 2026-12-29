// The kept spans of a span source (the kept spans of foundation/alloc/Spans.h).  The kernel
// refuses the unmap of a span inside one mapping while the process has its most mappings.  A
// filter of the system calls does the same here: from its start on, each munmap of the bytes of
// a case by one thread gives enomem.  A filter holds up to the end of its thread, so each case
// runs in a child, and a second thread of the child has no filter.
//
//   - The give of a span with no stack goes on after the refusal.  The span is free then: its
//     pages go back, its bytes hold their poison, and its address still names its record.  The
//     next take of its size gets the same range with zeros, round after round, and maps nothing.
//     The case runs for an interleaved span and for a span of more than 1 GiB.
//   - A take gets the smallest kept span that holds its bytes, and it maps a fresh one when none
//     does.  A request with a stack maps a fresh one, too.
//   - A later unmap that the kernel takes is followed by the unmaps of the kept spans, and so is
//     a flip of the purge.  The record of such a span then serves a span whose pages the purge
//     gives back.
//   - A flip whose unmaps the kernel refuses keeps each span.  A flip with one refused unmap goes
//     on to the next kept span.  It gives the pages of the refused one back when the kernel refused
//     them at the give.
//   - One give tries some kept spans and not each of them.  A flip tries each one, also after a give that tried
//     some of them.
//   - A kept span whose decommit the kernel refused counts each of its bytes as old.
//   - A take whose mapping the kernel refused gets a kept span, also with a stack.
//   - Four threads whose unmaps the kernel refuses take and end spans beside a purger.  No span
//     has two owners, each zeroed span reads zero, and the last flip unmaps each span.

#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Purge.h>
#include <foundation/alloc/Spans.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Immortal.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/Poison.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "../filtered_call.h"
#include "limited_child.h"
#include "smaps_record.h"

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace fp = ::fixy::process;
namespace os = ::foundation::os;

using ::crucible::test::FilteredSyscall;
using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

constexpr std::size_t kMiB = std::size_t{1} << 20;
constexpr std::size_t kUnitBytes = core::kHugePageBytes.raw();
constexpr std::size_t kPageBytes = 4096;
constexpr std::uint8_t kStamp = 0xA5;

// The sizes of the spans whose unmap a filter refuses.  Each edge of a map is shorter than a period of
// the places of spans (the refused unmaps of foundation/os/PageSource.h), and each of these sizes is
// longer.  So the filter meets the unmap of a whole span and never the one of an edge.
constexpr std::size_t kSmall = os::kSpanPlacePeriod.raw() + 4 * kMiB;
constexpr std::size_t kMiddle = os::kSpanPlacePeriod.raw() + 6 * kMiB;
constexpr std::size_t kLarge = os::kSpanPlacePeriod.raw() + 8 * kMiB;
// A size that no such span holds.
constexpr std::size_t kLongest = os::kSpanPlacePeriod.raw() + 16 * kMiB;

// The bytes of a request past the last class.
constexpr std::size_t kPastEachClass = alloc::kLargestClassedSpanBytes + kUnitBytes;

constexpr os::NumaNodeId kNodeZero = os::NumaNodeId::constant<0>();

// A request with a stack, or with no stack when it holds more than 1 GiB.
[[nodiscard]] alloc::SpanRequest on_node_zero(std::size_t bytes) noexcept {
    return alloc::SpanRequest{core::ByteCount{bytes}, os::Placement::on_node(kNodeZero)};
}

// A request with no stack: its pages lie interleaved over node 0 alone.
[[nodiscard]] alloc::SpanRequest interleaved(std::size_t bytes) noexcept {
    os::NumaNodeSet nodes{};
    nodes.set(kNodeZero);
    return alloc::SpanRequest{core::ByteCount{bytes}, os::Placement::interleaved(nodes)};
}

[[nodiscard]] alloc::SpanRegistry fresh_registry() noexcept {
    return alloc::reserve_span_registry(core::ElementCount{4096}).expect("the host reserves a registry");
}

// The one purger of the sources of the test.  One thread of a case purges its source, so the
// purger makes the proof at each call.
class TestPurger final {
public:
    static void flip(alloc::SpanSource& source) noexcept {
        alloc::SpanPurgeWriter<TestPurger> const writer{};
        while (source.purge_older(writer).progress == alloc::PurgeProgress::carried) {}
        source.flip(writer);
    }
};

// The exit code of a child on a host that refuses a filter of its system calls.
constexpr std::uint8_t kNoFilter = 4;

// From now on, each such call of this thread with the bytes gives enomem.
void refuse_from_now(TestRunnerCtx const& test, FilteredSyscall call, std::size_t bytes) noexcept {
    std::uint32_t const word =
        core::narrow<std::uint32_t>(bytes).expect("the bytes of a case fit the word of a filter");
    bool const is_filtered = ::crucible::test::filter_call({.call = call,
                                                            .argument = ::crucible::test::CallArgument::second,
                                                            .value = word,
                                                            .error = core::some(os::Errno::enomem)});
    if (!is_filtered) fp::exit_now(test, kNoFilter);
}

// Runs a case in a child, and gives false on a host that refuses a filter.
template <class Case>
[[nodiscard]] bool run_in_child(TestRunnerCtx const& test, Case body) {
    fp::ChildReport const report =
        fp::wait(fp::spawn_child(test, body).expect("the test starts a child")).expect("the test waits for its child");
    if (report.is_exit_with(kNoFilter)) {
        core::report(core::Sink::Err, "[skipped] the host refuses a filter of the system calls of a child\n");
        return false;
    }
    ::crucible::test::require_clean_exit(test, report);
    return true;
}

[[nodiscard]] std::uint64_t resident_at(TestRunnerCtx const& test, std::uintptr_t address) noexcept {
    return ::crucible::test::record_of_mapping(test, address).expect("a mapping holds the address").resident_bytes;
}

// Writes the stamp into the first byte of each page of the first unit.
void stamp_first_unit(alloc::NodeSpan& span) noexcept {
    core::View<std::uint8_t> const bytes = span.view();
    for (std::size_t offset = 0; offset < kUnitBytes; offset += kPageBytes)
        *bytes.get(offset).expect("a span holds one unit or more") = kStamp;
}

// The or of those bytes.
[[nodiscard]] std::uint8_t read_first_unit(alloc::NodeSpan& span) noexcept {
    core::View<std::uint8_t> const bytes = span.view();
    std::uint8_t seen = 0;
    for (std::size_t offset = 0; offset < kUnitBytes; offset += kPageBytes)
        seen = static_cast<std::uint8_t>(seen | *bytes.get(offset).expect("a span holds one unit or more"));
    return seen;
}

// Takes a span of the request, writes its first unit, and ends it.  It gives the address.
std::uintptr_t give_stamped(alloc::SpanSource& source, alloc::SpanRequest const& request) noexcept {
    alloc::NodeSpan span = source.take(request).expect("the source gives a span of the case");
    stamp_first_unit(span);
    return span.address();
}

void refused_give_keeps_the_span(TestRunnerCtx const& test, alloc::SpanRequest const& request) {
    bool const has_run = run_in_child(test, [&test, &request] noexcept {
        alloc::SpanSource source{fresh_registry()};
        refuse_from_now(test, FilteredSyscall::munmap, request.bytes.raw());
        std::uintptr_t address = 0;
        std::uint64_t resident = 0;
        {
            alloc::NodeSpan span = source.take(request).expect("the source gives a span of the case");
            stamp_first_unit(span);
            address = span.address();
            resident = resident_at(test, address);
        }
        CRUCIBLE_TEST_ASSERT(test, source.kept().raw() == 1 && source.counts().unmaps == 0);
        CRUCIBLE_TEST_ASSERT(test, resident_at(test, address) == resident - kUnitBytes);
        CRUCIBLE_TEST_ASSERT(test, os::is_poisoned_at(address) == os::kPoisonEndsAccess);
        CRUCIBLE_TEST_ASSERT(test, source.record_at(alloc::AddressWord{std::uint64_t{address}}).is_some());
        constexpr std::uint64_t kRounds = 3;
        for (std::uint64_t round = 0; round < kRounds; ++round) {
            {
                alloc::UnwrittenSpan taken = source.take_unwritten(request).expect("the kept span");
                CRUCIBLE_TEST_ASSERT(test, taken.address() == address && taken.old_bytes().raw() == 0);
                CRUCIBLE_TEST_ASSERT(test, source.kept().raw() == 0 && !os::is_poisoned_at(address));
                alloc::NodeSpan span = std::move(taken).zeroed();
                CRUCIBLE_TEST_ASSERT(test, read_first_unit(span) == 0);
                stamp_first_unit(span);
            }
            CRUCIBLE_TEST_ASSERT(test, source.kept().raw() == 1);
        }
        alloc::SpanCounts const counts = source.counts();
        CRUCIBLE_TEST_ASSERT(test, counts.fresh_maps == 1 && counts.built_records == 1 && counts.unmaps == 0);
        CRUCIBLE_TEST_ASSERT(test, counts.stack_takes == kRounds);
    });
    if (has_run) pass(test, "  refused_give_keeps_the_span: PASSED\n");
}

void smallest_kept_span_serves(TestRunnerCtx const& test) {
    bool const has_run = run_in_child(test, [&test] noexcept {
        alloc::SpanSource source{fresh_registry()};
        for (std::size_t const bytes : core::FixedArray<std::size_t, 3>{kSmall, kMiddle, kLarge})
            refuse_from_now(test, FilteredSyscall::munmap, bytes);
        core::FixedArray<std::uintptr_t, 3> places{};
        {
            // The large span ends last, so a search meets it before the two others.
            alloc::NodeSpan const large = source.take(interleaved(kLarge)).expect("the large span");
            alloc::NodeSpan const small = source.take(interleaved(kSmall)).expect("the small span");
            alloc::NodeSpan const middle = source.take(interleaved(kMiddle)).expect("the middle span");
            places = core::FixedArray<std::uintptr_t, 3>{small.address(), middle.address(), large.address()};
        }
        CRUCIBLE_TEST_ASSERT(test, source.kept().raw() == 3);
        // A request with a stack takes no kept span while the kernel maps.
        alloc::UnwrittenSpan const classed = source.take_unwritten(on_node_zero(4 * kMiB)).expect("a fresh span");
        CRUCIBLE_TEST_ASSERT(test, source.kept().raw() == 3 && source.counts().fresh_maps == 4);
        constexpr std::size_t kPastSmall = kSmall + kMiB;
        alloc::UnwrittenSpan const first = source.take_unwritten(interleaved(kPastSmall)).expect("the middle span");
        CRUCIBLE_TEST_ASSERT(test, first.address() == places.at(core::index<1>()));
        alloc::UnwrittenSpan const second = source.take_unwritten(interleaved(kPastSmall)).expect("the large span");
        CRUCIBLE_TEST_ASSERT(test, second.address() == places.at(core::index<2>()));
        alloc::UnwrittenSpan const third = source.take_unwritten(interleaved(kPastSmall)).expect("a fresh span");
        CRUCIBLE_TEST_ASSERT(test, source.kept().raw() == 1 && source.counts().fresh_maps == 5);
        alloc::UnwrittenSpan const fourth = source.take_unwritten(interleaved(kMiB)).expect("the small span");
        CRUCIBLE_TEST_ASSERT(test, fourth.address() == places.at(core::index<0>()) && source.kept().raw() == 0);
    });
    if (has_run) pass(test, "  smallest_kept_span_serves: PASSED\n");
}

// What the kernel does with the pages of the two spans of a refused giver: it takes them, or it refuses
// the ones of the small span.
enum class GivenPages : std::uint8_t {
    given,
    small_refused
};

// A thread whose unmaps of a small and of a middle span the kernel refuses.  It leaves one kept span of
// each, and the small one is on top.
template <::foundation::brand::IsBrand Brand>
struct RefusedGiver final {
    core::Ref<alloc::SpanSource, Brand> shared_source;
    GivenPages pages = GivenPages::given;

    void operator()() const noexcept {
        TestRunnerCtx const test{::foundation::effects::testing::test()};
        refuse_from_now(test, FilteredSyscall::munmap, kSmall);
        refuse_from_now(test, FilteredSyscall::munmap, kMiddle);
        if (pages == GivenPages::small_refused) refuse_from_now(test, FilteredSyscall::madvise, kSmall);
        alloc::NodeSpan first = shared_source->take(interleaved(kSmall)).expect("the small span");
        alloc::NodeSpan second = shared_source->take(interleaved(kMiddle)).expect("the middle span");
        stamp_first_unit(first);
        stamp_first_unit(second);
    }
};

// Runs the case in a child, on a source with two kept spans.  The thread of the case has no filter.
template <class Case>
[[nodiscard]] bool run_beside_two_kept_spans(TestRunnerCtx const& test, Case const& body,
                                             GivenPages pages = GivenPages::given) {
    return run_in_child(test, [&test, &body, pages] noexcept {
        core::Immortal<alloc::SpanSource> held_source{};
        auto const shared_source = held_source.fill(fresh_registry());
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        ::fixy::thread::run_joined_raw_probe(bg, test, "a thread with a filter of its unmaps gives spans of the source",
                                             ::fixy::thread::ThreadOptions{}, RefusedGiver{shared_source, pages})
            .expect("the host starts the thread of the case");
        alloc::SpanSource& source = *held_source.get();
        CRUCIBLE_TEST_ASSERT(test, source.kept().raw() == 2 && source.counts().unmaps == 0);
        body(source);
    });
}

void later_unmap_ends_the_kept_spans(TestRunnerCtx const& test) {
    bool const has_run = run_beside_two_kept_spans(test, [&test](alloc::SpanSource& source) noexcept {
        static_cast<void>(give_stamped(source, interleaved(kLongest)));
        CRUCIBLE_TEST_ASSERT(test, source.kept().raw() == 0 && source.counts().unmaps == 3);
        // The three records serve three spans of a class, and the purge gives the pages of each back.
        core::FixedArray<std::uintptr_t, 3> places{};
        {
            alloc::NodeSpan first = source.take(on_node_zero(4 * kMiB)).expect("a fresh span");
            alloc::NodeSpan second = source.take(on_node_zero(4 * kMiB)).expect("a fresh span");
            alloc::NodeSpan third = source.take(on_node_zero(4 * kMiB)).expect("a fresh span");
            stamp_first_unit(first);
            stamp_first_unit(second);
            stamp_first_unit(third);
            places = core::FixedArray<std::uintptr_t, 3>{first.address(), second.address(), third.address()};
        }
        CRUCIBLE_TEST_ASSERT(test, source.counts().built_records == 3);
        TestPurger::flip(source);
        TestPurger::flip(source);
        for (std::uintptr_t const place : places)
            CRUCIBLE_TEST_ASSERT(test, resident_at(test, place) == 0);
    });
    if (has_run) pass(test, "  later_unmap_ends_the_kept_spans: PASSED\n");
}

void flip_ends_the_kept_spans(TestRunnerCtx const& test) {
    bool const has_run = run_beside_two_kept_spans(test, [&test](alloc::SpanSource& source) noexcept {
        TestPurger::flip(source);
        CRUCIBLE_TEST_ASSERT(test, source.kept().raw() == 0 && source.counts().unmaps == 2);
    });
    if (has_run) pass(test, "  flip_ends_the_kept_spans: PASSED\n");
}

void refused_flip_keeps_each_span(TestRunnerCtx const& test) {
    bool const has_run = run_beside_two_kept_spans(test, [&test](alloc::SpanSource& source) noexcept {
        refuse_from_now(test, FilteredSyscall::munmap, kSmall);
        refuse_from_now(test, FilteredSyscall::munmap, kMiddle);
        TestPurger::flip(source);
        CRUCIBLE_TEST_ASSERT(test, source.kept().raw() == 2 && source.counts().unmaps == 0);
        alloc::UnwrittenSpan const small = source.take_unwritten(interleaved(4 * kMiB)).expect("a kept span");
        alloc::UnwrittenSpan const large = source.take_unwritten(interleaved(4 * kMiB)).expect("a kept span");
        CRUCIBLE_TEST_ASSERT(test, source.kept().raw() == 0 && source.counts().fresh_maps == 2);
        CRUCIBLE_TEST_ASSERT(test, small.old_bytes().raw() == 0 && large.old_bytes().raw() == 0);
    });
    if (has_run) pass(test, "  refused_flip_keeps_each_span: PASSED\n");
}

// The small span is on top of the kept spans, and the kernel refuses its unmap again.  The flip unmaps
// the middle one behind it, and it gives the pages of the small one back.
void refused_flip_goes_on(TestRunnerCtx const& test) {
    bool const has_run = run_beside_two_kept_spans(
        test,
        [&test](alloc::SpanSource& source) noexcept {
            refuse_from_now(test, FilteredSyscall::munmap, kSmall);
            TestPurger::flip(source);
            CRUCIBLE_TEST_ASSERT(test, source.kept().raw() == 1 && source.counts().unmaps == 1);
            alloc::UnwrittenSpan const small = source.take_unwritten(interleaved(4 * kMiB)).expect("the kept span");
            CRUCIBLE_TEST_ASSERT(test, source.kept().raw() == 0 && source.counts().fresh_maps == 2);
            CRUCIBLE_TEST_ASSERT(test, small.old_bytes().raw() == 0 && resident_at(test, small.address()) == 0);
        },
        GivenPages::small_refused);
    if (has_run) pass(test, "  refused_flip_goes_on: PASSED\n");
}

// More kept spans than one give tries.
constexpr std::size_t kManyKept = alloc::kKeptTriesOfOneGive + 2;

// A thread whose unmaps of a small span the kernel refuses.  It leaves kManyKept of them, and with a later give it
// also tries some of them in vain.
enum class LaterGive : std::uint8_t {
    none,
    tries_in_vain
};
template <::foundation::brand::IsBrand Brand>
struct RefusedManyGiver final {
    core::Ref<alloc::SpanSource, Brand> shared_source;
    LaterGive later = LaterGive::none;

    void operator()() const noexcept {
        TestRunnerCtx const test{::foundation::effects::testing::test()};
        refuse_from_now(test, FilteredSyscall::munmap, kSmall);
        {
            core::FixedList<alloc::NodeSpan, kManyKept> held{};
            for (std::size_t index = 0; index < kManyKept; ++index) {
                alloc::NodeSpan span = shared_source->take(interleaved(kSmall)).expect("a small span");
                CRUCIBLE_TEST_ASSERT(test, held.append(std::move(span)).is_ok());
            }
        }
        if (later == LaterGive::tries_in_vain)
            static_cast<void>(shared_source->take(interleaved(kLongest)).expect("a longer span"));
    }
};

// Runs the case in a child beside kManyKept kept spans.  The thread of the case has no filter.
template <class Case>
[[nodiscard]] bool run_beside_many_kept_spans(TestRunnerCtx const& test, LaterGive later, Case const& body) {
    return run_in_child(test, [&test, later, &body] noexcept {
        core::Immortal<alloc::SpanSource> held_source{};
        auto const shared_source = held_source.fill(fresh_registry());
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        ::fixy::thread::run_joined_raw_probe(bg, test, "a thread with a filter of its unmaps gives spans of the source",
                                             ::fixy::thread::ThreadOptions{}, RefusedManyGiver{shared_source, later})
            .expect("the host starts the thread of the case");
        alloc::SpanSource& source = *held_source.get();
        CRUCIBLE_TEST_ASSERT(test, source.kept().raw() == kManyKept);
        body(source);
    });
}

void give_tries_some_and_flip_tries_each(TestRunnerCtx const& test) {
    bool const has_given =
        run_beside_many_kept_spans(test, LaterGive::none, [&test](alloc::SpanSource& source) noexcept {
            static_cast<void>(give_stamped(source, interleaved(kLongest)));
            CRUCIBLE_TEST_ASSERT(test, source.kept().raw() == kManyKept - alloc::kKeptTriesOfOneGive);
        });
    bool const has_flipped =
        run_beside_many_kept_spans(test, LaterGive::tries_in_vain, [&test](alloc::SpanSource& source) noexcept {
            TestPurger::flip(source);
            CRUCIBLE_TEST_ASSERT(test, source.kept().raw() == 0);
        });
    if (has_given && has_flipped) pass(test, "  give_tries_some_and_flip_tries_each: PASSED\n");
}

void refused_pages_stay_with_the_span(TestRunnerCtx const& test) {
    bool const has_run = run_in_child(test, [&test] noexcept {
        alloc::SpanSource source{fresh_registry()};
        refuse_from_now(test, FilteredSyscall::munmap, kSmall);
        refuse_from_now(test, FilteredSyscall::madvise, kSmall);
        std::uintptr_t const address = give_stamped(source, interleaved(kSmall));
        CRUCIBLE_TEST_ASSERT(test, source.kept().raw() == 1 && resident_at(test, address) >= kUnitBytes);
        alloc::UnwrittenSpan taken = source.take_unwritten(interleaved(3 * kMiB)).expect("the kept span");
        CRUCIBLE_TEST_ASSERT(test, taken.address() == address && taken.old_bytes().raw() == 3 * kMiB);
        alloc::NodeSpan span = std::move(taken).zeroed();
        CRUCIBLE_TEST_ASSERT(test, read_first_unit(span) == 0);
    });
    if (has_run) pass(test, "  refused_pages_stay_with_the_span: PASSED\n");
}

// Under a limit with no room for a span, a request with a stack gets the kept span that holds it.
void refused_take_gets_a_kept_span(TestRunnerCtx const& test) {
    bool const has_run = run_in_child(test, [&test](fp::ForkedChild const& forked) noexcept {
        alloc::SpanSource source{fresh_registry()};
        refuse_from_now(test, FilteredSyscall::munmap, kLarge);
        std::uintptr_t const address = give_stamped(source, interleaved(kLarge));
        CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, core::ByteCount{kMiB}).is_ok());
        CRUCIBLE_TEST_ASSERT(test, source.take_unwritten(on_node_zero(kLongest)).is_err());
        CRUCIBLE_TEST_ASSERT(test, source.kept().raw() == 1);
        alloc::UnwrittenSpan const taken = source.take_unwritten(on_node_zero(4 * kMiB)).expect("the kept span");
        CRUCIBLE_TEST_ASSERT(test, taken.address() == address && source.kept().raw() == 0);
    });
    if (has_run) pass(test, "  refused_take_gets_a_kept_span: PASSED\n");
}

// The threads of the last case that still take spans.
constinit core::Atomic<std::uint32_t> takers_left{0};
constexpr std::uint32_t kTakers = 4;
constexpr std::uint32_t kTakeRounds = 200;

// A thread whose unmaps the kernel refuses.  It takes spans, reads the first unit as zero, writes a
// stamp, and reads it again before the end of the span.
template <::foundation::brand::IsBrand Brand>
struct Taker final {
    core::Ref<alloc::SpanSource, Brand> shared_source;
    std::uint8_t stamp = 0;

    void operator()() const noexcept {
        TestRunnerCtx const test{::foundation::effects::testing::test()};
        refuse_from_now(test, FilteredSyscall::munmap, kSmall);
        for (std::uint32_t round = 0; round < kTakeRounds; ++round) {
            alloc::NodeSpan span = shared_source->take(interleaved(kSmall)).expect("the source gives a span");
            CRUCIBLE_TEST_ASSERT(test, read_first_unit(span) == 0);
            std::uint8_t& byte = *span.view().get(std::size_t{0}).expect("the first byte of the span");
            byte = stamp;
            // Another owner of the same span would write its own stamp in this time.
            CRUCIBLE_SPIN_PAUSE;
            CRUCIBLE_TEST_ASSERT(test, read_first_unit(span) == stamp);
        }
        static_cast<void>(takers_left.fetch_sub_acq_rel(1));
    }
};

template <::foundation::brand::IsBrand Brand>
struct Purger final {
    core::Ref<alloc::SpanSource, Brand> shared_source;

    void operator()() const noexcept {
        while (takers_left.load_acquire() != 0)
            TestPurger::flip(*shared_source);
    }
};

void refused_gives_meet_the_purger(TestRunnerCtx const& test) {
    bool const has_run = run_in_child(test, [&test] noexcept {
        core::Immortal<alloc::SpanSource> held_source{};
        auto const shared_source = held_source.fill(fresh_registry());
        takers_left.store_release(kTakers);
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        ::fixy::thread::run_joined_raw_probe(
            bg, test, "four threads and a purger share the kept spans of one source on purpose",
            ::fixy::thread::ThreadOptions{}, Taker{shared_source, 1}, Taker{shared_source, 2}, Taker{shared_source, 3},
            Taker{shared_source, 4}, Purger{shared_source})
            .expect("the host starts the threads of the case");
        alloc::SpanSource& source = *held_source.get();
        TestPurger::flip(source);
        alloc::SpanCounts const counts = source.counts();
        CRUCIBLE_TEST_ASSERT(test, source.kept().raw() == 0 && counts.unmaps == counts.fresh_maps);
        CRUCIBLE_TEST_ASSERT(test, counts.fresh_maps + counts.stack_takes == kTakers * kTakeRounds);
    });
    if (has_run) pass(test, "  refused_gives_meet_the_purger: PASSED\n");
}

}  // namespace

// True when the test runs under qemu-user, which takes a limit of the address space and
// ignores it.
constexpr bool kIsUnderEmulator = CRUCIBLE_TEST_UNDER_EMULATOR != 0;

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    refused_give_keeps_the_span(test, interleaved(kSmall));
    refused_give_keeps_the_span(test, on_node_zero(kPastEachClass));
    smallest_kept_span_serves(test);
    later_unmap_ends_the_kept_spans(test);
    flip_ends_the_kept_spans(test);
    refused_flip_keeps_each_span(test);
    refused_flip_goes_on(test);
    give_tries_some_and_flip_tries_each(test);
    refused_pages_stay_with_the_span(test);
    if (kIsUnderEmulator) {
        core::report(core::Sink::Err, "refused_take_gets_a_kept_span: SKIPPED (qemu-user ignores the limit)\n");
    } else {
        refused_take_gets_a_kept_span(test);
    }
    refused_gives_meet_the_purger(test);
    pass(test, "test_alloc_kept_spans: PASSED\n");
    return 0;
}
