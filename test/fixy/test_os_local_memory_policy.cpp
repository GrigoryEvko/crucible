// The memory policy MPOL_LOCAL for a part of the life of a thread (fixy/os/LocalMemoryPolicy.h).
//
//   - A join gives the thread MPOL_LOCAL, and the end gives the default policy back.
//   - Two users end in any order, and only the last end gives the default policy back.  The other end makes no call.
//   - A hand-over moves the use of one user to another one, and it makes no call.
//   - A policy of the program stays: one of before the join, and one that comes while a user lives.
//   - An end on another thread changes no policy.
//   - A refused read and a refused change are an answer, and the policy stays.  A policy that the read cannot name is a
//     policy of the program.
//   - A host with one memory node takes no call.
//   - The child of a fork has the default policy.  A use of its own does not end with the end of a user of the parent.
//
// Each case runs on a thread of its own, because a policy and a filter belong to their thread.  The test gives the door
// the count of the nodes, so it runs on each host.

#include <fixy/os/LocalMemoryPolicy.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/NumaPlacement.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

#include <cstdint>
#include <utility>

#include "../filtered_call.h"
#include "../memory_policy_probe.h"

namespace {

namespace filter = ::crucible::test;
namespace fp = ::fixy::process;
using ::crucible::test::has_memory_policy;
using ::crucible::test::prefer_first_node;
using ::fixy::numa::ThreadPolicyKind;
using ::fixy::thread::hand_over_local_memory_policy;
using ::fixy::thread::leave_local_memory_policy;
using ::fixy::thread::memory_policy_of;
using ::fixy::thread::MemoryNodeCount;
using ::fixy::thread::MemoryPolicyAnswer;
using ::fixy::thread::MemoryPolicyUser;
using ::foundation::os::Errno;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
[[nodiscard]] constexpr ::fixy::InitLoadCtx grant_init() noexcept {
    return ::fixy::InitLoadCtx{::foundation::effects::testing::init()};
}
[[nodiscard]] constexpr ::fixy::BgLoadCtx grant_bg() noexcept {
    return ::fixy::BgLoadCtx{::foundation::effects::testing::bg()};
}
constexpr fp::WaitLimit kChildLimit{30000};

[[nodiscard]] MemoryPolicyUser user_of(std::size_t number) noexcept {
    return MemoryPolicyUser::check(number).expect("the test numbers its users below the bound");
}

// A join on a host with two memory nodes.
[[nodiscard]] MemoryPolicyAnswer join(MemoryPolicyUser user) noexcept {
    return ::fixy::thread::join_local_memory_policy(grant_init(), MemoryNodeCount{2U}, user);
}

// Runs the body on a new thread, which has the default policy of the main thread.
template <class Body>
void run_on_a_thread(Body body) {
    ::fixy::thread::run_joined(grant_bg(), ::fixy::thread::ThreadOptions{}, std::move(body))
        .expect("the host starts the thread of the case");
}

void a_use_ends_with_the_default_policy() {
    run_on_a_thread([]() noexcept {
        MemoryPolicyUser const user = user_of(0);
        CRUCIBLE_FATAL_INVARIANT(memory_policy_of(user) == MemoryPolicyAnswer::not_joined);
        CRUCIBLE_FATAL_INVARIANT(join(user) == MemoryPolicyAnswer::local);
        CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::local));
        CRUCIBLE_FATAL_INVARIANT(memory_policy_of(user) == MemoryPolicyAnswer::local);
        leave_local_memory_policy(user);
        CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::first_touch));
        CRUCIBLE_FATAL_INVARIANT(memory_policy_of(user) == MemoryPolicyAnswer::not_joined);
        // The door works again after its end.
        CRUCIBLE_FATAL_INVARIANT(join(user) == MemoryPolicyAnswer::local);
        leave_local_memory_policy(user);
        CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::first_touch));
    });
}

void the_last_user_ends_the_policy() {
    run_on_a_thread([]() noexcept {
        MemoryPolicyUser const first = user_of(0);
        MemoryPolicyUser const second = user_of(63);
        CRUCIBLE_FATAL_INVARIANT(join(first) == MemoryPolicyAnswer::local);
        CRUCIBLE_FATAL_INVARIANT(join(second) == MemoryPolicyAnswer::local);
        leave_local_memory_policy(first);
        CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::local));
        CRUCIBLE_FATAL_INVARIANT(memory_policy_of(first) == MemoryPolicyAnswer::not_joined);
        CRUCIBLE_FATAL_INVARIANT(memory_policy_of(second) == MemoryPolicyAnswer::local);
        // A second end of a user that left does not count for the other one.
        leave_local_memory_policy(first);
        CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::local));
        leave_local_memory_policy(second);
        CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::first_touch));
    });
}

void a_hand_over_moves_the_use() {
    run_on_a_thread([]() noexcept {
        MemoryPolicyUser const first = user_of(64);
        MemoryPolicyUser const second = user_of(9);
        CRUCIBLE_FATAL_INVARIANT(join(first) == MemoryPolicyAnswer::local);
        hand_over_local_memory_policy(first, second);
        CRUCIBLE_FATAL_INVARIANT(memory_policy_of(first) == MemoryPolicyAnswer::not_joined);
        CRUCIBLE_FATAL_INVARIANT(memory_policy_of(second) == MemoryPolicyAnswer::local);
        // The first user has no use any more, so its end and a second hand-over change nothing.
        leave_local_memory_policy(first);
        hand_over_local_memory_policy(first, user_of(10));
        CRUCIBLE_FATAL_INVARIANT(memory_policy_of(user_of(10)) == MemoryPolicyAnswer::not_joined);
        CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::local));
        leave_local_memory_policy(second);
        CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::first_touch));
    });
}

void a_policy_of_the_program_stays() {
    run_on_a_thread([]() noexcept {
        MemoryPolicyUser const user = user_of(1);
        CRUCIBLE_FATAL_INVARIANT(prefer_first_node());
        CRUCIBLE_FATAL_INVARIANT(join(user) == MemoryPolicyAnswer::own_policy);
        CRUCIBLE_FATAL_INVARIANT(memory_policy_of(user) == MemoryPolicyAnswer::own_policy);
        CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::preferred));
        leave_local_memory_policy(user);
        CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::preferred));
    });
    run_on_a_thread([]() noexcept {
        MemoryPolicyUser const first = user_of(1);
        MemoryPolicyUser const second = user_of(2);
        CRUCIBLE_FATAL_INVARIANT(join(first) == MemoryPolicyAnswer::local);
        CRUCIBLE_FATAL_INVARIANT(prefer_first_node());
        CRUCIBLE_FATAL_INVARIANT(join(second) == MemoryPolicyAnswer::own_policy);
        CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::preferred));
        leave_local_memory_policy(first);
        leave_local_memory_policy(second);
        CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::preferred));
    });
}

void an_end_on_another_thread_changes_nothing() {
    run_on_a_thread([](auto const& ctx) noexcept {
        MemoryPolicyUser const user = user_of(3);
        CRUCIBLE_FATAL_INVARIANT(join(user) == MemoryPolicyAnswer::local);
        ::fixy::thread::run_joined(ctx, ::fixy::thread::ThreadOptions{}, [user]() noexcept {
            // The kernel gives a new thread the policy of its starter, and the door knows no user on it.
            CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::local));
            CRUCIBLE_FATAL_INVARIANT(memory_policy_of(user) == MemoryPolicyAnswer::not_joined);
            leave_local_memory_policy(user);
            CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::local));
        }).expect("the host starts the other thread");
        CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::local));
        CRUCIBLE_FATAL_INVARIANT(memory_policy_of(user) == MemoryPolicyAnswer::local);
        leave_local_memory_policy(user);
        CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::first_touch));
    });
}

// Each later call of the thread gets the error.  False when the host refuses the filter.
[[nodiscard]] bool answer_with(filter::FilteredSyscall call, Errno error) noexcept {
    return filter::filter_call({.call = call, .mask = 0, .error = ::fixy::some(error)});
}

void a_refusal_is_an_answer() {
    using filter::FilteredSyscall;
    // The preset filter of Docker gives eperm for the calls of a memory policy.
    run_on_a_thread([]() noexcept {
        if (!answer_with(FilteredSyscall::set_mempolicy, Errno::eperm)) return;
        MemoryPolicyUser const user = user_of(4);
        CRUCIBLE_FATAL_INVARIANT(join(user) == MemoryPolicyAnswer::refused);
        CRUCIBLE_FATAL_INVARIANT(memory_policy_of(user) == MemoryPolicyAnswer::refused);
        CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::first_touch));
        leave_local_memory_policy(user);
    });
    run_on_a_thread([]() noexcept {
        // A refused read ends the join before a change.
        if (!filter::end_process_at({.call = FilteredSyscall::set_mempolicy, .mask = 0})) return;
        if (!answer_with(FilteredSyscall::get_mempolicy, Errno::eperm)) return;
        MemoryPolicyUser const user = user_of(4);
        CRUCIBLE_FATAL_INVARIANT(join(user) == MemoryPolicyAnswer::refused);
        leave_local_memory_policy(user);
    });
    run_on_a_thread([]() noexcept {
        // The error of the read for a policy with no name in it.
        if (!filter::end_process_at({.call = FilteredSyscall::set_mempolicy, .mask = 0})) return;
        if (!answer_with(FilteredSyscall::get_mempolicy, Errno::eopnotsupp)) return;
        CRUCIBLE_FATAL_INVARIANT(join(user_of(4)) == MemoryPolicyAnswer::own_policy);
    });
}

// Each system call of a policy ends the process from here on.  False when the host refuses the filter.
[[nodiscard]] bool forbid_policy_calls() noexcept {
    return filter::end_process_at({.call = filter::FilteredSyscall::get_mempolicy, .mask = 0})
        && filter::end_process_at({.call = filter::FilteredSyscall::set_mempolicy, .mask = 0});
}

void no_call_without_a_need() {
    run_on_a_thread([]() noexcept {
        if (!forbid_policy_calls()) return;
        MemoryPolicyUser const user = user_of(5);
        CRUCIBLE_FATAL_INVARIANT(::fixy::thread::join_local_memory_policy(grant_init(), MemoryNodeCount{1U}, user)
                                 == MemoryPolicyAnswer::one_node);
        CRUCIBLE_FATAL_INVARIANT(memory_policy_of(user) == MemoryPolicyAnswer::one_node);
        leave_local_memory_policy(user);
    });
    run_on_a_thread([]() noexcept {
        MemoryPolicyUser const first = user_of(5);
        MemoryPolicyUser const second = user_of(6);
        CRUCIBLE_FATAL_INVARIANT(join(first) == MemoryPolicyAnswer::local);
        CRUCIBLE_FATAL_INVARIANT(join(second) == MemoryPolicyAnswer::local);
        if (!forbid_policy_calls()) return;
        leave_local_memory_policy(first);
        hand_over_local_memory_policy(second, first);
        CRUCIBLE_FATAL_INVARIANT(memory_policy_of(first) == MemoryPolicyAnswer::local);
    });
}

void the_child_of_a_fork_has_the_default_policy() {
    MemoryPolicyUser const of_parent = user_of(7);
    CRUCIBLE_TEST_ASSERT(kTest, join(of_parent) == MemoryPolicyAnswer::local);
    auto const body = [of_parent]() noexcept {
        MemoryPolicyUser const of_child = user_of(8);
        CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::first_touch));
        CRUCIBLE_FATAL_INVARIANT(memory_policy_of(of_parent) == MemoryPolicyAnswer::not_joined);
        CRUCIBLE_FATAL_INVARIANT(join(of_child) == MemoryPolicyAnswer::local);
        leave_local_memory_policy(of_parent);
        CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::local));
        leave_local_memory_policy(of_child);
        CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::first_touch));
    };
    fp::ChildReport const report =
        fp::wait_within(fp::spawn_child(kTest, body).expect("the test starts a child"), kChildLimit)
            .expect("the test waits for its child");
    CRUCIBLE_TEST_ASSERT(kTest, !report.is_ended_at_limit() && report.is_exit_with(0));
    CRUCIBLE_TEST_ASSERT(kTest, has_memory_policy(ThreadPolicyKind::local));
    leave_local_memory_policy(of_parent);
    CRUCIBLE_TEST_ASSERT(kTest, has_memory_policy(ThreadPolicyKind::first_touch));
}

}  // namespace

int main() {
    // A run under numactl, in a container that refuses the calls or under qemu has no default policy to test.
    if (!has_memory_policy(ThreadPolicyKind::first_touch)) {
        ::fixy::check::pass(kTest,
                            "test_os_local_memory_policy: [skipped] the thread has no readable default policy\n");
        return 0;
    }
    a_use_ends_with_the_default_policy();
    the_last_user_ends_the_policy();
    a_hand_over_moves_the_use();
    a_policy_of_the_program_stays();
    an_end_on_another_thread_changes_nothing();
    a_refusal_is_an_answer();
    no_call_without_a_need();
    the_child_of_a_fork_has_the_default_policy();
    ::fixy::check::pass(kTest, "test_os_local_memory_policy: PASSED\n");
    return 0;
}
