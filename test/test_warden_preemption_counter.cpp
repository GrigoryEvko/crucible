// The counter of the preemptions of the thread that records
// (crucible/warden/PreemptionCounter.h), with no capability and no program in the kernel.
//
// The counter reads the file of a thread in /proc.  So the test runs it on its own thread,
// on a thread that ended and on a host with no /proc.  Then it plants the counts of a
// thread in a folder of its own (watchdog_rig.h), and knows each answer.

#include <crucible/warden/PreemptionCounter.h>
#include <crucible/warden/RecordingClaim.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Time.h>
#include <foundation/effects/Effect.h>

#include "watchdog_rig.h"

#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

using crucible::test::PlantedThreadCounts;
using crucible::test::claim_of;
using crucible::test::id_of_an_ended_thread;
using crucible::test::open_counter;
using crucible::test::open_planted;
using crucible::test::this_recording_thread;
using crucible::warden::CountedPreemptions;
using crucible::warden::FirstCount;
using crucible::warden::NextCount;
using crucible::warden::NoPreemptionCount;
using crucible::warden::PreemptionCount;
using crucible::warden::PreemptionCounter;
using crucible::warden::RecordingClaim;
using crucible::warden::RecordingThread;

using CountResult = ::fixy::Result<CountedPreemptions, NoPreemptionCount>;

// The number of read, a first or a next count.  A read with no count ends the test.
[[nodiscard]] std::uint64_t count_of(CountResult const& read) noexcept {
    return read.match(
        [](CountedPreemptions const& counted) noexcept {
            return counted.match([](FirstCount const& first) noexcept { return std::to_underlying(first.count); },
                                 [](NextCount const& next) noexcept { return std::to_underlying(next.count); });
        },
        [](NoPreemptionCount) noexcept -> std::uint64_t {
            ::fixy::fatal("the kernel keeps the count of a live thread");
        });
}

// True when read gives a first count of count, and true when it gives a next count of count.
[[nodiscard]] bool is_first(CountResult const& read, std::uint64_t count) noexcept {
    return read.is_ok() && count_of(read) == count
        && read.match(
            [](CountedPreemptions const& counted) noexcept {
                return counted.match([](FirstCount const&) noexcept { return true; },
                                     [](NextCount const&) noexcept { return false; });
            },
            [](NoPreemptionCount) noexcept { return false; });
}
[[nodiscard]] bool is_next(CountResult const& read, std::uint64_t count) noexcept {
    return read.is_ok() && count_of(read) == count && !is_first(read, count);
}

// The counter gives the count of the thread of a claim.  Each sleep of a thread is a
// voluntary switch, so the count rises by fewer than the sleeps.  Each read with no count
// tells why, and none of them is a count of zero.
void test_reads_one_thread() {
    RecordingClaim const self = claim_of(this_recording_thread());
    PreemptionCounter counter = open_counter();
    std::uint64_t const before = count_of(counter.read(kTest, self));
    constexpr std::uint64_t kSleeps = 64;
    auto const sleeper = ::fixy::time::mint_bounded_sleep<100000>(kTest);
    for (std::uint64_t sleep = 0; sleep < kSleeps; ++sleep) {
        CRUCIBLE_TEST_ASSERT(kTest, sleeper.sleep_for(100000).is_ok());
    }
    std::uint64_t const after = count_of(counter.read(kTest, self));
    CRUCIBLE_TEST_ASSERT(kTest, after >= before && after - before < kSleeps);

    CRUCIBLE_TEST_ASSERT(kTest, counter.read(kTest, claim_of(id_of_an_ended_thread())).err()
                                    == ::fixy::some(NoPreemptionCount::thread_ended));
    CRUCIBLE_TEST_ASSERT(kTest, counter.read(kTest, self).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest,
                         counter.read(kTest, RecordingClaim{}).err() == ::fixy::some(NoPreemptionCount::no_thread));

    PreemptionCounter closed{};
    CRUCIBLE_TEST_ASSERT(kTest, closed.read(kTest, self).err() == ::fixy::some(NoPreemptionCount::no_task_folder));
    ::fixy::check::pass(kTest, "  test_reads_one_thread: PASSED\n");
}

// A count goes on only for the same claim, with no read between that gave no count.  A
// second claim of the same thread starts again, and so does a claim after a failed read.
void test_a_count_goes_on_for_one_claim() {
    PlantedThreadCounts const planted{};
    RecordingThread const thread{700};
    RecordingClaim const first = claim_of(thread);
    RecordingClaim const second = first.next(thread);
    PreemptionCounter counter = open_planted(planted);
    CRUCIBLE_TEST_ASSERT(kTest, counter.read(kTest, first).err() == ::fixy::some(NoPreemptionCount::thread_ended));
    planted.plant(thread, 5);
    CRUCIBLE_TEST_ASSERT(kTest, is_first(counter.read(kTest, first), 5));
    planted.plant(thread, 9);
    CRUCIBLE_TEST_ASSERT(kTest, is_next(counter.read(kTest, first), 9));
    CRUCIBLE_TEST_ASSERT(kTest, is_first(counter.read(kTest, second), 9));
    CRUCIBLE_TEST_ASSERT(kTest, is_next(counter.read(kTest, second), 9));
    ::fixy::check::pass(kTest, "  test_a_count_goes_on_for_one_claim: PASSED\n");
}

// The file of a different thread gives no count: its id in the namespace of the folder is
// the id of the claim, and its own id is not.  A thread of an inner namespace gives its
// count under its own id.  A read with no count ends the run of the counts, so the next
// count is a first one.
void test_refuses_the_file_of_a_different_thread() {
    PlantedThreadCounts const planted{};
    RecordingThread const thread{700};
    RecordingClaim const claim = claim_of(thread);
    PreemptionCounter counter = open_planted(planted);
    planted.plant(thread, 5);
    CRUCIBLE_TEST_ASSERT(kTest, is_first(counter.read(kTest, claim), 5));
    planted.plant_as(thread, "700\t31", 11);
    CRUCIBLE_TEST_ASSERT(kTest, counter.read(kTest, claim).err() == ::fixy::some(NoPreemptionCount::other_thread));
    planted.plant_as(thread, "9000\t700", 12);
    CRUCIBLE_TEST_ASSERT(kTest, is_first(counter.read(kTest, claim), 12));
    ::fixy::check::pass(kTest, "  test_refuses_the_file_of_a_different_thread: PASSED\n");
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_warden_preemption_counter:\n");
    test_reads_one_thread();
    test_a_count_goes_on_for_one_claim();
    test_refuses_the_file_of_a_different_thread();
    ::fixy::check::pass(kTest, "test_warden_preemption_counter: all PASSED\n");
    return 0;
}
