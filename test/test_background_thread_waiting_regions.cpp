// The regions that wait for the publish stage hold no record of the metadata log, and their
// ops have a limit.
//
// The region callback runs on the publish stage, and it waits at a gate in the first region.
// The build stage goes on, so the regions behind the first one wait in the channel.
//
//   - The build stage copied the records of each region that waits (crucible/CopiedFloors.h).
//     So when the gate opens, the publish stage releases the records of all of them before the
//     next region, and not one region at a time.  A log that fills behind such regions refuses
//     the records of the program.
//   - The regions that wait hold at most RegionRowLimit::kSharedRows rows together.  The build
//     stage sleeps at the limit, and the publish stage wakes it.  Each region comes out whole.
//   - The records of a work and the ones in front of it leave the log during the build of the work, right after
//     their copy (crucible/CopyNotice.h), and not after the build.

#include <crucible/BackgroundThread.h>
#include <crucible/IterationDetector.h>
#include <crucible/MerkleDag.h>
#include <crucible/MetaLog.h>
#include <crucible/RowsInFlight.h>
#include <crucible/TraceRing.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Time.h>
#include <foundation/effects/Effect.h>

#include "trace_rig.h"

#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
using crucible::BackgroundThread;
using crucible::MetaIndex;
using crucible::TraceRing;
using crucible::test::TraceRig;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
constexpr std::uint64_t kPollNanos = 100000;
constexpr std::uint64_t kSchemaBase = 0x4000;

void pause_a_moment() noexcept {
    static_cast<void>(::fixy::time::mint_bounded_sleep<kPollNanos>(kTest).sleep_for(kPollNanos));
}

// The gate of the region callback.  The publish stage writes the plain counts, and the test reads
// them after the join.
class Gate final {
public:
    // Each region has period ops.  From the second region on, the log released each record before
    // least_released.
    Gate(TraceRig const& rig, std::uint64_t period, MetaIndex least_released) noexcept
        : rig_{::fixy::erase_brand(::fixy::to(rig))}, period_{period}, least_released_{least_released} {}
    Gate(Gate const&) = delete("the callback of one thread names one gate");
    Gate& operator=(Gate const&) = delete("the callback of one thread names one gate");

    void on_region_ready(crucible::MakeRegionCtx const& /*ctx*/, BackgroundThread::PublishStage const& /*stage*/,
                         BackgroundThread::PublishedRegion const& ready) noexcept {
        if (regions == 0) {
            is_held.store_release(true);
            while (!is_open.load_acquire())
                pause_a_moment();
        } else if (rig_->log_total_released().raw() < least_released_.raw()) {
            ++held_logs;
        }
        // The callsite hash of an op is its position in the stream.
        crucible::DagRef<crucible::RegionNode const> const region = ready.region;
        std::uint64_t const first = region->op_at(0).callsite_hash.raw();
        std::uint64_t place = 0;
        bool is_whole = region->ops.view().size() == period_;
        for (crucible::TraceEntry const& op : region->ops.view())
            is_whole = is_whole && op.callsite_hash.raw() == first + place++;
        if (!is_whole) ++torn_regions;
        ++regions;
    }

    alignas(64)::fixy::Atomic<bool> is_held{false};
    alignas(64)::fixy::Atomic<bool> is_open{false};
    std::uint64_t regions = 0;
    std::uint64_t torn_regions = 0;
    // The regions that found records of a waiting region in the log.
    std::uint64_t held_logs = 0;

private:
    ::fixy::Ref<TraceRig const> rig_;
    std::uint64_t period_ = 0;
    MetaIndex least_released_{0};
};

// Runs body(bt, stopped) with a thread whose region callback is the gate.
template <class Body>
void with_gate(TraceRig& rig, Gate& gate, Body const& body) {
    BackgroundThread::RegionReadyCall const on_ready =
        BackgroundThread::RegionReadyCall::bind<&Gate::on_region_ready>(gate);
    crucible::with_background_thread(
        eff::testing::test().alloc, rig.ring_side(), rig.log_side(),
        {.on_region_ready = ::fixy::some(::fixy::erase_brand(::fixy::to(on_ready)))},
        [&body](BackgroundThread const& bt, auto stopped) noexcept { body(bt, std::move(stopped)); });
}

// The loop of the first test: ten iterations, which the ring holds, and two records an op.
constexpr std::uint64_t kPeriod = 1000;
constexpr std::uint64_t kIterations = 10;
constexpr std::uint64_t kOps = kIterations * kPeriod + crucible::IterationDetector::K;
constexpr std::uint16_t kRecords = 2;
static_assert(kOps < TraceRing::CAPACITY);

void record_with_records(TraceRig& rig, std::uint64_t op, std::uint64_t period) noexcept {
    ::fixy::FixedArray<crucible::TensorMeta, kRecords> records{};
    for (auto const index : records.indices())
        records.set(index, crucible::test::synthetic_meta(crucible::SyntheticAddress{(index.raw() + 1) << 16}));
    TraceRing::Entry entry{};
    entry.schema_hash = crucible::SchemaHash{kSchemaBase + op % period};
    entry.num_inputs = 1;
    entry.num_outputs = 1;
    CRUCIBLE_TEST_ASSERT(kTest,
                         rig.append_entry(entry, rig.append_metas(records.view()), {}, crucible::CallsiteHash{op}));
}

// Records the loop before the pipeline starts, so the drain stage takes it in a few whole batches.
// Then runs body(bt, running) and gives the works that the build stage built.
template <class Body>
[[nodiscard]] std::uint64_t build_the_loop(TraceRig& rig, Gate& gate, Body const& body) {
    std::uint64_t built = 0;
    for (std::uint64_t op = 0; op < kOps; ++op)
        record_with_records(rig, op, kPeriod);
    with_gate(rig, gate, [&built, &body](BackgroundThread const& bt, auto stopped) noexcept {
        auto running = std::move(stopped).start(::fixy::InitLoadCtx{eff::testing::init()});
        body(bt);
        CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
        built = bt.works_built();
        static_cast<void>(std::move(running).stop());
    });
    return built;
}

void test_waiting_regions_hold_no_record() {
    // The works of the loop, from a run whose gate stands open.
    std::uint64_t works = 0;
    {
        TraceRig rig{};
        Gate gate{rig, kPeriod, MetaIndex{0}};
        gate.is_open.store_release(true);
        works = build_the_loop(rig, gate, [](BackgroundThread const&) noexcept {});
        CRUCIBLE_TEST_ASSERT(kTest, works >= kIterations - 3 && works == gate.regions);
    }
    // The gate opens when each work is built.  The build stage took the last work, so the floors
    // passed each work in front of it.  The last cut stands K ops into the last iteration.
    TraceRig rig{};
    Gate gate{rig, kPeriod, MetaIndex{(kIterations - 2) * kPeriod * kRecords}};
    std::uint64_t const built = build_the_loop(rig, gate, [&gate, works](BackgroundThread const& bt) noexcept {
        while (!gate.is_held.load_acquire() || bt.works_built() < works)
            pause_a_moment();
        gate.is_open.store_release(true);
    });
    CRUCIBLE_TEST_ASSERT(kTest, built == works && gate.regions == works);
    CRUCIBLE_TEST_ASSERT(kTest, gate.held_logs == 0 && "a region that waits holds records of the log");
    CRUCIBLE_TEST_ASSERT(kTest, gate.torn_regions == 0);
    ::fixy::check::pass(kTest, "  test_waiting_regions_hold_no_record: PASSED\n");
}

// Eight iterations of 60,000 ops give seven works, and four of them fill the limit.
constexpr std::uint64_t kWidePeriod = 60000;
constexpr std::uint64_t kWideIterations = 8;
constexpr std::uint64_t kWideWorks = kWideIterations - 1;
static_assert((kWideWorks - 2) * crucible::RegionRowLimit::rows_of(kWidePeriod, 0)
              > crucible::RegionRowLimit::kSharedRows);
// The most looks of the producer at a full ring behind the closed gate.
constexpr std::uint32_t kMostLooks = 20000;

// The producer waits for room in the ring, so no op gets lost.  The first region stands at the gate,
// four regions fill the limit, and the build stage sleeps with the next work in hand.  Then the gate
// opens.  On a slow host some markers can fill the channel in front of the publish stage before that,
// and the gate then opens after kMostLooks looks.  In both cases each region comes.
void test_the_limit_of_the_waiting_regions() {
    TraceRig rig{};
    Gate gate{rig, kWidePeriod, MetaIndex{0}};
    bool is_at_the_limit = false;
    with_gate(rig, gate, [&rig, &gate, &is_at_the_limit](BackgroundThread const& bt, auto stopped) noexcept {
        eff::cap::Nondet const nondet = eff::extract_bare_from_ctx<eff::Effect::Nondet>(kTest);
        auto running = std::move(stopped).start(::fixy::InitLoadCtx{eff::testing::init()});
        std::uint32_t looks = 0;
        // One look at the build stage.  It opens the gate when that stage sleeps, or at the last look.
        auto const look = [&bt, &gate, &looks, &is_at_the_limit, nondet]() noexcept {
            is_at_the_limit = is_at_the_limit || bt.build_sleeps(nondet) != 0;
            if (is_at_the_limit || ++looks >= kMostLooks) gate.is_open.store_release(true);
            pause_a_moment();
        };
        for (std::uint64_t op = 0; op < kWideIterations * kWidePeriod + crucible::IterationDetector::K; ++op) {
            while (!rig.has_room())
                look();
            TraceRing::Entry entry{};
            entry.schema_hash = crucible::SchemaHash{kSchemaBase + op % kWidePeriod};
            CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(entry, MetaIndex::none(), {}, crucible::CallsiteHash{op}));
        }
        while (!gate.is_open.load_acquire())
            look();
        CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
        static_cast<void>(std::move(running).stop());
    });
    ::fixy::report(::fixy::Sink::Out, "  the build stage slept at the limit: {}\n", is_at_the_limit);
    CRUCIBLE_TEST_ASSERT(kTest, gate.regions == kWideWorks && gate.torn_regions == 0);
    ::fixy::check::pass(kTest, "  test_the_limit_of_the_waiting_regions: PASSED\n");
}

// The ops of an iteration whose build lasts some ten milliseconds.  A sanitizer makes a build many times slower, so
// fewer ops last as long there.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
constexpr std::uint64_t kBuildPeriod = 10000;
#else
constexpr std::uint64_t kBuildPeriod = 60000;
#endif

// True when the log released the records of a work before the end of its build.  The
// publish stage sleeps when the work comes, because the pipeline is idle before the op that cuts it.
[[nodiscard]] bool releases_during_a_build() {
    constexpr std::uint64_t kOpsToCut = 2 * kBuildPeriod + crucible::IterationDetector::K;
    constexpr std::uint32_t kIdlePauses = 20;
    TraceRig rig{};
    bool is_early = false;
    crucible::with_background_thread(
        eff::testing::test().alloc, rig.ring_side(), rig.log_side(), {},
        [&rig, &is_early](BackgroundThread const& bt, auto stopped) noexcept {
            auto running = std::move(stopped).start(::fixy::InitLoadCtx{eff::testing::init()});
            for (std::uint64_t op = 0; op + 1 < kOpsToCut; ++op) {
                while (!rig.has_room())
                    pause_a_moment();
                record_with_records(rig, op, kBuildPeriod);
            }
            CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
            for (std::uint32_t pause = 0; pause < kIdlePauses; ++pause)
                pause_a_moment();
            // The first work is the second iteration, so its floors are the two ends of it.  The
            // detector still holds the last op of the first iteration.
            constexpr std::uint64_t kFloorOfWork = kBuildPeriod * kRecords;
            constexpr std::uint64_t kFloorBehindWork = 2 * kFloorOfWork;
            CRUCIBLE_TEST_ASSERT(kTest, bt.works_built() == 0 && rig.log_total_released().raw() < kFloorOfWork);

            record_with_records(rig, kOpsToCut - 1, kBuildPeriod);
            for (bool is_built = false; !is_built && !is_early;) {
                bool const is_released = rig.log_total_released().raw() >= kFloorBehindWork;
                is_built = bt.works_built() != 0;
                is_early = is_released && !is_built;
                CRUCIBLE_SPIN_PAUSE;
            }
            CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
            static_cast<void>(std::move(running).stop());
        });
    return is_early;
}

// The build stage stores the floor behind a work after the copy of its records, and it wakes the publish
// stage for the floor.  The build of kBuildPeriod ops takes some ten milliseconds.  The copy is a small part
// of it, and the wake takes some microseconds.  A busy host can delay a wake, so two builds of three must
// show the order.
void test_a_build_gives_its_records_back_early() {
    std::uint32_t early = 0;
    for (std::uint32_t build = 0; build < 3; ++build)
        early += releases_during_a_build() ? 1U : 0U;
    CRUCIBLE_TEST_ASSERT(kTest, early >= 2 && "the records of a work stayed in the log for its build");
    ::fixy::check::pass(kTest, "  test_a_build_gives_its_records_back_early: PASSED ({} of 3 builds)\n", early);
}

}  // namespace

int main() {
    test_waiting_regions_hold_no_record();
    test_the_limit_of_the_waiting_regions();
    test_a_build_gives_its_records_back_early();
    ::fixy::check::pass(kTest, "test_background_thread_waiting_regions: 3 groups, all passed\n");
    return 0;
}
