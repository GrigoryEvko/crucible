// The broker of huge pages of fixy/concurrent/HugePageBroker.h.
//
// The admission: a booked span whose census measured its own range and holds
// each unit huge becomes a span of huge pages under the band of the tier
// Huge.  A census with a unit of base pages, and a census of another span,
// give the span back as it was.  The census of each case is a census that the
// test states (fixy/os/SpanCensus.h), so the test runs on a host with no
// huge page free.

#include <fixy/concurrent/HugePageBroker.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/SpanCensus.h>
#include <foundation/core/Choice.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PageSource.h>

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

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    a_census_of_each_unit_huge_admits_the_span(test);
    a_unit_of_base_pages_gives_the_span_back(test);
    a_census_of_another_span_gives_the_span_back(test);
    return 0;
}
