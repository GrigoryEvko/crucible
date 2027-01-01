// The broker of huge pages of fixy/concurrent/HugePageBroker.h.
//
// The admission: a booked span whose census measured its own range and holds
// each unit huge becomes a span of huge pages under the band of the tier
// Huge.  A census with a unit of base pages, and a census of another span,
// give the span back as it was.  The census of each case is a census that the
// test states (fixy/os/SpanCensus.h), so the test runs on a host with no
// huge page free.
//
// The broker: its thread books through a source that states each unit huge,
// and it fills the stash of a node for the standing demand of the node.  The
// source also states the THP mode and the headroom of the host, so the test
// runs the arms of THP off and of no headroom, where the broker books
// nothing and each take misses.  The broker feeds a span source of the test
// for the demand of its misses, and parks on the wake word of that source.

#include <fixy/concurrent/HugePageBroker.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/os/MemoryHelper.h>
#include <fixy/os/SpanCensus.h>
#include <foundation/alloc/Spans.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Fatal.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PageSource.h>

#include "../foundation/limited_child.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace os = ::foundation::os;
namespace alloc = ::foundation::alloc;
namespace concurrent = ::fixy::concurrent;

// A booking of two units with the proofs of the floor, which ends the test
// when the host refuses it.
[[nodiscard]] os::BookedSpan book_two_units(::fixy::TestRunnerCtx const& test, os::RootSetRef const& roots,
                                            os::BookingFloor const& floor) noexcept {
    return concurrent::book_test_span(test, roots, floor, os::SpanUnits::constant<2>(), os::Placement::unknown())
        .expect("the host books a span of two units");
}

// The line of a test that the host cannot run.
void report_skip() noexcept {
    ::fixy::report(::fixy::Sink::Err,
                   "[skipped] the broker: the kernel is older than its floor, or the base page is not 4 KiB\n");
}

// The stated census of the span, with the huge units of the test.
[[nodiscard]] os::SpanCensus census_of(::fixy::TestRunnerCtx const& test, os::BookedSpan& span,
                                       os::SpanUnitSet huge) noexcept {
    return ::fixy::pages::mint_test_census(test, span.range(), huge).expect("a test states the census of its span");
}

void a_census_of_each_unit_huge_admits_the_span(::fixy::TestRunnerCtx const& test, os::RootSetRef const& roots) {
    CRUCIBLE_LET_ELSE(floor, os::booking_floor_of(os::running_kernel()), report_skip());
    os::BookedSpan span = book_two_units(test, roots, floor);
    os::SpanUnitSet each{};
    each.set(::fixy::index<0>());
    each.set(::fixy::index<1>());
    os::SpanCensus const census = census_of(test, span, each);
    std::uintptr_t const first = span.address();
    concurrent::BackedHugeSpan admitted =
        concurrent::admit_huge_span(std::move(span), census)
            .expect<concurrent::BackedHugeSpan>("a census of each unit huge admits the span");
    concurrent::HugeSpan const& held = admitted.peek();
    CRUCIBLE_TEST_ASSERT(test, held.units().raw() == 2 && held.address() == first);
    CRUCIBLE_TEST_ASSERT(test, held.census().is_all_huge());
    ::fixy::check::pass(test, "a census of each unit huge admits its span under the tier Huge\n");
}

void a_unit_of_base_pages_gives_the_span_back(::fixy::TestRunnerCtx const& test, os::RootSetRef const& roots) {
    CRUCIBLE_LET_ELSE(floor, os::booking_floor_of(os::running_kernel()), report_skip());
    os::BookedSpan span = book_two_units(test, roots, floor);
    os::SpanUnitSet first_only{};
    first_only.set(::fixy::index<0>());
    os::SpanCensus const census = census_of(test, span, first_only);
    std::uintptr_t const first = span.address();
    concurrent::AdmittedSpan refused = concurrent::admit_huge_span(std::move(span), census);
    CRUCIBLE_TEST_ASSERT(test, refused.is<os::BookedSpan>());
    os::BookedSpan const back = std::move(refused).expect<os::BookedSpan>("the refusal gives the span back");
    CRUCIBLE_TEST_ASSERT(test, back.address() == first);
    ::fixy::check::pass(test, "a census with a unit of base pages gives the span back\n");
}

void a_census_of_another_span_gives_the_span_back(::fixy::TestRunnerCtx const& test, os::RootSetRef const& roots) {
    CRUCIBLE_LET_ELSE(floor, os::booking_floor_of(os::running_kernel()), report_skip());
    os::BookedSpan span = book_two_units(test, roots, floor);
    os::BookedSpan other = book_two_units(test, roots, floor);
    os::SpanUnitSet each{};
    each.set(::fixy::index<0>());
    each.set(::fixy::index<1>());
    os::SpanCensus const census = census_of(test, other, each);
    CRUCIBLE_TEST_ASSERT(test, concurrent::admit_huge_span(std::move(span), census).is<os::BookedSpan>());
    ::fixy::check::pass(test, "a census of another span gives the span back\n");
}

using ::fixy::pages::ThpMode;
using Headroom = ::foundation::core::Option<::foundation::core::ByteCount>;

// The bookings of each stated source, and a gate that holds each booking on
// the thread of the broker while it is set, so the broker runs while a test
// acts.
constinit ::foundation::core::Atomic<std::uint32_t> bookings{0U};
constinit ::foundation::core::Atomic<bool> is_booking_held{false};

// A source that states the THP mode and the headroom of the host, books
// through the test door, and states each unit of its spans huge, so the
// broker admits each span on each host.  With the mode never, or with a
// headroom of less than one unit, the broker must book nothing, so a booking
// there ends the process.  Each booking counts, and waits while the gate is
// set.
class StatedSource final {
public:
    StatedSource(::fixy::TestRunnerCtx test, os::RootSetRef const& roots, ThpMode mode, Headroom headroom) noexcept
        : test_{test}, roots_{roots}, mode_{mode}, headroom_{headroom} {}

    [[nodiscard]] ::foundation::core::Result<ThpMode, os::Errno>
    thp_mode(concurrent::SourceKey const& /*key*/, concurrent::BrokerCtx const& /*ctx*/) noexcept {
        return ::foundation::core::Result<ThpMode, os::Errno>{mode_};
    }

    [[nodiscard]] ::foundation::core::Result<Headroom, os::Errno>
    memory_headroom(concurrent::SourceKey const& /*key*/, concurrent::BrokerCtx const& /*ctx*/) noexcept {
        return ::foundation::core::Result<Headroom, os::Errno>{headroom_};
    }

    [[nodiscard]] ::foundation::core::Result<os::BookedSpan, os::Errno>
    book(concurrent::SourceKey const& /*key*/, concurrent::BrokerCtx const& /*ctx*/, os::BookingFloor const& floor,
         os::SpanUnits units, os::Placement placement) noexcept {
        bool const has_no_room = headroom_.match(
            [](::foundation::core::ByteCount bytes) noexcept {
                return bytes.raw() < ::foundation::core::kHugePageBytes.raw();
            },
            []() noexcept { return false; });
        if (mode_ == ThpMode::never || has_no_room) {
            ::foundation::core::fatal("the broker booked a span with THP off or with no headroom");
        }
        static_cast<void>(bookings.fetch_add_acq_rel(1U));
        while (is_booking_held.load_acquire())
            CRUCIBLE_SPIN_PAUSE;
        return concurrent::book_test_span(test_, roots_, floor, units, placement);
    }

    [[nodiscard]] ::foundation::core::Result<os::SpanCensus, os::Errno> census_of(concurrent::SourceKey const& /*key*/,
                                                                                  os::BookedSpan const& span) noexcept {
        os::SpanUnitSet each{};
        for (std::size_t unit = 0; unit * ::foundation::core::kHugePageBytes.raw() < span.range().size().raw(); ++unit)
            each.set(os::SpanUnitIndex::check(unit).expect("a unit of a span"));
        return ::fixy::pages::mint_test_census(test_, span.range(), each)
            .match(
                [](os::SpanCensus census) noexcept {
                    return ::foundation::core::Result<os::SpanCensus, os::Errno>{census};
                },
                []() noexcept {
                    return ::foundation::core::Result<os::SpanCensus, os::Errno>{
                        ::foundation::core::err(os::Errno::einval)};
                });
    }

private:
    ::fixy::TestRunnerCtx test_;
    // The borrow of the set of the test, which the thread of the broker reads
    // for each booking.
    os::RootSetRef roots_;
    ThpMode mode_ = ThpMode::madvise;
    Headroom headroom_{};
};

namespace eff = ::foundation::effects;

using StatedBroker = concurrent::HugePageBroker<StatedSource>;
using BrokerBox = ::foundation::core::Box<StatedBroker>;

// The context that starts a broker: a background test context that starts
// threads, maps its cells, and makes the seed of its park word.
using StartCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

// A broker of spans of one unit with a source of the mode and the headroom,
// which feeds the span source of the process, or no value when the kernel is
// older than its floor, when the base page is not 4 KiB, or when another
// broker lives.
[[nodiscard]] ::foundation::core::Option<BrokerBox> mint_stated_broker(::fixy::TestRunnerCtx const& test,
                                                                       os::RootSetRef const& roots, ThpMode mode,
                                                                       Headroom headroom) noexcept {
    CRUCIBLE_LET_ELSE(floor, os::booking_floor_of(os::running_kernel()), ::foundation::core::Option<BrokerBox>{});
    return concurrent::mint_huge_page_broker(StartCtx{eff::testing::bg()}, StatedSource{test, roots, mode, headroom},
                                             os::SpanUnits::constant<1>(), floor.fault(), floor.census());
}

// A broker of a host with THP on and no limit of memory.
[[nodiscard]] ::foundation::core::Option<BrokerBox> mint_stated_broker(::fixy::TestRunnerCtx const& test,
                                                                       os::RootSetRef const& roots) noexcept {
    return mint_stated_broker(test, roots, ThpMode::madvise, Headroom{});
}

// A span of units units on node 0, which each host has, from the span source
// of the process.  The tests share that source, so each test takes a class of
// its own: its demand word and its huge stack hold nothing that another test
// left.
[[nodiscard]] alloc::NodeSpan take_units(::fixy::TestRunnerCtx const& test, std::size_t units) noexcept {
    alloc::SpanRequest const request{::foundation::core::ByteCount{units * ::foundation::core::kHugePageBytes.raw()},
                                     os::Placement::on_node(os::NumaNodeId::constant<0>())};
    return alloc::mint_node_span(test.cap().alloc, request).expect("the host maps a span");
}

// The counts of the span source of the process since the counts before.
[[nodiscard]] alloc::SpanCounts counts_since(alloc::SpanCounts const& before) noexcept {
    alloc::SpanCounts const now = alloc::process_span_counts();
    return alloc::SpanCounts{now.fresh_maps - before.fresh_maps,
                             now.stack_takes - before.stack_takes,
                             now.stack_gives - before.stack_gives,
                             now.unmaps - before.unmaps,
                             now.built_records,
                             now.huge_takes - before.huge_takes,
                             now.huge_misses - before.huge_misses,
                             now.feeds - before.feeds};
}

// Spins until the stash of the node holds count spans.  False when the broker
// stops or refuses a booking first.  Complexity: kSlotsPerNode loads for each
// round of the spin.
[[nodiscard]] bool wait_until_held(StatedBroker const& broker, concurrent::StashNode node,
                                   std::uint32_t count) noexcept {
    while (broker.held(node) < count) {
        if (broker.status() != concurrent::BrokerStatus::running || broker.refusals() != 0) return false;
        CRUCIBLE_SPIN_PAUSE;
    }
    return true;
}

// True when the span is one unit and its census holds the unit huge.
[[nodiscard]] bool is_one_huge_unit(::foundation::core::Option<concurrent::BackedHugeSpan> const& taken) noexcept {
    return taken.match(
        [](concurrent::BackedHugeSpan const& span) noexcept {
            return span.peek().units().raw() == 1 && span.peek().census().is_all_huge();
        },
        []() noexcept { return false; });
}

// The broker fills the stash of a node for its standing demand, and a take
// gives an admitted span of that node.  The broker fills the slot again with
// no miss.  A take of a node with no demand misses and counts.  A child of
// fork() reads the stash empty.  A second broker of the process is refused
// while the first lives, and the end of the first lets a new broker start.
void a_demand_fills_the_stash_of_its_node(::fixy::TestRunnerCtx const& test, os::RootSetRef const& roots) {
    ::foundation::core::Option<BrokerBox> minted = mint_stated_broker(test, roots);
    if (minted.is_none()) {
        report_skip();
        return;
    }
    {
        BrokerBox const broker = std::move(minted).expect("a broker of the process");
        concurrent::StashNode const empty_node = ::fixy::index<3>();
        concurrent::StashNode const node = ::fixy::index<0>();
        CRUCIBLE_TEST_ASSERT(test, broker->take(empty_node).is_none() && broker->misses() == 1);
        concurrent::DemandLease const lease = broker->declare(node, concurrent::DemandCount::constant<2>());
        CRUCIBLE_TEST_ASSERT(test, wait_until_held(*broker, node, 2) && broker->refusals() == 0);
        ::fixy::check::expect_dies(
            test,
            [&broker, node] noexcept {
                ::foundation::core::fatal("the child holds {} spans and takes {}", broker->held(node),
                                          broker->take(node).is_some() ? 1U : 0U);
            },
            ::foundation::core::TextView{"the child holds 0 spans and takes 0"});
        CRUCIBLE_TEST_ASSERT(test, broker->held(node) == 2);
        CRUCIBLE_TEST_ASSERT(test, is_one_huge_unit(broker->take(node)));
        CRUCIBLE_TEST_ASSERT(test, wait_until_held(*broker, node, 2));
        CRUCIBLE_TEST_ASSERT(test, mint_stated_broker(test, roots).is_none());
    }
    CRUCIBLE_TEST_ASSERT(test, mint_stated_broker(test, roots).is_some());
    ::fixy::check::pass(test, "a demand fills the stash of its node, a child of fork() reads it empty, and one broker "
                              "of the process lives at a time\n");
}

// With THP off, the thread of the broker ends at its start and books
// nothing: a demand fills no slot, and each take misses, so the taker takes
// base pages.  The source ends the process at a booking.
void thp_off_books_nothing(::fixy::TestRunnerCtx const& test, os::RootSetRef const& roots) {
    ::foundation::core::Option<BrokerBox> minted = mint_stated_broker(test, roots, ThpMode::never, Headroom{});
    if (minted.is_none()) {
        report_skip();
        return;
    }
    BrokerBox const broker = std::move(minted).expect("a broker of the process");
    while (broker->status() == concurrent::BrokerStatus::running)
        CRUCIBLE_SPIN_PAUSE;
    CRUCIBLE_TEST_ASSERT(test, broker->status() == concurrent::BrokerStatus::thp_never);
    concurrent::StashNode const node = ::fixy::index<0>();
    concurrent::DemandLease const lease = broker->declare(node, concurrent::DemandCount::constant<2>());
    CRUCIBLE_TEST_ASSERT(test, broker->take(node).is_none() && broker->misses() == 1);
    CRUCIBLE_TEST_ASSERT(test, broker->held(node) == 0 && broker->refusals() == 0);
    // A take of the allocator misses its huge stack and maps base pages, and
    // no broker feeds the stack.  The thread of the broker ended, so the wake
    // word holds running, and the miss issues no wake.
    alloc::SpanCounts const before = alloc::process_span_counts();
    std::uint32_t const wakes = broker->count_wakes();
    alloc::NodeSpan const span = take_units(test, 1);
    alloc::SpanCounts const counted = counts_since(before);
    CRUCIBLE_TEST_ASSERT(test, span.huge_units().size() == 0 && counted.huge_misses == 1);
    CRUCIBLE_TEST_ASSERT(test, counted.feeds == 0 && broker->count_wakes() == wakes);
    ::fixy::check::pass(test, "with THP off the broker books nothing, and each take misses\n");
}

// The delay of the next try after rounds refused rounds in a row: the first
// delay doubled one time for each round, up to the cap of RetryBackoff.  The
// double saturates, so no count of rounds shifts past the width of a word.
// Complexity: O(rounds).
[[nodiscard]] std::uint32_t delay_after(std::uint32_t rounds) noexcept {
    concurrent::RetryBackoff backoff = concurrent::RetryBackoff::first();
    for (std::uint32_t round = 0; round < rounds; ++round)
        backoff = backoff.doubled();
    return ::foundation::core::narrow<std::uint32_t>(backoff.delay().raw())
        .expect("a delay of RetryBackoff is at most 30000 ms");
}

// With a headroom of the cgroup of less than one span and its margin, each
// round refuses its booking before the source books: a demand fills no slot,
// and each take misses, so the taker takes base pages.  The source ends the
// process at a booking.  Each refused round doubles the delay of the next try
// from 100 ms, and the broker writes the count of its refused rounds and the
// delay as one word.
void zero_headroom_books_nothing(::fixy::TestRunnerCtx const& test, os::RootSetRef const& roots) {
    alloc::SpanCounts const before = alloc::process_span_counts();
    ::foundation::core::Option<BrokerBox> minted =
        mint_stated_broker(test, roots, ThpMode::madvise, Headroom::some(::foundation::core::ByteCount{0}));
    if (minted.is_none()) {
        report_skip();
        return;
    }
    BrokerBox const broker = std::move(minted).expect("a broker of the process");
    concurrent::StashNode const node = ::fixy::index<0>();
    concurrent::DemandLease const lease = broker->declare(node, concurrent::DemandCount::constant<2>());
    concurrent::RetryState state = broker->retry_state();
    while (state.refused_rounds < 2) {
        CRUCIBLE_SPIN_PAUSE;
        state = broker->retry_state();
    }
    CRUCIBLE_TEST_ASSERT(test, state.delay_ms == delay_after(state.refused_rounds));
    CRUCIBLE_TEST_ASSERT(test, broker->status() == concurrent::BrokerStatus::running);
    CRUCIBLE_TEST_ASSERT(test, broker->take(node).is_none() && broker->misses() == 1);
    CRUCIBLE_TEST_ASSERT(test, broker->held(node) == 0 && counts_since(before).feeds == 0);
    ::fixy::check::pass(test, "with no headroom the broker refuses each booking, its delay doubles, and each take "
                              "misses\n");
}

// A refused round waits the whole delay of its backoff: the refused demand
// still stands, and a miss wakes the park, but the broker parks again until
// the same deadline with no new round.  The test waits for round 4, whose
// delay is 1.6 s, so no slow step of the test reaches the deadline between
// the two parks.  The test asserts between the two parks and does not wait
// out the delay: the end of the broker at the end of the test stops it, and
// the stop ends the wait at once.  The parked mark is enough here: the test
// of the wait reads only the stop, so the miss cannot end the park in that
// test, and the word holds parked until the notifier takes it.
void a_refused_round_waits_its_whole_delay(::fixy::TestRunnerCtx const& test, os::RootSetRef const& roots) {
    ::foundation::core::Option<BrokerBox> minted =
        mint_stated_broker(test, roots, ThpMode::madvise, Headroom::some(::foundation::core::ByteCount{0}));
    if (minted.is_none()) {
        report_skip();
        return;
    }
    BrokerBox const broker = std::move(minted).expect("a broker of the process");
    concurrent::StashNode const node = ::fixy::index<0>();
    concurrent::DemandLease const lease = broker->declare(node, concurrent::DemandCount::constant<1>());
    while (broker->retry_state().refused_rounds < 4 || !broker->is_parked())
        CRUCIBLE_SPIN_PAUSE;
    concurrent::RetryState const parked = broker->retry_state();
    std::uint32_t const wakes = broker->count_wakes();
    CRUCIBLE_TEST_ASSERT(test, broker->take(node).is_none());
    CRUCIBLE_TEST_ASSERT(test, broker->count_wakes() == wakes + 1);
    while (!broker->is_parked())
        CRUCIBLE_SPIN_PAUSE;
    concurrent::RetryState const parked_again = broker->retry_state();
    CRUCIBLE_TEST_ASSERT(test, parked_again.refused_rounds == parked.refused_rounds);
    CRUCIBLE_TEST_ASSERT(test, parked_again.delay_ms == delay_after(parked.refused_rounds));
    ::fixy::check::pass(test, "a refused round waits its whole delay, and a miss in the delay starts no round\n");
}

// Refused takes use the spans of the huge stacks too (the refusals of foundation/alloc/Spans.h).  The
// stacks of node 0 hold two free spans of two units: one of base pages, and one of huge pages on a
// huge stack.  Each part runs in a child under a limit of its address space, which has a copy of the
// stacks.
//   - A take for node 1 gets the span of base pages, and a second one the span of huge pages.
//   - A take that no stack serves unmaps the span of base pages first.  The span of huge pages leaves
//     only for a second such take.
void refused_takes_reach_the_huge_stacks(::fixy::TestRunnerCtx const& test) {
    using ::foundation::core::ByteCount;
    constexpr std::size_t kUnit = ::foundation::core::kHugePageBytes.raw();
    auto const take_far = [&test] noexcept {
        os::Placement const node_one = os::Placement::on_node(os::NumaNodeId::constant<1>());
        return alloc::mint_node_span(test.cap().alloc, alloc::SpanRequest{ByteCount{2 * kUnit}, node_one});
    };
    auto const take_interleaved = [&test](std::size_t units) noexcept {
        os::NumaNodeSet nodes{};
        nodes.set(os::NumaNodeId::constant<0>());
        return alloc::mint_node_span(test.cap().alloc,
                                     alloc::SpanRequest{ByteCount{units * kUnit}, os::Placement::interleaved(nodes)});
    };
    // A fresh span takes its bytes and, for a moment, one period of the places less one page.
    ::crucible::test::require_clean_exit(
        test, ::crucible::test::run_under_limit_as_is(test, ByteCount{kUnit}, [&test, &take_far] noexcept {
            alloc::SpanCounts const before = alloc::process_span_counts();
            alloc::NodeSpan const plain = take_far().expect("the free span of base pages");
            CRUCIBLE_TEST_ASSERT(test, plain.huge_units().size() == 0 && counts_since(before).huge_takes == 0);
            alloc::NodeSpan const huge = take_far().expect("the free span of huge pages");
            CRUCIBLE_TEST_ASSERT(test, huge.huge_units().size() == 2 && counts_since(before).huge_takes == 1);
            CRUCIBLE_TEST_ASSERT(test, take_far().is_err() && counts_since(before).fresh_maps == 0);
        }));
    ::crucible::test::require_clean_exit(
        test, ::crucible::test::run_under_limit_as_is(test, os::kSpanPlacePeriod, [&] noexcept {
            // The case with THP off left a free span of one unit and one unit of demand, which the
            // broker served before it parked.  This part holds the two spans, so they do not leave.
            alloc::SpanCounts const before = alloc::process_span_counts();
            alloc::NodeSpan const demanded = take_units(test, 1);
            alloc::NodeSpan const left_over = take_units(test, 1);
            CRUCIBLE_TEST_ASSERT(test, demanded.huge_units().size() == 1 && left_over.huge_units().size() == 0);
            CRUCIBLE_TEST_ASSERT(test, counts_since(before).huge_takes == 1 && counts_since(before).stack_takes == 1);
            alloc::NodeSpan const first = take_interleaved(1).expect("the room of the span of base pages");
            CRUCIBLE_TEST_ASSERT(test, counts_since(before).unmaps == 1);
            CRUCIBLE_TEST_ASSERT(test, take_far().expect("the free span of huge pages").huge_units().size() == 2);
            alloc::NodeSpan const second = take_interleaved(2).expect("the room of the span of huge pages");
            CRUCIBLE_TEST_ASSERT(test, counts_since(before).unmaps == 2 && take_far().is_err());
        }));
    ::fixy::check::pass(test, "refused takes get and unmap the free spans of a huge stack last\n");
}

// A miss of the allocator wakes a parked broker: the broker with no demand
// parks on the wake word of the span source, the take of the allocator
// raises the demand of its huge stack and issues one futex wake, and the
// broker feeds one span of huge pages onto the stack in its next round.  The
// next take gets that span, whose record holds each unit huge.  The test
// takes spans of two units, a class that no other test takes.
//
// The test waits for a rise of the sleeps of the wake word, and not for its
// parked mark.  The broker marks the word before its test, so a miss in that
// gap reaches its test, and the broker runs on with no wake.  After a sleep
// the word holds parked until the notifier takes it, so the miss issues one
// wake.
void a_miss_of_the_allocator_wakes_a_parked_broker(::fixy::TestRunnerCtx const& test, os::RootSetRef const& roots) {
    std::uint32_t const sleeps = StatedBroker::count_sleeps();
    ::foundation::core::Option<BrokerBox> minted = mint_stated_broker(test, roots);
    if (minted.is_none()) {
        report_skip();
        return;
    }
    BrokerBox const broker = std::move(minted).expect("a broker of the process");
    while (StatedBroker::count_sleeps() == sleeps)
        CRUCIBLE_SPIN_PAUSE;
    alloc::SpanCounts const before = alloc::process_span_counts();
    std::uint32_t const wakes = broker->count_wakes();
    {
        alloc::NodeSpan const missed = take_units(test, 2);
        CRUCIBLE_TEST_ASSERT(test, missed.huge_units().size() == 0 && counts_since(before).huge_misses == 1);
    }
    while (counts_since(before).feeds == 0 && broker->refusals() == 0)
        CRUCIBLE_SPIN_PAUSE;
    CRUCIBLE_TEST_ASSERT(test, counts_since(before).feeds == 1 && broker->refusals() == 0);
    CRUCIBLE_TEST_ASSERT(test, broker->count_wakes() == wakes + 1U);
    {
        alloc::NodeSpan const fed = take_units(test, 2);
        CRUCIBLE_TEST_ASSERT(test, fed.huge_units().size() == 2 && counts_since(before).huge_takes == 1);
    }
    ::fixy::check::pass(test, "a miss of the allocator wakes a parked broker, which feeds a span of huge pages\n");
    refused_takes_reach_the_huge_stacks(test);
}

// While the broker runs, held inside a booking of its stash, a take of the
// stash gives none at once, and a miss of the allocator issues no futex wake:
// the wake word holds running.  The broker feeds the demand of the miss in
// the same round, after the gate opens, with no wake.  The parked mark is
// enough here: the declare after it either wakes the broker or meets its
// test, and in each case the broker books, and the test waits for that
// booking before the miss.  The test takes spans
// of four units, a class that no other test takes.
void a_miss_while_the_broker_runs_issues_no_wake(::fixy::TestRunnerCtx const& test, os::RootSetRef const& roots) {
    ::foundation::core::Option<BrokerBox> minted = mint_stated_broker(test, roots);
    if (minted.is_none()) {
        report_skip();
        return;
    }
    BrokerBox const broker = std::move(minted).expect("a broker of the process");
    while (!broker->is_parked())
        CRUCIBLE_SPIN_PAUSE;
    alloc::SpanCounts const before = alloc::process_span_counts();
    std::uint32_t const booked = bookings.load_acquire();
    is_booking_held.store_release(true);
    concurrent::StashNode const node = ::fixy::index<0>();
    concurrent::DemandLease const lease = broker->declare(node, concurrent::DemandCount::constant<1>());
    while (bookings.load_acquire() == booked)
        CRUCIBLE_SPIN_PAUSE;
    std::uint32_t const wakes = broker->count_wakes();
    CRUCIBLE_TEST_ASSERT(test, broker->take(node).is_none());
    {
        alloc::NodeSpan const missed = take_units(test, 4);
        CRUCIBLE_TEST_ASSERT(test, counts_since(before).huge_misses == 1);
    }
    CRUCIBLE_TEST_ASSERT(test, broker->count_wakes() == wakes);
    is_booking_held.store_release(false);
    while (counts_since(before).feeds == 0 && broker->refusals() == 0)
        CRUCIBLE_SPIN_PAUSE;
    CRUCIBLE_TEST_ASSERT(test, counts_since(before).feeds == 1 && broker->count_wakes() == wakes);
    ::fixy::check::pass(test, "a miss while the broker runs issues no futex wake, and a take never waits on it\n");
}

// A demand that its lease withdraws while the broker books issues no booking
// after the one in flight: the broker reads the demand before each booking,
// and parks when no demand is left.  The parked mark is enough here: the
// first wait only lets the broker end its first round, and after the second
// mark no demand stands, so the broker books nothing more whether it waits
// or not.
void withdrawn_demand_issues_no_booking(::fixy::TestRunnerCtx const& test, os::RootSetRef const& roots) {
    ::foundation::core::Option<BrokerBox> minted = mint_stated_broker(test, roots);
    if (minted.is_none()) {
        report_skip();
        return;
    }
    BrokerBox const broker = std::move(minted).expect("a broker of the process");
    while (!broker->is_parked())
        CRUCIBLE_SPIN_PAUSE;
    std::uint32_t const booked = bookings.load_acquire();
    is_booking_held.store_release(true);
    {
        concurrent::DemandLease const lease =
            broker->declare(::fixy::index<0>(), concurrent::DemandCount::constant<2>());
        while (bookings.load_acquire() == booked)
            CRUCIBLE_SPIN_PAUSE;
    }
    is_booking_held.store_release(false);
    while (!broker->is_parked())
        CRUCIBLE_SPIN_PAUSE;
    CRUCIBLE_TEST_ASSERT(test, bookings.load_acquire() == booked + 1U && broker->refusals() == 0);
    ::fixy::check::pass(test, "a withdrawn demand issues no booking after the one in flight\n");
}

// A taker that holds a slot in the middle of its take leaves the slot neither
// empty nor full, so the node lacks a span and has no slot to fill.  The
// broker books one span for the lack at the deadline of its park, finds no
// empty slot, keeps the span as the spare of the node, and parks until a
// notify: it books no second span while the take holds the slot.  The gate
// holds the one booking, so the test reads the count of the sleeps before
// the broker can park again.  After the take, a miss wakes the broker, which
// puts the spare in the empty slot with no booking.
void a_held_slot_costs_one_booking(::fixy::TestRunnerCtx const& test, os::RootSetRef const& roots) {
    ::foundation::core::Option<BrokerBox> minted = mint_stated_broker(test, roots);
    if (minted.is_none()) {
        report_skip();
        return;
    }
    BrokerBox const broker = std::move(minted).expect("a broker of the process");
    concurrent::StashNode const node = ::fixy::index<0>();
    concurrent::StashNode const empty_node = ::fixy::index<5>();
    concurrent::DemandLease const lease = broker->declare(node, concurrent::DemandCount::constant<4>());
    CRUCIBLE_TEST_ASSERT(test, wait_until_held(*broker, node, 4));
    std::uint32_t const booked = bookings.load_acquire();
    is_booking_held.store_release(true);
    bool is_one_booking = false;
    auto hold = [&broker, &is_one_booking, booked]() noexcept {
        while (bookings.load_acquire() == booked)
            CRUCIBLE_SPIN_PAUSE;
        std::uint32_t const sleeps = StatedBroker::count_sleeps();
        is_booking_held.store_release(false);
        while (StatedBroker::count_sleeps() == sleeps && bookings.load_acquire() == booked + 1U)
            CRUCIBLE_SPIN_PAUSE;
        is_one_booking = bookings.load_acquire() == booked + 1U && broker->held(::fixy::index<0>()) == 3;
    };
    ::foundation::core::Option<concurrent::BackedHugeSpan> const taken =
        broker->take_held(concurrent::mint_held_take_key(test), node, hold);
    CRUCIBLE_TEST_ASSERT(test, is_one_huge_unit(taken) && is_one_booking);
    CRUCIBLE_TEST_ASSERT(test, broker->take(empty_node).is_none());
    CRUCIBLE_TEST_ASSERT(test, wait_until_held(*broker, node, 4));
    CRUCIBLE_TEST_ASSERT(test, bookings.load_acquire() == booked + 1U && broker->refusals() == 0);
    ::fixy::check::pass(test, "a taker that holds a slot costs one booking, and a miss then fills the slot with the "
                              "spare\n");
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    // The cases count the spans and the address space of the process, so it has no memory helper.
    ::fixy::pages::set_memory_helper(::fixy::BgLoadCtx{::foundation::effects::testing::bg()},
                                     ::fixy::pages::MemoryHelper::off);
    // The set lives past each broker of the test, so the end of a broker ends
    // its borrow first.
    os::RootSet const set = ::fixy::fs::mint_test_root_set(test, ::fixy::fs::RootPlan{});
    os::RootSetRef const roots = set.ref();
    a_census_of_each_unit_huge_admits_the_span(test, roots);
    a_unit_of_base_pages_gives_the_span_back(test, roots);
    a_census_of_another_span_gives_the_span_back(test, roots);
    a_demand_fills_the_stash_of_its_node(test, roots);
    thp_off_books_nothing(test, roots);
    zero_headroom_books_nothing(test, roots);
    a_refused_round_waits_its_whole_delay(test, roots);
    a_miss_of_the_allocator_wakes_a_parked_broker(test, roots);
    a_miss_while_the_broker_runs_issues_no_wake(test, roots);
    withdrawn_demand_issues_no_booking(test, roots);
    a_held_slot_costs_one_booking(test, roots);
    return 0;
}
