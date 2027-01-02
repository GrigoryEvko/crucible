// The door of the fork of the process of foundation/os/Fork.h.
//
//   - The epoch is 0 in the first process, and an arm leaves it at 0.
//   - A fork raises the epoch of the child by one, also before the first arm of
//     the program, and leaves the epoch of the parent as it was.
//   - The prepare hooks run in the parent before the fork, in the reverse
//     order of their registration.  The child hooks run in the child, and the
//     parent hooks in the parent, each in the order of their registration.
//     The child sees the epoch of the child in its hooks.
//   - One thread stays in its prepare hook while a second thread forks.  Each
//     of the two forks runs each of its hooks one time.
//   - An owner registers its hooks inside a fork.  Its parent hook and its child
//     hook wait for the next fork, and an owner with no prepare does not wait.
//   - A prepare hook and a parent hook fork.  The inner child raises the epoch
//     and runs the child hooks of the held rows, but not the one of the row of
//     the hook.  The outer fork runs each of its hooks one time.
//   - The kernel refuses a fork two times.  Each prepare hook gets its parent
//     hook.
//   - Four threads fork beside the cache of released spans, whose hooks hold its
//     lock.  Each child raises its epoch, and the parent goes on.
//
// The first three cases end the child through fatal with a text that holds the
// facts of the child, and the parent reads that text (expect_dies).  Each later
// case runs in a child of its own, so its hooks are in no other case.

#include <foundation/os/Fork.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/alloc/SpanCache.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>

#include "../fixy/thread_limit.h"

#include <cstdint>
#include <utility>

namespace {

namespace core = ::foundation::core;
namespace eff = ::foundation::effects;
namespace fp = ::fixy::process;
namespace os = ::foundation::os;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

constexpr TestRunnerCtx kTest{eff::testing::test()};
[[nodiscard]] constexpr ::fixy::BgLoadCtx grant_starter() noexcept { return ::fixy::BgLoadCtx{eff::testing::bg()}; }

// The longest time of a case, and the longest wait inside of one.  A case that
// a hook stops is red then, and it does not stand.
constexpr fp::WaitLimit kLongestCase{60000};
constexpr std::uint32_t kMostWaits = 20000;

using Counter = core::Atomic<std::uint32_t>;

// The order of the runs of the hooks of each kind: each hook adds its digit
// to the number of its kind, so the first hook to run is the high digit.
constinit Counter prepare_order{0};
constinit Counter parent_order{0};
constinit Counter child_order{0};
// The epoch that the first child hook reads.
constinit core::Atomic<std::uint64_t> epoch_in_child_hook{0};

void add_digit(Counter& number, std::uint32_t digit) noexcept {
    number.store_release(number.load_acquire() * 10 + digit);
}

void add_one(Counter& counter) noexcept { static_cast<void>(counter.fetch_add_acq_rel(1)); }

void first_prepare() noexcept { add_digit(prepare_order, 1); }
void second_prepare() noexcept { add_digit(prepare_order, 2); }
void first_parent() noexcept { add_digit(parent_order, 1); }
void second_parent() noexcept { add_digit(parent_order, 2); }
void first_child() noexcept {
    epoch_in_child_hook.store_release(os::current_fork_epoch().raw());
    add_digit(child_order, 1);
}
void second_child() noexcept { add_digit(child_order, 2); }

void register_hooks(os::ForkHooks hooks) noexcept {
    os::register_fork_hooks(hooks).expect("the owner of the test takes a row");
}

void wait_for(Counter const& flag) noexcept {
    constexpr std::uint64_t kMillisecond = 1000000;
    auto const sleeper = ::fixy::time::mint_bounded_sleep<kMillisecond>(grant_starter());
    for (std::uint32_t waits = 0; flag.load_acquire() == 0; ++waits) {
        CRUCIBLE_TEST_ASSERT(kTest, waits < kMostWaits && "the other thread did not come");
        static_cast<void>(sleeper.sleep_for(kMillisecond));
    }
}

void fork_raises_the_epoch_of_the_child(TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, os::current_fork_epoch() == os::ForkEpoch{0});
    ::fixy::check::expect_dies(
        test, [] noexcept { core::fatal("the child has the epoch {}", os::current_fork_epoch().raw()); },
        "the child has the epoch 1");
    CRUCIBLE_TEST_ASSERT(test, os::current_fork_epoch() == os::ForkEpoch{0});
    pass(test, "  fork_raises_the_epoch_of_the_child: PASSED\n");
}

void arm_leaves_the_epoch(TestRunnerCtx const& test) {
    os::arm_fork_epoch().expect("the C library registers the handlers of the fork");
    os::arm_fork_epoch().expect("a second arm returns at once");
    CRUCIBLE_TEST_ASSERT(test, os::current_fork_epoch() == os::ForkEpoch{0});
    pass(test, "  arm_leaves_the_epoch: PASSED\n");
}

void hooks_run_in_their_order(TestRunnerCtx const& test) {
    register_hooks(os::ForkHooks{.prepare = &first_prepare, .parent = &first_parent, .child = &first_child});
    register_hooks(os::ForkHooks{.prepare = &second_prepare, .parent = &second_parent, .child = &second_child});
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

// Forks one time, runs body in the child, and gives true when the child came to the end of body.
template <class Body>
[[nodiscard]] bool is_clean_child(Body body) noexcept {
    fp::Child child = fp::spawn_child(kTest, std::move(body)).expect("the test starts a child");
    fp::ChildReport const report =
        fp::wait_within(std::move(child), kLongestCase).expect("the test waits for its child");
    bool const is_clean = report.is_exit_with(0);
    if (!is_clean) core::report(core::Sink::Err, "the child wrote:\n{}\n", report.output());
    return is_clean;
}

// ── Two forks at one time ──────────────────────────────────────────────

constinit Counter held_prepares{0};
constinit Counter held_parents{0};
constinit Counter held_children{0};
constinit Counter is_first_in_its_hook{0};
constinit Counter is_second_fork_over{0};

// The first fork stays in this hook until the second fork is over.
void hold_the_first_fork() noexcept {
    if (held_prepares.fetch_add_acq_rel(1) != 0) return;
    is_first_in_its_hook.store_release(1);
    wait_for(is_second_fork_over);
}

void fork_beside_a_fork_in_its_hook() noexcept {
    register_hooks(os::ForkHooks{.prepare = &hold_the_first_fork,
                                 .parent = [] noexcept { add_one(held_parents); },
                                 .child = [] noexcept { add_one(held_children); }});
    std::uint64_t const epoch = os::current_fork_epoch().raw();
    auto const fork_one_time = [epoch] noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, is_clean_child([epoch] noexcept {
                                 CRUCIBLE_TEST_ASSERT(kTest, os::current_fork_epoch().raw() == epoch + 1);
                                 CRUCIBLE_TEST_ASSERT(kTest, held_children.load_acquire() == 1);
                             }));
    };
    ::fixy::thread::run_joined_raw_probe(
        grant_starter(), kTest, "the two forks share the counts of the hooks on purpose",
        ::fixy::thread::ThreadOptions{}, [fork_one_time] noexcept { fork_one_time(); },
        [fork_one_time] noexcept {
            wait_for(is_first_in_its_hook);
            fork_one_time();
            is_second_fork_over.store_release(1);
        })
        .expect("the host starts the two threads of the case");
    CRUCIBLE_TEST_ASSERT(kTest, held_prepares.load_acquire() == 2 && held_parents.load_acquire() == 2);
    CRUCIBLE_TEST_ASSERT(kTest, held_children.load_acquire() == 0);
}

// ── A registration inside a fork ───────────────────────────────────────

constinit Counter late_prepares{0};
constinit Counter late_parents{0};
constinit Counter late_children{0};
constinit Counter plain_parents{0};
constinit Counter plain_children{0};
constinit Counter has_late_owners{0};

// Registers two owners inside the first fork: one with a prepare, and one with none.
void register_late_owners() noexcept {
    if (has_late_owners.exchange_acq_rel(1) != 0) return;
    register_hooks(os::ForkHooks{.prepare = [] noexcept { add_one(late_prepares); },
                                 .parent = [] noexcept { add_one(late_parents); },
                                 .child = [] noexcept { add_one(late_children); }});
    register_hooks(os::ForkHooks{.prepare = nullptr,
                                 .parent = [] noexcept { add_one(plain_parents); },
                                 .child = [] noexcept { add_one(plain_children); }});
}

void owner_registered_in_a_fork_waits_for_the_next() noexcept {
    register_hooks(os::ForkHooks{.prepare = &register_late_owners, .parent = nullptr, .child = nullptr});
    CRUCIBLE_TEST_ASSERT(kTest, is_clean_child([] noexcept {
                             CRUCIBLE_TEST_ASSERT(kTest, late_children.load_acquire() == 0);
                             CRUCIBLE_TEST_ASSERT(kTest, plain_children.load_acquire() == 1);
                         }));
    CRUCIBLE_TEST_ASSERT(kTest, late_prepares.load_acquire() == 0 && late_parents.load_acquire() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, plain_parents.load_acquire() == 1);
    CRUCIBLE_TEST_ASSERT(kTest, is_clean_child([] noexcept {
                             CRUCIBLE_TEST_ASSERT(kTest, late_children.load_acquire() == 1);
                             CRUCIBLE_TEST_ASSERT(kTest, plain_children.load_acquire() == 1);
                         }));
    CRUCIBLE_TEST_ASSERT(kTest, late_prepares.load_acquire() == 1 && late_parents.load_acquire() == 1);
    CRUCIBLE_TEST_ASSERT(kTest, plain_parents.load_acquire() == 2);
}

// ── A fork inside a fork ───────────────────────────────────────────────

constinit Counter outer_prepares{0};
constinit Counter outer_parents{0};
constinit Counter outer_children{0};
constinit Counter inner_forks{0};
constinit Counter forking_children{0};

// Forks inside the outer fork, as the prepare hook and as the parent hook of its row.  The later row is held
// at both times.  The row of the hook is not held: its prepare did not come to its end, or its parent hook
// runs.  So the inner child runs the child hook of the later row alone.
void fork_inside_the_hook() noexcept {
    add_one(inner_forks);
    std::uint64_t const epoch = os::current_fork_epoch().raw();
    CRUCIBLE_TEST_ASSERT(kTest, is_clean_child([epoch] noexcept {
                             CRUCIBLE_TEST_ASSERT(kTest, os::current_fork_epoch().raw() == epoch + 1);
                             CRUCIBLE_TEST_ASSERT(kTest, outer_children.load_acquire() == 1);
                             CRUCIBLE_TEST_ASSERT(kTest, forking_children.load_acquire() == 0);
                         }));
}

void fork_inside_a_hook_leaves_the_outer_fork_whole() noexcept {
    register_hooks(os::ForkHooks{.prepare = &fork_inside_the_hook,
                                 .parent = &fork_inside_the_hook,
                                 .child = [] noexcept { add_one(forking_children); }});
    register_hooks(os::ForkHooks{.prepare = [] noexcept { add_one(outer_prepares); },
                                 .parent = [] noexcept { add_one(outer_parents); },
                                 .child = [] noexcept { add_one(outer_children); }});
    std::uint64_t const epoch = os::current_fork_epoch().raw();
    CRUCIBLE_TEST_ASSERT(kTest, is_clean_child([epoch] noexcept {
                             CRUCIBLE_TEST_ASSERT(kTest, os::current_fork_epoch().raw() == epoch + 1);
                             CRUCIBLE_TEST_ASSERT(kTest, outer_children.load_acquire() == 1);
                             CRUCIBLE_TEST_ASSERT(kTest, forking_children.load_acquire() == 1);
                             CRUCIBLE_TEST_ASSERT(kTest, outer_parents.load_acquire() == 0);
                         }));
    CRUCIBLE_TEST_ASSERT(kTest, inner_forks.load_acquire() == 2);
    CRUCIBLE_TEST_ASSERT(kTest, outer_prepares.load_acquire() == 1 && outer_parents.load_acquire() == 1);
}

// ── A refused fork ─────────────────────────────────────────────────────

constinit Counter refused_prepares{0};
constinit Counter refused_parents{0};

// The second refusal shows that the first one left the thread outside of each fork.
void refused_fork_runs_the_parent_hooks() noexcept {
    register_hooks(os::ForkHooks{.prepare = [] noexcept { add_one(refused_prepares); },
                                 .parent = [] noexcept { add_one(refused_parents); },
                                 .child = nullptr});
    CRUCIBLE_TEST_ASSERT(kTest, ::test_thread_limit::limit_threads_to_one());
    for (std::uint32_t refusals = 1; refusals <= 2; ++refusals) {
        CRUCIBLE_TEST_ASSERT(kTest, fp::spawn_child(kTest, [] noexcept {}).is_err());
        CRUCIBLE_TEST_ASSERT(kTest, refused_prepares.load_acquire() == refusals);
        CRUCIBLE_TEST_ASSERT(kTest, refused_parents.load_acquire() == refusals);
    }
}

// ── Forks beside a lock of the base ────────────────────────────────────

void forks_take_turns_at_the_span_cache() noexcept {
    constexpr std::uint32_t kForks = 40;
    // The call links the cache, whose start step registered its hooks.
    constexpr auto spin = kTest.in_row<eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::Div>>();
    static_cast<void>(::foundation::alloc::released_span_counts(spin));
    std::uint64_t const epoch = os::current_fork_epoch().raw();
    auto const fork_many_times = [epoch] noexcept {
        for (std::uint32_t turn = 0; turn < kForks; ++turn) {
            CRUCIBLE_TEST_ASSERT(
                kTest, is_clean_child([epoch] noexcept {
                    CRUCIBLE_TEST_ASSERT(kTest, os::current_fork_epoch().raw() == epoch + 1);
                    constexpr auto child_spin =
                        kTest.in_row<eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::Div>>();
                    static_cast<void>(::foundation::alloc::released_span_counts(child_spin));
                }));
        }
    };
    ::fixy::thread::run_joined_raw_probe(
        grant_starter(), kTest, "the threads fork one process on purpose", ::fixy::thread::ThreadOptions{},
        [fork_many_times] noexcept { fork_many_times(); }, [fork_many_times] noexcept { fork_many_times(); },
        [fork_many_times] noexcept { fork_many_times(); }, [fork_many_times] noexcept { fork_many_times(); })
        .expect("the host starts the four threads of the case");
}

template <class Body>
void run_case(core::TextView name, Body body) noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, is_clean_child(std::move(body)));
    core::report(core::Sink::Out, "  {}: PASSED\n", name);
}

}  // namespace

int main() {
    fork_raises_the_epoch_of_the_child(kTest);
    arm_leaves_the_epoch(kTest);
    hooks_run_in_their_order(kTest);
    run_case("fork_beside_a_fork_in_its_hook", [] noexcept { fork_beside_a_fork_in_its_hook(); });
    run_case("owner_registered_in_a_fork_waits_for_the_next",
             [] noexcept { owner_registered_in_a_fork_waits_for_the_next(); });
    run_case("fork_inside_a_hook_leaves_the_outer_fork_whole",
             [] noexcept { fork_inside_a_hook_leaves_the_outer_fork_whole(); });
    run_case("refused_fork_runs_the_parent_hooks", [] noexcept { refused_fork_runs_the_parent_hooks(); });
    run_case("forks_take_turns_at_the_span_cache", [] noexcept { forks_take_turns_at_the_span_cache(); });
    pass(kTest, "test_os_fork: PASSED\n");
    return 0;
}
