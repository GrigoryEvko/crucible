// The foreign door of the window stack of foundation/core/WindowStack.h, with
// an arm that raises.  A vessel unit calls an operator of PyTorch in the arm
// of a foreign door, and the operator can raise.  The window of the door then
// ends on the unwind.  This test compiles with exceptions and RTTI, as a
// vessel unit does, and the other units of the base compile with neither.

#include <foundation/Quarantine.h>
#include <foundation/core/WindowStack.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

namespace core = ::foundation::core;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

using Stack = core::WindowStack<std::uint32_t, 8>;

[[nodiscard]] constexpr core::WindowCount count_of(std::uint32_t count) noexcept { return core::WindowCount{count}; }

// An arm of a foreign door that raises ends its window on the unwind, and a
// foreign door gives the reference that its arm gives.
void test_a_foreign_door_ends_its_window_on_a_raise() {
    Stack stack{};
    std::uint32_t caught = 0;
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[arm-raises-foreign]: an arm raises through a foreign door, as an operator of PyTorch raises")
    try {
        static_cast<void>(stack.with_foreign_window(
            count_of(4),
            [](auto window) -> std::uint32_t {
                if (window.size() == 4) throw std::uint32_t{7};
                return 0;
            },
            [] noexcept { return std::uint32_t{0}; }));
    } catch (std::uint32_t const& thrown) {
        caught = thrown;
    }
    std::uint32_t held = 9;
    std::uint32_t& given = stack.with_foreign_window<2>([&held](auto) noexcept -> std::uint32_t& { return held; },
                                                        [&held]() noexcept -> std::uint32_t& { return held; });
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    CRUCIBLE_TEST_ASSERT(kTest, caught == 7 && stack.held() == 0 && &given == &held);
}

}  // namespace

int main() {
    test_a_foreign_door_ends_its_window_on_a_raise();
    ::fixy::check::pass(kTest, "test_core_window_stack_raise: PASSED\n");
    return 0;
}
