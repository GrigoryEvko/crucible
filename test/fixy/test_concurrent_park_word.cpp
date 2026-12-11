// Tests of the parked word of fixy/concurrent/ParkWord.h.
//
// The race: one consumer parks with no deadline, and three notifiers race its
// park.  Two notifiers store a count and run notify(), as a stage that pushes
// and an owner that posts a job do.  The third stores a count and runs wake(),
// as a stop does.  The consumer reads the sum of the three counts, and it
// parks only while the sum equals what it read last.  No wake may be lost: a
// lost wake leaves the consumer parked after the last store, and the test
// then waits for ever, which the timeout of ctest reports.  The test runs the
// race on the kind of fence of the host and on the fenced kind.
//
// The restart: the same word serves a second run after the first ends, with
// no stale parked mark, as the word of a pipeline that starts again does.

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/AsymmetricFence.h>
#include <fixy/concurrent/ParkWord.h>
#include <fixy/os/ThreadTasks.h>

#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
using ::foundation::core::Atomic;

// The context of the test, which the checks of the Check family take.
constexpr ::fixy::TestRunnerCtx kTestRunner{eff::testing::test()};

// A context of a background thread that can block, which may use the futex
// and the membarrier call.
using RaceCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

constexpr std::uint64_t kStoresEach = 20000;

// A pause of a fixed length that grows and falls with the index of a store,
// so the consumer often reaches its park between two stores, and some stores
// race the park.  The pattern is the same in each run.
void pause_before(std::uint64_t index) noexcept {
    for (std::uint64_t spin = 0; spin < (index % 64) * 16; ++spin)
        CRUCIBLE_SPIN_PAUSE;
}

// The three counts of the notifiers.
struct Counts {
    Atomic<std::uint64_t> pushes{0};
    Atomic<std::uint64_t> jobs{0};
    Atomic<std::uint64_t> stops{0};

    [[nodiscard]] std::uint64_t sum() const noexcept {
        return pushes.load_acquire() + jobs.load_acquire() + stops.load_acquire();
    }
};

// Runs one race of the consumer and the three notifiers on the word, and gives
// the count of the parks that waited.  The consumer returns when it read each
// store of the three notifiers.
[[nodiscard]] std::uint64_t run_race(::fixy::concurrent::ParkWord const& word) {
    Counts counts{};
    Atomic<std::uint64_t> waited{0};
    auto consumer = [&counts, &word, &waited]() noexcept {
        const RaceCtx ctx{eff::testing::bg()};
        std::uint64_t seen = 0;
        while (seen < 3 * kStoresEach) {
            std::uint64_t const now = counts.sum();
            if (now != seen) {
                seen = now;
                continue;
            }
            if (!word.park_unless(ctx, [&counts, seen]() noexcept { return counts.sum() != seen; }))
                static_cast<void>(waited.fetch_add_acq_rel(1));
        }
    };
    // Each notifier writes its own count alone, with a plain release store and
    // no read-modify-write, so the store is ordered against the load of the
    // word only by the fence of the word.
    auto pusher = [&counts, &word]() noexcept {
        for (std::uint64_t index = 0; index < kStoresEach; ++index) {
            pause_before(index);
            counts.pushes.store_release(index + 1);
            word.notify();
        }
    };
    auto poster = [&counts, &word]() noexcept {
        for (std::uint64_t index = 0; index < kStoresEach; ++index) {
            pause_before(index + 21);
            counts.jobs.store_release(index + 1);
            word.notify();
        }
    };
    auto stopper = [&counts, &word]() noexcept {
        for (std::uint64_t index = 0; index < kStoresEach; ++index) {
            pause_before(index + 42);
            counts.stops.store_release(index + 1);
            word.wake();
        }
    };
    ::fixy::thread::run_joined(RaceCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, std::move(consumer),
                               std::move(pusher), std::move(poster), std::move(stopper))
        .expect("the test starts the four threads of the race");
    return waited.load_acquire();
}

// The race on a word of the given fence, two runs on the same word: the second
// run starts on the word that the first left, as a pipeline that starts again
// does.
void race_on(::fixy::concurrent::AsymmetricFence fence) {
    const RaceCtx ctx{eff::testing::bg()};
    ::fixy::concurrent::ParkWord const word{::fixy::concurrent::mint_park_seed(ctx, fence)};
    std::uint64_t const first = run_race(word);
    std::uint64_t const second = run_race(word);
    ::fixy::check::pass(kTestRunner, "two runs of three notifiers racing one park lose no wake ({} and {} parks)\n",
                        first, second);
}

}  // namespace

int main() {
    const RaceCtx ctx{eff::testing::bg()};
    race_on(::fixy::concurrent::mint_asymmetric_fence(ctx));
    race_on(::fixy::concurrent::mint_fenced_fence(ctx));
    return 0;
}
