// Tests of the thread door of fixy/os/ThreadTasks.h.  Each test starts
// threads through run_joined, run_beside or the run of a pipeline, and reads
// back, on the started thread, what the C library reports for that thread:
// the stack, the guard area, the name and the CPUs.  A thread also takes a
// signal after the end of a ThreadSignalStack, and the handler runs on the
// stack of the thread.  The tsan preset runs the same binary.

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/Pipeline.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <fixy/os/Process.h>
#include <fixy/os/Sched.h>
#include <fixy/os/Signal.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/ThreadSlot.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Link.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Errno.h>
#include <foundation/os/GuardedRegion.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/PrctlWords.h>
#include <foundation/os/SchedWords.h>
#include <foundation/Transfer.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

#include "../door_keys.h"
#include "../sleeping_thread.h"

namespace {

// The facts of one thread, as the C library reports them.  The name is
// its 16 bytes in two words, so two names compare as two pairs of words.
struct ThreadFacts {
    std::size_t stack_bytes = 0;
    std::size_t guard_bytes = 0;
    std::uint64_t name_low = 0;
    std::uint64_t name_high = 0;
    std::uint64_t cpu_count = 0;
    std::uint64_t first_cpu = 0;
    // The second CPU of the mask, or the first one when the mask holds one.
    std::uint64_t second_cpu = 0;
    std::uint64_t timer_slack_nanos = 0;
};

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[read-calling-thread-facts]: the C library reports the attributes of the calling thread")
#include <pthread.h>
#include <sys/prctl.h>

namespace {

ThreadFacts read_calling_thread_facts() noexcept {
    ThreadFacts facts{};
    ::pthread_attr_t attributes{};
    if (::pthread_getattr_np(::pthread_self(), &attributes) == 0) {
        static_cast<void>(::pthread_attr_getstacksize(&attributes, &facts.stack_bytes));
        static_cast<void>(::pthread_attr_getguardsize(&attributes, &facts.guard_bytes));
        static_cast<void>(::pthread_attr_destroy(&attributes));
    }
    char name[16]{};
    static_cast<void>(::pthread_getname_np(::pthread_self(), name, sizeof(name)));
    __builtin_memcpy(&facts.name_low, name, 8);
    __builtin_memcpy(&facts.name_high, name + 8, 8);
    ::cpu_set_t set{};
    if (::pthread_getaffinity_np(::pthread_self(), sizeof(set), &set) == 0) {
        facts.cpu_count = static_cast<std::uint64_t>(CPU_COUNT(&set));
        std::size_t found = 0;
        for (std::size_t cpu = 0; cpu < std::size_t{CPU_SETSIZE} && found < 2; ++cpu) {
            if (!CPU_ISSET(cpu, &set)) continue;
            if (found == 0) facts.first_cpu = cpu;
            facts.second_cpu = cpu;
            ++found;
        }
    }
    facts.timer_slack_nanos =
        ::fixy::narrow<std::uint64_t>(::prctl(PR_GET_TIMERSLACK, 0, 0, 0, 0)).expect("a thread has a timer slack");
    return facts;
}

// The frame address of this function on the stack of the calling thread: the
// address of the machine, not the address of a local, which a sanitizer can
// move onto a stack of its own.  The function is not inlined, so each call
// from one body has the same depth.
[[nodiscard, gnu::noinline]] std::uint64_t frame_address() noexcept {
    return __builtin_bit_cast(std::uint64_t, __builtin_frame_address(0));
}

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[join-of-a-slow-tail]: a destructor of a thread key holds the tail of a thread, and a host cancels the thread that joins it")
#include <pthread.h>

namespace {

// The tail of the thread that took one: it runs, and it can end.
constinit ::foundation::core::Atomic<bool> has_tail_begun{false};
constinit ::foundation::core::Atomic<bool> can_tail_end{false};

// The destructor of a thread key.  The C library calls it after the hook that writes the end
// word of the thread.
void hold_the_tail(void* /*value*/) noexcept {
    has_tail_begun.store_release(true);
    while (!can_tail_end.load_acquire())
        CRUCIBLE_SPIN_PAUSE;
}

// Gives the calling thread a tail that runs until can_tail_end.  The key lives as long as the
// process.
[[nodiscard]] bool take_a_held_tail() noexcept {
    ::pthread_key_t key{};
    return ::pthread_key_create(&key, &hold_the_tail) == 0 && ::pthread_setspecific(key, &can_tail_end) == 0;
}

// The id of a thread of the C library is a word of 64 bits on x86_64 and aarch64.
[[nodiscard]] std::uint64_t calling_thread() noexcept { return ::pthread_self(); }

[[nodiscard]] bool cancel_thread(std::uint64_t thread) noexcept { return ::pthread_cancel(thread) == 0; }

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[limit-address-space]: a limit of the address space makes the C library refuse a thread start")
#include <sys/resource.h>

#include <cstdio>

namespace {

// The size of the address space of the process in pages of 4 KiB, the first
// field of /proc/self/statm, or 0 when the read fails.
[[nodiscard]] std::uint64_t mapped_pages() noexcept {
    std::FILE* const statm = std::fopen("/proc/self/statm", "r");
    if (statm == nullptr) return 0;
    unsigned long pages = 0;
    bool const is_read = std::fscanf(statm, "%lu", &pages) == 1;
    static_cast<void>(std::fclose(statm));
    return is_read ? std::uint64_t{pages} : 0;
}

// Limits the address space of the process to its size at the call and room
// bytes more, so a later mmap of a stack past that room fails, and
// pthread_create gives EAGAIN.  True when the kernel took the limit.
[[nodiscard]] bool limit_address_space(std::size_t room) noexcept {
    std::uint64_t const pages = mapped_pages();
    if (pages == 0) return false;
    ::rlimit limit{};
    limit.rlim_cur = pages * 4096ul + room;
    limit.rlim_max = RLIM_INFINITY;
    return ::setrlimit(RLIMIT_AS, &limit) == 0;
}

// Sets the soft limit of the address space of the calling process to zero
// and keeps the hard limit.  Each map after it fails on a host that honors
// the limit.  The probe takes no door of the base.
[[nodiscard]] bool limit_address_space_to_zero() noexcept {
    ::rlimit limit{};
    if (::getrlimit(RLIMIT_AS, &limit) != 0) return false;
    limit.rlim_cur = 0;
    return ::setrlimit(RLIMIT_AS, &limit) == 0;
}

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[signal-after-stack-end]: the test reads sigaltstack and raises a signal on the stack of the thread, to show that the end of a thread signal stack leaves no alternate stack")
#include <signal.h>

namespace {

// The frame address of the handler of the test signal, and whether the
// alternate stack is off in the handler.  The handler runs on the thread that
// raises the signal, before the raise returns.
constinit ::foundation::core::Atomic<std::uintptr_t> handler_frame{0};
constinit ::foundation::core::Atomic<bool> is_off_in_handler{false};

void record_handler_stack(int /*signal*/) noexcept {
    // The frame address of the machine, not the address of a local, which a
    // sanitizer can move onto a stack of its own.
    handler_frame.store_release(__builtin_bit_cast(std::uintptr_t, __builtin_frame_address(0)));
    ::stack_t current{};
    if (::sigaltstack(nullptr, &current) == 0) is_off_in_handler.store_release((current.ss_flags & SS_DISABLE) != 0);
}

// What the calling thread reads after the end of a ThreadSignalStack: the
// range of the ended stack, the range of the stack of the thread, whether the
// alternate stack is off after the end and in the handler of a signal after
// the end, and the frame of that handler.
struct SignalAfterStackEnd {
    std::uintptr_t ended_first = 0;
    std::uintptr_t ended_last = 0;
    std::uintptr_t stack_first = 0;
    std::uintptr_t stack_last = 0;
    std::uintptr_t frame = 0;
    bool is_off_after_end = false;
    bool is_off_in_handler = false;
    // The bytes after the two flags, so the facts hold no padding byte.
    std::uint16_t rest_half = 0;
    std::uint32_t rest_word = 0;
};

// Ends a ThreadSignalStack on a thread with no alternate stack, as a thread
// of the door has at its start, and raises SIGUSR1 with a handler that asks
// the alternate stack.  The current alternate stack, the one of the door or
// of a sanitizer, is off for the probe and comes back after it.
[[nodiscard]] SignalAfterStackEnd take_signal_after_stack_end() noexcept {
    SignalAfterStackEnd facts{};
    ::stack_t kept{};
    static_cast<void>(::sigaltstack(nullptr, &kept));
    kept.ss_flags &= ~SS_ONSTACK;
    ::stack_t off{};
    off.ss_flags = SS_DISABLE;
    static_cast<void>(::sigaltstack(&off, nullptr));
    ::foundation::os::GuardedRegion const memory =
        ::fixy::signal::map_signal_stack().expect("the host maps the memory of a signal stack");
    {
        [[maybe_unused]] ::fixy::signal::ThreadSignalStack const signal_stack =
            ::fixy::signal::ThreadSignalStack::install_on_calling_thread(memory);
        ::stack_t inside{};
        static_cast<void>(::sigaltstack(nullptr, &inside));
        facts.ended_first = __builtin_bit_cast(std::uintptr_t, inside.ss_sp);
        facts.ended_last = facts.ended_first + inside.ss_size;
    }
    ::stack_t after{};
    static_cast<void>(::sigaltstack(nullptr, &after));
    facts.is_off_after_end = (after.ss_flags & SS_DISABLE) != 0;
    struct ::sigaction action{};
    struct ::sigaction previous{};
    action.sa_handler = &record_handler_stack;
    action.sa_flags = SA_ONSTACK;
    static_cast<void>(::sigemptyset(&action.sa_mask));
    static_cast<void>(::sigaction(SIGUSR1, &action, &previous));
    static_cast<void>(::pthread_kill(::pthread_self(), SIGUSR1));
    static_cast<void>(::sigaction(SIGUSR1, &previous, nullptr));
    facts.frame = handler_frame.load_acquire();
    facts.is_off_in_handler = is_off_in_handler.load_acquire();
    ::pthread_attr_t attributes{};
    if (::pthread_getattr_np(::pthread_self(), &attributes) == 0) {
        void* first = nullptr;
        std::size_t bytes = 0;
        static_cast<void>(::pthread_attr_getstack(&attributes, &first, &bytes));
        static_cast<void>(::pthread_attr_destroy(&attributes));
        facts.stack_first = __builtin_bit_cast(std::uintptr_t, first);
        facts.stack_last = facts.stack_first + bytes;
    }
    static_cast<void>(::sigaltstack(&kept, nullptr));
    return facts;
}

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

namespace eff = ::foundation::effects;
using ::foundation::algebra::lattices::AffinityMask;
using ::foundation::core::Atomic;
using ::foundation::os::Errno;
using ::fixy::thread::ThreadOptions;

using WorkerCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
using Bytes = ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>;

// The objects of the process that the bodies borrow: a const number, a cell that two threads
// write, a value that its first use builds and that no code writes after it, and an int
// that one thread writes.
inline constexpr std::uint32_t kStaticNumber = 100;
constexpr ::foundation::core::FixedArray<std::uint32_t, 3> kStaticTable{1, 2, 3};
struct HostLimits final {
    std::uint32_t most_threads = 0;
};
constinit Atomic<std::uint32_t> process_cell{0};
constinit ::fixy::handle::ProcessLazy<HostLimits const> process_limits{};
constinit std::uint32_t written_number = 1;

// A call site for the value types of the doors.
struct TestSite {};

// The context of the test, which the checks of the Check family take.
constexpr ::fixy::TestRunnerCtx kTestRunner{eff::testing::test()};

// A value of one owner thread, which does not move to another thread.
struct[[= ::foundation::transfer::thread_bound{}]] OwnerThreadValue {
    int value = 0;
};

constinit thread_local bool is_main_thread = false;

[[nodiscard]] bool have_same_name(ThreadFacts const& left, ThreadFacts const& right) noexcept {
    return left.name_low == right.name_low && left.name_high == right.name_high;
}

// The end of a thread signal stack leaves the thread with no alternate stack,
// so a signal after the end runs on the stack of the thread, outside the
// ended stack.  The thread door ends its signal stack so, after the body
// and before the end of the thread.
void test_a_signal_after_the_end_of_a_signal_stack_runs_on_the_thread_stack() {
    auto [facts] = ::fixy::thread::run_joined(WorkerCtx{eff::testing::bg()}, ThreadOptions{}, []() noexcept {
                       return take_signal_after_stack_end();
                   }).expect("the host starts the thread of the probe");
    CRUCIBLE_FATAL_INVARIANT(facts.ended_first != 0 && facts.ended_last > facts.ended_first);
    CRUCIBLE_FATAL_INVARIANT(facts.is_off_after_end && facts.is_off_in_handler);
    CRUCIBLE_FATAL_INVARIANT(facts.frame != 0);
    CRUCIBLE_FATAL_INVARIANT(facts.frame >= facts.stack_first && facts.frame < facts.stack_last);
    CRUCIBLE_FATAL_INVARIANT(facts.frame < facts.ended_first || facts.frame >= facts.ended_last);
}

// A join returns after each hook of the end of the thread ran (the end of a
// thread of fixy/os/ThreadTasks.h): a body that claimed a thread slot gives
// it back before the join returns, so the count of the held slots is the
// count before the start.
void test_a_join_returns_after_the_slot_of_the_thread_is_free() {
    std::uint32_t const before = ::foundation::live_thread_slots();
    auto [slot] = ::fixy::thread::run_joined(WorkerCtx{eff::testing::bg()}, ThreadOptions{}, []() noexcept {
                      return ::foundation::current_thread_slot().raw();
                  }).expect("the host starts the thread of the body");
    static_cast<void>(slot);
    CRUCIBLE_FATAL_INVARIANT(::foundation::live_thread_slots() == before);
}

// Two rounds of starts and joins for each slot of the table, each body with
// a slot of its own, run with no full table: each join frees the slot of its
// thread before the next start.  Each thread takes a small stack of 128 KiB,
// the least stack that glibc takes on aarch64 (PTHREAD_STACK_MIN).  glibc
// refuses a smaller stack there with EINVAL, and x86_64 takes 16 KiB.
void test_starts_and_joins_past_the_count_of_the_slots() {
    ThreadOptions options{};
    options.stack_bytes = std::size_t{128} * 1024;
    for (std::uint32_t round = 0; round < 2 * ::foundation::kMaxThreadSlots; ++round) {
        auto [slot] = ::fixy::thread::run_joined(WorkerCtx{eff::testing::bg()}, options, []() noexcept {
                          return ::foundation::current_thread_slot().raw();
                      }).expect("the host starts the thread of the round");
        CRUCIBLE_FATAL_INVARIANT(slot < ::foundation::kMaxThreadSlots);
    }
}

// A joiner sleeps in the kernel while the tail of the thread runs, and it uses no CPU time
// there.  The sleep has no deadline, so no length of a tail ends the wait or the process.
// The tail here is the destructor of a thread key, which runs after the body.
//
// The join is no cancellation point either.  A host that cancels the joiner in the sleep gets
// the return of the join first.  A cancelled join would unwind the frames of the caller while
// the joined thread still runs with their borrows.
void test_a_joiner_sleeps_through_a_slow_tail_and_a_cancellation() {
    // A joiner that sleeps passes the first try after it went to sleep.  The bound of the tries
    // ends the test for a joiner that never sleeps.
    constexpr std::uint32_t kRestTries = 1000;
    constexpr std::uint64_t kPauseNanos = 10000000;
    Atomic<std::uint64_t> joiner{0};
    Atomic<::fixy::process::ThreadId> joiner_id{::fixy::process::ThreadId{}};
    Atomic<bool> has_returned{false};
    auto joins = [&joiner, &joiner_id, &has_returned](auto const& thread_ctx) noexcept {
        joiner_id.store_release(::fixy::process::current_thread(kTestRunner));
        joiner.store_release(calling_thread());
        CRUCIBLE_FATAL_INVARIANT(::fixy::thread::run_joined(thread_ctx, ThreadOptions{}, []() noexcept {
                                     CRUCIBLE_FATAL_INVARIANT(take_a_held_tail());
                                 }).is_ok());
        has_returned.store_release(true);
    };
    auto watches = [&joiner, &joiner_id]() noexcept {
        auto const pause = ::fixy::time::mint_bounded_sleep<kPauseNanos>(kTestRunner);
        auto clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::ThreadCpu>(kTestRunner);
        while (!has_tail_begun.load_acquire())
            CRUCIBLE_SPIN_PAUSE;
        ::fixy::process::ThreadId const thread = joiner_id.load_acquire();
        auto const used = [&clock, thread]() noexcept {
            return clock.read_of(kTestRunner.cap().nondet, thread)
                .expect("the kernel gives the CPU time of a thread that runs");
        };
        bool has_rested = false;
        for (std::uint32_t tries = 0; tries < kRestTries && !has_rested; ++tries) {
            bool const was_asleep = ::crucible::test::sleeps_with_no_deadline(thread);
            auto const before = used();
            CRUCIBLE_FATAL_INVARIANT(pause.sleep_for(kPauseNanos).is_ok());
            has_rested = was_asleep && used() == before && ::crucible::test::sleeps_with_no_deadline(thread);
        }
        CRUCIBLE_FATAL_INVARIANT(cancel_thread(joiner.load_acquire()));
        can_tail_end.store_release(true);
        return has_rested;
    };
    auto [joined, has_rested] =
        ::fixy::thread::run_beside(WorkerCtx{eff::testing::bg()}, ThreadOptions{}, std::move(joins), watches)
            .expect("the host starts the thread of the joiner");
    static_cast<void>(joined);
    CRUCIBLE_FATAL_INVARIANT(has_rested && "the joiner sleeps with no deadline and uses no CPU time for the tail");
    CRUCIBLE_FATAL_INVARIANT(has_returned.load_acquire() && "a join is no cancellation point");
}

// The join of a thread of the door frees its stack into the stack cache of
// glibc, which unmaps the stacks past its size.  64 rounds of threads with 8 MiB stacks grow
// the address space by less than the stack cache of glibc, 40 MiB, and two
// stacks more.  A thread that no call frees would keep 512 MiB.
void test_the_stacks_of_ended_threads_are_freed() {
    constexpr std::uint64_t kRounds = 64;
    constexpr std::uint64_t kPageBytes = 4096;
    constexpr std::uint64_t kBoundBytes = (std::uint64_t{40} << 20) + 2 * ::fixy::thread::default_stack_bytes;
    std::uint64_t const before = mapped_pages();
    CRUCIBLE_FATAL_INVARIANT(before != 0);
    for (std::uint64_t round = 0; round < kRounds; ++round) {
        CRUCIBLE_FATAL_INVARIANT(
            ::fixy::thread::run_joined(WorkerCtx{eff::testing::bg()}, ThreadOptions{}, []() noexcept {}).is_ok());
    }
    std::uint64_t const after = mapped_pages();
    CRUCIBLE_FATAL_INVARIANT(after < before || (after - before) * kPageBytes < kBoundBytes);
}

// Two bodies that wait on each other end only if they run at the same
// time.  Each body also reads that it does not run on the main thread.
void test_each_body_runs_on_a_thread_of_its_own() {
    Atomic<bool> left_arrived{false};
    Atomic<bool> right_arrived{false};
    Atomic<bool> left_on_main{true};
    Atomic<bool> right_on_main{true};
    auto left = [&]() noexcept {
        left_on_main.store_release(is_main_thread);
        left_arrived.store_release(true);
        while (!right_arrived.load_acquire())
            CRUCIBLE_SPIN_PAUSE;
    };
    auto right = [&]() noexcept {
        right_on_main.store_release(is_main_thread);
        right_arrived.store_release(true);
        while (!left_arrived.load_acquire())
            CRUCIBLE_SPIN_PAUSE;
    };
    auto const started =
        ::fixy::thread::run_joined(WorkerCtx{eff::testing::bg()}, ThreadOptions{}, std::move(left), std::move(right));
    CRUCIBLE_FATAL_INVARIANT(started.is_ok());
    CRUCIBLE_FATAL_INVARIANT(!left_on_main.load_acquire() && !right_on_main.load_acquire());
}

// The index of the body in the brand of the context of a body: the third
// argument of child_thread.
template <typename Brand>
struct body_index_;

template <typename ParentBrand, typename Site, std::size_t Index>
struct body_index_<eff::child_thread<ParentBrand, Site, Index>> {
    static constexpr std::size_t value = Index;
};

template <typename BodyCtx>
consteval std::size_t body_index_of() {
    return body_index_<eff::brand_of_t<BodyCtx>>::value;
}

// A body takes the context of its thread as its parameter, beside a body that
// takes none, so no body captures a context.  Each runs on a thread of its
// own.  The context of a body has the row of the call and the brand of the
// thread of its index: the bodies of the indexes 0 and 2 have two brands.
void test_a_body_takes_the_context_of_its_thread() {
    WorkerCtx const ctx{eff::testing::bg()};
    Atomic<bool> is_context_body_off_main{false};
    Atomic<bool> is_plain_body_off_main{false};
    Atomic<bool> is_last_body_off_main{false};
    auto with_context = [&is_context_body_off_main](auto const& thread_ctx) noexcept {
        using BodyCtx = std::remove_cvref_t<decltype(thread_ctx)>;
        static_assert(std::is_same_v<eff::row_type_of_t<BodyCtx>, WorkerCtx::row_type>);
        static_assert(!eff::CtxOfThread<BodyCtx, eff::calling_thread> && body_index_of<BodyCtx>() == 0);
        static_assert(!::foundation::transfer::Sendable<BodyCtx> && !::foundation::transfer::Shareable<BodyCtx>);
        is_context_body_off_main.store_release(!is_main_thread);
    };
    auto plain = [&is_plain_body_off_main]() noexcept { is_plain_body_off_main.store_release(!is_main_thread); };
    auto last = [&is_last_body_off_main](auto const& thread_ctx) noexcept {
        static_assert(body_index_of<std::remove_cvref_t<decltype(thread_ctx)>>() == 2);
        is_last_body_off_main.store_release(!is_main_thread);
    };
    CRUCIBLE_FATAL_INVARIANT(
        ::fixy::thread::run_joined(ctx, ThreadOptions{}, std::move(with_context), std::move(plain), std::move(last))
            .is_ok());
    CRUCIBLE_FATAL_INVARIANT(is_context_body_off_main.load_acquire() && is_plain_body_off_main.load_acquire()
                             && is_last_body_off_main.load_acquire());
}

// Each body gives its value back, in the order of the bodies, and a body that
// gives nothing has Unit there.  A value of one owner thread cannot cross to
// the caller, and a view is a borrow, so the door refuses a body that gives
// either.
void test_each_body_gives_its_value() {
    WorkerCtx const ctx{eff::testing::bg()};
    auto seven = []() noexcept { return std::uint32_t{7}; };
    auto nothing = []() noexcept {};
    auto is_off_main = [](auto const& /*thread_ctx*/) noexcept { return !is_main_thread; };
    auto [value, unit, was_off_main] =
        ::fixy::thread::run_joined(ctx, ThreadOptions{}, std::move(seven), std::move(nothing), std::move(is_off_main))
            .expect("the door starts three threads with the default options");
    static_assert(std::is_same_v<decltype(unit), ::foundation::core::Unit>);
    CRUCIBLE_FATAL_INVARIANT(value == 7 && was_off_main);

    auto none_give = []() noexcept {};
    static_assert(
        std::is_same_v<::fixy::thread::joined_values_t<WorkerCtx, TestSite, decltype(none_give), decltype(nothing)>,
                       ::foundation::core::Unit>);
    auto gives_an_owner_thread_value = []() noexcept { return OwnerThreadValue{}; };
    auto gives_a_view = []() noexcept { return ::foundation::core::View<int const>{}; };
    static_assert(::fixy::thread::JoinedBody<decltype(seven), WorkerCtx>);
    static_assert(!::fixy::thread::JoinedBody<decltype(gives_an_owner_thread_value), WorkerCtx>);
    static_assert(!::fixy::thread::JoinedBody<decltype(gives_a_view), WorkerCtx>);
}

// A body gives a loan of the arena of an outer call back, alone and in a sum.  The
// outer call is open past the join, so the caller reads the object through the loan,
// and a write of the caller after the join shows that it is the same object.  The
// loan reads alone.  A Ref with the erased brand names no call, so no body gives it.
void test_a_body_gives_a_loan_of_an_outer_call() {
    WorkerCtx const ctx{eff::testing::bg()};
    eff::Alloc const alloc = eff::testing::test().alloc;
    std::uint32_t const sum = ::foundation::core::with_bump_arena(
        alloc, Bytes{4096}, [&ctx, alloc]<class Outer>(Outer& outer) noexcept -> std::uint32_t {
            using Loan = ::foundation::core::Ref<std::uint32_t const, typename Outer::brand_type>;
            auto const small = outer.template make<std::uint32_t>(alloc, 3U);
            auto const large = outer.template make<std::uint32_t>(alloc, 9U);
            auto picks_the_larger = [low = Loan{small}, high = Loan{large}]() noexcept {
                return *low < *high ? high : low;
            };
            auto gives_a_sum = [low = Loan{small}]() noexcept { return ::foundation::core::some(low); };
            auto [picked, given] =
                ::fixy::thread::run_joined(ctx, ThreadOptions{}, std::move(picks_the_larger), std::move(gives_a_sum))
                    .expect("the door starts two threads with the default options");
            static_assert(std::is_same_v<decltype(picked), Loan>);

            // A closure over the loan crosses too.  A View beside the loan names no
            // owner, and a Link and a run of the arena write their objects, so no body
            // gives them.
            auto gives_a_closure = [low = Loan{small}]() noexcept { return [low]() noexcept { return *low; }; };
            auto hides_a_view = [low = Loan{small}]() noexcept {
                using Hidden = ::foundation::core::View<int const>;
                return [low, hidden = Hidden{}]() noexcept { return *low + hidden.size(); };
            };
            auto gives_a_link = []() noexcept {
                return ::foundation::core::Link<std::uint32_t, typename Outer::brand_type>{};
            };
            auto gives_a_run = []() noexcept {
                using Run = ::foundation::core::ArenaRun<std::uint32_t, typename Outer::brand_type>;
                return ::foundation::core::Option<Run>{::foundation::core::none};
            };
            static_assert(::fixy::thread::JoinedBody<decltype(gives_a_closure), WorkerCtx>);
            static_assert(!::fixy::thread::JoinedBody<decltype(hides_a_view), WorkerCtx>);
            static_assert(!::fixy::thread::JoinedBody<decltype(gives_a_link), WorkerCtx>);
            static_assert(!::fixy::thread::JoinedBody<decltype(gives_a_run), WorkerCtx>);

            *large = 20;
            *small = 4;
            std::uint32_t const summed = given.match([](Loan const& loan) noexcept { return *loan; },
                                                     []() noexcept { return std::uint32_t{0}; });
            return *picked + summed;
        });
    CRUCIBLE_FATAL_INVARIANT(sum == 24);

    auto gives_an_erased_loan = []() noexcept {
        return ::foundation::core::erase_brand(::foundation::core::ref_of_static<^^kStaticNumber>());
    };
    static_assert(!::fixy::thread::JoinedBody<decltype(gives_an_erased_loan), WorkerCtx>);
}

// A body beside the caller takes loans of objects of the process, and it gives one back.  The
// caller writes the cell at the same time, and it reads the value of the lazy cell through
// the loan after the join.  A View of a static table has no brand, so a thread takes the
// loan of the table and not the View.  No thread takes the loan of a plain int that code
// can write.
void test_bodies_take_loans_of_the_process() {
    using ::foundation::core::ref_of_static;
    using ::foundation::core::StaticStorageBrand;
    WorkerCtx const ctx{eff::testing::bg()};
    CRUCIBLE_FATAL_INVARIANT(ref_of_static<^^process_limits>().is_none());
    static_cast<void>(process_limits.get_or_init(kTestRunner, []() noexcept { return HostLimits{.most_threads = 7}; }));
    auto const limits = ref_of_static<^^process_limits>().expect("the call above builds the value");
    static_assert(
        std::is_same_v<decltype(limits), ::foundation::core::Ref<HostLimits const, StaticStorageBrand> const>);

    auto body = [limits, number = ref_of_static<^^kStaticNumber>(), cell = ref_of_static<^^process_cell>()]() noexcept {
        static_cast<void>(cell->fetch_add_acq_rel(*number));
        return limits;
    };
    auto continuation = [cell = ref_of_static<^^process_cell>()]() noexcept {
        static_cast<void>(cell->fetch_add_acq_rel(1));
    };
    auto [given, nothing] = ::fixy::thread::run_beside(ctx, ThreadOptions{}, std::move(body), continuation)
                                .expect("the door starts a thread beside the caller with the default options");
    static_assert(std::is_same_v<decltype(nothing), ::foundation::core::Unit>);
    CRUCIBLE_FATAL_INVARIANT(given->most_threads == 7 && process_cell.load_acquire() == kStaticNumber + 1);

    auto gives_the_table = []() noexcept { return ref_of_static<^^kStaticTable>(); };
    auto [table] = ::fixy::thread::run_joined(ctx, ThreadOptions{}, std::move(gives_the_table))
                       .expect("the door starts a thread with the default options");
    CRUCIBLE_FATAL_INVARIANT(table->view().size() == 3);
    auto gives_a_view_of_the_table = []() noexcept { return kStaticTable.view(); };
    auto gives_a_written_number = []() noexcept { return ref_of_static<^^written_number>(); };
    static_assert(!::fixy::thread::JoinedBody<decltype(gives_a_view_of_the_table), WorkerCtx>);
    static_assert(!::fixy::thread::JoinedBody<decltype(gives_a_written_number), WorkerCtx>);
    using TableLoan = decltype(ref_of_static<^^kStaticTable>());
    static_assert(::foundation::transfer::SendableBeside<TableLoan>
                  && ::foundation::transfer::SendableOwned<TableLoan>);
    static_assert(!::foundation::transfer::SendableBeside<decltype(kStaticTable.view())>);
}

// The body runs on a thread of its own beside the continuation, which runs on
// the calling thread at the same time.  Each waits for the other, so the call
// ends only if the two run at the same time.  The values of the two come
// back.  A refused option is the error of the call, and then neither runs.
void test_a_body_runs_beside_the_continuation() {
    WorkerCtx const ctx{eff::testing::bg()};
    Atomic<bool> has_body_arrived{false};
    Atomic<bool> has_continuation_arrived{false};
    auto body = [&has_body_arrived, &has_continuation_arrived]() noexcept {
        has_body_arrived.store_release(true);
        while (!has_continuation_arrived.load_acquire())
            CRUCIBLE_SPIN_PAUSE;
        return !is_main_thread;
    };
    auto continuation = [&has_body_arrived, &has_continuation_arrived]() noexcept {
        has_continuation_arrived.store_release(true);
        while (!has_body_arrived.load_acquire())
            CRUCIBLE_SPIN_PAUSE;
        return is_main_thread;
    };
    auto [was_body_off_main, was_continuation_on_main] =
        ::fixy::thread::run_beside(ctx, ThreadOptions{}, std::move(body), continuation)
            .expect("the door starts a thread beside the caller with the default options");
    CRUCIBLE_FATAL_INVARIANT(was_body_off_main && was_continuation_on_main);

    Atomic<bool> has_run{false};
    auto marks = [&has_run]() noexcept { has_run.store_release(true); };
    auto also_marks = [&has_run]() noexcept { has_run.store_release(true); };
    static_assert(
        std::is_same_v<::fixy::thread::beside_values_t<WorkerCtx, TestSite, decltype(marks), decltype(also_marks)>,
                       ::foundation::core::Unit>);
    auto const refused = ::fixy::thread::run_beside(ctx, ThreadOptions{.guard_bytes = 0}, std::move(marks), also_marks);
    CRUCIBLE_FATAL_INVARIANT(refused.err().value_or(Errno::eperm) == Errno::einval);
    CRUCIBLE_FATAL_INVARIANT(!has_run.load_acquire());
}

// The counted form starts one thread for each index, and each calls the one
// body with its index.  The continuation waits until each body arrived, so
// the call ends only if the bodies run beside it.  A count of zero runs the
// continuation alone, and a refused option runs nothing.
void test_each_index_runs_beside_the_continuation() {
    WorkerCtx const ctx{eff::testing::bg()};
    Atomic<std::uint32_t> arrived{0};
    Atomic<std::uint32_t> index_sum{0};
    Atomic<bool> ran_on_main{false};
    auto body = [&arrived, &index_sum, &ran_on_main](::fixy::thread::BesideIndex index) noexcept {
        static_cast<void>(index_sum.fetch_add_acq_rel(index.raw()));
        if (is_main_thread) ran_on_main.store_release(true);
        static_cast<void>(arrived.fetch_add_acq_rel(1));
    };
    auto waits_for_three = [&arrived]() noexcept {
        while (arrived.load_acquire() < 3)
            CRUCIBLE_SPIN_PAUSE;
        return is_main_thread;
    };
    using Count = ::fixy::thread::BesideCount<4>;
    bool const was_continuation_on_main =
        ::fixy::thread::run_beside_each(ctx, ThreadOptions{}, Count::check(3).expect("3 is at most 4"), body,
                                        waits_for_three)
            .expect("the door starts three threads beside the caller with the default options");
    CRUCIBLE_FATAL_INVARIANT(was_continuation_on_main);
    CRUCIBLE_FATAL_INVARIANT(index_sum.load_acquire() == 0 + 1 + 2);
    CRUCIBLE_FATAL_INVARIANT(!ran_on_main.load_acquire());

    Atomic<bool> has_continued{false};
    auto marks = [&has_continued]() noexcept { has_continued.store_release(true); };
    ::fixy::thread::run_beside_each(ctx, ThreadOptions{}, Count::check(0).expect("0 is at most 4"), body, marks)
        .expect("a count of zero starts no thread");
    CRUCIBLE_FATAL_INVARIANT(has_continued.load_acquire() && arrived.load_acquire() == 3);

    Atomic<bool> has_refused_run{false};
    auto refused_mark = [&has_refused_run]() noexcept { has_refused_run.store_release(true); };
    auto const refused = ::fixy::thread::run_beside_each(ctx, ThreadOptions{.guard_bytes = 0},
                                                         Count::check(2).expect("2 is at most 4"), body, refused_mark);
    CRUCIBLE_FATAL_INVARIANT(refused.err().value_or(Errno::eperm) == Errno::einval);
    CRUCIBLE_FATAL_INVARIANT(!has_refused_run.load_acquire() && arrived.load_acquire() == 3);
}

// A bound above padded_list_limit: the frame of an index holds no padding
// byte, so the door holds 225 frames, and 224 threads each run their index.
// A pool runs one worker for each CPU of a host, and a host has more than 63.
void test_a_count_past_the_padded_list_limit_runs_each_index() {
    constexpr std::uint32_t kThreads = 224;
    WorkerCtx const ctx{eff::testing::bg()};
    Atomic<std::uint32_t> arrived{0};
    Atomic<std::uint64_t> index_sum{0};
    auto body = [&arrived, &index_sum](::fixy::thread::BesideIndex index) noexcept {
        static_cast<void>(index_sum.fetch_add_acq_rel(index.raw()));
        static_cast<void>(arrived.fetch_add_acq_rel(1));
    };
    auto waits_for_each = [&arrived]() noexcept {
        while (arrived.load_acquire() < kThreads)
            CRUCIBLE_SPIN_PAUSE;
    };
    using Count = ::fixy::thread::BesideCount<kThreads>;
    ::fixy::thread::run_beside_each(ctx, ThreadOptions{}, Count::check(kThreads).expect("224 is at most 224"), body,
                                    waits_for_each)
        .expect("the door starts 224 threads beside the caller");
    CRUCIBLE_FATAL_INVARIANT(arrived.load_acquire() == kThreads);
    CRUCIBLE_FATAL_INVARIANT(index_sum.load_acquire() == std::uint64_t{kThreads} * (kThreads - 1) / 2);
}

// The default options: a stack of 8 MiB, a guard of at least 4 KiB, the
// name and the CPUs of the thread that starts the thread.
void test_default_options() {
    ThreadFacts const main_facts = read_calling_thread_facts();
    auto worker = []() noexcept { return read_calling_thread_facts(); };
    auto [worker_facts] = ::fixy::thread::run_joined(WorkerCtx{eff::testing::bg()}, ThreadOptions{}, std::move(worker))
                              .expect("the door starts a thread with the default options");
    CRUCIBLE_FATAL_INVARIANT(worker_facts.stack_bytes == ::fixy::thread::default_stack_bytes);
    CRUCIBLE_FATAL_INVARIANT(worker_facts.guard_bytes >= ::fixy::thread::default_guard_bytes);
    CRUCIBLE_FATAL_INVARIANT(have_same_name(worker_facts, main_facts));
    CRUCIBLE_FATAL_INVARIANT(worker_facts.cpu_count == main_facts.cpu_count);
    CRUCIBLE_FATAL_INVARIANT(worker_facts.first_cpu == main_facts.first_cpu);
}

// Each thread of the door has the least timer slack, and the thread that starts it keeps its
// own.  Linux gives the first thread of a process a slack of 50 microseconds, or the one of
// the thread that started the process.
void test_each_thread_has_the_least_timer_slack() {
    std::uint64_t const own_slack = read_calling_thread_facts().timer_slack_nanos;
    auto first = []() noexcept { return read_calling_thread_facts(); };
    auto second = []() noexcept { return read_calling_thread_facts(); };
    auto [first_facts, second_facts] =
        ::fixy::thread::run_joined(WorkerCtx{eff::testing::bg()}, ThreadOptions{}, std::move(first), std::move(second))
            .expect("the door starts two threads with the default options");
    CRUCIBLE_FATAL_INVARIANT(first_facts.timer_slack_nanos == ::foundation::os::kLeastTimerSlackNanos);
    CRUCIBLE_FATAL_INVARIANT(second_facts.timer_slack_nanos == ::foundation::os::kLeastTimerSlackNanos);
    CRUCIBLE_FATAL_INVARIANT(read_calling_thread_facts().timer_slack_nanos == own_slack);
}

// The facts of a thread that the options below started.
void expect_probe_options(ThreadFacts const& facts, ThreadOptions const& options, ThreadFacts const& main_facts) {
    ThreadFacts expected_name{};
    expected_name.name_low = 0x6f772d65626f7270ULL;  // "probe-wo"
    expected_name.name_high = 0x0000000072656b72ULL;  // "rker"
    CRUCIBLE_FATAL_INVARIANT(facts.stack_bytes == options.stack_bytes);
    CRUCIBLE_FATAL_INVARIANT(facts.guard_bytes == options.guard_bytes);
    CRUCIBLE_FATAL_INVARIANT(have_same_name(facts, expected_name));
    CRUCIBLE_FATAL_INVARIANT(facts.cpu_count == 1);
    CRUCIBLE_FATAL_INVARIANT(facts.first_cpu == main_facts.first_cpu);
}

// Each option reaches each thread of the call.
void test_each_option_reaches_each_thread() {
    ThreadFacts const main_facts = read_calling_thread_facts();
    CRUCIBLE_FATAL_INVARIANT(main_facts.cpu_count > 0);
    ThreadOptions const options{
        .stack_bytes = std::size_t{1} << 20,
        .guard_bytes = std::size_t{64} << 10,
        .name = "probe-worker",
        .affinity = AffinityMask::single(static_cast<std::uint16_t>(main_facts.first_cpu)),
    };
    auto first = []() noexcept { return read_calling_thread_facts(); };
    auto second = []() noexcept { return read_calling_thread_facts(); };
    auto [first_facts, second_facts] =
        ::fixy::thread::run_joined(WorkerCtx{eff::testing::bg()}, options, std::move(first), std::move(second))
            .expect("the door starts two threads with the probe options");
    expect_probe_options(first_facts, options, main_facts);
    expect_probe_options(second_facts, options, main_facts);

    // The thread beside the caller takes each option too, the name as well.
    auto beside = []() noexcept { return read_calling_thread_facts(); };
    auto waits_for_nothing = []() noexcept {};
    auto [beside_facts, continued] =
        ::fixy::thread::run_beside(WorkerCtx{eff::testing::bg()}, options, std::move(beside), waits_for_nothing)
            .expect("the door starts a thread beside the caller with the probe options");
    static_cast<void>(continued);
    expect_probe_options(beside_facts, options, main_facts);
}

// The stages of a named pipeline chain, so each handle names one channel.
// The working set is past each private cache, so the pipeline starts one
// thread for each stage.
struct NamedStageChannel {};

struct NamedStageConsumer {
    using channel_type = NamedStageChannel;
    static constexpr std::size_t per_call_working_set = std::size_t{64} << 20;
    static constexpr std::size_t channel_capacity = 0;
    [[nodiscard]] ::foundation::core::Option<int> try_pop() noexcept {
        return ::foundation::core::Option<int>::some(1);
    }
};

struct NamedStageProducer {
    using channel_type = NamedStageChannel;
    static constexpr std::size_t per_call_working_set = std::size_t{64} << 20;
    static constexpr std::size_t channel_capacity = 0;
    [[nodiscard]] bool try_push(int const&) noexcept { return true; }
};

// The facts of the thread of each stage.  Each stage writes only its own
// element, and the join of the run orders the writes before the reads.
::foundation::core::FixedArray<ThreadFacts, 2> named_stage_facts{};

template <std::size_t Stage>
void read_facts_of_stage(NamedStageConsumer&&, NamedStageProducer&&) noexcept {
    named_stage_facts.set(::foundation::core::index<Stage>(), read_calling_thread_facts());
}

// Each stage thread of a pipeline takes the name that the run gives it, and a
// stage with an empty name keeps the name of the thread that runs the
// pipeline.  The thread door keeps the name of a task that has one, and the
// name of the options goes only to a task with no name.
void test_each_stage_takes_its_name() {
    WorkerCtx const ctx{eff::testing::bg()};
    auto pipeline = ::fixy::concurrent::mint_pipeline(
        ctx, ::fixy::concurrent::mint_stage<&read_facts_of_stage<0>>(ctx, NamedStageConsumer{}, NamedStageProducer{}),
        ::fixy::concurrent::mint_stage<&read_facts_of_stage<1>>(ctx, NamedStageConsumer{}, NamedStageProducer{}));
    CRUCIBLE_FATAL_INVARIANT(!pipeline.will_run_inline());
    typename decltype(pipeline)::thread_names_type const names{::fixy::thread::ThreadName{"own-name"},
                                                               ::fixy::thread::ThreadName{}};
    CRUCIBLE_FATAL_INVARIANT(std::move(pipeline).run(ctx, names).is_ok());
    ThreadFacts expected_own{};
    expected_own.name_low = 0x656d616e2d6e776fULL;  // "own-name"
    CRUCIBLE_FATAL_INVARIANT(have_same_name(named_stage_facts.at(::foundation::core::index<0>()), expected_own));
    CRUCIBLE_FATAL_INVARIANT(
        have_same_name(named_stage_facts.at(::foundation::core::index<1>()), read_calling_thread_facts()));
}

// Under OneCpuEach the thread of the task k takes only the CPU k of the mask,
// modulo the count of its CPUs.  Three tasks on a mask of two CPUs take the
// first CPU, the second CPU and the first CPU again, each as a mask of one CPU.
// On isolated CPUs, threads with a mask of several CPUs all stay on the CPU of
// the thread that starts them, so this placement is the way to run them on
// more than one CPU.
void test_one_cpu_each() {
    ThreadFacts const main_facts = read_calling_thread_facts();
    if (main_facts.cpu_count < 2) return;
    auto const first = static_cast<std::uint16_t>(main_facts.first_cpu);
    auto const second = static_cast<std::uint16_t>(main_facts.second_cpu);
    ThreadOptions const options{
        .affinity = ::foundation::algebra::lattices::AffinityLattice::join(AffinityMask::single(first),
                                                                           AffinityMask::single(second)),
        .placement = ::fixy::thread::ThreadPlacement::OneCpuEach,
    };
    auto first_task = []() noexcept { return read_calling_thread_facts(); };
    auto second_task = []() noexcept { return read_calling_thread_facts(); };
    auto third_task = []() noexcept { return read_calling_thread_facts(); };
    auto [first_facts, second_facts, third_facts] =
        ::fixy::thread::run_joined(WorkerCtx{eff::testing::bg()}, options, std::move(first_task),
                                   std::move(second_task), std::move(third_task))
            .expect("the door starts three threads, one on each CPU");
    CRUCIBLE_FATAL_INVARIANT(first_facts.cpu_count == 1 && second_facts.cpu_count == 1 && third_facts.cpu_count == 1);
    CRUCIBLE_FATAL_INVARIANT(first_facts.first_cpu == first);
    CRUCIBLE_FATAL_INVARIANT(second_facts.first_cpu == second);
    CRUCIBLE_FATAL_INVARIANT(third_facts.first_cpu == first);

    // SharedMask gives each thread both CPUs.
    ThreadOptions const shared{.affinity = options.affinity};
    auto shared_task = []() noexcept { return read_calling_thread_facts(); };
    auto [shared_facts] = ::fixy::thread::run_joined(WorkerCtx{eff::testing::bg()}, shared, std::move(shared_task))
                              .expect("the door starts a thread on the shared mask");
    CRUCIBLE_FATAL_INVARIANT(shared_facts.cpu_count == 2);
}

// An option that is not valid is the error of the call, and no thread of
// the call runs.
void test_refused_option_runs_no_thread() {
    Atomic<bool> has_run{false};
    auto body = [&]() noexcept { has_run.store_release(true); };

    ThreadOptions const no_guard{.guard_bytes = 0};
    auto const refused_guard = ::fixy::thread::run_joined(WorkerCtx{eff::testing::bg()}, no_guard, auto{body});
    CRUCIBLE_FATAL_INVARIANT(refused_guard.is_err());
    CRUCIBLE_FATAL_INVARIANT(refused_guard.err().value_or(Errno::eperm) == Errno::einval);

    ThreadOptions const small_stack{.stack_bytes = 1};
    auto const refused_stack = ::fixy::thread::run_joined(WorkerCtx{eff::testing::bg()}, small_stack, auto{body});
    CRUCIBLE_FATAL_INVARIANT(refused_stack.err().value_or(Errno::eperm) == Errno::einval);

    // The last CPU of a mask is past each CPU of the host, so the kernel
    // refuses the CPUs of the new thread.
    ThreadOptions const no_usable_cpu{.affinity = AffinityMask::single(AffinityMask::kMaxCore)};
    auto const refused_cpus = ::fixy::thread::run_joined(WorkerCtx{eff::testing::bg()}, no_usable_cpu, std::move(body));
    CRUCIBLE_FATAL_INVARIANT(refused_cpus.err().value_or(Errno::eperm) == Errno::einval);

    CRUCIBLE_FATAL_INVARIANT(!has_run.load_acquire());
}

// True when run_joined takes a body of the type that the caller names as an
// lvalue.
template <typename Body>
concept JoinsAnLvalueBody =
    requires(WorkerCtx const& ctx, Body& body) { ::fixy::thread::run_joined(ctx, ThreadOptions{}, body); };

// The door moves each body into its own frame, so two copies of one mutable
// body are two objects, and each thread writes the capture of its own copy.
// An lvalue body does not compile: neg_thread_run_joined_one_body_two_times.
void test_each_body_is_an_object_of_the_door() {
    WorkerCtx const ctx{eff::testing::bg()};
    auto counting = [calls = std::uint32_t{0}]() mutable noexcept {
        calls += 1;
        return calls;
    };
    auto [first_calls, second_calls] = ::fixy::thread::run_joined(ctx, ThreadOptions{}, auto{counting}, auto{counting})
                                           .expect("the door starts two copies of one body");
    CRUCIBLE_FATAL_INVARIANT(first_calls == 1 && second_calls == 1);
    static_assert(!JoinsAnLvalueBody<decltype(counting)>);
}

// A linear value of the test, which a body moves out of its capture.
class[[= ::foundation::linear::linear{}]] LinearToken {
public:
    constexpr explicit LinearToken(std::uint32_t value) noexcept : value_{value} {}
    LinearToken(LinearToken const&) = delete("a linear token has one owner");
    LinearToken& operator=(LinearToken const&) = delete("a linear token has one owner");
    constexpr LinearToken(LinearToken&&) noexcept = default;
    constexpr LinearToken& operator=(LinearToken&&) noexcept = default;
    constexpr ~LinearToken() = default;

    [[nodiscard]] constexpr std::uint32_t consume() && noexcept { return value_; }

private:
    std::uint32_t value_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// A body can move a linear capture out, because the thread of the body calls
// it one time as an rvalue, and the frame of the door owns it.
void test_a_body_moves_a_linear_capture_out() {
    WorkerCtx const ctx{eff::testing::bg()};
    auto joined = [owned = LinearToken{5}]() mutable noexcept { return std::move(owned).consume(); };
    auto [joined_value] = ::fixy::thread::run_joined(ctx, ThreadOptions{}, std::move(joined))
                              .expect("the door starts a body that moves its capture out");
    CRUCIBLE_FATAL_INVARIANT(joined_value == 5);
    auto beside = [owned = LinearToken{6}]() mutable noexcept { return std::move(owned).consume(); };
    auto waits = []() noexcept {};
    auto [beside_value, continued] = ::fixy::thread::run_beside(ctx, ThreadOptions{}, std::move(beside), waits)
                                         .expect("the door starts a body beside the caller that moves its capture out");
    static_assert(std::is_same_v<decltype(continued), ::foundation::core::Unit>);
    CRUCIBLE_FATAL_INVARIANT(beside_value == 6);
}

// A refused start of a body that holds a linear value gives the body and the
// continuation back in the error, so no door drops the value.  The caller
// starts the body again with the default options, and the body consumes its
// token there.  A second refusal ends the body that comes back through
// end_unrun_body, with its reason.
void test_a_refused_start_gives_a_linear_body_back() {
    WorkerCtx const ctx{eff::testing::bg()};
    auto waits = []() noexcept {};
    using Values = ::foundation::core::Record<std::uint32_t, ::foundation::core::Unit>;
    auto restarted = [owned = LinearToken{7}]() mutable noexcept { return std::move(owned).consume(); };
    using Restarted = ::fixy::thread::RefusedStart<decltype(restarted), decltype(waits)>;
    auto first = ::fixy::thread::run_beside(ctx, ThreadOptions{.guard_bytes = 0}, std::move(restarted), waits);
    std::uint32_t const restarted_value = std::move(first).match(
        [](Values) noexcept -> std::uint32_t { ::foundation::core::fatal("the door refuses a guard of zero bytes"); },
        [&ctx](Restarted refusal) noexcept -> std::uint32_t {
            CRUCIBLE_FATAL_INVARIANT(refusal.error == Errno::einval);
            auto [body, continuation] = std::move(refusal.parts);
            auto [value, continued] = ::fixy::thread::run_beside(ctx, ThreadOptions{}, std::move(body), continuation)
                                          .expect("the door starts the body that came back with the default options");
            static_cast<void>(continued);
            return value;
        });
    CRUCIBLE_FATAL_INVARIANT(restarted_value == 7);

    auto ended = [owned = LinearToken{8}]() mutable noexcept { return std::move(owned).consume(); };
    using Ended = ::fixy::thread::RefusedStart<decltype(ended), decltype(waits)>;
    auto second = ::fixy::thread::run_beside(ctx, ThreadOptions{.guard_bytes = 0}, std::move(ended), waits);
    Errno const ended_error = std::move(second).match(
        [](Values) noexcept -> Errno { ::foundation::core::fatal("the door refuses a guard of zero bytes"); },
        [](Ended refusal) noexcept -> Errno {
            auto [body, continuation] = std::move(refusal.parts);
            ::foundation::linear::end_unrun_body(std::move(body), ::foundation::linear::UnrunReason::refusal_test);
            static_cast<void>(continuation);
            return refusal.error;
        });
    CRUCIBLE_FATAL_INVARIANT(ended_error == Errno::einval);
}

// The exit code of the probe child on a host that ignores the limit, and the
// range that the probe reserves.
constexpr std::uint8_t kLimitIgnored = 3;
constexpr std::size_t kProbeReserve = std::size_t{4} << 20;

// True when the host ignores a limit of the address space.  A child sets its
// limit to zero through the C library, and a reserve of a small range then
// fails on a host that honors the limit.
[[nodiscard]] bool host_ignores_the_limit() {
    auto const probe = [] noexcept {
        CRUCIBLE_FATAL_INVARIANT(limit_address_space_to_zero());
        auto const reserved = ::foundation::os::reserve(::foundation::core::ByteCount{kProbeReserve},
                                                        ::foundation::os::ReserveAlignment::page);
        if (reserved.is_ok()) ::fixy::process::exit_now(kTestRunner, kLimitIgnored);
    };
    ::fixy::process::Child child =
        ::fixy::process::spawn_child(kTestRunner, probe).expect("the test starts the probe child");
    ::fixy::process::ChildReport const report =
        ::fixy::process::wait(std::move(child)).expect("the test waits for the probe child");
    CRUCIBLE_FATAL_INVARIANT(report.is_exit_with(0) || report.is_exit_with(kLimitIgnored));
    return report.is_exit_with(kLimitIgnored);
}

// A start that fails after other threads of the call started gives the
// error of the start and each body back, and no body runs.  The child limits
// its address space so that two stacks of 1 GiB fit and the third does not,
// so the third start of four fails with EAGAIN.  Each body holds a linear
// token, so the error is a RefusedStart with the four bodies, and the child
// ends each one through end_unrun_body.  The child then ends with the text
// that the parent expects.  A door that ends the process at the failed start
// gives a different text, and the test fails.
//
// The case first probes the host.  qemu-user takes a limit of the address
// space of its guest with no error and ignores it, because the limit would
// also hold for qemu, so each of the four starts would pass there.  On such a
// host the case writes its skip line.
void test_a_partial_start_gives_each_body_back() {
    if (host_ignores_the_limit()) {
        ::fixy::check::pass(kTestRunner, "  [skipped] the host ignores a limit of the address space\n");
        return;
    }
    ::fixy::check::expect_dies(
        kTestRunner,
        [] noexcept {
            if (!limit_address_space(std::size_t{5} << 29)) {
                ::foundation::core::fatal("the kernel refused the limit of the address space");
            }
            WorkerCtx const ctx{eff::testing::bg()};
            Atomic<std::uint32_t> runs{0};
            auto const body_of = [&runs](std::uint32_t value) noexcept {
                return [owned = LinearToken{value}, &runs]() mutable noexcept {
                    static_cast<void>(runs.fetch_add_acq_rel(1));
                    return std::move(owned).consume();
                };
            };
            auto first = body_of(1);
            auto second = body_of(2);
            auto third = body_of(3);
            auto fourth = body_of(4);
            using Refused =
                ::fixy::thread::RefusedStart<decltype(first), decltype(second), decltype(third), decltype(fourth)>;
            using Values = ::foundation::core::Record<std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t>;
            ThreadOptions const large_stacks{.stack_bytes = std::size_t{1} << 30};
            auto started = ::fixy::thread::run_joined(ctx, large_stacks, std::move(first), std::move(second),
                                                      std::move(third), std::move(fourth));
            Errno const error = std::move(started).match(
                [](Values) noexcept -> Errno { ::foundation::core::fatal("each of the four threads started"); },
                [](Refused refusal) noexcept -> Errno {
                    auto [one, two, three, four] = std::move(refusal.parts);
                    ::foundation::linear::end_unrun_body(std::move(one),
                                                         ::foundation::linear::UnrunReason::refusal_test);
                    ::foundation::linear::end_unrun_body(std::move(two),
                                                         ::foundation::linear::UnrunReason::refusal_test);
                    ::foundation::linear::end_unrun_body(std::move(three),
                                                         ::foundation::linear::UnrunReason::refusal_test);
                    ::foundation::linear::end_unrun_body(std::move(four),
                                                         ::foundation::linear::UnrunReason::refusal_test);
                    return refusal.error;
                });
            CRUCIBLE_FATAL_INVARIANT(error == Errno::eagain);
            CRUCIBLE_FATAL_INVARIANT(runs.load_acquire() == 0);
            ::foundation::core::fatal("the partial start gave each body back, and no body ran");
        },
        ::foundation::core::TextView{"the partial start gave each body back, and no body ran"});
}

// The policy word of sched_getattr for a policy of foundation/os/SchedWords.h.
[[nodiscard]] constexpr std::uint32_t policy_word(int policy) noexcept {
    return ::fixy::wrapping_narrow<std::uint32_t>(policy);
}

constexpr std::uint32_t kPolicyOther = policy_word(::foundation::os::kSchedNormal);
constexpr std::uint32_t kPolicyFifo = policy_word(::foundation::os::kSchedFifo);
constexpr std::uint32_t kPolicyBatch = policy_word(::foundation::os::kSchedBatch);
constexpr std::uint32_t kPolicyIdle = policy_word(::foundation::os::kSchedIdle);

// The keys of the scheduling doors, from the grant set of the tests.
constexpr auto kGetAttr = crucible::test::door_key_v<crucible::test::DoorCall::sched_getattr>;
constexpr auto kSetAttr = crucible::test::door_key_v<crucible::test::DoorCall::sched_setattr>;
constexpr auto kReadAffinity = crucible::test::door_key_v<crucible::test::DoorCall::sched_getaffinity>;
constexpr auto kSetAffinity = crucible::test::door_key_v<crucible::test::DoorCall::sched_setaffinity>;

// The policy word of the calling thread, as the scheduling door reads it.
template <class Ctx>
[[nodiscard]] std::uint32_t policy_of_calling_thread(Ctx const& ctx) noexcept {
    return ::fixy::sched::read_sched_attributes(ctx, kGetAttr)
        .expect("the thread reads its scheduling attributes")
        .policy;
}

// Sets the policy of the calling thread, with the priority of a real-time
// policy and zero for each other policy.  The error of the kernel, or Unit.
[[nodiscard]] ::fixy::Result<::fixy::Unit, Errno>
set_policy_of_calling_thread(WorkerCtx const& ctx, std::uint32_t policy, std::uint32_t priority) noexcept {
    ::foundation::os::KernelSchedAttr attributes{};
    attributes.policy = policy;
    attributes.priority = priority;
    return ::fixy::sched::apply_sched_attributes(ctx, kSetAttr, attributes);
}

// The start policy of each policy word of a starter: a real-time word gives
// SCHED_OTHER, and each other word keeps the policy of the starter.
void test_the_start_policy_of_each_starter_policy() {
    using ::fixy::thread::start_policy_of;
    using ::fixy::thread::StartPolicy;
    namespace os = ::foundation::os;
    CRUCIBLE_FATAL_INVARIANT(start_policy_of(kPolicyFifo) == StartPolicy::ordinary);
    CRUCIBLE_FATAL_INVARIANT(start_policy_of(policy_word(os::kSchedRoundRobin)) == StartPolicy::ordinary);
    CRUCIBLE_FATAL_INVARIANT(start_policy_of(kPolicyOther) == StartPolicy::inherit);
    CRUCIBLE_FATAL_INVARIANT(start_policy_of(kPolicyBatch) == StartPolicy::inherit);
    CRUCIBLE_FATAL_INVARIANT(start_policy_of(kPolicyIdle) == StartPolicy::inherit);
    CRUCIBLE_FATAL_INVARIANT(start_policy_of(policy_word(os::kSchedDeadline)) == StartPolicy::inherit);
}

// The exit code of a child whose host gives no real-time policy.
constexpr std::uint8_t kNoRealTimeRight = 77;

// The longest wait for a child of the tests of the policy.  A start that the
// spin of a real-time thread holds never ends, and the limit ends the child.
constexpr ::fixy::process::WaitLimit kPolicyChildLimit{30000};

// Runs body in a child process with a limit, and gives its report.
template <class Body>
[[nodiscard]] ::fixy::process::ChildReport run_policy_child(Body&& body) noexcept {
    return ::fixy::process::spawn_child(kTestRunner, static_cast<Body&&>(body))
        .and_then([](::fixy::process::Child child) noexcept {
            return ::fixy::process::wait_within(std::move(child), kPolicyChildLimit);
        })
        .expect("the child door starts and collects the child of a policy test");
}

// Four threads that a pinned SCHED_FIFO starter starts on its one CPU each
// read SCHED_OTHER, and the start ends.  A new thread that took the policy
// of its starter would read SCHED_FIFO, and its spin at the start gate could
// hold the CPU of the starter.  A host that gives the process no real-time
// policy runs no such start, and the child gives kNoRealTimeRight.
void test_a_real_time_starter_starts_ordinary_threads() {
    ::fixy::process::ChildReport const report = run_policy_child([] noexcept {
        WorkerCtx const ctx{eff::testing::bg()};
        if (set_policy_of_calling_thread(ctx, kPolicyFifo, 1).is_err()) {
            ::fixy::process::exit_now(kTestRunner, kNoRealTimeRight);
        }
        AffinityMask const allowed =
            ::fixy::sched::read_affinity(ctx, kReadAffinity).expect("the starter reads its CPUs");
        // The child ends after the start, so the prior mask needs no restore.
        ::fixy::sched::PriorAffinity const prior =
            ::fixy::sched::apply_affinity_to_cpu(ctx, kReadAffinity, kSetAffinity,
                                                 allowed.first().expect("the starter has a CPU"))
                .expect("the kernel pins the starter to one CPU");
        CRUCIBLE_FATAL_INVARIANT(prior.is_held());
        auto const read_policy = [](auto const& body_ctx) noexcept { return policy_of_calling_thread(body_ctx); };
        auto [first, second, third, fourth] =
            ::fixy::thread::run_joined(ctx, ThreadOptions{}, auto{read_policy}, auto{read_policy}, auto{read_policy},
                                       auto{read_policy})
                .expect("a SCHED_FIFO starter starts four threads");
        bool const is_ordinary =
            first == kPolicyOther && second == kPolicyOther && third == kPolicyOther && fourth == kPolicyOther;
        ::fixy::process::exit_now(kTestRunner, is_ordinary ? std::uint8_t{0} : std::uint8_t{1});
    });
    if (report.is_exit_with(kNoRealTimeRight)) {
        ::fixy::report(::fixy::Sink::Err, "the host gives no real-time policy: the SCHED_FIFO start is not run\n");
        return;
    }
    CRUCIBLE_FATAL_INVARIANT(!report.is_ended_at_limit());
    CRUCIBLE_FATAL_INVARIANT(report.is_exit_with(0));
}

// A starter of the policy, which needs no right, starts two threads of that
// policy.
void expect_starter_keeps_policy(std::uint32_t policy) {
    ::fixy::process::ChildReport const report = run_policy_child([policy] noexcept {
        WorkerCtx const ctx{eff::testing::bg()};
        set_policy_of_calling_thread(ctx, policy, 0).expect("the kernel takes a policy that needs no right");
        auto const read_policy = [](auto const& body_ctx) noexcept { return policy_of_calling_thread(body_ctx); };
        auto [first, second] = ::fixy::thread::run_joined(ctx, ThreadOptions{}, auto{read_policy}, auto{read_policy})
                                   .expect("a starter of an ordinary policy starts two threads");
        bool const is_kept = first == policy && second == policy;
        ::fixy::process::exit_now(kTestRunner, is_kept ? std::uint8_t{0} : std::uint8_t{1});
    });
    CRUCIBLE_FATAL_INVARIANT(!report.is_ended_at_limit());
    CRUCIBLE_FATAL_INVARIANT(report.is_exit_with(0));
}

// A starter of SCHED_BATCH or SCHED_IDLE starts threads of its own policy.
// The kernel refuses an unprivileged move from SCHED_IDLE to SCHED_OTHER, so
// a door that gave each new thread SCHED_OTHER would refuse each start of an
// idle starter.
void test_an_ordinary_starter_keeps_its_policy() {
    expect_starter_keeps_policy(kPolicyBatch);
    expect_starter_keeps_policy(kPolicyIdle);
}

// The rounds of each case of the tail of a thread.  A probe of a join that
// returned at the end of the body found the tail of the thread in most rounds.
constexpr std::uint32_t kTailRounds = 64;

// The destructors of a thread have ended when its join returns, because the
// join waits for the tail of the thread (the end of a thread of
// fixy/os/ThreadTasks.h).  So ThreadSanitizer counts one thread at a fork
// right after the join.  Each child starts a thread.  The sanitizer ends that
// start with the exit code 66 in the child of a process where it counted two
// threads at the fork.
void test_a_fork_after_a_join_holds_no_ended_thread() {
    for (std::uint32_t round = 0; round < kTailRounds; ++round) {
        CRUCIBLE_FATAL_INVARIANT(
            ::fixy::thread::run_joined(WorkerCtx{eff::testing::bg()}, ThreadOptions{}, []() noexcept {}).is_ok());
        ::fixy::process::ChildReport const report = run_policy_child([] noexcept {
            bool const is_started =
                ::fixy::thread::run_joined(WorkerCtx{eff::testing::bg()}, ThreadOptions{}, []() noexcept {}).is_ok();
            ::fixy::process::exit_now(kTestRunner, is_started ? std::uint8_t{0} : std::uint8_t{1});
        });
        CRUCIBLE_FATAL_INVARIANT(!report.is_ended_at_limit());
        CRUCIBLE_FATAL_INVARIANT(report.is_exit_with(0));
    }
}

// The rounds of the case of the stack of a joined thread.  A probe of a join
// that returned at the end of the body ran 2 % of its rounds on a stack other than
// the stack of the round before.
constexpr std::uint32_t kStackRounds = 1024;

// A join returns after the kernel cleared the thread id of the thread (the
// end of a thread of fixy/os/ThreadTasks.h), so its stack is free in the
// stack cache of glibc at the next start.  So each round runs its body on the
// stack of the round before.  The case reads a policy of glibc, not a rule of
// the base: the join puts the stack of the thread at the front of the stack
// cache (queue_stack), and pthread_create gives back the first free stack of
// its size there (get_cached_stack), where a stack is free only after the
// kernel cleared the thread id of its thread.  A glibc with another policy
// of the cache fails this case for that cause.
void test_a_join_frees_the_stack_for_the_next_start() {
    std::uint64_t first_frame = 0;
    for (std::uint32_t round = 0; round < kStackRounds; ++round) {
        auto [frame] = ::fixy::thread::run_joined(WorkerCtx{eff::testing::bg()}, ThreadOptions{}, []() noexcept {
                           return frame_address();
                       }).expect("the host starts the thread of the round");
        if (round == 0) first_frame = frame;
        CRUCIBLE_FATAL_INVARIANT(frame == first_frame);
    }
}

}  // namespace

int main() {
    is_main_thread = true;
    test_each_body_runs_on_a_thread_of_its_own();
    test_a_body_takes_the_context_of_its_thread();
    test_each_body_gives_its_value();
    test_a_body_gives_a_loan_of_an_outer_call();
    test_bodies_take_loans_of_the_process();
    test_a_body_runs_beside_the_continuation();
    test_each_index_runs_beside_the_continuation();
    test_a_count_past_the_padded_list_limit_runs_each_index();
    test_default_options();
    test_each_thread_has_the_least_timer_slack();
    test_each_option_reaches_each_thread();
    test_each_stage_takes_its_name();
    test_one_cpu_each();
    test_refused_option_runs_no_thread();
    test_each_body_is_an_object_of_the_door();
    test_a_body_moves_a_linear_capture_out();
    test_a_refused_start_gives_a_linear_body_back();
    test_a_partial_start_gives_each_body_back();
    test_the_start_policy_of_each_starter_policy();
    test_a_real_time_starter_starts_ordinary_threads();
    test_an_ordinary_starter_keeps_its_policy();
    test_a_signal_after_the_end_of_a_signal_stack_runs_on_the_thread_stack();
    test_a_join_returns_after_the_slot_of_the_thread_is_free();
    test_starts_and_joins_past_the_count_of_the_slots();
    test_the_stacks_of_ended_threads_are_freed();
    if (!::crucible::test::kIsUnderEmulator) test_a_joiner_sleeps_through_a_slow_tail_and_a_cancellation();
    test_a_fork_after_a_join_holds_no_ended_thread();
    test_a_join_frees_the_stack_for_the_next_start();
    return 0;
}
