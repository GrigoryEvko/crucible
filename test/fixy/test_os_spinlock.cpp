// The witnessed gates, the spin gate and the blocking gate, taken and given
// back through their doors.  Each case gives the door a context its wait
// strategy admits and a Permission.  A body gets the held context of the gate
// when it takes one argument, and a body of a held context takes a gate of a
// deeper level.
//
// The cells that prove a door is CLOSED cannot live here: a private
// member access is a compile error, not a runtime result. They are the
// neg fixtures named in the check file of the header.

#include <fixy/os/SpinLock.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/permissions/Permission.h>

#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;
namespace spin = ::fixy::spin;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

// The shape a spinner has: a context that owns Div, because the wait has no
// exit until the release, and owns neither IO nor Block.
using SpinnerCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Div>>;

// The shape background work that may wait has: it owns Block.
using BackgroundBlockCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

struct GateTag {
    using permission_row = eff::Row<>;
};
struct DeeperTag {
    using permission_row = eff::Row<>;
};

inline constexpr ::fixy::GateLevel kGateLevel{1};
inline constexpr ::fixy::GateLevel kDeeperLevel{2};

// One case per gate: the gate and the context its strategy admits.
struct SpinCase {
    using gate_type = spin::SpinLock<GateTag, kGateLevel>;
    using deeper_type = spin::SpinLock<DeeperTag, kDeeperLevel>;
    [[nodiscard]] static SpinnerCtx context() noexcept { return SpinnerCtx{eff::testing::test()}; }
};

struct BlockingCase {
    using gate_type = spin::BlockingLock<GateTag, kGateLevel>;
    using deeper_type = spin::BlockingLock<DeeperTag, kDeeperLevel>;
    [[nodiscard]] static BackgroundBlockCtx context() noexcept { return BackgroundBlockCtx{eff::testing::bg()}; }
};

// The door runs the body and gives its value, and it gives the gate back
// after the body, so a try after the door takes the gate.  A body that takes
// one argument gets the held context, which takes a gate of a deeper level.
template <typename Case>
void check_gate_releases_after_the_body() {
    auto const ctx = Case::context();
    typename Case::gate_type gate{};
    typename Case::deeper_type deeper{};
    auto proof = perm::mint_permission_root<GateTag>();

    std::uint64_t const value = gate.with(ctx, proof, []() noexcept { return std::uint64_t{7}; });
    CRUCIBLE_TEST_ASSERT(kTest, value == 7);

    // The body mints the proof of the deeper gate itself: a body captures no
    // linear value, so it holds the proof as its own local.
    std::uint64_t const nested = gate.with(ctx, proof, [&deeper](auto const& held) noexcept {
        auto deeper_proof = perm::mint_permission_root<DeeperTag>();
        return deeper.with(held, deeper_proof, [](auto const& deeper_held) noexcept {
            static_assert(std::remove_cvref_t<decltype(deeper_held)>::cap_type::level == kDeeperLevel);
            return std::uint64_t{11};
        });
    });
    CRUCIBLE_TEST_ASSERT(kTest, nested == 11);

    // The door gave the gate back, so a try takes it, two times.
    CRUCIBLE_TEST_ASSERT(kTest, gate.try_with(ctx, proof, []() noexcept {}).is_some());
    CRUCIBLE_TEST_ASSERT(kTest, gate.try_with(ctx, proof, []() noexcept { return std::uint64_t{3}; })
                                        .match([](std::uint64_t given) noexcept { return given; },
                                               []() noexcept { return std::uint64_t{0}; })
                                    == 3);
}

// A holder takes the gate and waits in its body until a second thread tried
// the gate.  The try gives no value and runs no body, and the plain door of
// the second thread waits until the holder gives the gate back.  On the
// blocking gate the second thread sleeps on the futex, so the release that
// wakes a sleeper runs too.
template <typename Case>
void check_a_held_gate_refuses_a_try_and_a_waiter_gets_it_after() {
    typename Case::gate_type gate{};
    ::fixy::Atomic<bool> is_held{false};
    ::fixy::Atomic<bool> is_tried{false};
    ::fixy::Atomic<bool> did_try_run_its_body{false};
    ::fixy::Atomic<bool> has_waiter_acquired{false};

    auto holder = [&gate, &is_held, &is_tried]() noexcept {
        auto const ctx = Case::context();
        auto proof = perm::mint_permission_root<GateTag>();
        gate.with(ctx, proof, [&is_held, &is_tried]() noexcept {
            is_held.store_release(true);
            while (!is_tried.load_acquire()) {
                CRUCIBLE_SPIN_PAUSE;
            }
        });
    };
    auto waiter = [&gate, &is_held, &is_tried, &did_try_run_its_body, &has_waiter_acquired]() noexcept {
        auto const ctx = Case::context();
        auto proof = perm::mint_permission_root<GateTag>();
        while (!is_held.load_acquire()) {
            CRUCIBLE_SPIN_PAUSE;
        }
        bool const is_taken =
            gate.try_with(ctx, proof, [&did_try_run_its_body]() noexcept { did_try_run_its_body.store_release(true); })
                .is_some();
        CRUCIBLE_TEST_ASSERT(kTest, !is_taken);
        is_tried.store_release(true);
        gate.with(ctx, proof, [&has_waiter_acquired]() noexcept { has_waiter_acquired.store_release(true); });
    };
    ::fixy::BgLoadCtx const bg{eff::testing::bg()};
    ::fixy::thread::run_joined_raw_probe(bg, kTest, "the holder and the waiter take one gate on purpose",
                                         ::fixy::thread::ThreadOptions{}, std::move(holder), std::move(waiter))
        .expect("the thread door starts the holder and the waiter");
    CRUCIBLE_TEST_ASSERT(kTest, !did_try_run_its_body.load_acquire());
    CRUCIBLE_TEST_ASSERT(kTest, has_waiter_acquired.load_acquire());
}

// Four threads, one gate: the mutual exclusion the gate exists for.  The
// counter is plain, so a torn increment would show up as a short total.  On
// the blocking gate, four threads against one holder put waiters to sleep,
// so the release path that wakes a sleeper runs too.
template <typename Case>
void check_the_gate_excludes() {
    constexpr std::uint64_t per_thread = 20000;
    typename Case::gate_type gate{};
    std::uint64_t counter = 0;
    auto adder = [&gate, &counter]() noexcept {
        auto const ctx = Case::context();
        auto proof = perm::mint_permission_root<GateTag>();
        for (std::uint64_t step = 0; step < per_thread; ++step) {
            gate.with(ctx, proof, [&counter]() noexcept { ++counter; });
        }
    };
    ::fixy::BgLoadCtx const bg{eff::testing::bg()};
    ::fixy::thread::run_joined_raw_probe(bg, kTest, "the four threads add to one count of one gate on purpose",
                                         ::fixy::thread::ThreadOptions{}, auto{adder}, auto{adder}, auto{adder},
                                         std::move(adder))
        .expect("the thread door starts each adder");
    CRUCIBLE_TEST_ASSERT(kTest, counter == 4 * per_thread);
}

template <typename Case>
void check_case() {
    check_gate_releases_after_the_body<Case>();
    check_a_held_gate_refuses_a_try_and_a_waiter_gets_it_after<Case>();
    check_the_gate_excludes<Case>();
}

}  // namespace

int main() {
    check_case<SpinCase>();
    check_case<BlockingCase>();
    ::fixy::check::pass(kTest, "test_os_spinlock: PASSED\n");
    return 0;
}
