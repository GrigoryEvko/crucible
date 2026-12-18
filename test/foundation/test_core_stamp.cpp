// Tests of the stamp of a clock of foundation/core/Stamp.h.
//
// For each pair of 8-bit stamps, steps_since gives the plain difference when
// the earlier stamp is not later, and no value otherwise, and the order of
// the stamps is the order of their words.  advanced agrees with the sum at
// each stamp and each step that stays inside the word.  A step past the top
// of the word breaks the fatal invariant of advanced, and a child that takes
// it ends with no clean exit.

#include <foundation/core/Stamp.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <foundation/Platform.h>
#include <foundation/core/Convert.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

using ::fixy::TestRunnerCtx;
namespace core = ::foundation::core;

struct TickTag final {};
using Tick = core::Stamp<TickTag, std::uint8_t>;

// Complexity: 2^16 pairs.
[[nodiscard]] int check_pairs() noexcept {
    for (std::uint32_t later = 0; later <= 0xFFU; ++later) {
        for (std::uint32_t earlier = 0; earlier <= 0xFFU; ++earlier) {
            Tick const late{core::wrapping_narrow<std::uint8_t>(later)};
            Tick const early{core::wrapping_narrow<std::uint8_t>(earlier)};
            core::Option<std::uint8_t> const steps = late.steps_since(early);
            if (steps.is_some() != (earlier <= later)) return 1;
            for (std::uint8_t const value : steps) {
                if (value != later - earlier) return 2;
            }
            if ((early < late) != (earlier < later) || (early <= late) != (earlier <= later)) return 3;
            if ((early > late) != (earlier > later) || (early >= late) != (earlier >= later)) return 4;
            if ((early == late) != (earlier == later)) return 5;
            if (earlier <= 0xFFU - later) {
                Tick const moved = late.advanced(core::wrapping_narrow<std::uint8_t>(earlier));
                if (moved.word() != later + earlier) return 6;
            }
        }
    }
    return 0;
}

// A step past the top of the word ends the child.
[[gnu::noipa]] void step_past_the_top() noexcept {
    Tick const top{std::uint8_t{255}};
    static_cast<void>(top.advanced(std::uint8_t{1}));
}

void test_a_step_past_the_top_ends_the_child(TestRunnerCtx const& test) {
    ::fixy::process::ChildReport const report =
        ::fixy::process::wait(
            ::fixy::process::spawn_child(test, [] noexcept { step_past_the_top(); }).expect("the test starts a child"))
            .expect("the test waits for its child");
    CRUCIBLE_TEST_ASSERT(test, !report.is_exit_with(0));
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    if (int const rc = check_pairs(); rc != 0) return rc;
    test_a_step_past_the_top_ends_the_child(test);
    return 0;
}
