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
// and it fills the stash of a node for the standing demand of the node.

#include <fixy/concurrent/HugePageBroker.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/SpanCensus.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Fatal.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PageSource.h>

#include <cstdint>
#include <utility>

namespace {

namespace os = ::foundation::os;
namespace concurrent = ::fixy::concurrent;

// A booking of two units, which ends the test when the host refuses it.
[[nodiscard]] os::BookedSpan book_two_units(::fixy::TestRunnerCtx const& test) noexcept {
    return concurrent::book_test_span(test, os::SpanUnits::constant<2>(), os::Placement::unknown())
        .expect("the host books a span of two units");
}

// The stated census of the span, with the huge units of the test.
[[nodiscard]] os::SpanCensus census_of(::fixy::TestRunnerCtx const& test, os::BookedSpan& span,
                                       os::SpanUnitSet huge) noexcept {
    return ::fixy::pages::mint_test_census(test, span.range(), huge).expect("a test states the census of its span");
}

void a_census_of_each_unit_huge_admits_the_span(::fixy::TestRunnerCtx const& test) {
    os::BookedSpan span = book_two_units(test);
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

void a_unit_of_base_pages_gives_the_span_back(::fixy::TestRunnerCtx const& test) {
    os::BookedSpan span = book_two_units(test);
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

void a_census_of_another_span_gives_the_span_back(::fixy::TestRunnerCtx const& test) {
    os::BookedSpan span = book_two_units(test);
    os::BookedSpan other = book_two_units(test);
    os::SpanUnitSet each{};
    each.set(::fixy::index<0>());
    each.set(::fixy::index<1>());
    os::SpanCensus const census = census_of(test, other, each);
    CRUCIBLE_TEST_ASSERT(test, concurrent::admit_huge_span(std::move(span), census).is<os::BookedSpan>());
    ::fixy::check::pass(test, "a census of another span gives the span back\n");
}

// A source that books through the test door and states each unit of its
// spans huge, so the broker admits each span on each host.
class StatedSource final {
public:
    explicit StatedSource(::fixy::TestRunnerCtx test) noexcept : test_{test} {}

    [[nodiscard]] ::foundation::core::Result<os::BookedSpan, os::Errno> book(concurrent::SourceKey const& /*key*/,
                                                                             concurrent::BrokerCtx const& /*ctx*/,
                                                                             os::SpanUnits units,
                                                                             os::Placement placement) noexcept {
        return concurrent::book_test_span(test_, units, placement);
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
};

namespace eff = ::foundation::effects;

using StatedBroker = concurrent::HugePageBroker<StatedSource>;
using BrokerBox = ::foundation::core::Box<StatedBroker>;

// The context that starts a broker: a background test context that starts
// threads, maps its cells, and makes the seed of its park word.
using StartCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

// A broker of spans of one unit with the stated source, or no value when the
// kernel is older than its floor, when the base page is not 4 KiB, or when
// another broker lives.
[[nodiscard]] ::foundation::core::Option<BrokerBox> mint_stated_broker(::fixy::TestRunnerCtx const& test) noexcept {
    using os::KernelFlag;
    auto fault = os::mint_flag_admitted<KernelFlag::per_vma_anonymous_fault>(os::running_kernel());
    auto census = os::mint_flag_admitted<KernelFlag::pagemap_scan>(os::running_kernel());
    if (fault.is_none() || census.is_none()) return ::foundation::core::Option<BrokerBox>{};
    return concurrent::mint_huge_page_broker(StartCtx{eff::testing::bg()}, StatedSource{test},
                                             os::SpanUnits::constant<1>(), std::move(fault).expect("the fault proof"),
                                             std::move(census).expect("the census proof"));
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
void a_demand_fills_the_stash_of_its_node(::fixy::TestRunnerCtx const& test) {
    ::foundation::core::Option<BrokerBox> minted = mint_stated_broker(test);
    if (minted.is_none()) {
        ::fixy::report(::fixy::Sink::Err,
                       "[skipped] the broker: the kernel is older than its floor, or the base page is not 4 KiB\n");
        return;
    }
    {
        BrokerBox const broker = std::move(minted).expect("a broker of the process");
        concurrent::StashNode const empty_node = ::fixy::index<3>();
        concurrent::StashNode const node = ::fixy::index<0>();
        CRUCIBLE_TEST_ASSERT(test, broker->take(empty_node).is_none() && broker->misses() == 1);
        concurrent::DemandLease const lease = broker->declare(node, concurrent::DemandCount::constant<2>());
        bool const is_filled = wait_until_held(*broker, node, 2);
        if (broker->status() == concurrent::BrokerStatus::thp_never) {
            ::fixy::report(::fixy::Sink::Err, "[skipped] the broker: the THP mode of the host is never\n");
            return;
        }
        CRUCIBLE_TEST_ASSERT(test, is_filled && broker->refusals() == 0);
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
        CRUCIBLE_TEST_ASSERT(test, mint_stated_broker(test).is_none());
    }
    CRUCIBLE_TEST_ASSERT(test, mint_stated_broker(test).is_some());
    ::fixy::check::pass(test, "a demand fills the stash of its node, a child of fork() reads it empty, and one broker "
                              "of the process lives at a time\n");
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    a_census_of_each_unit_huge_admits_the_span(test);
    a_unit_of_base_pages_gives_the_span_back(test);
    a_census_of_another_span_gives_the_span_back(test);
    a_demand_fills_the_stash_of_its_node(test);
    return 0;
}
