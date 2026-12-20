// The start functions of the base run before each constructor with no
// priority.  A static object of this program has such a constructor, and it
// reads the rate of the counter, which the start-up hook of the wait facts
// of src/fixy/os/SpinBudget.cpp settles.  No write follows the hook, so the
// object reads the rate that main reads.  A start function whose priority
// the compiler drops runs among the constructors with no priority, in the
// order of the link, so it runs after the object of this program, and the
// object reads the rate zero.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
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

    ReadAtStart() noexcept : rate{os::tick_rate_of_process(nondet())} {}
};

ReadAtStart const read_at_start{};

}  // namespace

int main() {
    CRUCIBLE_TEST_ASSERT(kTest, read_at_start.rate == os::tick_rate_of_process(nondet()));
    ::fixy::check::pass(kTest, "test_start_order: PASSED\n");
    return 0;
}
