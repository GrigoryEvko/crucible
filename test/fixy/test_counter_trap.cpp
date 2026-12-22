// Tests of the trap door of fixy/os/CounterTrap.h.
//
// While a trap lives, a read of the counter of the core ends a process with no
// handler by SIGSEGV.  The end of the trap puts the state from before back: the
// counter gives its count again, or an outer trap goes on.
//
// The trap is one of x86-64.  On a host with no trap the mint gives einval, and
// the test reads that error only.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/CounterTrap.h>
#include <fixy/os/Signal.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/SpinHint.h>

#include <cstdint>
#include <utility>

namespace {

namespace counter = ::fixy::counter;
using ::fixy::check::expect_dies_by;
using ::fixy::signal::FatalSignal;
using ::foundation::os::read_spin_counter;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

[[nodiscard]] counter::CounterTrap set_trap() noexcept {
    return counter::mint_counter_trap(kTest).expect("the kernel sets the trap");
}

[[nodiscard]] bool has_trap() noexcept {
    return counter::mint_counter_trap(kTest).match([](counter::CounterTrap) noexcept { return true; },
                                                   [](::foundation::os::Errno error) noexcept {
                                                       CRUCIBLE_TEST_ASSERT(kTest,
                                                                            error == ::foundation::os::Errno::einval);
                                                       return false;
                                                   });
}

void test_a_read_under_a_trap_sends_the_signal() {
    expect_dies_by(
        kTest,
        [] noexcept {
            counter::CounterTrap const trap = set_trap();
            static_cast<void>(read_spin_counter());
        },
        FatalSignal::segmentation_fault);
    ::fixy::check::pass(kTest, "  a read of the counter under a trap ends the process by SIGSEGV\n");
}

void test_the_end_of_a_trap_gives_the_count_again() {
    { counter::CounterTrap const trap = set_trap(); }
    std::uint64_t const first = read_spin_counter();
    CRUCIBLE_TEST_ASSERT(kTest, read_spin_counter() >= first);
    {
        // The move takes the trap with it, and it ends one time.
        counter::CounterTrap outer = set_trap();
        counter::CounterTrap const moved = std::move(outer);
    }
    CRUCIBLE_TEST_ASSERT(kTest, read_spin_counter() >= first);
    ::fixy::check::pass(kTest, "  the end of a trap gives the count again\n");
}

void test_an_inner_trap_leaves_the_outer_one() {
    expect_dies_by(
        kTest,
        [] noexcept {
            counter::CounterTrap const outer = set_trap();
            { counter::CounterTrap const inner = set_trap(); }
            static_cast<void>(read_spin_counter());
        },
        FatalSignal::segmentation_fault);
    ::fixy::check::pass(kTest, "  the end of an inner trap leaves the outer one in place\n");
}

}  // namespace

int main() {
    if (!has_trap()) {
        ::fixy::check::pass(kTest, "  this host has no trap of the counter\n");
        return 0;
    }
    test_the_end_of_a_trap_gives_the_count_again();
    test_a_read_under_a_trap_sends_the_signal();
    test_an_inner_trap_leaves_the_outer_one();
    return 0;
}
