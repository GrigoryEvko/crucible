// The start steps of foundation/StartOrder.h run before each constructor with
// no priority.  A static object of this program has such a constructor, and
// it reads what two start steps of the base leave before main:
//   - the rate of the counter, which the step wait_facts settles.  No write
//     follows the step, so the object reads the rate that main reads.  A
//     start function whose priority the compiler drops runs among the
//     constructors with no priority, in the order of the link, so it runs
//     after the object of this program, and the object reads the rate zero.
//   - the cache of released spans of the process, which the step span_cache
//     fills.  main calls the cache, so the link takes the step.  The object
//     reads the holder before any call, because a call fills an empty
//     holder.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/alloc/SpanCache.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/WaitBudget.h>

namespace {

namespace eff = ::foundation::effects;
namespace os = ::foundation::os;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

[[nodiscard]] eff::cap::Nondet nondet() noexcept { return eff::extract_bare_from_ctx<eff::Effect::Nondet>(kTest); }

// What the constructor of the static object reads, before main.
struct ReadAtStart {
    os::TickRate rate{};
    bool is_span_cache_filled = false;

    ReadAtStart() noexcept
        : rate{os::tick_rate_of_process(nondet())},
          is_span_cache_filled{::foundation::alloc::detail::process_span_holder_.is_filled()} {}
};

ReadAtStart const read_at_start{};

}  // namespace

int main() {
    CRUCIBLE_TEST_ASSERT(kTest, read_at_start.rate == os::tick_rate_of_process(nondet()));
    CRUCIBLE_TEST_ASSERT(kTest, read_at_start.is_span_cache_filled);
    constexpr auto spin = kTest.in_row<eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::Div>>();
    static_cast<void>(::foundation::alloc::released_span_counts(spin));
    ::fixy::check::pass(kTest, "test_start_order: PASSED\n");
    return 0;
}
