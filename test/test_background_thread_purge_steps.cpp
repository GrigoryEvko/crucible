// The purge steps of the publish stage (crucible/HostPurgeTurn.h).  A generation of dirty chunks with
// more chunks than one step gives back is carried, and the next step is due at once.  The stage takes
// it with no park, because a park makes a call of the kernel, also when its deadline passed.
//
// The test owns the time.  The planted time lies far ahead of the clock of the kernel, so no park of
// the stage ends at its deadline, and only a record wakes the stage.  A stage that parks between two
// steps of a generation then stays asleep in the middle of it, and the purge epoch does not move.

#include <crucible/BackgroundThread.h>
#include <crucible/MetaLog.h>
#include <crucible/TraceRing.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ChunkPurger.h>
#include <fixy/os/ClockPlant.h>
#include <fixy/os/MemoryHelper.h>
#include <foundation/Platform.h>
#include <foundation/alloc/Window.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/RootTesting.h>
#include <foundation/os/Vdso.h>
#include <foundation/os/WaitBudget.h>

#include "trace_rig.h"
#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr auto kAlloc = ::foundation::effects::testing::test().alloc;

using crucible::BackgroundThread;
using crucible::MetaIndex;
using crucible::TraceRing;
using crucible::test::TraceRig;
using ::foundation::heap::RootTesting;
namespace alloc = ::foundation::alloc;
namespace os = ::foundation::os;

constexpr uint64_t kSecond = 1000000000;

// The time of the process: about 130 years after the start of the clock.
constinit ::fixy::Atomic<uint64_t> planted_nanoseconds{uint64_t{1} << 62};

[[nodiscard]] os::KernelTimespec planted_time() noexcept {
    uint64_t const now = planted_nanoseconds.load_acquire();
    return os::KernelTimespec{::fixy::narrow<int64_t>(now / kSecond).expect("the seconds of 64 bits of nanoseconds"),
                              ::fixy::narrow<int64_t>(now % kSecond).expect("less than one second")};
}

[[nodiscard]] ::foundation::effects::cap::Nondet nondet() noexcept {
    return ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(kTest);
}

// Waits until the condition holds.  The wait makes no sleep, because a sleep takes its end from the
// planted time, and the clock of the kernel never reaches it.
template <class Condition>
void wait_until(Condition const& condition) {
    while (!condition())
        CRUCIBLE_SPIN_PAUSE;
}

[[nodiscard]] uint32_t read_purge_epoch() noexcept {
    uint32_t epoch = 0;
    RootTesting::with_host_source(::foundation::effects::testing::test(),
                                  [&epoch](alloc::ChunkSource& source) noexcept { epoch = source.purge_epoch(); });
    return epoch;
}

// What takes the record of a period out of the ring.  Each one makes one batch, so the publish stage
// gets one message in each period.
enum class BatchCause : uint8_t {
    // An idle drain waits for one record.
    record,
    // A drain that had work waits for a whole batch, and only the ask of a flush ends its wait.
    flush,
};

// Lets one decay time pass, and wakes the publish stage with one record.  Then it waits until the
// stage sleeps again.
void run_period(TraceRig& rig, BackgroundThread const& bt, BatchCause cause) {
    uint32_t const sleeps = bt.publish_sleeps(nondet());
    static_cast<void>(planted_nanoseconds.fetch_add_acq_rel(::fixy::pages::kHostChunkDecay.raw()));
    TraceRing::Entry entry{};
    entry.schema_hash = crucible::SchemaHash{rig.ring_total_produced() + 1};
    CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(entry, MetaIndex::none()));
    if (cause == BatchCause::flush) CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
    wait_until([&bt, sleeps]() noexcept { return bt.publish_sleeps(nondet()) != sleeps; });
}

// The step of a message is the first one of the generation.  The stage takes the others when it finds
// no more input, and the last one flips.
void test_a_carried_generation_makes_no_park() {
    constexpr uint32_t kSteps = 4;
    TraceRig rig{};
    crucible::with_background_thread(
        kAlloc, rig.ring_side(), rig.log_side(), {}, [&rig](BackgroundThread const& bt, auto stopped) noexcept {
            stopped.fix_drain_budget(kTest, os::WaitBudget::zero());
            auto running = std::move(stopped).start(::fixy::InitLoadCtx{::foundation::effects::testing::init()});
            // The first turn starts the period of the purge.
            wait_until([&bt]() noexcept { return bt.publish_sleeps(nondet()) != 0; });
            RootTesting::release_host_chunks(::foundation::effects::testing::test(),
                                             uint32_t{(kSteps - 1) * alloc::kPurgeBatch + 1});
            uint32_t const epoch = read_purge_epoch();
            run_period(rig, bt, BatchCause::record);
            CRUCIBLE_TEST_ASSERT(kTest, read_purge_epoch() == epoch + 1);
            uint32_t const sleeps = bt.publish_sleeps(nondet());
            run_period(rig, bt, BatchCause::flush);
            CRUCIBLE_TEST_ASSERT(kTest, read_purge_epoch() == epoch + 2);
            CRUCIBLE_TEST_ASSERT(kTest, bt.publish_sleeps(nondet()) == sleeps + 1);
            static_cast<void>(std::move(running).stop());
        });
}

}  // namespace

int main() {
    // Only the stage may move the purge epoch, so the process has no memory helper.
    ::fixy::pages::set_memory_helper(::fixy::BgLoadCtx{::foundation::effects::testing::bg()},
                                     ::fixy::pages::MemoryHelper::off);
    ::fixy::Option<os::VdsoClockFunction> const before =
        ::fixy::time::plant_clock(kTest, ::fixy::some(&::fixy::time::read_planted_clock<&planted_time>));
    test_a_carried_generation_makes_no_park();
    static_cast<void>(::fixy::time::plant_clock(kTest, before));
    ::fixy::check::pass(kTest, "test_background_thread_purge_steps: PASSED\n");
    return 0;
}
