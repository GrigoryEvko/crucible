// The clock-source band and the readers minted over it, exercised at
// run time.
//
// These cases check behaviour under a constructed sequence of calls, not
// a property of the types as shipped, so they live in a test and not in
// fixy/os/ClockSource.h or fixy/os/Time.h.  The properties of the
// types — which tier a source declares, which source subsumes which,
// that two sources are distinct types — live in the headers, where they
// fire wherever the type is used.
//
// The arguments below are non-constant on purpose.  A suite made only
// of static_asserts masks the bugs that appear when a body is
// instantiated for runtime evaluation rather than folded.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Mutation.h>
#include <fixy/Refined.h>
#include <fixy/os/ClockSource.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Process.h>
#include <fixy/os/Sched.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/Transfer.h>
#include <foundation/core/Atomic.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <limits>
#include <meta>
#include <optional>
#include <system_error>
#include <thread>
#include <type_traits>
#include <utility>

#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[signal-interrupts-thread]: a signal interrupts a thread that sleeps in the bounded sleeper")
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "../door_keys.h"

namespace {

// The handler of SIGUSR1 does nothing.  It has no SA_RESTART, so a signal
// ends a clock_nanosleep early with EINTR.
void ignore_the_signal(int) noexcept {}

[[nodiscard]] bool install_the_handler() noexcept {
    struct ::sigaction action{};
    action.sa_handler = &ignore_the_signal;
    static_cast<void>(::sigemptyset(&action.sa_mask));
    return ::sigaction(SIGUSR1, &action, nullptr) == 0;
}

// The id of a thread is an unsigned long on x86_64 and aarch64, so it fits in
// a word of 64 bits.
[[nodiscard]] std::uint64_t calling_thread() noexcept { return ::pthread_self(); }

[[nodiscard]] bool send_the_signal(std::uint64_t thread) noexcept { return ::pthread_kill(thread, SIGUSR1) == 0; }

// The two flags of the case of a handler during a sleep.  Only the thread
// that sleeps and the handler that runs on it touch them.  They are not
// atomic, because ThreadSanitizer runs each held handler at the start of an
// atomic operation.  A handler that the sanitizer held to the end of the
// sleep could then run before the store that ends the sleep.
volatile ::sig_atomic_t is_asleep = 0;
volatile ::sig_atomic_t has_run_asleep = 0;

void record_the_sleep(int) noexcept {
    if (is_asleep != 0) {
        has_run_asleep = 1;
    }
}

// Installs the handler of SIGUSR2, which records whether it ran during a
// sleep.
[[nodiscard]] bool install_the_recording_handler() noexcept {
    struct ::sigaction action{};
    action.sa_handler = &record_the_sleep;
    static_cast<void>(::sigemptyset(&action.sa_mask));
    return ::sigaction(SIGUSR2, &action, nullptr) == 0;
}

void mark_the_sleep(bool is_in_sleep) noexcept { is_asleep = is_in_sleep ? 1 : 0; }

[[nodiscard]] bool has_handler_run_asleep() noexcept { return has_run_asleep != 0; }

[[nodiscard]] bool send_the_recorded_signal(std::uint64_t thread) noexcept {
    return ::pthread_kill(thread, SIGUSR2) == 0;
}

// The id of the calling thread for the kernel.
[[nodiscard]] std::uint64_t calling_thread_id() noexcept { return static_cast<std::uint64_t>(::gettid()); }

// True when the kernel reports the thread with the thread id asleep in
// clock_nanosleep.  The first field of /proc/self/task/ID/syscall is the
// number of the call in which the thread sleeps, and the file of a thread
// that runs holds "running".
[[nodiscard]] bool sleeps_in_clock_nanosleep(std::uint64_t thread_id) noexcept {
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
    return index > 0 && text[index] == ' ' && number == SYS_clock_nanosleep;
}

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace eff = foundation::effects;
namespace ml = foundation::algebra::lattices;

namespace {

using BootU64 = fixy::BootClockBytes<std::uint64_t>;
using MonoU64 = fixy::MonotonicClockBytes<std::uint64_t>;
using foundation::os::Errno;

// True when the test runs under the emulator of a cross build, qemu user mode
// (test/fixy/CMakeLists.txt sets the definition).
constexpr bool kIsUnderEmulator = CRUCIBLE_TEST_UNDER_EMULATOR != 0;

// The read of each reader takes the bare tag of Nondet, and a test context
// gives it.
constexpr eff::cap::Nondet kTestNondet = eff::testing::test().nondet;

// The value of a reading, or zero for a read that failed.
template <typename Reading>
[[nodiscard]] std::uint64_t peek_or_zero(Reading const& reading) noexcept {
    return reading.match([](auto const& stamp) noexcept { return std::uint64_t{stamp.peek()}; },
                         [](Errno const&) noexcept { return std::uint64_t{0}; });
}

template <typename A, typename B>
concept compares_with = requires(A const& lhs, B const& rhs) { lhs == rhs; };

// A reading of one clock never becomes a reading of another: no
// conversion, construction, assignment, swap or comparison crosses two
// sources.  One source copies, assigns, swaps and compares with itself,
// so each refusal is not vacuous.
[[nodiscard]] consteval bool sources_stay_apart() noexcept {
    static constexpr auto sources = std::define_static_array(std::meta::enumerators_of(^^fixy::ClockSource_v));
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
    template for (constexpr auto held_info : sources) {
        using Held = fixy::ClockSource<([:held_info:]), std::uint64_t>;
        template for (constexpr auto other_info : sources) {
            using Other = fixy::ClockSource<([:other_info:]), std::uint64_t>;
            constexpr bool is_same_source = std::is_same_v<Held, Other>;
            if (std::is_convertible_v<Other, Held> != is_same_source) return false;
            if (std::is_constructible_v<Held, Other const&> != is_same_source) return false;
            if (std::is_assignable_v<Held&, Other const&> != is_same_source) return false;
            if (std::is_assignable_v<Held&, Other&&> != is_same_source) return false;
            if (std::is_swappable_with_v<Held&, Other&> != is_same_source) return false;
            if (compares_with<Held, Other> != is_same_source) return false;
        }
    }
#pragma GCC diagnostic pop
    return true;
}
static_assert(sources_stay_apart());

// A reader stays on the thread that minted it: no door of a thread moves it
// or shares it, so its floor takes no locked step.
static_assert(!::foundation::transfer::Sendable<fixy::time::MonotonicClock>
              && !::foundation::transfer::Shareable<fixy::time::MonotonicClock>);
static_assert(!::foundation::transfer::Sendable<fixy::time::ClockReader<fixy::ClockSource_v::Realtime>>
              && !::foundation::transfer::Shareable<fixy::time::ClockReader<fixy::ClockSource_v::Realtime>>);

// Each context is handed the capability it claims: a context is not
// evidence of a capability, it carries one.
// A clock reader needs Nondet in the row, so the witnesses are the load
// contexts, which hold it.
using InitWitness = fixy::InitLoadCtx;
using BlockWitness = fixy::TestRunnerCtx;
using BgWitness = fixy::BgObserveCtx;

// Every reading here comes from a clock.  The constructor that stamps a
// literal with a source is private, and the reader is the one door,
// so the round trip starts from two reads rather than from two numbers.
[[nodiscard]] int clock_source_values_round_trip() {
    InitWitness init{eff::testing::init()};
    auto boot_reader = fixy::time::mint_clock_reader<fixy::ClockSource_v::Boot>(init);

    auto earlier_read = boot_reader.read(kTestNondet);
    auto later_read = boot_reader.read(kTestNondet);
    if (earlier_read.is_err() || later_read.is_err()) {
        std::fprintf(stderr, "a read of the boot clock failed\n");
        return 1;
    }
    const BootU64 earlier = std::move(earlier_read).expect("the boot clock gave a reading");
    const BootU64 later = std::move(later_read).expect("the boot clock gave a reading");
    if (later.peek() < earlier.peek()) {
        std::fprintf(stderr, "two reads through one clamped boot reader went backwards\n");
        return 1;
    }

    // A copy of a reading is a reading of the same clock, and compares
    // equal to the original.
    BootU64 copied{earlier};
    if (!(copied == earlier) || copied.peek() != earlier.peek()) {
        std::fprintf(stderr, "a copied reading lost its value\n");
        return 1;
    }

    BootU64 first{earlier};
    BootU64 second{later};
    swap(first, second);
    if (first.peek() != later.peek() || second.peek() != earlier.peek()) {
        std::fprintf(stderr, "swap did not exchange two same-source readings\n");
        return 1;
    }

    const std::uint64_t expected = later.peek();
    if (BootU64{later}.consume() != expected) {
        std::fprintf(stderr, "consume did not move the value out\n");
        return 1;
    }

    // The subsumption answers, read at run time rather than folded.  A
    // boot reading covers a boot requirement; a monotonic one does not,
    // because it pauses on suspend.
    const bool boot_covers = BootU64::satisfies<fixy::ClockSource_v::Boot>;
    const bool mono_covers = MonoU64::satisfies<fixy::ClockSource_v::Boot>;
    if (!boot_covers || mono_covers) {
        std::fprintf(stderr, "the suspend-behaviour subsumption answered wrongly at run time\n");
        return 1;
    }

    // A second source, read through its own reader.  The PMU source has no
    // reader in this tree, and nothing can build its readings.  Its type
    // stays nameable for the gates that read it.  The PTP source has a
    // reader of its own, and a case below exercises it.
    auto realtime_reader = fixy::time::mint_clock_reader<fixy::ClockSource_v::Realtime>(init);
    if (peek_or_zero(realtime_reader.read(kTestNondet)) == 0) {
        std::fprintf(stderr, "the realtime clock read zero, which a running system never does\n");
        return 1;
    }
    static_assert(!std::is_constructible_v<fixy::PmuBytes<std::uint64_t>, std::uint64_t>);
    return 0;
}

[[nodiscard]] int readers_and_sleeper_run() {
    InitWitness init{eff::testing::init()};
    BlockWitness blocking{eff::testing::test()};

    auto boot_reader = fixy::time::mint_clock_reader<fixy::ClockSource_v::Boot>(init);
    if (peek_or_zero(boot_reader.read(kTestNondet)) == 0) {
        std::fprintf(stderr, "the boot clock read zero, which a running system never does\n");
        return 1;
    }

    auto sleeper = fixy::time::mint_bounded_sleep<1000>(blocking);
    if (const auto slept = sleeper.sleep_for(0); slept.is_err()) {
        std::fprintf(stderr, "a sleep of zero failed with the error number %d\n",
                     foundation::os::error_number_of(slept));
        return 1;
    }
    return 0;
}

// A signal handler that runs during a sleep ends clock_nanosleep early
// with EINTR, and a sleeper that returned then slept less than it was
// asked.  A helper thread sends a signal every millisecond until the
// sleep ends, so the sleep is interrupted many times.  The sleep must
// still last the full 50 ms.  The handler stays installed when the case
// ends, so a signal that arrives late does not end the process.
[[nodiscard]] int sleep_lasts_through_a_signal() {
    constexpr std::uint64_t sleep_nanos = 50000000;
    BlockWitness blocking{eff::testing::test()};
    BgWitness bg{eff::testing::bg()};

    if (!install_the_handler()) {
        std::fprintf(stderr, "installing the SIGUSR1 handler failed\n");
        return 1;
    }

    const std::uint64_t sleeping_thread = calling_thread();
    std::atomic<bool> is_sleep_done{false};
    std::jthread signaller([sleeping_thread, &is_sleep_done, blocking] {
        auto pause = fixy::time::mint_bounded_sleep<1000000>(blocking);
        while (!is_sleep_done.load(std::memory_order_acquire)) {
            (void)send_the_signal(sleeping_thread);
            (void)pause.sleep_for(1000000);
        }
    });

    auto sleeper = fixy::time::mint_bounded_sleep<sleep_nanos>(blocking);
    auto clock = fixy::time::mint_clock_reader<fixy::ClockSource_v::Monotonic>(bg);
    const auto before = clock.read(kTestNondet);
    const auto slept = sleeper.sleep_for(sleep_nanos);
    const auto after = clock.read(kTestNondet);
    is_sleep_done.store(true, std::memory_order_release);
    signaller.join();

    if (slept.is_err()) {
        std::fprintf(stderr, "an interrupted sleep gave the error number %d\n", foundation::os::error_number_of(slept));
        return 1;
    }
    if (before.is_err() || after.is_err()) {
        std::fprintf(stderr, "a read of the monotonic clock failed around the sleep\n");
        return 1;
    }
    const std::uint64_t elapsed = peek_or_zero(after) - peek_or_zero(before);
    if (elapsed < sleep_nanos) {
        std::fprintf(stderr, "a signal cut a 50 ms sleep to %llu ns\n", static_cast<unsigned long long>(elapsed));
        return 1;
    }
    return 0;
}

// A signal reaches a thread that sleeps, and its handler runs during the
// sleep.  ThreadSanitizer runs a handler at once only inside a call that it
// intercepts or that it knows to block, and it holds the handler of a signal
// that comes in another call.  The sanitizer does not intercept the
// clock_nanosleep of the C library.  So the tsan preset shows here that the
// raw sleep tells the sanitizer of the call (the sanitizers of
// foundation/os/Syscall.h).  A handler that the sanitizer held to the end of
// the sleep finds no sleep in progress.
// The signaling thread sends the signal only when the kernel reports the
// sleeper asleep in clock_nanosleep, and the sleep of one second gives it
// that time.  The count of the reads has a bound, so a fault fails the test
// and does not hang it.
[[nodiscard]] int handler_runs_during_a_sleep() {
    // Under qemu user mode, /proc/self/task/ID/syscall gives the number of the
    // host call of the emulator, such as 230 for the clock_nanosleep of
    // x86_64, and not 115 of aarch64.  The signaller then never sees the
    // sleeper asleep, and it sends no signal.  A real kernel gives the number
    // of the call of the program.
    if (kIsUnderEmulator) {
        ::fixy::report(::fixy::Sink::Err, "handler_runs_during_a_sleep: SKIPPED (qemu-user)\n");
        return 0;
    }
    constexpr std::uint64_t sleep_nanos = 1000000000;
    using ThreadCtx = ::fixy::BgLoadCtx;
    ThreadCtx const ctx{eff::testing::bg()};
    CRUCIBLE_FATAL_INVARIANT(install_the_recording_handler());

    foundation::core::Atomic<std::uint64_t> sleeper_thread{0};
    foundation::core::Atomic<std::uint64_t> sleeper_id{0};
    foundation::core::Atomic<bool> is_sleep_done{false};
    foundation::core::Atomic<bool> has_slept{false};
    foundation::core::Atomic<bool> was_sent{false};
    auto sleeper = [&](auto const& thread_ctx) noexcept {
        auto const bounded = fixy::time::mint_bounded_sleep<sleep_nanos>(thread_ctx);
        sleeper_id.store_release(calling_thread_id());
        sleeper_thread.store_release(calling_thread());
        mark_the_sleep(true);
        auto const slept = bounded.sleep_for(sleep_nanos);
        mark_the_sleep(false);
        has_slept.store_release(slept.is_ok());
        is_sleep_done.store_release(true);
    };
    auto signaller = [&]() noexcept {
        std::uint64_t thread = sleeper_thread.load_acquire();
        while (thread == 0) {
            CRUCIBLE_SPIN_PAUSE;
            thread = sleeper_thread.load_acquire();
        }
        std::uint64_t const thread_id = sleeper_id.load_acquire();
        constexpr std::uint32_t kLargestReadCount = 10000000;
        for (std::uint32_t reads = 0;
             reads < kLargestReadCount && !was_sent.load_acquire() && !is_sleep_done.load_acquire(); ++reads) {
            if (sleeps_in_clock_nanosleep(thread_id)) {
                was_sent.store_release(send_the_recorded_signal(thread));
            }
        }
    };
    CRUCIBLE_FATAL_INVARIANT(
        fixy::thread::run_joined(ctx, fixy::thread::ThreadOptions{}, std::move(sleeper), std::move(signaller)).is_ok());
    CRUCIBLE_FATAL_INVARIANT(has_slept.load_acquire());
    CRUCIBLE_FATAL_INVARIANT(was_sent.load_acquire());
    CRUCIBLE_FATAL_INVARIANT(has_handler_run_asleep());
    return 0;
}

// The leg the header deliberately withheld.
//
// fixy/os/Time.h says a TSC read needs a pin from fixy::mint_affinity,
// which lives in fixy/os/Sched.h, so the case belongs in a translation
// unit that includes both — this one.  A pin minted with no
// sched_setaffinity on the path is the forgery the proof exists to
// prevent.  Here the pin is earned: mint_affinity calls
// sched_setaffinity and only hands one back if it succeeded.
[[nodiscard]] int tsc_read_through_an_earned_pin() {
    BgWitness bg{eff::testing::bg()};
    InitWitness init{eff::testing::init()};

    // The default posture is PinnedExplicit, which is the one a TSC
    // reader admits: an auto pin can still migrate.
    auto pin = fixy::sched::mint_affinity<ml::AffinityMask::single(0)>(
        bg, crucible::test::door_key_v<crucible::test::DoorCall::sched_setaffinity>);
    if (pin.is_err()) {
        // A restricted cpuset returns EINVAL and CPU 0 may be outside
        // it.  That is the environment, not a defect, so the leg is
        // skipped rather than failed.
        std::fprintf(stderr, "[skipped] no pin to CPU 0 available in this cpuset (errno %d)\n",
                     foundation::os::error_number_of(pin));
        return 0;
    }

    auto reader = fixy::time::mint_tsc_reader<fixy::time::TscMode::Raw>(init, std::move(pin).expect("the pin held"));
    if (reader.is_err()) {
        std::fprintf(stderr, "a pin in force on this thread was refused with the error number %d\n",
                     foundation::os::error_number_of(reader));
        return 1;
    }
    const auto tsc = std::move(reader).expect("the TSC mint gave a reader");
    const auto first = tsc.read(kTestNondet);
    const auto second = tsc.read(kTestNondet);
    if (first.is_err() || second.is_err()) {
        std::fprintf(stderr, "a TSC read on the pinned thread gave an error\n");
        return 1;
    }
    if (peek_or_zero(second) < peek_or_zero(first)) {
        std::fprintf(stderr, "the timestamp counter ran backwards on one pinned core\n");
        return 1;
    }
    return 0;
}

using PinnedC0 = fixy::CpuPinned<ml::AffinityMask::single(0), fixy::PinningPosture::PinnedExplicit, int>;

// A pin belongs to the thread that earned it.  A pin earned on a helper
// thread and moved to this one names a pin of the helper, and the TSC
// mint must refuse it, because a reader over it reads the counter of a
// core that this thread is not pinned to.
[[nodiscard]] int pin_of_another_thread_is_refused() {
    BgWitness bg{eff::testing::bg()};
    InitWitness init{eff::testing::init()};

    std::optional<PinnedC0> moved_in;
    int pin_failure = 0;
    std::jthread pinner([&moved_in, &pin_failure, bg] {
        auto pin = fixy::sched::mint_affinity<ml::AffinityMask::single(0)>(
            bg, crucible::test::door_key_v<crucible::test::DoorCall::sched_setaffinity>);
        pin_failure = foundation::os::error_number_of(pin);
        if (pin.is_ok()) {
            moved_in.emplace(std::move(pin).expect("the pin held"));
        }
    });
    pinner.join();
    if (!moved_in) {
        std::fprintf(stderr, "[skipped] no pin to CPU 0 available in this cpuset (errno %d)\n", pin_failure);
        return 0;
    }

    const auto reader = fixy::time::mint_tsc_reader<fixy::time::TscMode::Raw>(init, std::move(*moved_in));
    if (reader.is_ok()) {
        std::fprintf(stderr, "a pin earned on another thread fed a TSC reader on this thread\n");
        return 1;
    }
    if (reader.err().value_or(Errno::eio) != Errno::eperm) {
        std::fprintf(stderr, "the refusal of a foreign pin named the wrong error number: %d\n",
                     foundation::os::error_number_of(reader));
        return 1;
    }
    return 0;
}

// A reader that a move takes to another thread reads nothing there, and
// a reader whose thread pinned again reads nothing at all.
[[nodiscard]] int reader_off_its_pin_reads_nothing() {
    BgWitness bg{eff::testing::bg()};
    InitWitness init{eff::testing::init()};

    auto pin = fixy::sched::mint_affinity<ml::AffinityMask::single(0)>(
        bg, crucible::test::door_key_v<crucible::test::DoorCall::sched_setaffinity>);
    if (pin.is_err()) {
        std::fprintf(stderr, "[skipped] no pin to CPU 0 available in this cpuset (errno %d)\n",
                     foundation::os::error_number_of(pin));
        return 0;
    }
    auto reader = fixy::time::mint_tsc_reader<fixy::time::TscMode::Raw>(init, std::move(pin).expect("the pin held"));
    if (reader.is_err()) {
        std::fprintf(stderr, "a pin in force on this thread was refused\n");
        return 1;
    }

    // The read on the other thread gives Errno::eperm and no reading.
    bool is_refused_on_other_thread = false;
    std::jthread other([moved = std::move(reader).expect("the TSC mint gave a reader"), &is_refused_on_other_thread] {
        is_refused_on_other_thread = moved.read(kTestNondet).err().value_or(Errno::eio) == Errno::eperm;
    });
    other.join();
    if (!is_refused_on_other_thread) {
        std::fprintf(stderr, "a TSC reader moved to another thread read the counter there, or gave no eperm\n");
        return 1;
    }

    auto second_pin = fixy::sched::mint_affinity<ml::AffinityMask::single(0)>(
        bg, crucible::test::door_key_v<crucible::test::DoorCall::sched_setaffinity>);
    if (second_pin.is_err()) {
        std::fprintf(stderr, "a second pin to CPU 0 failed where the first one succeeded\n");
        return 1;
    }
    const auto second_reader =
        fixy::time::mint_tsc_reader<fixy::time::TscMode::Raw>(init, std::move(second_pin).expect("the pin held"))
            .expect("the TSC mint gives a reader over a pin in force");
    if (second_reader.read(kTestNondet).is_err()) {
        std::fprintf(stderr, "a reader over a pin in force did not read\n");
        return 1;
    }
    const bool is_pinned_again =
        fixy::sched::apply_affinity_to_cpu(bg, crucible::test::door_key_v<crucible::test::DoorCall::sched_getaffinity>,
                                           crucible::test::door_key_v<crucible::test::DoorCall::sched_setaffinity>,
                                           fixy::CpuIndex{0})
            .match(
                [](fixy::sched::PriorAffinity prior) noexcept {
                    std::move(prior).keep();
                    return true;
                },
                [](Errno) noexcept { return false; });
    if (!is_pinned_again) {
        std::fprintf(stderr, "a runtime pin to CPU 0 failed where a mint to CPU 0 succeeded\n");
        return 1;
    }
    if (second_reader.read(kTestNondet).err().value_or(Errno::eio) != Errno::eperm) {
        std::fprintf(stderr, "a TSC reader read after its thread pinned again, or gave no eperm\n");
        return 1;
    }
    return 0;
}

// The gate and the clamp of the monotonic reader, exercised.  A reader
// minted off the replay path never returns a value lower than the last
// one it returned, and the clamp holds when handed the regression no
// real clock produces.
// The gate's refusal of a foreground context is a compile-time fact and
// lives in test/fixy/neg/neg_os_clock_reader_foreground_ctx.cpp; here
// the gate admits a background and an init context.
[[nodiscard]] int monotonic_reader_never_regresses() {
    BgWitness bg{eff::testing::bg()};
    InitWitness init{eff::testing::init()};

    auto monotonic = fixy::time::mint_clock_reader<fixy::ClockSource_v::Monotonic>(bg);
    auto realtime = fixy::time::mint_clock_reader<fixy::ClockSource_v::Realtime>(init);

    const auto first = monotonic.read(kTestNondet);
    const auto second = monotonic.read(kTestNondet);
    if (first.is_err() || second.is_err()) {
        std::fprintf(stderr, "a read of the monotonic clock failed\n");
        return 1;
    }
    if (peek_or_zero(second) < peek_or_zero(first)) {
        std::fprintf(stderr, "the monotonic reader returned a lower value on its second read\n");
        return 1;
    }
    if (peek_or_zero(realtime.read(kTestNondet)) == 0) {
        std::fprintf(stderr, "the realtime clock read zero, which a running system never does\n");
        return 1;
    }

    // Two consecutive reads of a working clock cannot show the clamp
    // doing anything, so it is driven on its own with the sequence the
    // kernel promises never to send: a value below the floor.  The floor
    // wins, and a later value above it advances it.
    std::uint64_t high = 1000;
    std::uint64_t low = 500;
    auto last_returned = fixy::mint_monotonic<std::uint64_t>(0);
    if (fixy::time::clamp_non_decreasing(last_returned, high) != high) {
        ::fixy::check::pass(kTest, "the clamp did not pass a value above the floor through\n");
        return 1;
    }
    if (fixy::time::clamp_non_decreasing(last_returned, low) != high) {
        std::fprintf(stderr, "the clamp let a regressing value through\n");
        return 1;
    }
    if (fixy::time::clamp_non_decreasing(last_returned, high + low) != high + low) {
        std::fprintf(stderr, "the clamp did not advance past a stale floor\n");
        return 1;
    }
    if (last_returned.get() != high + low) {
        std::fprintf(stderr, "the floor did not record the highest value returned\n");
        return 1;
    }
    return 0;
}

// The span between two readings of one non-decreasing clock.  A pair in
// order gives the difference of the two readings, a reading against itself
// gives zero, and a pair in the wrong order gives no value and no wrap.  The
// readings come only from a reader, so the case reads the clock until it
// advances.
[[nodiscard]] int elapsed_since_gives_a_checked_span() {
    using Span = fixy::MonotonicClockBytes<std::uint64_t>::span_type;
    BgWitness bg{eff::testing::bg()};
    auto monotonic = fixy::time::mint_clock_reader<fixy::ClockSource_v::Monotonic>(bg);
    auto const earlier = monotonic.read(kTestNondet).expect("the monotonic clock gives a reading");
    auto later = monotonic.read(kTestNondet).expect("the monotonic clock gives a reading");
    while (later.peek() == earlier.peek()) {
        later = monotonic.read(kTestNondet).expect("the monotonic clock gives a reading");
    }
    // A pair in order gives the difference of the two readings.
    CRUCIBLE_TEST_ASSERT(kTest, later.elapsed_since(earlier) == ::fixy::some(Span{later.peek() - earlier.peek()}));
    // A reading against itself gives a span of zero.
    CRUCIBLE_TEST_ASSERT(kTest, earlier.elapsed_since(earlier) == ::fixy::some(Span{0}));
    // A pair in the wrong order gives no span.
    CRUCIBLE_TEST_ASSERT(kTest, earlier.elapsed_since(later).is_none());

    // Two reads of one reader of the boot clock are in order.
    auto boot = fixy::time::mint_clock_reader<fixy::ClockSource_v::Boot>(bg);
    auto const boot_first = boot.read(kTestNondet).expect("the boot clock gives a reading");
    auto const boot_second = boot.read(kTestNondet).expect("the boot clock gives a reading");
    CRUCIBLE_TEST_ASSERT(kTest, boot_second.elapsed_since(boot_first).is_some());
    return 0;
}

// The PTP reader.  A build host usually has no /dev/ptpN.  This case then
// takes the device-missing path: the mint refuses with the errno of the
// failed open and gives no reader.  If the device exists, one read must
// give a reading or an error, and never a clamped value.
//
// The case also drives the two pure steps of a read with values that no
// working clock returns.  The first step gives the clock id of a
// descriptor, and the case decodes that id back to the descriptor.  The
// second step converts a timespec.  It refuses a negative field, an
// out-of-range nanosecond field and a count that does not fit in 64 bits.
[[nodiscard]] int ptp_reader_refuses_what_it_cannot_stamp() {
    using BgFsWitness =
        eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;
    BgFsWitness bg{eff::testing::bg()};

    std::uint16_t absent_index = 254;
    const fixy::time::PtpDeviceIndex index = fixy::mint_refined<fixy::bounded_above<std::uint16_t{255}>>(absent_index);
    foundation::os::RootSet const set = fixy::fs::mint_test_root_set(kTest, fixy::fs::RootPlan{});
    auto minted = fixy::time::mint_ptp_clock_reader(bg, set.ref(), index);
    if (minted.is_ok()) {
        const auto reader = std::move(minted).expect("the PTP mint gave a reader");
        if (reader.read(kTestNondet).err().value_or(Errno::eio) == Errno::erange) {
            std::fprintf(stderr, "the PTP clock returned a negative or out-of-range timespec\n");
            return 1;
        }
        const auto caps = reader.caps();
        if (caps.is_err() && foundation::os::error_number_of(caps) == 0) {
            std::fprintf(stderr, "the PTP capability query failed with no errno\n");
            return 1;
        }
    } else if (const Errno refusal = minted.err().value_or(Errno::eio);
               refusal != Errno::enoent && refusal != Errno::eacces) {
        std::fprintf(stderr, "the PTP mint failed with the unexpected error number %d\n",
                     foundation::os::error_number(refusal));
        return 1;
    }

    for (int descriptor : {0, 3, 17, 1023}) {
        const std::int32_t id = std::to_underlying(fixy::time::detail::ptp_clockid_from_fd(descriptor));
        const unsigned int decoded = ~static_cast<unsigned int>(id) >> 3u;
        if (decoded != static_cast<unsigned int>(descriptor) || (static_cast<unsigned int>(id) & 7u) != 3u) {
            std::fprintf(stderr, "the PTP clock id of descriptor %d does not decode back to it\n", descriptor);
            return 1;
        }
    }

    using foundation::os::KernelTimespec;
    std::int64_t seconds = 2;
    std::int64_t nanos = 5;
    const auto good = fixy::time::nanos_from_timespec(KernelTimespec{seconds, nanos});
    if (good != foundation::core::Result<std::uint64_t, Errno>{2000000005ULL}) {
        std::fprintf(stderr, "the conversion changed a valid reading\n");
        return 1;
    }
    // A negative second field is also the form of a Realtime reading
    // before 1970, which the readers refuse rather than wrap.
    for (KernelTimespec refused :
         {KernelTimespec{-seconds, 0}, KernelTimespec{0, -nanos}, KernelTimespec{0, 1000000000}}) {
        const auto result = fixy::time::nanos_from_timespec(refused);
        if (result.err().value_or(Errno::eio) != Errno::erange) {
            std::fprintf(stderr, "the conversion accepted a negative or out-of-range timespec\n");
            return 1;
        }
    }
    const auto overflow =
        fixy::time::nanos_from_timespec(KernelTimespec{std::numeric_limits<std::int64_t>::max(), 999999999});
    if (overflow.err().value_or(Errno::eio) != Errno::eoverflow) {
        std::fprintf(stderr, "the conversion did not refuse a count past 64 bits\n");
        return 1;
    }
    return 0;
}

// The reader of the thread CPU clock reads the clock of another thread of the
// process by its id.  A thread beside the caller spins until the caller stops
// it, and its CPU time grows by 1 ms.  The read of the calling thread by its
// own id lies between two reads of read().  The id 0 and an id from 2^28 up
// give einval.  The kernel releases a thread a little after its join, so the
// case reads the clock of the joined spinner again until it gives einval.
// Each wait is bounded, so a case that fails ends.
[[nodiscard]] int thread_cpu_clock_of_another_thread() {
    using Starter = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
    constexpr std::uint32_t kTries = 2000;
    constexpr std::uint64_t kGrowthNs = 1000000;
    constexpr std::uint64_t kNapNs = 1000000;
    ::fixy::Atomic<std::uint32_t> spinner_id{0};
    ::fixy::Atomic<bool> is_stopped{false};
    auto spin = [&spinner_id, &is_stopped]() noexcept {
        const InitWitness startup{eff::testing::init()};
        spinner_id.store_release(static_cast<std::uint32_t>(fixy::process::current_thread(startup)));
        while (!is_stopped.load_acquire()) {
            CRUCIBLE_SPIN_PAUSE;
        }
    };
    auto watch = [&spinner_id, &is_stopped]() noexcept -> std::uint32_t {
        const InitWitness startup{eff::testing::init()};
        const auto napper = fixy::time::mint_bounded_sleep<kNapNs>(startup);
        const auto clock = fixy::time::mint_clock_reader<fixy::ClockSource_v::ThreadCpu>(startup);
        std::uint32_t found = 0;
        for (std::uint32_t tries = 0; found == 0 && tries < kTries; ++tries) {
            found = spinner_id.load_acquire();
            if (found == 0) static_cast<void>(napper.sleep_for(kNapNs));
        }
        const auto spinner = static_cast<fixy::process::ThreadId>(found);
        const std::uint64_t first = peek_or_zero(clock.read_of(kTestNondet, spinner));
        bool has_grown = false;
        for (std::uint32_t tries = 0; first != 0 && !has_grown && tries < kTries; ++tries) {
            static_cast<void>(napper.sleep_for(kNapNs));
            has_grown = peek_or_zero(clock.read_of(kTestNondet, spinner)) >= first + kGrowthNs;
        }
        is_stopped.store_release(true);
        return has_grown ? found : 0;
    };
    auto values = fixy::thread::run_beside(Starter{eff::testing::bg()}, fixy::thread::ThreadOptions{}, std::move(spin),
                                           std::move(watch))
                      .expect("the thread door starts the spinner");
    auto [spin_end, spinner_number] = std::move(values);
    static_cast<void>(spin_end);
    if (spinner_number == 0) {
        ::fixy::report(::fixy::Sink::Err, "the CPU time of a spinning thread did not grow by 1 ms through read_of\n");
        return 1;
    }

    const InitWitness startup{eff::testing::init()};
    const auto clock = fixy::time::mint_clock_reader<fixy::ClockSource_v::ThreadCpu>(startup);
    const fixy::process::ThreadId self = fixy::process::current_thread(startup);
    const std::uint64_t before = peek_or_zero(clock.read(kTestNondet));
    const std::uint64_t own = peek_or_zero(clock.read_of(kTestNondet, self));
    const std::uint64_t after = peek_or_zero(clock.read(kTestNondet));
    if (before == 0 || own < before || after < own) {
        ::fixy::report(::fixy::Sink::Err,
                       "the read of the calling thread by its id does not lie between two reads of read()\n");
        return 1;
    }
    // The id 0, which the kernel reads as the calling thread, and 2^28, the
    // first id that does not decode back.
    ::fixy::FixedArray<std::uint32_t, 2> const refused_ids{0, std::uint32_t{1} << 28u};
    for (std::uint32_t const refused : refused_ids.view()) {
        if (clock.read_of(kTestNondet, static_cast<fixy::process::ThreadId>(refused)).err().value_or(Errno::eio)
            != Errno::einval) {
            ::fixy::report(::fixy::Sink::Err, "the read of the thread id {} was not refused with einval\n", refused);
            return 1;
        }
    }
    const auto napper = fixy::time::mint_bounded_sleep<kNapNs>(startup);
    const auto spinner = static_cast<fixy::process::ThreadId>(spinner_number);
    bool is_refused = false;
    for (std::uint32_t tries = 0; !is_refused && tries < kTries; ++tries) {
        is_refused = clock.read_of(kTestNondet, spinner).err().value_or(Errno::eio) == Errno::einval;
        if (!is_refused) static_cast<void>(napper.sleep_for(kNapNs));
    }
    if (!is_refused) {
        ::fixy::report(::fixy::Sink::Err, "the read of a thread that exited was not refused with einval\n");
        return 1;
    }
    return 0;
}

}  // namespace

int main() {
    if (const int rc = clock_source_values_round_trip(); rc != 0) return rc;
    if (const int rc = readers_and_sleeper_run(); rc != 0) return rc;
    if (const int rc = sleep_lasts_through_a_signal(); rc != 0) return rc;
    if (const int rc = handler_runs_during_a_sleep(); rc != 0) return rc;
    if (const int rc = tsc_read_through_an_earned_pin(); rc != 0) return rc;
    if (const int rc = pin_of_another_thread_is_refused(); rc != 0) return rc;
    if (const int rc = reader_off_its_pin_reads_nothing(); rc != 0) return rc;
    if (const int rc = monotonic_reader_never_regresses(); rc != 0) return rc;
    if (const int rc = elapsed_since_gives_a_checked_span(); rc != 0) return rc;
    if (const int rc = ptp_reader_refuses_what_it_cannot_stamp(); rc != 0) return rc;
    if (const int rc = thread_cpu_clock_of_another_thread(); rc != 0) return rc;
    return 0;
}
