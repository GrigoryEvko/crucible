// Edges of the parked threads of fixy/os/ParkedThreads.h, each beside the same call with new
// threads.  A body does what foreign code can do, and both forms of the call must give the same
// answer.  The argument of the program names one case, and with no argument each case runs.
//
//   body-fork           a body forks, and the child returns from the body
//   owner-fork          the caller forks, and the child calls on its copy of the owner and ends it
//   continuation-fork   a continuation or the start call of a pipeline forks, and the child exits
//                       there or returns from it
//   policy-answer       a body reads the answer of a join of the memory policy that an earlier
//                       body made
//   late-refusal        the start of a later seat fails, and the next call runs
//   foreign-tail        a destructor of a thread key of foreign code runs behind pthread_exit
//   float-flags         a body reads the exception flags that an earlier body raised
//   float-control       a body leaves another control in the floating-point register
//   float-third-control the same, for a caller whose control is not the one of the thread
//   mix                 random calls, bodies and pauses beside threads that end themselves
//   mix-returns         the same with no body that ends its thread
//   mix-new             the same on new threads

#include <fixy/os/ParkedThreads.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/Pipeline.h>
#include <fixy/os/Args.h>
#include <fixy/os/LocalMemoryPolicy.h>
#include <fixy/os/Process.h>
#include <fixy/os/Sched.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/ThreadLocalRef.h>
#include <foundation/ThreadSlot.h>
#include <foundation/alloc/Root.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/FpControl.h>
#include <foundation/os/SchedWords.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "../door_keys.h"
#include "../threads_at_rest.h"
#include "foreign_fp_write.h"

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[foreign-acts-in-a-body]: a body forks, ends its thread, raises float flags and takes a thread key as foreign code can")
#include <fenv.h>
#include <pthread.h>
#include <signal.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

namespace {

[[noreturn]] void end_calling_thread() noexcept { ::pthread_exit(nullptr); }

// The id of the child in the parent, and 0 in the child.
[[nodiscard]] std::int32_t fork_process() noexcept { return ::fork(); }

void rest_ten_milliseconds() noexcept {
    ::timespec const time{.tv_sec = 0, .tv_nsec = 10000000};
    static_cast<void>(::nanosleep(&time, nullptr));
}

// The exit word of the child, or -1 for a child that still runs after 30 seconds.  Such a child
// gets SIGKILL from this process, its parent.
[[nodiscard]] int end_of_child(std::int32_t child) noexcept {
    int status = 0;
    for (int turn = 0; turn < 3000; ++turn) {
        if (::waitpid(child, &status, WNOHANG) == child) return status;
        rest_ten_milliseconds();
    }
    static_cast<void>(::kill(child, SIGKILL));
    static_cast<void>(::waitpid(child, &status, 0));
    return -1;
}

constinit ::foundation::core::Atomic<bool> has_tail_ended{false};

// Takes a block and a slot of the base, and gives the block back.
void use_the_base() noexcept;

void end_the_tail(void* /*value*/) noexcept {
    rest_ten_milliseconds();
    use_the_base();
    has_tail_ended.store_release(true);
}

// Each thread that calls it runs end_the_tail at its end.
void take_a_tail() noexcept {
    static ::pthread_key_t const key = []() noexcept {
        ::pthread_key_t made{};
        static_cast<void>(::pthread_key_create(&made, &end_the_tail));
        return made;
    }();
    static_cast<void>(::pthread_setspecific(key, &has_tail_ended));
}

// Raises the flag of an inexact result, in the form of double and in the form of long double.
// The second one has a status word of its own on x86_64.
void round_two_quotients() noexcept {
    double volatile three = 3.0;
    double volatile const quotient = 1.0 / three;
    static_cast<void>(quotient);
    long double volatile long_three = 3.0L;
    long double volatile const long_quotient = 1.0L / long_three;
    static_cast<void>(long_quotient);
}

// True when the C library finds an exception flag on the calling thread.
[[nodiscard]] bool has_exception_flag() noexcept { return ::fetestexcept(FE_ALL_EXCEPT) != 0; }

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace parked_edges_test {

struct CellTag;

}  // namespace parked_edges_test

namespace {

namespace eff = ::foundation::effects;
namespace fp = ::fixy::process;
namespace os = ::foundation::os;
using ::fixy::thread::mint_parked_threads;
using ::fixy::thread::ParkedThreads;
using ::fixy::thread::run_joined;
using ::fixy::thread::ThreadOptions;
using ::foundation::core::Atomic;

using WorkerCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
[[nodiscard]] constexpr WorkerCtx grant_worker() noexcept { return WorkerCtx{eff::testing::bg()}; }
constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
[[nodiscard]] constexpr ::fixy::InitLoadCtx grant_init() noexcept { return ::fixy::InitLoadCtx{eff::testing::init()}; }
constexpr fp::WaitLimit kChildLimit{60000};
// A loaded host can stop a program for more than kKeptIdle.  So an owner whose thread a case
// compares between two calls keeps it for ten minutes.
constexpr os::SleepMilliseconds kLongKeep = os::SleepMilliseconds::constant<600000>();

constexpr auto kGetAttr = crucible::test::door_key_v<crucible::test::DoorCall::sched_getattr>;
constexpr auto kSetAttr = crucible::test::door_key_v<crucible::test::DoorCall::sched_setattr>;

void use_the_base() noexcept {
    ::fixy::Box<std::uint64_t> const block = ::fixy::mint_box<std::uint64_t>(
        eff::extract_bare_from_ctx<eff::Effect::Alloc>(grant_worker()), std::uint64_t{7});
    CRUCIBLE_FATAL_INVARIANT(*block == 7);
    static_cast<void>(::foundation::current_thread_slot());
}

// Runs the case with new threads, and then with an owner of one thread, so the bodies of two
// calls run on that one thread.
template <class Case>
void run_with_both(Case const& one) noexcept {
    ThreadOptions const options{};
    one(options);
    auto threads = mint_parked_threads<1>(grant_worker(), ThreadOptions{}, kLongKeep);
    one(threads);
}

// The runtime of ThreadSanitizer ends the last thread of such a child with an error of its own,
// also on a new thread.
#if defined(__SANITIZE_THREAD__)
constexpr bool kKeepsTheEnd = false;
#else
constexpr bool kKeepsTheEnd = true;
#endif

// The child of a fork in a body returns from the body, and then it ends with the code 0, as the
// last thread of a process does.
void test_body_fork() noexcept {
    run_with_both([](auto& source) noexcept {
        Atomic<std::int32_t> child{0};
        run_joined(grant_worker(), source, [&child]() noexcept {
            std::int32_t const made = fork_process();
            if (made != 0) child.store_release(made);
        }).expect("the source gives the body a thread");
        int const end = end_of_child(child.load_acquire());
        CRUCIBLE_FATAL_INVARIANT(kKeepsTheEnd ? end == 0 : end != -1);
        // The thread of the parent goes on.
        run_joined(grant_worker(), source, []() noexcept {}).expect("the source gives the body a thread");
    });
}

// Forks beside an owner that keeps one thread, and gives the id of the child, or 0 in the child.
// The child has no thread of the owner.  Its calls run on new threads, and the end of its copy of
// the owner waits for nobody.  The parent goes on with its thread.  ThreadSanitizer refuses the
// start of a thread in such a child.
[[nodiscard]] std::int32_t fork_beside_an_owner() noexcept {
    auto threads = mint_parked_threads<1>(grant_worker(), ThreadOptions{}, kLongKeep);
    auto const run_one = [&threads]() noexcept {
        auto [thread] = run_joined(grant_worker(), threads, []() noexcept {
                            return fp::current_thread(kTest);
                        }).expect("the owner gives the body a thread");
        return thread;
    };
    auto const kept = run_one();
    std::int32_t const child = fork_process();
    if (child != 0) {
        CRUCIBLE_FATAL_INVARIANT(run_one() == kept);
        return child;
    }
    for (std::uint32_t round = 0; kKeepsTheEnd && round < 3; ++round)
        CRUCIBLE_FATAL_INVARIANT(run_one() != kept);
    return child;
}

void test_owner_fork() noexcept {
    std::int32_t const child = fork_beside_an_owner();
    if (child == 0) fp::exit_now(kTest, 0);
    int const end = end_of_child(child);
    CRUCIBLE_FATAL_INVARIANT(kKeepsTheEnd ? end == 0 : end != -1);
}

// What the child of a fork in a continuation does there.
enum class ChildAct : std::uint8_t {
    exits,
    returns,
};

// The child and the parent of a fork in a continuation.  The bodies of the call run until the
// parent lets them end, so the child comes from a process whose threads run.
struct ForkedContinuation {
    Atomic<std::int32_t> child{0};
    Atomic<bool> can_end{false};

    void wait_for_the_end() const noexcept {
        while (!can_end.load_acquire())
            CRUCIBLE_SPIN_PAUSE;
    }

    void fork_here(ChildAct act) noexcept {
        std::int32_t const made = fork_process();
        if (made == 0) {
            if (act == ChildAct::exits) fp::exit_now(kTest, 7);
            return;
        }
        child.store_release(made);
        can_end.store_release(true);
    }

    // A child that exits keeps its code, and a child that returns ends by the abort signal.
    // The word of a wait holds the code in its second byte, and the signal in its low 7 bits.
    void expect_end(ChildAct act) const noexcept {
        int const end = end_of_child(child.load_acquire());
        bool const is_right = act == ChildAct::exits ? end == (7 << 8) : (end & 0x7F) == int{os::kAbortSignal};
        CRUCIBLE_FATAL_INVARIANT(kKeepsTheEnd ? is_right : end != -1);
    }
};

// Forks in the continuation of a call of each form.  The second continuation gives a value.
template <class Source>
void fork_in_continuations(Source& source, ChildAct act) noexcept {
    ForkedContinuation one{};
    ::fixy::thread::run_beside(
        grant_worker(), source, [&one]() noexcept { one.wait_for_the_end(); },
        [&one, act]() noexcept { one.fork_here(act); })
        .expect("the source gives the body a thread");
    one.expect_end(act);

    ForkedContinuation each{};
    std::uint32_t const value =
        ::fixy::thread::run_beside_each(
            grant_worker(), source, ::fixy::thread::BesideCount<1>::check(std::size_t{1}).expect("one thread"),
            [&each](::fixy::thread::BesideIndex) noexcept { each.wait_for_the_end(); },
            [&each, act]() noexcept {
                each.fork_here(act);
                return std::uint32_t{5};
            })
            .expect("the source gives the body a thread");
    CRUCIBLE_FATAL_INVARIANT(value == 5);
    each.expect_end(act);
}

// A call with no thread has no join, so the child of a fork in its continuation goes on behind
// the call, and there it exits.
template <class Source>
void fork_beside_no_thread(Source& source) noexcept {
    ForkedContinuation none{};
    ::fixy::thread::run_beside_each(
        grant_worker(), source, ::fixy::thread::BesideCount<1>::check(std::size_t{0}).expect("no thread"),
        [](::fixy::thread::BesideIndex) noexcept {}, [&none]() noexcept { none.fork_here(ChildAct::returns); })
        .expect("the source starts no thread");
    if (none.child.load_acquire() == 0) fp::exit_now(kTest, 7);
    none.expect_end(ChildAct::exits);
}

// Two stages that do nothing.  Their working set is past each private cache, so the pipeline
// starts a thread for each of them.
struct ForkStageLink {};
struct ForkStageEnd {
    using channel_type = ForkStageLink;
    static constexpr std::size_t per_call_working_set = std::size_t{64} << 20;
    static constexpr std::size_t channel_capacity = 0;
};
struct ForkStageInput : ForkStageEnd {
    [[nodiscard]] ::fixy::Option<int> try_pop() noexcept { return ::fixy::Option<int>::some(1); }
};
struct ForkStageOutput : ForkStageEnd {
    [[nodiscard]] bool try_push(int const&) noexcept { return true; }
};
void run_empty_stage(ForkStageInput&&, ForkStageOutput&&) noexcept {}

// Forks in the start call of a pipeline.  A pipeline that runs on its caller starts no thread,
// so a child that returns there goes on, and behind the run it exits.
void fork_in_a_start_call(ChildAct act) noexcept {
    namespace cc = ::fixy::concurrent;
    ::fixy::BgDrainCtx const bg{eff::testing::bg()};
    auto const stage = [&bg]() noexcept {
        return cc::mint_stage<&run_empty_stage>(bg, ForkStageInput{}, ForkStageOutput{});
    };
    auto pipeline = cc::mint_pipeline(bg, stage(), stage());
    bool const has_threads = !pipeline.will_run_inline();
    ForkedContinuation one{};
    std::move(pipeline)
        .run_avoiding(bg, ::fixy::AffinityMask{}, {}, [&one, act]() noexcept { one.fork_here(act); })
        .expect("the test starts the threads of the stages");
    if (one.child.load_acquire() == 0) fp::exit_now(kTest, 7);
    one.expect_end(has_threads ? act : ChildAct::exits);
}

// The child of a fork in a continuation has no thread of the call.  A child that exits there
// does so, and a child that returns ends with the reason.  The parent goes on in both cases.
// All of it runs in a child of the test, which writes no core dump, as its own children.
void test_continuation_fork() noexcept {
    fp::ChildReport const report =
        fp::spawn_child(kTest, []() noexcept {
            run_with_both([](auto& source) noexcept {
                fork_in_continuations(source, ChildAct::exits);
                fork_in_continuations(source, ChildAct::returns);
                fork_beside_no_thread(source);
            });
            fork_in_a_start_call(ChildAct::exits);
            fork_in_a_start_call(ChildAct::returns);
            fp::exit_now(kTest, 0);
        }).and_then([](fp::Child child) noexcept {
              return fp::wait_within(std::move(child), kChildLimit);
          }).expect("the child door starts and collects a child");
    bool const has_reason =
        ::fixy::find(report.output(), ::fixy::TextView{"a child of a fork came to the join"}).is_some();
    if (!report.is_exit_with(0)) ::fixy::report(::fixy::Sink::Err, "{}\n", report.output());
    CRUCIBLE_FATAL_INVARIANT(report.is_exit_with(0) && has_reason);
}

// A join of the policy on a host with one node gives an answer, which the thread keeps.
void test_policy_answer() noexcept {
    run_with_both([](auto& source) noexcept {
        run_joined(grant_worker(), source, []() noexcept {
            CRUCIBLE_FATAL_INVARIANT(::fixy::thread::join_local_memory_policy(
                                         grant_init(), ::fixy::thread::MemoryNodeCount{1U},
                                         ::fixy::thread::MemoryPolicyUser::check(std::size_t{3}).expect("a user"))
                                     == ::fixy::thread::MemoryPolicyAnswer::one_node);
        }).expect("the source gives the body a thread");
        auto [answer] =
            run_joined(grant_worker(), source, []() noexcept {
                return ::fixy::thread::memory_policy_of(
                    ::fixy::thread::MemoryPolicyUser::check(std::size_t{5}).expect("a user below the bound"));
            }).expect("the source gives the body a thread");
        CRUCIBLE_FATAL_INVARIANT(answer == ::fixy::thread::MemoryPolicyAnswer::not_joined);
    });
}

// The stacks of this case are large, so a limit of the address space admits two starts.  The
// runtime of a sanitizer maps more than each such limit.
constexpr std::size_t kLargeStack = std::size_t{1} << 30;
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
constexpr bool kTakesALimit = false;
#else
constexpr bool kTakesALimit = true;
#endif

void run_four(ParkedThreads<4>& threads, Atomic<std::uint32_t>& runs, bool is_refused) noexcept {
    auto const ended = ::fixy::thread::run_beside_each(
        grant_worker(), threads, ::fixy::thread::BesideCount<4>::check(std::size_t{4}).expect("four threads"),
        [&runs](::fixy::thread::BesideIndex) noexcept { static_cast<void>(runs.fetch_add_acq_rel(1)); },
        []() noexcept {});
    CRUCIBLE_FATAL_INVARIANT(ended.is_err() == is_refused);
}

// The life of an owner under the limit: the third start of each call fails, no body runs, and
// the two threads stay.  With a wide limit the next calls run.
void live_under_a_limit(fp::ForkedChild const& forked) noexcept {
    auto threads = mint_parked_threads<4>(grant_worker(), ThreadOptions{.stack_bytes = kLargeStack},
                                          os::SleepMilliseconds::constant<1>());
    Atomic<std::uint32_t> runs{0};
    fp::limit_address_space(kTest, forked, ::fixy::ByteCount{kLargeStack * 5 / 2}).expect("the child takes a limit");
    for (std::uint32_t round = 0; round < 20; ++round) {
        run_four(threads, runs, true);
        if (round % 3 == 0) rest_ten_milliseconds();
    }
    CRUCIBLE_FATAL_INVARIANT(runs.load_acquire() == 0);
    fp::limit_address_space(kTest, forked, ::fixy::ByteCount{kLargeStack * 64}).expect("a wide limit");
    for (std::uint32_t round = 0; round < 20; ++round) {
        run_four(threads, runs, false);
        CRUCIBLE_FATAL_INVARIANT(runs.load_acquire() == 4 * (round + 1));
        if (round % 3 == 0) rest_ten_milliseconds();
    }
}

void test_late_refusal() noexcept {
    if constexpr (!kTakesALimit) return;
    fp::ChildReport const report =
        fp::spawn_child(kTest, [](fp::ForkedChild const& forked) noexcept {
            live_under_a_limit(forked);
            fp::exit_now(kTest, 0);
        }).and_then([](fp::Child child) noexcept {
              return fp::wait_within(std::move(child), kChildLimit);
          }).expect("the child door starts and collects a child");
    if (!report.is_exit_with(0)) ::fixy::report(::fixy::Sink::Err, "{}\n", report.output());
    CRUCIBLE_FATAL_INVARIANT(report.is_exit_with(0));
}

// The destructor of a foreign key ended before the call returned, because it can read the frame
// of the call.  It takes a heap and a slot again, and the thread gave both back too.
void test_foreign_tail() noexcept {
    run_with_both([](auto& source) noexcept {
        run_joined(grant_worker(), source, []() noexcept {
            use_the_base();
        }).expect("the source gives the body a thread");
        std::uint32_t const heaps = ::foundation::alloc::alloc_root_.live_heaps();
        std::uint32_t const slots = ::foundation::live_thread_slots();
        has_tail_ended.store_release(false);
        run_joined(grant_worker(), source, []() noexcept {
            take_a_tail();
            end_calling_thread();
        }).expect("the source gives the body a thread");
        CRUCIBLE_FATAL_INVARIANT(has_tail_ended.load_acquire());
        CRUCIBLE_FATAL_INVARIANT(::foundation::alloc::alloc_root_.live_heaps() == heaps);
        CRUCIBLE_FATAL_INVARIANT(::foundation::live_thread_slots() == slots);
        run_joined(grant_worker(), source, []() noexcept {}).expect("the source gives the body a thread");
    });
}

void test_float_flags() noexcept {
    run_with_both([](auto& source) noexcept {
        run_joined(grant_worker(), source, []() noexcept {
            round_two_quotients();
            CRUCIBLE_FATAL_INVARIANT(has_exception_flag());
        }).expect("the source gives the body a thread");
        auto [has_flag] = run_joined(grant_worker(), source, []() noexcept {
                              return has_exception_flag();
                          }).expect("the source gives a thread");
        CRUCIBLE_FATAL_INVARIANT(!has_flag);
    });
}

// The program goes on behind a body that leaves a flush in the register, and the next body has
// the control of its caller.
void test_float_control() noexcept {
    run_with_both([](auto& source) noexcept {
        auto [changed] = run_joined(grant_worker(), source, []() noexcept {
                             ::foreign_fp::write_from_outside(::foreign_fp::kSetFlush);
                             return fp::current_thread(kTest);
                         }).expect("the source gives the body a thread");
        auto [next] = run_joined(grant_worker(), source, [caller = os::FpControlWord::read_control()]() noexcept {
                          CRUCIBLE_FATAL_INVARIANT(os::FpControlWord::read().has_same_control(caller));
                          return fp::current_thread(kTest);
                      }).expect("the source gives the body a thread");
        CRUCIBLE_FATAL_INVARIANT(next != changed);
    });
}

// The caller has another control than a kept thread, and the body leaves a third one.  The
// program goes on, the kept thread stays, and the next body has the control of its caller.
void test_third_float_control() noexcept {
    run_with_both([]<typename Source>(Source& source) noexcept {
        auto [first] = run_joined(grant_worker(), source, []() noexcept {
                           return fp::current_thread(kTest);
                       }).expect("the source gives the body a thread");
        ::foreign_fp::write_from_outside(::foreign_fp::kSetFlush);
        auto [second] = run_joined(grant_worker(), source, [caller = os::FpControlWord::read_control()]() noexcept {
                            CRUCIBLE_FATAL_INVARIANT(os::FpControlWord::read().has_same_control(caller));
                            ::foreign_fp::write_from_outside(::foreign_fp::kSetRoundToZero);
                            CRUCIBLE_FATAL_INVARIANT(!os::FpControlWord::read().has_same_control(caller));
                            return fp::current_thread(kTest);
                        }).expect("the source gives the body a thread");
        ::foreign_fp::write_from_outside(::foreign_fp::kClearFlush);
        auto [third] = run_joined(grant_worker(), source, [caller = os::FpControlWord::read_control()]() noexcept {
                           CRUCIBLE_FATAL_INVARIANT(os::FpControlWord::read().has_same_control(caller));
                           return fp::current_thread(kTest);
                       }).expect("the source gives the body a thread");
        if constexpr (::fixy::thread::KeepsThreads<Source>)
            CRUCIBLE_FATAL_INVARIANT(first == second && second == third);
    });
}

// Random numbers from a fixed seed (xorshift of 64 bits).
struct Numbers {
    std::uint64_t state = 0x9E3779B97F4A7C15U;

    [[nodiscard]] std::uint32_t below(std::uint32_t bound) noexcept {
        state ^= state << 13U;
        state ^= state >> 7U;
        state ^= state << 17U;
        return ::fixy::narrow<std::uint32_t>((state >> 11U) % bound).expect("the rest is less than the bound");
    }
};

// What a body of the mix does to its thread.
enum class Act : std::uint8_t {
    nothing,
    end_thread,
    take_batch,
    take_block,
    write_cell,
    start_threads,
};
constexpr std::uint32_t kActs = 6;
constexpr std::size_t kSeats = 6;

[[nodiscard]] std::uint32_t policy_now() noexcept {
    return ::fixy::sched::read_sched_attributes(grant_worker(), kGetAttr).expect("a thread reads its policy").policy;
}

void take_policy(int policy) noexcept {
    os::KernelSchedAttr attributes{};
    attributes.policy = ::fixy::wrapping_narrow<std::uint32_t>(policy);
    ::fixy::sched::apply_sched_attributes(grant_worker(), kSetAttr, attributes).expect("a policy that needs no right");
}

using Cell = ::foundation::ThreadLocalRef<parked_edges_test::CellTag, std::uint32_t>;

// What the bodies of one call of the mix tell back.
struct Round {
    ::fixy::FixedArray<Atomic<std::uint32_t>, kSeats> runs{};
    ::fixy::FixedArray<Atomic<fp::ThreadId>, kSeats> threads{};
    Atomic<std::uint32_t> arrived{0};
    Atomic<std::uint32_t> wrong_states{0};
};

void act_as(Act act) noexcept {
    switch (act) {
        case Act::end_thread:
            end_calling_thread();
        case Act::take_batch:
            take_policy(os::kSchedBatch);
            return;
        case Act::take_block:
            use_the_base();
            return;
        case Act::write_cell:
            Cell{}.store(std::uint32_t{91});
            return;
        case Act::start_threads:
            run_joined(grant_worker(), ThreadOptions{}, []() noexcept {}).expect("a body starts a thread");
            return;
        case Act::nothing:
        default:
            return;
    }
}

// The bytes of a word that name the acts of the bodies, with no end of a thread when the mix
// leaves it out.
template <bool kEndsThreads>
[[nodiscard]] std::uint64_t acts_of(std::uint64_t word) noexcept {
    std::uint64_t acts = 0;
    for (std::uint32_t shift = 0; shift < 64; shift += 8) {
        std::uint64_t act = ((word >> shift) & 0xFFU) % kActs;
        if (!kEndsThreads && act == static_cast<std::uint64_t>(Act::end_thread)) act = 0;
        acts |= act << shift;
    }
    return acts;
}

// One call of count bodies that wait on each other.  depth is the count of the calls that its
// continuation makes inside of each other.
template <bool kEndsThreads, typename Source>
void run_round(Source& threads, Numbers& numbers, std::uint32_t depth) noexcept {
    std::uint32_t const count = numbers.below(kSeats + 1);
    std::uint64_t const acts = acts_of<kEndsThreads>(numbers.state);
    std::uint32_t const policy = policy_now();
    Round round{};
    ::fixy::thread::run_beside_each(
        grant_worker(), threads,
        ::fixy::thread::BesideCount<kSeats>::check(std::size_t{count}).expect("a count of the seats"),
        [&round, count, acts, policy](::fixy::thread::BesideIndex index) noexcept {
            auto const at = ::foundation::core::Index<kSeats>::check(std::size_t{index.raw()}).expect("a seat");
            round.runs.with_element(
                at, [](Atomic<std::uint32_t>& runs) noexcept { static_cast<void>(runs.fetch_add_acq_rel(1)); });
            round.threads.with_element(
                at, [](Atomic<fp::ThreadId>& own) noexcept { own.store_release(fp::current_thread(kTest)); });
            if (policy_now() != policy || Cell{}.peek() != 0)
                static_cast<void>(round.wrong_states.fetch_add_acq_rel(1));
            static_cast<void>(round.arrived.fetch_add_acq_rel(1));
            while (round.arrived.load_acquire() < count)
                CRUCIBLE_SPIN_PAUSE;
            std::uint64_t const act = (acts >> (index.raw() * 8U)) & 0xFFU;
            act_as(::fixy::enum_from<Act>(::fixy::narrow<std::uint8_t>(act).expect("the act is one byte"))
                       .expect("an act of the mix"));
        },
        [&threads, &numbers, depth]() noexcept {
            if (numbers.below(4) == 0) take_policy(numbers.below(2) == 0 ? os::kSchedBatch : os::kSchedNormal);
            if (depth != 0) run_round<kEndsThreads>(threads, numbers, depth - 1);
        })
        .expect("the source gives each index a thread");
    CRUCIBLE_FATAL_INVARIANT(round.wrong_states.load_acquire() == 0);
    for (std::size_t seat = 0; seat < count; ++seat) {
        auto const at = ::foundation::core::Index<kSeats>::check(seat).expect("a seat");
        CRUCIBLE_FATAL_INVARIANT(round.runs.at(at).load_acquire() == 1);
        for (std::size_t other = 0; other < seat; ++other) {
            auto const before = ::foundation::core::Index<kSeats>::check(other).expect("a seat");
            CRUCIBLE_FATAL_INVARIANT(round.threads.at(at).load_acquire() != round.threads.at(before).load_acquire());
        }
    }
}

template <bool kEndsThreads, typename Source>
void run_rounds(Source& threads, Numbers& numbers) noexcept {
    for (std::uint32_t round = 0; round < 40; ++round) {
        run_round<kEndsThreads>(threads, numbers, numbers.below(3));
        std::uint32_t const pauses = numbers.below(3) == 0 ? numbers.below(80000) : 0;
        for (std::uint32_t pause = 0; pause < pauses; ++pause)
            CRUCIBLE_SPIN_PAUSE;
    }
}

// The runtime of AddressSanitizer unmaps the alternate signal stack that a thread has at its
// end.  Behind pthread_exit that is the stack of the thread door, which the join then unmaps
// a second time, and a mix that maps memory on many threads at that moment loses a mapping.  So
// only the other builds run a mix whose bodies end their threads.
#if defined(__SANITIZE_ADDRESS__)
constexpr bool kCanEndThreads = false;
#else
constexpr bool kCanEndThreads = true;
#endif

template <bool kEndsThreads, bool kHasOwner>
void test_mix() noexcept {
    if constexpr (kEndsThreads && !kCanEndThreads) return;
    ::crucible::test::ThreadsAtRest const at_rest{};
    Numbers numbers{};
    std::uint32_t const heaps = ::foundation::alloc::alloc_root_.live_heaps();
    for (std::uint32_t life = 0; life < 20; ++life) {
        if constexpr (kHasOwner) {
            auto threads =
                mint_parked_threads<kSeats>(grant_worker(), ThreadOptions{}, os::SleepMilliseconds::constant<1>());
            run_rounds<kEndsThreads>(threads, numbers);
        } else {
            ThreadOptions const options{};
            run_rounds<kEndsThreads>(options, numbers);
        }
    }
    at_rest.wait_until_reached();
    CRUCIBLE_FATAL_INVARIANT(::foundation::alloc::alloc_root_.live_heaps() <= heaps + 1);
}

[[nodiscard]] bool should_run(::fixy::TextView name) noexcept {
    ::fixy::CText const wanted = ::fixy::os::args().get(1).value_or(::fixy::CText{""});
    return wanted.view().size() == 0 || wanted.view() == name;
}

}  // namespace

int main() {
    if (should_run("body-fork")) test_body_fork();
    if (should_run("owner-fork")) test_owner_fork();
    if (should_run("continuation-fork")) test_continuation_fork();
    if (should_run("policy-answer")) test_policy_answer();
    if (should_run("late-refusal")) test_late_refusal();
    if (should_run("foreign-tail")) test_foreign_tail();
    if (should_run("float-flags")) test_float_flags();
    if (should_run("float-control")) test_float_control();
    if (should_run("float-third-control")) test_third_float_control();
    if (should_run("mix")) test_mix<true, true>();
    if (should_run("mix-returns")) test_mix<false, true>();
    if (should_run("mix-new")) test_mix<true, false>();
    return 0;
}
