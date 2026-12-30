// A fork in the middle of the body of a gate (the word of a gate of fixy/handle/Once.h).
//
//   - A thread of the parent runs the body of a Once while the process forks.  The child lacks that
//     thread, so its first call runs its own body, and its second call runs none.
//   - The same for a value of the whole process.  The child builds its own value over the bytes of
//     the build that stopped.
//   - The parent goes on with the body of its own thread, and no call of the child reaches it.
//   - A child of a gate whose body ended runs no body.
//
// A child that waits for the body of its parent never ends by itself.  The wait for each child has a
// limit, and a child that reaches it is red.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/handle/Once.h>
#include <fixy/os/OwnedThread.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

namespace {

namespace fp = ::fixy::process;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;
using CountCell = ::foundation::core::Atomic<std::uint32_t>;

// The longest time of a child, which has some calls to make.
constexpr fp::WaitLimit kChildLimit{30000};

// A value whose two words a build writes one after the other.
struct HostFacts {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
};

constexpr std::uint64_t kOfParent = 7;
constexpr std::uint64_t kOfChild = 11;

constinit ::fixy::handle::Once gate{};
constinit ::fixy::handle::ProcessLazy<HostFacts> facts{};

constinit CountCell bodies_open{0};
constinit CountCell is_end_due{0};
constinit CountCell bodies_run{0};

void wait_for(CountCell const& word, std::uint32_t count) noexcept {
    while (word.load_acquire() < count)
        CRUCIBLE_SPIN_PAUSE;
}

// The body of the parent: it stands still until the end is due.
void stand_in_the_body() noexcept {
    static_cast<void>(bodies_open.fetch_add_acq_rel(1));
    wait_for(is_end_due, 1);
    static_cast<void>(bodies_run.fetch_add_acq_rel(1));
}

[[nodiscard]] HostFacts build_slowly() noexcept {
    stand_in_the_body();
    return HostFacts{.first = kOfParent, .second = kOfParent};
}

[[nodiscard]] TestRunnerCtx context_of_test() noexcept { return TestRunnerCtx{::foundation::effects::testing::test()}; }

// Runs body in a child of a fork, which must end by itself with no error.
template <class Body>
void require_clean_child(TestRunnerCtx const& test, Body const& body) {
    fp::ChildReport const report =
        fp::wait_within(fp::spawn_child(test, body).expect("the test starts a child"), kChildLimit)
            .expect("the test waits for its child");
    bool const is_clean = !report.is_ended_at_limit() && report.is_exit_with(0);
    if (!is_clean) {
        ::foundation::core::report(::foundation::core::Sink::Err, "the child wrote:\n{}\n", report.output());
    }
    CRUCIBLE_TEST_ASSERT(test, is_clean);
}

void run_the_body_in_the_child() noexcept {
    TestRunnerCtx const child = context_of_test();
    CRUCIBLE_TEST_ASSERT(child, !gate.done() && bodies_run.load_acquire() == 0);
    std::uint32_t runs = 0;
    gate.call(child, [&runs] noexcept { ++runs; });
    CRUCIBLE_TEST_ASSERT(child, gate.done() && runs == 1);
    gate.call(child, [&runs] noexcept { ++runs; });
    CRUCIBLE_TEST_ASSERT(child, runs == 1);
}

void child_of_a_fork_in_a_body_runs_its_own(TestRunnerCtx const& test) {
    require_clean_child(test, run_the_body_in_the_child);
    CRUCIBLE_TEST_ASSERT(test, !gate.done());
    pass(test, "  child_of_a_fork_in_a_body_runs_its_own: PASSED\n");
}

void build_the_value_in_the_child() noexcept {
    TestRunnerCtx const child = context_of_test();
    CRUCIBLE_TEST_ASSERT(child, !facts.initialized());
    auto const built =
        facts.get_or_init(child, [] noexcept { return HostFacts{.first = kOfChild, .second = kOfChild}; });
    CRUCIBLE_TEST_ASSERT(child, built->first == kOfChild && built->second == kOfChild);
    CRUCIBLE_TEST_ASSERT(child, facts.initialized());
}

void child_of_a_fork_in_a_build_builds_its_own(TestRunnerCtx const& test) {
    require_clean_child(test, build_the_value_in_the_child);
    CRUCIBLE_TEST_ASSERT(test, !facts.initialized());
    pass(test, "  child_of_a_fork_in_a_build_builds_its_own: PASSED\n");
}

void find_the_value_in_the_child() noexcept {
    TestRunnerCtx const child = context_of_test();
    std::uint32_t runs = 0;
    gate.call(child, [&runs] noexcept { ++runs; });
    auto const built = facts.get_or_init(child, [&runs] noexcept {
        ++runs;
        return HostFacts{};
    });
    CRUCIBLE_TEST_ASSERT(child, runs == 0 && built->first == kOfParent && built->second == kOfParent);
}

void child_after_the_body_runs_none(TestRunnerCtx const& test) {
    require_clean_child(test, find_the_value_in_the_child);
    pass(test, "  child_after_the_body_runs_none: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test = context_of_test();
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto in_the_body = ::fixy::thread::mint_owned_thread(bg, ::fixy::thread::ThreadOptions{}, [] noexcept {
                           gate.call(context_of_test(), [] noexcept { stand_in_the_body(); });
                       }).expect("the host starts the thread of the gate");
    auto in_the_build =
        ::fixy::thread::mint_owned_thread(bg, ::fixy::thread::ThreadOptions{}, [] noexcept {
            static_cast<void>(facts.get_or_init(context_of_test(), [] noexcept { return build_slowly(); }));
        }).expect("the host starts the thread of the build");
    wait_for(bodies_open, 2);
    child_of_a_fork_in_a_body_runs_its_own(test);
    child_of_a_fork_in_a_build_builds_its_own(test);
    is_end_due.store_release(1);
    std::move(in_the_body).join();
    std::move(in_the_build).join();
    CRUCIBLE_TEST_ASSERT(test, bodies_run.load_acquire() == 2 && gate.done());
    child_after_the_body_runs_none(test);
    pass(test, "test_handle_once_fork: PASSED\n");
    return 0;
}
