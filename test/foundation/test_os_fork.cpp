// The door of the fork of the process of foundation/os/Fork.h.
//
//   - The epoch is 0 in the first process, and an arm leaves it at 0.
//   - A fork after the arm raises the epoch of the child by one, and leaves
//     the epoch of the parent as it was.
//   - The prepare hooks run in the parent before the fork, in the reverse
//     order of their registration.  The child hooks run in the child, and the
//     parent hooks in the parent, each in the order of their registration.
//     The child sees the epoch of the child in its hooks.
//   - Handlers that the C library holds twice run the hooks one time.
//
// Each check in the child ends the child through fatal with a text that
// holds the facts of the child, and the parent reads that text
// (expect_dies).

#include <foundation/os/Fork.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

// The order of the runs of the hooks of each kind: each hook adds its digit
// to the number of its kind, so the first hook to run is the high digit.
constinit core::Atomic<std::uint32_t> prepare_order{0};
constinit core::Atomic<std::uint32_t> parent_order{0};
constinit core::Atomic<std::uint32_t> child_order{0};
// The epoch that the first child hook reads.
constinit core::Atomic<std::uint64_t> epoch_in_child_hook{0};

void add_digit(core::Atomic<std::uint32_t>& number, std::uint32_t digit) noexcept {
    number.store_release(number.load_acquire() * 10 + digit);
}

void first_prepare() noexcept { add_digit(prepare_order, 1); }
void second_prepare() noexcept { add_digit(prepare_order, 2); }
void first_parent() noexcept { add_digit(parent_order, 1); }
void second_parent() noexcept { add_digit(parent_order, 2); }
void first_child() noexcept {
    epoch_in_child_hook.store_release(os::current_fork_epoch().raw());
    add_digit(child_order, 1);
}
void second_child() noexcept { add_digit(child_order, 2); }

void epoch_starts_at_zero(TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, os::current_fork_epoch() == os::ForkEpoch{0});
    os::arm_fork_epoch().expect("the C library registers the handlers of the fork");
    os::arm_fork_epoch().expect("a second arm returns at once");
    CRUCIBLE_TEST_ASSERT(test, os::current_fork_epoch() == os::ForkEpoch{0});
    pass(test, "  epoch_starts_at_zero: PASSED\n");
}

void fork_raises_the_epoch_of_the_child(TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test, [] noexcept { core::fatal("the child has the epoch {}", os::current_fork_epoch().raw()); },
        "the child has the epoch 1");
    CRUCIBLE_TEST_ASSERT(test, os::current_fork_epoch() == os::ForkEpoch{0});
    pass(test, "  fork_raises_the_epoch_of_the_child: PASSED\n");
}

void hooks_run_in_their_order(TestRunnerCtx const& test) {
    os::register_fork_hooks(os::ForkHooks{.prepare = &first_prepare, .parent = &first_parent, .child = &first_child})
        .expect("the first owner takes a row");
    os::register_fork_hooks(os::ForkHooks{.prepare = &second_prepare, .parent = &second_parent, .child = &second_child})
        .expect("the second owner takes a row");
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            core::fatal("the child saw prepare {} child {} epoch {}", prepare_order.load_acquire(),
                        child_order.load_acquire(), epoch_in_child_hook.load_acquire());
        },
        "the child saw prepare 21 child 12 epoch 1");
    CRUCIBLE_TEST_ASSERT(test, prepare_order.load_acquire() == 21 && parent_order.load_acquire() == 12);
    CRUCIBLE_TEST_ASSERT(test, child_order.load_acquire() == 0);
    pass(test, "  hooks_run_in_their_order: PASSED\n");
}

// Two arms at the same time each register the handlers, so the C library
// holds them twice.  The hooks still run one time at a fork, and the child
// raises its epoch by one.
void a_second_registration_runs_the_hooks_once(TestRunnerCtx const& test) {
    os::detail::register_fork_handlers().expect("the C library registers the handlers a second time");
    prepare_order.store_release(0);
    parent_order.store_release(0);
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            core::fatal("the child saw prepare {} child {} epoch {}", prepare_order.load_acquire(),
                        child_order.load_acquire(), os::current_fork_epoch().raw());
        },
        "the child saw prepare 21 child 12 epoch 1");
    CRUCIBLE_TEST_ASSERT(test, prepare_order.load_acquire() == 21 && parent_order.load_acquire() == 12);
    pass(test, "  a_second_registration_runs_the_hooks_once: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    epoch_starts_at_zero(test);
    fork_raises_the_epoch_of_the_child(test);
    hooks_run_in_their_order(test);
    a_second_registration_runs_the_hooks_once(test);
    pass(test, "test_os_fork: PASSED\n");
    return 0;
}
