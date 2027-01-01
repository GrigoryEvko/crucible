// Tests of the parked threads of fixy/os/ParkedThreads.h.  A call on an owner gives each body
// a thread of its own, and the next call gets the same threads.  Each body finds the state of
// a new thread, also behind a body that changed its thread or ended it.  A call with too few
// free seats, a call in a body and a call in a child of a fork end.  A thread with no call ends
// itself, and the end of the owner leaves no thread.  The tsan preset runs the same binary.

#include <fixy/os/ParkedThreads.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/CountLatch.h>
#include <fixy/concurrent/PermissionFork.h>
#include <fixy/os/Process.h>
#include <fixy/os/Sched.h>
#include <fixy/os/Signal.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/ThreadLocalRef.h>
#include <foundation/ThreadSlot.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/alloc/Root.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Errno.h>
#include <foundation/os/FpControl.h>
#include <foundation/os/SchedWords.h>
#include <foundation/permissions/Permission.h>
#include <foundation/permissions/PermissionFork.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "../bounded_wait.h"
#include "../door_keys.h"
#include "../threads_at_rest.h"

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[body-ends-its-thread]: a body ends its thread as foreign code can")
#include <pthread.h>

namespace {

[[noreturn]] void end_calling_thread() noexcept { ::pthread_exit(nullptr); }

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace parked_threads_test {

struct CellTag;

struct Left;
struct Right;
struct Whole {
    using permission_row = ::foundation::effects::Row<>;
    using permission_split = ::foundation::permissions::split_into<Left, Right>;
};
struct Left {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole;
};
struct Right {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole;
};

}  // namespace parked_threads_test

namespace {

namespace eff = ::foundation::effects;
namespace os = ::foundation::os;
using ::fixy::process::ThreadId;
using ::fixy::thread::mint_parked_threads;
using ::fixy::thread::ParkedThreads;
using ::fixy::thread::run_joined;
using ::fixy::thread::ThreadOptions;
using ::foundation::core::Atomic;

using WorkerCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
constexpr WorkerCtx kCtx{eff::testing::bg()};
// The wait for a latch also asks for the effects Block and Nondet.
using WaitingCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block, eff::Effect::Nondet>>;
constexpr WaitingCtx kWaitingCtx{eff::testing::bg()};
constexpr ::fixy::TestRunnerCtx kTestRunner{eff::testing::test()};

constexpr auto kGetAttr = crucible::test::door_key_v<crucible::test::DoorCall::sched_getattr>;
constexpr auto kSetAttr = crucible::test::door_key_v<crucible::test::DoorCall::sched_setattr>;
constexpr auto kReadAffinity = crucible::test::door_key_v<crucible::test::DoorCall::sched_getaffinity>;
constexpr auto kSetAffinity = crucible::test::door_key_v<crucible::test::DoorCall::sched_setaffinity>;

// The longest wait for a child of this test.
constexpr ::fixy::process::WaitLimit kChildLimit{30000};

[[nodiscard]] ThreadId own_id() noexcept { return ::fixy::process::current_thread(kTestRunner); }

// The threads of a call with two bodies that wait on each other.
struct TwoThreads {
    ThreadId first{};
    ThreadId second{};

    [[nodiscard]] friend bool operator==(TwoThreads const&, TwoThreads const&) noexcept = default;
};

// Two bodies that wait on each other, on threads of the source.  The call ends only when they
// run at the same time.
template <typename Source>
[[nodiscard]] TwoThreads run_two_that_wait(Source& source) noexcept {
    Atomic<bool> has_first_come{false};
    Atomic<bool> has_second_come{false};
    auto [first, second] = run_joined(
                               kCtx, source,
                               [&has_first_come, &has_second_come]() noexcept {
                                   has_first_come.store_release(true);
                                   while (!has_second_come.load_acquire())
                                       CRUCIBLE_SPIN_PAUSE;
                                   return own_id();
                               },
                               [&has_first_come, &has_second_come]() noexcept {
                                   has_second_come.store_release(true);
                                   while (!has_first_come.load_acquire())
                                       CRUCIBLE_SPIN_PAUSE;
                                   return own_id();
                               })
                               .expect("the owner gives each body a thread");
    CRUCIBLE_FATAL_INVARIANT(first != second && first != own_id() && second != own_id());
    return TwoThreads{first, second};
}

template <std::size_t Max>
[[nodiscard]] ThreadId id_of_one_body(ParkedThreads<Max>& threads) noexcept {
    auto [thread] =
        run_joined(kCtx, threads, []() noexcept { return own_id(); }).expect("the owner gives the body a thread");
    return thread;
}

// Each call after the first one runs on the threads of the first one.
void test_calls_keep_their_threads() {
    auto threads = mint_parked_threads<2>(kCtx, ThreadOptions{});
    TwoThreads const first = run_two_that_wait(threads);
    for (std::uint32_t round = 0; round < 200; ++round)
        CRUCIBLE_FATAL_INVARIANT(run_two_that_wait(threads) == first);
}

// Each of two threads holds the right to arrive at a latch, and it stores its thread at its
// index.
void run_with_two_rights(ParkedThreads<2>& threads, Atomic<ThreadId>& first, Atomic<ThreadId>& second) noexcept {
    namespace cc = ::fixy::concurrent;
    ::fixy::FixedArray<std::uint32_t, 1> const one_group{2U};
    static_cast<void>(cc::mint_count_latch<cc::DefaultSpin, 2>(
        kWaitingCtx, one_group.view(), [&threads, &first, &second](auto& latch, auto arrivals) noexcept {
            ::fixy::thread::run_beside_rights(
                kWaitingCtx, threads, std::move(arrivals),
                [&first, &second](::fixy::thread::BesideIndex index, auto arrival, auto const& own_ctx) noexcept {
                    (index.raw() == 0 ? first : second).store_release(own_id());
                    return std::move(arrival).arrive(own_ctx);
                },
                [&latch]() noexcept { latch.wait(kWaitingCtx); })
                .match([](::fixy::Unit) noexcept {},
                       [](auto /*refusal*/) noexcept { ::fixy::fatal("the owner gives each right a thread"); });
        }));
}

// Each door runs on the same threads, and gives the values that it gives with options.
void test_each_door_takes_an_owner() {
    using parked_threads_test::Left;
    using parked_threads_test::Right;
    using parked_threads_test::Whole;
    auto threads = mint_parked_threads<2>(kCtx, ThreadOptions{});
    TwoThreads const kept = run_two_that_wait(threads);

    auto [beside, continued] = ::fixy::thread::run_beside(
                                   kCtx, threads, []() noexcept { return own_id(); }, []() noexcept { return 7; })
                                   .expect("the owner gives the body a thread");
    CRUCIBLE_FATAL_INVARIANT(beside == kept.first && continued == 7);

    Atomic<ThreadId> first{ThreadId{}};
    Atomic<ThreadId> second{ThreadId{}};
    ::fixy::thread::run_beside_each(
        kCtx, threads, ::fixy::thread::BesideCount<2>::check(std::size_t{2}).expect("two threads"),
        [&first, &second](::fixy::thread::BesideIndex index) noexcept {
            (index.raw() == 0 ? first : second).store_release(own_id());
        },
        []() noexcept {})
        .expect("the owner gives each index a thread");
    CRUCIBLE_FATAL_INVARIANT(first.load_acquire() == kept.first && second.load_acquire() == kept.second);

    first.store_release(ThreadId{});
    second.store_release(ThreadId{});
    run_with_two_rights(threads, first, second);
    CRUCIBLE_FATAL_INVARIANT(first.load_acquire() == kept.first && second.load_acquire() == kept.second);

    auto forked = ::fixy::concurrent::mint_permission_fork<Left, Right>(
        kCtx, threads, ::foundation::permissions::mint_permission_root<Whole>(),
        [](auto const&, auto const&) noexcept { return own_id(); },
        [](auto const&, auto const&) noexcept { return own_id(); });
    auto [left, right, whole] = std::move(forked).expect("the owner gives each child a thread");
    CRUCIBLE_FATAL_INVARIANT(left == kept.first && right == kept.second);
    ::foundation::linear::drop(std::move(whole));
}

// The continuation of a call makes a second call.  The first call holds both seats, so the
// second one runs on new threads, and it ends.
void test_a_call_with_no_free_seat_runs_on_new_threads() {
    auto threads = mint_parked_threads<2>(kCtx, ThreadOptions{});
    TwoThreads const kept = run_two_that_wait(threads);
    Atomic<bool> has_inner_ended{false};
    auto [unit, inner] = ::fixy::thread::run_beside(
                             kCtx, threads,
                             [&has_inner_ended]() noexcept {
                                 while (!has_inner_ended.load_acquire())
                                     CRUCIBLE_SPIN_PAUSE;
                             },
                             [&threads, &has_inner_ended]() noexcept {
                                 TwoThreads const own = run_two_that_wait(threads);
                                 has_inner_ended.store_release(true);
                                 return own;
                             })
                             .expect("the owner gives the body a thread");
    static_cast<void>(unit);
    CRUCIBLE_FATAL_INVARIANT(inner.first != kept.first && inner.second != kept.first);
    CRUCIBLE_FATAL_INVARIANT(run_two_that_wait(threads) == kept);
}

// A body makes calls of its own: with an owner in its frame, and with options.
void test_a_body_makes_calls_of_its_own() {
    auto threads = mint_parked_threads<2>(kCtx, ThreadOptions{});
    auto const nested = [](auto const&) noexcept {
        auto own = mint_parked_threads<2>(kCtx, ThreadOptions{});
        TwoThreads const kept = run_two_that_wait(own);
        ThreadOptions const options{};
        static_cast<void>(run_two_that_wait(options));
        return run_two_that_wait(own) == kept;
    };
    // The starts of a body give its thread the CPUs of before back, so the thread stays.
    TwoThreads const kept = run_two_that_wait(threads);
    for (std::uint32_t round = 0; round < 8; ++round) {
        auto [left, right] = run_joined(kCtx, threads, auto{nested}, auto{nested}).expect("two bodies with calls");
        CRUCIBLE_FATAL_INVARIANT(left && right);
        CRUCIBLE_FATAL_INVARIANT(run_two_that_wait(threads) == kept);
    }
}

// What a body reads of the state that the base keeps for its thread.
struct BodyState {
    std::uint32_t cell = 0;
    std::uint32_t policy = 0;
    std::uint64_t cpus = 0;
    os::FpControlWord control = os::FpControlWord::at_process_start();
};

[[nodiscard]] BodyState read_state() noexcept {
    return BodyState{
        .cell = ::foundation::ThreadLocalRef<parked_threads_test::CellTag, std::uint32_t>{}.peek(),
        .policy = ::fixy::sched::read_sched_attributes(kCtx, kGetAttr).expect("a thread reads its policy").policy,
        .cpus = ::fixy::sched::read_affinity(kCtx, kReadAffinity).expect("a thread reads its CPUs").popcount(),
        .control = os::FpControlWord::read_control(),
    };
}

template <std::size_t Max>
[[nodiscard]] BodyState state_of_one_body(ParkedThreads<Max>& threads) noexcept {
    auto [state] =
        run_joined(kCtx, threads, []() noexcept { return read_state(); }).expect("the owner gives the body a thread");
    return state;
}

[[nodiscard]] bool have_same_state(BodyState const& left, BodyState const& right) noexcept {
    return left.cell == right.cell && left.policy == right.policy && left.cpus == right.cpus
        && left.control.has_same_control(right.control);
}

void set_batch_policy() noexcept {
    os::KernelSchedAttr attributes{};
    attributes.policy = ::fixy::wrapping_narrow<std::uint32_t>(os::kSchedBatch);
    ::fixy::sched::apply_sched_attributes(kCtx, kSetAttr, attributes)
        .expect("the kernel takes a policy that needs no right");
}

[[nodiscard]] ::fixy::sched::PriorAffinity pin_to_first_cpu() noexcept {
    ::fixy::AffinityMask const allowed =
        ::fixy::sched::read_affinity(kCtx, kReadAffinity).expect("a thread reads its CPUs");
    return ::fixy::sched::apply_affinity_to_cpu(kCtx, kReadAffinity, kSetAffinity,
                                                allowed.first().expect("a thread has a CPU"))
        .expect("the kernel pins the thread to one CPU");
}

// A cell that a body wrote is zero for the next body, on the same thread.
void test_a_body_finds_empty_cells() {
    auto threads = mint_parked_threads<1>(kCtx, ThreadOptions{});
    ThreadId const kept = id_of_one_body(threads);
    run_joined(kCtx, threads, []() noexcept {
        ::foundation::ThreadLocalRef<parked_threads_test::CellTag, std::uint32_t>{}.store(std::uint32_t{34});
    }).expect("the owner gives the body a thread");
    CRUCIBLE_FATAL_INVARIANT(state_of_one_body(threads).cell == 0);
    CRUCIBLE_FATAL_INVARIANT(id_of_one_body(threads) == kept);
}

// A body that changed the policy or the CPUs of its thread ends it, so the next body runs on
// a new thread with the state of the first one.
void test_a_changed_thread_serves_no_second_body() {
    auto threads = mint_parked_threads<1>(kCtx, ThreadOptions{});
    BodyState const fresh = state_of_one_body(threads);
    ThreadId const kept = id_of_one_body(threads);
    run_joined(kCtx, threads, []() noexcept { set_batch_policy(); }).expect("the owner gives the body a thread");
    CRUCIBLE_FATAL_INVARIANT(have_same_state(state_of_one_body(threads), fresh));
    ThreadId const second = id_of_one_body(threads);
    CRUCIBLE_FATAL_INVARIANT(second != kept);

    // A pin that goes back leaves the thread as it was, and a pin that stays ends it.
    run_joined(kCtx, threads, []() noexcept {
        pin_to_first_cpu().restore().expect("the kernel gives the thread its CPUs back");
    }).expect("the owner gives the body a thread");
    CRUCIBLE_FATAL_INVARIANT(have_same_state(state_of_one_body(threads), fresh));
    CRUCIBLE_FATAL_INVARIANT(id_of_one_body(threads) == second);
    run_joined(kCtx, threads, []() noexcept { pin_to_first_cpu().keep(); }).expect("the owner gives the body a thread");
    CRUCIBLE_FATAL_INVARIANT(have_same_state(state_of_one_body(threads), fresh));
    // A pin on the one CPU of a thread changes nothing.
    CRUCIBLE_FATAL_INVARIANT(fresh.cpus == 1 || id_of_one_body(threads) != second);
}

// A thread of the test takes a new policy between two calls.  A new thread would have it, so
// the parked ones end.
void test_a_changed_caller_gets_new_threads() {
    run_joined(kCtx, ThreadOptions{}, []() noexcept {
        auto threads = mint_parked_threads<1>(kCtx, ThreadOptions{});
        ThreadId const kept = id_of_one_body(threads);
        set_batch_policy();
        CRUCIBLE_FATAL_INVARIANT(state_of_one_body(threads).policy
                                 == ::fixy::wrapping_narrow<std::uint32_t>(os::kSchedBatch));
        ThreadId const second = id_of_one_body(threads);
        CRUCIBLE_FATAL_INVARIANT(second != kept);
        // A start of new threads takes the CPUs of the caller for a moment and gives them
        // back, so it changes nothing for the owner.
        ThreadOptions const options{};
        static_cast<void>(run_two_that_wait(options));
        CRUCIBLE_FATAL_INVARIANT(id_of_one_body(threads) == second);
    }).expect("the host starts a thread");
}

// The caller takes a new policy in a continuation, and a second call sees the change while the
// first one holds the seat.  The thread of that seat has the earlier policy, so the call after
// both gets a new one.
void test_a_caller_that_changes_in_a_call_gets_new_threads() {
    run_joined(kCtx, ThreadOptions{}, []() noexcept {
        auto threads = mint_parked_threads<1>(kCtx, ThreadOptions{});
        Atomic<bool> has_inner_ended{false};
        ::fixy::thread::run_beside(
            kCtx, threads,
            [&has_inner_ended]() noexcept {
                while (!has_inner_ended.load_acquire())
                    CRUCIBLE_SPIN_PAUSE;
            },
            [&threads, &has_inner_ended]() noexcept {
                set_batch_policy();
                static_cast<void>(id_of_one_body(threads));
                has_inner_ended.store_release(true);
            })
            .expect("the owner gives the body a thread");
        CRUCIBLE_FATAL_INVARIANT(state_of_one_body(threads).policy
                                 == ::fixy::wrapping_narrow<std::uint32_t>(os::kSchedBatch));
    }).expect("the host starts a thread");
}

constexpr ::foundation::core::FpMode kUpward{.rounding = ::foundation::core::RoundingMode::RP};

// A body computes in the mode of its caller, and the mode of one call does not stay.
void test_a_body_has_the_mode_of_its_caller() {
    auto threads = mint_parked_threads<1>(kCtx, ThreadOptions{});
    BodyState const before = state_of_one_body(threads);
    bool const has_mode = os::run_in_fp_mode<kUpward>(
        [](ParkedThreads<1>& own) noexcept {
            return state_of_one_body(own).control.has_same_control(os::FpControlWord::read_control());
        },
        threads);
    CRUCIBLE_FATAL_INVARIANT(has_mode && before.control.mode() != kUpward);
    CRUCIBLE_FATAL_INVARIANT(have_same_state(state_of_one_body(threads), before));
}

// The slot of a body is free when the call returns, as after the join of a new thread.
void test_a_join_returns_after_the_slot_of_the_body_is_free() {
    auto threads = mint_parked_threads<1>(kCtx, ThreadOptions{});
    for (std::uint32_t round = 0; round < 8; ++round) {
        auto [position] = run_joined(kCtx, threads, []() noexcept {
                              return ::foundation::current_thread_slot().index().raw();
                          }).expect("the owner gives the body a thread");
        auto const index = ::foundation::core::Index<::foundation::kMaxThreadSlots>::check(position).expect("a slot");
        CRUCIBLE_FATAL_INVARIANT(!::foundation::slot_generation_at(index).is_live());
    }
}

// A body takes a block, and its thread holds no heap when the call returns.
void test_a_parked_thread_holds_no_heap() {
    auto threads = mint_parked_threads<2>(kCtx, ThreadOptions{});
    ThreadId const kept = id_of_one_body(threads);
    std::uint32_t const before = ::foundation::alloc::alloc_root_.live_heaps();
    for (std::uint32_t round = 0; round < 8; ++round) {
        run_joined(kCtx, threads, [](auto const& ctx) noexcept {
            ::fixy::Box<std::uint64_t> const block =
                ::fixy::mint_box<std::uint64_t>(eff::extract_bare_from_ctx<eff::Effect::Alloc>(ctx), std::uint64_t{7});
            CRUCIBLE_FATAL_INVARIANT(*block == 7);
        }).expect("the owner gives the body a thread");
        CRUCIBLE_FATAL_INVARIANT(::foundation::alloc::alloc_root_.live_heaps() == before);
    }
    CRUCIBLE_FATAL_INVARIANT(id_of_one_body(threads) == kept);
}

// A body ends its thread itself.  The join returns, and the seat takes a new thread.
void test_a_body_that_ends_its_thread_ends_the_call() {
    auto threads = mint_parked_threads<2>(kCtx, ThreadOptions{});
    TwoThreads const kept = run_two_that_wait(threads);
    for (std::uint32_t round = 0; round < 4; ++round) {
        run_joined(
            kCtx, threads, []() noexcept { end_calling_thread(); }, []() noexcept {})
            .expect("the owner gives each body a thread");
        TwoThreads const after = run_two_that_wait(threads);
        CRUCIBLE_FATAL_INVARIANT(after.first != kept.first && after.second == kept.second);
    }
}

// Runs an empty body on each of the eight seats.
void run_eight(ParkedThreads<8>& threads) noexcept {
    ::fixy::thread::run_beside_each(
        kCtx, threads, ::fixy::thread::BesideCount<8>::check(std::size_t{8}).expect("eight threads"),
        [](::fixy::thread::BesideIndex) noexcept {}, []() noexcept {})
        .expect("the owner gives each index a thread");
}

// Threads with no call end themselves at the same time, and each one joins the one before it.
// The next call starts new ones.
void test_threads_with_no_call_end() {
    ::crucible::test::ThreadsAtRest const at_rest{};
    auto threads = mint_parked_threads<8>(kCtx, ThreadOptions{}, os::SleepMilliseconds::constant<1>());
    for (std::uint32_t round = 0; round < 16; ++round) {
        run_eight(threads);
        at_rest.wait_until_reached();
    }
}

// The end of an owner meets threads that end themselves and that join each other.
void test_an_owner_ends_beside_ending_threads() {
    ::crucible::test::ThreadsAtRest const at_rest{};
    for (std::uint32_t round = 0; round < 64; ++round) {
        auto threads = mint_parked_threads<8>(kCtx, ThreadOptions{}, os::SleepMilliseconds::constant<1>());
        run_eight(threads);
        for (std::uint32_t pause = 0; pause < round * 1024; ++pause)
            CRUCIBLE_SPIN_PAUSE;
    }
    at_rest.wait_until_reached();
}

// Calls beside threads that end themselves at the same time.  The time of the owner is the
// shortest one, and the caller waits for about as long before each call.
void test_calls_beside_ending_threads() {
    auto threads = mint_parked_threads<2>(kCtx, ThreadOptions{}, os::SleepMilliseconds::constant<1>());
    for (std::uint32_t round = 0; round < 400; ++round) {
        static_cast<void>(run_two_that_wait(threads));
        for (std::uint32_t pause = 0; pause < round * 64; ++pause)
            CRUCIBLE_SPIN_PAUSE;
    }
}

// The end of an owner leaves no thread, also right after a call and with no call at all.
void test_the_end_of_an_owner_ends_its_threads() {
    ::crucible::test::ThreadsAtRest const at_rest{};
    for (std::uint32_t round = 0; round < 16; ++round) {
        auto threads = mint_parked_threads<8>(kCtx, ThreadOptions{});
        if (round % 2 == 0) static_cast<void>(run_two_that_wait(threads));
    }
    at_rest.wait_until_reached();
}

// A refused option is the error of the call, and no body runs.
void test_a_refused_start_runs_no_body() {
    auto threads = mint_parked_threads<2>(kCtx, ThreadOptions{.guard_bytes = 0});
    Atomic<std::uint32_t> runs{0};
    auto const count = [&runs]() noexcept { static_cast<void>(runs.fetch_add_acq_rel(1)); };
    for (std::uint32_t round = 0; round < 3; ++round) {
        os::Errno const error =
            run_joined(kCtx, threads, auto{count}, auto{count}).err().expect("a stack with no guard is refused");
        CRUCIBLE_FATAL_INVARIANT(error == os::Errno::einval);
    }
    CRUCIBLE_FATAL_INVARIANT(runs.load_acquire() == 0);
}

// The report of a child that runs body.
template <class Body>
[[nodiscard]] ::fixy::process::ChildReport run_child(Body&& body) noexcept {
    return ::fixy::process::spawn_child(kTestRunner, static_cast<Body&&>(body))
        .and_then([](::fixy::process::Child child) noexcept {
            return ::fixy::process::wait_within(std::move(child), kChildLimit);
        })
        .expect("the child door starts and collects a child");
}

// ThreadSanitizer refuses the start of a thread in a child of a process with some threads.
#if defined(__SANITIZE_THREAD__)
constexpr bool kStartsThreadsInAChild = false;
#else
constexpr bool kStartsThreadsInAChild = true;
#endif

// A child of a fork has none of the threads.  Its calls run on new threads, and the end of its
// copy of the owner waits for nobody.  The parent goes on with its threads.
void test_a_child_of_a_fork_starts_new_threads() {
    auto threads = mint_parked_threads<2>(kCtx, ThreadOptions{});
    TwoThreads const kept = run_two_that_wait(threads);
    ::fixy::process::ChildReport const report = run_child([&threads]() noexcept {
        for (std::uint32_t round = 0; kStartsThreadsInAChild && round < 3; ++round)
            static_cast<void>(run_two_that_wait(threads));
        // The child ends right after it, so its copy of the owner ends one time.
        threads.~ParkedThreads();
        ::fixy::process::exit_now(kTestRunner, 0);
    });
    CRUCIBLE_FATAL_INVARIANT(!report.is_ended_at_limit() && report.is_exit_with(0));
    CRUCIBLE_FATAL_INVARIANT(run_two_that_wait(threads) == kept);
}

// The runtime of a sanitizer takes the signal of an overflow for a report of its own.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
constexpr bool kHasSanitizer = true;
#else
constexpr bool kHasSanitizer = false;
#endif

// The code of a child whose handler ran.
constexpr std::uint8_t kHandlerRan = 42;

void end_from_handler(int /*signal_number*/) noexcept { ::fixy::process::exit_now(kTestRunner, kHandlerRan); }

// Uses the stack of the calling thread up to its guard.  The process never gets to the limit,
// which prevents a warning about a recursion with no end.
constinit std::uint64_t volatile overflow_limit = ~std::uint64_t{0};
[[gnu::noinline]] std::uint64_t overflow_stack(std::uint64_t depth) noexcept {
    std::uint64_t volatile kept = depth;
    if (kept == overflow_limit) return 0;
    return overflow_stack(kept + 1) + kept;
}

// The second body of a parked thread overflows its stack.  The handler of the signal runs on
// the alternate stack of the thread, which the thread holds for its whole life.
void test_a_stack_overflow_reaches_the_handler() {
    if constexpr (kHasSanitizer) return;
    ::fixy::process::ChildReport const report = run_child([]() noexcept {
        ::fixy::signal::install_fatal_handlers(eff::Ctx<eff::Init, eff::Row<eff::Effect::Init>>{eff::testing::init()},
                                               &end_from_handler)
            .expect("the child installs its handlers");
        auto threads = mint_parked_threads<1>(kCtx, ThreadOptions{});
        static_cast<void>(id_of_one_body(threads));
        static_cast<void>(run_joined(kCtx, threads, []() noexcept { return overflow_stack(0); }));
        ::fixy::process::exit_now(kTestRunner, 1);
    });
    CRUCIBLE_FATAL_INVARIANT(!report.is_ended_at_limit() && report.is_exit_with(kHandlerRan));
}

}  // namespace

int main() {
    test_calls_keep_their_threads();
    test_each_door_takes_an_owner();
    test_a_call_with_no_free_seat_runs_on_new_threads();
    test_a_body_makes_calls_of_its_own();
    test_a_body_finds_empty_cells();
    test_a_changed_thread_serves_no_second_body();
    test_a_changed_caller_gets_new_threads();
    test_a_caller_that_changes_in_a_call_gets_new_threads();
    test_a_body_has_the_mode_of_its_caller();
    test_a_join_returns_after_the_slot_of_the_body_is_free();
    test_a_parked_thread_holds_no_heap();
    test_a_body_that_ends_its_thread_ends_the_call();
    test_threads_with_no_call_end();
    test_an_owner_ends_beside_ending_threads();
    test_calls_beside_ending_threads();
    test_the_end_of_an_owner_ends_its_threads();
    test_a_refused_start_runs_no_body();
    test_a_child_of_a_fork_starts_new_threads();
    test_a_stack_overflow_reaches_the_handler();
    return 0;
}
