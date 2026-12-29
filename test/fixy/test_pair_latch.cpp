// Tests of the latch of two parties of fixy/concurrent/PairLatch.h.
//
// The opener runs beside the waiter through run_beside.  A delay of the opener
// that is far above the spin budget of the waiter makes the waiter park, and a
// delay of zero makes the open race the wait.  Each round counts the polls of
// the waiter and reads a value that the opener wrote before its open.  A
// waiter that parks at once reads a plain value of the opener, so
// ThreadSanitizer reports a wait that ends with no acquire of the open.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/PairLatch.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>

namespace {

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;
using ::foundation::core::Atomic;

constexpr ::fixy::TestRunnerCtx kTestRunner{eff::testing::test()};

// A context of the opener and of the waiter, which may use the futex.
using LatchCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

// A spin of 2 microseconds, so a delay of some milliseconds parks, and a spin of
// 10 milliseconds, which sees a prompt open with no park.
using cc::operator""_ns;
using cc::operator""_us;
using cc::operator""_ms;
using ShortSpin = cc::SpinFor<2_us>;
using LongSpin = cc::SpinFor<10_ms>;

// One round: the opener writes a value, waits delay pauses and opens.  The
// waiter waits with Policy and reads the value.  Gives true when the waiter
// read the value of the opener and polled at least one time.
template <class Policy>
[[nodiscard]] bool run_round(std::uint64_t delay, std::uint64_t value) {
    cc::PairLatch latch{};
    Atomic<std::uint64_t> written{0};
    auto opener = [&latch, &written, delay, value]() noexcept {
        LatchCtx const ctx{eff::testing::bg()};
        written.store_release(value);
        for (std::uint64_t pause = 0; pause < delay; ++pause)
            CRUCIBLE_SPIN_PAUSE;
        latch.open(ctx);
    };
    auto waiter = [&latch, &written, value]() noexcept {
        LatchCtx const ctx{eff::testing::bg()};
        std::uint64_t polls = 0;
        latch.wait<Policy>(ctx, [&polls]() noexcept { ++polls; });
        return latch.is_open() && written.load_acquire() == value && polls > 0;
    };
    auto [opened, has_read] = ::fixy::thread::run_beside(LatchCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                                         std::move(opener), waiter)
                                  .expect("the test starts the opener");
    static_cast<void>(opened);
    return has_read;
}

void test_an_open_latch_does_not_wait() {
    LatchCtx const ctx{eff::testing::bg()};
    cc::PairLatch latch{};
    CRUCIBLE_FATAL_INVARIANT(!latch.is_open());
    latch.open(ctx);
    CRUCIBLE_FATAL_INVARIANT(latch.is_open());
    std::uint64_t polls = 0;
    latch.wait<ShortSpin>(ctx, [&polls]() noexcept { ++polls; });
    CRUCIBLE_FATAL_INVARIANT(polls == 1);
    ::fixy::check::pass(kTestRunner, "  an open latch ends a wait after one poll\n");
}

void test_a_late_open_wakes_a_parked_waiter() {
    for (std::uint64_t round = 0; round < 8; ++round) {
        CRUCIBLE_FATAL_INVARIANT(run_round<ShortSpin>(std::uint64_t{1} << 18, round + 1));
    }
    ::fixy::check::pass(kTestRunner, "  8 opens after the spin budget wake the parked waiter\n");
}

void test_opens_race_waits() {
    constexpr std::uint64_t kRounds = 2000;
    for (std::uint64_t round = 0; round < kRounds; ++round) {
        CRUCIBLE_FATAL_INVARIANT(run_round<ShortSpin>(round % 64, round + 1));
    }
    for (std::uint64_t round = 0; round < 200; ++round) {
        CRUCIBLE_FATAL_INVARIANT(run_round<LongSpin>(round % 64, round + 1));
    }
    ::fixy::check::pass(kTestRunner, "  {} opens race a short spin, and 200 race a long one, with no lost open\n",
                        kRounds);
}

// A spin of 1 ns, so the waiter tries its CAS right after its first
// tests of the word.
using NoSpin = cc::SpinFor<1_ns>;

// The waiter reads a plain value that the opener wrote before its open, and
// it reads the value before its rearm.  The waiter starts each round, and its
// CAS of the park follows its first test of the word at once.  So in some
// rounds the open lands between the test and the CAS, and the CAS fails.  The
// failure must read the word with acquire order, or the read of the value
// races the write of the opener, which ThreadSanitizer reports.  The opener
// writes the next value only after the waiter starts the next round.
void test_a_failed_park_reads_the_writes_of_the_opener() {
    constexpr std::uint64_t kRounds = 20000;
    cc::PairLatch latch{};
    Atomic<std::uint64_t> started{0};
    Atomic<std::uint64_t> mismatches{0};
    std::uint64_t written = 0;
    auto waiter = [&latch, &started, &mismatches, &written]() noexcept {
        LatchCtx const ctx{eff::testing::bg()};
        for (std::uint64_t round = 1; round <= kRounds; ++round) {
            started.store_release(round);
            latch.wait<NoSpin>(ctx, []() noexcept {});
            if (written != round) static_cast<void>(mismatches.fetch_add_acq_rel(1));
            latch.rearm();
        }
    };
    auto opener = [&latch, &started, &written]() noexcept {
        LatchCtx const ctx{eff::testing::bg()};
        for (std::uint64_t round = 1; round <= kRounds; ++round) {
            while (started.load_acquire() != round)
                CRUCIBLE_SPIN_PAUSE;
            written = round;
            latch.open(ctx);
        }
    };
    ::fixy::thread::run_joined_raw_probe(LatchCtx{eff::testing::bg()}, ::fixy::TestRunnerCtx{eff::testing::test()},
                                         "the plain value that the open of the latch publishes is the state under test",
                                         ::fixy::thread::ThreadOptions{}, std::move(waiter), std::move(opener))
        .expect("the test starts the waiter and the opener");
    CRUCIBLE_FATAL_INVARIANT(mismatches.load_acquire() == 0);
    ::fixy::check::pass(kTestRunner, "  {} waits that park at once read the value that the opener wrote\n", kRounds);
}

// One latch for 100 uses: each use opens it on the other thread, and the
// waiter rearms it after its wait.
void test_a_rearm_after_the_open_reuses_the_latch() {
    cc::PairLatch latch{};
    Atomic<std::uint64_t> uses{0};
    auto opener = [&latch, &uses]() noexcept {
        LatchCtx const ctx{eff::testing::bg()};
        for (std::uint64_t use = 0; use < 100; ++use) {
            while (uses.load_acquire() != use)
                CRUCIBLE_SPIN_PAUSE;
            latch.open(ctx);
        }
    };
    auto waiter = [&latch, &uses]() noexcept {
        LatchCtx const ctx{eff::testing::bg()};
        for (std::uint64_t use = 0; use < 100; ++use) {
            latch.wait<ShortSpin>(ctx, []() noexcept {});
            latch.rearm();
            static_cast<void>(uses.fetch_add_acq_rel(1));
        }
        return !latch.is_open();
    };
    auto [opened, is_closed] = ::fixy::thread::run_beside(LatchCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                                          std::move(opener), waiter)
                                   .expect("the test starts the opener");
    static_cast<void>(opened);
    CRUCIBLE_FATAL_INVARIANT(is_closed);
    ::fixy::check::pass(kTestRunner, "  one latch serves 100 uses, each rearmed after its open\n");
}

// A rearm of a latch that did not open: the opener of the earlier use could
// open the later one.
[[nodiscard]] int rearm_before_the_open() {
    cc::PairLatch latch{};
    latch.rearm();
    return 0;
}

void test_a_rearm_before_the_open_ends_the_process() {
    ::fixy::check::expect_dies(kTestRunner, rearm_before_the_open,
                               ::fixy::TextView{"foundation: fatal invariant failed: is_open()"});
    ::fixy::check::pass(kTestRunner, "  a rearm of a latch that did not open ends the process\n");
}

}  // namespace

int main() {
    ::fixy::check::pass(kTestRunner, "test_pair_latch:\n");
    test_an_open_latch_does_not_wait();
    test_a_late_open_wakes_a_parked_waiter();
    test_opens_race_waits();
    test_a_failed_park_reads_the_writes_of_the_opener();
    test_a_rearm_after_the_open_reuses_the_latch();
    test_a_rearm_before_the_open_ends_the_process();
    ::fixy::check::pass(kTestRunner, "test_pair_latch: ALL PASSED\n");
    return 0;
}
