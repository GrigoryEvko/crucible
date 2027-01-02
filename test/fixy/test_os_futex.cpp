// Tests of the futex door of fixy/os/Futex.h: the end of each wait, the
// wakes, the wake at the address of a word, also of an ended or unmapped
// word, the deadline, a signal that reaches a thread that waits, a
// signal that ends a wait as interrupted, and a signal that ends a nap.  The
// tsan preset runs the same binary, and the signal test shows there that the
// route of the primitive marks a futex wait as a blocking call (THE
// SANITIZERS of foundation/os/Syscall.h).

#include <fixy/Core.h>
#include <fixy/os/Futex.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>

#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/effects/Capability.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/GuardedRegion.h>
#include <foundation/os/Syscall.h>
#include <foundation/os/WaitEngine.h>
#include <foundation/os/WakeWord.h>

#include <cstdint>

namespace {

// True when the test runs under the emulator of a cross build, qemu user mode
// (test/fixy/CMakeLists.txt sets the definition).
constexpr bool kIsUnderEmulator = CRUCIBLE_TEST_UNDER_EMULATOR != 0;

// The count of the runs of the handler of the signal test.  A store to an
// atomic word is safe in a handler.
constinit ::foundation::core::Atomic<std::uint32_t> handler_runs{0};

void record_the_signal(int) noexcept { static_cast<void>(handler_runs.fetch_add_acq_rel(1)); }

// The count of the runs of the handler of the interrupt test.
constinit ::foundation::core::Atomic<std::uint32_t> interrupt_runs{0};

void record_the_interrupt(int) noexcept { static_cast<void>(interrupt_runs.fetch_add_acq_rel(1)); }

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[signal-thread-waits]: a signal reaches a thread that waits in the futex door")
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace {

// Installs the handler of SIGUSR1 with SA_RESTART.  The kernel then starts a
// futex wait that the signal ends again, and the thread that waits does not
// return to its code until a wake.  The handler then runs only inside the
// wait.
[[nodiscard]] bool install_the_handler() noexcept {
    struct ::sigaction action{};
    action.sa_handler = record_the_signal;
    action.sa_flags = SA_RESTART;
    static_cast<void>(::sigemptyset(&action.sa_mask));
    return ::sigaction(SIGUSR1, &action, nullptr) == 0;
}

// The id of a thread is an unsigned long on x86_64 and aarch64, so it fits in
// a word of 64 bits.
[[nodiscard]] std::uint64_t calling_thread() noexcept { return ::pthread_self(); }

[[nodiscard]] bool send_the_signal(std::uint64_t thread) noexcept { return ::pthread_kill(thread, SIGUSR1) == 0; }

// Installs the handler of SIGUSR2 with no SA_RESTART.  A signal that ends a
// futex wait with no deadline then makes the wait give EINTR, and the kernel
// does not start the wait again.
[[nodiscard]] bool install_the_interrupting_handler() noexcept {
    struct ::sigaction action{};
    action.sa_handler = record_the_interrupt;
    action.sa_flags = 0;
    static_cast<void>(::sigemptyset(&action.sa_mask));
    return ::sigaction(SIGUSR2, &action, nullptr) == 0;
}

[[nodiscard]] bool send_the_interrupt(std::uint64_t thread) noexcept { return ::pthread_kill(thread, SIGUSR2) == 0; }

// The id of the calling thread for the kernel.
[[nodiscard]] std::uint64_t calling_thread_id() noexcept { return static_cast<std::uint64_t>(::gettid()); }

// True when the kernel reports the thread with the id THREAD_ID asleep in the
// futex system call.  The first field of /proc/self/task/ID/syscall is the
// number of the call in which the thread sleeps, and the file of a thread
// that runs holds "running".
[[nodiscard]] bool sleeps_in_futex(std::uint64_t thread_id) noexcept {
    char path[64] = "/proc/self/task/";
    std::size_t length = 16;
    char digits[24]{};
    std::size_t count = 0;
    do {
        digits[count] = static_cast<char>('0' + thread_id % 10U);
        ++count;
        thread_id /= 10U;
    } while (thread_id != 0U);
    while (count > 0) {
        --count;
        path[length] = digits[count];
        ++length;
    }
    __builtin_memcpy(path + length, "/syscall", 9);
    int const descriptor = ::open(path, O_RDONLY | O_CLOEXEC);
    if (descriptor < 0) return false;
    char text[64]{};
    long const read_count = ::read(descriptor, text, sizeof text - 1);
    static_cast<void>(::close(descriptor));
    if (read_count <= 0) return false;
    long number = 0;
    std::size_t index = 0;
    while (text[index] >= '0' && text[index] <= '9') {
        number = number * 10 + (text[index] - '0');
        ++index;
    }
    return index > 0 && text[index] == ' ' && number == SYS_futex;
}

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

namespace eff = ::foundation::effects;
namespace core = ::foundation::core;
namespace futex = ::fixy::futex;
using ::fixy::ClockSource_v;
using ::fixy::thread::ThreadOptions;
using futex::Deadline;
using futex::FutexWord;
using futex::WaitEnd;

using BlockCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

constexpr std::uint64_t kMillisecond = 1000000U;

// The deadline BOUND_NANOS after now.
[[nodiscard]] Deadline deadline_after(auto const& ctx, std::uint64_t bound_nanos) noexcept {
    auto const clock = ::fixy::time::mint_clock_reader<ClockSource_v::Monotonic>(ctx);
    return Deadline::after(clock, eff::extract_bare_from_ctx<eff::Effect::Nondet>(ctx), bound_nanos)
        .expect("the monotonic clock gives a reading");
}

// A word that does not hold the expected value ends the wait at once.
void test_a_changed_word_ends_the_wait() {
    BlockCtx const ctx{eff::testing::bg()};
    FutexWord word{5};
    WaitEnd const end = futex::wait(ctx, word, 0).expect("a wait on a word of the process is valid");
    CRUCIBLE_FATAL_INVARIANT(end == WaitEnd::word_changed);
}

// A wake with no waiter wakes no thread.
void test_a_wake_with_no_waiter_wakes_none() {
    BlockCtx const ctx{eff::testing::bg()};
    FutexWord word{0};
    CRUCIBLE_FATAL_INVARIANT(futex::wake_one(ctx, word).expect("a wake is valid") == 0);
    CRUCIBLE_FATAL_INVARIANT(futex::wake_all(ctx, word).expect("a wake is valid") == 0);
}

// A wait with a deadline ends when the clock passes the deadline.  A wait that
// the kernel ends with no cause waits again until the same deadline.
void expect_the_deadline_to_end_the_wait(auto const& ctx, Deadline const& deadline) {
    FutexWord word{0};
    WaitEnd end = WaitEnd::woken;
    while (end == WaitEnd::woken || end == WaitEnd::interrupted) {
        end = futex::wait(ctx, word, 0, core::Option<Deadline>::some(deadline)).expect("a timed wait is valid");
    }
    CRUCIBLE_FATAL_INVARIANT(end == WaitEnd::deadline_passed);
}

// A deadline of one millisecond ends the wait, and a deadline that has
// passed ends it at once.
void test_a_deadline_ends_the_wait() {
    BlockCtx const ctx{eff::testing::bg()};
    expect_the_deadline_to_end_the_wait(ctx, deadline_after(ctx, kMillisecond));
    expect_the_deadline_to_end_the_wait(ctx, deadline_after(ctx, 0));
}

// The two doors of a deadline read one clock, so the deadline of from_now lies
// between two of after with the same bound, and it ends a wait too.
void test_a_deadline_from_now_reads_the_same_clock() {
    BlockCtx const ctx{eff::testing::bg()};
    auto const nondet = eff::extract_bare_from_ctx<eff::Effect::Nondet>(ctx);
    Deadline const earlier = deadline_after(ctx, kMillisecond);
    Deadline const deadline = Deadline::from_now(nondet, kMillisecond).expect("the kernel gives the time");
    Deadline const later = deadline_after(ctx, kMillisecond);
    CRUCIBLE_FATAL_INVARIANT(earlier.nanoseconds() <= deadline.nanoseconds());
    CRUCIBLE_FATAL_INVARIANT(deadline.nanoseconds() <= later.nanoseconds());
    expect_the_deadline_to_end_the_wait(ctx, deadline);
    Deadline const last = Deadline::from_now(nondet, ~std::uint64_t{0}).expect("the kernel gives the time");
    CRUCIBLE_FATAL_INVARIANT(last.nanoseconds() == ~std::uint64_t{0});
}

// A waiter sleeps until a change of the word and a wake.  The change comes
// before the wake, so a wake before the sleep is not lost: the sleep then
// finds the changed word.
void test_a_wake_ends_the_wait() {
    BlockCtx const ctx{eff::testing::bg()};
    FutexWord word{0};
    core::Atomic<bool> is_waiter_done{false};
    auto waiter = [&](auto const& thread_ctx) noexcept {
        while (word.load_acquire() == 0) {
            static_cast<void>(futex::wait(thread_ctx, word, 0).expect("a wait on a word of the process is valid"));
        }
        is_waiter_done.store_release(true);
    };
    auto waker = [&](auto const& thread_ctx) noexcept {
        word.store_release(1);
        static_cast<void>(futex::wake_all(thread_ctx, word).expect("a wake is valid"));
    };
    CRUCIBLE_FATAL_INVARIANT(
        ::fixy::thread::run_joined(ctx, ThreadOptions{}, std::move(waiter), std::move(waker)).is_ok());
    CRUCIBLE_FATAL_INVARIANT(is_waiter_done.load_acquire());
}

// The states of the state word of the wake at an address.
enum class EndOfTest : std::uint32_t {
    running,
    ended,
};

// A waiter sleeps until the word changes and a wake at the address of the
// word, which the waker took before its write.
void test_a_wake_at_the_address_of_a_word_wakes_its_waiter() {
    BlockCtx const ctx{eff::testing::bg()};
    FutexWord word{0};
    core::Atomic<bool> is_waiter_done{false};
    auto waiter = [&](auto const& thread_ctx) noexcept {
        while (word.load_acquire() == 0) {
            static_cast<void>(futex::wait(thread_ctx, word, 0).expect("a wait on a word of the process is valid"));
        }
        is_waiter_done.store_release(true);
    };
    auto waker = [&](auto const& thread_ctx) noexcept {
        futex::WordAddress const address = futex::address_of_word(word);
        word.store_release(1);
        static_cast<void>(futex::wake_all_at(thread_ctx, address).expect("a wake is valid"));
    };
    CRUCIBLE_FATAL_INVARIANT(
        ::fixy::thread::run_joined(ctx, ThreadOptions{}, std::move(waiter), std::move(waker)).is_ok());
    CRUCIBLE_FATAL_INVARIANT(is_waiter_done.load_acquire());
}

// A wake at the address of a word that ended, also of a state word, and at
// an address whose map ended, wakes nobody and gives no error: the kernel
// reads no memory for a wake of a private futex.
void test_a_wake_at_an_ended_word_wakes_nobody() {
    BlockCtx const ctx{eff::testing::bg()};
    futex::WordAddress ended{0};
    {
        futex::StateWord<EndOfTest> const word{EndOfTest::running};
        ended = futex::address_of_word(word);
    }
    CRUCIBLE_FATAL_INVARIANT(futex::wake_one_at(ctx, ended).expect("a wake at an ended word is valid") == 0);
    std::uint64_t unmapped = 0;
    {
        ::foundation::os::GuardedRegion region =
            ::foundation::os::map_guarded_region(core::ByteCount{4096}).expect("the host maps one page for the test");
        unmapped = ::foundation::os::Word{static_cast<void const*>(region.data_mut())}.bits();
    }
    CRUCIBLE_FATAL_INVARIANT(
        futex::wake_all_at(ctx, futex::WordAddress{unmapped}).expect("a wake at an unmapped word is valid") == 0);
}

// A signal reaches a thread that waits with no deadline, and its handler
// runs during the wait.  The signaling thread gives the waiter 50 ms to
// start its wait first.  It then waits at most 10 s for the handler, and it
// wakes the waiter in each case, so a lost signal fails the test and does
// not hang it.
void test_a_signal_reaches_a_waiter() {
    CRUCIBLE_FATAL_INVARIANT(install_the_handler());
    BlockCtx const ctx{eff::testing::bg()};
    FutexWord word{0};
    core::Atomic<std::uint64_t> waiter_thread{0};
    core::Atomic<bool> was_handler_seen{false};
    auto waiter = [&](auto const& thread_ctx) noexcept {
        waiter_thread.store_release(calling_thread());
        while (word.load_acquire() == 0) {
            static_cast<void>(futex::wait(thread_ctx, word, 0).expect("a wait on a word of the process is valid"));
        }
    };
    auto signaler = [&](auto const& thread_ctx) noexcept {
        std::uint64_t thread = waiter_thread.load_acquire();
        while (thread == 0) {
            CRUCIBLE_SPIN_PAUSE;
            thread = waiter_thread.load_acquire();
        }
        expect_the_deadline_to_end_the_wait(thread_ctx, deadline_after(thread_ctx, 50 * kMillisecond));
        CRUCIBLE_FATAL_INVARIANT(send_the_signal(thread));
        for (int step = 0; step < 10000 && handler_runs.load_acquire() == 0; ++step) {
            static_cast<void>(futex::wait(thread_ctx, handler_runs, 0,
                                          core::Option<Deadline>::some(deadline_after(thread_ctx, kMillisecond)))
                                  .expect("a timed wait is valid"));
        }
        was_handler_seen.store_release(handler_runs.load_acquire() != 0);
        word.store_release(1);
        static_cast<void>(futex::wake_all(thread_ctx, word).expect("a wake is valid"));
    };
    CRUCIBLE_FATAL_INVARIANT(
        ::fixy::thread::run_joined(ctx, ThreadOptions{}, std::move(waiter), std::move(signaler)).is_ok());
    CRUCIBLE_FATAL_INVARIANT(was_handler_seen.load_acquire());
}

// A signal whose handler does not restart ends a wait with no deadline as
// interrupted.  A signal that is pending before the wait cannot do it: a
// blocked signal does not end the wait, and an unblocked one runs its handler
// before the wait starts.  So the signaling thread sends the signal only when
// the kernel reports the waiter asleep in the futex call.  No step waits for
// a time.  The count of the reads has a bound, so a fault fails the test and
// does not hang it.
void test_a_signal_interrupts_a_waiter() {
    CRUCIBLE_FATAL_INVARIANT(install_the_interrupting_handler());
    BlockCtx const ctx{eff::testing::bg()};
    FutexWord word{0};
    core::Atomic<std::uint64_t> waiter_thread{0};
    core::Atomic<std::uint64_t> waiter_id{0};
    core::Atomic<bool> was_interrupted{false};
    auto waiter = [&](auto const& thread_ctx) noexcept {
        waiter_id.store_release(calling_thread_id());
        waiter_thread.store_release(calling_thread());
        while (word.load_acquire() == 0) {
            WaitEnd const end = futex::wait(thread_ctx, word, 0).expect("a wait on a word of the process is valid");
            if (end == WaitEnd::interrupted) {
                was_interrupted.store_release(true);
            }
        }
    };
    auto signaler = [&](auto const& thread_ctx) noexcept {
        std::uint64_t thread = waiter_thread.load_acquire();
        while (thread == 0) {
            CRUCIBLE_SPIN_PAUSE;
            thread = waiter_thread.load_acquire();
        }
        std::uint64_t const thread_id = waiter_id.load_acquire();
        constexpr std::uint32_t kLargestReadCount = 10000000;
        for (std::uint32_t reads = 0; reads < kLargestReadCount && !was_interrupted.load_acquire(); ++reads) {
            if (sleeps_in_futex(thread_id)) {
                CRUCIBLE_FATAL_INVARIANT(send_the_interrupt(thread));
            }
        }
        word.store_release(1);
        static_cast<void>(futex::wake_all(thread_ctx, word).expect("a wake is valid"));
    };
    CRUCIBLE_FATAL_INVARIANT(
        ::fixy::thread::run_joined(ctx, ThreadOptions{}, std::move(waiter), std::move(signaler)).is_ok());
    CRUCIBLE_FATAL_INVARIANT(was_interrupted.load_acquire());
    CRUCIBLE_FATAL_INVARIANT(interrupt_runs.load_acquire() != 0);
}

// Signals end many naps of a doze before their time, and such a nap counts no pause.  A
// waiter that counts the pauses of its naps, such as the watch of fixy/session/Watch.h, would
// else count more time than it waited.  Each nap here has a whole time or an early end, so the
// test takes the same path on a slow host.
void test_a_signal_ends_a_nap_that_counts_no_pause() {
    CRUCIBLE_FATAL_INVARIANT(install_the_interrupting_handler());
    BlockCtx const ctx{eff::testing::bg()};
    ::foundation::os::NapWord const word{};
    core::Atomic<std::uint64_t> waiter_thread{0};
    core::Atomic<bool> is_over{false};
    core::Atomic<bool> has_last_signal{false};
    core::Atomic<std::uint32_t> uncounted_naps{0};
    auto waiter = [&]() noexcept {
        constexpr std::uint32_t kNaps = 10;
        constexpr std::uint32_t kMostNaps = 10000;
        waiter_thread.store_release(calling_thread());
        auto const keep = []() noexcept {
            return ::foundation::os::KeepsOutbox{"this thread of the test freed nothing"};
        };
        ::foundation::os::Doze doze{};
        while (uncounted_naps.load_acquire() < kNaps && word.count_naps() < kMostNaps) {
            std::uint32_t const naps = word.count_naps();
            bool const has_pauses = doze.step_on(word, keep).raw() != 0;
            if (word.count_naps() != naps && !has_pauses) static_cast<void>(uncounted_naps.fetch_add_acq_rel(1));
        }
        // The thread lives until the last signal, so each signal has a thread.
        is_over.store_release(true);
        while (!has_last_signal.load_acquire())
            CRUCIBLE_SPIN_PAUSE;
        CRUCIBLE_FATAL_INVARIANT(uncounted_naps.load_acquire() == kNaps);
    };
    auto signaler = [&]() noexcept {
        while (waiter_thread.load_acquire() == 0)
            CRUCIBLE_SPIN_PAUSE;
        while (!is_over.load_acquire()) {
            CRUCIBLE_FATAL_INVARIANT(send_the_interrupt(waiter_thread.load_acquire()));
            for (std::uint32_t pause = 0; pause < 1000; ++pause)
                CRUCIBLE_SPIN_PAUSE;
        }
        has_last_signal.store_release(true);
    };
    CRUCIBLE_FATAL_INVARIANT(
        ::fixy::thread::run_joined(ctx, ThreadOptions{}, std::move(waiter), std::move(signaler)).is_ok());
}

}  // namespace

int main() {
    test_a_changed_word_ends_the_wait();
    test_a_wake_with_no_waiter_wakes_none();
    test_a_deadline_ends_the_wait();
    test_a_deadline_from_now_reads_the_same_clock();
    test_a_wake_ends_the_wait();
    test_a_wake_at_the_address_of_a_word_wakes_its_waiter();
    test_a_wake_at_an_ended_word_wakes_nobody();
    test_a_signal_reaches_a_waiter();
    // Under qemu user mode, /proc/self/task/ID/syscall gives the number of the
    // host call of the emulator, such as 202 for the futex call of x86_64,
    // and not 98 of aarch64.  The case then never sees the waiter asleep in
    // the futex call.  A real kernel gives the number of the call of the
    // program.
    if (kIsUnderEmulator) {
        ::fixy::report(::fixy::Sink::Err, "test_a_signal_interrupts_a_waiter: SKIPPED (qemu-user)\n");
    } else {
        test_a_signal_interrupts_a_waiter();
    }
    test_a_signal_ends_a_nap_that_counts_no_pause();
    return 0;
}
